#include "soui_canvas.hpp"
#include "jianssh/ui/theme.hpp"

#ifndef JIANSSH_MOBILE
#include <SDL.h>
#endif
#include <mutex>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>

namespace jianssh::ui {
namespace {
using namespace widgets;
using Time = std::chrono::steady_clock;
using Id = std::uint64_t;
constexpr Id root_id = 14695981039346656037ull;
constexpr Font default_font{Typeface::Regular, 15.5f};

struct Box {
    Point a, b;
    bool contains(Point p) const { return p.x >= a.x && p.y >= a.y && p.x < b.x && p.y < b.y; }
};
Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Box intersect(Box l, Box r) {
    return {{std::max(l.a.x, r.a.x), std::max(l.a.y, r.a.y)}, {std::min(l.b.x, r.b.x), std::min(l.b.y, r.b.y)}};
}
Id hash(Id seed, std::string_view value) {
    for (unsigned char c : value) seed = (seed ^ c) * 1099511628211ull;
    return (seed ^ 0xff) * 1099511628211ull;
}
std::string_view visible_label(std::string_view text) { return text.substr(0, text.find("##")); }
std::string formatted(const char* fmt, va_list args) {
    va_list copy;
    va_copy(copy, args);
    const int length = std::vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    if (length <= 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    std::vsnprintf(result.data(), result.size() + 1, fmt, args);
    return result;
}
std::string utf8(char32_t c) {
    if (c <= 0x7f) return std::string(1, static_cast<char>(c));
    if (c <= 0x7ff) return {static_cast<char>(0xc0 | (c >> 6)), static_cast<char>(0x80 | (c & 63))};
    if (c <= 0xffff) return {static_cast<char>(0xe0 | (c >> 12)), static_cast<char>(0x80 | ((c >> 6) & 63)), static_cast<char>(0x80 | (c & 63))};
    return {static_cast<char>(0xf0 | (c >> 18)), static_cast<char>(0x80 | ((c >> 12) & 63)), static_cast<char>(0x80 | ((c >> 6) & 63)), static_cast<char>(0x80 | (c & 63))};
}
std::size_t next_utf8(std::string_view s, std::size_t p) {
    if (p == s.size()) return p;
    while (++p < s.size() && (static_cast<unsigned char>(s[p]) & 0xc0) == 0x80) {}
    return p;
}
std::size_t prev_utf8(std::string_view s, std::size_t p) {
    if (!p) return 0;
    while (--p && (static_cast<unsigned char>(s[p]) & 0xc0) == 0x80) {}
    return p;
}
void append_text(Input& input, std::string_view text) {
    for (std::size_t pos = 0; pos < text.size();) {
        const auto end = next_utf8(text, pos);
        char32_t value = static_cast<unsigned char>(text[pos]);
        if (end - pos > 1 && end - pos <= 4) {
            value &= (1 << (7 - (end - pos))) - 1;
            for (auto i = pos + 1; i < end; ++i) value = (value << 6) | (static_cast<unsigned char>(text[i]) & 63);
        }
        if (value <= 0x10ffff && !(value >= 0xd800 && value <= 0xdfff)) input.InputQueueCharacters.push_back(value);
        pos = end;
    }
}

struct TableColumn { std::string label; int flags = 0; float width = 0; std::uint32_t id = 0; };
struct PanelState {
    float scroll_x = 0, scroll_y = 0, max_x = 0, max_y = 0;
    Point size{};
    Box bounds{};
    unsigned frame = 0;
    ColumnSort sort{};
    bool sort_dirty = true;
    std::vector<float> column_widths;
};
struct Panel {
    Id id;
    PanelState* state;
    Box bounds, clip;
    Point origin, cursor, high;
    Point padding;
    Box last{};
    float line_bottom = 0, text_offset = 0;
    WindowFlags flags = 0;
    bool child = false, auto_height = false, popup = false, appearing = false;
    int depth = 0;
};
struct Table {
    int count, flags, column = -1;
    Point start{};
    float width = 0, row_y = 0, row_bottom = 0, row_height = 0, next_row = 0;
    std::vector<TableColumn> columns;
    TableSort sort;
    bool child = false;
    bool frozen_header = false;
};
struct Popup { Id id; Point anchor; Box last{}; bool modal = false; };
struct PendingWindow {
    Point position{}, pivot{}, size{}, min{}, max{1e8f, 1e8f};
    bool has_position = false;
};
struct Item {
    Id id = 0;
    Box bounds{};
    bool hovered = false, active = false, focused = false;
};
struct EditSelection {
    Id owner = 0;
    std::size_t caret = 0, anchor = 0;
    float offset_x = 0, offset_y = 0;
};
struct EditSnapshot { std::string text; std::size_t caret, anchor; };

#ifndef JIANSSH_MOBILE
bool text_or_button(const SDL_Event& e) {
    return e.type == SDL_KEYDOWN || e.type == SDL_KEYUP || e.type == SDL_TEXTINPUT ||
           e.type == SDL_TEXTEDITING || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP;
}
#endif
struct MobileEvent {
    enum class Kind { Move, Button, Scroll, Key, Text, Editing, Focus } kind = Kind::Move;
    float x = 0, y = 0, scroll = 0;
    int button = 0, key = 0;
    bool down = false, repeat = false, double_click = false;
    bool ctrl = false, shift = false, alt = false, super_key = false;
    std::string text;
};
std::mutex& clipboard_mutex() { static std::mutex m; return m; }
std::function<std::string()>& clipboard_getter() { static std::function<std::string()> fn; return fn; }
std::function<void(std::string_view)>& clipboard_setter() { static std::function<void(std::string_view)> fn; return fn; }

struct Frame {
    explicit Frame(SDL_Window* window) : renderer(window) {}
    SouiCanvas renderer;
    Canvas canvas;
    Input input;
    Style style;
    Viewport viewport;
    std::array<Color, Col_Count> colors{};
    std::vector<std::pair<ColorSlot, Color>> color_stack;
    std::vector<std::pair<StyleVar, Point>> style_stack;
    std::unordered_map<Id, PanelState> retained;
    std::unordered_map<std::string, Surface::Bounds> named_bounds;
    std::vector<Panel> panels;
    std::vector<Id> ids;
    std::vector<const Font*> fonts;
    std::vector<Box> groups;
    std::vector<Table> tables;
    std::vector<Popup> popups;
    std::vector<float> wraps;
    std::vector<bool> disabled;
    std::vector<Id> tab_order, previous_tab_order;
    std::array<bool, 3> pressed{}, released{}, down{}, double_clicked{}, ignore_release{};
    std::array<Point, 3> press_at{};
    std::array<unsigned, Key_Count> keys{};
    PendingWindow next_window;
    Item item;
    EditSelection edit;
    std::vector<EditSnapshot> undo, redo;
    Id focused = 0, captured = 0, hovered = 0, previous_hovered = 0, double_activation = 0;
    Time::time_point hover_since{};
    bool keyboard = true, keyboard_focus = false, request_focus = false, window_focused = true;
    bool drag_target = false, drag_source = false, drop_delivered = false;
    Id scroll_target = 0, previous_scroll_target = 0;
    Id scrollbar = 0;
    float scrollbar_anchor = 0;
    float next_width = 0;
    unsigned serial = 0;
    std::string clipboard, payload_type, tooltip, composition;
    Point tooltip_at{};
    std::vector<std::byte> payload_bytes;
    Payload payload;
    bool followup = false;

    Panel& panel() { return panels.back(); }
    Id item_id(std::string_view label) const { return hash(ids.empty() ? root_id : ids.back(), label); }
    int depth() const { return panels.empty() ? 0 : panels.back().depth; }
    bool enabled() const { return disabled.empty() || !disabled.back(); }
    bool interactive(int layer) const { return layer >= static_cast<int>(popups.size()); }
    Color color(ColorSlot slot) const {
        return fade_color(colors[slot], style.Alpha * (enabled() ? 1.f : style.DisabledAlpha));
    }
    void push_panel(Id id, const char* name, Box box, Point padding, WindowFlags flags, bool child, bool auto_height, bool popup, int layer) {
        auto& saved = retained[id];
        const bool appearing = saved.frame + 1 != serial || saved.frame == 0;
        const Point size = box.b - box.a;
        const Box clip = popup || panels.empty() ? intersect(box, {{}, viewport.Size}) : intersect(box, panel().clip);
        if ((child || popup) && clip.contains(input.MousePos) && interactive(layer) && !(flags & WindowFlags_NoScrollWithMouse)) {
            scroll_target = id;
            if ((previous_scroll_target == id || !previous_scroll_target) && input.MouseWheel) {
                if ((flags & WindowFlags_HorizontalScrollbar) && (!saved.max_y || input.KeyShift)) saved.scroll_x = std::clamp(saved.scroll_x - input.MouseWheel * 42, 0.f, saved.max_x);
                else saved.scroll_y = std::clamp(saved.scroll_y - input.MouseWheel * 42, 0.f, saved.max_y);
            }
        }
        const bool vertical = !(flags & WindowFlags_NoScrollbar) && saved.max_y > .5f;
        const bool horizontal = (flags & WindowFlags_HorizontalScrollbar) && saved.max_x > .5f;
        const auto draw_scrollbar = [&](bool sideways) {
            const Id bar_id = hash(id, sideways ? "scroll-x" : "scroll-y");
            const float space = std::max(1.f, (sideways ? size.x : size.y) - 4 - (horizontal && vertical ? style.ScrollbarSize : 0.f));
            const float maximum = sideways ? saved.max_x : saved.max_y;
            float& scroll = sideways ? saved.scroll_x : saved.scroll_y;
            const float length = std::clamp(space * space / (space + maximum), std::min(16.f, space), space);
            const float travel = std::max(1.f, space - length);
            const Point track = sideways ? Point{box.a.x + 2, box.b.y - style.ScrollbarSize} : Point{box.b.x - style.ScrollbarSize, box.a.y + 2};
            const Box hit{track, track + (sideways ? Point{space, style.ScrollbarSize} : Point{style.ScrollbarSize, space})};
            const float at = sideways ? input.MousePos.x - track.x : input.MousePos.y - track.y;
            if (hit.contains(input.MousePos) && clip.contains(input.MousePos) && interactive(layer) && pressed[0]) {
                scrollbar = bar_id;
                const float head = scroll / maximum * travel;
                scrollbar_anchor = at >= head && at <= head + length ? at - head : length * .5f;
            }
            if (scrollbar == bar_id && (down[0] || released[0])) scroll = std::clamp((at - scrollbar_anchor) / travel, 0.f, 1.f) * maximum;
            const float head = scroll / maximum * travel;
            const Point a = track + (sideways ? Point{head, 2} : Point{2, head});
            const Point b = a + (sideways ? Point{length, std::max(2.f, style.ScrollbarSize - 4)} : Point{std::max(2.f, style.ScrollbarSize - 4), length});
            renderer.layer(layer);
            canvas.PushClipRect(clip.a, clip.b, !popup);
            canvas.AddRectFilled(a, b, color(Col_ScrollbarGrab), style.ScrollbarRounding);
            canvas.PopClipRect();
        };
        if (vertical) draw_scrollbar(false);
        if (horizontal) draw_scrollbar(true);
        saved.frame = serial;
        saved.bounds = box;
        if (!auto_height) saved.size = size;
        const Point origin = box.a + padding - Point{saved.scroll_x, saved.scroll_y};
        panels.push_back({id, &saved, box, clip, origin, origin, origin, padding, {}, origin.y, 0, flags, child, auto_height, popup, appearing, layer});
        ids.push_back(id);
        named_bounds[name] = {box.a.x + padding.x, box.a.y + padding.y, box.b.x, box.b.y};
        renderer.layer(layer);
        canvas.PushClipRect(clip.a, clip.b, !popup);
        const Color bg = color(popup ? Col_PopupBg : child ? Col_ChildBg : Col_WindowBg);
        canvas.AddRectFilled(box.a, box.b, bg, popup ? style.PopupRounding : child ? style.ChildRounding : 0.f);
        if (vertical) panel().clip.b.x -= style.ScrollbarSize;
        if (horizontal) panel().clip.b.y -= style.ScrollbarSize;
        if (vertical || horizontal) {
            canvas.PopClipRect();
            canvas.PushClipRect(panel().clip.a, panel().clip.b, !popup);
        }
    }
    Panel pop_panel() {
        auto result = panel();
        auto& saved = *result.state;
        const Point content = result.high - result.origin;
        const Point room = result.bounds.b - result.bounds.a - result.padding - result.padding;
        saved.max_x = result.flags & WindowFlags_HorizontalScrollbar ? std::max(0.f, content.x - room.x) : 0;
        saved.max_y = result.flags & WindowFlags_NoScrollWithMouse ? 0 : std::max(0.f, content.y - room.y);
        saved.scroll_x = std::min(saved.scroll_x, saved.max_x);
        saved.scroll_y = std::min(saved.scroll_y, saved.max_y);
        if (result.auto_height) saved.size = {result.bounds.b.x - result.bounds.a.x, std::max(1.f, content.y + 2 * result.padding.y)};
        canvas.PopClipRect();
        panels.pop_back();
        ids.pop_back();
        renderer.layer(depth());
        return result;
    }
    void place(Box bounds) {
        auto& p = panel();
        p.last = bounds;
        p.high.x = std::max(p.high.x, bounds.b.x);
        p.high.y = std::max(p.high.y, bounds.b.y);
        p.line_bottom = std::max(p.line_bottom, bounds.b.y);
        p.cursor = {p.origin.x, p.line_bottom + style.ItemSpacing.y};
        if (!tables.empty() && tables.back().column >= 0 && !tables.back().child)
            tables.back().row_bottom = std::max(tables.back().row_bottom, bounds.b.y);
        p.text_offset = 0;
    }
    bool register_item(Id id, Box bounds, bool tab_stop = true, bool force_disabled = false) {
        auto& p = panel();
        const bool active = enabled() && !force_disabled && interactive(p.depth);
        const bool hover = active && p.clip.contains(input.MousePos) && bounds.contains(input.MousePos);
        if (hover) hovered = id;
        if (active && tab_stop && !(p.flags & WindowFlags_NoNav)) tab_order.push_back(id);
        if (active && ((hover && pressed[0] && !scrollbar) || (request_focus && tab_stop))) {
            focused = id;
            request_focus = false;
            if (hover && pressed[0]) { captured = id; keyboard_focus = false; }
        }
        item = {id, bounds, hover, captured == id && down[0], active && focused == id};
        place(bounds);
        return active && ((hover && released[0] && captured == id) ||
            (tab_stop && keyboard && keyboard_focus && item.focused && (keys[Key_Enter] == 1 || keys[Key_Space] == 1)));
    }
};
thread_local Frame* current_frame = nullptr;
Frame& frame() { return *current_frame; }

#ifndef JIANSSH_MOBILE
Key translate_key(SDL_Keycode value) {
    if (value >= SDLK_a && value <= SDLK_z) return static_cast<Key>(Key_A + value - SDLK_a);
    if (value >= SDLK_F1 && value <= SDLK_F12) return static_cast<Key>(Key_F1 + value - SDLK_F1);
    switch (value) {
        case SDLK_RETURN: return Key_Enter;
        case SDLK_KP_ENTER: return Key_KeypadEnter;
        case SDLK_TAB: return Key_Tab;
        case SDLK_BACKSPACE: return Key_Backspace;
        case SDLK_ESCAPE: return Key_Escape;
        case SDLK_UP: return Key_UpArrow;
        case SDLK_DOWN: return Key_DownArrow;
        case SDLK_LEFT: return Key_LeftArrow;
        case SDLK_RIGHT: return Key_RightArrow;
        case SDLK_INSERT: return Key_Insert;
        case SDLK_DELETE: return Key_Delete;
        case SDLK_HOME: return Key_Home;
        case SDLK_END: return Key_End;
        case SDLK_PAGEUP: return Key_PageUp;
        case SDLK_PAGEDOWN: return Key_PageDown;
        case SDLK_LEFTBRACKET: return Key_LeftBracket;
        case SDLK_RIGHTBRACKET: return Key_RightBracket;
        case SDLK_BACKSLASH: return Key_Backslash;
        case SDLK_SPACE: return Key_Space;
        default: return Key_Count;
    }
}
int translate_button(unsigned b) {
    if (b == SDL_BUTTON_LEFT) return MouseButton_Left;
    if (b == SDL_BUTTON_RIGHT) return MouseButton_Right;
    if (b == SDL_BUTTON_MIDDLE) return MouseButton_Middle;
    return -1;
}
#endif
Color tint_color(Tint tint) {
    const auto channel = [](float v) { return static_cast<unsigned>(std::lround(255 * std::clamp(v, 0.f, 1.f))); };
    return rgba(channel(tint.x), channel(tint.y), channel(tint.z), channel(tint.w));
}
float resolved(float value, float available, float fallback) {
    if (value > 0) return value;
    return std::max(1.f, value < 0 ? available + value : fallback);
}
Box make_item(Point size) {
    const auto p = GetCursorScreenPos();
    return {p, p + size};
}
} // namespace

struct Surface::Impl {
    explicit Impl(SDL_Window* window) : frame(window) {}
#ifndef JIANSSH_MOBILE
    ~Impl() { if (present_source) SDL_FreeSurface(present_source); }
    SDL_Surface* present_source = nullptr;
    std::deque<SDL_Event> events;
    void apply(const SDL_Event&);
#endif
    Frame frame;
    std::deque<MobileEvent> mobile_events;
    void apply_mobile(const MobileEvent&);
};
Surface::Surface(SDL_Window* window) : impl_(std::make_unique<Impl>(window)) {}
Surface::~Surface() { if (current_frame == &impl_->frame) current_frame = nullptr; }

void Surface::set_clipboard_handlers(std::function<std::string()> get_fn,
                                     std::function<void(std::string_view)> set_fn) {
    std::lock_guard<std::mutex> lock(clipboard_mutex());
    clipboard_getter() = std::move(get_fn);
    clipboard_setter() = std::move(set_fn);
}

void Surface::pointer_move(float x, float y) {
    if (!impl_->mobile_events.empty() && impl_->mobile_events.back().kind == MobileEvent::Kind::Move) {
        impl_->mobile_events.back().x = x;
        impl_->mobile_events.back().y = y;
        return;
    }
    MobileEvent e; e.kind = MobileEvent::Kind::Move; e.x = x; e.y = y;
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::pointer_button(int button, bool down, float x, float y, bool double_click) {
    MobileEvent e; e.kind = MobileEvent::Kind::Button;
    e.button = button; e.down = down; e.x = x; e.y = y; e.double_click = double_click;
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::pointer_scroll(float delta_y) {
    MobileEvent e; e.kind = MobileEvent::Kind::Scroll; e.scroll = delta_y;
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::key_input(int key, bool down, bool repeat, bool ctrl, bool shift, bool alt, bool super_key) {
    MobileEvent e; e.kind = MobileEvent::Kind::Key;
    e.key = key; e.down = down; e.repeat = repeat;
    e.ctrl = ctrl; e.shift = shift; e.alt = alt; e.super_key = super_key;
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::text_input(std::string_view utf8) {
    MobileEvent e; e.kind = MobileEvent::Kind::Text; e.text.assign(utf8);
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::text_editing(std::string_view utf8) {
    MobileEvent e; e.kind = MobileEvent::Kind::Editing; e.text.assign(utf8);
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::focus_changed(bool focused) {
    MobileEvent e; e.kind = MobileEvent::Kind::Focus; e.down = focused;
    impl_->mobile_events.push_back(std::move(e));
}
void Surface::Impl::apply_mobile(const MobileEvent& e) {
    auto& f = frame;
    auto& io = f.input;
    switch (e.kind) {
        case MobileEvent::Kind::Move:
            io.MousePos = {e.x, e.y};
            break;
        case MobileEvent::Kind::Button:
            io.MousePos = {e.x, e.y};
            if (e.button >= 0 && e.button < 3) {
                if (e.down) {
                    f.ignore_release[e.button] = false;
                    f.pressed[e.button] = f.down[e.button] = true;
                    f.press_at[e.button] = io.MousePos;
                    f.double_clicked[e.button] = e.double_click;
                } else {
                    f.released[e.button] = !std::exchange(f.ignore_release[e.button], false);
                    f.down[e.button] = false;
                }
            }
            break;
        case MobileEvent::Kind::Scroll:
            io.MouseWheel += e.scroll;
            break;
        case MobileEvent::Kind::Key:
            io.KeyCtrl = e.ctrl; io.KeyShift = e.shift; io.KeyAlt = e.alt; io.KeySuper = e.super_key;
            if (e.down && e.key >= 0 && e.key < Key_Count) f.keys[e.key] = e.repeat ? 2 : 1;
            break;
        case MobileEvent::Kind::Text:
            append_text(io, e.text);
            f.composition.clear();
            break;
        case MobileEvent::Kind::Editing:
            f.composition = e.text;
            break;
        case MobileEvent::Kind::Focus:
            f.window_focused = e.down;
            if (!e.down) { f.down = {}; f.captured = 0; f.composition.clear(); }
            break;
    }
}

#ifndef JIANSSH_MOBILE
void Surface::event(const SDL_Event& e) {
    if (e.type == SDL_MOUSEMOTION && !impl_->events.empty() && impl_->events.back().type == SDL_MOUSEMOTION) {
        impl_->events.back() = e;
        return;
    }
    impl_->events.push_back(e);
}
#endif
bool Surface::input_pending() const {
#ifndef JIANSSH_MOBILE
    if (!impl_->events.empty()) return true;
#endif
    return !impl_->mobile_events.empty() || impl_->frame.followup;
}

#ifndef JIANSSH_MOBILE
void Surface::Impl::apply(const SDL_Event& e) {
    auto& f = frame;
    auto& io = f.input;
    switch (e.type) {
        case SDL_MOUSEMOTION:
            io.MousePos = {static_cast<float>(e.motion.x), static_cast<float>(e.motion.y)};
            break;
        case SDL_MOUSEBUTTONUP:
        case SDL_MOUSEBUTTONDOWN:
            io.MousePos = {static_cast<float>(e.button.x), static_cast<float>(e.button.y)};
            if (const int button = translate_button(e.button.button); button >= 0) {
                if (e.type == SDL_MOUSEBUTTONDOWN) {
                    f.ignore_release[button] = false;
                    f.pressed[button] = f.down[button] = true;
                    f.press_at[button] = io.MousePos;
                    f.double_clicked[button] = e.button.clicks == 2;
                } else {
                    f.released[button] = !std::exchange(f.ignore_release[button], false);
                    f.down[button] = false;
                }
            }
            break;
        case SDL_MOUSEWHEEL:
            io.MouseWheel += e.wheel.preciseY * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f);
            break;
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            const auto mods = e.key.keysym.mod;
            io.KeyCtrl = mods & KMOD_CTRL; io.KeyShift = mods & KMOD_SHIFT;
            io.KeyAlt = mods & KMOD_ALT; io.KeySuper = mods & KMOD_GUI;
            if (e.type == SDL_KEYDOWN) if (const auto key = translate_key(e.key.keysym.sym); key != Key_Count) f.keys[key] = e.key.repeat ? 2 : 1;
            break;
        }
        case SDL_TEXTINPUT:
            append_text(io, e.text.text);
            f.composition.clear();
            break;
        case SDL_TEXTEDITING:
            f.composition = e.edit.text;
            break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_LEAVE) io.MousePos = {-1, -1};
            else if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                f.window_focused = false;
                f.down = {};
                f.captured = 0;
                f.composition.clear();
            } else if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) f.window_focused = true;
            break;
    }
}
#endif

void Surface::begin(int width, int height, bool keyboard_navigation,
                    float render_scale, int pixel_width, int pixel_height) {
    auto& f = impl_->frame;
    // Paint before a second action can overwrite the first action's pointer
    // position, key modifiers or edge flags. Motion and text stay batched.
    bool action = false;
#ifndef JIANSSH_MOBILE
    while (!impl_->events.empty()) {
        auto& e = impl_->events.front();
        const bool discrete = text_or_button(e) && e.type != SDL_TEXTINPUT && e.type != SDL_TEXTEDITING;
        if (action && discrete) break;
        action |= discrete;
        impl_->apply(e);
        if (e.type == SDL_TEXTINPUT || e.type == SDL_TEXTEDITING) {
            volatile unsigned char* bytes = reinterpret_cast<volatile unsigned char*>(&e);
            for (std::size_t i = 0; i < sizeof(e); ++i) bytes[i] = 0;
        }
        impl_->events.pop_front();
    }
#endif
    while (!impl_->mobile_events.empty()) {
        auto& e = impl_->mobile_events.front();
        const bool discrete = (e.kind == MobileEvent::Kind::Button || e.kind == MobileEvent::Kind::Key);
        if (action && discrete) break;
        action |= discrete;
        impl_->apply_mobile(e);
        if (!e.text.empty()) {
            volatile char* bytes = e.text.data();
            for (std::size_t i = 0; i < e.text.size(); ++i) bytes[i] = 0;
        }
        impl_->mobile_events.pop_front();
    }
    current_frame = &f;
    f.followup = false;
    const float scale = std::max(0.25f, render_scale);
    const int target_w = pixel_width > 0 ? pixel_width : std::max(1, static_cast<int>(std::lround(width * scale)));
    const int target_h = pixel_height > 0 ? pixel_height : std::max(1, static_cast<int>(std::lround(height * scale)));
    f.renderer.begin(target_w, target_h, scale);
    ++f.serial;
    f.viewport.Size = f.viewport.WorkSize = {static_cast<float>(width), static_cast<float>(height)};
    f.keyboard = keyboard_navigation;
    f.input.WantTextInput = false;
    f.next_window = {};
    f.next_width = 0;
    f.named_bounds.clear();
    f.scroll_target = 0;
    if (f.pressed[0]) f.keyboard_focus = false;
    if (!f.popups.empty()) {
        // Non-modal menus dismiss on an outside press. Swallow that press so
        // it cannot also act on a destructive button behind the menu.
        const auto& popup = f.popups.back();
        if (!popup.modal && f.pressed[0] && !popup.last.contains(f.input.MousePos)) {
            f.popups.pop_back();
            f.pressed[0] = f.released[0] = false;
            f.captured = 0;
            f.ignore_release[0] = true;
        } else if (!popup.modal && f.keys[Key_Escape]) {
            f.popups.pop_back();
            f.keys[Key_Escape] = 0;
        }
    }
    if (keyboard_navigation && f.keys[Key_Tab] && !f.previous_tab_order.empty()) {
        const auto& order = f.previous_tab_order;
        auto at = std::find(order.begin(), order.end(), f.focused);
        if (at == order.end()) f.focused = f.input.KeyShift ? order.back() : order.front();
        else {
            const auto index = static_cast<std::size_t>(at - order.begin());
            const auto step = f.input.KeyShift ? order.size() - 1 : 1;
            f.focused = order[(index + step) % order.size()];
        }
        f.keyboard_focus = true;
    }
    f.input.NavActive = f.keyboard_focus;
    if ((f.serial & 255u) == 0)
        std::erase_if(f.retained, [&](const auto& entry) { return f.serial - entry.second.frame > 512; });
}

void Surface::end_frame() {
    auto& f = impl_->frame;
    if (!f.tooltip.empty()) {
        f.renderer.layer(1000);
        const auto size = default_font.measure(default_font.size, 0, 300, f.tooltip.c_str());
        const Point extent{size.x + 18, size.y + 14};
        Point at{std::clamp(f.tooltip_at.x + 12, 0.f, std::max(0.f, f.viewport.Size.x - extent.x)),
                 std::clamp(f.tooltip_at.y + 18, 0.f, std::max(0.f, f.viewport.Size.y - extent.y))};
        f.canvas.AddRectFilled(at, at + extent, rgba(37, 42, 53, 248), 9);
        f.canvas.AddText(&default_font, default_font.size, at + Point{9, 7}, rgba(255, 255, 255, 255), f.tooltip.c_str(), nullptr, 300);
        f.tooltip.clear();
    }
    f.renderer.end();
    if (f.hovered != f.previous_hovered) f.hover_since = Time::now();
    f.previous_hovered = std::exchange(f.hovered, 0);
    f.previous_scroll_target = f.scroll_target;
    f.previous_tab_order = std::move(f.tab_order);
    f.tab_order.clear();
    if (f.released[0]) {
        f.captured = f.scrollbar = 0;
        f.double_activation = 0;
        f.payload_bytes.clear(); f.payload_type.clear(); f.payload = {};
        f.drop_delivered = false;
    }
    f.pressed = {}; f.released = {}; f.double_clicked = {}; f.keys = {};
    f.input.MouseWheel = 0;
    if (auto& text = f.input.InputQueueCharacters; !text.empty()) {
        volatile char32_t* p = text.data();
        for (std::size_t i = 0; i < text.size(); ++i) p[i] = 0;
        text.clear();
    }
}
const void* Surface::pixels() const { return impl_->frame.renderer.pixels(); }
int Surface::pixel_width() const { return impl_->frame.renderer.width(); }
int Surface::pixel_height() const { return impl_->frame.renderer.height(); }
bool Surface::want_text_input() const { return impl_->frame.input.WantTextInput; }

#ifndef JIANSSH_MOBILE
bool Surface::present(SDL_Window* window) {
    auto& f = impl_->frame;
    end_frame();
    if (!window) return true;
    if (f.input.WantTextInput && !SDL_IsTextInputActive()) SDL_StartTextInput();
    if (!f.input.WantTextInput && SDL_IsTextInputActive()) SDL_StopTextInput();
#ifdef _WIN32
    if (f.renderer.present_window()) return true;
#endif
    const auto* pixels = f.renderer.pixels();
    auto* destination = SDL_GetWindowSurface(window);
    if (!destination || !pixels) return false;
    const int width = f.renderer.width(), height = f.renderer.height();
    // Reuse the lightweight wrapper around SOUI's pixel buffer. Rebuilding an
    // SDL surface every frame added allocator jitter to animation frame times.
    auto*& source = impl_->present_source;
    if (source && (source->w != width || source->h != height)) {
        SDL_FreeSurface(source);
        source = nullptr;
    }
    if (!source) {
        source = SDL_CreateRGBSurfaceWithFormatFrom(const_cast<void*>(pixels), width, height, 32,
                                                    width * 4, SDL_PIXELFORMAT_XRGB8888);
        if (!source) return false;
    } else source->pixels = const_cast<void*>(pixels);
    // A 1:1 blit must not pass through the software scaler: besides being
    // slower, resampling an already pixel-aligned frame softens text and rims.
    const bool scaled = destination->w != width || destination->h != height;
    const int blitted = scaled ? SDL_BlitScaled(source, nullptr, destination, nullptr)
                               : SDL_BlitSurface(source, nullptr, destination, nullptr);
    return blitted == 0 && SDL_UpdateWindowSurface(window) == 0;
}
#endif
bool Surface::screenshot(const char* path) const {
#ifdef JIANSSH_MOBILE
    (void)path;
    return false;
#else
    const auto& renderer = impl_->frame.renderer;
    auto* source = SDL_CreateRGBSurfaceWithFormatFrom(const_cast<void*>(renderer.pixels()), renderer.width(), renderer.height(), 32, renderer.width() * 4, SDL_PIXELFORMAT_XRGB8888);
    if (!source) return false;
    const bool ok = SDL_SaveBMP(source, path) == 0;
    SDL_FreeSurface(source);
    return ok;
#endif
}
const char* Surface::renderer_name() const { return impl_->frame.renderer.name(); }
Surface::Bounds Surface::panel_bounds(std::string_view name) const {
    const auto& bounds = impl_->frame.named_bounds;
    const auto found = bounds.find(std::string(name));
    return found == bounds.end() ? Bounds{} : found->second;
}

namespace widgets {

Input& GetIO() { return frame().input; }
const Style& GetStyle() { return frame().style; }
Viewport* GetMainViewport() { return &frame().viewport; }
Canvas* GetWindowDrawList() { return &frame().canvas; }
Tint ColorConvertU32ToFloat4(Color c) {
    return {(c & 255) / 255.f, ((c >> 8) & 255) / 255.f, ((c >> 16) & 255) / 255.f, (c >> 24) / 255.f};
}
void PushStyleColor(ColorSlot slot, Color color) {
    auto& f = frame();
    f.color_stack.emplace_back(slot, std::exchange(f.colors[slot], color));
}
void PushStyleColor(ColorSlot slot, Tint color) { PushStyleColor(slot, tint_color(color)); }
void PopStyleColor(int count) {
    auto& f = frame();
    while (count--) {
        const auto [slot, value] = f.color_stack.back();
        f.colors[slot] = value;
        f.color_stack.pop_back();
    }
}
namespace {
Point set_style(StyleVar var, Point p) {
    auto& s = frame().style;
    switch (var) {
        case StyleVar_Alpha: return {std::exchange(s.Alpha, p.x), 0};
        case StyleVar_DisabledAlpha: return {std::exchange(s.DisabledAlpha, p.x), 0};
        case StyleVar_FrameRounding: return {std::exchange(s.FrameRounding, p.x), 0};
        case StyleVar_FrameBorderSize: return {std::exchange(s.FrameBorderSize, p.x), 0};
        case StyleVar_ChildRounding: return {std::exchange(s.ChildRounding, p.x), 0};
        case StyleVar_ChildBorderSize: return {std::exchange(s.ChildBorderSize, p.x), 0};
        case StyleVar_ScrollbarSize: return {std::exchange(s.ScrollbarSize, p.x), 0};
        case StyleVar_ScrollbarRounding: return {std::exchange(s.ScrollbarRounding, p.x), 0};
        case StyleVar_PopupRounding: return {std::exchange(s.PopupRounding, p.x), 0};
        case StyleVar_WindowPadding: return std::exchange(s.WindowPadding, p);
        case StyleVar_FramePadding: return std::exchange(s.FramePadding, p);
        case StyleVar_ItemSpacing: return std::exchange(s.ItemSpacing, p);
        case StyleVar_CellPadding: return std::exchange(s.CellPadding, p);
        case StyleVar_SelectableTextAlign: return std::exchange(s.SelectableTextAlign, p);
        default: return {};
    }
}
} // namespace
void PushStyleVar(StyleVar var, Point v) { frame().style_stack.emplace_back(var, set_style(var, v)); }
void PushStyleVar(StyleVar var, float v) { PushStyleVar(var, Point{v, 0}); }
void PopStyleVar(int count) {
    auto& stack = frame().style_stack;
    while (count--) { const auto [key, old] = stack.back(); set_style(key, old); stack.pop_back(); }
}
void PushID(const char* text) { auto& f = frame(); f.ids.push_back(f.item_id(text)); }
void PushID(int id) { PushID(std::to_string(id).c_str()); }
void PopID() { frame().ids.pop_back(); }
void PushFont(const Font* font) { frame().fonts.push_back(font); }
void PopFont() { frame().fonts.pop_back(); }
const Font* GetFont() { auto& fonts = frame().fonts; return fonts.empty() ? &default_font : fonts.back(); }
float GetFontSize() { return GetFont()->size; }
float GetFrameHeight() { return GetFontSize() + 2 * GetStyle().FramePadding.y; }
float GetFrameHeightWithSpacing() { return GetFrameHeight() + GetStyle().ItemSpacing.y; }
float GetTextLineHeight() { return GetFontSize(); }
Point CalcTextSize(const char* text, const char* end, bool hide_id, float wrap) {
    if (!text) return {};
    if (hide_id) end = text + visible_label({text, end ? static_cast<std::size_t>(end - text) : std::strlen(text)}).size();
    return GetFont()->measure(GetFontSize(), 0, wrap, text, end);
}
void SetNextWindowPos(Point position, int, Point pivot) {
    auto& next = frame().next_window;
    next.position = position; next.pivot = pivot; next.has_position = true;
}
void SetNextWindowSize(Point size, int) { frame().next_window.size = size; }
void SetNextWindowSizeConstraints(Point min, Point max) { auto& next = frame().next_window; next.min = min; next.max = max; }

bool Begin(const char* name, bool*, WindowFlags flags) {
    auto& f = frame();
    const auto next = std::exchange(f.next_window, {});
    const auto size = next.size.x > 0 ? next.size : f.viewport.Size;
    f.push_panel(f.item_id(name), name, {next.position, next.position + size}, f.style.WindowPadding, flags, false, false, false, 0);
    return true;
}
void End() { frame().pop_panel(); }
bool BeginChild(const char* name, Point size, int flags, WindowFlags window_flags) {
    auto& f = frame();
    const auto next = std::exchange(f.next_window, {});
    const auto avail = GetContentRegionAvail();
    const auto id = f.item_id(name);
    const auto a = f.panel().cursor;
    const bool auto_height = flags & ChildFlags_AutoResizeY;
    float height = resolved(size.y, avail.y, auto_height ? std::min(avail.y, next.max.y) : avail.y);
    if (auto_height) height = std::max(1.f, std::min(height, next.max.y));
    size = {resolved(size.x, avail.x, avail.x), height};
    const Point padding = flags & ChildFlags_AlwaysUseWindowPadding ? f.style.WindowPadding : Point{};
    f.push_panel(id, name, {a, a + size}, padding, window_flags, true, auto_height, false, f.depth());
    return true;
}
void EndChild() {
    auto& f = frame();
    auto child = f.pop_panel();
    if (child.auto_height) child.bounds.b.y = std::min(child.bounds.b.y, child.bounds.a.y + child.state->size.y);
    f.place(child.bounds);
    f.item = {child.id, child.bounds, IsWindowHovered() && child.bounds.contains(f.input.MousePos), false, false};
}
Point GetWindowPos() { return frame().panel().bounds.a; }
Point GetWindowSize() { const auto& p = frame().panel(); return p.bounds.b - p.bounds.a; }
float GetWindowHeight() { return GetWindowSize().y; }
Point GetWindowContentRegionMax() { const auto& p = frame().panel(); return p.clip.b - p.bounds.a - p.padding; }
Point GetContentRegionAvail() {
    auto& f = frame();
    const auto& p = f.panel();
    auto extent = p.clip.b - p.padding - p.cursor;
    if (!f.tables.empty()) {
        auto& table = f.tables.back();
        if (table.column >= 0 && !table.columns.empty()) extent.x = table.columns[table.column].width;
    }
    return {std::max(1.f, extent.x), std::max(1.f, extent.y)};
}
void SetWindowPos(Point value) {
    auto& f = frame();
    auto& p = f.panel();
    const auto delta = value - p.bounds.a;
    p.bounds = {p.bounds.a + delta, p.bounds.b + delta};
    p.origin = p.origin + delta; p.cursor = p.cursor + delta; p.high = p.high + delta;
    p.line_bottom += delta.y;
    p.clip = intersect(p.bounds, {{}, f.viewport.Size});
    f.canvas.PopClipRect();
    f.canvas.PushClipRect(p.clip.a, p.clip.b, !p.popup);
}
void SetWindowFocus() { frame().focused = 0; }
bool IsWindowFocused() { return frame().window_focused; }
bool IsWindowHovered(int) { auto& f = frame(); return f.interactive(f.depth()) && f.panel().clip.contains(f.input.MousePos); }
bool IsWindowAppearing() { return frame().panel().appearing; }
Point GetCursorScreenPos() { return frame().panel().cursor; }
Point GetCursorPos() { return GetCursorScreenPos() - GetWindowPos(); }
float GetCursorPosX() { return GetCursorPos().x; }
float GetCursorPosY() { return GetCursorPos().y; }
void SetCursorScreenPos(Point value) {
    auto& p = frame().panel();
    p.cursor = value;
    p.line_bottom = value.y;
}
void SetCursorPos(Point value) { SetCursorScreenPos(value + GetWindowPos()); }
void SetCursorPosX(float value) { frame().panel().cursor.x = GetWindowPos().x + value; }
void SetCursorPosY(float value) { SetCursorPos({GetCursorPosX(), value}); }
void SameLine(float offset, float spacing) {
    auto& f = frame();
    auto& p = f.panel();
    const float x = offset ? p.bounds.a.x + offset - p.state->scroll_x : p.last.b.x + (spacing >= 0 ? spacing : f.style.ItemSpacing.x);
    p.cursor = {x, p.last.a.y};
}
void Dummy(Point size) { auto& f = frame(); f.item = {}; f.place(make_item(size)); }
void Spacing() { Dummy({0, 0}); }
void Separator() {
    auto& f = frame();
    const auto a = GetCursorScreenPos();
    const float width = GetContentRegionAvail().x;
    f.canvas.AddLine(a, a + Point{width, 0}, f.color(Col_Separator));
    Dummy({width, 1});
}
void BeginGroup() { auto& f = frame(); f.groups.push_back({f.panel().cursor, f.panel().high}); }
void EndGroup() {
    auto& f = frame();
    const auto group = f.groups.back();
    f.groups.pop_back();
    auto& p = f.panel();
    const float end_x = p.high.x > group.b.x ? p.high.x : p.last.b.x;
    f.place({group.a, {std::max(end_x, group.a.x), p.line_bottom}});
}
float GetScrollY() { return frame().panel().state->scroll_y; }
float GetScrollMaxY() { return frame().panel().state->max_y; }
void SetScrollY(float value) {
    auto& f = frame();
    auto& p = f.panel();
    auto& scroll = p.state->scroll_y;
    const float next = std::clamp(value, 0.f, p.state->max_y);
    const float shift = scroll - next;
    scroll = next;
    p.origin.y += shift; p.cursor.y += shift; p.high.y += shift; p.line_bottom += shift;
    if (!f.tables.empty() && f.tables.back().child) {
        auto& table = f.tables.back();
        table.start.y += shift;
        table.next_row += shift;
        table.row_bottom += shift;
    }
}
void SetScrollHereX(float center) {
    auto& f = frame();
    auto& p = f.panel();
    const float desired = p.last.a.x + (p.last.b.x - p.last.a.x) * center - p.bounds.a.x - (p.bounds.b.x - p.bounds.a.x) * center;
    const auto value = std::clamp(p.state->scroll_x + desired, 0.f, std::max(p.state->max_x, p.high.x - p.bounds.b.x));
    if (value != p.state->scroll_x) f.followup = true;
    p.state->scroll_x = value;
}
void AlignTextToFramePadding() { frame().panel().text_offset = GetStyle().FramePadding.y; }

void PushTextWrapPos(float pos) { frame().wraps.push_back(pos); }
void PopTextWrapPos() { frame().wraps.pop_back(); }
namespace {
void text_item(const char* text, const char* end, Color color, bool wrap) {
    auto& f = frame();
    auto p = GetCursorScreenPos();
    float width = 0;
    if (!f.wraps.empty()) {
        const float boundary = f.wraps.back();
        width = boundary > 0 ? std::max(1.f, boundary - GetCursorPosX()) : GetContentRegionAvail().x;
    } else if (wrap) width = GetContentRegionAvail().x;
    p.y += f.panel().text_offset;
    const auto size = CalcTextSize(text, end, false, width);
    f.canvas.AddText(GetFont(), GetFontSize(), p, color, text, end, width);
    const Box b{p, p + size};
    f.item = {0, b, IsWindowHovered() && b.contains(f.input.MousePos), false, false};
    f.place(b);
}
} // namespace
void TextUnformatted(const char* text, const char* end) {
    if (frame().drag_source) {
        auto& f = frame();
        f.tooltip.assign(text, end ? end : text + std::strlen(text));
        f.tooltip_at = f.input.MousePos;
        return;
    }
    text_item(text, end, frame().color(Col_Text), false);
}
void Text(const char* fmt, ...) {
    va_list args; va_start(args, fmt); const auto value = formatted(fmt, args); va_end(args);
    TextUnformatted(value.c_str());
}
void TextWrapped(const char* fmt, ...) {
    va_list args; va_start(args, fmt); const auto value = formatted(fmt, args); va_end(args);
    text_item(value.c_str(), nullptr, frame().color(Col_Text), true);
}
void TextColored(Tint tint, const char* fmt, ...) {
    va_list args; va_start(args, fmt); const auto value = formatted(fmt, args); va_end(args);
    text_item(value.c_str(), nullptr, fade_color(tint_color(tint), GetStyle().Alpha), false);
}
void SetTooltip(const char* fmt, ...) {
    auto& f = frame();
    if (f.item.id && !IsItemHovered(HoveredFlags_DelayShort)) return;
    va_list args; va_start(args, fmt); f.tooltip = formatted(fmt, args); va_end(args);
    f.tooltip_at = f.input.MousePos;
}
void BeginDisabled(bool disabled) { auto& f = frame(); f.disabled.push_back(disabled || !f.enabled()); }
void EndDisabled() { frame().disabled.pop_back(); }
bool Button(const char* label, Point size) {
    auto& f = frame();
    const auto size_text = CalcTextSize(label, nullptr, true);
    const auto avail = GetContentRegionAvail();
    size.x = resolved(size.x, avail.x, size_text.x + 2 * f.style.FramePadding.x);
    size.y = resolved(size.y, avail.y, GetFrameHeight());
    const auto b = make_item(size);
    const bool click = f.register_item(f.item_id(label), b);
    const auto text = visible_label(label);
    f.canvas.AddRectFilled(b.a, b.b, f.color(f.item.active ? Col_ButtonActive : f.item.hovered ? Col_ButtonHovered : Col_Button), f.style.FrameRounding);
    f.canvas.PushClipRect(b.a, b.b);
    f.canvas.AddText(b.a + Point{std::max(0.f, (size.x - size_text.x) * .5f), (size.y - size_text.y) * .5f}, f.color(Col_Text), text.data(), text.data() + text.size());
    f.canvas.PopClipRect();
    return click;
}
bool InvisibleButton(const char* label, Point size) { auto& f = frame(); return f.register_item(f.item_id(label), make_item(size)); }
bool Selectable(const char* label, bool selected, int flags, Point size) {
    auto& f = frame();
    const auto avail = GetContentRegionAvail();
    if (flags & SelectableFlags_SpanAllColumns) size.x = f.tables.back().width;
    size.x = resolved(size.x, avail.x, avail.x);
    size.y = resolved(size.y, avail.y, GetTextLineHeight());
    const auto b = make_item(size);
    const auto id = f.item_id(label);
    const bool click = f.register_item(id, b, true, flags & SelectableFlags_Disabled);
    const float radius = std::min(f.style.FrameRounding, std::min(10.f, size.y * 0.5f));
    if (selected || f.item.hovered)
        f.canvas.AddRectFilled(b.a, b.b, f.color(f.item.active ? Col_HeaderActive : f.item.hovered ? Col_HeaderHovered : Col_Header), radius);
    const auto text = visible_label(label);
    if (!text.empty()) {
        const float pad_x = 8.f;
        const float align_y = f.style.SelectableTextAlign.y > 0.f
            ? f.style.SelectableTextAlign.y
            : (size.y > GetTextLineHeight() + 1.f ? 0.5f : 0.f);
        const float text_y = b.a.y + std::max(0.f, (size.y - GetFontSize()) * align_y);
        f.canvas.PushClipRect({b.a.x + pad_x, b.a.y}, {std::max(b.a.x + pad_x, b.b.x - pad_x), b.b.y});
        f.canvas.AddText({b.a.x + pad_x, text_y},
            f.color(flags & SelectableFlags_Disabled ? Col_TextDisabled : Col_Text), text.data(), text.data() + text.size());
        f.canvas.PopClipRect();
    }
    if ((flags & SelectableFlags_AllowDoubleClick) && IsItemClicked() && IsMouseDoubleClicked(0)) {
        f.double_activation = id;
        return true;
    }
    return click && f.double_activation != id;
}
bool Checkbox(const char* label, bool* value) {
    auto& f = frame();
    const auto text = visible_label(label);
    const float h = GetFrameHeight();
    const auto b = make_item({h + f.style.ItemSpacing.x + CalcTextSize(label, nullptr, true).x, h});
    const bool click = f.register_item(f.item_id(label), b);
    if (click) *value = !*value;
    f.canvas.AddRectFilled(b.a, b.a + Point{h, h}, f.color(Col_FrameBg), f.style.FrameRounding);
    if (f.style.FrameBorderSize) f.canvas.AddRect(b.a, b.a + Point{h, h}, f.color(Col_Border), f.style.FrameRounding);
    if (*value) {
        const Point mark[]{b.a + Point{h * .25f, h * .55f}, b.a + Point{h * .43f, h * .72f}, b.a + Point{h * .77f, h * .32f}};
        f.canvas.AddPolyline(mark, 3, f.color(Col_CheckMark), 0, 2);
    }
    f.canvas.AddText(b.a + Point{h + f.style.ItemSpacing.x, f.style.FramePadding.y}, f.color(Col_Text), text.data(), text.data() + text.size());
    return click;
}
void SetNextItemWidth(float width) { frame().next_width = width; }
void SetKeyboardFocusHere() { frame().request_focus = true; }
bool IsItemActive() { return frame().item.active; }
bool IsItemClicked(int button) { return IsItemHovered() && IsMouseClicked(button); }
bool IsItemFocused() { return frame().item.focused; }
bool IsItemHovered(int flags) {
    auto& f = frame();
    return f.item.hovered && (!(flags & HoveredFlags_DelayShort) ||
        (f.previous_hovered == f.item.id && Time::now() - f.hover_since >= std::chrono::milliseconds(250)));
}
Point GetItemRectMin() { return frame().item.bounds.a; }
Point GetItemRectMax() { return frame().item.bounds.b; }
bool IsMousePosValid(const Point* p) { const auto v = p ? *p : GetIO().MousePos; return v.x >= 0 && v.y >= 0; }
bool IsMouseClicked(int b) { return frame().pressed.at(b); }
bool IsMouseReleased(int b) { return frame().released.at(b); }
bool IsMouseDown(int b) { return frame().down.at(b); }
bool IsMouseDoubleClicked(int b) { return frame().double_clicked.at(b); }
bool IsKeyPressed(Key k, bool repeat) { const auto value = frame().keys[k]; return value == 1 || (repeat && value == 2); }
const char* GetClipboardText() {
    auto& clip = frame().clipboard;
    std::function<std::string()> getter;
    {
        std::lock_guard<std::mutex> lock(clipboard_mutex());
        getter = clipboard_getter();
    }
    if (getter) {
        clip = getter();
        return clip.c_str();
    }
#ifndef JIANSSH_MOBILE
    if (char* text = SDL_GetClipboardText()) { clip.assign(text); SDL_free(text); }
    else clip.clear();
#else
    clip.clear();
#endif
    return clip.c_str();
}
void SetClipboardText(const char* value) {
    std::function<void(std::string_view)> setter;
    {
        std::lock_guard<std::mutex> lock(clipboard_mutex());
        setter = clipboard_setter();
    }
    if (setter) {
        setter(value ? std::string_view(value) : std::string_view{});
        return;
    }
#ifndef JIANSSH_MOBILE
    SDL_SetClipboardText(value);
#endif
}

namespace {
bool edit_text(const char* label, const char* hint, char* buffer, std::size_t capacity,
               Point size, int flags, bool multiline, bool digits_only = false) {
    auto& f = frame();
    const auto available = GetContentRegionAvail();
    const auto padding = f.style.FramePadding;
    const float next = std::exchange(f.next_width, 0.f);
    size.x = resolved(size.x == 0 ? next : size.x, available.x, available.x * .65f);
    size.y = resolved(size.y, available.y, GetFrameHeight());
    const auto b = make_item(size);
    const Id id = f.item_id(label);
    f.register_item(id, b);
    const bool active = f.item.focused;
    const bool secret = flags & InputTextFlags_Password;
    const bool private_input = secret || (flags & InputTextFlags_NoUndoRedo);
    auto& edit = f.edit;
    std::string_view text(buffer, std::strlen(buffer));
    if (active && edit.owner != id) {
        edit = {id, text.size(), text.size()};
        f.undo.clear(); f.redo.clear();
    }
    if (active && private_input) { f.undo.clear(); f.redo.clear(); }
    bool changed = false, submitted = false;
    auto mask = [&](std::string_view value) {
        return std::string(std::count_if(value.begin(), value.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; }), '*');
    };
    auto measure = [&](std::string_view value) {
        if (!secret) return CalcTextSize(value.data(), value.data() + value.size()).x;
        const auto masked = mask(value);
        return CalcTextSize(masked.c_str()).x;
    };
    const float line_height = GetFontSize();
    auto line_start = [&](std::size_t position) {
        if (!position) return std::size_t{};
        const auto found = text.rfind('\n', position - 1);
        return found == text.npos ? 0 : found + 1;
    };
    auto line_end = [&](std::size_t position) { return std::min(text.find('\n', position), text.size()); };
    if (active) {
        f.input.WantTextInput = true;
#ifndef JIANSSH_MOBILE
        const Box clip = intersect(b, f.panel().clip);
        SDL_Rect input_rect{static_cast<int>(clip.a.x), static_cast<int>(clip.a.y),
            std::max(1, static_cast<int>(clip.b.x - clip.a.x)), std::max(1, static_cast<int>(clip.b.y - clip.a.y))};
        SDL_SetTextInputRect(&input_rect);
#endif
        edit.caret = std::min(edit.caret, text.size()); edit.anchor = std::min(edit.anchor, text.size());
        const bool command = f.input.KeyCtrl || f.input.KeySuper;
        auto move = [&](std::size_t cursor) {
            edit.caret = cursor;
            if (!f.input.KeyShift) edit.anchor = cursor;
        };
        bool recorded = false;
        auto save = [&](std::vector<EditSnapshot>& history) {
            constexpr std::size_t limit = 32;
            if (history.size() == limit) history.erase(history.begin());
            history.push_back({std::string(text), edit.caret, edit.anchor});
        };
        auto replace = [&](std::string_view insertion) {
            const auto start = std::min(edit.caret, edit.anchor), end = std::max(edit.caret, edit.anchor);
            if (start == end && insertion.empty()) return;
            if (text.size() - (end - start) + insertion.size() >= capacity) return;
            if (!private_input && !recorded) { save(f.undo); f.redo.clear(); recorded = true; }
            std::memmove(buffer + start + insertion.size(), buffer + end, text.size() - end + 1);
            if (!insertion.empty()) std::memcpy(buffer + start, insertion.data(), insertion.size());
            const auto last = text.size() - (end - start) + insertion.size();
            if (private_input) {
                volatile char* tail = buffer + last + 1;
                for (auto i = last + 1; i <= text.size(); ++i) *tail++ = 0;
            }
            text = {buffer, last};
            edit.caret = edit.anchor = start + insertion.size();
            changed = true;
        };
        auto character_at = [&](std::size_t start, float x) {
            const auto end = line_end(start);
            float last = 0;
            for (auto pos = start; pos < end;) {
                const auto next_pos = next_utf8(text, pos);
                const float width = measure(text.substr(start, next_pos - start));
                if (x < (width + last) * .5f) return pos;
                last = width;
                pos = next_pos;
            }
            return end;
        };
        auto mouse_character = [&] {
            int row = multiline ? std::max(0, static_cast<int>((f.input.MousePos.y - b.a.y - padding.y + edit.offset_y) / line_height)) : 0;
            std::size_t line = 0;
            while (row-- && line_end(line) < text.size()) line = line_end(line) + 1;
            return character_at(line, f.input.MousePos.x - b.a.x - padding.x + edit.offset_x);
        };
        if (f.item.hovered && f.pressed[0]) {
            move(mouse_character());
            if (f.double_clicked[0]) { edit.anchor = 0; edit.caret = text.size(); }
        } else if (f.captured == id && f.down[0] && std::hypot(f.input.MousePos.x - f.press_at[0].x, f.input.MousePos.y - f.press_at[0].y) > 2) {
            edit.caret = mouse_character();
        }
        if (command && !private_input) {
            const bool redo = IsKeyPressed(Key_Y, false) || (f.input.KeyShift && IsKeyPressed(Key_Z, false));
            if (redo || IsKeyPressed(Key_Z, false)) {
                auto& from = redo ? f.redo : f.undo;
                if (!from.empty() && from.back().text.size() < capacity) {
                    save(redo ? f.undo : f.redo);
                    auto snapshot = std::move(from.back());
                    from.pop_back();
                    std::memcpy(buffer, snapshot.text.c_str(), snapshot.text.size() + 1);
                    text = {buffer, snapshot.text.size()};
                    edit.caret = std::min(snapshot.caret, text.size());
                    edit.anchor = std::min(snapshot.anchor, text.size());
                    changed = recorded = true;
                }
            }
        }
        if (command && IsKeyPressed(Key_A, false)) { edit.anchor = 0; edit.caret = text.size(); }
        if (!private_input && command && (IsKeyPressed(Key_C, false) || IsKeyPressed(Key_X, false)) && edit.caret != edit.anchor) {
            const auto selected = text.substr(std::min(edit.caret, edit.anchor), std::max(edit.caret, edit.anchor) - std::min(edit.caret, edit.anchor));
            SetClipboardText(std::string(selected).c_str());
            if (IsKeyPressed(Key_X, false)) replace({});
        }
        if (command && IsKeyPressed(Key_V, false)) {
            const char* raw_clip = GetClipboardText();
            if (raw_clip && *raw_clip) {
                std::string clipboard_copy(raw_clip);
                std::string_view value(clipboard_copy);
                for (std::size_t pos = 0; pos < value.size();) {
                    const auto end = next_utf8(value, pos);
                    const unsigned char c = value[pos];
                    if ((c >= 32 && (!digits_only || (c >= '0' && c <= '9'))) || (multiline && c == '\n')) {
                        if (text.size() - (std::max(edit.caret, edit.anchor) - std::min(edit.caret, edit.anchor)) + end - pos >= capacity) break;
                        replace(value.substr(pos, end - pos));
                    }
                    pos = end;
                }
                if (private_input) {
                    volatile char* p = clipboard_copy.data();
                    for (std::size_t i = 0; i < clipboard_copy.size(); ++i) p[i] = 0;
                    auto& clip_buf = frame().clipboard;
                    volatile char* q = clip_buf.data();
                    for (std::size_t i = 0; i < clip_buf.size(); ++i) q[i] = 0;
                    clip_buf.clear();
                }
            }
        }
        if (IsKeyPressed(Key_LeftArrow)) move(!f.input.KeyShift && edit.anchor != edit.caret ? std::min(edit.anchor, edit.caret) : prev_utf8(text, edit.caret));
        if (IsKeyPressed(Key_RightArrow)) move(!f.input.KeyShift && edit.anchor != edit.caret ? std::max(edit.anchor, edit.caret) : next_utf8(text, edit.caret));
        if (IsKeyPressed(Key_Home)) move(command ? 0 : line_start(edit.caret));
        if (IsKeyPressed(Key_End)) move(command ? text.size() : line_end(edit.caret));
        if (multiline && (IsKeyPressed(Key_UpArrow) || IsKeyPressed(Key_DownArrow))) {
            const auto start = line_start(edit.caret), end = line_end(edit.caret);
            const float at = measure(text.substr(start, edit.caret - start));
            if (IsKeyPressed(Key_UpArrow) && start) move(character_at(line_start(start - 1), at));
            if (IsKeyPressed(Key_DownArrow) && end < text.size()) move(character_at(end + 1, at));
        }
        if (IsKeyPressed(Key_Backspace) || IsKeyPressed(Key_Delete)) {
            if (edit.caret == edit.anchor) edit.anchor = IsKeyPressed(Key_Backspace) ? prev_utf8(text, edit.caret) : next_utf8(text, edit.caret);
            replace({});
        }
        if (IsKeyPressed(Key_Enter, false) || IsKeyPressed(Key_KeypadEnter, false)) {
            if (multiline && !command) replace("\n");
            else submitted = true;
        }
        if (!command) for (char32_t c : f.input.InputQueueCharacters) {
            if (c >= 32 && c != 127 && (!digits_only || (c >= '0' && c <= '9'))) {
                auto encoded = utf8(c);
                replace(encoded);
                if (private_input) { volatile char* p = encoded.data(); for (std::size_t i = 0; i < encoded.size(); ++i) p[i] = 0; }
            }
        }
    }
    f.item.active = active;
    f.canvas.AddRectFilled(b.a, b.b, f.color(active ? Col_FrameBgActive : f.item.hovered ? Col_FrameBgHovered : Col_FrameBg), f.style.FrameRounding);
    const Box inner{b.a + padding, b.b - Point{std::min(8.f, padding.x), padding.y}};
    const auto cursor_start = active ? line_start(edit.caret) : 0;
    const float cursor_x = active ? measure(text.substr(cursor_start, edit.caret - cursor_start)) : 0;
    const float cursor_y = active ? std::count(text.begin(), text.begin() + cursor_start, '\n') * line_height : 0;
    if (active) {
        edit.offset_x = std::clamp(edit.offset_x, std::max(0.f, cursor_x - (inner.b.x - inner.a.x) + 2), cursor_x);
        const float min_offset_y = std::clamp(cursor_y + line_height - (inner.b.y - inner.a.y), 0.f, cursor_y);
        edit.offset_y = std::clamp(edit.offset_y, min_offset_y, cursor_y);
    }
    const Point origin = inner.a - (active ? Point{edit.offset_x, edit.offset_y} : Point{});
    f.canvas.PushClipRect(inner.a, inner.b);
    if (active && edit.anchor != edit.caret) {
        const auto start = std::min(edit.caret, edit.anchor), end = std::max(edit.caret, edit.anchor);
        float y = origin.y + std::count(text.begin(), text.begin() + line_start(start), '\n') * line_height;
        for (auto line = line_start(start); line <= end;) {
            const auto last = line_end(line);
            const float left = measure(text.substr(line, std::max(start, line) - line));
            const float right = measure(text.substr(line, std::min(last, end) - line));
            f.canvas.AddRectFilled({origin.x + left, y}, {origin.x + right, y + line_height}, f.color(Col_TextSelectedBg));
            if (last >= end) break;
            line = last + 1; y += line_height;
        }
    }
    if (text.empty() && hint) f.canvas.AddText(origin, f.color(Col_TextDisabled), hint);
    else if (secret) {
        const auto masked = mask(text);
        f.canvas.AddText(origin, f.color(Col_Text), masked.c_str());
    } else f.canvas.AddText(origin, f.color(Col_Text), text.data(), text.data() + text.size());
    if (active) {
        const Point cursor = origin + Point{cursor_x, cursor_y};
        f.canvas.AddLine(cursor, cursor + Point{0, line_height}, f.color(Col_Text));
        if (!f.composition.empty()) {
            const auto shown = secret ? mask(f.composition) : f.composition;
            f.canvas.AddText(cursor, f.color(Col_Text), shown.c_str());
            f.canvas.AddLine(cursor + Point{0, line_height - 1}, cursor + Point{CalcTextSize(shown.c_str()).x, line_height - 1}, f.color(Col_Text));
        }
    }
    f.canvas.PopClipRect();
    return flags & InputTextFlags_EnterReturnsTrue ? submitted : changed;
}
}
bool InputText(const char* id, char* value, std::size_t size, int flags) { return edit_text(id, nullptr, value, size, {}, flags, false); }
bool InputTextWithHint(const char* id, const char* hint, char* value, std::size_t size, int flags) { return edit_text(id, hint, value, size, {}, flags, false); }
bool InputTextMultiline(const char* id, char* value, std::size_t size, Point extent, int flags) { return edit_text(id, nullptr, value, size, extent, flags, true); }
bool InputInt(const char* id, int* value, int, int) {
    char text[24];
    std::snprintf(text, sizeof(text), "%d", *value);
    if (!edit_text(id, nullptr, text, sizeof(text), {}, 0, false, true)) return false;
    const auto number = std::strtoll(text, nullptr, 10);
    *value = static_cast<int>(std::clamp(number, 0LL, static_cast<long long>(std::numeric_limits<int>::max())));
    return true;
}

namespace {
void open_popup(Id id, Point anchor, bool modal) {
    auto& f = frame();
    if (std::any_of(f.popups.begin(), f.popups.end(), [&](const Popup& p) { return p.id == id; })) return;
    f.popups.resize(std::min(f.popups.size(), static_cast<std::size_t>(f.depth())));
    f.popups.push_back({id, anchor, {}, modal});
    f.focused = 0;
    f.captured = 0;
    f.input.InputQueueCharacters.clear();
}
bool begin_popup(Id id, const char* label, bool modal, WindowFlags flags, bool draw_border = false) {
    auto& f = frame();
    const auto next = std::exchange(f.next_window, {});
    const int depth = f.depth() + 1;
    if (f.popups.size() < static_cast<std::size_t>(depth) || f.popups[depth - 1].id != id) return false;
    auto& popup = f.popups[depth - 1];
    popup.modal = modal;
    const auto screen = f.viewport.Size;
    const auto previous = f.retained[id].size;
    Point size{next.size.x > 0 ? next.size.x : modal ? 480.f : 232.f,
               next.size.y > 0 ? next.size.y : previous.y > 0 ? previous.y : modal ? 320.f : 168.f};
    size.x = std::clamp(size.x, std::min(next.min.x, screen.x), std::min(next.max.x, screen.x));
    size.y = std::clamp(size.y, std::min(next.min.y, screen.y), std::min(next.max.y, screen.y));
    auto a = next.has_position ? next.position - Point{size.x * next.pivot.x, size.y * next.pivot.y}
                               : modal ? Point{(screen.x - size.x) * .5f, (screen.y - size.y) * .5f} : popup.anchor;
    a.x = std::clamp(a.x, 0.f, std::max(0.f, screen.x - size.x));
    a.y = std::clamp(a.y, 0.f, std::max(0.f, screen.y - size.y));
    popup.last = {a, a + size};
    f.renderer.layer(depth);
    if (modal) f.canvas.AddRectFilled({}, screen, f.color(Col_ModalWindowDimBg));
    else if (draw_border) {
        const Color sh = f.color(Col_BorderShadow);
        f.canvas.AddRectFilled({popup.last.a.x - 1.f, popup.last.a.y + 3.f},
                               {popup.last.b.x + 1.f, popup.last.b.y + 7.f},
                               fade_color(sh, 0.45f), f.style.PopupRounding + 1.f);
    }
    f.push_panel(id, label, popup.last, f.style.WindowPadding, flags, false, next.size.y <= 0, true, depth);
    if (!modal && draw_border) {
        f.canvas.AddRect({popup.last.a.x + 0.5f, popup.last.a.y + 0.5f},
                         {popup.last.b.x - 0.5f, popup.last.b.y - 0.5f},
                         f.color(Col_Border), std::max(0.f, f.style.PopupRounding - 0.5f), 0, 1.f);
    }
    return true;
}
} // namespace
void OpenPopup(const char* name) { auto& f = frame(); open_popup(f.item_id(name), f.input.MousePos, true); }
bool BeginPopup(const char* name) { auto& f = frame(); return begin_popup(f.item_id(name), name, false, WindowFlags_AlwaysAutoResize); }
bool BeginPopupContextItem(const char* name) {
    auto& f = frame();
    const auto item_id = f.item.id;
    const auto id = name ? f.item_id(name) : hash(item_id, "context");
    if (f.released[MouseButton_Right] && f.item.hovered) open_popup(id, f.input.MousePos, false);
    return begin_popup(id, name ? name : "菜单", false, WindowFlags_AlwaysAutoResize);
}
bool BeginPopupModal(const char* name, bool*, WindowFlags flags) {
    return begin_popup(frame().item_id(name), name, true, flags);
}
void CloseCurrentPopup() {
    auto& f = frame();
    const int depth = f.depth();
    if (depth > 0 && f.popups.size() >= static_cast<std::size_t>(depth)) f.popups.resize(depth - 1);
    f.focused = 0;
}
void EndPopup() { frame().pop_panel(); }
bool IsPopupOpen(const char* name, int flags) {
    auto& f = frame();
    if (flags & PopupFlags_AnyPopupId) return !f.popups.empty();
    if (!name) return false;
    const auto id = f.item_id(name);
    return std::any_of(f.popups.begin(), f.popups.end(), [&](const Popup& popup) { return popup.id == id; });
}
namespace {
bool begin_combo_popup(const char* label, const char* preview, float min_content_width, float exact_height) {
    auto& f = frame();
    const float width = resolved(std::exchange(f.next_width, 0.f), GetContentRegionAvail().x, GetContentRegionAvail().x * .65f);
    const auto name = std::string(label) + "##选项";
    PushStyleColor(Col_Button, f.colors[Col_FrameBg]);
    PushStyleColor(Col_ButtonHovered, f.colors[Col_FrameBgHovered]);
    PushStyleColor(Col_ButtonActive, f.colors[Col_FrameBgActive]);
    const float box_h = GetFrameHeight();
    const auto box = make_item({width, box_h});
    const bool click = f.register_item(f.item_id(label), box);
    f.canvas.AddRectFilled(box.a, box.b, f.color(f.item.active ? Col_ButtonActive : f.item.hovered ? Col_ButtonHovered : Col_Button), f.style.FrameRounding);
    const float text_y = box.a.y + std::max(0.f, (box_h - GetFontSize()) * 0.5f);
    f.canvas.PushClipRect(box.a, {std::max(box.a.x, box.b.x - 26.f), box.b.y});
    f.canvas.AddText({box.a.x + f.style.FramePadding.x, text_y}, f.color(Col_Text), preview);
    f.canvas.PopClipRect();
    PopStyleColor(3);
    const Item anchor = f.item;
    // Crisp centered vector chevron (consistent across Cairo and Direct2D/DirectWrite).
    const float cx = anchor.bounds.b.x - 14.f;
    const float cy = (anchor.bounds.a.y + anchor.bounds.b.y) * 0.5f + 0.5f;
    const Point chevron[3] = {{cx - 4.f, cy - 2.f}, {cx, cy + 2.2f}, {cx + 4.f, cy - 2.f}};
    f.canvas.AddPolyline(chevron, 3, f.color(f.item.hovered ? Col_Text : Col_TextDisabled), Path_None, 1.4f);

    const auto id = f.item_id(name);
    if (click) open_popup(id, {anchor.bounds.a.x, anchor.bounds.b.y + 4.f}, false);

    // Compact concentric popup chrome (4px padding + 10px item radius = 14px popup radius).
    // Aligns option text left edge (4 + 8 = 12px) cleanly with trigger text padding.
    constexpr float kPopupPad = 4.f;
    const float max_popup_w = std::max(80.f, f.viewport.Size.x - 16.f);
    const float popup_w = std::clamp(std::max(width, min_content_width + kPopupPad * 2.f), 80.f, max_popup_w);
    const float max_popup_h = std::max(60.f, f.viewport.Size.y - 24.f);
    const float popup_h = exact_height > 0.f ? std::min(exact_height, max_popup_h) : 0.f;

    PushStyleVar(StyleVar_WindowPadding, Point{kPopupPad, kPopupPad});
    PushStyleVar(StyleVar_ItemSpacing, Point{0.f, 2.f});
    PushStyleVar(StyleVar_PopupRounding, 14.f);
    PushStyleVar(StyleVar_PopupBorderSize, 1.f);
    PushStyleVar(StyleVar_SelectableTextAlign, Point{0.f, 0.5f});
    SetNextWindowSize({popup_w, popup_h});
    SetNextWindowSizeConstraints({popup_w, 0.f}, {max_popup_w, max_popup_h});
    const bool result = begin_popup(id, label, false, WindowFlags_AlwaysAutoResize, true);
    if (result) {
        f.groups.push_back(anchor.bounds);
    } else {
        PopStyleVar(5);
    }
    return result;
}
} // namespace
bool BeginCombo(const char* label, const char* preview) {
    return begin_combo_popup(label, preview, 0.f, 0.f);
}
void EndCombo() {
    auto& f = frame();
    const auto bounds = f.groups.back();
    f.groups.pop_back();
    EndPopup();
    PopStyleVar(5);
    f.item.bounds = bounds;
    f.item.hovered = IsWindowHovered() && bounds.contains(f.input.MousePos);
}
bool Combo(const char* label, int* value, const char* labels) {
    std::vector<const char*> options;
    for (auto p = labels; *p; p += std::strlen(p) + 1) options.push_back(p);
    if (options.empty()) return false;
    constexpr float kItemH = 30.f;
    constexpr float kItemGap = 2.f;
    constexpr float kPopupPad = 4.f;
    float max_opt_w = 0.f;
    for (const char* opt : options) max_opt_w = std::max(max_opt_w, CalcTextSize(opt).x + 20.f);
    const float exact_h = static_cast<float>(options.size()) * kItemH +
                          static_cast<float>(options.size() > 1 ? options.size() - 1 : 0) * kItemGap +
                          kPopupPad * 2.f;
    if (!begin_combo_popup(label, options[std::clamp(*value, 0, static_cast<int>(options.size()) - 1)], max_opt_w, exact_h))
        return false;
    bool changed = false;
    for (std::size_t i = 0; i < options.size(); ++i) if (Selectable(options[i], static_cast<int>(i) == *value, 0, {0, kItemH})) {
        changed = *value != static_cast<int>(i);
        *value = static_cast<int>(i);
        CloseCurrentPopup();
    }
    EndCombo();
    return changed;
}

namespace {
void layout_columns(Table& t) {
    if (t.columns.empty()) for (int i = 0; i < t.count; ++i) t.columns.push_back({});
    auto& widths = frame().panel().state->column_widths;
    if (widths.size() != static_cast<std::size_t>(t.count)) widths.assign(t.count, 0);
    float fixed = 0;
    int flexible = 0;
    for (int i = 0; i < t.count; ++i) {
        auto& column = t.columns[i];
        if (column.flags & TableColumnFlags_WidthFixed) {
            column.width = widths[i] > 0 ? widths[i] : column.width;
            column.width = std::min(column.width, std::max(32.f, t.width * .40f));
            fixed += column.width;
        } else ++flexible;
    }
    for (auto& column : t.columns) if (!(column.flags & TableColumnFlags_WidthFixed))
        column.width = std::max(1.f, (t.width - fixed) / std::max(1, flexible));
}
} // namespace
bool BeginTable(const char* label, int columns, int flags, Point size) {
    auto& f = frame();
    const bool child = flags & TableFlags_ScrollY;
    if (child) BeginChild(label, size);
    else PushID(label);
    const auto a = GetCursorScreenPos();
    f.tables.push_back({columns, flags, -1, a, GetContentRegionAvail().x, a.y, a.y, 0, a.y, {}, {}, child});
    return true;
}
void EndTable() {
    auto& f = frame();
    const auto t = std::move(f.tables.back());
    f.tables.pop_back();
    auto& p = f.panel();
    p.cursor = {t.start.x, std::max(t.next_row, t.row_bottom) + f.style.ItemSpacing.y};
    if (t.child) EndChild();
    else PopID();
}
void TableSetupColumn(const char* name, int flags, float width, std::uint32_t id) {
    frame().tables.back().columns.push_back({name, flags, width, id});
}
void TableSetupScrollFreeze(int, int rows) { frame().tables.back().frozen_header = rows != 0; }
void TableHeadersRow() {
    auto& f = frame();
    auto& t = f.tables.back();
    const float y = t.frozen_header ? f.panel().clip.a.y : t.start.y;
    const float header_height = GetFrameHeight();
    f.canvas.AddRectFilled({t.start.x, y}, {t.start.x + t.width, y + header_height}, f.color(Col_TableHeaderBg), 4);
    auto& saved = *f.panel().state;
    for (int i = 0; i < t.count; ++i) {
        layout_columns(t);
        auto& column = t.columns[i];
        float x = t.start.x;
        for (int j = 0; j < i; ++j) x += t.columns[j].width;
        SetCursorScreenPos({x, y});
        const Box header{{x, y}, {x + column.width, y + header_height}};
        const bool clicked = f.register_item(f.item_id(column.label), header);
        if (clicked && (t.flags & TableFlags_Sortable)) {
            if (saved.sort.ColumnIndex == static_cast<int>(column.id))
                saved.sort.SortDirection = saved.sort.SortDirection == SortDirection_Ascending ? SortDirection_Descending : SortDirection_Ascending;
            else saved.sort = {static_cast<int>(column.id), SortDirection_Ascending};
            saved.sort_dirty = true;
        }
        f.canvas.PushClipRect(header.a, header.b);
        f.canvas.AddText(header.a + Point{5, f.style.FramePadding.y}, f.color(Col_Text), column.label.c_str());
        if (static_cast<int>(column.id) == saved.sort.ColumnIndex && (t.flags & TableFlags_Sortable))
            f.canvas.AddText({header.b.x - 15, y + f.style.FramePadding.y}, f.color(Col_Text), saved.sort.SortDirection == SortDirection_Ascending ? "▴" : "▾");
        f.canvas.PopClipRect();
        if (i > 0 && (t.flags & TableFlags_Resizable) && (column.flags & TableColumnFlags_WidthFixed)) {
            const Id handle = hash(f.item_id(column.label), "resize");
            const Box border{{x - 3, y}, {x + 3, y + header_height}};
            if (border.contains(f.input.MousePos) && f.pressed[0] && f.interactive(f.depth())) {
                f.captured = handle;
                f.scrollbar_anchor = f.input.MousePos.x + column.width;
            }
            if (f.captured == handle && (f.down[0] || f.released[0]))
                saved.column_widths[i] = std::clamp(f.scrollbar_anchor - f.input.MousePos.x, 32.f, std::max(32.f, t.width * .40f));
        }
    }
    auto& p = f.panel();
    if (t.frozen_header) {
        p.clip.a.y += header_height;
        f.canvas.PopClipRect();
        f.canvas.PushClipRect(p.clip.a, p.clip.b);
    }
    t.start.y += header_height;
    t.next_row = t.row_bottom = t.row_y = t.start.y;
    SetCursorScreenPos(t.start);
}
TableSort* TableGetSortSpecs() {
    auto& f = frame();
    auto& t = f.tables.back();
    auto& p = *f.panel().state;
    t.sort = {&p.sort, 1, std::exchange(p.sort_dirty, false)};
    return &t.sort;
}
void TableNextRow(int, float height) {
    auto& t = frame().tables.back();
    t.row_y = std::max(t.next_row, t.row_bottom);
    t.row_height = height > 0 ? height : GetFrameHeight();
    t.row_bottom = t.row_y + t.row_height;
    t.next_row = t.row_bottom + GetStyle().ItemSpacing.y;
    t.column = -1;
}
bool TableNextColumn() {
    auto& t = frame().tables.back();
    if (t.columns.empty()) layout_columns(t);
    if (++t.column >= t.count) { TableNextRow(); t.column = 0; }
    float x = t.start.x;
    for (int i = 0; i < t.column; ++i) x += t.columns[i].width;
    auto& p = frame().panel();
    p.origin.x = x;
    SetCursorScreenPos({x, t.child ? t.row_y : std::max(t.row_y, t.start.y)});
    return true;
}

bool BeginDragDropSource() {
    auto& f = frame();
    if (!f.item.active || !f.item.id || std::hypot(f.input.MousePos.x - f.press_at[0].x, f.input.MousePos.y - f.press_at[0].y) < 6) return false;
    f.drag_source = true;
    return true;
}
void SetDragDropPayload(const char* type, const void* data, std::size_t size) {
    auto& f = frame();
    if (!f.drag_source) return;
    const auto* source = static_cast<const std::byte*>(data);
    f.payload_type = type;
    if (size) f.payload_bytes.assign(source, source + size);
    else f.payload_bytes.clear();
    f.payload = {f.payload_bytes.data(), static_cast<int>(size), false};
}
void EndDragDropSource() { frame().drag_source = false; }
bool BeginDragDropTarget() {
    auto& f = frame();
    f.drag_target = f.item.hovered && !f.payload_type.empty() && !f.drop_delivered;
    return f.drag_target;
}
const Payload* AcceptDragDropPayload(const char* type) {
    auto& f = frame();
    if (!f.drag_target || f.payload_type != type) return nullptr;
    f.payload.delivery = f.released[0];
    if (f.payload.delivery) f.drop_delivered = true;
    if (!f.payload.delivery) f.canvas.AddRect(f.item.bounds.a, f.item.bounds.b, f.color(Col_DragDropTarget), 4);
    return &f.payload;
}
void EndDragDropTarget() { frame().drag_target = false; }
const Payload* GetDragDropPayload() { auto& f = frame(); return f.payload_type.empty() ? nullptr : &f.payload; }

void VisibleRows::Begin(int count, float row_height) { count_ = count; height_ = row_height; started_ = false; }
bool VisibleRows::Step() {
    auto& f = frame();
    auto& p = f.panel();
    if (count_ == 0 || height_ <= 0) return false;
    const bool table = !f.tables.empty() && f.tables.back().child;
    if (started_) {
        const float bottom = (table ? f.tables.back().start.y : p.origin.y) + count_ * height_;
        p.high.y = std::max(p.high.y, bottom);
        if (table) f.tables.back().next_row = bottom;
        return false;
    }
    started_ = true;
    const float start = table ? f.tables.back().start.y : p.cursor.y;
    DisplayStart = std::clamp(static_cast<int>(std::floor((p.clip.a.y - start) / height_)), 0, count_);
    DisplayEnd = std::clamp(static_cast<int>(std::ceil((p.clip.b.y - start) / height_)) + 1, DisplayStart, count_);
    const float y = start + DisplayStart * height_;
    SetCursorScreenPos({p.cursor.x, y});
    if (table) f.tables.back().next_row = f.tables.back().row_bottom = y;
    return DisplayStart < DisplayEnd;
}

} // namespace widgets
} // namespace jianssh::ui
