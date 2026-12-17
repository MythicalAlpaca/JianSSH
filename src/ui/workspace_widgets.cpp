#include "workspace_widgets.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <cmath>

namespace jianssh::ui {

void UiKit::button_depth(float rounding, float hover, float press, ButtonKind kind) {
    const auto& theme = ui_.theme;
    const Point raw_a = widgets::GetItemRectMin(), raw_b = widgets::GetItemRectMax();
    const float squish = std::clamp(press * 1.15f, -0.6f, 1.5f);
    const float lift = hover * 0.8f * (1.f - std::clamp(press, 0.f, 1.f));
    const Point a(raw_a.x + squish, raw_a.y + squish * 0.75f - lift);
    const Point b(raw_b.x - squish, raw_b.y - squish * 0.75f - lift);
    const float r = std::min(rounding, std::min(b.x - a.x, b.y - a.y) * 0.5f);
    auto* dl = widgets::GetWindowDrawList();
    if (kind == ButtonKind::Quiet) {
        if (hover > 0.01f) {
            draw_gradient_rounded_rect(dl, a, b, fade_color(theme.accent, 0.16f * hover),
                                       fade_color(theme.accent, 0.06f * hover), r);
            draw_glass_rim(dl, a, b, r, fade_color(theme.accent_hover, 0.46f * hover),
                           fade_color(theme.accent, 0.18f * hover), tokens.control.border_thin, 0, hover * 0.4f, 80.f);
        }
        return;
    }
    const bool vibrant = kind == ButtonKind::Primary || kind == ButtonKind::Danger;
    dl->AddRectFilled(Point(a.x, a.y + 1.8f), Point(b.x, b.y + 3.2f),
                      fade_color(vibrant ? (kind == ButtonKind::Primary ? theme.accent : theme.danger) : theme.shadow,
                                 vibrant ? (0.24f + 0.14f * hover) : (theme.dark ? 0.34f : 0.15f)),
                      r + 0.8f);
    if (hover > 0.02f) {
        const Color glow = kind == ButtonKind::Primary ? theme.accent_hover
                           : (kind == ButtonKind::Danger ? theme.danger : theme.glass_rim_top);
        dl->AddRect(Point(a.x - 1.f, a.y - 1.f), Point(b.x + 1.f, b.y + 1.f),
                    fade_color(glow, (vibrant ? 0.34f : (theme.dark ? 0.24f : 0.36f)) * hover), r + 1.f, 0, 1.4f);
    }
    const float sheen_alpha = vibrant ? (0.38f + 0.16f * hover) : (theme.dark ? 0.20f + 0.14f * hover : 0.72f + 0.18f * hover);
    draw_glass_sheen(dl, a, b, r, fade_color(rgba(255, 255, 255, 255), sheen_alpha), 14.f, 0.32f);
    const Color rim_tl = vibrant ? fade_color(rgba(255, 255, 255, 255), 0.68f + 0.20f * hover)
                                 : (theme.dark ? lerp_color(theme.glass_rim_top, rgba(255, 255, 255, 255), 0.28f * hover)
                                               : rgba(255, 255, 255, 252));
    const Color rim_mid = vibrant ? fade_color(rgba(255, 255, 255, 255), 0.22f)
                                  : fade_color(theme.border, theme.dark ? 0.48f : 0.55f);
    const Color rim_br = vibrant ? fade_color(rgba(190, 236, 255, 255), 0.38f + 0.18f * hover)
                                 : theme.glass_rim_bottom;
    draw_fresnel_rim(dl, a, b, r, rim_tl, rim_mid, rim_br, 1.05f, hover * 0.55f, 90.f);
    if (widgets::IsItemFocused() && widgets::GetIO().NavActive)
        dl->AddRect(Point(a.x - 1.5f, a.y - 1.5f), Point(b.x + 1.5f, b.y + 1.5f),
                    fade_color(theme.accent, 0.75f), r + 1.5f, 0, tokens.control.border_focus);
}

bool UiKit::button(const char* label_text, const Point& size, const char* id, ButtonKind kind) {
    const auto& theme = ui_.theme;
    const auto hs = ui_.hover_anim.state(id, ui_.now, ui_.reduced_motion);
    const float f = hs.hover;
    Color base = theme.button, hover = lerp_color(theme.button, theme.button_hovered, f), active = theme.button_active;
    Color text_color = theme.text;
    if (kind == ButtonKind::Primary) {
        base = fade_color(theme.accent, 0.90f);
        hover = fade_color(lerp_color(theme.accent, theme.accent_hover, 0.55f + 0.45f * f), 0.96f);
        active = theme.accent_active;
        text_color = theme.on_accent;
    } else if (kind == ButtonKind::Danger) {
        base = fade_color(theme.danger, 0.88f);
        hover = fade_color(lerp_color(theme.danger, rgba(255, 126, 120, 255), f), 0.94f);
        active = lerp_color(theme.danger, rgba(180, 30, 24, 255), 0.55f);
        text_color = theme.on_accent;
    } else if (kind == ButtonKind::Quiet) {
        base = rgba(0, 0, 0, 0);
        hover = fade_color(theme.accent, 0.10f * f);
        active = fade_color(theme.accent, 0.18f);
        text_color = theme.accent_text;
    }
    const float eff_h = size.y > 1.f ? size.y : widgets::GetFrameHeight();
    const float r = eff_h * 0.5f;
    widgets::PushStyleVar(widgets::StyleVar_FrameRounding, r);
    widgets::PushStyleColor(widgets::Col_Text, tone(text_color));
    widgets::PushStyleColor(widgets::Col_Button, tone(lerp_color(base, hover, f * 0.65f)));
    widgets::PushStyleColor(widgets::Col_ButtonHovered, tone(hover));
    widgets::PushStyleColor(widgets::Col_ButtonActive, tone(active));
    const bool pressed = widgets::Button(label_text, size);
    button_depth(r, f, hs.press, kind);
    widgets::PopStyleColor(4);
    widgets::PopStyleVar();
    ui_.hover_anim.observe(id, widgets::IsItemHovered(), ui_.now, ui_.reduced_motion, widgets::IsItemActive());
    return pressed;
}

bool UiKit::small_button(const char* label_text, const char* id) {
    const auto& theme = ui_.theme;
    const auto hs = ui_.hover_anim.state(id, ui_.now, ui_.reduced_motion);
    const float f = hs.hover;
    const float r = tokens.space.lg;
    widgets::PushStyleColor(widgets::Col_Button, tone(lerp_color(theme.button, theme.button_hovered, f * 0.65f)));
    widgets::PushStyleColor(widgets::Col_ButtonHovered, tone(lerp_color(theme.button, theme.button_hovered, f)));
    widgets::PushStyleColor(widgets::Col_ButtonActive, tone(theme.button_active));
    widgets::PushStyleVar(widgets::StyleVar_FrameRounding, r);
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(10.f, 3.f));
    const bool pressed = widgets::Button(label_text);
    button_depth(r, f, hs.press, ButtonKind::Secondary);
    widgets::PopStyleVar(2);
    widgets::PopStyleColor(3);
    ui_.hover_anim.observe(id, widgets::IsItemHovered(), ui_.now, ui_.reduced_motion, widgets::IsItemActive());
    return pressed;
}

bool UiKit::icon_button(NavIcon icon, const char* tooltip, const char* id, float size) {
    const auto& theme = ui_.theme;
    const auto hs = ui_.hover_anim.state(id, ui_.now, ui_.reduced_motion);
    const float f = hs.hover;
    const Point pos = widgets::GetCursorScreenPos();
    widgets::PushID(id);
    const bool clicked = widgets::InvisibleButton("##ibtn", Point(size, size));
    const bool hov = widgets::IsItemHovered();
    const bool act = widgets::IsItemActive();
    widgets::PopID();
    ui_.hover_anim.observe(id, hov, ui_.now, ui_.reduced_motion, act);
    const float squish = std::clamp(hs.press * 1.1f, -0.5f, 1.2f);
    const float lift = f * 0.7f * (1.f - std::clamp(hs.press, 0.f, 1.f));
    const Point a(pos.x + squish, pos.y + squish - lift);
    const Point b(pos.x + size - squish, pos.y + size - squish - lift);
    const float r = (b.y - a.y) * 0.5f;
    auto* dl = widgets::GetWindowDrawList();
    const float alpha_mul = widgets::GetStyle().Alpha;
    dl->AddRectFilled(Point(a.x, a.y + 1.5f), Point(b.x, b.y + 2.5f),
                      fade_color(theme.shadow, (theme.dark ? 0.30f : 0.15f) * alpha_mul), r);
    draw_gradient_rounded_rect(dl, a, b,
                               fade_color(lerp_color(theme.button, theme.button_hovered, f), alpha_mul),
                               fade_color(lerp_color(theme.frame_bg, theme.button_hovered, f * 0.7f), alpha_mul), r);
    draw_fresnel_rim(dl, a, b, r,
                     fade_color(theme.dark ? theme.glass_rim_top : rgba(255, 255, 255, 255), (0.80f + 0.20f * f) * alpha_mul),
                     fade_color(theme.border, 0.45f * alpha_mul),
                     fade_color(theme.glass_rim_bottom, 0.85f * alpha_mul), tokens.control.border_thin, f * 0.5f, 64.f);
    const Color ic = fade_color(lerp_color(theme.muted, theme.ink, 0.55f + 0.45f * f), alpha_mul);
    draw_nav_icon(dl, Point((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), size * 0.48f, icon, ic);
    if (hov && tooltip && *tooltip) widgets::SetTooltip("%s", tooltip);
    return clicked;
}

bool UiKit::pill_chip(const char* label_text, bool* value, const char* id, float height) {
    const auto& theme = ui_.theme;
    const auto hs = ui_.hover_anim.state(id, ui_.now, ui_.reduced_motion);
    const float f = hs.hover;
    const bool on = *value;
    const float text_w = widgets::CalcTextSize(label_text).x;
    const float w = text_w + 28.f;
    const Point pos = widgets::GetCursorScreenPos();
    widgets::PushID(id);
    const bool clicked = widgets::InvisibleButton("##chip", Point(w, height));
    if (clicked) *value = !*value;
    const bool hov = widgets::IsItemHovered();
    const bool act = widgets::IsItemActive();
    widgets::PopID();
    ui_.hover_anim.observe(id, hov, ui_.now, ui_.reduced_motion, act);
    const Point b(pos.x + w, pos.y + height);
    const float r = height * 0.5f;
    auto* dl = widgets::GetWindowDrawList();
    if (on) draw_jelly_pill(dl, pos, b, r, 0.f, 0.f, theme, true, 1.f, 0.f);
    else draw_glass_well(dl, pos, b, r, theme, f, false);
    const Point dot_c(pos.x + 10.5f, pos.y + height * 0.5f);
    dl->AddCircleFilled(dot_c, tokens.control.dot_radius, on ? theme.accent_text : fade_color(theme.muted, 0.55f), 12);
    dl->AddText(Point(pos.x + 17.5f, pos.y + (height - widgets::GetFontSize()) * 0.5f),
                on ? theme.ink : lerp_color(theme.muted, theme.ink, 0.45f * f), label_text);
    return clicked;
}

bool UiKit::selectable(const char* label_text, bool selected, int flags, const Point& size, const char* id, bool draw_selected_bg) {
    const auto& theme = ui_.theme;
    const std::uint64_t key = anim_key(id);
    const float f = ui_.hover_anim.factor(key, ui_.now, ui_.reduced_motion);
    const bool visible = label_text[0] != '#';
    widgets::PushStyleColor(widgets::Col_Header, rgba(0, 0, 0, 0));
    widgets::PushStyleColor(widgets::Col_HeaderHovered, rgba(0, 0, 0, 0));
    widgets::PushStyleColor(widgets::Col_HeaderActive, rgba(0, 0, 0, 0));
    const bool compact = visible && size.x > 0.f;
    if (compact) {
        widgets::PushStyleVar(widgets::StyleVar_ItemSpacing, Point(0, 0));
        widgets::PushStyleVar(widgets::StyleVar_SelectableTextAlign, Point(0.f, 0.5f));
    }
    widgets::PushID(id);
    const bool pressed = widgets::Selectable("##sel", selected, flags, size);
    widgets::PopID();
    if (compact) widgets::PopStyleVar(2);
    widgets::PopStyleColor(3);
    if (visible) {
        const Point a = widgets::GetItemRectMin(), b = widgets::GetItemRectMax();
        const float width = std::max(1.f, b.x - a.x);
        const float rounding = std::min(15.f, (b.y - a.y) * 0.5f);
        auto* dl = widgets::GetWindowDrawList();
        if (selected && draw_selected_bg) {
            draw_jelly_pill(dl, a, b, rounding, 0.f, 0.f, theme, true);
        } else if (!selected && f > 0.01f) {
            const float hover_fill = theme.dark ? tokens.elevation.hover_fill_dark : tokens.elevation.hover_fill_light;
            dl->AddRectFilled(a, b, fade_color(theme.ink, hover_fill * f), rounding);
            draw_glass_rim(dl, a, b, rounding, fade_color(theme.glass_rim_top, 0.40f * f),
                           fade_color(theme.glass_rim_bottom, 0.28f * f), 0.95f, 0, f * 0.4f, 80.f);
        }
        const float inset = 13.f;
        if (widgets::GetFont()) {
            const std::string shown = elide(widgets::GetFont(), widgets::GetFontSize(), label_text, std::max(10.f, width - inset * 2.f));
            const float item_height = std::max(widgets::GetFontSize(), b.y - a.y);
            dl->AddText(Point(a.x + inset, a.y + (item_height - widgets::GetFontSize()) * 0.5f),
                        selected ? theme.ink : lerp_color(theme.muted, theme.ink, 0.65f + 0.35f * f), shown.c_str());
        }
    }
    ui_.hover_anim.observe(key, widgets::IsItemHovered(), ui_.now, ui_.reduced_motion);
    return pressed;
}

void UiKit::begin_frame_widget(const char* id) {
    const auto& theme = ui_.theme;
    const float f = ui_.hover_anim.factor(id, ui_.now, ui_.reduced_motion);
    widgets::PushStyleColor(widgets::Col_FrameBg, tone(lerp_color(theme.frame_bg, theme.frame_hovered, f)));
    widgets::PushStyleColor(widgets::Col_FrameBgHovered, tone(lerp_color(theme.frame_bg, theme.frame_hovered, f)));
    widgets::PushStyleColor(widgets::Col_FrameBgActive, tone(lerp_color(theme.frame_hovered, theme.frame_active, f)));
}

void UiKit::end_frame_widget(const char* id) {
    const auto& theme = ui_.theme;
    const bool hovered_item = widgets::IsItemHovered();
    const bool active_item = widgets::IsItemActive();
    const float f = ui_.hover_anim.factor(id, ui_.now, ui_.reduced_motion);
    const Point a = widgets::GetItemRectMin(), b = widgets::GetItemRectMax();
    const float h = b.y - a.y;
    const float r = h > 44.f ? tokens.radius.lg : std::min(layout.frame_rounding, h * 0.5f);
    auto* dl = widgets::GetWindowDrawList();
    if (active_item) {
        dl->AddRect(Point(a.x - 1.f, a.y - 1.f), Point(b.x + 1.f, b.y + 1.f),
                    fade_color(theme.accent, 0.82f), r + 1.f, 0, tokens.control.border_focus);
    } else {
        draw_fresnel_rim(dl, a, b, r,
                         fade_color(theme.border, theme.dark ? 0.78f : 0.85f),
                         fade_color(theme.border, 0.36f),
                         fade_color(theme.glass_rim_top, theme.dark ? 0.52f : 0.88f),
                         tokens.control.border_thin, f * 0.45f, 96.f);
    }
    ui_.hover_anim.observe(id, hovered_item, ui_.now, ui_.reduced_motion);
    widgets::PopStyleColor(3);
}

bool UiKit::checkbox(const char* label_text, bool* value, const char* id) {
    const auto& theme = ui_.theme;
    const float f = ui_.hover_anim.factor(id, ui_.now, ui_.reduced_motion);
    widgets::PushStyleVar(widgets::StyleVar_FrameRounding, tokens.radius.sm);
    widgets::PushStyleVar(widgets::StyleVar_FrameBorderSize, tokens.control.border_thin);
    widgets::PushStyleColor(widgets::Col_Border, tone(fade_color(theme.border, 0.88f)));
    widgets::PushStyleColor(widgets::Col_FrameBg, tone(lerp_color(theme.frame_bg, theme.frame_hovered, f)));
    widgets::PushStyleColor(widgets::Col_FrameBgHovered, tone(lerp_color(theme.frame_bg, theme.frame_hovered, f)));
    widgets::PushStyleColor(widgets::Col_FrameBgActive, tone(lerp_color(theme.frame_hovered, theme.frame_active, f)));
    const bool changed = widgets::Checkbox(label_text, value);
    ui_.hover_anim.observe(id, widgets::IsItemHovered(), ui_.now, ui_.reduced_motion);
    widgets::PopStyleColor(4);
    widgets::PopStyleVar(2);
    return changed;
}

bool UiKit::begin_glass_context_menu(const char* id) {
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.popup_padding, layout.popup_padding));
    widgets::PushStyleVar(widgets::StyleVar_PopupRounding, layout.menu_rounding);
    widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize, 0.f);
    if (!widgets::BeginPopupContextItem(id)) {
        widgets::PopStyleVar(3);
        return false;
    }
    draw_glass_popup_chrome(widgets::GetWindowDrawList(), widgets::GetWindowPos(), widgets::GetWindowSize(),
                            layout.menu_rounding, ui_.theme);
    return true;
}

bool UiKit::begin_glass_popup(const char* id) {
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.popup_padding, layout.popup_padding));
    widgets::PushStyleVar(widgets::StyleVar_PopupRounding, layout.menu_rounding);
    widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize, 0.f);
    if (!widgets::BeginPopup(id)) {
        widgets::PopStyleVar(3);
        return false;
    }
    draw_glass_popup_chrome(widgets::GetWindowDrawList(), widgets::GetWindowPos(), widgets::GetWindowSize(),
                            layout.menu_rounding, ui_.theme);
    return true;
}

void UiKit::end_glass_popup() {
    widgets::EndPopup();
    widgets::PopStyleVar(3);
}

bool UiKit::glass_menu_item(const char* label_text, const char* shortcut, bool enabled, bool danger) {
    const auto& theme = ui_.theme;
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize();
    const float label_w = font ? font->measure(fs, 1000.f, 0.f, label_text).x : 80.f;
    const float short_w = (shortcut && *shortcut && font) ? (font->measure(fs, 1000.f, 0.f, shortcut).x + 20.f) : 0.f;
    const float min_w = std::max(146.f, label_w + short_w + 24.f);
    const float width = std::max(min_w, widgets::GetContentRegionAvail().x);
    const float row_h = layout.menu_row_height;
    const std::uint64_t key = anim_key("menu", anim_key(label_text));
    const float f = enabled ? ui_.hover_anim.factor(key, ui_.now, ui_.reduced_motion) : 0.f;

    widgets::PushStyleColor(widgets::Col_Header, rgba(0, 0, 0, 0));
    widgets::PushStyleColor(widgets::Col_HeaderHovered, rgba(0, 0, 0, 0));
    widgets::PushStyleColor(widgets::Col_HeaderActive, rgba(0, 0, 0, 0));
    widgets::PushID(label_text);
    const bool clicked = widgets::Selectable("##mi", false,
                                             enabled ? widgets::SelectableFlags_None : widgets::SelectableFlags_Disabled,
                                             Point(width, row_h));
    widgets::PopID();
    widgets::PopStyleColor(3);

    const bool hov = enabled && widgets::IsItemHovered();
    ui_.hover_anim.observe(key, hov, ui_.now, ui_.reduced_motion);
    const Point a = widgets::GetItemRectMin(), b = widgets::GetItemRectMax();
    auto* dl = widgets::GetWindowDrawList();
    if (enabled && f > 0.01f) {
        const Color tint = danger ? theme.danger : theme.accent;
        draw_gradient_rounded_rect(dl, a, b, fade_color(tint, (theme.dark ? 0.34f : 0.20f) * f),
                                   fade_color(tint, (theme.dark ? 0.20f : 0.12f) * f), tokens.radius.md);
        draw_glass_rim(dl, a, b, tokens.radius.md, fade_color(tint, 0.58f * f), fade_color(tint, 0.22f * f), 0.95f);
    }
    const Color text_col = !enabled ? theme.text_disabled
                                    : (danger ? (f > 0.2f ? theme.danger : lerp_color(theme.danger, theme.ink, 0.18f)) : theme.ink);
    const float ty = a.y + (row_h - fs) * 0.5f;
    if (font) {
        dl->AddText(font, fs, Point(a.x + 10.f, ty), text_col, label_text);
        if (shortcut && *shortcut) {
            const float sw = font->measure(fs, 1000.f, 0.f, shortcut).x;
            dl->AddText(font, fs, Point(b.x - 10.f - sw, ty), enabled ? theme.muted : theme.text_disabled, shortcut);
        }
    }
    if (clicked && enabled) {
        widgets::CloseCurrentPopup();
        return true;
    }
    return false;
}

bool UiKit::search_field(const char* hint, char* buffer, std::size_t capacity, const char* id) {
    const auto& theme = ui_.theme;
    const float f = ui_.hover_anim.factor(id, ui_.now, ui_.reduced_motion);
    widgets::SetNextItemWidth(-1.f);
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(32.f, layout.frame_padding_y));
    widgets::PushStyleVar(widgets::StyleVar_FrameRounding, layout.frame_rounding);
    widgets::PushStyleColor(widgets::Col_FrameBg, tone(lerp_color(theme.frame_bg, theme.frame_hovered, f)));
    widgets::PushStyleColor(widgets::Col_FrameBgHovered, tone(lerp_color(theme.frame_bg, theme.frame_hovered, f)));
    widgets::PushStyleColor(widgets::Col_FrameBgActive, tone(theme.frame_active));
    const bool changed = widgets::InputTextWithHint("##搜索框", hint, buffer, capacity);
    const bool active_item = widgets::IsItemActive();
    const bool hovered_item = widgets::IsItemHovered();
    widgets::PopStyleColor(3);
    widgets::PopStyleVar(2);
    ui_.hover_anim.observe(id, hovered_item, ui_.now, ui_.reduced_motion);
    const Point a = widgets::GetItemRectMin(), b = widgets::GetItemRectMax();
    const float r = (b.y - a.y) * 0.5f;
    auto* dl = widgets::GetWindowDrawList();
    if (active_item) {
        dl->AddRect(Point(a.x - 1.f, a.y - 1.f), Point(b.x + 1.f, b.y + 1.f),
                    fade_color(theme.accent, 0.75f), r + 1.f, 0, tokens.control.border_focus);
    } else {
        draw_fresnel_rim(dl, a, b, r,
                         fade_color(theme.border, theme.dark ? 0.78f : 0.84f),
                         fade_color(theme.border, 0.36f),
                         fade_color(theme.glass_rim_top, theme.dark ? 0.52f : 0.88f),
                         tokens.control.border_thin, f * 0.45f, 96.f);
    }
    const Point center(a.x + 16.f, (a.y + b.y) * 0.5f);
    const Color tint = lerp_color(theme.muted, theme.accent, active_item ? 1.f : f * 0.75f);
    dl->AddCircle(center, 4.3f, tint, 18, 1.35f);
    dl->AddLine(Point(center.x + 3.1f, center.y + 3.1f), Point(center.x + 6.8f, center.y + 6.8f), tint, 1.35f);
    return changed;
}

float UiKit::segmented_width(const char* const* labels, int count) const {
    float total = layout.segment_padding * 2.f;
    for (int i = 0; i < count; ++i) total += std::max(64.f, widgets::CalcTextSize(labels[i]).x + 32.f);
    return total;
}

int UiKit::segmented(const char* id, const char* const* labels, int count, int selected, float* out_width) {
    const auto& theme = ui_.theme;
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize();
    std::array<float, 4> widths{};
    std::array<float, 4> local_xs{};
    float total = layout.segment_padding * 2.f;
    float cursor = layout.segment_padding;
    for (int i = 0; i < count && i < 4; ++i) {
        widths[i] = std::max(64.f, widgets::CalcTextSize(labels[i]).x + 32.f);
        local_xs[i] = cursor;
        cursor += widths[i];
        total += widths[i];
    }
    const Point origin = widgets::GetCursorScreenPos();
    const float height = layout.segment_height;
    const float inner_h = height - layout.segment_padding * 2.f;
    const float inner_r = inner_h * 0.5f;
    auto* dl = widgets::GetWindowDrawList();
    draw_glass_well(dl, origin, Point(origin.x + total, origin.y + height), height * 0.5f, theme, 0.f, false);

    const int clamped_sel = std::clamp(selected, 0, std::max(0, count - 1));
    const auto pill = ui_.pill_anim.sample(anim_key("seg", anim_key(id)), static_cast<std::uint64_t>(clamped_sel + 1),
                                           local_xs[clamped_sel], layout.segment_padding,
                                           widths[clamped_sel], inner_h, ui_.now, ui_.reduced_motion);

    widgets::PushID(id);
    int clicked = -1;
    std::array<float, 4> hovers{};
    for (int i = 0; i < count && i < 4; ++i) {
        const Point a(origin.x + local_xs[i], origin.y + layout.segment_padding);
        const Point b(a.x + widths[i], a.y + inner_h);
        widgets::PushID(i);
        widgets::SetCursorScreenPos(a);
        const bool press = widgets::InvisibleButton("##segment", Point(b.x - a.x, b.y - a.y));
        const bool hovered_seg = widgets::IsItemHovered();
        const std::uint64_t key = anim_key(id, static_cast<std::uint64_t>(i));
        const float f = ui_.hover_anim.factor(key, ui_.now, ui_.reduced_motion);
        hovers[i] = f;
        if (press && clicked < 0) clicked = i;
        if (i != clamped_sel && f > 0.01f) {
            dl->AddRectFilled(a, b, fade_color(theme.ink, (theme.dark ? 0.055f : 0.048f) * f), inner_r);
        }
        ui_.hover_anim.observe(key, hovered_seg, ui_.now, ui_.reduced_motion);
        widgets::PopID();
    }

    const Point pill_a(origin.x + pill.x, origin.y + pill.y);
    const Point pill_b(pill_a.x + pill.w, pill_a.y + pill.h);
    draw_jelly_pill(dl, pill_a, pill_b, inner_r, pill.stretch_x, pill.stretch_y, theme, false, 1.f, pill.glint);

    if (font) {
        for (int i = 0; i < count && i < 4; ++i) {
            const Point a(origin.x + local_xs[i], origin.y + layout.segment_padding);
            const Point b(a.x + widths[i], a.y + inner_h);
            const float overlap = std::max(0.f, std::min(b.x, pill_b.x) - std::max(a.x, pill_a.x)) / std::max(1.f, widths[i]);
            const float emphasis = std::clamp(std::max(overlap, hovers[i] * 0.38f), 0.f, 1.f);
            const Point ts = font->measure(fs, 1000.f, 0.f, labels[i]);
            dl->AddText(font, fs, Point(a.x + (b.x - a.x - ts.x) * 0.5f, a.y + (b.y - a.y - ts.y) * 0.5f),
                        lerp_color(theme.muted, theme.ink, emphasis), labels[i]);
        }
    }
    widgets::SetCursorScreenPos(origin);
    widgets::Dummy(Point(total, height));
    widgets::PopID();
    if (out_width) *out_width = total;
    return clicked;
}

bool UiKit::toggle(const char* label_text, bool* value, const char* id) {
    const auto& theme = ui_.theme;
    const auto ts = ui_.toggle_anim.state(id, *value, ui_.now, ui_.reduced_motion);
    const float f_color = std::clamp(ts.pos, 0.f, 1.f);
    const float f_pos = std::clamp(ts.pos, -0.08f, 1.08f);
    const float width = tokens.control.toggle_width;
    const float height = tokens.control.toggle_height;
    const float knob_r = tokens.control.toggle_knob_r;
    const Point pos = widgets::GetCursorScreenPos();
    widgets::InvisibleButton(id, Point(width, height));
    const bool pressed = widgets::IsItemClicked();
    if (pressed) *value = !*value;
    const bool hovered_t = widgets::IsItemHovered();
    auto* dl = widgets::GetWindowDrawList();
    const Point track_b(pos.x + width, pos.y + height);
    const Color track_top = lerp_color(theme.glass_bg_subtle, lerp_color(theme.accent, theme.accent_hover, 0.28f), f_color);
    const Color track_bot = lerp_color(theme.frame_bg, fade_color(theme.accent, 0.92f), f_color);
    draw_gradient_rounded_rect(dl, pos, track_b,
                               hovered_t ? lerp_color(track_top, theme.accent_hover, 0.16f) : track_top,
                               hovered_t ? lerp_color(track_bot, theme.accent_hover, 0.12f) : track_bot, height * 0.5f);
    draw_fresnel_rim(dl, pos, track_b, height * 0.5f,
                     fade_color(theme.glass_rim_top, 0.62f + 0.25f * f_color),
                     fade_color(theme.border, 0.42f),
                     fade_color(theme.glass_rim_bottom, 0.84f), tokens.control.border_thin);

    const float travel = width - 5.f - knob_r * 2.f;
    const float cx = pos.x + 2.5f + knob_r + travel * f_pos;
    const float cy = pos.y + height * 0.5f;
    const float stretch_px = knob_r * ts.stretch * 1.28f;
    const float squash_px = knob_r * ts.stretch * 0.24f;
    const Point ka(cx - knob_r - stretch_px, cy - knob_r + squash_px);
    const Point kb(cx + knob_r + stretch_px, cy + knob_r - squash_px);
    const float kr = std::max(2.f, (kb.y - ka.y) * 0.5f);
    dl->AddRectFilled(Point(ka.x, ka.y + 1.5f), Point(kb.x, kb.y + 2.5f), fade_color(theme.shadow, 0.42f), kr);
    draw_gradient_rounded_rect(dl, ka, kb, rgba(255, 255, 255, 255), rgba(238, 245, 255, 252), kr);
    draw_glass_rim(dl, ka, kb, kr, rgba(255, 255, 255, 255), fade_color(theme.shadow, 0.20f), 0.9f);
    dl->AddCircleFilled(Point(cx - knob_r * 0.26f, cy - knob_r * 0.30f), 2.0f, fade_color(rgba(255, 255, 255, 255), 0.92f), 10);
    widgets::SameLine(0, 10.f);
    widgets::AlignTextToFramePadding();
    widgets::TextUnformatted(label_text);
    return pressed;
}

std::string UiKit::first_glyph(const std::string& text) {
    if (text.empty()) return "?";
    const unsigned char c = static_cast<unsigned char>(text[0]);
    std::size_t n = (c & 0xF8u) == 0xF0u ? 4 : ((c & 0xF0u) == 0xE0u ? 3 : ((c & 0xE0u) == 0xC0u ? 2 : 1));
    if (n > text.size()) n = text.size();
    return text.substr(0, n);
}

void UiKit::draw_avatar(Point pos, float size, const std::string& name, std::uint64_t id) const {
    static const Color colors[] = {
        rgba(18, 136, 255, 255), rgba(118, 92, 250, 255), rgba(22, 192, 222, 255),
        rgba(255, 148, 32, 255), rgba(214, 88, 238, 255)
    };
    auto* dl = widgets::GetWindowDrawList();
    const Color color = colors[id % 5];
    const Point b(pos.x + size, pos.y + size);
    const float r = size * 0.32f;
    dl->AddRectFilled(Point(pos.x, pos.y + 1.5f), Point(b.x, b.y + 2.8f), fade_color(color, 0.28f), r + 1.f);
    draw_gradient_rounded_rect(dl, pos, b, lerp_color(color, rgba(255, 255, 255, 255), 0.24f),
                               fade_color(lerp_color(color, rgba(8, 16, 36, 255), 0.16f), 0.90f), r, 0, true);
    draw_fresnel_rim(dl, pos, b, r, rgba(255, 255, 255, 190), rgba(255, 255, 255, 52), rgba(255, 255, 255, 110), 0.95f);
    const Font* font = widgets::GetFont();
    if (!font) return;
    const std::string glyph = first_glyph(name);
    const float fs = size * 0.42f;
    const Point ts = font->measure(fs, 1000.f, 0.f, glyph.c_str());
    dl->AddText(font, fs, Point(pos.x + (size - ts.x) * 0.5f, pos.y + (size - ts.y) * 0.5f), rgba(255, 255, 255, 250), glyph.c_str());
}

void UiKit::draw_brand_icon(Point pos, float size) const {
    draw_brand_icon_glass(widgets::GetWindowDrawList(), pos, size, ui_.theme);
}

void UiKit::draw_glass_progress_bar(float ratio, float width, float height, const char* overlay) const {
    const auto& theme = ui_.theme;
    const float avail = widgets::GetContentRegionAvail().x;
    const float w = width < 0.f ? std::max(20.f, avail + width + 1.f) : (width == 0.f ? avail : width);
    const Point a = widgets::GetCursorScreenPos();
    const Point b(a.x + w, a.y + height);
    const float r = height * 0.5f;
    auto* dl = widgets::GetWindowDrawList();
    draw_glass_well(dl, a, b, r, theme, 0.f, false);
    const float clamped = std::clamp(ratio, 0.f, 1.f);
    if (clamped > 0.005f) {
        const float fw = std::max(r * 2.f, w * clamped);
        const Point fb(std::min(b.x, a.x + fw), b.y);
        draw_gradient_rounded_rect(dl, a, fb, lerp_color(theme.accent_hover, theme.info, 0.38f), theme.accent, r, 0, true);
        dl->AddLine(Point(a.x + r, a.y + 1.0f), Point(std::max(a.x + r, fb.x - r), a.y + 1.0f),
                    fade_color(rgba(255, 255, 255, 255), 0.65f), 1.0f);
    }
    if (overlay && *overlay && widgets::GetFont()) {
        const Point ts = widgets::CalcTextSize(overlay);
        const Color text_col = (!theme.dark && clamped >= 0.45f) ? theme.on_accent : theme.ink;
        dl->AddText(Point(a.x + (w - ts.x) * 0.5f, a.y + (height - ts.y) * 0.5f), text_col, overlay);
    }
    widgets::Dummy(Point(w, height));
}

void UiKit::label(const char* text) const {
    widgets::TextColored(tone(ui_.theme.muted), "%s", text);
}

void UiKit::label(const std::string& text) const {
    widgets::TextColored(tone(ui_.theme.muted), "%s", text.c_str());
}

void UiKit::required_label(const char* text, bool required) const {
    const auto& theme = ui_.theme;
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize();
    const Point pos = widgets::GetCursorScreenPos();
    const float text_w = font ? font->measure(fs, 1000.f, 0.f, text).x : widgets::CalcTextSize(text).x;
    const float star_w = required ? (font ? font->measure(fs, 1000.f, 0.f, " *").x : widgets::CalcTextSize(" *").x) : 0.f;
    auto* dl = widgets::GetWindowDrawList();
    if (font) {
        dl->AddText(font, fs, pos, theme.muted, text);
        if (required) dl->AddText(font, fs, Point(pos.x + text_w, pos.y), theme.danger, " *");
    }
    widgets::Dummy(Point(text_w + star_w, std::max(fs, widgets::GetTextLineHeight())));
}

void UiKit::required_legend() const {
    const auto& theme = ui_.theme;
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize() * tokens.typography.caption_scale;
    const Point pos = widgets::GetCursorScreenPos();
    const float avail = widgets::GetContentRegionAvail().x;
    auto* dl = widgets::GetWindowDrawList();
    if (font) {
        const float star_w = font->measure(fs, 1000.f, 0.f, "*").x;
        dl->AddText(font, fs, pos, theme.danger, "*");
        dl->AddText(font, fs, Point(pos.x + star_w + 3.f, pos.y), fade_color(theme.muted, 0.90f), "为必填项");
    }
    widgets::Dummy(Point(avail, fs + 2.f));
}

float UiKit::measure_badge_width(const char* text) const {
    const Font* font = widgets::GetFont();
    if (!font || !text || !*text) return 0.f;
    const float fs = widgets::GetFontSize() * tokens.typography.badge_scale;
    return font->measure(fs, 1000.f, 0.f, text).x + layout.badge_padding_x * 2.f;
}

void UiKit::draw_badge(Canvas* dl, Point pos, const char* text, Color bg, Color fg, Color border) const {
    const Font* font = widgets::GetFont();
    if (!dl || !font || !text || !*text) return;
    const float fs = widgets::GetFontSize() * tokens.typography.badge_scale;
    const Point ts = font->measure(fs, 1000.f, 0.f, text);
    const float w = ts.x + layout.badge_padding_x * 2.f;
    const float h = layout.badge_height;
    const Point b(pos.x + w, pos.y + h);
    const float r = h * 0.5f;
    dl->AddRectFilled(pos, b, bg, r);
    if (border) dl->AddRect(pos, b, border, r, 0, tokens.control.border_thin);
    dl->AddText(font, fs, Point(pos.x + layout.badge_padding_x, pos.y + (h - ts.y) * 0.5f), fg, text);
}

void UiKit::section_header(const char* title, const char* badge) const {
    const auto& theme = ui_.theme;
    const Font* font = widgets::GetFont();
    const float avail = widgets::GetContentRegionAvail().x;
    const float row_h = layout.badge_height;
    const Point pos = widgets::GetCursorScreenPos();
    auto* dl = widgets::GetWindowDrawList();
    if (font && title && *title) {
        const float fs = widgets::GetFontSize() * tokens.typography.section_scale;
        const Point ts = font->measure(fs, 1000.f, 0.f, title);
        const float badge_w = (badge && *badge) ? (measure_badge_width(badge) + tokens.space.md) : 0.f;
        const std::string shown = elide(font, fs, title, std::max(16.f, avail - badge_w));
        dl->AddText(font, fs, Point(pos.x + tokens.space.xxs, pos.y + (row_h - ts.y) * 0.5f),
                    fade_color(theme.muted, 0.94f), shown.c_str());
        if (badge && *badge) {
            const float bw = measure_badge_width(badge);
            if (avail > bw + 32.f) {
                draw_badge(dl, Point(pos.x + avail - bw, pos.y), badge,
                           theme.badge_bg, theme.muted, theme.border_subtle);
            }
        }
    }
    widgets::Dummy(Point(avail, row_h));
}

void UiKit::hairline_divider(float top_gap, float bottom_gap) const {
    const Point p = widgets::GetCursorScreenPos();
    const float avail = widgets::GetContentRegionAvail().x;
    widgets::GetWindowDrawList()->AddLine(
        Point(p.x, p.y + top_gap),
        Point(p.x + avail, p.y + top_gap),
        fade_color(ui_.theme.separator, tokens.elevation.hairline_alpha));
    widgets::Dummy(Point(0.f, top_gap + bottom_gap));
}

void UiKit::serial_error(const char* id, const std::string& text) const {
    const float width = std::max(1.f, widgets::GetContentRegionAvail().x);
    const float line = widgets::GetTextLineHeight();
    const float text_height = widgets::CalcTextSize(text.c_str(), nullptr, false, width).y;
    const float height = std::min(text_height, line * 3.f);
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(0, 0));
    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild(id, Point(width, std::max(1.f, height)), false, widgets::WindowFlags_NoNav);
    widgets::PushStyleColor(widgets::Col_Text, tone(ui_.theme.danger));
    widgets::PushTextWrapPos(widgets::GetCursorPosX() + std::max(1.f, widgets::GetContentRegionAvail().x));
    widgets::TextUnformatted(text.c_str());
    widgets::PopTextWrapPos();
    widgets::PopStyleColor();
    widgets::EndChild();
    widgets::PopStyleColor();
    widgets::PopStyleVar();
}

bool UiKit::modal_sheet_header(const char* title, bool allow_close) {
    bool closed = false;
    const float avail = widgets::GetContentRegionAvail().x;
    const float btn_sz = layout.icon_button_small;
    const Point start = widgets::GetCursorScreenPos();
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize() * tokens.typography.modal_title_scale;
    if (font) {
        widgets::GetWindowDrawList()->AddText(font, fs, Point(start.x, start.y + (btn_sz - fs) * 0.5f), ui_.theme.ink, title);
    }
    widgets::Dummy(Point(std::max(1.f, avail - (allow_close ? btn_sz + tokens.space.md : 0.f)), btn_sz));
    if (allow_close) {
        widgets::SameLine(0, tokens.space.md);
        closed = icon_button(NavIcon::Close, "关闭", title, btn_sz);
    }
    const Point sep = widgets::GetCursorScreenPos();
    widgets::GetWindowDrawList()->AddLine(Point(sep.x, sep.y + 1.f), Point(sep.x + avail, sep.y + 1.f),
                                          fade_color(ui_.theme.separator, 0.65f), 1.f);
    widgets::Dummy(Point(0, 5.f));
    return closed;
}

void UiKit::begin_modal() {
    ui_.modal.start(0, 1, ui_.now, std::chrono::duration<double>(motion.modal), Easing::LiquidSpring, ui_.reduced_motion);
}

float UiKit::modal_progress() {
    return static_cast<float>(ui_.modal.update(ui_.now, ui_.reduced_motion));
}

float UiKit::modal_alpha() {
    return std::clamp(modal_progress(), 0.f, 1.f);
}

void UiKit::constrain_modal(float desired_width) {
    const Point available = widgets::GetMainViewport()->WorkSize;
    const float max_width = std::max(1.f, available.x - layout.modal_viewport_margin * 2.f);
    const float max_height = std::max(1.f, available.y - layout.modal_viewport_margin * 2.f);
    const float width = std::min(desired_width, max_width);
    widgets::SetNextWindowSize(Point(width, 0), widgets::Cond_Always);
    widgets::SetNextWindowSizeConstraints(Point(std::min(layout.modal_min_width, max_width), 0), Point(max_width, max_height));
}

void UiKit::clamp_modal_to_viewport() {
    const Viewport* viewport = widgets::GetMainViewport();
    const Point pos = widgets::GetWindowPos();
    const Point size = widgets::GetWindowSize();
    const float min_x = viewport->WorkPos.x;
    const float min_y = viewport->WorkPos.y;
    const float max_x = std::max(min_x, viewport->WorkPos.x + viewport->WorkSize.x - size.x);
    const float max_y = std::max(min_y, viewport->WorkPos.y + viewport->WorkSize.y - size.y);
    const Point clamped(std::clamp(pos.x, min_x, max_x), std::clamp(pos.y, min_y, max_y));
    if (clamped.x != pos.x || clamped.y != pos.y) widgets::SetWindowPos(clamped);
    draw_glass_modal_chrome(widgets::GetWindowDrawList(), clamped, size, layout.popup_rounding, ui_.theme);
}

float UiKit::modal_body_height(float desired) const {
    const Point available = widgets::GetMainViewport()->WorkSize;
    const float usable = available.y - layout.modal_viewport_margin * 2.f;
    const float max_body = std::max(1.f, usable * layout.modal_body_max_ratio - layout.modal_chrome_height);
    return std::min(desired, max_body);
}

void UiKit::begin_modal_body(float height) {
    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild("##弹窗正文", Point(0, height), false);
}

void UiKit::end_modal_body() {
    widgets::EndChild();
    widgets::PopStyleColor();
}

float UiKit::confirmation_width(float content, float limit) const {
    const float room = widgets::GetMainViewport()->WorkSize.x - layout.confirm_viewport_margin * 2.f;
    return std::max(1.f, std::min(room, std::clamp(content + layout.confirm_padding * 2.f, layout.confirm_min_width, limit)));
}

void UiKit::constrain_confirmation(float content, float limit, float progress) {
    const auto available = widgets::GetMainViewport()->WorkSize;
    const float width = confirmation_width(content, limit);
    widgets::SetNextWindowSize(Point(width, 0), widgets::Cond_Always);
    widgets::SetNextWindowSizeConstraints(Point(width, 0), Point(width, std::max(1.f, available.y - layout.confirm_viewport_margin * 2.f)));
    apply_modal_offset(progress);
}

void UiKit::begin_confirmation_body() {
    const float usable = widgets::GetMainViewport()->WorkSize.y - layout.confirm_viewport_margin * 2.f;
    const float chrome = 38.f + layout.confirm_padding * 2.f + layout.button_height_large + widgets::GetStyle().ItemSpacing.y * 3.f + 4.f;
    widgets::SetNextWindowSizeConstraints(Point(0, 0), Point(FLT_MAX, std::max(1.f, usable - chrome)));
    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild("##确认正文", Point(widgets::GetContentRegionAvail().x, 0),
                        widgets::ChildFlags_AutoResizeY | widgets::ChildFlags_AlwaysAutoResize);
}

float UiKit::confirmation_buttons(const char* first, const char* second) const {
    widgets::PushStyleColor(widgets::Col_Separator, tone(fade_color(ui_.theme.separator, 0.65f)));
    widgets::Separator();
    widgets::PopStyleColor();
    const float avail = widgets::GetContentRegionAvail().x;
    const float gap = second ? layout.confirm_footer_gap : 0.f;
    const int count = second ? 2 : 1;
    const float text_width = std::max(widgets::CalcTextSize(first).x, second ? widgets::CalcTextSize(second).x : 0.f);
    const float preferred = std::max(layout.confirm_button_min, text_width + widgets::GetStyle().FramePadding.x * 2.f);
    const float width = std::max(1.f, std::min(preferred, (avail - gap) / count));
    widgets::SetCursorPosX(widgets::GetCursorPosX() + std::max(0.f, (avail - width * count - gap) * 0.5f));
    return width;
}

float UiKit::confirmation_buttons_3(const char* first, const char* second, const char* third) const {
    widgets::PushStyleColor(widgets::Col_Separator, tone(fade_color(ui_.theme.separator, 0.65f)));
    widgets::Separator();
    widgets::PopStyleColor();
    const float avail = widgets::GetContentRegionAvail().x;
    const float gap = layout.confirm_footer_gap;
    const float text_width = std::max({widgets::CalcTextSize(first).x, widgets::CalcTextSize(second).x, widgets::CalcTextSize(third).x});
    const float preferred = std::max(layout.confirm_button_min, text_width + widgets::GetStyle().FramePadding.x * 2.f);
    const float width = std::max(1.f, std::min(preferred, (avail - gap * 2.f) / 3.f));
    widgets::SetCursorPosX(widgets::GetCursorPosX() + std::max(0.f, (avail - width * 3.f - gap * 2.f) * 0.5f));
    return width;
}

void UiKit::confirmation_note(const char* text, Color color) const {
    widgets::PushStyleColor(widgets::Col_Text, tone(color));
    widgets::TextWrapped("%s", text);
    widgets::PopStyleColor();
}

float UiKit::footer_pair_width(float desired) const {
    const float usable = std::max(1.f, widgets::GetContentRegionAvail().x - layout.item_spacing);
    return std::max(56.f, std::min(desired, usable * 0.5f));
}

void UiKit::apply_modal_offset(float alpha) {
    const float offset = (1.f - alpha) * static_cast<float>(motion.modal_slide);
    const Point center = widgets::GetMainViewport()->GetCenter();
    widgets::SetNextWindowPos(Point(center.x, center.y + offset), widgets::Cond_Always, Point(0.5f, 0.5f));
}

} // namespace jianssh::ui
