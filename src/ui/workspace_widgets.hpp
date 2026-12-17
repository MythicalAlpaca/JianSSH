#pragma once
// Reusable token-driven Liquid Glass UI primitives shared by every workspace
// component (sidebar, home, session chrome, terminal, SFTP files, modals).

#include "workspace_state.hpp"
#include <string>

namespace jianssh::ui {

// Visual weight of a button: primary commands wear the system accent, danger
// actions wear destructive red, quiet actions wear only a tinted hover.
enum class ButtonKind { Secondary, Primary, Danger, Quiet };

class UiKit {
public:
    explicit UiKit(MotionThemeState& ui_state) : ui_(ui_state) {}

    void button_depth(float rounding, float hover, float press, ButtonKind kind);
    bool button(const char* label_text, const Point& size, const char* id, ButtonKind kind = ButtonKind::Secondary);
    bool small_button(const char* label_text, const char* id);
    bool icon_button(NavIcon icon, const char* tooltip, const char* id, float size = layout.icon_button_size);
    bool pill_chip(const char* label_text, bool* value, const char* id, float height = layout.chip_height);
    bool selectable(const char* label_text, bool selected, int flags, const Point& size, const char* id, bool draw_selected_bg = true);

    void begin_frame_widget(const char* id);
    void end_frame_widget(const char* id);
    bool checkbox(const char* label_text, bool* value, const char* id);

    bool begin_glass_context_menu(const char* id = nullptr);
    bool begin_glass_popup(const char* id);
    void end_glass_popup();
    bool glass_menu_item(const char* label_text, const char* shortcut = nullptr, bool enabled = true, bool danger = false);

    bool search_field(const char* hint, char* buffer, std::size_t capacity, const char* id);
    [[nodiscard]] float segmented_width(const char* const* labels, int count) const;
    int segmented(const char* id, const char* const* labels, int count, int selected, float* out_width = nullptr);
    bool toggle(const char* label_text, bool* value, const char* id);

    void draw_avatar(Point pos, float size, const std::string& name, std::uint64_t id) const;
    void draw_brand_icon(Point pos, float size) const;
    void draw_glass_progress_bar(float ratio, float width, float height, const char* overlay) const;

    // Visual hierarchy helpers driven by tokens & semantic theme fields.
    void label(const char* text) const;
    void label(const std::string& text) const;
    void required_label(const char* text, bool required = true) const;
    void required_legend() const;
    void section_header(const char* title, const char* badge = nullptr) const;
    [[nodiscard]] float measure_badge_width(const char* text) const;
    void draw_badge(Canvas* dl, Point pos, const char* text, Color bg, Color fg, Color border = 0) const;
    void hairline_divider(float top_gap = 2.f, float bottom_gap = 4.f) const;
    void serial_error(const char* id, const std::string& text) const;

    // Modal sheet chrome & transition helpers.
    bool modal_sheet_header(const char* title, bool allow_close = true);
    void begin_modal();
    float modal_progress();
    float modal_alpha();
    void constrain_modal(float desired_width);
    void clamp_modal_to_viewport();
    [[nodiscard]] float modal_body_height(float desired) const;
    void begin_modal_body(float height);
    void end_modal_body();
    [[nodiscard]] float confirmation_width(float content, float limit) const;
    void constrain_confirmation(float content, float limit, float progress);
    void begin_confirmation_body();
    [[nodiscard]] float confirmation_buttons(const char* first, const char* second = nullptr) const;
    [[nodiscard]] float confirmation_buttons_3(const char* first, const char* second, const char* third) const;
    void confirmation_note(const char* text, Color color) const;
    [[nodiscard]] float footer_pair_width(float desired) const;
    void apply_modal_offset(float alpha);

private:
    static std::string first_glyph(const std::string& text);
    MotionThemeState& ui_;
};

} // namespace jianssh::ui
