#include "soui_canvas.hpp"
#include "jianssh/ui/theme.hpp"
#include "mono_font.hpp"
#include "ui_font.hpp"
#include "ui_sans.hpp"

#define NOMINMAX
#include <souistd.h>
#ifndef JIANSSH_MOBILE
#include <SDL.h>
#ifdef _WIN32
#include <SDL_syswm.h>
#endif
#endif
#if !defined(_WIN32)
#if !defined(JIANSSH_MOBILE)
#include <xcb/xcb.h>
#include <sys/mman.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#ifdef _WIN32
#include <chrono>
#include <future>
#include <system_error>
#endif
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

extern "C" BOOL Render_Gdi_SCreateInstance(IObjRef**);
#ifdef _WIN32
extern "C" BOOL Render_D2D_SCreateInstance(IObjRef**);
extern "C" HRESULT Render_D2D_InitDevicePixels(SOUI::IBitmapS*, int, int, const void*);
extern "C" HRESULT Render_D2D_DrawRoundedSurface(SOUI::IRenderTarget*, float, float, float, float, float, COLORREF, float);
extern "C" void Render_D2D_DrawSegment(SOUI::IRenderTarget*, float, float, float, float, COLORREF, float);
extern "C" BOOL Render_D2D_CreateBackdrop(SOUI::IRenderTarget*, int, int, SOUI::IRenderTarget**);
extern "C" BOOL Render_D2D_IsBackdropCompatible(SOUI::IRenderTarget*, SOUI::IRenderTarget*);
#endif

namespace jianssh::ui {
namespace {
using namespace SOUI;
using NativeText = std::basic_string<TCHAR>;
thread_local SouiCanvas* canvas = nullptr;
std::string& font_cache_dir_storage() { static std::string dir; return dir; }

template<class T> struct Ref {
    T* ptr = nullptr;
    Ref() = default;
    ~Ref() { reset(); }
    void reset() { if (ptr) { ptr->Release(); ptr = nullptr; } }
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    T* operator->() const { return ptr; }
};

NativeText native_text(std::string_view text) {
#ifdef _WIN32
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    NativeText result(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), n);
    return result;
#else
    return std::string(text);
#endif
}

const char* next_character(const char* p, const char* end) {
    if (p >= end) return end;
    while (++p < end && (static_cast<unsigned char>(*p) & 0xc0) == 0x80) {}
    return p;
}

const char* character_boundary(const char* start, const char* candidate) {
    while (candidate > start && (static_cast<unsigned char>(*candidate) & 0xc0) == 0x80) --candidate;
    return candidate;
}

struct TextLine { std::string_view text; float width; };

// GDI's compositor expects BGRA with premultiplied colour channels.
std::uint32_t bitmap_color(Color value) {
    const unsigned alpha = value >> 24;
    const auto scaled = [alpha](unsigned c) { return ((c & 255) * alpha + 127) / 255; };
    return (alpha << 24) | (scaled(value) << 16) | (scaled(value >> 8) << 8) | scaled(value >> 16);
}

// Construct the path once for rounded fills, gradients and strokes. The flags
// specify the corners used by the folder and glass icons.
void rounded_path(IPathS* path, Point a, Point b, float radius, int corners, float scale = 1.f) {
    a.x *= scale;
    a.y *= scale;
    b.x *= scale;
    b.y *= scale;
    radius *= scale;
    radius = std::clamp(radius, 0.f, std::min(b.x - a.x, b.y - a.y) * .5f);
    const float top_left = corners == Path_RoundCornersTopRight ? 0.f : radius;
    const float bottom = corners ? 0.f : radius;
    path->moveTo(a.x + top_left, a.y);
    path->lineTo(b.x - radius, a.y);
    path->quadTo(b.x, a.y, b.x, a.y + radius);
    path->lineTo(b.x, b.y - bottom);
    path->quadTo(b.x, b.y, b.x - bottom, b.y);
    path->lineTo(a.x + bottom, b.y);
    path->quadTo(a.x, b.y, a.x, b.y - bottom);
    path->lineTo(a.x, a.y + top_left);
    path->quadTo(a.x, a.y, a.x + top_left, a.y);
    path->close();
}
} // namespace

struct SouiCanvas::Impl {
    Ref<IRenderFactory> factory;
#ifndef _WIN32
    std::unique_ptr<SApplication> application;
#endif
    Ref<IRenderTarget> target;
    IRenderTarget* drawing_target = nullptr;
    std::map<std::tuple<Typeface, int, bool, bool>, std::unique_ptr<Ref<IFontS>>> fonts;
    std::map<std::pair<Color, int>, std::unique_ptr<Ref<IPenS>>> pens;
    std::map<int, std::vector<std::function<void()>>> overlays;
    std::vector<Point> path;
#ifdef _WIN32
    std::vector<HANDLE> embedded_fonts;
    HWND window = nullptr;
    bool direct2d = false;
    struct AcceleratedCanvas {
        Ref<IRenderFactory> factory;
        Ref<IRenderTarget> target;
        int width = 0, height = 0;
    };
    std::future<std::unique_ptr<AcceleratedCanvas>> prepared_canvas;
    bool fonts_registered[3]{};
    mutable std::vector<std::uint32_t> capture;
#else
    std::vector<int> embedded_fonts;
#endif
    int width = 0, height = 0, layer = 0;
    float scale = 1.f;
    float backdrop_scale = 1.f;
    Color backdrop = 0;
    Point backdrop_size{};
    Ref<IRenderTarget> backdrop_target;
    LONG pixel(float value) const { return static_cast<LONG>(std::lround(value * scale)); }
    RECT rect(Point a, Point b) const { return {pixel(a.x), pixel(a.y), pixel(b.x), pixel(b.y)}; }
    POINT point(Point p) const { return {pixel(p.x), pixel(p.y)}; }
    struct Light {
        Color color;
        int angle, aspect;
        std::unique_ptr<Ref<IBitmapS>> bitmap;
    };
    std::vector<Light> lights;
    // High-quality filtering keeps cached gradients and radial lights smooth
    // when their destination is larger than the cached sample image.
    static constexpr unsigned linear_sampling = EM_STRETCH | (static_cast<unsigned>(kHigh_FilterLevel) << 16);
#ifdef _WIN32
    std::map<std::tuple<Color, Color, int, int, int, int, bool>, std::unique_ptr<Ref<IBitmapS>>> gradients;
    IBitmapS* gradient(Color start, Color end, int width, int height, int radius, int corners, bool across) {
        const int w = radius ? std::min(width, 256) : across ? 128 : 1;
        const int h = radius ? std::min(height, 192) : across ? 1 : 128;
        // Keep the radii defined in destination pixels when the sample image
        // is smaller than a large panel.
        const auto key = std::tuple{start, end, radius ? width : 0, radius ? height : 0, radius, corners, across};
        if (const auto found = gradients.find(key); found != gradients.end()) return found->second->ptr;
        std::vector<std::uint32_t> pixels(static_cast<std::size_t>(w) * h);
        const int steps = across ? w : h;
        std::vector<Color> colors(steps);
        std::vector<std::uint32_t> opaque(steps);
        for (int i = 0; i < steps; ++i) {
            colors[i] = lerp_color(start, end, (i + .5f) / steps);
            opaque[i] = bitmap_color(colors[i]);
        }
        const float scale_x = static_cast<float>(width) / w;
        const float scale_y = static_cast<float>(height) / h;
        for (int y = 0; y < h; ++y) {
            const bool top = y < h / 2;
            const float dy = radius - (std::min(y, h - 1 - y) + .5f) * scale_y;
            auto* row = pixels.data() + static_cast<std::size_t>(y) * w;
            if (across) std::copy(opaque.begin(), opaque.end(), row);
            else std::fill_n(row, w, opaque[y]);
            if (dy <= 0 || (corners && !top)) continue;
            // Only the curved corners need a per-pixel coverage calculation.
            const int edge = std::min(w / 2, static_cast<int>(std::ceil(radius / scale_x)));
            for (int x = 0; x < edge; ++x) {
                const float dx = std::max(0.f, radius - (x + .5f) * scale_x);
                const float coverage = std::clamp(radius + .5f - std::hypot(dx, dy), 0.f, 1.f);
                if (coverage == 1.f) continue;
                const int opposite = w - 1 - x;
                if (corners != Path_RoundCornersTopRight)
                    row[x] = bitmap_color(fade_color(colors[across ? x : y], coverage));
                row[opposite] = bitmap_color(fade_color(colors[across ? opposite : y], coverage));
            }
        }
        auto bitmap = create_bitmap(w, h, pixels.data());
        if (!bitmap) return nullptr;
        if (gradients.size() == 64) gradients.clear();
        return gradients.emplace(key, std::move(bitmap)).first->second->ptr;
    }
#endif
    ~Impl() {
#ifdef _WIN32
        // Creating a swap chain can send synchronous messages to the HWND.
        // Even a close during the first frame must let those messages finish
        // before the SDL window is destroyed.
        if (prepared_canvas.valid()) {
            while (prepared_canvas.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
                MSG message;
                PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
            }
        }
#endif
        for (auto font : embedded_fonts) {
#ifdef _WIN32
            RemoveFontMemResourceEx(font);
#else
            close(font);
#endif
        }
    }
    void register_font(const unsigned char* bytes, std::size_t size, const char* filename = nullptr) {
#ifdef _WIN32
        (void)filename;
        DWORD count = 0;
        if (auto font = AddFontMemResourceEx(const_cast<unsigned char*>(bytes), static_cast<DWORD>(size), nullptr, &count))
            embedded_fonts.push_back(font);
#elif defined(JIANSSH_MOBILE)
        const auto& dir = font_cache_dir_storage();
        if (dir.empty() || !filename) return;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const auto path = (std::filesystem::path(dir) / filename).string();
        if (!std::filesystem::exists(path, ec) || std::filesystem::file_size(path, ec) != size) {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            if (out) out.write(reinterpret_cast<const char*>(bytes), static_cast<std::streamsize>(size));
        }
        AddFontResourceExA(path.c_str(), 0, nullptr);
#else
        (void)filename;
        // Fontconfig reopens this path lazily. Keeping the descriptor alive
        // also keeps the embedded fonts off the user's filesystem.
        const int fd = memfd_create("jianssh-font", MFD_CLOEXEC);
        if (fd < 0) return;
        std::size_t used = 0;
        while (used < size) {
            const auto count = write(fd, bytes + used, size - used);
            if (count <= 0) break;
            used += static_cast<std::size_t>(count);
        }
        char path[64];
        std::snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
        if (used == size && AddFontResourceExA(path, 0, nullptr)) embedded_fonts.push_back(fd);
        else close(fd);
#endif
    }
#ifdef _WIN32
    void prepare_frame_renderer(int width, int height) {
        if (!factory.ptr) {
            IObjRef* result = nullptr;
            if (!Render_Gdi_SCreateInstance(&result) || !result) throw std::runtime_error("无法初始化 SOUI 渲染器");
            factory.ptr = static_cast<IRenderFactory*>(result);
            return;
        }
        if (!prepared_canvas.valid() || prepared_canvas.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto prepared = prepared_canvas.get();
        if (!prepared || !prepared->target.ptr) return;
        if ((prepared->width != width || prepared->height != height) &&
            FAILED(prepared->target->Resize({width, height}))) return;

        // Retained workspace/input state lives above the canvas. Only resources
        // belonging to the old graphics device are replaced between frames.
        backdrop_target.reset();
        fonts.clear();
        pens.clear();
        lights.clear();
        gradients.clear();
        target.reset();
        factory.reset();
        factory.ptr = std::exchange(prepared->factory.ptr, nullptr);
        target.ptr = std::exchange(prepared->target.ptr, nullptr);
        this->width = width;
        this->height = height;
        direct2d = true;
    }
#endif
#ifndef _WIN32
    void register_all_fonts() {
        register_font(ui_sans, sizeof(ui_sans), "jianssh_ui_sans.ttf");
        register_font(mono_font, sizeof(mono_font), "jianssh_mono.ttf");
        register_font(ui_font, sizeof(ui_font), "jianssh_ui_cjk.ttf");
    }
#endif
    IFontS* font(Typeface face, float size, bool cjk = false, bool bold = false) {
        const int height = std::max(1, static_cast<int>(std::lround(size * scale * .93f)));
        auto key = std::tuple{face, height, cjk, bold};
        if (auto at = fonts.find(key); at != fonts.end()) return at->second->ptr;
        if (fonts.size() >= 128) fonts.clear();
#ifdef _WIN32
        const int font_index = cjk ? 2 : face == Typeface::Mono ? 1 : 0;
        if (!fonts_registered[font_index]) {
            fonts_registered[font_index] = true;
            if (cjk) register_font(ui_font, sizeof(ui_font));
            else if (face == Typeface::Mono) register_font(mono_font, sizeof(mono_font));
            else register_font(ui_sans, sizeof(ui_sans));
        }
#endif
        LOGFONT desc{};
        desc.lfHeight = -height;
        desc.lfCharSet = DEFAULT_CHARSET;
        desc.lfQuality = ANTIALIASED_QUALITY;
        desc.lfWeight = bold ? FW_BOLD : FW_NORMAL;
        const auto family = native_text(cjk ? "Droid Sans Fallback" : face == Typeface::Mono ? "DejaVu Sans Mono" : "DejaVu Sans");
        std::copy(family.begin(), family.end(), desc.lfFaceName);
        auto value = std::make_unique<Ref<IFontS>>();
        factory->CreateFont(&value->ptr, &desc);
        auto* result = value->ptr;
        fonts.emplace(key, std::move(value));
        return result;
    }
    void select(Typeface face, float size, bool cjk = false, bool bold = false) {
        auto* selected = font(face, size, cjk, bold);
        drawing_target->SelectObject(selected, nullptr);
    }
    template<class Callback>
    void text_runs(const NativeText& text, Callback callback) {
#ifdef _WIN32
        const auto cjk = [](wchar_t c) {
            return (c >= 0x2e80 && c <= 0x9fff) || (c >= 0xac00 && c <= 0xd7af) || (c >= 0xf900 && c <= 0xffef);
        };
        for (std::size_t start = 0; start < text.size();) {
            const bool fallback = cjk(text[start]);
            auto end = start + 1;
            while (end < text.size() && cjk(text[end]) == fallback) ++end;
            callback(text.data() + start, static_cast<int>(end - start), fallback);
            start = end;
        }
#else
        callback(text.data(), static_cast<int>(text.size()), false);
#endif
    }
    float measure(Typeface face, float size, std::string_view value) {
        if (value.empty()) return 0;
        const auto text = native_text(value);
        float width = 0;
        text_runs(text, [&](const TCHAR* run, int length, bool fallback) {
            select(face, size, fallback);
            SIZE bounds{};
            drawing_target->MeasureText(run, length, &bounds);
            width += bounds.cx;
        });
        return width / scale;
    }
    const char* fit_prefix(Typeface face, float size, std::string_view line, float limit) {
        const char* const start = line.data();
        const char* lo = start;
        const char* hi = start + line.size();
        // Probe at character boundaries. Avoid shaping every successively
        // longer prefix, which is especially expensive for the first frame.
        while (lo < hi) {
            const char* at = next_character(character_boundary(lo, lo + (hi - lo) / 2), hi);
            if (measure(face, size, {start, at}) <= limit) lo = at;
            else hi = character_boundary(lo, at - 1);
        }
        return lo;
    }
    IPenS* pen(Color color, float thickness) {
        const auto width = std::max(1, static_cast<int>(std::lround(thickness * scale)));
        const auto key = std::pair{color, width};
        if (const auto found = pens.find(key); found != pens.end()) return found->second->ptr;
        if (pens.size() == 256) pens.clear();
        auto value = std::make_unique<Ref<IPenS>>();
        drawing_target->CreatePen(PS_SOLID, color, width, &value->ptr);
        return pens.emplace(key, std::move(value)).first->second->ptr;
    }
    std::vector<TextLine> lines(Typeface face, float size, std::string_view text, float wrap) {
        std::vector<TextLine> result;
        do {
            auto line = text.substr(0, text.find('\n'));
            const bool more = line.size() < text.size();
            text.remove_prefix(line.size() + static_cast<unsigned>(more));
            float width = measure(face, size, line);
            while (!line.empty() && wrap > 0 && width > wrap) {
                const char* const end = line.data() + line.size();
                const char* cut = fit_prefix(face, size, line, wrap);
                if (cut == line.data()) cut = next_character(cut, end);
                auto prefix = line.substr(0, static_cast<std::size_t>(cut - line.data()));
                const auto space = prefix.find_last_of(' ');
                if (cut != end && space != std::string_view::npos && space != 0) prefix = prefix.substr(0, space);
                result.push_back({prefix, measure(face, size, prefix)});
                line.remove_prefix(prefix.size());
                while (!line.empty() && line.front() == ' ') line.remove_prefix(1);
                width = measure(face, size, line);
            }
            result.push_back({line, width});
            if (!more) break;
        } while (true);
        return result;
    }
    // Most drawing happens at layer zero. Keep that path allocation-free by
    // invoking the lambda directly; only deferred overlays need type erasure.
    template<class Callback>
    void draw(Callback&& command) {
        if (layer == 0) command();
        else overlays[layer].emplace_back(std::forward<Callback>(command));
    }
    bool uses_vector_paths() const {
#ifdef _WIN32
        return direct2d;
#else
        return false;
#endif
    }
    std::unique_ptr<Ref<IBitmapS>> create_bitmap(int width, int height, std::uint32_t* pixels) {
        auto bitmap = std::make_unique<Ref<IBitmapS>>();
        if (!factory->CreateBitmap(&bitmap->ptr) || !bitmap->ptr) return nullptr;
#ifdef _WIN32
        if (direct2d) {
            if (FAILED(Render_D2D_InitDevicePixels(bitmap->ptr, width, height, pixels))) return nullptr;
            return bitmap;
        }
#endif
        if (FAILED(bitmap->ptr->Init(width, height, pixels))) return nullptr;
        return bitmap;
    }
    IBitmapS* light(Color color, float rx, float ry, float angle, float dx, float dy) {
        const int angle_key = static_cast<int>(std::lround(angle * 100));
        const int aspect_key = static_cast<int>(std::lround(rx / ry * 32));
        for (const auto& entry : lights) if (entry.color == color && entry.angle == angle_key && entry.aspect == aspect_key) return entry.bitmap->ptr;
        constexpr int side = 192;
        std::vector<std::uint32_t> pixels(side * side);
        const float ca = std::cos(angle), sa = std::sin(angle);
        for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
            const float wx = (2.f * (x + .5f) / side - 1.f) * dx;
            const float wy = (2.f * (y + .5f) / side - 1.f) * dy;
            const float lx = (wx * ca + wy * sa) / rx;
            const float ly = (-wx * sa + wy * ca) / ry;
            const float falloff = std::max(0.f, 1.f - lx * lx - ly * ly);
            pixels[y * side + x] = bitmap_color(fade_color(color, falloff * falloff));
        }
        auto bitmap = create_bitmap(side, side, pixels.data());
        if (!bitmap) return nullptr;
        if (lights.size() >= 24) lights.erase(lights.begin());
        lights.push_back({color, angle_key, aspect_key, std::move(bitmap)});
        return lights.back().bitmap->ptr;
    }
};

void SouiCanvas::set_font_cache_dir(std::string dir) {
    font_cache_dir_storage() = std::move(dir);
}

SouiCanvas::SouiCanvas(SDL_Window* window) : impl_(std::make_unique<Impl>()) {
#ifndef _WIN32
    (void)window;
#ifndef JIANSSH_MOBILE
    const char* display = std::getenv("DISPLAY");
    if (!display || !*display)
        throw std::runtime_error("SOUI 需要可用的 X11 显示（Wayland 下请启用 XWayland）");
    // SwinX assumes that opening its default display succeeds. Report a
    // missing or inaccessible X server before calling into its renderer.
    auto* connection = xcb_connect(display, nullptr);
    const bool available = connection && !xcb_connection_has_error(connection);
    if (connection) xcb_disconnect(connection);
    if (!available) throw std::runtime_error("SOUI 无法打开 X11 显示");
#endif
    IObjRef* factory = nullptr;
    impl_->register_all_fonts();
    if (!Render_Gdi_SCreateInstance(&factory) || !factory) throw std::runtime_error("无法初始化 SOUI 渲染器");
    impl_->factory.ptr = static_cast<IRenderFactory*>(factory);
    impl_->application = std::make_unique<SApplication>(impl_->factory.ptr, GetModuleHandle(nullptr));
#else
    if (!window) return;
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) return;
    const HWND hwnd = impl_->window = info.info.win.window;
    try {
        impl_->prepared_canvas = std::async(std::launch::async, [hwnd] {
            auto prepared = std::make_unique<Impl::AcceleratedCanvas>();
            IObjRef* result = nullptr;
            if (!Render_D2D_SCreateInstance(&result) || !result) return prepared;
            prepared->factory.ptr = static_cast<IRenderFactory*>(result);
            RECT client{};
            GetClientRect(hwnd, &client);
            prepared->width = client.right;
            prepared->height = client.bottom;
            prepared->factory->CreateRenderTarget2(&prepared->target.ptr, hwnd);
            return prepared;
        });
    } catch (const std::system_error&) {
        // The initial GDI workspace is also the fallback if no worker is available.
    }
#endif
}
SouiCanvas::~SouiCanvas() { if (canvas == this) canvas = nullptr; }
SouiCanvas& SouiCanvas::current() { return *canvas; }

void SouiCanvas::begin(int width, int height, float scale) {
    canvas = this;
    auto& impl = *impl_;
    impl.scale = std::max(0.25f, scale);
#ifdef _WIN32
    impl.prepare_frame_renderer(width, height);
#endif
    if (!impl.target.ptr) {
        if (!impl.factory->CreateRenderTarget(&impl.target.ptr, width, height) || !impl.target.ptr)
            throw std::runtime_error("无法创建 SOUI 绘制缓冲区");
    } else if (width != impl.width || height != impl.height) {
        if (FAILED(impl.target->Resize({width, height}))) throw std::runtime_error("无法调整 SOUI 绘制缓冲区");
    }
    impl.width = width;
    impl.height = height;
    impl.drawing_target = impl.target.ptr;
    impl.drawing_target->BeginDraw();
    impl.drawing_target->SetAntiAlias(TRUE);
    const RECT bounds{0, 0, width, height};
    impl.drawing_target->ClearRect(&bounds, 0xff000000);
}
void SouiCanvas::end() {
    auto& impl = *impl_;
    for (auto& [depth, commands] : impl.overlays) for (auto& command : commands) command();
    impl.overlays.clear();
    impl.layer = 0;
    impl.target->EndDraw();
}
const void* SouiCanvas::pixels() const {
#ifdef _WIN32
    if (presents_directly()) {
        const auto width = impl_->width, height = impl_->height;
        if (width <= 0 || height <= 0) return nullptr;
        const HDC screen_dc = GetDC(nullptr);
        if (!screen_dc) return nullptr;
        const HDC memory_dc = CreateCompatibleDC(screen_dc);
        BITMAPINFO desc{};
        desc.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        desc.bmiHeader.biWidth = width;
        desc.bmiHeader.biHeight = -height;
        desc.bmiHeader.biPlanes = 1;
        desc.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        const auto bitmap = CreateDIBSection(screen_dc, &desc, DIB_RGB_COLORS, &bits, nullptr, 0);
        bool copied = false;
        if (bitmap && memory_dc) {
            const auto old = SelectObject(memory_dc, bitmap);
            if (old) {
                // Read the actual client image from the Direct2D target.
                // Screen capture is a fallback for targets without GDI access.
                const HDC rendered = impl_->target->GetDC(0);
                if (rendered) {
                    copied = BitBlt(memory_dc, 0, 0, width, height, rendered, 0, 0, SRCCOPY);
                    impl_->target->ReleaseDC(rendered, nullptr);
                }
                if (!copied) {
                    POINT origin{};
                    copied = ClientToScreen(impl_->window, &origin) &&
                        BitBlt(memory_dc, 0, 0, width, height, screen_dc, origin.x, origin.y, SRCCOPY);
                }
                if (copied) {
                    GdiFlush();
                    const auto* data = static_cast<const std::uint32_t*>(bits);
                    impl_->capture.assign(data, data + static_cast<std::size_t>(width) * height);
                }
                SelectObject(memory_dc, old);
            }
        }
        if (bitmap) DeleteObject(bitmap);
        if (memory_dc) DeleteDC(memory_dc);
        ReleaseDC(nullptr, screen_dc);
        return copied ? impl_->capture.data() : nullptr;
    }
#endif
    const auto* bitmap = static_cast<const IBitmapS*>(impl_->target->GetCurrentObject(OT_BITMAP));
    return bitmap ? bitmap->GetPixelBits() : nullptr;
}
bool SouiCanvas::presents_directly() const { return impl_->target.ptr && !impl_->target->IsOffscreen(); }
#ifdef _WIN32
bool SouiCanvas::present_window() const {
    if (presents_directly()) return true;
    const void* bits = pixels();
    if (!bits || !impl_->window) return false;
    const HDC dc = GetDC(impl_->window);
    if (!dc) return false;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width();
    info.bmiHeader.biHeight = -height();
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    const int rows = SetDIBitsToDevice(dc, 0, 0, width(), height(), 0, 0, 0, height(), bits, &info, DIB_RGB_COLORS);
    ReleaseDC(impl_->window, dc);
    return rows != 0;
}
#endif
const char* SouiCanvas::name() const {
#ifdef _WIN32
    return impl_->direct2d ? (presents_directly() ? "Direct2D" : "Direct2D offscreen") : "GDI";
#else
    return "Cairo";
#endif
}
int SouiCanvas::width() const { return impl_->width; }
int SouiCanvas::height() const { return impl_->height; }
void SouiCanvas::layer(int depth) { impl_->layer = depth; }

bool Canvas::BeginBackdrop(Point size, Color key) {
    auto& impl = *SouiCanvas::current().impl_;
    const RECT bounds{0, 0, impl.pixel(size.x), impl.pixel(size.y)};
    const bool same_size = size.x == impl.backdrop_size.x && size.y == impl.backdrop_size.y && impl.scale == impl.backdrop_scale;
#ifdef _WIN32
    if (impl.direct2d && impl.backdrop_target.ptr && (!same_size ||
            !Render_D2D_IsBackdropCompatible(impl.target.ptr, impl.backdrop_target.ptr))) {
        impl.backdrop_target.reset();
    }
#endif
    if (impl.backdrop_target.ptr && same_size && key == impl.backdrop) {
        if (SUCCEEDED(impl.target->BitBlt(&bounds, impl.backdrop_target.ptr, 0, 0, SRCCOPY))) return false;
        impl.backdrop_target.reset();
    }
    if (!impl.backdrop_target.ptr) {
#ifdef _WIN32
        if (impl.direct2d) {
            // If the driver can't allocate a compatible surface, draw straight
            // to the window rather than initialize a second Direct2D device.
            Render_D2D_CreateBackdrop(impl.target.ptr, bounds.right, bounds.bottom, &impl.backdrop_target.ptr);
        } else
#endif
        {
            impl.factory->CreateRenderTarget(&impl.backdrop_target.ptr, bounds.right, bounds.bottom);
        }
    } else if (!same_size) {
        if (FAILED(impl.backdrop_target->Resize({bounds.right, bounds.bottom}))) return true;
    }
    if (impl.backdrop_target.ptr) {
        impl.drawing_target = impl.backdrop_target.ptr;
        impl.drawing_target->BeginDraw();
        impl.drawing_target->ClearRect(&bounds, 0xff000000);
    }
    return true;
}
void Canvas::EndBackdrop(Point size, Color key) {
    auto& impl = *SouiCanvas::current().impl_;
    if (impl.drawing_target == impl.target.ptr) return;
    impl.drawing_target->EndDraw();
    impl.drawing_target = impl.target.ptr;
    const RECT bounds{0, 0, impl.pixel(size.x), impl.pixel(size.y)};
    if (SUCCEEDED(impl.target->BitBlt(&bounds, impl.backdrop_target.ptr, 0, 0, SRCCOPY))) {
        impl.backdrop = key;
        impl.backdrop_size = size;
        impl.backdrop_scale = impl.scale;
    } else impl.backdrop_target.reset();
}

void Canvas::AddRectFilled(Point a, Point b, Color color, float radius, int corners) {
    if (!(color >> 24) || b.x <= a.x || b.y <= a.y) return;
    auto& impl = *SouiCanvas::current().impl_;
    impl.draw([&impl, a, b, color, radius, corners] {
#ifdef _WIN32
        if (!corners && impl.direct2d) {
            const float rounding = std::clamp(radius, 0.f, std::min(b.x - a.x, b.y - a.y) * .5f) * impl.scale;
            Render_D2D_DrawRoundedSurface(impl.drawing_target, a.x * impl.scale, a.y * impl.scale, b.x * impl.scale, b.y * impl.scale, rounding, color, 0.f);
            return;
        }
#endif
        if ((corners || impl.uses_vector_paths()) && radius >= 1) {
            Ref<IPathS> path;
            Ref<IBrushS> brush;
            impl.factory->CreatePath(&path.ptr);
            rounded_path(path.ptr, a, b, radius, corners, impl.scale);
            impl.drawing_target->CreateSolidColorBrush(color, &brush.ptr);
            impl.drawing_target->SelectObject(brush.ptr, nullptr);
            impl.drawing_target->FillPath(path.ptr);
            impl.drawing_target->SelectDefaultObject(OT_BRUSH, nullptr);
            return;
        }
        const auto bounds = impl.rect(a, b);
        if (radius < 1) impl.drawing_target->FillSolidRect(&bounds, color);
        else {
            const auto rounding = impl.pixel(std::min(radius, std::min(b.x - a.x, b.y - a.y) * .5f));
            impl.drawing_target->FillSolidRoundRect(&bounds, {rounding, rounding}, color);
        }
    });
}
void Canvas::AddRect(Point a, Point b, Color color, float radius, int corners, float thickness) {
    if (!(color >> 24) || b.x <= a.x || b.y <= a.y) return;
    auto& impl = *SouiCanvas::current().impl_;
    impl.draw([&impl, a, b, color, radius, corners, thickness] {
#ifdef _WIN32
        if (!corners && impl.direct2d) {
            const float rounding = std::clamp(radius, 0.f, std::min(b.x - a.x, b.y - a.y) * .5f) * impl.scale;
            Render_D2D_DrawRoundedSurface(impl.drawing_target, a.x * impl.scale, a.y * impl.scale, b.x * impl.scale, b.y * impl.scale, rounding, color, thickness * impl.scale);
            return;
        }
#endif
        impl.drawing_target->SelectObject(impl.pen(color, thickness), nullptr);
        const auto bounds = impl.rect(a, b);
        if (radius < 1) impl.drawing_target->DrawRectangle(&bounds);
        else if (!corners && !impl.uses_vector_paths()) {
            const auto rounding = impl.pixel(std::min(radius, std::min(b.x - a.x, b.y - a.y) * .5f));
            impl.drawing_target->DrawRoundRect(&bounds, {rounding, rounding});
        } else {
            Ref<IPathS> path;
            impl.factory->CreatePath(&path.ptr);
            rounded_path(path.ptr, a, b, radius, corners, impl.scale);
            impl.drawing_target->DrawPath(path.ptr, nullptr);
        }
        impl.drawing_target->SelectDefaultObject(OT_PEN, nullptr);
    });
}
void Canvas::AddLine(Point a, Point b, Color color, float thickness) {
#ifdef _WIN32
    auto& impl = *SouiCanvas::current().impl_;
    if (impl.direct2d) {
        if (!(color >> 24)) return;
        impl.draw([&impl, a, b, color, thickness] {
            Render_D2D_DrawSegment(impl.drawing_target, a.x, a.y, b.x, b.y, color, thickness);
        });
        return;
    }
#endif
    const Point points[]{a, b};
    AddPolyline(points, 2, color, 0, thickness);
}
void Canvas::AddCircleFilled(Point p, float radius, Color color, int) {
    if (!(color >> 24) || radius <= 0) return;
    auto& impl = *SouiCanvas::current().impl_;
    const RECT bounds = impl.rect({p.x - radius, p.y - radius}, {p.x + radius, p.y + radius});
    impl.draw([&impl, bounds, color] { impl.drawing_target->FillSolidEllipse(&bounds, color); });
}
void Canvas::AddCircle(Point p, float radius, Color color, int, float thickness) {
    if (!(color >> 24) || radius <= 0) return;
    auto& impl = *SouiCanvas::current().impl_;
    const RECT bounds = impl.rect({p.x - radius, p.y - radius}, {p.x + radius, p.y + radius});
    impl.draw([&impl, bounds, color, thickness] {
        impl.drawing_target->SelectObject(impl.pen(color, thickness), nullptr);
        impl.drawing_target->DrawEllipse(&bounds);
        impl.drawing_target->SelectDefaultObject(OT_PEN, nullptr);
    });
}
void Canvas::AddTriangleFilled(Point a, Point b, Point c, Color color) {
    const Point points[]{a, b, c};
    AddConvexPolyFilled(points, 3, color);
}
void Canvas::AddQuadFilled(Point a, Point b, Point c, Point d, Color color) {
    const Point points[]{a, b, c, d};
    AddConvexPolyFilled(points, 4, color);
}
void Canvas::AddConvexPolyFilled(const Point* points, int count, Color color) {
    if (!(color >> 24) || count < 3) return;
    auto& impl = *SouiCanvas::current().impl_;
    std::vector<POINT> vertices(count);
    std::transform(points, points + count, vertices.begin(), [&impl](Point p) { return impl.point(p); });
    impl.draw([&impl, vertices = std::move(vertices), color]() mutable {
        Ref<IBrushS> brush;
        impl.drawing_target->CreateSolidColorBrush(color, &brush.ptr);
        impl.drawing_target->SelectObject(brush.ptr, nullptr);
        impl.drawing_target->FillPolygon(vertices.data(), vertices.size());
        impl.drawing_target->SelectDefaultObject(OT_BRUSH, nullptr);
    });
}
void Canvas::AddPolyline(const Point* points, int count, Color color, int flags, float thickness) {
    if (!(color >> 24) || count < 2) return;
    auto& impl = *SouiCanvas::current().impl_;
#ifdef _WIN32
    if (impl.direct2d) {
        std::vector<Point> vertices(points, points + count);
        impl.draw([&impl, vertices = std::move(vertices), color, flags, thickness] {
            Ref<IPathS> path;
            impl.factory->CreatePath(&path.ptr);
            path->beginFigure(vertices.front().x, vertices.front().y, FALSE);
            for (std::size_t i = 1; i < vertices.size(); ++i) path->lineTo(vertices[i].x, vertices[i].y);
            path->endFigure((flags & Path_Closed) != 0);
            path->close();
            impl.drawing_target->SelectObject(impl.pen(color, thickness), nullptr);
            impl.drawing_target->DrawPath(path.ptr, nullptr);
            impl.drawing_target->SelectDefaultObject(OT_PEN, nullptr);
        });
        return;
    }
#endif
    std::vector<POINT> vertices(count);
    std::transform(points, points + count, vertices.begin(), [&impl](Point p) { return impl.point(p); });
    if (flags & Path_Closed) vertices.push_back(vertices.front());
    impl.draw([&impl, vertices = std::move(vertices), color, thickness]() mutable {
        impl.drawing_target->SelectObject(impl.pen(color, thickness), nullptr);
        impl.drawing_target->DrawLines(vertices.data(), vertices.size());
        impl.drawing_target->SelectDefaultObject(OT_PEN, nullptr);
    });
}
void Canvas::PathArcTo(Point center, float radius, float start, float stop, int segments) {
    auto& path = SouiCanvas::current().impl_->path;
    segments = segments > 0 ? segments : 12;
    for (int i = 0; i <= segments; ++i) {
        const float angle = start + (stop - start) * i / segments;
        path.push_back({center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
    }
}
void Canvas::PathStroke(Color color, int flags, float thickness) {
    auto& path = SouiCanvas::current().impl_->path;
    AddPolyline(path.data(), static_cast<int>(path.size()), color, flags, thickness);
    path.clear();
}
void Canvas::Gradient(Point a, Point b, Color start, Color end, float radius, int corners, bool diagonal) {
    if (!((start | end) >> 24) || b.x <= a.x || b.y <= a.y) return;
    auto& impl = *SouiCanvas::current().impl_;
    impl.draw([&impl, a, b, start, end, radius, corners, diagonal] {
        const RECT bounds = impl.rect(a, b);
#ifdef _WIN32
        // Both Win32 renderers can composite premultiplied bitmap stops.
        // This also preserves transparency on drivers that ignore stop alpha.
        const bool across = diagonal && bounds.right - bounds.left > 2 * (bounds.bottom - bounds.top);
        const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
        if (width <= 0 || height <= 0) return;
        const int rounding = std::clamp<int>(impl.pixel(radius), 0, std::min(width, height) / 2);
        auto* bitmap = impl.gradient(start, end, width, height, rounding, corners, across);
        if (!bitmap) return;
        const RECT source{0, 0, static_cast<LONG>(bitmap->Width()), static_cast<LONG>(bitmap->Height())};
        impl.drawing_target->DrawBitmapEx(&bounds, bitmap, &source, impl.linear_sampling, 255);
#else
        const LONG rounding = impl.pixel(std::max(0.f, std::min(radius, std::min(b.x - a.x, b.y - a.y) * .5f)));
        const GradientItem stops[]{{start, 0}, {end, 1}};
        GradientInfo info{};
        info.type = linear;
        // Cairo's repeated diagonal gradient wraps at the corners.
        info.angle = diagonal && bounds.right - bounds.left > 2 * (bounds.bottom - bounds.top) ? 0.f : 90.f;
        const LONG corner = 2 * rounding;
        if (!corners) impl.drawing_target->DrawGradientRectEx(&bounds, {corner, corner}, stops, 2, &info, 255);
        else {
            Ref<IPathS> path;
            impl.factory->CreatePath(&path.ptr);
            rounded_path(path.ptr, a, b, radius, corners, impl.scale);
            impl.drawing_target->PushClipPath(path.ptr, RGN_AND, TRUE);
            impl.drawing_target->DrawGradientRectEx(&bounds, {0, 0}, stops, 2, &info, 255);
            impl.drawing_target->PopClip();
        }
#endif
    });
}
void Canvas::RadialLight(Point center, float rx, float ry, float angle, Color color) {
    if (!(color >> 24) || rx <= 1 || ry <= 1) return;
    auto& impl = *SouiCanvas::current().impl_;
    impl.draw([&impl, center, rx, ry, angle, color] {
        const float ca = std::cos(angle), sa = std::sin(angle);
        const float dx = std::hypot(rx * ca, ry * sa), dy = std::hypot(rx * sa, ry * ca);
        auto* bitmap = impl.light(color, rx, ry, angle, dx, dy);
        if (!bitmap) return;
        const RECT source{0, 0, static_cast<LONG>(bitmap->Width()), static_cast<LONG>(bitmap->Height())};
        const auto bounds = impl.rect({center.x - dx, center.y - dy}, {center.x + dx, center.y + dy});
        impl.drawing_target->DrawBitmapEx(&bounds, bitmap, &source, impl.linear_sampling, 255);
    });
}
void Canvas::PushClipRect(Point a, Point b, bool intersect) {
    auto& impl = *SouiCanvas::current().impl_;
    const RECT bounds = impl.rect(a, {std::max(a.x, b.x), std::max(a.y, b.y)});
    impl.draw([&impl, bounds, intersect] { impl.drawing_target->PushClipRect(&bounds, intersect ? RGN_AND : RGN_COPY); });
}
void Canvas::PopClipRect() {
    auto& impl = *SouiCanvas::current().impl_;
    impl.draw([&impl] { impl.drawing_target->PopClip(); });
}
void Canvas::AddText(Point p, Color color, const char* text, const char* end) {
    const auto* font = widgets::GetFont();
    AddText(font, font->size, p, color, text, end);
}
void Canvas::AddText(const Font* font, float size, Point p, Color color, const char* text, const char* end,
                     float wrap, const Tint* clip, bool bold) {
    if (!text || !(color >> 24)) return;
    auto& impl = *SouiCanvas::current().impl_;
    const auto face = font->face;
    if (clip) PushClipRect({clip->x, clip->y}, {clip->z, clip->w});
    const std::string_view value(text, end ? static_cast<std::size_t>(end - text) : std::strlen(text));
    const auto emit = [&](Point origin, std::string_view line) {
        if (line.empty()) return;
        impl.draw([&impl, face, size, origin, color, bold, line = native_text(line)] {
            impl.drawing_target->SetTextColor(color);
            auto x = impl.pixel(origin.x);
            const auto y = impl.pixel(origin.y);
            impl.text_runs(line, [&](const TCHAR* run, int length, bool fallback) {
                impl.select(face, size, fallback, bold);
#ifdef _WIN32
                if (impl.direct2d) {
                    RECT bounds{x, y, x + 10000, y + 10000};
                    impl.drawing_target->DrawText(run, length, &bounds, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
                } else {
                    impl.drawing_target->TextOut(x, y, run, length);
                }
#else
                impl.drawing_target->TextOut(x, y, run, length);
#endif
#ifdef _WIN32
                if (run + length < line.data() + line.size()) {
                    SIZE bounds{};
                    impl.drawing_target->MeasureText(run, length, &bounds);
                    x += bounds.cx;
                }
#endif
            });
            impl.drawing_target->SelectDefaultObject(OT_FONT, nullptr);
        });
    };
    if (wrap <= 0 && value.find('\n') == std::string_view::npos) emit(p, value);
    else for (const auto& line : impl.lines(face, size, value, wrap)) {
        emit(p, line.text);
        p.y += size;
    }
    if (clip) PopClipRect();
}

Point Font::measure(float font_size, float limit, float wrap, const char* text, const char* end, const char** remaining) const {
    if (!end) end = text + std::strlen(text);
    auto& impl = *SouiCanvas::current().impl_;
    float width = 0;
    unsigned lines = 1;
    auto prefix = std::string_view(text, end);
    if (wrap > 0 || prefix.find('\n') != std::string_view::npos) {
        auto layout = impl.lines(face, font_size, prefix, wrap);
        for (const auto& line : layout) width = std::max(width, line.width);
        lines = static_cast<unsigned>(layout.size());
    } else {
        width = impl.measure(face, font_size, prefix);
        if (remaining && width > limit) {
            end = impl.fit_prefix(face, font_size, prefix, limit);
            width = impl.measure(face, font_size, std::string_view(text, end));
        }
    }
    if (remaining) *remaining = end;
    return {width, lines * font_size};
}
} // namespace jianssh::ui
