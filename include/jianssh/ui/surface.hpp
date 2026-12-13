#pragma once

#include <array>
#include <cstdint>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

union SDL_Event;
struct SDL_Window;
struct SDL_Surface;

namespace jianssh::ui {

using Color = std::uint32_t;
constexpr Color rgba(unsigned r, unsigned g, unsigned b, unsigned a) {
    return r | (g << 8) | (b << 16) | (a << 24);
}

struct Point {
    float x{}, y{};
    constexpr Point() = default;
    constexpr Point(float px, float py) : x(px), y(py) {}
};
struct Tint {
    float x{}, y{}, z{}, w{};
    constexpr Tint() = default;
    constexpr Tint(float px, float py, float pz, float pw) : x(px), y(py), z(pz), w(pw) {}
};
struct Viewport {
    Point Pos, WorkPos, Size, WorkSize;
    Point GetCenter() const { return {WorkPos.x + WorkSize.x / 2, WorkPos.y + WorkSize.y / 2}; }
};

enum PathFlags { Path_None = 0, Path_Closed = 1, Path_RoundCornersTop = 2, Path_RoundCornersTopRight = 4 };
enum class Typeface { Regular, Heading, Mono };
struct Font {
    Typeface face;
    float size;
    Point measure(float size, float limit, float wrap, const char* text,
                  const char* end = nullptr, const char** remaining = nullptr) const;
};

class Canvas {
public:
    bool BeginBackdrop(Point size, Color key);
    void EndBackdrop(Point size, Color key);
    void AddRectFilled(Point a, Point b, Color, float radius = 0, int corners = 0);
    void AddRect(Point a, Point b, Color, float radius = 0, int corners = 0, float thickness = 1);
    void AddLine(Point a, Point b, Color, float thickness = 1);
    void AddCircleFilled(Point center, float radius, Color, int segments = 0);
    void AddCircle(Point center, float radius, Color, int segments = 0, float thickness = 1);
    void AddTriangleFilled(Point a, Point b, Point c, Color);
    void AddQuadFilled(Point a, Point b, Point c, Point d, Color);
    void AddConvexPolyFilled(const Point*, int count, Color);
    void AddPolyline(const Point*, int count, Color, int flags, float thickness);
    void PathArcTo(Point center, float radius, float start, float stop, int segments = 0);
    void PathStroke(Color, int flags, float thickness);
    void Gradient(Point a, Point b, Color start, Color end, float radius = 0,
                  int corners = 0, bool diagonal = false);
    void RadialLight(Point center, float rx, float ry, float angle, Color);
    void AddText(Point, Color, const char*, const char* end = nullptr);
    void AddText(const Font*, float, Point, Color, const char*, const char* end = nullptr,
                 float wrap = 0, const Tint* clip = nullptr, bool bold = false);
    void PushClipRect(Point a, Point b, bool intersect = true);
    void PopClipRect();
};

// Desktop uses SDL for windowing/IME; mobile uses native JNI/N-API input bridge.
// SOUI owns the drawing target across all four platforms.
class Surface {
public:
    explicit Surface(SDL_Window* window = nullptr);
    ~Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
#ifndef JIANSSH_MOBILE
    void event(const SDL_Event&);
    bool present(SDL_Window*);
#endif
    // Platform-neutral input & offscreen frame presentation (used on Android/HarmonyOS).
    void pointer_move(float x, float y);
    void pointer_button(int button, bool down, float x, float y, bool double_click = false);
    void pointer_scroll(float delta_y);
    void key_input(int key, bool down, bool repeat, bool ctrl, bool shift, bool alt, bool super_key);
    void text_input(std::string_view utf8);
    void text_editing(std::string_view utf8);
    void focus_changed(bool focused);
    void end_frame();
    const void* pixels() const;
    int pixel_width() const;
    int pixel_height() const;
    bool want_text_input() const;
    static void set_clipboard_handlers(std::function<std::string()> get_fn,
                                       std::function<void(std::string_view)> set_fn);
    bool input_pending() const;
    void begin(int width, int height, bool keyboard_navigation,
               float render_scale = 1.0f, int pixel_width = 0, int pixel_height = 0);
    bool screenshot(const char* path) const;
    const char* renderer_name() const;
    using Bounds = std::array<float, 4>;
    Bounds panel_bounds(std::string_view name) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

namespace widgets {

enum ColorSlot {
    Col_Text, Col_TextDisabled, Col_WindowBg, Col_ChildBg, Col_PopupBg, Col_Border,
    Col_BorderShadow, Col_FrameBg, Col_FrameBgHovered, Col_FrameBgActive, Col_TitleBg,
    Col_TitleBgActive, Col_TitleBgCollapsed, Col_MenuBarBg, Col_ScrollbarBg,
    Col_ScrollbarGrab, Col_ScrollbarGrabHovered, Col_ScrollbarGrabActive, Col_CheckMark,
    Col_SliderGrab, Col_SliderGrabActive, Col_Button, Col_ButtonHovered, Col_ButtonActive,
    Col_Header, Col_HeaderHovered, Col_HeaderActive, Col_Separator, Col_SeparatorHovered,
    Col_SeparatorActive, Col_ResizeGrip, Col_ResizeGripHovered, Col_ResizeGripActive,
    Col_Tab, Col_TabHovered, Col_TabSelected, Col_TabSelectedOverline, Col_TabDimmed,
    Col_TabDimmedSelected, Col_TabDimmedSelectedOverline, Col_PlotLines, Col_PlotLinesHovered,
    Col_PlotHistogram, Col_PlotHistogramHovered, Col_TableHeaderBg, Col_TableBorderStrong,
    Col_TableBorderLight, Col_TableRowBg, Col_TableRowBgAlt, Col_TextLink, Col_TextSelectedBg,
    Col_DragDropTarget, Col_NavCursor, Col_NavWindowingHighlight, Col_NavWindowingDimBg,
    Col_ModalWindowDimBg, Col_Count
};
enum StyleVar {
    StyleVar_Alpha, StyleVar_DisabledAlpha, StyleVar_WindowPadding, StyleVar_WindowRounding,
    StyleVar_WindowBorderSize, StyleVar_WindowTitleAlign, StyleVar_ChildRounding,
    StyleVar_ChildBorderSize, StyleVar_PopupRounding, StyleVar_PopupBorderSize,
    StyleVar_FramePadding, StyleVar_FrameRounding, StyleVar_FrameBorderSize,
    StyleVar_ItemSpacing, StyleVar_ScrollbarSize, StyleVar_ScrollbarRounding,
    StyleVar_GrabMinSize, StyleVar_GrabRounding, StyleVar_TabRounding,
    StyleVar_CellPadding, StyleVar_SelectableTextAlign, StyleVar_Count
};
struct Style {
    float Alpha = 1, DisabledAlpha = .55f, FrameRounding = 6, FrameBorderSize = 0;
    float ChildRounding = 0, ChildBorderSize = 0, ScrollbarSize = 11, ScrollbarRounding = 6;
    float PopupRounding = 12;
    Point FramePadding{5, 4}, WindowPadding{8, 8}, ItemSpacing{8, 4}, CellPadding{4, 2};
    Point SelectableTextAlign{};
};

using WindowFlags = unsigned;
enum : WindowFlags {
    WindowFlags_None = 0, WindowFlags_NoScrollbar = 1, WindowFlags_NoScrollWithMouse = 2,
    WindowFlags_HorizontalScrollbar = 4, WindowFlags_AlwaysAutoResize = 8, WindowFlags_NoNav = 16,
    WindowFlags_NoDecoration = 0, WindowFlags_NoMove = 0, WindowFlags_NoSavedSettings = 0,
    WindowFlags_NoBringToFrontOnFocus = 0, WindowFlags_NoTitleBar = 0
};
enum { ChildFlags_AlwaysUseWindowPadding = 1, ChildFlags_AutoResizeY = 2, ChildFlags_AlwaysAutoResize = 4 };
enum { SelectableFlags_None = 0, SelectableFlags_SpanAllColumns = 1, SelectableFlags_AllowDoubleClick = 2, SelectableFlags_Disabled = 4 };
enum { HoveredFlags_ChildWindows = 1, HoveredFlags_DelayShort = 2, Cond_Always = 0 };
enum { PopupFlags_AnyPopupId = 1, PopupFlags_AnyPopup = 1 };
enum { InputTextFlags_None = 0, InputTextFlags_Password = 1, InputTextFlags_EnterReturnsTrue = 2, InputTextFlags_NoUndoRedo = 4 };
enum { MouseButton_Left = 0, MouseButton_Right = 1, MouseButton_Middle = 2 };
enum Key {
    Key_A, Key_B, Key_C, Key_D, Key_E, Key_F, Key_G, Key_H, Key_I, Key_J, Key_K, Key_L,
    Key_M, Key_N, Key_O, Key_P, Key_Q, Key_R, Key_S, Key_T, Key_U, Key_V, Key_W, Key_X, Key_Y, Key_Z,
    Key_F1, Key_F2, Key_F3, Key_F4, Key_F5, Key_F6, Key_F7, Key_F8, Key_F9, Key_F10, Key_F11, Key_F12,
    Key_Enter, Key_KeypadEnter, Key_Tab, Key_Backspace, Key_Escape, Key_UpArrow, Key_DownArrow,
    Key_LeftArrow, Key_RightArrow, Key_Insert, Key_Delete, Key_Home, Key_End, Key_PageUp, Key_PageDown,
    Key_LeftBracket, Key_RightBracket, Key_Backslash, Key_Space, Key_Count
};
struct Input {
    Point MousePos{-1, -1};
    float MouseWheel = 0;
    bool KeyCtrl = false, KeyAlt = false, KeyShift = false, KeySuper = false;
    bool NavActive = false, WantTextInput = false;
    std::vector<char32_t> InputQueueCharacters;
};

Input& GetIO();
const Style& GetStyle();
Viewport* GetMainViewport();
Canvas* GetWindowDrawList();
Tint ColorConvertU32ToFloat4(Color);
void PushStyleColor(ColorSlot, Tint);
void PushStyleColor(ColorSlot, Color);
void PopStyleColor(int count = 1);
void PushStyleVar(StyleVar, float);
void PushStyleVar(StyleVar, Point);
void PopStyleVar(int count = 1);
void PushID(const char*);
void PushID(int);
void PopID();
void PushFont(const Font*);
void PopFont();
const Font* GetFont();
float GetFontSize();
float GetFrameHeight();
float GetFrameHeightWithSpacing();
float GetTextLineHeight();
Point CalcTextSize(const char*, const char* end = nullptr, bool hide_id = false, float wrap = 0);

void SetNextWindowPos(Point, int condition = 0, Point pivot = {});
void SetNextWindowSize(Point, int condition = 0);
void SetNextWindowSizeConstraints(Point, Point);
bool Begin(const char*, bool* = nullptr, WindowFlags = 0);
void End();
bool BeginChild(const char*, Point size = {}, int flags = 0, WindowFlags = 0);
void EndChild();
Point GetWindowPos();
Point GetWindowSize();
float GetWindowHeight();
Point GetWindowContentRegionMax();
Point GetContentRegionAvail();
void SetWindowPos(Point);
void SetWindowFocus();
bool IsWindowFocused();
bool IsWindowHovered(int flags = 0);
bool IsWindowAppearing();
Point GetCursorScreenPos();
Point GetCursorPos();
float GetCursorPosX();
float GetCursorPosY();
void SetCursorScreenPos(Point);
void SetCursorPos(Point);
void SetCursorPosX(float);
void SetCursorPosY(float);
void SameLine(float offset = 0, float spacing = -1);
void Dummy(Point);
void Spacing();
void Separator();
void BeginGroup();
void EndGroup();
float GetScrollY();
float GetScrollMaxY();
void SetScrollY(float);
void SetScrollHereX(float);
void AlignTextToFramePadding();

void PushTextWrapPos(float);
void PopTextWrapPos();
void TextUnformatted(const char*, const char* end = nullptr);
void Text(const char*, ...);
void TextWrapped(const char*, ...);
void TextColored(Tint, const char*, ...);
void SetTooltip(const char*, ...);
void BeginDisabled(bool = true);
void EndDisabled();
bool Button(const char*, Point size = {});
bool InvisibleButton(const char*, Point size);
bool Selectable(const char*, bool selected = false, int flags = 0, Point size = {});
bool Checkbox(const char*, bool*);
bool InputText(const char*, char*, std::size_t, int flags = 0);
bool InputTextWithHint(const char*, const char*, char*, std::size_t, int flags = 0);
bool InputTextMultiline(const char*, char*, std::size_t, Point, int flags = 0);
bool InputInt(const char*, int*, int, int);
void SetNextItemWidth(float);
void SetKeyboardFocusHere();
bool IsItemActive();
bool IsItemClicked(int button = 0);
bool IsItemFocused();
bool IsItemHovered(int flags = 0);
Point GetItemRectMin();
Point GetItemRectMax();
bool IsMousePosValid(const Point* = nullptr);
bool IsMouseClicked(int);
bool IsMouseReleased(int);
bool IsMouseDown(int);
bool IsMouseDoubleClicked(int);
bool IsKeyPressed(Key, bool repeat = true);
const char* GetClipboardText();
void SetClipboardText(const char*);

void OpenPopup(const char*);
bool BeginPopup(const char*);
bool BeginPopupContextItem(const char*);
bool BeginPopupModal(const char*, bool*, WindowFlags);
void CloseCurrentPopup();
void EndPopup();
bool IsPopupOpen(const char*, int flags = 0);
bool BeginCombo(const char*, const char* preview);
void EndCombo();
bool Combo(const char*, int*, const char* labels);

enum { TableFlags_ScrollY = 1, TableFlags_SizingStretchProp = 2, TableFlags_SizingStretchSame = 4, TableFlags_Sortable = 8, TableFlags_Resizable = 16 };
enum { TableColumnFlags_WidthStretch = 1, TableColumnFlags_WidthFixed = 2, TableColumnFlags_DefaultSort = 4 };
enum { SortDirection_Ascending = 1, SortDirection_Descending = 2 };
struct ColumnSort { int ColumnIndex = 0, SortDirection = SortDirection_Ascending; };
struct TableSort { const ColumnSort* Specs = nullptr; int SpecsCount = 0; bool SpecsDirty = true; };
bool BeginTable(const char*, int columns, int flags, Point size = {});
void EndTable();
void TableSetupColumn(const char*, int flags, float width, std::uint32_t id);
void TableSetupScrollFreeze(int, int);
void TableHeadersRow();
TableSort* TableGetSortSpecs();
void TableNextRow(int flags = 0, float height = 0);
bool TableNextColumn();

struct Payload {
    const void* Data = nullptr;
    int DataSize = 0;
    bool delivery = false;
    bool IsDelivery() const { return delivery; }
};
bool BeginDragDropSource();
void SetDragDropPayload(const char*, const void*, std::size_t);
void EndDragDropSource();
bool BeginDragDropTarget();
const Payload* AcceptDragDropPayload(const char*);
void EndDragDropTarget();
const Payload* GetDragDropPayload();

class VisibleRows {
public:
    void Begin(int count, float row_height);
    bool Step();
    int DisplayStart = 0, DisplayEnd = 0;
private:
    int count_ = 0;
    float height_ = 0;
    bool started_ = false;
};

} // namespace widgets
} // namespace jianssh::ui
