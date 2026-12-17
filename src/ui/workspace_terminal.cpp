#include "workspace_terminal.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace jianssh::ui {
namespace {

Color resolve_term_color(const Theme& theme, const app::TerminalColor& c, bool foreground) {
    if (c.kind == app::ColorKind::Default) return foreground ? theme.terminal_fg : theme.terminal_bg;
    if (c.kind == app::ColorKind::TrueColor) return rgba(c.red, c.green, c.blue, 255);
    unsigned i = c.index;
    if (i < 16) return theme.ansi[i];
    if (i >= 232) {
        const unsigned v = 8 + (i - 232) * 10;
        return rgba(v, v, v, 255);
    }
    i -= 16;
    auto channel = [](unsigned n) { return n ? 55 + n * 40 : 0; };
    return rgba(channel(i / 36), channel((i / 6) % 6), channel(i % 6), 255);
}

} // namespace

void draw_terminal_view(FrameContext& ctx, UiKit& kit, const app::SessionView& s) {
    auto& term = ctx.state.term;
    const auto& ui = ctx.state.ui;
    const auto& theme = ui.theme;
    const auto& cb = ctx.cb;
    const auto& fonts = ctx.fonts;

    if (!s.terminal) {
        kit.label("终端尚未就绪。连接状态由后台会话提供。");
        return;
    }

    const Font* font = fonts.mono ? fonts.mono : widgets::GetFont();
    widgets::PushFont(font);
    const float size = widgets::GetFontSize();
    widgets::PopFont();
    const float cw = std::max(1.f, font->measure(size, 1000, 0, "M").x);
    const float ch = size + 3.f;
    const auto avail = widgets::GetContentRegionAvail();
    const float grid_padding = 2.f * layout.terminal_padding;
    const int cols = std::max(2, static_cast<int>((avail.x - grid_padding) / cw));
    const int rows = std::max(1, static_cast<int>((avail.y - grid_padding) / ch));
    if ((term.last_cols != cols || term.last_rows != rows || term.resized_session != s.id) && cb.resize) {
        term.selection_valid = false;
        term.selecting = false;
        term.last_cols = cols;
        term.last_rows = rows;
        term.resized_session = s.id;
        cb.resize(s.id, cols, rows);
    }

    const auto origin = widgets::GetCursorScreenPos();
    widgets::InvisibleButton("终端输入区域", Point(std::max(1.f, avail.x), std::max(1.f, avail.y)));
    if (term.restore_terminal_focus && !term.paste_pending &&
        !widgets::IsPopupOpen(nullptr, widgets::PopupFlags_AnyPopupId)) {
        widgets::SetWindowFocus();
        term.terminal_focus = true;
        term.restore_terminal_focus = false;
    }
    if (widgets::IsItemClicked()) {
        term.terminal_focus = true;
        widgets::SetWindowFocus();
    }
    if (widgets::IsMouseClicked(0) && !widgets::IsItemHovered()) term.terminal_focus = false;

    const bool report_mouse = !term.block_terminal_input && s.connected && s.terminal->scroll_offset() == 0 &&
                              s.terminal->mouse_tracking() && (!widgets::GetIO().KeyShift || term.terminal_mouse_buttons) &&
                              !widgets::IsPopupOpen(nullptr, widgets::PopupFlags_AnyPopupId) &&
                              ui.page.phase() == PageTransition::Phase::Idle;
    if (!report_mouse && widgets::IsItemHovered() && widgets::GetIO().MouseWheel != 0.f &&
        !widgets::IsPopupOpen(nullptr, widgets::PopupFlags_AnyPopupId) &&
        ui.page.phase() == PageTransition::Phase::Idle) {
        const float wheel = widgets::GetIO().MouseWheel;
        s.terminal->scroll(wheel > 0 ? std::max(1, static_cast<int>(wheel * 3))
                                     : std::min(-1, static_cast<int>(wheel * 3)));
        term.selection_valid = false;
        term.selecting = false;
    }

    const bool context_requested = !report_mouse && widgets::IsItemHovered() &&
                                   widgets::IsMouseClicked(widgets::MouseButton_Right);
    if (context_requested) {
        term.terminal_focus = true;
        widgets::OpenPopup("终端操作");
    }

    auto* dl = widgets::GetWindowDrawList();
    const float fade = ui.page_alpha;
    const Point term_end(origin.x + avail.x, origin.y + avail.y);
    dl->AddRectFilled(origin, term_end, fade_color(theme.terminal_bg, fade), layout.terminal_rounding);
    draw_glass_rim(dl, origin, term_end, layout.terminal_rounding,
                   fade_color(theme.glass_rim_top, 0.62f * fade),
                   fade_color(theme.glass_rim_bottom, 0.85f * fade), tokens.control.border_thin);

    const Point p(origin.x + layout.terminal_padding, origin.y + layout.terminal_padding);
    dl->PushClipRect(origin, term_end, true);
    auto snap = s.terminal->viewport_snapshot();
    if (term.selection_session != s.id) {
        term.selection_session = s.id;
        term.selection_valid = false;
        term.selecting = false;
        term.terminal_mouse_buttons = 0;
    }
    const int grid_rows = std::min(rows, snap.rows);
    const int grid_cols = std::min(cols, snap.cols);
    auto cell_at_mouse = [&] {
        const auto mouse = widgets::GetIO().MousePos;
        const int r = std::clamp(static_cast<int>((mouse.y - p.y) / ch), 0, std::max(0, grid_rows - 1));
        const int c = std::clamp(static_cast<int>((mouse.x - p.x) / cw), 0, std::max(0, grid_cols - 1));
        return r * grid_cols + c;
    };

    if (grid_rows > 0 && grid_cols > 0) {
        auto& io = widgets::GetIO();
        app::Modifier mouse_mod = app::Modifier::None;
        if (io.KeyCtrl) mouse_mod = mouse_mod | app::Modifier::Ctrl;
        if (io.KeyAlt) mouse_mod = mouse_mod | app::Modifier::Alt;
        if (io.KeyShift) mouse_mod = mouse_mod | app::Modifier::Shift;
        const auto mouse = io.MousePos;
        const bool in_grid = widgets::IsItemHovered() && mouse.x >= p.x && mouse.y >= p.y &&
                             mouse.x < p.x + grid_cols * cw && mouse.y < p.y + grid_rows * ch;
        const int cell = cell_at_mouse();
        if (report_mouse && (in_grid || term.terminal_mouse_buttons)) {
            s.terminal->mouse_move(cell / grid_cols, cell % grid_cols, mouse_mod);
            const int buttons[] = {widgets::MouseButton_Left, widgets::MouseButton_Middle, widgets::MouseButton_Right};
            for (int i = 0; i < 3; ++i) {
                const unsigned bit = 1u << i;
                if (in_grid && widgets::IsMouseClicked(buttons[i])) {
                    term.terminal_mouse_buttons |= bit;
                    term.selection_valid = false;
                    term.selecting = false;
                    term.terminal_focus = true;
                    widgets::SetWindowFocus();
                    s.terminal->mouse_button(i + 1, true, mouse_mod);
                }
                if ((term.terminal_mouse_buttons & bit) && widgets::IsMouseReleased(buttons[i])) {
                    s.terminal->mouse_button(i + 1, false, mouse_mod);
                    term.terminal_mouse_buttons &= ~bit;
                }
            }
            if (in_grid && io.MouseWheel != 0.f) {
                const int button = io.MouseWheel > 0 ? 4 : 5;
                const int count = std::max(1, static_cast<int>(std::abs(io.MouseWheel)));
                for (int i = 0; i < count; ++i) s.terminal->mouse_button(button, true, mouse_mod);
            }
        } else if (!report_mouse) {
            term.terminal_mouse_buttons = 0;
            if (widgets::IsItemClicked()) {
                term.selection_anchor = term.selection_end = cell;
                term.selecting = true;
                term.selection_valid = false;
            }
            if (term.selecting && widgets::IsMouseDown(0)) {
                term.selection_end = cell;
                term.selection_valid = term.selection_end != term.selection_anchor;
            }
            if (term.selecting && widgets::IsMouseReleased(0)) term.selecting = false;
        }
    }

    const int selection_first = std::min(term.selection_anchor, term.selection_end);
    const int selection_last = std::max(term.selection_anchor, term.selection_end);
    auto copy_selection = [&] {
        if (!term.selection_valid || grid_cols <= 0) return;
        std::string text;
        for (int r = selection_first / grid_cols; r <= selection_last / grid_cols && r < grid_rows; ++r) {
            std::string line;
            const int first = r == selection_first / grid_cols ? selection_first % grid_cols : 0;
            const int last = r == selection_last / grid_cols ? selection_last % grid_cols : grid_cols - 1;
            for (int c = first; c <= last && c < static_cast<int>(snap.lines[r].size()); ++c) {
                const auto& cell = snap.lines[r][c];
                if (cell.width == 0) {
                    if (c == first && c > 0) line += snap.lines[r][c - 1].text;
                    continue;
                }
                line += cell.text.empty() ? " " : cell.text;
            }
            while (!line.empty() && line.back() == ' ') line.pop_back();
            if (r != selection_first / grid_cols) text += '\n';
            text += line;
        }
        widgets::SetClipboardText(text.c_str());
    };

    std::string text_run;
    for (int r = 0; r < std::min(rows, snap.rows); ++r) {
        if (r >= static_cast<int>(snap.lines.size())) break;
        const auto& line = snap.lines[r];
        const int line_cols = std::min(cols, static_cast<int>(line.size()));
        int run_start = -1;
        Color run_fg = 0;
        bool run_bold = false;
        auto flush_run = [&] {
            if (!text_run.empty()) {
                dl->AddText(font, size, Point(p.x + run_start * cw, p.y + r * ch), run_fg,
                            text_run.c_str(), nullptr, 0, nullptr, run_bold);
                text_run.clear();
                run_start = -1;
            }
        };
        for (int c = 0; c < line_cols; ++c) {
            const auto& cell = line[c];
            if (cell.width == 0) {
                flush_run();
                continue;
            }
            const bool custom_bg = cell.style.reverse || cell.bg.kind != app::ColorKind::Default;
            auto fg = resolve_term_color(theme, cell.fg, true);
            auto bg = resolve_term_color(theme, cell.bg, false);
            if (cell.style.reverse) std::swap(fg, bg);
            fg = fade_color(fg, fade);
            const Point q(p.x + c * cw, p.y + r * ch);
            const Point end(q.x + cw * std::max(1, cell.width), q.y + ch);
            if (custom_bg) dl->AddRectFilled(q, end, fade_color(bg, fade));
            if (term.selection_valid &&
                r * grid_cols + c <= selection_last &&
                r * grid_cols + c + std::max(1, cell.width) - 1 >= selection_first) {
                dl->AddRectFilled(q, end, fade_color(theme.terminal_selection, fade));
            }
            if (!cell.style.conceal && !cell.text.empty()) {
                const bool batchable = cell.width == 1 && cell.text.size() == 1 &&
                                       static_cast<unsigned char>(cell.text[0]) >= 0x20 &&
                                       static_cast<unsigned char>(cell.text[0]) <= 0x7e;
                if (batchable) {
                    if (run_start >= 0 && (fg != run_fg || cell.style.bold != run_bold ||
                                           c != run_start + static_cast<int>(text_run.size()))) {
                        flush_run();
                    }
                    if (run_start < 0) {
                        run_start = c;
                        run_fg = fg;
                        run_bold = cell.style.bold;
                    }
                    text_run.push_back(cell.text[0]);
                } else {
                    flush_run();
                    dl->AddText(font, size, q, fg, cell.text.c_str(), nullptr, 0, nullptr, cell.style.bold);
                }
                if (cell.style.underline) dl->AddLine(Point(q.x, end.y - 2), Point(end.x, end.y - 2), fg);
                if (cell.style.strike) dl->AddLine(Point(q.x, q.y + ch * 0.55f), Point(end.x, q.y + ch * 0.55f), fg);
            } else {
                flush_run();
            }
        }
        flush_run();
    }

    const auto& cur = snap.cursor;
    if (cur.visible && cur.row >= 0 && cur.row < rows && cur.col >= 0 && cur.col < cols) {
        const Point q(p.x + cur.col * cw, p.y + cur.row * ch);
        const Color cursor_color = fade_color(theme.terminal_cursor, fade);
        constexpr float inset = 3.f;
        if (cur.shape == 2) dl->AddRectFilled(Point(q.x, q.y + ch - 2), Point(q.x + cw, q.y + ch), cursor_color);
        else if (cur.shape == 3) dl->AddRectFilled(Point(q.x, q.y + inset), Point(q.x + 2, q.y + ch - inset), cursor_color);
        else dl->AddRect(Point(q.x, q.y + inset), Point(q.x + cw, q.y + ch - inset),
                         fade_color(term.terminal_focus ? theme.terminal_cursor : theme.muted, fade));
    }
    dl->PopClipRect();

    if (kit.begin_glass_popup("终端操作")) {
        term.terminal_menu_open = true;
        if (kit.glass_menu_item("回到实时输出", nullptr, s.terminal->scroll_offset() != 0)) {
            s.terminal->scroll_to_bottom();
            term.selection_valid = false;
            term.restore_terminal_focus = true;
        }
        if (kit.glass_menu_item("复制选中内容", "Ctrl+Shift+C", term.selection_valid)) {
            copy_selection();
            term.restore_terminal_focus = true;
        }
        if (kit.glass_menu_item("粘贴", "Ctrl+Shift+V", s.connected)) {
            term.request_paste(s);
        }
        kit.end_glass_popup();
    } else if (term.terminal_menu_open) {
        term.terminal_menu_open = false;
        if (!term.paste_pending && !widgets::IsMouseClicked(0)) term.restore_terminal_focus = true;
    }

    if (term.block_terminal_input || !term.terminal_focus || !s.connected ||
        widgets::IsPopupOpen(nullptr, widgets::PopupFlags_AnyPopupId) || !widgets::IsWindowFocused()) {
        return;
    }
    if (ui.page.phase() != PageTransition::Phase::Idle) return;

    term.terminal_input_active = true;
    auto& io = widgets::GetIO();
    app::Modifier mod = app::Modifier::None;
    if (io.KeyCtrl) mod = mod | app::Modifier::Ctrl;
    if (io.KeyAlt) mod = mod | app::Modifier::Alt;
    if (io.KeyShift) mod = mod | app::Modifier::Shift;

    struct KeyMap { widgets::Key input; app::Key terminal; };
    static constexpr KeyMap kKeys[] = {
        {widgets::Key_Enter, app::Key::Enter}, {widgets::Key_KeypadEnter, app::Key::Enter},
        {widgets::Key_Tab, app::Key::Tab}, {widgets::Key_Backspace, app::Key::Backspace},
        {widgets::Key_Escape, app::Key::Escape}, {widgets::Key_UpArrow, app::Key::Up},
        {widgets::Key_DownArrow, app::Key::Down}, {widgets::Key_LeftArrow, app::Key::Left},
        {widgets::Key_RightArrow, app::Key::Right}, {widgets::Key_Insert, app::Key::Insert},
        {widgets::Key_Delete, app::Key::Delete}, {widgets::Key_Home, app::Key::Home},
        {widgets::Key_End, app::Key::End}, {widgets::Key_PageUp, app::Key::PageUp},
        {widgets::Key_PageDown, app::Key::PageDown}
    };

    if (io.KeyShift && (widgets::IsKeyPressed(widgets::Key_PageUp) || widgets::IsKeyPressed(widgets::Key_PageDown))) {
        s.terminal->scroll(widgets::IsKeyPressed(widgets::Key_PageUp) ? std::max(1, rows - 1) : -std::max(1, rows - 1));
        term.selection_valid = false;
        term.selecting = false;
    } else if (io.KeyCtrl && io.KeyShift && widgets::IsKeyPressed(widgets::Key_C, false)) {
        copy_selection();
    } else if ((io.KeyCtrl && io.KeyShift && widgets::IsKeyPressed(widgets::Key_V, false)) ||
               (io.KeyShift && !io.KeyCtrl && widgets::IsKeyPressed(widgets::Key_Insert, false))) {
        term.request_paste(s);
    } else {
        bool typing = !io.InputQueueCharacters.empty();
        for (const auto& k : kKeys) typing |= widgets::IsKeyPressed(k.input);
        if (typing) {
            s.terminal->scroll_to_bottom();
            term.selection_valid = false;
        }
        for (const auto& k : kKeys) if (widgets::IsKeyPressed(k.input)) s.terminal->key(k.terminal, mod);
        for (int i = 0; i < 12; ++i)
            if (widgets::IsKeyPressed(static_cast<widgets::Key>(widgets::Key_F1 + i)))
                s.terminal->function_key(i + 1, mod);
        if (io.KeyCtrl) {
            for (int i = 0; i < 26; ++i)
                if (widgets::IsKeyPressed(static_cast<widgets::Key>(widgets::Key_A + i)))
                    s.terminal->unichar(U'a' + i, mod);
            if (widgets::IsKeyPressed(widgets::Key_LeftBracket)) s.terminal->unichar(U'[', mod);
            if (widgets::IsKeyPressed(widgets::Key_RightBracket)) s.terminal->unichar(U']', mod);
            if (widgets::IsKeyPressed(widgets::Key_Backslash)) s.terminal->unichar(U'\\', mod);
            if (widgets::IsKeyPressed(widgets::Key_Space)) s.terminal->unichar(U' ', mod);
        } else {
            for (const auto c : io.InputQueueCharacters) {
                if (c >= 32 && c != 127) s.terminal->unichar(c, io.KeyAlt ? app::Modifier::Alt : app::Modifier::None);
            }
        }
    }
    io.WantTextInput = true;
}

} // namespace jianssh::ui
