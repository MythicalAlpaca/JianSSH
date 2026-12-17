#pragma once
// Procedural Liquid Glass surfaces and vector icons on the SOUI canvas.
#include "jianssh/ui/theme.hpp"
#include "jianssh/ui/surface.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace jianssh::ui {

enum class NavIcon {
    Home,
    Up,
    Refresh,
    Upload,
    Download,
    NewFolder,
    Close,
    Eye,
    Check
};

inline void draw_gradient_rounded_rect(Canvas* dl, Point a, Point b,
                                       Color start, Color end, float rounding,
                                       int corners = 0, bool diagonal = false) noexcept {
    if (dl) dl->Gradient(a, b, start, end, rounding, corners, diagonal);
}

inline void draw_fresnel_rim(Canvas* dl, Point a, Point b, float rounding,
                             Color top_left, Color mid_edge, Color bottom_right,
                             float thickness = 1.f, float pointer_boost = 0.f,
                             float pointer_radius = 120.f, int corners = 0) noexcept {
    if (!dl || b.x <= a.x || b.y <= a.y) return;
    dl->AddRect(a, b, mid_edge, rounding, corners, thickness);
    const Point mouse = widgets::GetIO().MousePos;
    const float rx = std::min(rounding, (b.x - a.x) * .5f);
    const float ry = std::min(rounding, (b.y - a.y) * .5f);
    auto highlight = [&](Point p, Color color) {
        const float distance = std::hypot(mouse.x - p.x, mouse.y - p.y);
        const float glow = widgets::IsMousePosValid() ?
            pointer_boost * std::max(0.f, 1.f - distance / std::max(1.f, pointer_radius)) : 0.f;
        return lerp_color(color, rgba(255, 255, 255, 245), glow * .72f);
    };
    if (!corners && rx >= 1.f && ry >= 1.f) {
        dl->PathArcTo({a.x + rx, a.y + ry}, std::min(rx, ry), 3.14f, 4.71f, 6);
        dl->PathStroke(highlight(a, top_left), 0, thickness);
        dl->PathArcTo({b.x - rx, b.y - ry}, std::min(rx, ry), 0.f, 1.57f, 6);
        dl->PathStroke(highlight(b, bottom_right), 0, thickness);
    }
    dl->AddLine({a.x + rx, a.y + .5f}, {b.x - rx, a.y + .5f},
                fade_color(highlight({(a.x + b.x) * .5f, a.y}, top_left), .68f), thickness);
    dl->AddLine({a.x + rx, b.y - .5f}, {b.x - rx, b.y - .5f},
                fade_color(highlight({(a.x + b.x) * .5f, b.y}, bottom_right), .76f), thickness);
}

// Convenience directional Fresnel glass rim (automatically computes a delicate
// translucent mid-edge between the top-left catchlight and bottom-right bounce).
inline void draw_glass_rim(Canvas* dl, Point a, Point b, float rounding,
                           Color top_left, Color bottom_right,
                           float thickness = 1.0f, int flags = 0,
                           float pointer_boost = 0.0f, float pointer_radius = 110.0f) noexcept {
    const Color mid = fade_color(lerp_color(top_left, bottom_right, 0.52f), 0.42f);
    draw_fresnel_rim(dl, a, b, rounding, top_left, mid, bottom_right,
                     thickness, pointer_boost, pointer_radius, flags);
}

// Delicate optical perimeter caustic contour (replaces dated heavy top-half
// glossy white curtains with a clean curved-edge dispersion ring).
inline void draw_glass_sheen(Canvas* dl, Point a, Point b, float rounding,
                             Color highlight, float max_height = 28.f, float ratio = 0.22f) noexcept {
    if (!dl || b.x - a.x < 5.f || b.y - a.y < 5.f) return;
    const float inset = 1.15f;
    const float inner_r = std::max(0.f, rounding - inset);
    const Point ia(a.x + inset, a.y + inset);
    const Point ib(b.x - inset, b.y - inset);
    if (ib.x <= ia.x || ib.y <= ia.y) return;
    // Subtle inner lens dispersion ring around the curved perimeter.
    draw_fresnel_rim(dl, ia, ib, inner_r,
                     fade_color(highlight, 0.52f),
                     fade_color(highlight, 0.12f),
                     fade_color(highlight, 0.28f), 1.0f);
    // Feather-light upper curvature refraction whisper (kept strictly near top lip).
    const float h = ib.y - ia.y;
    const float band_h = std::min(h, std::max(inner_r * 0.65f, std::min(h * ratio * 0.55f, max_height * 0.45f)));
    if (band_h > 2.5f) {
        const Point sb(ib.x, ia.y + band_h);
        dl->Gradient(ia, sb, fade_color(highlight, .32f), fade_color(highlight, 0.f),
                     inner_r, Path_RoundCornersTop);
    }
}

inline void draw_soft_ellipse(Canvas* dl, Point center, float rx, float ry,
                              float angle, Color color) noexcept {
    if (dl) dl->RadialLight(center, rx, ry, angle, color);
}

inline void draw_soft_orb(Canvas* dl, Point center, float radius, Color color) noexcept {
    draw_soft_ellipse(dl, center, radius, radius, 0.0f, color);
}

// Multi-chromatic Apple fluid mesh backdrop: sweeping aurora ribbons positioned
// directly behind floating glass islands so translucency is rich and unmistakable.
inline void draw_ambient_backdrop(Canvas* dl, Point p, Point q, const Theme& t) noexcept {
    if (!dl || q.x <= p.x || q.y <= p.y) return;
    const float w = q.x - p.x;
    const float h = q.y - p.y;
    const Color cache_key = t.window_bg ^ (t.glass_glow_a << 1) ^ (t.glass_glow_b >> 3) ^ (t.glass_glow_c << 5) ^ (t.glass_glow_d >> 7);
    if (!dl->BeginBackdrop({w, h}, cache_key)) return;
    const Color top_left = t.dark ? lerp_color(t.window_bg, t.accent, 0.14f)
                                  : lerp_color(t.window_bg, rgba(255, 255, 255, 255), 0.58f);
    const Color top_right = t.dark ? lerp_color(t.window_bg, t.glass_glow_c, 0.11f)
                                   : lerp_color(t.window_bg, t.glass_glow_c, 0.16f);
    const Color bot_right = t.dark ? lerp_color(t.window_bg, t.glass_glow_b, 0.12f)
                                   : lerp_color(t.window_bg, t.glass_glow_b, 0.14f);
    const Color bot_left = t.dark ? lerp_color(t.window_bg, t.glass_glow_d, 0.08f)
                                  : lerp_color(t.window_bg, t.glass_glow_a, 0.10f);
    dl->Gradient(p, q, lerp_color(top_left, top_right, .32f),
                 lerp_color(bot_right, bot_left, .44f), 0, 0, true);

    dl->PushClipRect(p, q, true);
    // 1. Sweeping sapphire ribbon across upper-left (illuminates sidebar & tabs).
    draw_soft_ellipse(dl, Point(p.x + w * 0.19f, p.y + h * 0.20f),
                      std::max(300.f, w * 0.44f), std::max(210.f, h * 0.38f), -0.34f, t.glass_glow_a);
    // 2. Prismatic cyan-aqua ribbon across upper-center/right (illuminates SFTP split & hero).
    draw_soft_ellipse(dl, Point(p.x + w * 0.62f, p.y + h * 0.18f),
                      std::max(280.f, w * 0.40f), std::max(185.f, h * 0.34f), 0.28f, t.glass_glow_c);
    // 3. Amethyst-violet bloom in lower-right (illuminates remote SFTP pane & terminal).
    draw_soft_ellipse(dl, Point(p.x + w * 0.82f, p.y + h * 0.74f),
                      std::max(320.f, w * 0.46f), std::max(240.f, h * 0.44f), -0.42f, t.glass_glow_b);
    // 4. Warm rose-magenta ribbon in lower-left/center (illuminates device list & queue).
    draw_soft_ellipse(dl, Point(p.x + w * 0.30f, p.y + h * 0.84f),
                      std::max(260.f, w * 0.38f), std::max(190.f, h * 0.34f), 0.36f, t.glass_glow_d);
    // 5. Soft central refraction bridge so modal sheets & center workspace glow gently.
    draw_soft_ellipse(dl, Point(p.x + w * 0.50f, p.y + h * 0.48f),
                      std::max(240.f, w * 0.32f), std::max(180.f, h * 0.28f), -0.18f,
                      fade_color(t.glass_glow_a, 0.52f));
    dl->PopClipRect();
    dl->EndBackdrop({w, h}, cache_key);
}

// Floating Apple Liquid Glass island container (sidebar, workspace, nested SFTP cards).
inline void draw_glass_panel(Canvas* dl, Point a, Point b, float rounding,
                             const Theme& t, float alpha_scale = 1.f,
                             bool sidebar = false, float accent_amount = 0.04f,
                             bool nested = false) noexcept {
    if (!dl || b.x <= a.x || b.y <= a.y || alpha_scale <= 0.01f) return;

    // Multi-layered diffused elevation shadow (weightless floating island depth).
    const float sh_scale = (nested ? 0.55f : 1.0f) * alpha_scale;
    dl->AddRectFilled(Point(a.x - 3.f, a.y + 5.f), Point(b.x + 3.f, b.y + 11.f),
                      fade_color(t.shadow, (t.dark ? 0.28f : 0.20f) * sh_scale), rounding + 4.f);
    dl->AddRectFilled(Point(a.x - 1.f, a.y + 2.5f), Point(b.x + 1.f, b.y + 5.5f),
                      fade_color(t.shadow, (t.dark ? 0.34f : 0.22f) * sh_scale), rounding + 1.5f);

    // Translucent crystal body: nested cards use additive ice-white frost in dark
    // mode instead of stacking dark slate, keeping true visionOS glass clarity.
    Color top_col = 0;
    Color bot_col = 0;
    if (nested) {
        top_col = fade_color(
            t.dark ? lerp_color(rgba(226, 240, 255, 26), fade_color(t.accent_hover, 0.16f), accent_amount * 2.2f)
                   : rgba(255, 255, 255, 138),
            alpha_scale);
        bot_col = fade_color(
            t.dark ? rgba(180, 210, 255, 12)
                   : rgba(246, 251, 255, 98),
            alpha_scale);
    } else {
        const Color base = sidebar ? t.sidebar_bg : t.child_bg;
        top_col = fade_color(
            t.dark ? lerp_color(base, lerp_color(rgba(44, 66, 108, 132), t.accent, accent_amount), 0.26f)
                   : lerp_color(base, rgba(255, 255, 255, 168), 0.34f),
            alpha_scale);
        bot_col = fade_color(
            t.dark ? lerp_color(base, rgba(10, 16, 30, 96), 0.22f)
                   : lerp_color(base, rgba(236, 245, 255, 112), 0.20f),
            alpha_scale);
    }

    draw_gradient_rounded_rect(dl, a, b, top_col, bot_col, rounding, 0, true);

    // Optical inner dispersion ring (clear center, curved perimeter caustic).
    const Point ia(a.x + 1.2f, a.y + 1.2f);
    const Point ib(b.x - 1.2f, b.y - 1.2f);
    if (ib.x > ia.x && ib.y > ia.y) {
        draw_fresnel_rim(dl, ia, ib, std::max(0.f, rounding - 1.2f),
                         fade_color(rgba(255, 255, 255, 255), (t.dark ? 0.14f : 0.48f) * alpha_scale),
                         fade_color(rgba(255, 255, 255, 255), (t.dark ? 0.03f : 0.14f) * alpha_scale),
                         fade_color(t.glass_rim_bottom, (t.dark ? 0.22f : 0.28f) * alpha_scale), 1.0f);
    }

    // Crisp 1px top specular catchlight along the upper straight lip.
    const float inset = std::min(rounding * 0.88f, (b.x - a.x) * 0.25f);
    if (b.x - a.x > inset * 2.f + 4.f) {
        dl->AddLine(Point(a.x + inset, a.y + 0.8f), Point(b.x - inset, a.y + 0.8f),
                    fade_color(rgba(255, 255, 255, 255), (t.dark ? 0.48f : 0.88f) * alpha_scale), 1.0f);
    }

    // Dual-corner Fresnel outer specular rim with subtle cursor refraction.
    draw_fresnel_rim(dl, a, b, rounding,
                     fade_color(t.glass_rim_top, (nested ? 0.82f : 0.96f) * alpha_scale),
                     fade_color(t.border, (t.dark ? 0.46f : 0.62f) * alpha_scale),
                     fade_color(t.glass_rim_bottom, (nested ? 0.78f : 0.92f) * alpha_scale),
                     1.05f, 0.28f * alpha_scale, 160.f);
}

// Token-driven elevated surface card (feature tiles, empty states, summary blocks).
inline void draw_elevated_card(Canvas* dl, Point a, Point b, float rounding,
                               const Theme& t, float alpha_scale = 1.f,
                               bool highlighted = false) noexcept {
    if (!dl || b.x <= a.x || b.y <= a.y || alpha_scale <= 0.01f) return;
    dl->AddRectFilled(Point(a.x, a.y + 2.f), Point(b.x, b.y + 4.5f),
                      fade_color(t.shadow, (t.dark ? 0.30f : 0.14f) * alpha_scale), rounding + 1.f);
    const Color top = fade_color(
        highlighted ? lerp_color(t.surface_elevated, t.accent_subtle, t.dark ? 0.36f : 0.42f)
                    : lerp_color(t.surface_elevated, rgba(255, 255, 255, 255), t.dark ? 0.04f : 0.25f),
        alpha_scale);
    const Color bot = fade_color(
        t.dark ? lerp_color(t.surface_elevated, t.child_bg, 0.32f)
               : lerp_color(t.surface_elevated, t.card_bg_alt, 0.48f),
        alpha_scale);
    draw_gradient_rounded_rect(dl, a, b, top, bot, rounding, 0, true);
    const Color rim_tl = fade_color(highlighted ? t.accent_text : t.glass_rim_top,
                                    (t.dark ? (highlighted ? 0.72f : 0.52f) : (highlighted ? 0.65f : 0.92f)) * alpha_scale);
    const Color rim_mid = fade_color(highlighted ? t.accent : t.border_subtle,
                                     (highlighted ? 0.44f : 0.85f) * alpha_scale);
    const Color rim_br = fade_color(t.glass_rim_bottom, (t.dark ? 0.56f : 0.72f) * alpha_scale);
    draw_fresnel_rim(dl, a, b, rounding, rim_tl, rim_mid, rim_br, 1.0f);
}

// Recessed frosted crystal well (segmented tracks, breadcrumb bar, metrics pill).
inline void draw_glass_well(Canvas* dl, Point a, Point b, float rounding,
                            const Theme& t, float hover = 0.f, bool focused = false) noexcept {
    if (!dl || b.x <= a.x || b.y <= a.y) return;
    const Color top = lerp_color(t.glass_bg_subtle, t.frame_hovered, hover * 0.45f);
    const Color bot = lerp_color(t.frame_bg, t.frame_hovered, hover * 0.55f);
    draw_gradient_rounded_rect(dl, a, b, top, bot, rounding, 0, false);
    if (focused) {
        dl->AddRect(Point(a.x - 1.f, a.y - 1.f), Point(b.x + 1.f, b.y + 1.f),
                    fade_color(t.accent, 0.78f), rounding + 1.f, 0, 1.5f);
    } else {
        draw_fresnel_rim(dl, a, b, rounding,
                         fade_color(t.border, t.dark ? 0.72f : 0.78f),
                         fade_color(t.border, t.dark ? 0.34f : 0.42f),
                         fade_color(t.glass_rim_top, t.dark ? 0.48f : 0.86f),
                         1.0f, hover * 0.35f, 95.f);
    }
}

// Sliding Apple Liquid Glass droplet capsule (segmented thumb, active tab,
// active group, selected device card).
inline void draw_jelly_pill(Canvas* dl, Point a, Point b, float rounding,
                            float stretch_x, float stretch_y, const Theme& t,
                            bool accented = false, float alpha = 1.f,
                            float glint = 0.f) noexcept {
    if (!dl || b.x <= a.x || b.y <= a.y || alpha <= 0.01f) return;
    const float w = b.x - a.x;
    const float h = b.y - a.y;
    const float cx = (a.x + b.x) * 0.5f;
    const float cy = (a.y + b.y) * 0.5f;
    const float dx = std::clamp(w * stretch_x * 0.5f, -5.f, 8.f);
    const float dy = std::clamp(h * stretch_y * 0.5f, -3.5f, 5.f);
    const Point pa(cx - w * 0.5f - dx, cy - h * 0.5f - dy);
    const Point pb(cx + w * 0.5f + dx, cy + h * 0.5f + dy);
    const float r = std::min(rounding, std::min(pb.x - pa.x, pb.y - pa.y) * 0.5f);

    // Floating liquid lens drop shadow.
    dl->AddRectFilled(Point(pa.x, pa.y + 2.0f), Point(pb.x, pb.y + 4.0f),
                      fade_color(t.shadow, (t.dark ? 0.44f : (accented ? 0.22f : 0.28f)) * alpha), r + 1.0f);

    // Translucent crystal droplet body (clear interior, lets aurora bleed through).
    Color fill_top = 0, fill_bot = 0;
    if (accented) {
        fill_top = fade_color(t.dark ? rgba(56, 162, 255, 76)
                                     : rgba(226, 240, 255, 196), alpha);
        fill_bot = fade_color(t.dark ? rgba(18, 118, 242, 48)
                                     : rgba(198, 226, 255, 168), alpha);
    } else {
        fill_top = fade_color(t.dark ? rgba(238, 246, 255, 58)
                                     : rgba(255, 255, 255, 224), alpha);
        fill_bot = fade_color(t.dark ? rgba(210, 230, 255, 32)
                                     : rgba(242, 248, 255, 186), alpha);
    }

    draw_gradient_rounded_rect(dl, pa, pb, fill_top, fill_bot, r, 0, true);
    const float motion_glint = std::clamp(std::abs(glint), 0.f, 1.f);
    if (motion_glint > .015f) {
        const float x = cx + std::copysign(w * .22f, glint);
        draw_soft_ellipse(dl, {x, pa.y + h * .34f}, w * .20f, h * .22f, 0,
                          rgba(255, 255, 255, static_cast<unsigned>(60 * motion_glint * alpha)));
    }

    // Inner lens caustic contour.
    if (pb.x - pa.x > 6.f && pb.y - pa.y > 6.f) {
        draw_fresnel_rim(dl, Point(pa.x + 1.0f, pa.y + 1.0f), Point(pb.x - 1.0f, pb.y - 1.0f),
                         std::max(0.f, r - 1.0f),
                         fade_color(rgba(255, 255, 255, 255), (t.dark ? 0.24f : 0.72f) * alpha),
                         fade_color(rgba(255, 255, 255, 255), (t.dark ? 0.05f : 0.22f) * alpha),
                         fade_color(accented ? t.accent_hover : rgba(255, 255, 255, 255),
                                    (t.dark ? 0.18f : 0.45f) * alpha), 0.9f);
    }

    // Dual-corner Fresnel outer rim.
    const Color rim_tl = accented
        ? fade_color(lerp_color(rgba(255, 255, 255, 235), t.accent_hover, t.dark ? 0.34f : 0.24f), alpha)
        : fade_color(rgba(255, 255, 255, t.dark ? 196 : 252), alpha);
    const Color rim_mid = accented
        ? fade_color(t.accent, (t.dark ? 0.34f : 0.28f) * alpha)
        : fade_color(t.border, (t.dark ? 0.45f : 0.52f) * alpha);
    const Color rim_br = accented
        ? fade_color(t.accent_hover, (t.dark ? 0.62f : 0.48f) * alpha)
        : fade_color(t.glass_rim_bottom, (t.dark ? 0.85f : 0.90f) * alpha);
    draw_fresnel_rim(dl, pa, pb, r, rim_tl, rim_mid, rim_br, 1.05f, 0.35f * alpha, 90.f);
}

// Floating Apple Liquid Glass sheet modal chrome: diffused outer halo, inner
// perimeter dispersion ring and dual-corner Fresnel specular border.
inline void draw_glass_modal_chrome(Canvas* dl, Point pos, Point size, float rounding, const Theme& t) noexcept {
    if (!dl || size.x <= 4.f || size.y <= 4.f) return;
    const Point b(pos.x + size.x, pos.y + size.y);
    const Point rim_a(pos.x + 0.5f, pos.y + 0.5f);
    const Point rim_b(b.x - 0.5f, b.y - 0.5f);
    const float r = std::max(0.f, rounding - 0.5f);
    dl->PushClipRect(Point(pos.x - 16.f, pos.y - 12.f), Point(b.x + 16.f, b.y + 22.f), false);
    // Subtle inner top-left crystal luminance lift inside the modal sheet.
    draw_gradient_rounded_rect(dl, rim_a, rim_b,
                               fade_color(rgba(255, 255, 255, 255), t.dark ? 0.055f : 0.32f),
                               fade_color(t.accent, t.dark ? 0.025f : 0.03f), r, 0, true);
    if (size.x > 8.f && size.y > 8.f) {
        draw_fresnel_rim(dl, Point(pos.x + 1.6f, pos.y + 1.6f), Point(b.x - 1.6f, b.y - 1.6f),
                         std::max(0.f, rounding - 1.6f),
                         fade_color(rgba(255, 255, 255, 255), t.dark ? 0.18f : 0.65f),
                         fade_color(rgba(255, 255, 255, 255), t.dark ? 0.04f : 0.18f),
                         fade_color(t.glass_rim_bottom, 0.32f), 1.0f);
    }
    const Color hi = t.dark ? rgba(250, 253, 255, 210) : rgba(255, 255, 255, 255);
    const Color mid = fade_color(t.border, t.dark ? 0.55f : 0.65f);
    const Color lo = t.dark ? t.glass_rim_bottom : lerp_color(t.glass_rim_bottom, t.accent, 0.22f);
    draw_fresnel_rim(dl, rim_a, rim_b, r, hi, mid, lo, 1.2f, 0.25f, 180.f);
    dl->PopClipRect();
}

// Context-menu / dropdown popup chrome with dual-corner Fresnel glass rim.
inline void draw_glass_popup_chrome(Canvas* dl, Point pos, Point size, float rounding, const Theme& t) noexcept {
    if (!dl || size.x <= 4.f || size.y <= 4.f) return;
    const Point b(pos.x + size.x, pos.y + size.y);
    const Point rim_a(pos.x + 0.5f, pos.y + 0.5f);
    const Point rim_b(b.x - 0.5f, b.y - 0.5f);
    const float r = std::max(0.f, rounding - 0.5f);
    dl->PushClipRect(Point(pos.x - 6.f, pos.y - 6.f), Point(b.x + 6.f, b.y + 10.f), false);
    draw_gradient_rounded_rect(dl, rim_a, rim_b,
                               fade_color(rgba(255, 255, 255, 255), t.dark ? 0.05f : 0.28f),
                               rgba(255, 255, 255, 0), r, 0, true);
    const Color hi = t.dark ? rgba(250, 253, 255, 198) : rgba(255, 255, 255, 255);
    const Color mid = fade_color(t.border, t.dark ? 0.50f : 0.62f);
    const Color lo = t.glass_rim_bottom;
    draw_fresnel_rim(dl, rim_a, rim_b, r, hi, mid, lo, 1.1f);
    dl->PopClipRect();
}

// App brand squircle with layered translucent Apple Liquid Glass depth.
inline void draw_brand_icon_glass(Canvas* dl, Point pos, float size, const Theme& t) noexcept {
    if (!dl || size <= 2.f) return;
    const Point b(pos.x + size, pos.y + size);
    const float r = size * 0.29f;
    dl->AddRectFilled(Point(pos.x, pos.y + size * 0.06f), Point(b.x, b.y + size * 0.10f),
                      fade_color(t.accent, t.dark ? 0.32f : 0.22f), r + 2.f);
    draw_gradient_rounded_rect(dl, pos, b,
                               lerp_color(t.accent_hover, rgba(120, 224, 255, 255), 0.34f),
                               lerp_color(t.accent, rgba(58, 72, 232, 255), 0.32f), r, 0, true);
    draw_glass_sheen(dl, pos, b, r, fade_color(rgba(255, 255, 255, 255), 0.62f), size * 0.38f, 0.36f);
    draw_fresnel_rim(dl, pos, b, r,
                     rgba(255, 255, 255, 220),
                     rgba(255, 255, 255, 72),
                     rgba(150, 230, 255, 165), 1.05f);
    const float stroke = std::max(1.6f, size * 0.060f);
    const Color white = rgba(255, 255, 255, 250);
    dl->AddLine(Point(pos.x + size * 0.26f, pos.y + size * 0.38f),
                Point(pos.x + size * 0.42f, pos.y + size * 0.50f), white, stroke);
    dl->AddLine(Point(pos.x + size * 0.42f, pos.y + size * 0.50f),
                Point(pos.x + size * 0.26f, pos.y + size * 0.62f), white, stroke);
    dl->AddLine(Point(pos.x + size * 0.50f, pos.y + size * 0.62f),
                Point(pos.x + size * 0.72f, pos.y + size * 0.62f), white, stroke);
}

// ---- Crisp procedural vector navigation & SFTP icons -----------------------

inline void draw_nav_icon(Canvas* dl, Point center, float size, NavIcon icon, Color color) noexcept {
    if (!dl || size <= 3.f) return;
    const float r = size * 0.5f;
    const float sw = std::max(1.25f, size * 0.115f);
    switch (icon) {
        case NavIcon::Home: {
            const Point roof[3] = {
                Point(center.x - r * 0.86f, center.y - r * 0.05f),
                Point(center.x, center.y - r * 0.82f),
                Point(center.x + r * 0.86f, center.y - r * 0.05f),
            };
            dl->AddPolyline(roof, 3, color, Path_None, sw);
            const Point body[4] = {
                Point(center.x - r * 0.56f, center.y - r * 0.12f),
                Point(center.x - r * 0.56f, center.y + r * 0.76f),
                Point(center.x + r * 0.56f, center.y + r * 0.76f),
                Point(center.x + r * 0.56f, center.y - r * 0.12f),
            };
            dl->AddPolyline(body, 4, color, Path_None, sw);
            break;
        }
        case NavIcon::Up: {
            dl->AddLine(Point(center.x, center.y + r * 0.76f),
                        Point(center.x, center.y - r * 0.72f), color, sw);
            const Point head[3] = {
                Point(center.x - r * 0.56f, center.y - r * 0.16f),
                Point(center.x, center.y - r * 0.74f),
                Point(center.x + r * 0.56f, center.y - r * 0.16f),
            };
            dl->AddPolyline(head, 3, color, Path_None, sw);
            break;
        }
        case NavIcon::Refresh: {
            const float rad = r * 0.68f;
            constexpr float end_ang = 5.75f;
            dl->PathArcTo(center, rad, 0.55f, end_ang, 18);
            dl->PathStroke(color, Path_None, sw);
            const Point tip(center.x + std::cos(end_ang) * rad, center.y + std::sin(end_ang) * rad);
            dl->AddLine(tip, Point(tip.x - r * 0.46f, tip.y - r * 0.08f), color, sw);
            dl->AddLine(tip, Point(tip.x - r * 0.06f, tip.y + r * 0.46f), color, sw);
            break;
        }
        case NavIcon::Upload:
        case NavIcon::Download: {
            const bool up = (icon == NavIcon::Upload);
            const float y_top = center.y - r * 0.74f;
            const float y_bot = center.y + r * 0.38f;
            dl->AddLine(Point(center.x, y_top), Point(center.x, y_bot), color, sw);
            if (up) {
                const Point head[3] = {
                    Point(center.x - r * 0.46f, y_top + r * 0.46f),
                    Point(center.x, y_top),
                    Point(center.x + r * 0.46f, y_top + r * 0.46f),
                };
                dl->AddPolyline(head, 3, color, Path_None, sw);
            } else {
                const Point head[3] = {
                    Point(center.x - r * 0.46f, y_bot - r * 0.46f),
                    Point(center.x, y_bot),
                    Point(center.x + r * 0.46f, y_bot - r * 0.46f),
                };
                dl->AddPolyline(head, 3, color, Path_None, sw);
            }
            dl->AddLine(Point(center.x - r * 0.66f, center.y + r * 0.76f),
                        Point(center.x + r * 0.66f, center.y + r * 0.76f), color, sw);
            break;
        }
        case NavIcon::NewFolder: {
            dl->AddLine(Point(center.x - r * 0.68f, center.y),
                        Point(center.x + r * 0.68f, center.y), color, sw);
            dl->AddLine(Point(center.x, center.y - r * 0.68f),
                        Point(center.x, center.y + r * 0.68f), color, sw);
            break;
        }
        case NavIcon::Close: {
            const float d = r * 0.56f;
            dl->AddLine(Point(center.x - d, center.y - d), Point(center.x + d, center.y + d), color, sw);
            dl->AddLine(Point(center.x + d, center.y - d), Point(center.x - d, center.y + d), color, sw);
            break;
        }
        case NavIcon::Eye: {
            dl->AddCircle(center, r * 0.62f, color, 16, sw * 0.9f);
            dl->AddCircleFilled(center, r * 0.24f, color, 10);
            break;
        }
        case NavIcon::Check: {
            const Point pts[3] = {
                Point(center.x - r * 0.62f, center.y + r * 0.04f),
                Point(center.x - r * 0.14f, center.y + r * 0.54f),
                Point(center.x + r * 0.68f, center.y - r * 0.46f),
            };
            dl->AddPolyline(pts, 3, color, Path_None, sw * 1.05f);
            break;
        }
    }
}

// macOS Tahoe translucent Liquid Glass folder icon (zero bitmap/atlas overhead).
inline void draw_folder_icon(Canvas* dl, Point pos, float size, const Theme& t,
                             bool drop_highlight = false) noexcept {
    if (!dl || size <= 4.f) return;
    const float w = size;
    const float h = size * 0.84f;
    const float x = pos.x;
    const float y = pos.y + (size - h) * 0.5f;
    const float r = std::max(1.8f, size * 0.19f);

    const Color back_col = drop_highlight ? lerp_color(t.folder_back, t.info, 0.45f) : t.folder_back;
    const Color top_col = drop_highlight ? lerp_color(t.folder_front_top, rgba(255, 255, 255, 255), 0.30f)
                                         : t.folder_front_top;
    const Color bot_col = drop_highlight ? lerp_color(t.folder_front_bottom, t.info, 0.28f)
                                         : t.folder_front_bottom;

    // Soft cyan-blue ambient drop glow beneath the glass folder.
    dl->AddRectFilled(Point(x + 0.8f, y + h * 0.36f + 1.2f), Point(x + w - 0.5f, y + h + 1.4f),
                      fade_color(t.shadow, t.dark ? 0.46f : 0.26f), r);

    // Back tab ear + sloped shoulder + upper back plate.
    dl->AddRectFilled(Point(x + 0.5f, y), Point(x + w * 0.46f, y + h * 0.44f),
                      back_col, std::max(1.4f, size * 0.15f), Path_RoundCornersTop);
    const Point shoulder[3] = {
        Point(x + w * 0.40f, y + h * 0.04f),
        Point(x + w * 0.58f, y + h * 0.21f),
        Point(x + w * 0.40f, y + h * 0.32f),
    };
    dl->AddTriangleFilled(shoulder[0], shoulder[1], shoulder[2], back_col);
    dl->AddRectFilled(Point(x + 0.5f, y + h * 0.17f), Point(x + w - 0.5f, y + h * 0.64f),
                      back_col, std::max(1.4f, size * 0.15f), Path_RoundCornersTopRight);

    // Frosted inner paper sheet peeking inside the translucent glass pocket.
    dl->AddRectFilled(Point(x + w * 0.13f, y + h * 0.22f), Point(x + w * 0.87f, y + h * 0.42f),
                      fade_color(rgba(255, 255, 255, 255), t.dark ? 0.80f : 0.94f), 1.4f);

    // Front translucent Liquid Glass pocket with diagonal luminance gradient.
    const Point fa(x + 0.5f, y + h * 0.30f);
    const Point fb(x + w - 0.5f, y + h);
    draw_gradient_rounded_rect(dl, fa, fb, top_col, bot_col, r, 0, true);

    // Crisp specular lip highlight & dual-corner Fresnel glass rim.
    dl->AddLine(Point(fa.x + 2.2f, fa.y + 0.8f), Point(fb.x - 2.2f, fa.y + 0.8f),
                fade_color(rgba(255, 255, 255, 255), 0.78f), 1.0f);
    draw_fresnel_rim(dl, fa, fb, r,
                     rgba(255, 255, 255, 168),
                     rgba(255, 255, 255, 48),
                     rgba(180, 238, 255, 132), 0.9f);
}

// Extension tint helper for regular file icons (zero allocations).
inline Color file_accent_color(std::string_view name, const Theme& t) noexcept {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot + 1 >= name.size()) return t.muted;
    const std::string_view ext = name.substr(dot + 1);
    auto eq = [&](std::string_view target) noexcept {
        if (ext.size() != target.size()) return false;
        for (std::size_t i = 0; i < ext.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(ext[i])) != target[i]) return false;
        return true;
    };
    if (eq("zip") || eq("tar") || eq("gz") || eq("tgz") || eq("bz2") || eq("xz") || eq("7z") || eq("rar"))
        return t.warning;
    if (eq("sh") || eq("bash") || eq("zsh") || eq("py") || eq("c") || eq("cpp") || eq("cc") || eq("h") ||
        eq("hpp") || eq("rs") || eq("go") || eq("zig") || eq("js") || eq("ts") || eq("java"))
        return t.info;
    if (eq("json") || eq("yaml") || eq("yml") || eq("toml") || eq("ini") || eq("conf") || eq("cfg") || eq("xml"))
        return rgba(176, 136, 255, 255);
    if (eq("png") || eq("jpg") || eq("jpeg") || eq("gif") || eq("webp") || eq("svg") || eq("bmp"))
        return t.success;
    if (eq("pem") || eq("key") || eq("pub") || eq("crt") || eq("cer"))
        return t.danger;
    return t.muted;
}

// Frosted crystal document icon for regular files.
inline void draw_file_icon(Canvas* dl, Point pos, float size, std::string_view filename, const Theme& t) noexcept {
    if (!dl || size <= 4.f) return;
    const float w = size * 0.78f;
    const float h = size * 0.92f;
    const float x = pos.x + (size - w) * 0.5f;
    const float y = pos.y + (size - h) * 0.5f;
    const float fold = size * 0.25f;
    const Point a(x, y);
    const Point b(x + w, y + h);

    dl->AddRectFilled(Point(a.x + 0.6f, a.y + 1.2f), Point(b.x + 0.6f, b.y + 1.2f),
                      fade_color(t.shadow, t.dark ? 0.36f : 0.20f), 2.4f);

    const Point body[5] = {
        Point(a.x, a.y),
        Point(b.x - fold, a.y),
        Point(b.x, a.y + fold),
        Point(b.x, b.y),
        Point(a.x, b.y),
    };
    dl->AddConvexPolyFilled(body, 5, t.dark ? rgba(212, 226, 249, 192) : rgba(242, 248, 255, 244));

    const Point ear[3] = {
        Point(b.x - fold, a.y),
        Point(b.x, a.y + fold),
        Point(b.x - fold, a.y + fold),
    };
    dl->AddTriangleFilled(ear[0], ear[1], ear[2],
                          t.dark ? rgba(130, 152, 188, 220) : rgba(176, 194, 224, 240));

    dl->AddPolyline(body, 5,
                    t.dark ? fade_color(rgba(255, 255, 255, 255), 0.56f) : rgba(110, 134, 174, 132),
                    Path_Closed, 0.95f);

    const Color accent = file_accent_color(filename, t);
    dl->AddRectFilled(Point(a.x + w * 0.20f, a.y + h * 0.44f),
                      Point(a.x + w * 0.78f, a.y + h * 0.54f), fade_color(accent, 0.90f), 0.9f);
    dl->AddRectFilled(Point(a.x + w * 0.20f, a.y + h * 0.64f),
                      Point(a.x + w * 0.64f, a.y + h * 0.72f), fade_color(t.muted, 0.50f), 0.8f);
}

// Symlink icon: file/folder base with luminous glass link-arrow badge.
inline void draw_symlink_icon(Canvas* dl, Point pos, float size, bool is_dir,
                              std::string_view filename, const Theme& t) noexcept {
    if (is_dir) draw_folder_icon(dl, pos, size, t, false);
    else draw_file_icon(dl, pos, size, filename, t);
    const float badge = size * 0.48f;
    const Point ba(pos.x + size - badge, pos.y + size - badge);
    const Point bb(pos.x + size + 0.5f, pos.y + size + 0.5f);
    dl->AddRectFilled(ba, bb, t.dark ? rgba(22, 32, 54, 232) : rgba(255, 255, 255, 244), badge * 0.38f);
    dl->AddRect(ba, bb, fade_color(t.info, 0.86f), badge * 0.38f, 0, 0.9f);
    const Point p0(ba.x + badge * 0.26f, bb.y - badge * 0.26f);
    const Point p1(bb.x - badge * 0.26f, ba.y + badge * 0.26f);
    dl->AddLine(p0, p1, t.info, 1.25f);
    dl->AddLine(p1, Point(p1.x - badge * 0.32f, p1.y), t.info, 1.2f);
    dl->AddLine(p1, Point(p1.x, p1.y + badge * 0.32f), t.info, 1.2f);
}

// Special node icon (pipes, sockets, devices).
inline void draw_other_file_icon(Canvas* dl, Point pos, float size, const Theme& t) noexcept {
    if (!dl || size <= 4.f) return;
    const Point c(pos.x + size * 0.5f, pos.y + size * 0.5f);
    const float r = size * 0.36f;
    const Point pts[4] = {
        Point(c.x, c.y - r),
        Point(c.x + r, c.y),
        Point(c.x, c.y + r),
        Point(c.x - r, c.y),
    };
    dl->AddConvexPolyFilled(pts, 4, fade_color(t.warning, t.dark ? 0.52f : 0.42f));
    dl->AddPolyline(pts, 4, fade_color(t.warning, 0.92f), Path_Closed, 1.0f);
    dl->AddCircleFilled(c, std::max(1.2f, size * 0.10f), rgba(255, 255, 255, 225), 10);
}

// Header icon badge for SFTP local vs remote panes.
inline void draw_pane_badge_icon(Canvas* dl, Point pos, float size, bool remote, const Theme& t) noexcept {
    if (!dl || size <= 4.f) return;
    if (!remote) {
        draw_folder_icon(dl, pos, size, t, false);
        return;
    }
    draw_folder_icon(dl, pos, size, t, true);
    const Point c(pos.x + size * 0.78f, pos.y + size * 0.78f);
    dl->AddCircleFilled(c, size * 0.24f, t.dark ? rgba(16, 26, 46, 236) : rgba(255, 255, 255, 246), 14);
    dl->AddCircleFilled(c, size * 0.14f, t.success, 12);
}

// Single-pass UTF-8 elision using Font::measure(..., &remaining):
// eliminates per-character substring allocations on long SFTP filenames/paths.
inline std::string elide_fast(const Font* font, float size, std::string_view text, float max_width) {
    if (!font || max_width <= 0.f || text.empty()) return {};
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const char* remaining = nullptr;
    const float limit = max_width + 0.5f;
    if (font->measure(size, limit, 0.f, begin, end, &remaining).x <= limit && remaining == end) {
        return std::string(text);
    }
    static constexpr const char kEllipsis[] = "…";
    const float ellipsis_w = font->measure(size, 1000.f, 0.f, kEllipsis).x;
    const float budget = max_width - ellipsis_w;
    if (budget <= 0.f) return std::string(kEllipsis);
    remaining = begin;
    font->measure(size, budget, 0.f, begin, end, &remaining);
    while (remaining > begin && (static_cast<unsigned char>(*remaining) & 0xC0u) == 0x80u) --remaining;
    std::string out;
    out.reserve(static_cast<std::size_t>(remaining - begin) + sizeof(kEllipsis));
    out.append(begin, remaining);
    out.append(kEllipsis);
    return out;
}

} // namespace jianssh::ui
