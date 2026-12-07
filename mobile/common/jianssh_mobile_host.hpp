#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace jianssh::mobile {

struct PickerResult {
    std::string path;
    std::string error;
};

class MobileHost {
public:
    MobileHost(const std::string& data_dir, const std::string& cache_dir, float density);
    ~MobileHost();
    MobileHost(const MobileHost&) = delete;
    MobileHost& operator=(const MobileHost&) = delete;

    void set_clipboard_handlers(std::function<std::string()> get_fn,
                                std::function<void(std::string_view)> set_fn);
    void set_key_file_picker_handler(std::function<PickerResult()> handler);
    void set_system_dark(bool dark);

    // Physical surface dimensions in pixels and display density.
    void resize(int width_px, int height_px, float density);
    void adjust_scale(float factor);
    int logical_width() const;
    int logical_height() const;

    // Input events in physical pixels (host converts to logical SOUI coordinates).
    void pointer_move_px(float x_px, float y_px);
    void pointer_button_px(int button, bool down, float x_px, float y_px, bool double_click = false);
    void pointer_scroll(float delta_lines);
    void key_input(int key, bool down, bool repeat, bool ctrl, bool shift, bool alt, bool super_key);
    void text_input(std::string_view utf8);
    void text_editing(std::string_view utf8);
    void focus_changed(bool focused);

    // Ticks backend controller, renders one SOUI frame at logical_width x logical_height,
    // and writes RGBA8888 pixels into dst (must be at least logical_height * dst_stride_bytes).
    bool render_rgba(std::uint8_t* dst, int dst_width, int dst_height, int dst_stride_bytes);

    bool want_text_input() const;
    bool terminal_input_active() const;
    bool input_pending() const;
    const char* renderer_name() const;
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jianssh::mobile
