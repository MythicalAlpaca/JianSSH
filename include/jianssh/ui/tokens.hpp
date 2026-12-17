#pragma once
// Unified design tokens shared across layout, theme, glass chrome and every
// workspace component. Changing a rhythm, radius, control size or breakpoint
// here propagates uniformly across all four platforms (Linux/Windows/Android/HarmonyOS).

namespace jianssh::ui {

struct SpaceTokens {
    float xxs = 2.f;
    float xs  = 4.f;
    float sm  = 6.f;
    float md  = 8.f;
    float lg  = 12.f;
    float xl  = 16.f;
    float xxl = 20.f;
    float xxxl = 28.f;
};

struct RadiusTokens {
    float xs    = 4.f;
    float sm    = 7.f;
    float md    = 10.f;
    float lg    = 14.f;
    float xl    = 16.f;
    float xxl   = 20.f;
    float panel = 22.f;
};

struct TypographyTokens {
    float body              = 15.5f;
    float heading           = 24.f;
    float mono              = 15.5f;
    float caption_scale     = 0.88f;
    float section_scale     = 0.86f;
    float badge_scale       = 0.80f;
    float card_title_scale  = 1.00f;
    float modal_title_scale = 1.08f;
    float hero_title_scale  = 1.00f;
};

struct ControlTokens {
    float button_sm       = 30.f;
    float button_md       = 34.f;
    float button_lg       = 38.f;
    float button_xl       = 42.f;
    float icon_btn_sm     = 26.f;
    float icon_btn_md     = 28.f;
    float chip_height     = 28.f;
    float select_height   = 28.f;
    float menu_row_height = 28.f;
    float segment_height  = 34.f;
    float segment_padding = 3.f;
    float toggle_width    = 44.f;
    float toggle_height   = 24.f;
    float toggle_knob_r   = 9.5f;
    float badge_height    = 18.f;
    float badge_pad_x     = 8.f;
    float dot_radius      = 3.0f;
    float dot_halo_radius = 5.8f;
    float border_thin     = 1.0f;
    float border_focus    = 1.5f;
    float progress_height = 8.f;
};

struct ElevationTokens {
    float sidebar_accent_tint   = 0.055f;
    float workspace_accent_tint = 0.036f;
    float card_accent_tint      = 0.045f;
    float remote_pane_tint      = 0.055f;
    float local_pane_tint       = 0.030f;
    float hover_fill_dark       = 0.065f;
    float hover_fill_light      = 0.050f;
    float separator_alpha       = 0.60f;
    float hairline_alpha        = 0.48f;
    float disabled_alpha        = 0.52f;
};

struct BreakpointTokens {
    float session_sidebar_width  = 960.f;
    float session_sidebar_height = 700.f;
    float welcome_wide_cards     = 580.f;
    float welcome_compact_width  = 380.f;
    float welcome_compact_height = 500.f;
    float welcome_tight_height   = 410.f;
    float welcome_scroll_height  = 290.f;
    float sftp_stacked_width     = 590.f;
    float sftp_wide_table_width  = 355.f;
    float sftp_inline_queue      = 320.f;
    float monitor_min_width      = 580.f;
    float monitor_min_height     = 300.f;
    float serial_two_col_width   = 360.f;
};

struct DesignTokens {
    SpaceTokens space{};
    RadiusTokens radius{};
    TypographyTokens typography{};
    ControlTokens control{};
    ElevationTokens elevation{};
    BreakpointTokens breakpoint{};
};

inline constexpr DesignTokens tokens{};

} // namespace jianssh::ui
