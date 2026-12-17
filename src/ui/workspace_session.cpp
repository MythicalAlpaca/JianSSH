#include "workspace_session.hpp"
#include "workspace_files.hpp"
#include "workspace_home.hpp"
#include "workspace_terminal.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace jianssh::ui {
namespace {

std::string human_rate(double value) {
    char text[40];
    if (value >= 1024.0 * 1024.0) std::snprintf(text, sizeof(text), "%.1f 兆字节/秒", value / (1024.0 * 1024.0));
    else if (value >= 1024.0) std::snprintf(text, sizeof(text), "%.1f 千字节/秒", value / 1024.0);
    else std::snprintf(text, sizeof(text), "%.0f 字节/秒", value);
    return text;
}

void draw_metrics_bar(FrameContext& ctx, UiKit& kit, const app::SessionView& s) {
    const auto& m = ctx.model;
    const auto& theme = ctx.state.ui.theme;
    const Point bar_pos = widgets::GetCursorScreenPos();
    const float bar_w = widgets::GetContentRegionAvail().x;
    draw_glass_well(widgets::GetWindowDrawList(), bar_pos,
                    Point(bar_pos.x + bar_w, bar_pos.y + layout.metrics_bar_height),
                    layout.metrics_bar_height * 0.5f, theme);
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(8, 5));
    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild("资源概况", Point(0, layout.metrics_bar_height),
                        widgets::ChildFlags_AlwaysUseWindowPadding,
                        widgets::WindowFlags_NoScrollbar | widgets::WindowFlags_NoScrollWithMouse);
    const app::MetricsView* data = nullptr;
    for (const auto& v : m.metrics) if (v.session_id == s.id) data = &v;
    const bool enabled = data && data->enabled;
    kit.label("资源");
    auto latest = [&](std::optional<double> app::MetricSample::*field) {
        std::optional<double> value;
        if (data) {
            for (const auto& p : data->samples)
                if (p.timestamp >= data->now - 300 && p.timestamp <= data->now && (p.*field)) value = p.*field;
        }
        return value;
    };
    const struct { const char* name; std::optional<double> app::MetricSample::*field; } rows[] = {
        {"处理器", &app::MetricSample::cpu_percent},
        {"内存", &app::MetricSample::memory_percent},
        {"磁盘", &app::MetricSample::disk_percent},
        {"接收", &app::MetricSample::net_rx_bytes_sec},
        {"发送", &app::MetricSample::net_tx_bytes_sec}
    };
    for (int i = 0; i < 5; ++i) {
        widgets::SameLine(0, tokens.space.md);
        const auto value = latest(rows[i].field);
        if (!value) widgets::TextColored(tone(theme.muted), "%s —", rows[i].name);
        else if (i < 3) widgets::Text("%s %.0f%%", rows[i].name, *value);
        else widgets::Text("%s %s", rows[i].name, human_rate(*value).c_str());
    }
    if (!enabled) {
        widgets::SameLine(0, tokens.space.md);
        kit.label(s.connected ? "监控启动中" : "未连接");
    } else if (data && !data->error.empty() && widgets::GetContentRegionAvail().x > 40.f) {
        widgets::SameLine(0, tokens.space.md);
        widgets::TextColored(tone(theme.muted), "%s",
                             elide(widgets::GetFont(), widgets::GetFontSize(), data->error, widgets::GetContentRegionAvail().x).c_str());
    }
    widgets::EndChild();
    widgets::PopStyleColor();
    widgets::PopStyleVar();
}

} // namespace

void draw_session_tabs(FrameContext& ctx, UiKit& kit) {
    auto& state = ctx.state;
    auto& ui = state.ui;
    const auto& m = ctx.model;

    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild("会话标签", Point(0, layout.session_tab_bar_height), false, widgets::WindowFlags_HorizontalScrollbar);
    if (ctx.narrow) {
        if (kit.button("设备", Point(0, layout.tab_height), "设备导航")) state.nav.narrow_devices = true;
        widgets::SameLine(0, layout.tab_gap);
    }

    const Point rail_origin = widgets::GetCursorScreenPos();
    constexpr float text_padding = 10.f, dot_gap = 6.f, close_width = 20.f;
    struct TabLayout { float local_x; float width; std::string title; };
    std::vector<TabLayout> tabs;
    tabs.reserve(m.sessions.size());
    float cursor_x = 0.f;
    int active_tab_idx = -1;
    for (std::size_t i = 0; i < m.sessions.size(); ++i) {
        const auto& s = m.sessions[i];
        std::string title = std::string(s.type == app::SessionType::Serial ? "串口 · " : "") + s.title;
        const float w = std::clamp(6.f + dot_gap + widgets::CalcTextSize(title.c_str()).x + text_padding * 2.f + 6.f + close_width,
                                   layout.tab_min_width, layout.tab_max_width);
        if (state.nav.selected == s.id) active_tab_idx = static_cast<int>(i);
        tabs.push_back({cursor_x, w, std::move(title)});
        cursor_x += w + layout.tab_gap;
    }

    auto* dl = widgets::GetWindowDrawList();
    if (!tabs.empty()) {
        const float rail_w = std::max(1.f, cursor_x - layout.tab_gap + 6.f);
        draw_glass_well(dl, Point(rail_origin.x - 3.f, rail_origin.y - 2.5f),
                        Point(rail_origin.x - 3.f + rail_w, rail_origin.y + layout.tab_height + 2.5f),
                        (layout.tab_height + 5.f) * 0.5f, ui.theme);
    }

    if (active_tab_idx >= 0) {
        const auto& at = tabs[static_cast<std::size_t>(active_tab_idx)];
        const auto tpill = ui.pill_anim.sample(anim_key("session_tab_pill"), state.nav.selected,
                                               at.local_x, 0.f, at.width, layout.tab_height, ui.now, ui.reduced_motion);
        draw_jelly_pill(dl, Point(rail_origin.x + tpill.x, rail_origin.y + tpill.y),
                        Point(rail_origin.x + tpill.x + tpill.w, rail_origin.y + tpill.y + tpill.h),
                        layout.tab_rounding, tpill.stretch_x, tpill.stretch_y, ui.theme, false, 1.f, tpill.glint);
    }

    for (std::size_t i = 0; i < m.sessions.size(); ++i) {
        const auto& s = m.sessions[i];
        const auto& tl = tabs[i];
        widgets::PushID(static_cast<int>(s.id));
        const Point tab_pos(rail_origin.x + tl.local_x, rail_origin.y);
        const float tab_width = tl.width;
        const std::uint64_t tab_key = anim_key("stab", s.id);
        const float hover = ui.hover_anim.factor(tab_key, ui.now, ui.reduced_motion);
        if (state.nav.selected != s.id && hover > 0.01f) {
            const float hover_fill = ui.theme.dark ? tokens.elevation.hover_fill_dark : tokens.elevation.hover_fill_light;
            dl->AddRectFilled(tab_pos, Point(tab_pos.x + tab_width, tab_pos.y + layout.tab_height),
                              fade_color(ui.theme.ink, hover_fill * hover), layout.tab_rounding);
        }
        const std::string visible_title = elide(widgets::GetFont(), widgets::GetFontSize(), tl.title,
                                                tab_width - text_padding * 2.f - 6.f - dot_gap - close_width);
        const float dot_x = tab_pos.x + text_padding + 3.f;
        const float center_y = tab_pos.y + layout.tab_height * 0.5f;
        dl->AddCircleFilled(Point(dot_x, center_y), tokens.control.dot_radius, s.connected ? ui.theme.success : ui.theme.muted);
        if (s.connected) dl->AddCircle(Point(dot_x, center_y), tokens.control.dot_halo_radius, fade_color(ui.theme.success, 0.22f), 16, 1.f);
        dl->AddText(Point(dot_x + 3.f + dot_gap, tab_pos.y + (layout.tab_height - widgets::GetFontSize()) * 0.5f),
                    state.nav.selected == s.id ? ui.theme.ink : lerp_color(ui.theme.muted, ui.theme.ink, 0.35f * hover),
                    visible_title.c_str());

        const float close_left = tab_pos.x + tab_width - text_padding - close_width + 2.f;
        widgets::PushStyleVar(widgets::StyleVar_ItemSpacing, Point(0, 0));
        widgets::SetCursorScreenPos(tab_pos);
        const bool activated = widgets::InvisibleButton("##选择会话", Point(close_left - tab_pos.x, layout.tab_height));
        if (widgets::IsItemClicked() || (activated && !widgets::IsMouseReleased(widgets::MouseButton_Left))) {
            state.nav.selected = s.id;
            ui.selection.start(0, 1, ui.now, std::chrono::duration<double>(motion.selection),
                               Easing::EaseOutCubic, ui.reduced_motion);
            state.term.terminal_focus = false;
        }
        const bool tab_hovered = widgets::IsItemHovered();
        ctx.duplicate_on_double_click(s, "会话标签名称");
        if (state.nav.reveal_tab == s.id) {
            widgets::SetScrollHereX(0.5f);
            state.nav.reveal_tab = 0;
        }
        widgets::SetCursorScreenPos(Point(close_left, tab_pos.y));
        if (widgets::InvisibleButton("##关闭会话", Point(close_width, layout.tab_height))) {
            state.dialogs.close_session = s.id;
            state.dialogs.close_title = s.title;
            state.dialogs.close_pending = true;
        }
        const bool close_hovered = widgets::IsItemHovered();
        const Point close_center(close_left + close_width * 0.5f, center_y);
        if (close_hovered) dl->AddCircleFilled(close_center, 9.f, fade_color(ui.theme.ink, 0.12f), 20);
        const Color cross = close_hovered ? ui.theme.ink : fade_color(ui.theme.muted, 0.85f);
        dl->AddLine(Point(close_center.x - 3.f, close_center.y - 3.f), Point(close_center.x + 3.f, close_center.y + 3.f), cross, 1.25f);
        dl->AddLine(Point(close_center.x + 3.f, close_center.y - 3.f), Point(close_center.x - 3.f, close_center.y + 3.f), cross, 1.25f);
        widgets::PopStyleVar();
        if (close_hovered) widgets::SetTooltip("断开或关闭此会话");
        ui.hover_anim.observe(tab_key, tab_hovered, ui.now, ui.reduced_motion);
        widgets::PopID();
    }

    if (!tabs.empty()) {
        widgets::SetCursorScreenPos(rail_origin);
        widgets::Dummy(Point(std::max(1.f, cursor_x - layout.tab_gap), layout.tab_height));
    }
    widgets::EndChild();
    widgets::PopStyleColor();
}

void draw_session_workspace(FrameContext& ctx, UiKit& kit, float header_width, float content_right) {
    auto& state = ctx.state;
    auto& ui = state.ui;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;
    const auto* active = ctx.active;
    if (!active) {
        draw_welcome_page(ctx, kit);
        return;
    }

    const bool can_files = active->type == app::SessionType::Ssh && active->capabilities.file_transfer;
    const bool offer_retry = active->can_retry && cb.retry;
    const char* action_label = offer_retry ? "重试连接" : (active->connected ? "断开连接" : "结束会话");
    static const char* view_labels[] = {"终端", "文件传输"};
    const float seg_width = can_files ? kit.segmented_width(view_labels, 2) : 0.f;
    const float action_width = widgets::CalcTextSize(action_label).x + 24.f;
    const bool show_action = offer_retry || header_width >= seg_width + action_width + 95.f;
    const bool action_inline = !can_files || header_width >= seg_width + action_width + 10.f;
    const float right_width = seg_width + (show_action && action_inline ? action_width + (can_files ? 10.f : 0.f) : 0.f);
    const bool status_inline = widgets::GetContentRegionAvail().x >= right_width + 85.f;
    const float status_max = status_inline ? widgets::GetContentRegionAvail().x - right_width - 28.f
                                           : widgets::GetContentRegionAvail().x - 18.f;
    const Point status_pos = widgets::GetCursorScreenPos();
    const auto status_label = elide(widgets::GetFont(), widgets::GetFontSize(), active->status, status_max);
    const float status_width = widgets::GetContentRegionAvail().x - (status_inline && right_width > 0.f ? right_width + 12.f : 0.f);
    ctx.status_hit("##会话状态栏", Point(std::max(1.f, status_width), std::max(18.f, widgets::GetTextLineHeight())));
    {
        auto* dl = widgets::GetWindowDrawList();
        const Color dot = active->connected ? ui.theme.success : ui.theme.muted;
        dl->AddCircleFilled(Point(status_pos.x + 5.f, status_pos.y + 9.f), 3.2f, dot);
        if (active->connected) dl->AddCircle(Point(status_pos.x + 5.f, status_pos.y + 9.f), 6.2f, fade_color(dot, 0.24f), 18, 1.f);
    }
    widgets::GetWindowDrawList()->AddText(Point(status_pos.x + 14.f, status_pos.y), ui.theme.muted, status_label.c_str());

    const float label_end = widgets::GetItemRectMax().x - widgets::GetWindowPos().x;
    if (status_inline && right_width > 0.f) widgets::SameLine(std::max(label_end + 12.f, content_right - right_width));
    if (can_files) {
        const int clicked = kit.segmented("视图切换", view_labels, 2, state.nav.view);
        if (clicked >= 0) state.nav.view = clicked;
        if (show_action && action_inline) widgets::SameLine(0, 10.f);
    }
    if (show_action && kit.button(action_label, Point(action_width, layout.button_height_small),
                                  offer_retry ? "重试会话" : "断开会话",
                                  offer_retry ? ButtonKind::Primary : ButtonKind::Secondary)) {
        if (offer_retry) ctx.retry_source = active->id;
        else {
            state.dialogs.close_session = active->id;
            state.dialogs.close_title = active->title;
            state.dialogs.close_pending = true;
        }
    }
    if (!active->error.empty()) {
        if (active->type == app::SessionType::Serial) kit.serial_error("##串口会话错误", active->error);
        else widgets::TextColored(tone(ui.theme.danger), "%s", active->error.c_str());
    }

    const app::SessionView* shown = nullptr;
    if (ui.page_session) {
        for (const auto& s : m.sessions) if (s.id == ui.page_session) shown = &s;
    }
    if (!shown) {
        draw_welcome_page(ctx, kit);
    } else {
        const bool shown_monitor = ui.page_view == 0 && shown->type == app::SessionType::Ssh &&
                                   shown->capabilities.monitor &&
                                   widgets::GetContentRegionAvail().x >= tokens.breakpoint.monitor_min_width &&
                                   widgets::GetContentRegionAvail().y >= tokens.breakpoint.monitor_min_height;
        const float bar_space = shown_monitor ? layout.metrics_bar_height + widgets::GetStyle().ItemSpacing.y : 0.f;
        const float sx = std::clamp(ui.page_offset_x, -26.f, 26.f);
        const float sy = std::clamp(ui.page_offset_y, -18.f, 18.f);
        const float base_x = widgets::GetCursorPosX();
        widgets::SetCursorPos(Point(base_x + sx, widgets::GetCursorPosY() + sy));
        widgets::PushStyleVar(widgets::StyleVar_Alpha, ui.page_alpha);
        const float view_height = std::max(1.f, widgets::GetContentRegionAvail().y - bar_space);
        const widgets::WindowFlags scroll_flags = ui.page_view == 0
            ? (widgets::WindowFlags_NoScrollbar | widgets::WindowFlags_NoScrollWithMouse)
            : widgets::WindowFlags_None;
        widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
        widgets::BeginChild("会话视图", Point(std::max(1.f, header_width), view_height), false, scroll_flags);
        if (ui.page_view == 0) draw_terminal_view(ctx, kit, *shown);
        else draw_files_view(ctx, kit, *shown);
        widgets::EndChild();
        widgets::PopStyleColor();
        if (shown_monitor) {
            widgets::SetCursorPosX(base_x);
            draw_metrics_bar(ctx, kit, *shown);
        }
        widgets::PopStyleVar();
    }
}

void draw_status_bar(FrameContext& ctx, UiKit& kit) {
    const auto& m = ctx.model;
    const auto& ui = ctx.state.ui;
    const Point status_origin = widgets::GetCursorScreenPos();
    const float status_width = std::min(layout.status_bar_max_width, widgets::GetContentRegionAvail().x);
    const float status_right = status_origin.x - widgets::GetWindowPos().x + status_width;
    auto* dl = widgets::GetWindowDrawList();
    dl->AddLine(Point(status_origin.x, status_origin.y + 1.f),
                Point(status_origin.x + status_width, status_origin.y + 1.f),
                fade_color(ui.theme.separator, tokens.elevation.separator_alpha));
    widgets::SetCursorPosY(widgets::GetCursorPosY() + layout.status_bar_top_inset);
    const Point row = widgets::GetCursorScreenPos();
    const Color status_dot = (ctx.active && ctx.active->connected) ? ui.theme.success : ui.theme.accent;
    dl->AddCircleFilled(Point(row.x + 4.f, row.y + 9.f), tokens.control.dot_radius, status_dot);
    widgets::Dummy(Point(12, 18));
    widgets::SameLine();
    widgets::TextColored(tone(ui.theme.muted), "%zu 台设备  ·  %zu 个会话", m.hosts.size(), m.sessions.size());
    const float left_end = widgets::GetItemRectMax().x - widgets::GetWindowPos().x;

    std::string theme_status = std::string("外观：") + theme_mode_label(m.settings.theme);
    if (m.settings.theme == app::ThemeMode::System) theme_status += ui.theme.dark ? " · 深色" : " · 浅色";
    const float theme_room = status_right - left_end - 20.f;
    if (widgets::CalcTextSize(theme_status.c_str()).x > theme_room)
        theme_status = elide(widgets::GetFont(), widgets::GetFontSize(), theme_status, theme_room);
    const float right_width = widgets::CalcTextSize(theme_status.c_str()).x;
    const float right_start = status_right - right_width;

    if (!m.notice.empty()) {
        const float notice_room = right_start - left_end - 30.f;
        if (notice_room > 40.f) {
            const std::string notice = elide(widgets::GetFont(), widgets::GetFontSize(), m.notice, notice_room);
            dl->AddText(widgets::GetFont(), widgets::GetFontSize(),
                        Point(widgets::GetWindowPos().x + left_end + 18.f, row.y + 1.f),
                        fade_color(ui.theme.muted, ctx.notice_alpha), notice.c_str());
        }
    }
    if (!theme_status.empty() && right_start >= left_end + 20.f) {
        widgets::SameLine(right_start);
        kit.label(theme_status);
    }
    if (ctx.active && ctx.active->connected) {
        widgets::SetCursorScreenPos(status_origin);
        ctx.status_hit("##全局状态栏", Point(status_width, ctx.footer_height));
    }
}

} // namespace jianssh::ui
