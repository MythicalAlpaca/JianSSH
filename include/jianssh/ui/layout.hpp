#pragma once
// Layout contract: every size, gap and breakpoint the workspace uses, derived
// from the unified DesignTokens vocabulary in tokens.hpp.
//
// Nothing in the drawing code invents a number. Regions are computed from the
// available width so columns always sum to exactly the space they were given,
// and every hand-drawn element is clipped to the rectangle it was allocated.
#include "jianssh/ui/tokens.hpp"
#include <algorithm>

namespace jianssh::ui {

struct Layout {
    // ---- Window chrome -------------------------------------------------
    float window_padding_x   = tokens.space.lg;
    float window_padding_y   = 10.f;
    float frame_padding_x    = 10.f;
    float frame_padding_y    = tokens.space.sm;
    float item_spacing       = tokens.space.sm;
    float section_spacing    = 18.f;
    float frame_rounding     = 17.f;
    float child_rounding     = tokens.radius.panel;
    float popup_rounding     = tokens.radius.panel;
    float menu_rounding      = tokens.radius.xl;
    float tooltip_rounding   = tokens.space.lg;
    float window_rounding    = 0.f;
    float scrollbar_size     = tokens.radius.sm;
    float scrollbar_rounding = tokens.radius.xs;
    float grab_rounding      = tokens.space.sm;
    float grab_min_size      = 24.f;
    float tab_rounding       = tokens.radius.xl;
    float disabled_alpha     = tokens.elevation.disabled_alpha;
    float popup_padding      = tokens.space.sm;
    float modal_padding_x    = tokens.space.xxl;
    float modal_padding_y    = 18.f;

    // ---- Regions --------------------------------------------------------
    float status_bar_height          = 22.f;
    float status_bar_top_inset       = tokens.space.xs;
    // Full-width desktop footer; clamped naturally to available window width.
    float status_bar_max_width       = 8192.f;
    float sidebar_ratio              = 0.22f;
    float sidebar_min                = 220.f;
    float sidebar_max                = 280.f;
    float sidebar_brand_icon_size    = 32.f;
    float sidebar_section_gap        = tokens.space.md;
    float central_min                = 210.f;
    float column_gap                 = tokens.space.md;
    float region_min_height          = 100.f;
    float session_padding            = tokens.space.md;
    float session_spacing            = 5.f;
    float session_sidebar_ratio      = 0.16f;
    float session_sidebar_min        = 170.f;
    float session_sidebar_max        = 236.f;
    float session_sidebar_breakpoint = tokens.breakpoint.session_sidebar_width;
    float session_sidebar_min_height = tokens.breakpoint.session_sidebar_height;
    float session_sidebar_gap        = tokens.space.md;
    float session_tab_bar_height     = 38.f;
    float header_action_gap          = tokens.space.sm;
    float header_title_gap           = tokens.space.lg;

    // ---- Device list ----------------------------------------------------
    float device_row_height       = 48.f;
    float device_row_text_x       = 46.f;
    float device_row_title_dy     = tokens.space.sm;
    float device_row_address_dy   = 25.f;
    float device_avatar_size      = 30.f;
    float device_outline_rounding = tokens.radius.xl;
    float device_hover_alpha      = 46.f;
    float device_list_min_height  = 45.f;

    // ---- Session tabs ---------------------------------------------------
    float tab_bar_height = 42.f;
    float tab_min_width  = 124.f;
    float tab_max_width  = 240.f;
    float tab_height     = tokens.control.button_sm;
    float tab_gap        = tokens.space.xs;

    // ---- Controls -------------------------------------------------------
    float button_height       = tokens.control.button_md;
    float button_height_large = tokens.control.button_lg;
    float button_height_small = tokens.control.button_sm;
    float button_height_xl    = tokens.control.button_xl;
    float select_height       = tokens.control.select_height;
    float menu_row_height     = tokens.control.menu_row_height;
    float icon_button_small   = tokens.control.icon_btn_sm;
    float icon_button_size    = tokens.control.icon_btn_md;
    float chip_height         = tokens.control.chip_height;
    float badge_height        = tokens.control.badge_height;
    float badge_padding_x     = tokens.control.badge_pad_x;
    float input_port_width    = 110.f;
    float note_field_height   = 64.f;
    float progress_bar_height = tokens.control.progress_height;
    float segment_height      = tokens.control.segment_height;
    float segment_padding     = tokens.control.segment_padding;
    float segment_rounding    = 17.f;

    // ---- Modals ---------------------------------------------------------
    float modal_width_device       = 620.f;
    float modal_width_settings     = 520.f;
    float modal_width_confirm      = 408.f;
    float modal_width_paste        = 540.f;
    float modal_width_trust        = 500.f;
    float modal_width_operation    = 420.f;
    float modal_width_conflict     = 468.f;
    float confirm_min_width        = 270.f;
    float confirm_viewport_margin  = tokens.space.lg;
    float confirm_padding          = 18.f;
    float confirm_footer_gap       = 10.f;
    float confirm_button_min       = 92.f;
    float modal_viewport_margin    = 32.f;
    float modal_min_width          = 280.f;
    // Space reserved outside the scrolling body: window padding, sheet header
    // and the fixed footer row. Used to cap the body before a modal is laid out.
    float modal_chrome_height      = 136.f;
    float modal_body_min_height    = 84.f;
    float modal_body_max_ratio     = 0.92f;

    // ---- Files ----------------------------------------------------------
    float file_pane_height       = 260.f;
    float file_pane_min_height   = 242.f;
    float file_queue_min_height  = 84.f;
    float file_queue_max_height  = 148.f;
    float file_row_height        = 25.f;
    float file_icon_size         = 17.f;
    float file_icon_gap          = tokens.space.sm;
    float file_breadcrumb_height = tokens.control.icon_btn_sm;
    float paste_preview_height   = 220.f;

    // ---- Metrics --------------------------------------------------------
    float chart_height       = 48.f;
    float chart_rounding     = tokens.space.md;
    float metrics_bar_height = tokens.control.icon_btn_md;
    float metrics_bar_gap    = tokens.space.sm;

    // ---- Terminal -------------------------------------------------------
    float terminal_padding  = tokens.space.md;
    float terminal_rounding = tokens.radius.xl;

    // ---- Welcome / Home -------------------------------------------------
    float welcome_top_ratio            = 0.44f; // Optical vertical center share
    float welcome_top_min              = 14.f;  // Clears hero halo without top clipping
    float welcome_max_width            = 720.f;
    float welcome_card_max_width       = 500.f;
    float welcome_hero_icon            = 56.f;
    float welcome_hero_icon_compact    = 44.f;
    float welcome_hero_halo_pad        = 11.f;
    float welcome_button_width         = 196.f;
    float welcome_secondary_btn_width  = 136.f;
    float welcome_feature_gap          = 10.f;
    float welcome_card_rounding        = tokens.radius.xxl;
    float welcome_feature_rounding     = tokens.radius.xl;
};

inline constexpr Layout layout{};

// Column widths exclude the explicit gap placed between them.
struct Regions {
    float sidebar = 0.f;
    float central = 0.f;
    [[nodiscard]] float gaps(const Layout& l = layout) const {
        return l.column_gap;
    }
    [[nodiscard]] float occupied_width(const Layout& l = layout) const {
        return sidebar + central + gaps(l);
    }
};

inline Regions compute_regions(float width, const Layout& l = layout) {
    Regions r;
    width = std::max(0.f, width);
    r.sidebar = std::clamp(width * l.sidebar_ratio, l.sidebar_min, l.sidebar_max);
    r.central = width - r.sidebar - r.gaps(l);
    if (r.central < l.central_min) {
        const float desired_sidebar = std::max(0.f, width - l.central_min - r.gaps(l));
        r.sidebar = std::min(r.sidebar, desired_sidebar);
        r.central = std::max(0.f, width - r.sidebar - r.gaps(l));
    }
    return r;
}

inline float session_sidebar_width(float width, const Layout& l = layout) {
    return std::clamp(width * l.session_sidebar_ratio, l.session_sidebar_min, l.session_sidebar_max);
}

// Height of the region that holds the columns; the status bar sits below it.
inline float region_height(float available_height, const Layout& l = layout) {
    return std::max(0.f, available_height - l.status_bar_height);
}

} // namespace jianssh::ui
