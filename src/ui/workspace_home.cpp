#include "workspace_home.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <string_view>

namespace jianssh::ui {
namespace {

struct CapabilityItem {
    const char* badge;
    const char* title;
    const char* summary;
    const char* compact_line;
};

constexpr std::array<CapabilityItem, 3> kCapabilities = {{
    {"01", "SSH 与串口", "多标签非阻塞终端与本地串口，支持密码、私钥与代理", "SSH/串口多标签终端与非阻塞会话"},
    {"02", "SFTP 双栏", "双栏浏览与拖拽批传，支持暂停恢复与同名冲突保护", "SFTP双栏文件传输、暂停恢复与冲突保护"},
    {"03", "安全与监控", "首次指纹独立核验，本地加密凭据与实时资源监控", "首次指纹独立核验、加密凭据与资源监控"},
}};

// Draw a wrapped block horizontally centered line-by-line or cleanly elided.
float measure_wrapped_height(const Font* font, float fs, const char* text, float max_w) {
    if (!font || !text || !*text) return 0.f;
    return font->measure(fs, 0.f, std::max(24.f, max_w), text).y;
}

void draw_centered_block(Canvas* dl, const Font* font, float fs, float center_x, float y,
                         float max_w, Color color, const char* text) {
    if (!dl || !font || !text || !*text) return;
    const float w = std::max(24.f, max_w);
    const Point single = font->measure(fs, 0.f, 0.f, text);
    if (single.x <= w) {
        dl->AddText(font, fs, Point(center_x - single.x * 0.5f, y), color, text);
    } else {
        const Point wrapped = font->measure(fs, 0.f, w, text);
        const float block_w = std::min(w, wrapped.x);
        dl->AddText(font, fs, Point(center_x - block_w * 0.5f, y), color, text, nullptr, w);
    }
}

} // namespace

void draw_home_toolbar(FrameContext& ctx, UiKit& kit, float header_width) {
    auto& state = ctx.state;
    const auto& m = ctx.model;
    const auto& fonts = ctx.fonts;
    const auto& theme = state.ui.theme;

    const Point toolbar = widgets::GetCursorScreenPos();
    const char* quick_label = "＋ 快速连接";
    const float action_gap = layout.header_action_gap;
    const float title_gap = layout.header_title_gap;
    auto command_width = [](const char* text, float preferred) {
        return std::max(preferred, widgets::CalcTextSize(text).x + 2.f * widgets::GetStyle().FramePadding.x);
    };

    const float quick_w = std::min(header_width, command_width(quick_label, 112.f));
    const float connect_w = command_width("连接设备", 96.f);
    const float small_w = command_width("编辑", 52.f);
    const float button_h = std::max(layout.button_height_small, widgets::GetFrameHeight());

    if (fonts.heading) widgets::PushFont(fonts.heading);
    const Point title_size = widgets::CalcTextSize("连接工作台");
    if (fonts.heading) widgets::PopFont();

    char status_chip[48]{};
    if (ctx.chosen) std::snprintf(status_chip, sizeof(status_chip), "已选 · %s", ctx.chosen->name.c_str());
    else if (m.hosts.empty()) std::snprintf(status_chip, sizeof(status_chip), "未配置设备");
    else std::snprintf(status_chip, sizeof(status_chip), "就绪 · %zu 台设备", m.hosts.size());

    const float raw_chip_w = kit.measure_badge_width(status_chip);
    const float chip_w = std::min(raw_chip_w, 180.f);
    const float room = header_width - title_size.x - title_gap;
    const bool inline_actions = room >= quick_w;
    const bool show_connect = room >= quick_w + action_gap + connect_w;
    const bool full_actions = room >= quick_w + action_gap + connect_w + 2.f * (action_gap + small_w);
    const float divider_extra = (show_connect) ? 10.f : 0.f;
    const float actions_w = quick_w + (show_connect ? action_gap + divider_extra + connect_w : 0.f) +
                            (full_actions ? 2.f * (action_gap + small_w) : 0.f);
    const bool show_chip = inline_actions && (room - actions_w >= chip_w + 16.f);

    const float row_h = std::max(title_size.y, button_h);
    if (fonts.heading) widgets::PushFont(fonts.heading);
    if (inline_actions) widgets::SetCursorScreenPos(Point(toolbar.x, toolbar.y + (row_h - title_size.y) * 0.5f));
    widgets::TextUnformatted("连接工作台");
    if (fonts.heading) widgets::PopFont();

    if (show_chip) {
        auto* dl = widgets::GetWindowDrawList();
        const float badge_fs = widgets::GetFontSize() * tokens.typography.badge_scale;
        const std::string chip_text = elide(widgets::GetFont(), badge_fs, status_chip, chip_w - layout.badge_padding_x * 2.f);
        kit.draw_badge(dl,
                       Point(toolbar.x + title_size.x + tokens.space.lg, toolbar.y + (row_h - layout.badge_height) * 0.5f),
                       chip_text.c_str(),
                       ctx.chosen ? theme.accent_subtle : theme.badge_bg,
                       ctx.chosen ? theme.accent_text : theme.muted,
                       ctx.chosen ? fade_color(theme.accent, 0.36f) : theme.border_subtle);
    }

    if (inline_actions) {
        widgets::SetCursorScreenPos(Point(toolbar.x + header_width - actions_w, toolbar.y + (row_h - button_h) * 0.5f));
    }
    if (kit.button(quick_label, Point(inline_actions ? quick_w : header_width, button_h), "快速连接", ButtonKind::Primary)) {
        state.form.prepare_connection({}, m);
        state.dialogs.connect_pending = true;
    }

    widgets::BeginDisabled(!ctx.chosen);
    if (show_connect) {
        const Point after_primary = widgets::GetItemRectMax();
        const float sep_x = after_primary.x + action_gap + 4.f;
        widgets::GetWindowDrawList()->AddLine(
            Point(sep_x, toolbar.y + (row_h - button_h * 0.56f) * 0.5f),
            Point(sep_x, toolbar.y + (row_h + button_h * 0.56f) * 0.5f),
            fade_color(theme.separator, tokens.elevation.separator_alpha), 1.f);
        widgets::SameLine(0, action_gap + divider_extra);
        if (kit.button("连接设备", Point(connect_w, button_h), "连接设备") && ctx.chosen) {
            state.form.prepare_connection(*ctx.chosen, m);
            state.dialogs.connect_pending = true;
        }
    }
    if (full_actions) {
        widgets::SameLine(0, action_gap);
        if (kit.button("编辑", Point(small_w, button_h), "编辑设备") && ctx.chosen) {
            state.form.prepare_connection(*ctx.chosen, m);
            state.dialogs.edit_pending = true;
        }
        widgets::SameLine(0, action_gap);
        if (kit.button("删除", Point(small_w, button_h), "删除设备") && ctx.chosen) {
            state.form.prepare_connection(*ctx.chosen, m);
            state.dialogs.delete_pending = true;
        }
    }
    widgets::EndDisabled();

    // Ensure cursor lands strictly below the toolbar row even when inline_actions is active.
    if (inline_actions) {
        widgets::SetCursorScreenPos(Point(toolbar.x, toolbar.y + row_h + widgets::GetStyle().ItemSpacing.y));
    }
    kit.hairline_divider(2.f, 4.f);
}

void draw_welcome_page(FrameContext& ctx, UiKit& kit) {
    auto& state = ctx.state;
    const auto& m = ctx.model;
    const auto& fonts = ctx.fonts;
    const auto& theme = state.ui.theme;
    const float alpha = state.ui.page_alpha;

    const Point avail = widgets::GetContentRegionAvail();
    const Font* body_font = widgets::GetFont();
    const float body_fs = widgets::GetFontSize();
    const Font* head_font = fonts.heading ? fonts.heading : body_font;
    const float head_fs = head_font ? head_font->size : body_fs;

    // Three responsive layout tiers so the entire home view fits on one screen
    // across default, regular, compact, and mobile viewports with zero clipping.
    const bool wide_cards = avail.x >= tokens.breakpoint.welcome_wide_cards && avail.y >= 415.f;
    const bool tight = avail.y < tokens.breakpoint.welcome_tight_height || avail.x < tokens.breakpoint.welcome_compact_width;
    const bool ultra_tight = avail.y < 325.f;

    const float side_margin = std::min(28.f, avail.x * 0.05f);
    const float content_w = std::max(140.f, std::min(wide_cards ? layout.welcome_max_width : layout.welcome_card_max_width,
                                                     avail.x - side_margin * 2.f));

    const float icon_size = ultra_tight ? 38.f : (tight ? layout.welcome_hero_icon_compact : layout.welcome_hero_icon);
    const float halo_pad = ultra_tight ? 8.f : layout.welcome_hero_halo_pad;
    const float hero_head_fs = (avail.x < 290.f || ultra_tight) ? std::min(head_fs, 20.f) : head_fs;

    const char* hero_title = "下一段旅程，从安全连接开始";
    std::string hero_subtitle;
    if (ctx.chosen) {
        hero_subtitle = "当前已选「" + ctx.chosen->name + "」，可直接发起连接或切换设备";
    } else if (m.hosts.empty()) {
        hero_subtitle = "设备库为空，新增设备或发起快速连接即可开始工作";
    } else {
        hero_subtitle = "设备库已就绪（" + std::to_string(m.hosts.size()) + "台设备），双击左侧列表或点击下方立即连接";
    }
    const char* footer_note = "设备配置存于本机SQLite，密码不写入设备库，后台异步连接与认证";

    const float title_h = measure_wrapped_height(head_font, hero_head_fs, hero_title, content_w);
    const float sub_fs = body_fs * (ultra_tight ? 0.90f : 0.96f);
    const float sub_h = measure_wrapped_height(body_font, sub_fs, hero_subtitle.c_str(), content_w);
    const float foot_fs = body_fs * tokens.typography.caption_scale;
    const bool show_footer = !ultra_tight && avail.y >= 340.f;
    const float foot_h = show_footer ? measure_wrapped_height(body_font, foot_fs, footer_note, content_w) : 0.f;

    // Pre-calculate action card & capability section heights for exact optical centering.
    const float gap_after_icon = ultra_tight ? 8.f : (tight ? 10.f : 14.f);
    const float gap_title_sub = ultra_tight ? 4.f : 6.f;
    const float gap_after_sub = ultra_tight ? 10.f : (tight ? 12.f : 16.f);
    const float gap_sections = ultra_tight ? 8.f : (tight ? 10.f : 14.f);
    const float gap_before_foot = ultra_tight ? 6.f : 12.f;

    const float cta_h = ultra_tight ? layout.button_height : (tight ? layout.button_height_large : layout.button_height_xl);
    const float action_card_w = wide_cards ? std::min(content_w, 540.f) : content_w;
    const float action_pad_x = std::min(20.f, action_card_w * 0.06f);
    const float action_pad_y = ultra_tight ? 10.f : (tight ? 11.f : 14.f);
    const float action_inner_w = std::max(80.f, action_card_w - action_pad_x * 2.f);
    const bool show_secondary_cta = action_inner_w >= 306.f;
    const float primary_btn_w = show_secondary_cta
        ? std::min(layout.welcome_button_width, (action_inner_w - tokens.space.md) * 0.58f)
        : std::min(action_inner_w, layout.welcome_button_width);
    const float secondary_btn_w = show_secondary_cta
        ? std::min(layout.welcome_secondary_btn_width, action_inner_w - primary_btn_w - tokens.space.md)
        : 0.f;

    // Wide layout: separate Action Card + 3-column Capability Cards.
    float wide_action_h = 0.f;
    float wide_caps_h = 0.f;
    float compact_card_h = 0.f;
    std::array<float, 3> compact_row_h{};
    const float compact_step_gap = ultra_tight ? 4.f : 6.f;
    const float compact_steps_w = std::min(action_inner_w, 368.f);
    const float compact_text_w = std::max(40.f, compact_steps_w - 36.f);

    if (wide_cards) {
        const float cue_h = body_fs * tokens.typography.caption_scale;
        wide_action_h = action_pad_y * 2.f + cue_h + tokens.space.md + cta_h;

        const float tile_gap = layout.welcome_feature_gap;
        const float tile_w = (content_w - tile_gap * 2.f) / 3.f;
        const float tile_pad_x = 13.f;
        const float tile_pad_y = 12.f;
        const float tile_inner_w = std::max(40.f, tile_w - tile_pad_x * 2.f);
        const float desc_fs = body_fs * tokens.typography.caption_scale;
        float max_desc_h = 0.f;
        for (const auto& item : kCapabilities) {
            max_desc_h = std::max(max_desc_h, measure_wrapped_height(body_font, desc_fs, item.summary, tile_inner_w));
        }
        wide_caps_h = tile_pad_y * 2.f + layout.badge_height + tokens.space.sm + max_desc_h;
    } else {
        float steps_total = 2.f * compact_step_gap;
        const float item_fs = ultra_tight ? body_fs * 0.92f : body_fs;
        for (int i = 0; i < 3; ++i) {
            const float th = measure_wrapped_height(body_font, item_fs, kCapabilities[i].compact_line, compact_text_w);
            compact_row_h[i] = std::max(ultra_tight ? 22.f : 25.f, th);
            steps_total += compact_row_h[i];
        }
        compact_card_h = action_pad_y * 2.f + steps_total + (ultra_tight ? 8.f : 11.f) + cta_h;
    }

    const float total_h = halo_pad + icon_size + gap_after_icon + title_h + gap_title_sub + sub_h + gap_after_sub +
                          (wide_cards ? (wide_action_h + gap_sections + wide_caps_h) : compact_card_h) +
                          (show_footer ? (gap_before_foot + foot_h) : 0.f) + 6.f;

    // Suppress scrollbars and wheel scroll on all default & regular sizes;
    // only allow fallback scroll if viewport height is extremely tiny.
    const bool allow_scroll = avail.y < tokens.breakpoint.welcome_scroll_height && total_h > avail.y + 4.f;
    const widgets::WindowFlags welcome_flags = allow_scroll
        ? widgets::WindowFlags_None
        : (widgets::WindowFlags_NoScrollbar | widgets::WindowFlags_NoScrollWithMouse);

    widgets::SetCursorPosY(widgets::GetCursorPosY() + std::clamp(state.ui.page_offset_y, -16.f, 20.f));
    widgets::PushStyleVar(widgets::StyleVar_Alpha, alpha);
    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild("欢迎卡片", Point(0, 0), false, welcome_flags);

    const Point region = widgets::GetContentRegionAvail();
    const Point origin_screen = widgets::GetCursorScreenPos();
    const float center_x = origin_screen.x + region.x * 0.5f;
    const float free_y = std::max(0.f, region.y - total_h);
    const float top_offset = std::max(halo_pad + 2.f, free_y * layout.welcome_top_ratio);
    auto* dl = widgets::GetWindowDrawList();

    float y = origin_screen.y + top_offset;

    // ---- 1. Hero emblem (padded so halo ring never clips) ---------------
    const Point icon_pos(center_x - icon_size * 0.5f, y);
    const Point icon_c(center_x, y + icon_size * 0.5f);
    draw_soft_orb(dl, icon_c, icon_size * 0.85f + halo_pad, fade_color(theme.accent, (theme.dark ? 0.36f : 0.26f) * alpha));
    dl->AddCircleFilled(icon_c, icon_size * 0.5f + halo_pad - 2.f,
                        fade_color(theme.glass_bg_strong, (theme.dark ? 0.44f : 0.72f) * alpha), 48);
    dl->AddCircle(icon_c, icon_size * 0.5f + halo_pad - 2.f, fade_color(theme.glass_rim_top, 0.72f * alpha), 48, 1.15f);
    kit.draw_brand_icon(icon_pos, icon_size);
    y += icon_size + gap_after_icon;

    // ---- 2. Hero title & status subtitle --------------------------------
    draw_centered_block(dl, head_font, hero_head_fs, center_x, y, content_w, fade_color(theme.ink, alpha), hero_title);
    y += title_h + gap_title_sub;

    draw_centered_block(dl, body_font, sub_fs, center_x, y, content_w, fade_color(theme.muted, alpha), hero_subtitle.c_str());
    y += sub_h + gap_after_sub;

    // ---- 3. Primary action surface + Core capability cards --------------
    if (wide_cards) {
        // Elevated Hero CTA Card
        const Point card_a(center_x - action_card_w * 0.5f, y);
        const Point card_b(card_a.x + action_card_w, card_a.y + wide_action_h);
        draw_elevated_card(dl, card_a, card_b, layout.welcome_card_rounding, theme, alpha, true);

        const float cue_fs = body_fs * tokens.typography.caption_scale;
        const std::string cue_text = ctx.chosen
            ? ("快速启动 · 将以「" + ctx.chosen->name + "」作为连接目标")
            : "快速启动 · 支持 SSH 密码 / 私钥 / Agent 与本地串口直连";
        draw_centered_block(dl, body_font, cue_fs, center_x, card_a.y + action_pad_y,
                            action_inner_w, fade_color(theme.accent_text, 0.94f * alpha), cue_text.c_str());

        const float row_w = show_secondary_cta ? (primary_btn_w + tokens.space.md + secondary_btn_w) : primary_btn_w;
        const float btn_y = card_b.y - action_pad_y - cta_h;
        widgets::SetCursorScreenPos(Point(center_x - row_w * 0.5f, btn_y));
        if (kit.button("开始第一次连接", Point(primary_btn_w, cta_h), "开始第一次连接", ButtonKind::Primary)) {
            state.form.prepare_connection(ctx.chosen ? *ctx.chosen : store::Host{}, m);
            state.dialogs.connect_pending = true;
        }
        if (show_secondary_cta) {
            widgets::SameLine(0, tokens.space.md);
            if (kit.button("＋ 新增设备", Point(secondary_btn_w, cta_h), "主页新增设备", ButtonKind::Secondary)) {
                state.form.prepare_connection({}, m);
                state.dialogs.edit_pending = true;
            }
        }
        y = card_b.y + gap_sections;

        // 3-Column Core Capability Strip
        const float tile_gap = layout.welcome_feature_gap;
        const float tile_w = (content_w - tile_gap * 2.f) / 3.f;
        const float start_x = center_x - content_w * 0.5f;
        const float tile_pad_x = 13.f;
        const float tile_pad_y = 12.f;
        const float tile_inner_w = std::max(40.f, tile_w - tile_pad_x * 2.f);
        const float desc_fs = body_fs * tokens.typography.caption_scale;

        for (int i = 0; i < 3; ++i) {
            const auto& item = kCapabilities[i];
            const Point ta(start_x + static_cast<float>(i) * (tile_w + tile_gap), y);
            const Point tb(ta.x + tile_w, ta.y + wide_caps_h);
            draw_elevated_card(dl, ta, tb, layout.welcome_feature_rounding, theme, alpha, false);

            const float badge_w = kit.measure_badge_width(item.badge);
            kit.draw_badge(dl, Point(ta.x + tile_pad_x, ta.y + tile_pad_y), item.badge,
                           fade_color(theme.accent_subtle, alpha),
                           fade_color(theme.accent_text, alpha),
                           fade_color(theme.accent, 0.35f * alpha));

            if (body_font) {
                const float title_x = ta.x + tile_pad_x + badge_w + tokens.space.md;
                const float title_max_w = std::max(24.f, tb.x - tile_pad_x - title_x);
                const std::string title_shown = elide(body_font, body_fs, item.title, title_max_w);
                dl->AddText(body_font, body_fs,
                            Point(title_x, ta.y + tile_pad_y + (layout.badge_height - body_fs) * 0.5f),
                            fade_color(theme.ink, alpha), title_shown.c_str());
                dl->AddText(body_font, desc_fs,
                            Point(ta.x + tile_pad_x, ta.y + tile_pad_y + layout.badge_height + tokens.space.sm),
                            fade_color(theme.muted, alpha), item.summary, nullptr, tile_inner_w);
            }
        }
        y += wide_caps_h;
    } else {
        // Compact single card for tight desktop or narrow mobile viewports.
        const Point card_a(center_x - action_card_w * 0.5f, y);
        const Point card_b(card_a.x + action_card_w, card_a.y + compact_card_h);
        draw_elevated_card(dl, card_a, card_b, layout.welcome_card_rounding, theme, alpha, true);

        const float steps_x = card_a.x + (action_card_w - compact_steps_w) * 0.5f;
        const float item_fs = ultra_tight ? body_fs * 0.92f : body_fs;
        float sy = card_a.y + action_pad_y;
        for (int i = 0; i < 3; ++i) {
            const float rh = compact_row_h[i];
            const float badge_r = ultra_tight ? 10.5f : 11.5f;
            const Point badge_c(steps_x + badge_r + 1.f, sy + rh * 0.5f);
            dl->AddCircleFilled(badge_c, badge_r, fade_color(theme.accent_subtle, alpha), 24);
            dl->AddCircle(badge_c, badge_r, fade_color(theme.accent_text, 0.55f * alpha), 24, 1.0f);
            const float num_fs = item_fs * tokens.typography.badge_scale;
            if (body_font) {
                const Point nts = body_font->measure(num_fs, 1000.f, 0.f, kCapabilities[i].badge);
                dl->AddText(body_font, num_fs,
                            Point(badge_c.x - nts.x * 0.5f, badge_c.y - nts.y * 0.5f),
                            fade_color(theme.accent_text, alpha), kCapabilities[i].badge);
                const float th = measure_wrapped_height(body_font, item_fs, kCapabilities[i].compact_line, compact_text_w);
                dl->AddText(body_font, item_fs,
                            Point(steps_x + badge_r * 2.f + 12.f, sy + (rh - th) * 0.5f),
                            fade_color(theme.ink, alpha), kCapabilities[i].compact_line, nullptr, compact_text_w);
            }
            sy += rh + compact_step_gap;
        }

        const float row_w = show_secondary_cta ? (primary_btn_w + tokens.space.md + secondary_btn_w) : primary_btn_w;
        widgets::SetCursorScreenPos(Point(center_x - row_w * 0.5f, card_b.y - action_pad_y - cta_h));
        if (kit.button("开始第一次连接", Point(primary_btn_w, cta_h), "开始第一次连接", ButtonKind::Primary)) {
            state.form.prepare_connection(ctx.chosen ? *ctx.chosen : store::Host{}, m);
            state.dialogs.connect_pending = true;
        }
        if (show_secondary_cta) {
            widgets::SameLine(0, tokens.space.md);
            if (kit.button("＋ 新增设备", Point(secondary_btn_w, cta_h), "主页新增设备", ButtonKind::Secondary)) {
                state.form.prepare_connection({}, m);
                state.dialogs.edit_pending = true;
            }
        }
        y = card_b.y;
    }

    // ---- 4. Quiet security caption --------------------------------------
    if (show_footer) {
        y += gap_before_foot;
        draw_centered_block(dl, body_font, foot_fs, center_x, y, content_w,
                            fade_color(theme.muted, 0.86f * alpha), footer_note);
        y += foot_h;
    }

    // Advance child content height strictly to actual rendered bottom (for extreme fallback scroll).
    widgets::SetCursorScreenPos(Point(origin_screen.x, origin_screen.y));
    widgets::Dummy(Point(std::max(1.f, region.x), std::max(1.f, y - origin_screen.y)));

    widgets::EndChild();
    widgets::PopStyleColor();
    widgets::PopStyleVar();
}

} // namespace jianssh::ui
