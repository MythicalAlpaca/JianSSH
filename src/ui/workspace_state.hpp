#pragma once
// Decomposed presentation state owned by Workspace::Impl.
// Separated into cohesive sub-domains (navigation, device form, terminal,
// SFTP browser, dialogs, motion/theme) with automatic secret wiping.

#include "jianssh/app/terminal.hpp"
#include "jianssh/ui/glass.hpp"
#include "jianssh/ui/interaction.hpp"
#include "jianssh/ui/layout.hpp"
#include "jianssh/ui/motion.hpp"
#include "jianssh/ui/surface.hpp"
#include "jianssh/ui/system_theme.hpp"
#include "jianssh/ui/theme.hpp"
#include "jianssh/ui/workspace.hpp"
#include "key_file_picker.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace jianssh::ui {

inline void wipe_bytes(char* p, std::size_t n) noexcept {
    volatile char* v = p;
    while (n--) *v++ = 0;
}

template <std::size_t N>
inline void copy_to_buf(std::array<char, N>& dst, const std::string& src) {
    std::snprintf(dst.data(), dst.size(), "%s", src.c_str());
}

inline Tint tone(Color color) { return widgets::ColorConvertU32ToFloat4(color); }

inline std::string elide(const Font* font, float size, std::string_view text, float max_width) {
    return elide_fast(font, size, text, max_width);
}

struct NavigationState {
    std::uint64_t selected = 0;
    std::int64_t selected_host = 0;
    std::array<char, 160> search{};
    std::string group;
    int view = 0; // 0: terminal, 1: files
    bool narrow_devices = false;
    std::uint64_t first_connect_click = 0;
    std::uint64_t reveal_tab = 0;
};

struct DeviceFormState {
    struct KeyTask {
        std::mutex mutex;
        bool done = false;
        KeyFilePickerResult result;
    };

    store::Host draft;
    std::array<char, 160> name{}, host{}, user{}, host_group{};
    std::array<char, 4097> key{};
    std::array<char, 512> note{};
    std::array<char, 256> password{};
    int port = 22, auth = 0, remember = 0;
    int connection_type = 0, serial_baud = 115200, serial_data_bits = 8;
    int serial_stop_bits = 1, serial_parity = 0, serial_flow = 0;
    std::array<char, 4097> serial_port{};
    bool save_to_workspace = false, show_password = false, has_saved_password = false;
    std::shared_ptr<KeyTask> key_task;
    int key_action = 0; // 0 picker/preview, 1 save, 2 connect
    std::string form_error;

    ~DeviceFormState() { clear_connection_secret(); }

    void clear_connection_secret();
    void discard_key_task();
    void start_key_task(bool picker, int action);
    int poll_key_task();
    void prepare(const store::Host& h);
    void prepare_connection(const store::Host& h, const app::WorkspaceModel& m);
    [[nodiscard]] store::Host form_host() const;
    bool valid_connection();
    bool valid();
};

struct TerminalViewState {
    bool terminal_focus = false;
    bool terminal_input_active = false;
    bool restore_terminal_focus = false;
    bool terminal_menu_open = false;
    bool block_terminal_input = false;
    std::uint64_t selection_session = 0;
    int selection_anchor = 0, selection_end = 0;
    bool selecting = false, selection_valid = false;
    unsigned terminal_mouse_buttons = 0;
    int last_cols = 0, last_rows = 0;
    std::uint64_t resized_session = 0;

    bool paste_pending = false;
    std::uint64_t paste_session = 0;
    std::weak_ptr<app::Terminal> paste_terminal;
    std::string paste_text, paste_error;

    ~TerminalViewState() { clear_paste(); }

    void clear_paste();
    void request_paste(const app::SessionView& s);
    void reset_for_retry(std::uint64_t session_id);
};

struct BrowserPaneState {
    std::array<char, 16385> path{};
    std::array<char, 256> filter{};
    std::string listed_path, anchor, transfer_feedback;
    std::set<std::string> selection;
    std::vector<int> rows;
    std::uint64_t revision{};
    bool show_hidden = true, rebuild = true, reset_scroll = false;
    int sort_column = 0;
    bool descending = false;
};

struct SessionFileBrowserState {
    BrowserPaneState panes[2];
    bool requested[2]{};
    bool show_queue = false;
    Spring queue_spring{0.0, {21.0, 0.68, 0.3, 1.2, 0.44}};
};

struct PendingConflict {
    std::uint64_t session_id{};
    bool upload = false;
    std::string source_path, target_dir, conflict_name;
    bool has_source_meta = false;
    std::uint64_t source_size{};
    std::int64_t source_mtime{};
    bool has_target_meta = false;
    std::uint64_t target_size{};
    std::int64_t target_mtime{};
    bool target_non_regular = false;
};

struct DraggedFile {
    std::uint64_t session{};
    bool remote = false;
    std::string name, dir;
};

struct FileBrowserState {
    std::unordered_map<std::uint64_t, SessionFileBrowserState> browsers;
    std::array<char, 4097> operation_target{};
    std::string operation_parent;
    app::FileOperationRequest operation;
    bool operation_pending = false;
    std::array<char, 16> permissions{};

    std::deque<PendingConflict> pending_conflicts;
    std::size_t conflict_batch_total = 0;
    bool conflict_pending = false;
    bool conflict_apply_all = false;
    std::array<char, 4097> conflict_save_as{};
    std::unordered_set<std::uint64_t> prompted_conflict_transfers;
    DraggedFile dragged_file;
};

struct DialogState {
    bool edit_pending = false;
    bool connect_pending = false;
    bool delete_pending = false;
    bool settings_pending = false;
    bool close_pending = false;
    std::uint64_t close_session = 0;
    std::string close_title;

    std::uint64_t trust_id = 0, trust_session = 0;
    std::uint64_t password_session = 0, password_id = 0;
    std::array<char, 256> auth_secret{};
    std::set<std::pair<std::uint64_t, std::uint64_t>> answered_prompts;

    ~DialogState() { clear_auth_secret(); }

    void clear_auth_secret();
};

struct MotionThemeState {
    Tween entrance{0}, selection{0}, hover{0}, modal{1};
    Tween theme_fade{1}, notice_fade{1};
    Theme theme{}, theme_from{}, theme_to{};
    bool theme_ready = false;
    bool first = true;
    bool hovered = false;
    HoverAnimator hover_anim;
    ToggleAnimator toggle_anim;
    LiquidPillAnimator pill_anim;
    SmoothScrollAnimator scroll_anim;
    LoadingIndicator loading;
    MotionClock::time_point now{};
    std::uint64_t frame_counter = 0;
    bool reduced_motion = false;
    std::string notice_text;

    PageTransition page;
    bool page_ready = false;
    std::uint64_t page_session = 0;
    std::uint64_t last_desired_session = 0;
    int last_desired_view = 0;
    int page_view = 0;
    float page_alpha = 1.f;
    float page_offset_x = 0.f;
    float page_offset_y = 0.f;

    void animate(Tween& t, double to, const app::WorkspaceModel& m, double seconds);
    void resolve_theme(const app::WorkspaceModel& m);
};

struct WorkspaceState {
    explicit WorkspaceState(std::string_view app_version) : version(app_version) {}

    const std::string version;
    NavigationState nav;
    DeviceFormState form;
    TerminalViewState term;
    FileBrowserState files;
    DialogState dialogs;
    MotionThemeState ui;
};

// Ephemeral per-frame context passed between workspace components during draw().
struct FrameContext {
    WorkspaceState& state;
    const app::WorkspaceModel& model;
    const app::WorkspaceCallbacks& cb;
    WorkspaceFonts fonts;

    float entry_raw = 1.f;
    float entry = 1.f;
    float entry_side = 1.f;
    float notice_alpha = 1.f;

    bool session_layout = false;
    bool narrow = false;
    bool devices_only = false;
    bool show_devices = true;

    float sidebar_width = 0.f;
    float central_width = 0.f;
    float height = 0.f;
    float footer_height = 0.f;

    std::uint64_t previous_click = 0;
    const app::SessionView* active = nullptr;
    const store::Host* chosen = nullptr;

    // Post-frame mutations dispatched after releasing model references.
    std::uint64_t retry_source = 0;
    std::uint64_t duplicate_source = 0;
    std::int64_t open_host_id = 0;

    bool double_clicked(std::uint64_t key);
    void duplicate_on_double_click(const app::SessionView& s, const char* area);
    void status_hit(const char* area, Point size);
};

} // namespace jianssh::ui
