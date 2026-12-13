#include "jianssh_mobile_host.hpp"

#include "jianssh/app/workspace_controller.hpp"
#include "jianssh/ui/surface.hpp"
#include "jianssh/ui/system_theme.hpp"
#include "jianssh/ui/workspace.hpp"
#include "jianssh_version.h"
#include "key_file_picker.hpp"
#include "soui_canvas.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>

#if defined(__ANDROID__)
#include <android/log.h>
#endif
#if defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define JIANSSH_MOBILE_NEON 1
#endif

namespace jianssh::mobile {
namespace {

using Clock = std::chrono::steady_clock;

void bgra_to_rgba(const std::uint8_t* src, int src_w, int src_h,
                  std::uint8_t* dst, int dst_w, int dst_h, int dst_stride) {
    const int copy_w = std::min(src_w, dst_w);
    const int copy_h = std::min(src_h, dst_h);
    if (copy_w <= 0 || copy_h <= 0) return;

#if defined(JIANSSH_MOBILE_NEON) && defined(__aarch64__)
    alignas(16) static constexpr std::uint8_t kPerm[16] = {
        2, 1, 0, 3,   6, 5, 4, 7,
        10, 9, 8, 11, 14, 13, 12, 15,
    };
    const uint8x16_t perm = vld1q_u8(kPerm);
    const int simd_w = copy_w & ~3;
#endif
    for (int y = 0; y < copy_h; ++y) {
        const std::uint8_t* s = src + static_cast<std::size_t>(y) * static_cast<std::size_t>(src_w) * 4u;
        std::uint8_t* d = dst + static_cast<std::size_t>(y) * static_cast<std::size_t>(dst_stride);
        int x = 0;
#if defined(JIANSSH_MOBILE_NEON) && defined(__aarch64__)
        for (; x < simd_w; x += 4) {
            const uint8x16_t v = vld1q_u8(s + x * 4);
            vst1q_u8(d + x * 4, vqtbl1q_u8(v, perm));
        }
#endif
        for (; x < copy_w; ++x) {
            d[x * 4 + 0] = s[x * 4 + 2];
            d[x * 4 + 1] = s[x * 4 + 1];
            d[x * 4 + 2] = s[x * 4 + 0];
            d[x * 4 + 3] = 255;
        }
    }
}

} // namespace

struct MobileHost::Impl {
    jianssh::ui::Font regular{jianssh::ui::Typeface::Regular, 15.5f};
    jianssh::ui::Font heading{jianssh::ui::Typeface::Heading, 24.0f};
    jianssh::ui::Font mono{jianssh::ui::Typeface::Mono, 15.5f};
    jianssh::ui::WorkspaceFonts fonts{&regular, &heading, &mono};

    jianssh::ui::Surface surface;
    jianssh::app::WorkspaceController controller;
    jianssh::ui::Workspace workspace;

    int phys_w = 1080;
    int phys_h = 1920;
    float density = 2.0f;
    float user_scale = 1.0f;
    int log_w = 540;
    int log_h = 960;

    Impl(const std::string& db_path, float initial_density)
        : surface(nullptr),
          controller(db_path),
          workspace(JIANSSH_VERSION_STRING),
          density(std::clamp(initial_density, 1.0f, 4.0f)) {
        recompute_logical();
    }

    float effective_scale() const {
        return std::clamp(density * 0.72f * user_scale, 1.0f, 3.0f);
    }

    void recompute_logical() {
        const float s = effective_scale();
        log_w = std::max(320, static_cast<int>(std::lround(phys_w / s)));
        log_h = std::max(320, static_cast<int>(std::lround(phys_h / s)));
    }
};

MobileHost::MobileHost(const std::string& data_dir, const std::string& cache_dir, float density) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);
    const auto font_dir = (std::filesystem::path(cache_dir) / "fonts").string();
    std::filesystem::create_directories(font_dir, ec);
    jianssh::ui::SouiCanvas::set_font_cache_dir(font_dir);
    const auto db_path = (std::filesystem::path(data_dir) / "jianssh.db").string();
    impl_ = std::make_unique<Impl>(db_path, density);
}

MobileHost::~MobileHost() {
    shutdown();
}

void MobileHost::set_clipboard_handlers(std::function<std::string()> get_fn,
                                        std::function<void(std::string_view)> set_fn) {
    jianssh::ui::Surface::set_clipboard_handlers(std::move(get_fn), std::move(set_fn));
}

void MobileHost::set_key_file_picker_handler(std::function<PickerResult()> handler) {
    if (!handler) {
        jianssh::ui::set_key_file_picker_handler({});
        return;
    }
    jianssh::ui::set_key_file_picker_handler([h = std::move(handler)]() -> jianssh::ui::KeyFilePickerResult {
        auto r = h();
        return {std::move(r.path), std::move(r.error)};
    });
}

void MobileHost::set_system_dark(bool dark) {
    jianssh::ui::set_mobile_system_theme(dark ? jianssh::ui::SystemTheme::Dark
                                              : jianssh::ui::SystemTheme::Light);
}

void MobileHost::resize(int width_px, int height_px, float density) {
    impl_->phys_w = std::max(1, width_px);
    impl_->phys_h = std::max(1, height_px);
    if (density > 0.5f) impl_->density = std::clamp(density, 1.0f, 4.0f);
    impl_->recompute_logical();
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "JianSSH",
                        "resize phys=%dx%d logical=%dx%d density=%.2f scale=%.2f",
                        impl_->phys_w, impl_->phys_h, impl_->log_w, impl_->log_h,
                        impl_->density, impl_->effective_scale());
#endif
}

void MobileHost::adjust_scale(float factor) {
    if (factor <= 0.1f || factor > 10.0f) return;
    impl_->user_scale = std::clamp(impl_->user_scale * factor, 0.70f, 1.80f);
    impl_->recompute_logical();
}

int MobileHost::logical_width() const { return impl_->log_w; }
int MobileHost::logical_height() const { return impl_->log_h; }

void MobileHost::pointer_move_px(float x_px, float y_px) {
    const float sx = static_cast<float>(impl_->log_w) / std::max(1, impl_->phys_w);
    const float sy = static_cast<float>(impl_->log_h) / std::max(1, impl_->phys_h);
    impl_->surface.pointer_move(x_px * sx, y_px * sy);
}

void MobileHost::pointer_button_px(int button, bool down, float x_px, float y_px, bool double_click) {
    const float sx = static_cast<float>(impl_->log_w) / std::max(1, impl_->phys_w);
    const float sy = static_cast<float>(impl_->log_h) / std::max(1, impl_->phys_h);
    impl_->surface.pointer_button(button, down, x_px * sx, y_px * sy, double_click);
}

void MobileHost::pointer_scroll(float delta_lines) {
    impl_->surface.pointer_scroll(delta_lines);
}

void MobileHost::key_input(int key, bool down, bool repeat, bool ctrl, bool shift, bool alt, bool super_key) {
    impl_->surface.key_input(key, down, repeat, ctrl, shift, alt, super_key);
}

void MobileHost::text_input(std::string_view utf8) {
    impl_->surface.text_input(utf8);
}

void MobileHost::text_editing(std::string_view utf8) {
    impl_->surface.text_editing(utf8);
}

void MobileHost::focus_changed(bool focused) {
    impl_->surface.focus_changed(focused);
}

bool MobileHost::render_rgba(std::uint8_t* dst, int dst_width, int dst_height, int dst_stride_bytes) {
    if (!dst || dst_width <= 0 || dst_height <= 0 || dst_stride_bytes < dst_width * 4) return false;
#if defined(__ANDROID__)
    const auto t0 = Clock::now();
#endif
    impl_->controller.tick();
    const bool logical_buffer = (dst_width == impl_->log_w && dst_height == impl_->log_h);
    const float render_scale = logical_buffer
        ? 1.0f
        : std::min(static_cast<float>(dst_width) / static_cast<float>(std::max(1, impl_->log_w)),
                   static_cast<float>(dst_height) / static_cast<float>(std::max(1, impl_->log_h)));
    impl_->surface.begin(impl_->log_w, impl_->log_h, !impl_->workspace.terminal_input_active(),
                         render_scale, dst_width, dst_height);
    impl_->workspace.draw(impl_->controller.model(), impl_->controller.callbacks(), impl_->fonts);
    impl_->surface.end_frame();
    const auto* src = static_cast<const std::uint8_t*>(impl_->surface.pixels());
    if (!src) return false;
    bgra_to_rgba(src, impl_->surface.pixel_width(), impl_->surface.pixel_height(),
                 dst, dst_width, dst_height, dst_stride_bytes);
#if defined(__ANDROID__)
    static int frame_count = 0;
    static double total_ms = 0.0;
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    total_ms += ms;
    if (++frame_count >= 120) {
        __android_log_print(ANDROID_LOG_INFO, "JianSSH",
                            "render avg=%.2fms buf=%dx%d scale=%.2f",
                            total_ms / frame_count, dst_width, dst_height, render_scale);
        frame_count = 0;
        total_ms = 0.0;
    }
#endif
    return true;
}

bool MobileHost::want_text_input() const { return impl_->surface.want_text_input(); }
bool MobileHost::terminal_input_active() const { return impl_->workspace.terminal_input_active(); }
bool MobileHost::input_pending() const { return impl_->surface.input_pending(); }
const char* MobileHost::renderer_name() const { return impl_->surface.renderer_name(); }

void MobileHost::shutdown() {
    if (!impl_) return;
    impl_->controller.begin_shutdown();
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (!impl_->controller.shutdown_complete() && Clock::now() < deadline) {
        impl_->controller.tick();
    }
}

} // namespace jianssh::mobile
