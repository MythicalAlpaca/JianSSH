// Workspace coordinator: orchestrates frame animation state, theme/layout
// tokens, responsive panels and modular UI components without changing the
// underlying C++20 / Zig / SOUI / SDL2 / libssh2 / mbedTLS / libvterm / SQLite stack.

#include "jianssh/ui/workspace.hpp"
#include "workspace_dialogs.hpp"
#include "workspace_files.hpp"
#include "workspace_home.hpp"
#include "workspace_session.hpp"
#include "workspace_sidebar.hpp"
#include "workspace_state.hpp"
#include "workspace_widgets.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

namespace jianssh::ui {
namespace {

void push_workspace_style(const Theme& theme, bool session_layout) {
    const float item_spacing = session_layout ? layout.session_spacing : layout.item_spacing;
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding,
                          session_layout ? Point(layout.session_padding, layout.session_padding)
                                         : Point(layout.window_padding_x, layout.window_padding_y));
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(layout.frame_padding_x, layout.frame_padding_y));
    widgets::PushStyleVar(widgets::StyleVar_ItemSpacing, Point(item_spacing, item_spacing));
    widgets::PushStyleVar(widgets::StyleVar_FrameRounding, layout.frame_rounding);
    widgets::PushStyleVar(widgets::StyleVar_ChildRounding, layout.child_rounding);
    widgets::PushStyleVar(widgets::StyleVar_PopupRounding, layout.menu_rounding);
    // Tooltips read WindowRounding and PopupBorderSize; keep tooltips/menus rounded
    // while explicitly zeroing WindowRounding only for the fullscreen root window.
    widgets::PushStyleVar(widgets::StyleVar_WindowRounding, layout.tooltip_rounding);
    widgets::PushStyleVar(widgets::StyleVar_WindowBorderSize, 0.f);
    widgets::PushStyleVar(widgets::StyleVar_ChildBorderSize, 0.f);
    widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize, tokens.control.border_thin);
    widgets::PushStyleVar(widgets::StyleVar_WindowTitleAlign, Point(0.5f, 0.5f));
    widgets::PushStyleVar(widgets::StyleVar_ScrollbarSize, layout.scrollbar_size);
    widgets::PushStyleVar(widgets::StyleVar_ScrollbarRounding, layout.scrollbar_rounding);
    widgets::PushStyleVar(widgets::StyleVar_GrabRounding, layout.grab_rounding);
    widgets::PushStyleVar(widgets::StyleVar_GrabMinSize, layout.grab_min_size);
    widgets::PushStyleVar(widgets::StyleVar_TabRounding, layout.tab_rounding);
    widgets::PushStyleVar(widgets::StyleVar_DisabledAlpha, layout.disabled_alpha);
    push_theme(theme);
}

void pop_workspace_style() {
    pop_theme();
    widgets::PopStyleVar(17);
}

void update_page_choreography(WorkspaceState& state, const app::WorkspaceModel& m, const app::SessionView* active) {
    auto& ui = state.ui;
    const std::uint64_t desired_session = active ? active->id : 0;
    const int desired_view = active ? state.nav.view : 0;
    const std::string desired_page = active ? ("s" + std::to_string(active->id) + ":v" + std::to_string(state.nav.view)) : "welcome";

    int slide_dir = 0;
    if (ui.page_ready) {
        if (desired_session != 0 && desired_session == ui.last_desired_session && desired_view != ui.last_desired_view) {
            slide_dir = desired_view > ui.last_desired_view ? 1 : -1;
        } else if (desired_session != 0 && ui.last_desired_session != 0 && desired_session != ui.last_desired_session) {
            int old_idx = -1, new_idx = -1;
            for (int i = 0; i < static_cast<int>(m.sessions.size()); ++i) {
                if (m.sessions[i].id == ui.last_desired_session) old_idx = i;
                if (m.sessions[i].id == desired_session) new_idx = i;
            }
            if (old_idx >= 0 && new_idx >= 0) slide_dir = new_idx > old_idx ? 1 : -1;
        }
    } else {
        ui.page.reset(desired_page);
        ui.page_ready = true;
    }

    ui.last_desired_session = desired_session;
    ui.last_desired_view = desired_view;
    ui.page.update(desired_page, ui.now, motion.page_out, motion.page_in, ui.reduced_motion, slide_dir);

    if (ui.page.displayed() == "welcome") {
        ui.page_session = 0;
        ui.page_view = 0;
    } else {
        unsigned long long id = 0;
        int view = 0;
        if (std::sscanf(ui.page.displayed().c_str(), "s%llu:v%d", &id, &view) == 2) {
            ui.page_session = static_cast<std::uint64_t>(id);
            ui.page_view = view;
        }
    }

    ui.page_alpha = ui.page.alpha();
    const float page_shift = ui.page.phase() == PageTransition::Phase::In
        ? ui.page.incoming_offset(static_cast<float>(motion.page_slide))
        : -ui.page.outgoing_offset(static_cast<float>(motion.page_out_slide));
    if (ui.page.direction() != 0) {
        ui.page_offset_x = page_shift * static_cast<float>(ui.page.direction());
        ui.page_offset_y = 0.f;
    } else {
        ui.page_offset_x = 0.f;
        ui.page_offset_y = page_shift;
    }
}

void dispatch_post_frame_actions(FrameContext& ctx) {
    auto& state = ctx.state;
    const auto& cb = ctx.cb;
    if (ctx.retry_source) {
        state.files.browsers.erase(ctx.retry_source);
        std::erase_if(state.files.pending_conflicts, [&](const auto& c) { return c.session_id == ctx.retry_source; });
        if (state.files.pending_conflicts.empty()) {
            state.files.conflict_batch_total = 0;
            state.files.conflict_apply_all = false;
            state.files.conflict_pending = false;
        }
        state.term.reset_for_retry(ctx.retry_source);
        cb.retry(ctx.retry_source);
    } else if (ctx.duplicate_source || ctx.open_host_id) {
        const auto id = ctx.open_host_id ? cb.open_host(ctx.open_host_id) : cb.duplicate(ctx.duplicate_source);
        if (id) {
            state.nav.narrow_devices = false;
            state.nav.selected = state.nav.reveal_tab = id;
            state.nav.view = 0;
            state.term.terminal_focus = state.term.restore_terminal_focus = false;
            state.ui.selection.start(0, 1, state.ui.now, std::chrono::duration<double>(motion.selection),
                                     Easing::EaseOutCubic, state.ui.reduced_motion);
        }
    }
}

} // namespace

struct Workspace::Impl {
    explicit Impl(std::string_view app_version) : state(app_version), kit(state.ui) {}
    WorkspaceState state;
    UiKit kit;
};

Workspace::Workspace() : Workspace(std::string_view{}) {}
Workspace::Workspace(std::string_view version) : impl_(std::make_unique<Impl>(version)) {}
Workspace::~Workspace() = default;

bool Workspace::terminal_input_active() const noexcept {
    return impl_->state.term.terminal_input_active;
}

Rgba Workspace::background_color() const noexcept {
    const auto c = widgets::ColorConvertU32ToFloat4(impl_->state.ui.theme.window_bg);
    return Rgba{c.x, c.y, c.z, c.w};
}

bool Workspace::theme_is_dark() const noexcept {
    return impl_->state.ui.theme.dark;
}

void Workspace::draw(const app::WorkspaceModel& m, const app::WorkspaceCallbacks& cb, WorkspaceFonts fonts) {
    auto& state = impl_->state;
    auto& ui = state.ui;
    auto& kit = impl_->kit;

    // 1. Frame tick, animators, theme & entrance choreography.
    const auto now = MotionClock::now();
    ++ui.frame_counter;
    ui.hover_anim.begin_frame(ui.frame_counter);
    ui.pill_anim.begin_frame(ui.frame_counter);
    ui.scroll_anim.begin_frame(ui.frame_counter);
    state.term.terminal_input_active = false;
    state.term.block_terminal_input = m.trust.has_value() ||
        std::any_of(m.sessions.begin(), m.sessions.end(), [](const auto& s) { return s.password_request_id != 0; });
    if (state.term.block_terminal_input) {
        state.term.terminal_focus = false;
        state.term.restore_terminal_focus = false;
    }

    ui.now = now;
    ui.reduced_motion = m.settings.reduced_motion;
    ui.resolve_theme(m);
    if (ui.first) {
        ui.first = false;
        ui.entrance.start(0, 1, now, std::chrono::duration<double>(motion.entrance),
                          Easing::LiquidSpring, ui.reduced_motion);
    }
    const float entry_raw = static_cast<float>(ui.entrance.update(now, ui.reduced_motion));
    const float entry = std::clamp(entry_raw, 0.f, 1.f);
    const float entry_side = std::clamp((entry - 0.12f) / 0.88f, 0.f, 1.f);
    ui.selection.update(now, ui.reduced_motion);
    ui.hover.update(now, ui.reduced_motion);

    if (m.notice != ui.notice_text) {
        ui.notice_text = m.notice;
        ui.notice_fade.start(0, 1, now, std::chrono::duration<double>(motion.notice),
                             Easing::EaseOutCubic, ui.reduced_motion);
    }
    const float notice_alpha = static_cast<float>(ui.notice_fade.update(now, ui.reduced_motion));

    // 2. Active session, page choreography & transfer conflict tracking.
    const app::SessionView* active = nullptr;
    for (const auto& s : m.sessions) if (s.id == state.nav.selected) { active = &s; break; }
    if (!active && !m.sessions.empty()) {
        active = &m.sessions.back();
        state.nav.selected = active->id;
    }
    if (active) {
        if (state.nav.view > 1) state.nav.view = 1;
        if (!(active->type == app::SessionType::Ssh && active->capabilities.file_transfer)) state.nav.view = 0;
    }
    update_page_choreography(state, m, active);

    std::erase_if(state.files.browsers, [&](const auto& item) {
        return std::none_of(m.sessions.begin(), m.sessions.end(), [&](const auto& session) {
            return session.id == item.first;
        });
    });
    watch_transfer_conflicts(state, m);
    if (state.files.conflict_pending) {
        state.term.block_terminal_input = true;
        state.term.terminal_focus = false;
        state.term.restore_terminal_focus = false;
    }

    // 3. Root window, ambient backdrop & responsive region geometry.
    if (fonts.regular) widgets::PushFont(fonts.regular);
    const bool session_layout = active != nullptr;
    push_workspace_style(ui.theme, session_layout);

    auto* viewport = widgets::GetMainViewport();
    widgets::SetNextWindowPos(viewport->WorkPos);
    widgets::SetNextWindowSize(viewport->WorkSize);
    widgets::PushStyleVar(widgets::StyleVar_WindowRounding, layout.window_rounding);
    widgets::Begin("JianSSH 工作空间", nullptr,
                   widgets::WindowFlags_NoDecoration | widgets::WindowFlags_NoMove |
                   widgets::WindowFlags_NoSavedSettings | widgets::WindowFlags_NoBringToFrontOnFocus |
                   widgets::WindowFlags_NoScrollbar | widgets::WindowFlags_NoScrollWithMouse);
    widgets::PopStyleVar();

    draw_ambient_backdrop(widgets::GetWindowDrawList(), viewport->Pos,
                          Point(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y), ui.theme);

    const auto full = widgets::GetContentRegionAvail();
    const bool narrow = session_layout &&
                        (full.x < layout.session_sidebar_breakpoint || viewport->WorkSize.y < layout.session_sidebar_min_height);
    if (!narrow) state.nav.narrow_devices = false;
    const bool devices_only = narrow && state.nav.narrow_devices;
    const bool show_devices = !narrow || devices_only;
    const Regions regions = compute_regions(full.x, layout);
    const float gap = session_layout ? layout.session_sidebar_gap : layout.column_gap;
    const float sidebar_width = devices_only ? full.x : (session_layout ? session_sidebar_width(full.x) : regions.sidebar);
    const float central_width = show_devices ? std::max(1.f, full.x - sidebar_width - gap) : full.x;
    const float footer_height = layout.status_bar_top_inset + std::max(18.f, widgets::GetTextLineHeight());
    const float height = std::max(1.f, full.y - widgets::GetStyle().ItemSpacing.y - std::max(layout.status_bar_height, footer_height));

    const auto previous_click = state.nav.first_connect_click;
    if (widgets::IsMouseClicked(widgets::MouseButton_Left)) state.nav.first_connect_click = 0;

    const store::Host* chosen = nullptr;
    for (const auto& h : m.hosts) if (h.id == state.nav.selected_host) { chosen = &h; break; }

    FrameContext ctx{state, m, cb, fonts};
    ctx.entry_raw = entry_raw;
    ctx.entry = entry;
    ctx.entry_side = entry_side;
    ctx.notice_alpha = notice_alpha;
    ctx.session_layout = session_layout;
    ctx.narrow = narrow;
    ctx.devices_only = devices_only;
    ctx.show_devices = show_devices;
    ctx.sidebar_width = sidebar_width;
    ctx.central_width = central_width;
    ctx.height = height;
    ctx.footer_height = footer_height;
    ctx.previous_click = previous_click;
    ctx.active = active;
    ctx.chosen = chosen;

    // 4. Sidebar + Central workbench (Home or Active Session).
    if (show_devices) draw_sidebar(ctx, kit);
    if (!devices_only) {
        if (show_devices) widgets::SameLine(0, gap);
        const Point central_origin = widgets::GetCursorScreenPos();
        draw_glass_panel(widgets::GetWindowDrawList(), central_origin,
                         Point(central_origin.x + central_width, central_origin.y + height),
                         layout.child_rounding, ui.theme, 0.40f + 0.60f * entry, false,
                         tokens.elevation.workspace_accent_tint);
        widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
        widgets::BeginChild("连接工作区", Point(central_width, height),
                            widgets::ChildFlags_AlwaysUseWindowPadding,
                            widgets::WindowFlags_NoScrollbar | widgets::WindowFlags_NoScrollWithMouse);
        widgets::SetCursorPosY(widgets::GetCursorPosY() + 8.f * (1.f - entry_raw));
        const float header_width = widgets::GetContentRegionAvail().x;
        const float content_right = widgets::GetWindowContentRegionMax().x;

        if (!session_layout) {
            draw_home_toolbar(ctx, kit, header_width);
            draw_welcome_page(ctx, kit);
        } else {
            draw_session_tabs(ctx, kit);
            draw_session_workspace(ctx, kit, header_width, content_right);
        }
        widgets::EndChild();
        widgets::PopStyleColor();
    }

    // 5. Global footer status bar & modal sheets.
    draw_status_bar(ctx, kit);
    draw_core_dialogs(ctx, kit);
    draw_file_dialogs(ctx, kit);

    widgets::End();
    pop_workspace_style();
    if (fonts.regular) widgets::PopFont();

    // 6. Dispatch post-frame mutations after releasing references to model.
    dispatch_post_frame_actions(ctx);
}

} // namespace jianssh::ui
