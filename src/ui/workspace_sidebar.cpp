#include "workspace_sidebar.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

namespace jianssh::ui {

void draw_sidebar(FrameContext& ctx, UiKit& kit) {
    auto& state = ctx.state;
    auto& ui = state.ui;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;
    const auto& fonts = ctx.fonts;

    const float side_alpha = 0.30f + 0.70f * ctx.entry_side;
    const Point side_origin = widgets::GetCursorScreenPos();
    draw_glass_panel(widgets::GetWindowDrawList(), side_origin,
                     Point(side_origin.x + ctx.sidebar_width, side_origin.y + ctx.height),
                     layout.child_rounding, ui.theme, side_alpha, true, tokens.elevation.sidebar_accent_tint);

    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::PushStyleVar(widgets::StyleVar_Alpha, side_alpha);
    // Keep outer sidebar non-scrollable so only "设备滚动列表" owns scrolling.
    widgets::BeginChild("设备导航", Point(ctx.sidebar_width, ctx.height),
                        widgets::ChildFlags_AlwaysUseWindowPadding,
                        widgets::WindowFlags_NoScrollbar | widgets::WindowFlags_NoScrollWithMouse);

    widgets::SetCursorPosY(widgets::GetCursorPosY() + 10.f * (1.f - ctx.entry_raw));

    // ---- Brand header ---------------------------------------------------
    const Point brand = widgets::GetCursorScreenPos();
    kit.draw_brand_icon(brand, layout.sidebar_brand_icon_size);
    widgets::Dummy(Point(layout.sidebar_brand_icon_size, layout.sidebar_brand_icon_size));
    widgets::SameLine(0, tokens.space.md);
    widgets::BeginGroup();
    if (fonts.heading) widgets::PushFont(fonts.heading);
    widgets::TextUnformatted("JianSSH");
    if (fonts.heading) widgets::PopFont();
    if (!ctx.session_layout) widgets::TextColored(tone(ui.theme.muted), "安全连接，从容抵达");
    widgets::EndGroup();
    if (!ctx.session_layout) widgets::Dummy(Point(0, tokens.space.xs));

    // ---- Primary sidebar actions ----------------------------------------
    if (ctx.devices_only && kit.button("返回会话", Point(-1, layout.button_height_small), "返回会话"))
        state.nav.narrow_devices = false;
    if (ctx.session_layout &&
        kit.button("＋ 快速连接", Point(-1, layout.button_height_small), "快速连接", ButtonKind::Primary)) {
        state.form.prepare_connection({}, m);
        state.dialogs.connect_pending = true;
    }
    if (ctx.session_layout) {
        // Reserve this row before selection too: showing it on the first click
        // would move the device name/address away from the second click.
        widgets::BeginDisabled(!ctx.chosen);
        if (kit.button("连接所选设备", Point(-1, layout.button_height_small), "连接所选设备") && ctx.chosen) {
            state.form.prepare_connection(*ctx.chosen, m);
            state.dialogs.connect_pending = true;
        }
        widgets::EndDisabled();
    }
    kit.search_field("搜索名称、地址或用户", state.nav.search.data(), state.nav.search.size(), "搜索设备");
    if (kit.button("＋ 新增设备", Point(-1, layout.button_height), "新增设备")) {
        state.form.prepare_connection({}, m);
        state.dialogs.edit_pending = true;
    }

    // ---- Workspace groups -----------------------------------------------
    kit.hairline_divider(tokens.space.xs, tokens.space.xs);
    std::set<std::string> groups;
    for (const auto& h : m.hosts) if (!h.group.empty()) groups.insert(h.group);
    char group_badge[16]{};
    if (!groups.empty()) std::snprintf(group_badge, sizeof(group_badge), "%zu", groups.size() + 1);
    kit.section_header("工作空间", group_badge[0] ? group_badge : nullptr);

    const float item_width = std::max(80.f, widgets::GetContentRegionAvail().x - 4.f);
    {
        // Vertical Liquid Jelly sliding pill behind the active workspace group.
        const Point group_origin = widgets::GetCursorScreenPos();
        const float step_y = layout.select_height + widgets::GetStyle().ItemSpacing.y;
        int active_group_idx = 0;
        std::uint64_t group_token = anim_key("__all__");
        int idx = 1;
        for (const auto& g : groups) {
            if (state.nav.group == g) {
                active_group_idx = idx;
                group_token = anim_key("grp", anim_key(g));
                break;
            }
            ++idx;
        }
        const auto gpill = ui.pill_anim.sample(anim_key("group_pill"), group_token,
                                               0.f, static_cast<float>(active_group_idx) * step_y,
                                               item_width, layout.select_height, ui.now, ui.reduced_motion);
        draw_jelly_pill(widgets::GetWindowDrawList(),
                        Point(group_origin.x + gpill.x, group_origin.y + gpill.y),
                        Point(group_origin.x + gpill.x + gpill.w, group_origin.y + gpill.y + gpill.h),
                        layout.select_height * 0.5f, gpill.stretch_x, gpill.stretch_y, ui.theme, true, 1.f, gpill.glint);
    }
    if (kit.selectable("全部设备", state.nav.group.empty(), 0, Point(item_width, layout.select_height), "分组全部", false))
        state.nav.group.clear();
    for (const auto& g : groups) {
        if (kit.selectable(g.c_str(), state.nav.group == g, 0, Point(item_width, layout.select_height), ("分组" + g).c_str(), false))
            state.nav.group = g;
    }

    // ---- Filtered device list -------------------------------------------
    std::vector<const store::Host*> filtered;
    int selected_row_idx = -1;
    for (const auto& h : m.hosts) {
        if (!state.nav.group.empty() && h.group != state.nav.group) continue;
        bool match = !state.nav.search[0] ||
                     h.name.find(state.nav.search.data()) != std::string::npos ||
                     h.hostname.find(state.nav.search.data()) != std::string::npos ||
                     h.username.find(state.nav.search.data()) != std::string::npos ||
                     h.serial_port.find(state.nav.search.data()) != std::string::npos;
        if (!match) {
            for (const auto& tag : h.tags) {
                if (tag.find(state.nav.search.data()) != std::string::npos) {
                    match = true;
                    break;
                }
            }
        }
        if (match) {
            if (h.id == state.nav.selected_host) selected_row_idx = static_cast<int>(filtered.size());
            filtered.push_back(&h);
        }
    }

    kit.hairline_divider(tokens.space.xs, tokens.space.xs);
    char count_badge[32]{};
    if (filtered.size() == m.hosts.size()) std::snprintf(count_badge, sizeof(count_badge), "%zu", m.hosts.size());
    else std::snprintf(count_badge, sizeof(count_badge), "%zu/%zu", filtered.size(), m.hosts.size());
    kit.section_header("设备列表", count_badge);

    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    const float footer_divider_h = tokens.space.sm + widgets::GetStyle().ItemSpacing.y;
    const float settings_space = layout.button_height_small + widgets::GetStyle().ItemSpacing.y + footer_divider_h;
    const float list_height = std::max(layout.device_list_min_height, widgets::GetContentRegionAvail().y - settings_space);
    widgets::BeginChild("设备滚动列表", Point(0, list_height), false);

    const auto dev_scroll = ui.scroll_anim.update(
        anim_key("device_list_scroll"), widgets::GetScrollY(), widgets::GetScrollMaxY(),
        widgets::GetIO().MouseWheel, widgets::IsWindowHovered(widgets::HoveredFlags_ChildWindows),
        widgets::IsMouseDown(0), layout.device_row_height * 2.2f, ui.now, ui.reduced_motion);
    if (dev_scroll.apply_scroll) widgets::SetScrollY(dev_scroll.scroll_y);

    if (m.hosts.empty()) {
        const Point ea = widgets::GetCursorScreenPos();
        const float ew = widgets::GetContentRegionAvail().x;
        const float pad = tokens.space.lg;
        const float inner_w = std::max(40.f, ew - pad * 2.f);
        const char* empty_title = "还没有保存的设备";
        const char* empty_desc = "新增设备以长期管理，或使用快速连接直接接入。";
        const float desc_h = widgets::CalcTextSize(empty_desc, nullptr, false, inner_w).y;
        const float card_h = pad * 2.f + widgets::GetTextLineHeight() + tokens.space.xs + desc_h;
        if (list_height >= card_h) {
            auto* dl = widgets::GetWindowDrawList();
            draw_elevated_card(dl, ea, Point(ea.x + ew, ea.y + card_h), tokens.radius.lg, ui.theme, side_alpha, false);
            widgets::SetCursorScreenPos(Point(ea.x + pad, ea.y + pad));
            widgets::TextColored(tone(ui.theme.ink), "%s", empty_title);
            widgets::SetCursorScreenPos(Point(ea.x + pad, ea.y + pad + widgets::GetTextLineHeight() + tokens.space.xs));
            widgets::PushStyleColor(widgets::Col_Text, tone(ui.theme.muted));
            widgets::PushTextWrapPos(widgets::GetCursorPosX() + inner_w);
            widgets::TextUnformatted(empty_desc);
            widgets::PopTextWrapPos();
            widgets::PopStyleColor();
            widgets::SetCursorScreenPos(ea);
            widgets::Dummy(Point(ew, card_h));
        } else {
            widgets::TextColored(tone(ui.theme.muted), "%s", empty_title);
        }
    } else if (filtered.empty()) {
        widgets::TextColored(tone(ui.theme.muted), "没有匹配的设备");
    }

    bool any_hover = false;
    const Point list_origin = widgets::GetCursorScreenPos();
    const float list_step = layout.device_row_height + widgets::GetStyle().ItemSpacing.y;
    const float list_w = widgets::GetContentRegionAvail().x;
    if (selected_row_idx >= 0) {
        const auto dpill = ui.pill_anim.sample(anim_key("device_pill"), static_cast<std::uint64_t>(state.nav.selected_host),
                                               0.f, static_cast<float>(selected_row_idx) * list_step,
                                               list_w, layout.device_row_height, ui.now, ui.reduced_motion);
        auto* dl = widgets::GetWindowDrawList();
        const Point pa(list_origin.x + dpill.x, list_origin.y + dpill.y + dev_scroll.rubber_offset * 0.4f);
        const Point pb(pa.x + dpill.w, pa.y + dpill.h);
        draw_jelly_pill(dl, pa, pb, layout.device_outline_rounding, dpill.stretch_x, dpill.stretch_y, ui.theme, true, 1.f, dpill.glint);
        const float bar_h = std::max(14.f, dpill.h * 0.44f);
        const float bar_y = (pa.y + pb.y - bar_h) * 0.5f;
        dl->AddRectFilled(Point(pa.x + 3.5f, bar_y), Point(pa.x + 6.2f, bar_y + bar_h), ui.theme.accent_hover, 2.f);
    }

    widgets::VisibleRows clipper;
    clipper.Begin(static_cast<int>(filtered.size()), static_cast<int>(list_step));
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const auto& h = *filtered[i];
            widgets::PushID(static_cast<int>(h.id));
            auto pos = widgets::GetCursorScreenPos();
            pos.y += dev_scroll.rubber_offset * 0.4f;
            const float row_width = widgets::GetContentRegionAvail().x;
            const std::uint64_t row_key = anim_key("devrow", static_cast<std::uint64_t>(h.id));
            const float hover_value = ui.hover_anim.factor(row_key, ui.now, ui.reduced_motion);
            widgets::PushStyleColor(widgets::Col_Header, rgba(0, 0, 0, 0));
            widgets::PushStyleColor(widgets::Col_HeaderHovered, rgba(0, 0, 0, 0));
            widgets::PushStyleColor(widgets::Col_HeaderActive, rgba(0, 0, 0, 0));
            if (widgets::Selectable("##设备", h.id == state.nav.selected_host,
                                    widgets::SelectableFlags_AllowDoubleClick, Point(0, layout.device_row_height))) {
                state.nav.selected_host = h.id;
                ui.selection.start(0, 1, ui.now, std::chrono::duration<double>(motion.selection),
                                   Easing::EaseOutCubic, ui.reduced_motion);
                state.form.prepare_connection(h, m);
            }
            if (ctx.double_clicked(row_key)) {
                if (h.connection_type == "ssh" && cb.open_host) ctx.open_host_id = h.id;
                else state.dialogs.connect_pending = true; // Keep explicit serial-open confirmation.
            }
            widgets::PopStyleColor(3);
            const bool over = widgets::IsItemHovered();
            any_hover |= over;
            ui.hover_anim.observe(row_key, over, ui.now, ui.reduced_motion);
            auto* dl = widgets::GetWindowDrawList();
            const bool selected = h.id == state.nav.selected_host;
            if (!selected && hover_value > 0.005f) {
                const Point rb(pos.x + row_width, pos.y + layout.device_row_height);
                const float hover_fill = ui.theme.dark ? tokens.elevation.hover_fill_dark : tokens.elevation.hover_fill_light;
                dl->AddRectFilled(pos, rb, fade_color(ui.theme.ink, hover_fill * hover_value), layout.device_outline_rounding);
                draw_glass_rim(dl, pos, rb, layout.device_outline_rounding,
                               fade_color(ui.theme.glass_rim_top, 0.42f * hover_value),
                               fade_color(ui.theme.glass_rim_bottom, 0.28f * hover_value), 0.9f);
            }
            const float avatar = layout.device_avatar_size;
            kit.draw_avatar(Point(pos.x + tokens.space.md, pos.y + (layout.device_row_height - avatar) * 0.5f),
                            avatar, h.name, static_cast<std::uint64_t>(h.id));

            const bool is_serial = h.connection_type == "serial";
            const char* proto_tag = is_serial ? "串口" : "SSH";
            const float tag_w = kit.measure_badge_width(proto_tag);
            const bool show_tag = row_width >= 188.f;
            const float title_width = std::max(20.f, row_width - layout.device_row_text_x - (show_tag ? tag_w + 14.f : 10.f));
            const float addr_width = std::max(20.f, row_width - layout.device_row_text_x - 10.f);
            const float font_size = widgets::GetFontSize();
            const Font* row_font = widgets::GetFont();
            dl->AddText(Point(pos.x + layout.device_row_text_x, pos.y + layout.device_row_title_dy),
                        ui.theme.ink, elide(row_font, font_size, h.name, title_width).c_str());
            if (show_tag) {
                kit.draw_badge(dl, Point(pos.x + row_width - tag_w - 8.f, pos.y + layout.device_row_title_dy - 2.f),
                               proto_tag,
                               is_serial ? fade_color(ui.theme.warning, ui.theme.dark ? 0.22f : 0.16f) : ui.theme.accent_subtle,
                               is_serial ? ui.theme.warning : ui.theme.accent_text,
                               fade_color(is_serial ? ui.theme.warning : ui.theme.accent, 0.35f));
            }
            const std::string address = is_serial ? ("串口 · " + h.serial_port) : (h.username + "@" + h.hostname);
            dl->AddText(Point(pos.x + layout.device_row_text_x, pos.y + layout.device_row_address_dy),
                        ui.theme.muted, elide(row_font, font_size, address, addr_width).c_str());

            if (kit.begin_glass_context_menu("设备操作")) {
                if (kit.glass_menu_item("连接")) { state.form.prepare_connection(h, m); state.dialogs.connect_pending = true; }
                if (kit.glass_menu_item("编辑设备")) { state.form.prepare_connection(h, m); state.dialogs.edit_pending = true; }
                if (kit.glass_menu_item("删除设备", nullptr, true, true)) { state.form.prepare_connection(h, m); state.dialogs.delete_pending = true; }
                kit.end_glass_popup();
            }
            widgets::PopID();
        }
    }
    if (any_hover != ui.hovered) {
        ui.hovered = any_hover;
        ui.animate(ui.hover, any_hover ? 1 : 0, m, motion.hover_in);
    }
    widgets::EndChild();
    widgets::PopStyleColor();

    kit.hairline_divider(tokens.space.xs, tokens.space.xxs);
    if (kit.button("偏好设置", Point(-1, layout.button_height_small), "偏好设置", ButtonKind::Quiet))
        state.dialogs.settings_pending = true;
    widgets::EndChild();
    widgets::PopStyleVar();
    widgets::PopStyleColor();
}

} // namespace jianssh::ui
