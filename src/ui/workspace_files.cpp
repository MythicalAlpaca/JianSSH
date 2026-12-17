#include "workspace_files.hpp"
#include "jianssh/app/file_paths.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jianssh::ui {
namespace {

std::string file_size(std::uint64_t value) {
    if (value < 1024) return std::to_string(value) + " B";
    double size = static_cast<double>(value);
    const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"};
    int unit = 0;
    while (size >= 1024 && unit < 6) {
        size /= 1024;
        ++unit;
    }
    char text[48];
    std::snprintf(text, sizeof(text), "%.1f %s", size, units[unit]);
    return text;
}

std::string file_time(std::int64_t value) {
    if (!value) return "—";
    const auto t = static_cast<std::time_t>(value);
    char out[32];
    const auto* tm = std::localtime(&t);
    return tm && std::strftime(out, sizeof(out), "%Y-%m-%d %H:%M", tm) ? out : "—";
}

std::string fold_ascii(std::string text) {
    for (char& c : text) if (c >= 'A' && c <= 'Z') c += ('a' - 'A');
    return text;
}

std::string show_filename(std::string text) {
    for (char& c : text) if (static_cast<unsigned char>(c) < 32 || c == 127) c = '?';
    return text;
}

std::string file_leaf(const std::string& path, bool remote) {
    const auto pos = app::windows_file_path(remote) ? path.find_last_of("\\/") : path.rfind('/');
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

bool same_leaf_name(std::string_view a, std::string_view b, bool remote) {
    if (app::windows_file_path(remote)) return fold_ascii(std::string(a)) == fold_ascii(std::string(b));
    return a == b;
}

std::string truncate_utf8_bytes(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) return std::string(text);
    std::size_t n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0u) == 0x80u) --n;
    return std::string(text.substr(0, n));
}

const app::FilePane* find_pane(const app::WorkspaceModel& m, std::uint64_t session_id, bool remote) {
    for (const auto& p : m.file_panes) if (p.session_id == session_id && p.remote == remote) return &p;
    return nullptr;
}

const app::FileEntry* find_entry(const app::FilePane* pane, std::string_view name, bool remote) {
    if (!pane) return nullptr;
    for (const auto& e : pane->entries) if (same_leaf_name(e.name, name, remote)) return &e;
    return nullptr;
}

bool has_active_transfer(const app::WorkspaceModel& m, std::uint64_t session_id, bool upload, const std::string& dest) {
    return std::any_of(m.transfers.begin(), m.transfers.end(), [&](const auto& t) {
        return t.session_id == session_id && t.upload == upload && app::transfer_active(t.state) && t.destination == dest;
    });
}

bool has_unlisted_completed_transfer(const app::WorkspaceModel& m, const app::FilePane* target_pane,
                                     std::uint64_t session_id, bool target_remote,
                                     const std::string& target_dir, const std::string& dest) {
    if (target_pane && !target_pane->loading && target_pane->path == target_dir) return false;
    return std::any_of(m.transfers.begin(), m.transfers.end(), [&](const auto& t) {
        return t.session_id == session_id && t.upload == target_remote &&
               t.state == app::TransferState::Completed && t.destination == dest;
    });
}

bool is_candidate_name_taken(std::uint64_t session_id, bool target_remote, const std::string& target_dir,
                             std::string_view candidate_name, const app::WorkspaceModel& m,
                             const std::set<std::string>& extra_reserved) {
    for (const auto& r : extra_reserved) if (same_leaf_name(r, candidate_name, target_remote)) return true;
    const auto* target_pane = find_pane(m, session_id, target_remote);
    if (target_pane && !target_pane->path.empty() && target_pane->path == target_dir &&
        find_entry(target_pane, candidate_name, target_remote) != nullptr) {
        return true;
    }
    const std::string dest = app::file_child(target_dir, std::string(candidate_name), target_remote);
    if (has_active_transfer(m, session_id, target_remote, dest)) return true;
    if (has_unlisted_completed_transfer(m, target_pane, session_id, target_remote, target_dir, dest)) return true;
    return false;
}

std::string suggest_unique_name(std::uint64_t session_id, bool target_remote, const std::string& target_dir,
                                const std::string& original_name, const app::WorkspaceModel& m,
                                const std::set<std::string>& extra_reserved = {}) {
    std::string stem = original_name, ext;
    const std::string lower = fold_ascii(original_name);
    static constexpr const char* kCompoundExts[] = {".tar.gz", ".tar.xz", ".tar.bz2", ".tar.zst", ".tar.lz4"};
    bool split_done = false;
    for (const char* ce : kCompoundExts) {
        const std::size_t ce_len = std::strlen(ce);
        if (original_name.size() > ce_len && lower.compare(lower.size() - ce_len, ce_len, ce) == 0) {
            stem = original_name.substr(0, original_name.size() - ce_len);
            ext = original_name.substr(original_name.size() - ce_len);
            split_done = true;
            break;
        }
    }
    if (!split_done) {
        const auto dot = original_name.rfind('.');
        if (dot != std::string::npos && dot > 0 && dot + 1 < original_name.size()) {
            stem = original_name.substr(0, dot);
            ext = original_name.substr(dot);
        }
    }
    if (stem.size() >= 4 && stem.back() == ')') {
        const auto open = stem.rfind(" (");
        if (open != std::string::npos && open > 0 && open + 2 < stem.size() - 1) {
            bool digits = true;
            for (std::size_t i = open + 2; i + 1 < stem.size(); ++i)
                if (stem[i] < '0' || stem[i] > '9') { digits = false; break; }
            if (digits) stem.erase(open);
        }
    }
    const bool win = app::windows_file_path(target_remote);
    constexpr std::size_t kMaxLeafBytes = 255;
    for (unsigned idx = 1; idx <= 9999; ++idx) {
        const std::string suffix = " (" + std::to_string(idx) + ")" + ext;
        const std::size_t budget = suffix.size() < kMaxLeafBytes ? kMaxLeafBytes - suffix.size() : 0;
        std::string base = truncate_utf8_bytes(stem, budget);
        if (base.empty() && budget >= 1) base = "file";
        std::string candidate = base + suffix;
        if (app::valid_file_leaf(candidate, win) &&
            !same_leaf_name(candidate, original_name, target_remote) &&
            !is_candidate_name_taken(session_id, target_remote, target_dir, candidate, m, extra_reserved)) {
            return candidate;
        }
    }
    return stem + " (1)" + ext;
}

bool submit_transfer(const app::WorkspaceCallbacks& cb, std::uint64_t session_id, bool upload,
                     std::string source, std::string destination, bool overwrite) {
    if (cb.file_transfer_ex) return cb.file_transfer_ex(session_id, upload, std::move(source), std::move(destination), overwrite);
    if (!overwrite && cb.file_transfer) return cb.file_transfer(session_id, upload, std::move(source), std::move(destination));
    return false;
}

void refresh_conflict_meta(PendingConflict& c, const app::WorkspaceModel& m) {
    if (!c.has_source_meta) {
        const auto* sp = find_pane(m, c.session_id, !c.upload);
        const std::string src_dir = app::file_parent(c.source_path, !c.upload);
        if (sp && sp->path == src_dir) {
            if (const auto* se = find_entry(sp, file_leaf(c.source_path, !c.upload), !c.upload); se && se->regular) {
                c.has_source_meta = true;
                c.source_size = se->size;
                c.source_mtime = se->mtime;
            }
        }
    }
    const auto* dp = find_pane(m, c.session_id, c.upload);
    if (dp && dp->path == c.target_dir) {
        if (const auto* de = find_entry(dp, c.conflict_name, c.upload)) {
            c.target_non_regular = !de->regular;
            if (de->regular) {
                c.has_target_meta = true;
                c.target_size = de->size;
                c.target_mtime = de->mtime;
            }
        }
    }
}

void prepare_front_conflict(FileBrowserState& fs, const app::WorkspaceModel& m,
                            const std::set<std::string>& extra_reserved = {}) {
    if (fs.pending_conflicts.empty()) return;
    auto& front = fs.pending_conflicts.front();
    refresh_conflict_meta(front, m);
    copy_to_buf(fs.conflict_save_as,
                suggest_unique_name(front.session_id, front.upload, front.target_dir, front.conflict_name, m, extra_reserved));
}

void enqueue_conflict(FileBrowserState& fs, PendingConflict c, const app::WorkspaceModel& m) {
    const bool dup = std::any_of(fs.pending_conflicts.begin(), fs.pending_conflicts.end(), [&](const auto& item) {
        return item.session_id == c.session_id && item.upload == c.upload && item.source_path == c.source_path &&
               item.target_dir == c.target_dir && same_leaf_name(item.conflict_name, c.conflict_name, c.upload);
    });
    if (dup) return;
    const bool was_empty = fs.pending_conflicts.empty();
    refresh_conflict_meta(c, m);
    fs.pending_conflicts.push_back(std::move(c));
    if (was_empty) {
        fs.conflict_batch_total = 1;
        fs.conflict_apply_all = false;
        prepare_front_conflict(fs, m);
        fs.conflict_pending = true;
    } else {
        ++fs.conflict_batch_total;
        if (!widgets::IsPopupOpen("目标文件已存在")) fs.conflict_pending = true;
    }
}

PendingConflict conflict_from_task(const app::TransferTask& t, const app::WorkspaceModel& m) {
    PendingConflict c;
    c.session_id = t.session_id;
    c.upload = t.upload;
    c.source_path = t.source;
    c.target_dir = app::file_parent(t.destination, t.upload);
    c.conflict_name = file_leaf(t.destination, t.upload);
    c.target_non_regular = t.error.find("目录") != std::string::npos ||
                           t.error.find("不是普通文件") != std::string::npos ||
                           t.error.find("重解析点") != std::string::npos;
    refresh_conflict_meta(c, m);
    return c;
}

void set_session_transfer_feedback(FileBrowserState& fs, std::uint64_t session_id, bool upload, std::string message) {
    if (auto it = fs.browsers.find(session_id); it != fs.browsers.end())
        it->second.panes[upload ? 0 : 1].transfer_feedback = std::move(message);
}

void request_transfers(FileBrowserState& fs, std::uint64_t session_id, bool upload,
                       const std::string& source_dir, const std::string& target_dir,
                       const std::vector<std::string>& names, BrowserPaneState& b,
                       const app::WorkspaceModel& m, const app::WorkspaceCallbacks& cb) {
    if (names.empty()) return;
    const bool source_remote = !upload;
    const bool target_remote = upload;
    const auto* src_pane = find_pane(m, session_id, source_remote);
    const auto* dst_pane = find_pane(m, session_id, target_remote);
    const bool dst_listed = dst_pane && !dst_pane->loading && dst_pane->path == target_dir;
    int added = 0, conflicts = 0, rejected = 0;
    for (const auto& name : names) {
        const std::string src_path = app::file_child(source_dir, name, source_remote);
        const std::string dst_path = app::file_child(target_dir, name, target_remote);
        if (has_active_transfer(m, session_id, upload, dst_path)) {
            ++rejected;
            continue;
        }
        const app::FileEntry* dst_entry = dst_listed ? find_entry(dst_pane, name, target_remote) : nullptr;
        const bool exists = dst_entry != nullptr ||
                            has_unlisted_completed_transfer(m, dst_pane, session_id, target_remote, target_dir, dst_path);
        if (exists) {
            PendingConflict pc;
            pc.session_id = session_id;
            pc.upload = upload;
            pc.source_path = src_path;
            pc.target_dir = target_dir;
            pc.conflict_name = dst_entry ? dst_entry->name : name;
            if (src_pane && src_pane->path == source_dir) {
                if (const auto* se = find_entry(src_pane, name, source_remote); se && se->regular) {
                    pc.has_source_meta = true;
                    pc.source_size = se->size;
                    pc.source_mtime = se->mtime;
                }
            }
            if (dst_entry) {
                pc.target_non_regular = !dst_entry->regular;
                if (dst_entry->regular) {
                    pc.has_target_meta = true;
                    pc.target_size = dst_entry->size;
                    pc.target_mtime = dst_entry->mtime;
                }
            }
            enqueue_conflict(fs, std::move(pc), m);
            ++conflicts;
        } else if (submit_transfer(cb, session_id, upload, src_path, dst_path, false)) {
            ++added;
        } else {
            ++rejected;
        }
    }
    if (names.size() == 1) {
        if (conflicts) b.transfer_feedback = "目标已存在同名文件，请选择覆盖或另存为";
        else if (added) b.transfer_feedback = "已加入传输队列";
        else b.transfer_feedback = "未加入队列：可能已在队列中或队列已满";
    } else {
        b.transfer_feedback = "已入队 " + std::to_string(added) + " / " + std::to_string(names.size()) + " 个文件";
        if (conflicts) b.transfer_feedback += "（" + std::to_string(conflicts) + " 个同名待确认）";
        if (rejected) b.transfer_feedback += "（" + std::to_string(rejected) + " 个重复或已满）";
    }
}

void file_drop_target(FileBrowserState& fs, std::uint64_t session, bool target_remote,
                      const std::string& target_dir, BrowserPaneState& b,
                      const app::WorkspaceModel& m, const app::WorkspaceCallbacks& cb) {
    if (!widgets::BeginDragDropTarget()) return;
    const auto& drag = fs.dragged_file;
    if (drag.session == session && drag.remote != target_remote && (cb.file_transfer_ex || cb.file_transfer) &&
        app::valid_file_leaf(drag.name, app::windows_file_path(target_remote))) {
        if (const auto* payload = widgets::AcceptDragDropPayload("JIANSSH_FILE"); payload && payload->IsDelivery())
            request_transfers(fs, session, !drag.remote, drag.dir, target_dir, {drag.name}, b, m, cb);
    }
    widgets::EndDragDropTarget();
}

void begin_file_action(FileBrowserState& fs, std::uint64_t id, const app::FilePane& p,
                       app::FileOperation kind, const app::FileEntry* entry = nullptr) {
    fs.operation_parent = p.path;
    fs.operation = {id, p.remote, kind, entry ? app::file_child(p.path, entry->name, p.remote) : p.path, {}, 0, false};
    copy_to_buf(fs.operation_target, kind == app::FileOperation::Rename && entry ? entry->name : "");
    std::snprintf(fs.permissions.data(), fs.permissions.size(), "%04o", entry ? entry->permissions & 07777 : 0);
    fs.operation_pending = true;
}

void rebuild_file_rows(BrowserPaneState& b, const app::FilePane& p) {
    if (!b.rebuild) return;
    b.rebuild = false;
    b.rows.clear();
    const auto query = fold_ascii(b.filter.data());
    for (std::size_t i = 0; i < p.entries.size(); ++i) {
        const auto& name = p.entries[i].name;
        if (!b.show_hidden && !name.empty() && name.front() == '.') continue;
        if (query.empty() || fold_ascii(name).find(query) != std::string::npos) b.rows.push_back(static_cast<int>(i));
    }
    std::sort(b.rows.begin(), b.rows.end(), [&](int a, int c) {
        const auto& x = p.entries[a];
        const auto& y = p.entries[c];
        if (x.directory != y.directory) return x.directory;
        if (b.sort_column == 1 && x.size != y.size) return b.descending ? x.size > y.size : x.size < y.size;
        if (b.sort_column == 2 && x.mtime != y.mtime) return b.descending ? x.mtime > y.mtime : x.mtime < y.mtime;
        return b.sort_column == 0 && b.descending ? x.name > y.name : x.name < y.name;
    });
    if (!b.selection.empty()) {
        std::set<std::string> visible;
        for (int i : b.rows) if (b.selection.count(p.entries[i].name)) visible.insert(p.entries[i].name);
        b.selection.swap(visible);
    }
}

struct PathCrumb { std::string label, full_path; };

std::vector<PathCrumb> split_path_crumbs(const std::string& path, bool remote) {
    std::vector<PathCrumb> out;
    if (path.empty()) return out;
    const bool win = app::windows_file_path(remote);
    if (win) {
        std::size_t pos = 0;
        std::string acc;
        if (path.size() >= 2 && path[0] == '\\' && path[1] == '\\') {
            const auto s1 = path.find_first_of("\\/", 2);
            const auto s2 = s1 == std::string::npos ? std::string::npos : path.find_first_of("\\/", s1 + 1);
            acc = s2 == std::string::npos ? path : path.substr(0, s2);
            out.push_back({show_filename(acc), acc});
            pos = s2 == std::string::npos ? path.size() : s2 + 1;
        } else if (path.size() >= 2 && path[1] == ':') {
            acc = path.substr(0, 2);
            if (path.size() >= 3 && (path[2] == '\\' || path[2] == '/')) { acc += '\\'; pos = 3; }
            else pos = 2;
            out.push_back({acc, acc});
        }
        while (pos < path.size()) {
            while (pos < path.size() && (path[pos] == '\\' || path[pos] == '/')) ++pos;
            if (pos >= path.size()) break;
            const auto next = path.find_first_of("\\/", pos);
            const std::string seg = path.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
            if (!acc.empty() && acc.back() != '\\' && acc.back() != '/') acc += '\\';
            acc += seg;
            out.push_back({show_filename(seg), acc});
            if (next == std::string::npos) break;
            pos = next + 1;
        }
        return out;
    }
    std::size_t pos = 0;
    std::string acc;
    if (path.front() == '/') {
        out.push_back({"/", "/"});
        acc = "/";
        pos = 1;
    }
    while (pos < path.size()) {
        while (pos < path.size() && path[pos] == '/') ++pos;
        if (pos >= path.size()) break;
        const auto next = path.find('/', pos);
        const std::string seg = path.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        if (!acc.empty() && acc.back() != '/') acc += '/';
        acc += seg;
        out.push_back({show_filename(seg), acc});
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return out;
}

void draw_path_breadcrumbs(const Theme& theme, const std::string& raw_path, bool remote, bool can_nav,
                           std::optional<std::string>& navigation) {
    const float avail_w = std::max(40.f, widgets::GetContentRegionAvail().x);
    const float bar_h = layout.file_breadcrumb_height;
    const Point origin = widgets::GetCursorScreenPos();
    const Point end(origin.x + avail_w, origin.y + bar_h);
    auto* dl = widgets::GetWindowDrawList();
    draw_glass_well(dl, origin, end, bar_h * 0.5f, theme, 0.f, false);

    const float icon_sz = 14.f;
    draw_folder_icon(dl, Point(origin.x + 10.f, origin.y + (bar_h - icon_sz) * 0.5f), icon_sz, theme, false);
    const auto crumbs = split_path_crumbs(raw_path, remote);
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize();
    const float left_pad = 10.f + icon_sz + 7.f;
    const float right_pad = 10.f;
    const float inner_w = std::max(20.f, avail_w - left_pad - right_pad);
    const float sep_w = font ? font->measure(fs, 1000.f, 0.f, " › ").x : 12.f;
    const float ellip_w = font ? font->measure(fs, 1000.f, 0.f, "…").x + 6.f : 16.f;

    if (crumbs.empty() || !font) {
        widgets::SetCursorScreenPos(origin);
        widgets::Dummy(Point(avail_w, bar_h));
        return;
    }
    std::vector<float> widths(crumbs.size(), 0.f);
    float total_w = 0.f;
    for (std::size_t i = 0; i < crumbs.size(); ++i) {
        widths[i] = font->measure(fs, 1000.f, 0.f, crumbs[i].label.c_str()).x + 12.f;
        total_w += widths[i] + (i > 0 ? sep_w : 0.f);
    }
    std::size_t first_tail = 0;
    bool collapsed = false;
    if (total_w > inner_w && crumbs.size() > 2) {
        collapsed = true;
        float used = widths[0] + sep_w + ellip_w + sep_w + widths.back();
        first_tail = crumbs.size() - 1;
        while (first_tail > 1 && used + widths[first_tail - 1] + sep_w <= inner_w) {
            --first_tail;
            used += widths[first_tail] + sep_w;
        }
    }

    widgets::PushID("面包屑");
    dl->PushClipRect(Point(origin.x + left_pad - 2.f, origin.y), Point(end.x - right_pad + 2.f, end.y), true);
    float x = origin.x + left_pad;
    const float text_y = origin.y + (bar_h - fs) * 0.5f;
    auto emit_sep = [&] {
        dl->AddText(font, fs, Point(x, text_y), fade_color(theme.muted, 0.58f), " › ");
        x += sep_w;
    };
    auto emit_crumb = [&](std::size_t idx, bool last, float max_chip_w) {
        const auto& c = crumbs[idx];
        const std::string shown = elide(font, fs, c.label, std::max(14.f, max_chip_w - 12.f));
        const float chip_w = std::min(max_chip_w, font->measure(fs, 1000.f, 0.f, shown.c_str()).x + 12.f);
        const Point ca(x, origin.y + 3.f), cb(x + chip_w, end.y - 3.f);
        const float cr = (cb.y - ca.y) * 0.5f;
        widgets::PushID(static_cast<int>(idx));
        widgets::SetCursorScreenPos(ca);
        const bool clicked = widgets::InvisibleButton("##段", Point(std::max(1.f, chip_w), std::max(1.f, cb.y - ca.y)));
        const bool hovered_c = widgets::IsItemHovered();
        if (last) {
            dl->AddRectFilled(ca, cb, fade_color(theme.ink, theme.dark ? 0.09f : 0.06f), cr);
        } else if (hovered_c && can_nav) {
            dl->AddRectFilled(ca, cb, fade_color(theme.accent, theme.dark ? 0.24f : 0.14f), cr);
            draw_glass_rim(dl, ca, cb, cr, fade_color(theme.accent_hover, 0.52f), fade_color(theme.accent, 0.20f), 0.9f);
        }
        if (hovered_c) widgets::SetTooltip("%s", c.full_path.c_str());
        if (clicked && can_nav && !last) navigation = c.full_path;
        const Color col = last ? theme.ink : (hovered_c && can_nav ? theme.accent_text : theme.muted);
        dl->AddText(font, fs, Point(ca.x + 6.f, text_y), col, shown.c_str());
        widgets::PopID();
        x += chip_w;
    };
    if (collapsed) {
        emit_crumb(0, false, std::min(widths[0], inner_w * 0.28f));
        emit_sep();
        dl->AddText(font, fs, Point(x + 3.f, text_y), theme.muted, "…");
        x += ellip_w;
        for (std::size_t i = first_tail; i < crumbs.size(); ++i) {
            emit_sep();
            const bool last = i + 1 == crumbs.size();
            const float rem = std::max(24.f, end.x - right_pad - x);
            emit_crumb(i, last, last ? rem : std::min(widths[i], rem));
        }
    } else {
        for (std::size_t i = 0; i < crumbs.size(); ++i) {
            if (i > 0) emit_sep();
            const bool last = i + 1 == crumbs.size();
            const float rem = std::max(24.f, end.x - right_pad - x);
            emit_crumb(i, last, last ? rem : std::min(widths[i], rem));
        }
    }
    dl->PopClipRect();
    widgets::SetCursorScreenPos(origin);
    widgets::Dummy(Point(avail_w, bar_h));
    if (widgets::IsItemHovered()) widgets::SetTooltip("当前目录：%s", raw_path.c_str());
    widgets::PopID();
}

void draw_file_browser_pane(FrameContext& ctx, UiKit& kit, const app::SessionView& s, bool remote,
                            BrowserPaneState& b, const app::FilePane* pane, const app::FilePane* other,
                            float width, float height) {
    auto& state = ctx.state;
    auto& fs = state.files;
    auto& ui = state.ui;
    const auto& theme = ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    const bool allowed = !remote || s.connected;
    const bool busy = pane && pane->loading;
    const bool ready = pane && !pane->path.empty() && !busy && allowed;
    const bool can_transfer = ready && s.connected && (cb.file_transfer_ex || cb.file_transfer) &&
                              other && !other->path.empty() && !other->loading;
    if (pane && b.revision != pane->revision) {
        b.revision = pane->revision;
        b.rebuild = true;
        if (b.listed_path != pane->path) {
            b.selection.clear();
            b.anchor.clear();
            b.reset_scroll = true;
        }
        b.listed_path = pane->path;
        copy_to_buf(b.path, pane->path);
    }
    if (pane) rebuild_file_rows(b, *pane);
    std::optional<std::string> navigation;
    const std::string up = pane ? app::file_parent(pane->path, remote) : "";
    auto eligible = [&](const app::FileEntry& e) {
        return e.regular && app::valid_file_leaf(e.name, app::windows_file_path(!remote));
    };

    widgets::PushID(remote ? 1 : 0);
    const Point pane_origin = widgets::GetCursorScreenPos();
    draw_glass_panel(widgets::GetWindowDrawList(), pane_origin,
                     Point(pane_origin.x + width, pane_origin.y + height),
                     layout.child_rounding - 2.f, theme, ui.page_alpha, false,
                     remote ? tokens.elevation.remote_pane_tint : tokens.elevation.local_pane_tint, true);
    widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
    widgets::BeginChild("文件栏", Point(width, height), widgets::ChildFlags_AlwaysUseWindowPadding);

    // Row 1: Header badge + inline summary + nav icon buttons.
    {
        const float nav_sz = layout.icon_button_small;
        const float nav_group_w = nav_sz * 3.f + 10.f;
        const float row_right = widgets::GetWindowContentRegionMax().x;
        const float row_y = widgets::GetCursorPosY();
        const Point badge_pos = widgets::GetCursorScreenPos();
        draw_pane_badge_icon(widgets::GetWindowDrawList(), Point(badge_pos.x, badge_pos.y + 4.f), 18.f, remote, theme);
        widgets::Dummy(Point(22.f, nav_sz));
        widgets::SameLine(0, 4.f);
        const float text_dy = (nav_sz - widgets::GetFontSize()) * 0.5f;
        widgets::SetCursorPosY(row_y + text_dy);
        widgets::TextColored(tone(theme.accent_text), "%s", remote ? "远端 · SFTP" : "本地文件");
        const float after_title_x = widgets::GetItemRectMax().x - widgets::GetWindowPos().x;
        if (row_right - after_title_x > nav_group_w + 90.f) {
            widgets::SameLine(0, tokens.space.md);
            widgets::SetCursorPosY(row_y + text_dy);
            char summary[96];
            if (!allowed) std::snprintf(summary, sizeof(summary), "未连接");
            else if (busy) {
                const char* steps[] = {"读取中 .", "读取中 ..", "读取中 ..."};
                const int step = ui.loading.step(ui.now, ui.reduced_motion);
                std::snprintf(summary, sizeof(summary), "%s", step < 0 ? "读取中" : steps[step]);
            } else {
                std::snprintf(summary, sizeof(summary), "%zu 项 · 已选 %zu%s",
                              b.rows.size(), b.selection.size(), pane && pane->truncated ? " · 已截断" : "");
            }
            const float max_sum_w = std::max(20.f, row_right - nav_group_w - widgets::GetCursorPosX() - 10.f);
            widgets::TextColored(tone(theme.muted), "%s", elide(widgets::GetFont(), widgets::GetFontSize(), summary, max_sum_w).c_str());
        }
        const float cur_x = widgets::GetItemRectMax().x - widgets::GetWindowPos().x;
        widgets::SameLine(std::max(cur_x + 6.f, row_right - nav_group_w));
        widgets::SetCursorPosY(row_y);
        widgets::BeginDisabled(!allowed || busy || !cb.file_list);
        if (kit.icon_button(NavIcon::Home, "前往主目录", remote ? "远端主目录" : "本地主目录", nav_sz)) navigation = ".";
        widgets::SameLine(0, 5.f);
        widgets::SetCursorPosY(row_y);
        widgets::BeginDisabled(!ready || up == pane->path);
        if (kit.icon_button(NavIcon::Up, "返回上一级", remote ? "远端上一级" : "本地上一级", nav_sz)) navigation = up;
        widgets::EndDisabled();
        widgets::SameLine(0, 5.f);
        widgets::SetCursorPosY(row_y);
        if (kit.icon_button(NavIcon::Refresh, "刷新当前目录", remote ? "远端刷新" : "本地刷新", nav_sz))
            navigation = pane && !pane->path.empty() ? pane->path : std::string(b.path.data());
        widgets::EndDisabled();
    }

    // Row 2: Path input + Go pill.
    widgets::BeginDisabled(!allowed || busy || !cb.file_list);
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(12.f, 5.f));
    const float go_w = widgets::CalcTextSize("前往").x + 24.f;
    widgets::SetNextItemWidth(std::max(36.f, widgets::GetContentRegionAvail().x - go_w - 6.f));
    kit.begin_frame_widget(remote ? "远端路径" : "本地路径");
    if (widgets::InputTextWithHint("##路径", "输入目录路径", b.path.data(), b.path.size(), widgets::InputTextFlags_EnterReturnsTrue))
        navigation = b.path.data();
    kit.end_frame_widget(remote ? "远端路径" : "本地路径");
    widgets::SameLine(0, tokens.space.sm);
    if (kit.button("前往", Point(go_w, widgets::GetFrameHeight()), remote ? "远端前往" : "本地前往"))
        navigation = b.path.data();
    widgets::PopStyleVar();
    widgets::EndDisabled();

    // Row 3: Action buttons + filter + hidden toggle chip.
    int selected_files = 0;
    if (pane && !b.selection.empty())
        for (int i : b.rows) { const auto& e = pane->entries[i]; if (b.selection.count(e.name) && eligible(e)) ++selected_files; }
    const std::string send = std::string(remote ? "下载" : "上传") + (selected_files ? " (" + std::to_string(selected_files) + ")" : "");
    const float act_h = layout.chip_height;
    widgets::BeginDisabled(!can_transfer || !selected_files);
    if (kit.button((send + "###传输").c_str(), Point(0, act_h), remote ? "远端传输" : "本地传输", ButtonKind::Primary)) {
        std::vector<std::string> names;
        for (int i : b.rows) { const auto& e = pane->entries[i]; if (b.selection.count(e.name) && eligible(e)) names.push_back(e.name); }
        request_transfers(fs, s.id, !remote, pane->path, other->path, names, b, m, cb);
    }
    widgets::EndDisabled();
    widgets::SameLine(0, tokens.space.sm);
    widgets::BeginDisabled(!ready || !cb.file_operation);
    if (kit.button("新建目录", Point(0, act_h), remote ? "远端新建" : "本地新建"))
        begin_file_action(fs, s.id, *pane, app::FileOperation::Mkdir);
    widgets::EndDisabled();
    widgets::SameLine(0, tokens.space.sm);
    widgets::BeginDisabled(!ready || b.rows.empty());
    if (kit.button("全选", Point(0, act_h), remote ? "远端全选" : "本地全选"))
        for (int i : b.rows) b.selection.insert(pane->entries[i].name);
    widgets::EndDisabled();

    const float chip_w = widgets::CalcTextSize("隐藏项").x + 28.f;
    const float rem_after_btns = widgets::GetContentRegionAvail().x -
        (widgets::GetItemRectMax().x - widgets::GetWindowPos().x - widgets::GetStyle().WindowPadding.x);
    if (rem_after_btns >= chip_w + 106.f) widgets::SameLine(0, tokens.space.sm);
    const float filter_avail = widgets::GetContentRegionAvail().x;
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(11.f, 5.f));
    widgets::SetNextItemWidth(std::max(36.f, filter_avail - chip_w - 6.f));
    kit.begin_frame_widget(remote ? "远端筛选" : "本地筛选");
    if (widgets::InputTextWithHint("##筛选", "筛选…", b.filter.data(), b.filter.size())) {
        b.rebuild = true;
        b.reset_scroll = true;
    }
    kit.end_frame_widget(remote ? "远端筛选" : "本地筛选");
    widgets::PopStyleVar();
    widgets::SameLine(0, tokens.space.sm);
    if (kit.pill_chip("隐藏项", &b.show_hidden, remote ? "远端隐藏" : "本地隐藏", act_h)) {
        b.rebuild = true;
        b.reset_scroll = true;
    }

    if (!allowed) kit.label("等待 SSH 连接，远端文件暂不可用");
    else if (pane && !pane->error.empty()) {
        widgets::TextColored(tone(theme.danger), "%s",
                             elide(widgets::GetFont(), widgets::GetFontSize(), pane->error, widgets::GetContentRegionAvail().x).c_str());
        if (widgets::IsItemHovered())
            widgets::SetTooltip("未进入：%s\n当前目录：%s", pane->requested_path.c_str(), pane->path.c_str());
    }
    if (!b.transfer_feedback.empty()) {
        kit.label(elide(widgets::GetFont(), widgets::GetFontSize(), b.transfer_feedback, widgets::GetContentRegionAvail().x));
        if (widgets::IsItemHovered()) widgets::SetTooltip("%s", b.transfer_feedback.c_str());
    }
    if (pane && !pane->operation_message.empty()) {
        widgets::TextColored(tone(pane->operation_failed ? theme.danger : theme.success), "%s",
                             elide(widgets::GetFont(), widgets::GetFontSize(), pane->operation_message, widgets::GetContentRegionAvail().x).c_str());
        if (widgets::IsItemHovered()) widgets::SetTooltip("%s", pane->operation_message.c_str());
    }

    if (pane && !pane->path.empty()) {
        draw_path_breadcrumbs(theme, pane->path, remote, allowed && !busy && cb.file_list != nullptr, navigation);
        const bool wide = widgets::GetContentRegionAvail().x >= tokens.breakpoint.sftp_wide_table_width;
        const auto flags = widgets::TableFlags_ScrollY | widgets::TableFlags_SizingStretchProp |
                           widgets::TableFlags_Sortable | widgets::TableFlags_Resizable;
        widgets::PushStyleColor(widgets::Col_TableHeaderBg, tone(theme.table_header_bg));
        widgets::PushStyleColor(widgets::Col_TableBorderLight, tone(theme.table_border_light));
        widgets::PushStyleColor(widgets::Col_TableRowBgAlt, tone(theme.table_row_bg_alt));
        widgets::PushStyleVar(widgets::StyleVar_CellPadding, Point(7.f, 2.f));
        const float table_h = std::max(64.f, widgets::GetContentRegionAvail().y - 2.f);
        if (widgets::BeginTable(wide ? "文件表格" : "精简表格", wide ? 3 : 2, flags, Point(0, table_h))) {
            widgets::TableSetupColumn("名称", widgets::TableColumnFlags_WidthStretch | widgets::TableColumnFlags_DefaultSort, 1.f, 0);
            widgets::TableSetupColumn("大小", widgets::TableColumnFlags_WidthFixed, 74.f, 1);
            if (wide) widgets::TableSetupColumn("修改时间", widgets::TableColumnFlags_WidthFixed, 126.f, 2);
            widgets::TableSetupScrollFreeze(0, 1);
            widgets::TableHeadersRow();
            if (auto* spec = widgets::TableGetSortSpecs(); spec && spec->SpecsDirty && spec->SpecsCount) {
                b.sort_column = spec->Specs[0].ColumnIndex;
                b.descending = spec->Specs[0].SortDirection == widgets::SortDirection_Descending;
                spec->SpecsDirty = false;
                b.rebuild = true;
                rebuild_file_rows(b, *pane);
            }
            const std::uint64_t scroll_key = anim_key(remote ? "sftp_r" : "sftp_l", s.id);
            if (b.reset_scroll) {
                widgets::SetScrollY(0);
                ui.scroll_anim.reset(scroll_key);
                b.reset_scroll = false;
            }
            const auto smooth = ui.scroll_anim.update(
                scroll_key, widgets::GetScrollY(), widgets::GetScrollMaxY(),
                widgets::GetIO().MouseWheel, widgets::IsWindowHovered(widgets::HoveredFlags_ChildWindows),
                widgets::IsMouseDown(0), layout.file_row_height * 3.5f, ui.now, ui.reduced_motion);
            if (smooth.apply_scroll) widgets::SetScrollY(smooth.scroll_y);

            if (b.rows.empty()) {
                widgets::TableNextRow();
                widgets::TableNextColumn();
                kit.label(pane->entries.empty() ? "此目录为空" : "没有匹配的项目");
            }
            widgets::PushStyleColor(widgets::Col_Header, rgba(0, 0, 0, 0));
            widgets::PushStyleColor(widgets::Col_HeaderHovered, rgba(0, 0, 0, 0));
            widgets::PushStyleColor(widgets::Col_HeaderActive, rgba(0, 0, 0, 0));
            const float row_h = layout.file_row_height;
            const float icon_sz = layout.file_icon_size;
            const float font_sz = widgets::GetFontSize();
            const Font* row_font = widgets::GetFont();
            auto* dl = widgets::GetWindowDrawList();
            const bool dragging_other = ready && s.connected && widgets::GetDragDropPayload() != nullptr &&
                                        fs.dragged_file.session == s.id && fs.dragged_file.remote != remote;

            widgets::VisibleRows clipper;
            clipper.Begin(static_cast<int>(b.rows.size()), row_h + widgets::GetStyle().ItemSpacing.y);
            while (clipper.Step()) {
                for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                    const auto& e = pane->entries[b.rows[row]];
                    widgets::PushID(b.rows[row]);
                    widgets::TableNextRow(0, row_h);
                    widgets::TableNextColumn();
                    const bool chosen = b.selection.count(e.name) != 0;
                    const std::string clean_name = show_filename(e.name);
                    const std::uint64_t row_key = anim_key(remote ? "fr" : "fl", (s.id << 20) ^ static_cast<std::uint64_t>(b.rows[row]));
                    const float hover_f = ui.hover_anim.factor(row_key, ui.now, ui.reduced_motion);
                    const Point origin = widgets::GetCursorScreenPos();
                    const float col0_avail = widgets::GetContentRegionAvail().x;
                    if (widgets::Selectable("##文件", chosen,
                                            widgets::SelectableFlags_SpanAllColumns | widgets::SelectableFlags_AllowDoubleClick |
                                            (!ready ? widgets::SelectableFlags_Disabled : 0),
                                            Point(0, row_h))) {
                        if (e.directory && widgets::IsMouseDoubleClicked(0) && cb.file_list)
                            navigation = app::file_child(pane->path, e.name, remote);
                        const auto& io = widgets::GetIO();
                        if (io.KeyShift) {
                            const auto first = std::find_if(b.rows.begin(), b.rows.end(), [&](int i) { return pane->entries[i].name == b.anchor; });
                            const int start = first == b.rows.end() ? row : static_cast<int>(first - b.rows.begin());
                            if (!io.KeyCtrl && !io.KeySuper) b.selection.clear();
                            for (int i = std::min(start, row); i <= std::max(start, row); ++i) b.selection.insert(pane->entries[b.rows[i]].name);
                        } else {
                            if (!io.KeyCtrl && !io.KeySuper) b.selection.clear();
                            if ((io.KeyCtrl || io.KeySuper) && chosen) b.selection.erase(e.name);
                            else b.selection.insert(e.name);
                            b.anchor = e.name;
                        }
                    }
                    const bool row_hovered = widgets::IsItemHovered();
                    const Point row_a = widgets::GetItemRectMin();
                    const Point row_b = widgets::GetItemRectMax();
                    const bool drop_folder = dragging_other && e.directory && row_hovered;
                    const Point pill_a(row_a.x - 2.f, row_a.y + 1.f + smooth.rubber_offset * 0.35f);
                    const Point pill_b(row_b.x + 2.f, row_b.y - 1.f + smooth.rubber_offset * 0.35f);
                    const float row_r = tokens.radius.md;
                    if (drop_folder) {
                        draw_gradient_rounded_rect(dl, pill_a, pill_b, fade_color(theme.accent, 0.34f), fade_color(theme.accent, 0.18f), row_r);
                        draw_glass_rim(dl, pill_a, pill_b, row_r, fade_color(theme.accent_hover, 0.92f), fade_color(theme.accent, 0.55f), 1.25f);
                    } else if (chosen) {
                        draw_jelly_pill(dl, pill_a, pill_b, row_r, 0.f, 0.f, theme, true, 0.92f, 0.f);
                    } else if (hover_f > 0.01f) {
                        const float hover_fill = theme.dark ? tokens.elevation.hover_fill_dark : tokens.elevation.hover_fill_light;
                        dl->AddRectFilled(pill_a, pill_b, fade_color(theme.ink, hover_fill * hover_f), row_r);
                        draw_glass_rim(dl, pill_a, pill_b, row_r, fade_color(theme.glass_rim_top, 0.42f * hover_f),
                                       fade_color(theme.glass_rim_bottom, 0.24f * hover_f), 0.9f, 0, hover_f * 0.4f, 90.f);
                    }

                    const float y_off = smooth.rubber_offset * 0.35f;
                    const Point icon_pos(origin.x + 4.f, origin.y + y_off + (row_h - icon_sz) * 0.5f);
                    if (e.symlink) draw_symlink_icon(dl, icon_pos, icon_sz, e.directory, e.name, theme);
                    else if (e.directory) draw_folder_icon(dl, icon_pos, icon_sz, theme, drop_folder);
                    else if (e.regular) draw_file_icon(dl, icon_pos, icon_sz, e.name, theme);
                    else draw_other_file_icon(dl, icon_pos, icon_sz, theme);

                    const float text_x = origin.x + 4.f + icon_sz + layout.file_icon_gap;
                    const float text_w = std::max(10.f, col0_avail - (text_x - origin.x) - 2.f);
                    const std::string shown_name = elide(row_font, font_sz, clean_name, text_w);
                    const Color name_col = e.directory ? lerp_color(theme.ink, theme.accent_hover, theme.dark ? 0.16f : 0.08f)
                                                       : (e.symlink ? theme.info : theme.ink);
                    dl->AddText(Point(text_x, origin.y + y_off + (row_h - font_sz) * 0.5f), name_col, shown_name.c_str());

                    ui.hover_anim.observe(row_key, row_hovered, ui.now, ui.reduced_motion);
                    if (row_hovered) {
                        const char* kind_tip = e.symlink ? "符号链接" : (e.directory ? "文件夹" : (e.regular ? "文件" : "特殊项"));
                        widgets::SetTooltip("%s · %s\n%s · 权限 %04o", kind_tip, clean_name.c_str(), file_time(e.mtime).c_str(), e.permissions & 07777);
                    }
                    if (ready && s.connected && e.regular && widgets::BeginDragDropSource()) {
                        fs.dragged_file = {s.id, remote, e.name, pane->path};
                        widgets::SetDragDropPayload("JIANSSH_FILE", nullptr, 0);
                        widgets::TextUnformatted(clean_name.c_str());
                        widgets::EndDragDropSource();
                    }
                    if (ready && s.connected && widgets::GetDragDropPayload()) {
                        const auto target = e.directory ? app::file_child(pane->path, e.name, remote) : pane->path;
                        file_drop_target(fs, s.id, remote, target, b, m, cb);
                    }
                    if (ready && kit.begin_glass_context_menu()) {
                        if (e.directory && kit.glass_menu_item("打开目录", nullptr, cb.file_list != nullptr))
                            navigation = app::file_child(pane->path, e.name, remote);
                        if (kit.glass_menu_item(remote ? "下载此文件" : "上传此文件", nullptr, can_transfer && eligible(e)))
                            request_transfers(fs, s.id, !remote, pane->path, other->path, {e.name}, b, m, cb);
                        if (kit.glass_menu_item("复制完整路径"))
                            widgets::SetClipboardText(app::file_child(pane->path, e.name, remote).c_str());
                        if (kit.glass_menu_item("重命名", nullptr, cb.file_operation != nullptr))
                            begin_file_action(fs, s.id, *pane, app::FileOperation::Rename, &e);
                        if (kit.glass_menu_item("权限", nullptr, cb.file_operation && (e.regular || e.directory) && !app::windows_file_path(remote)))
                            begin_file_action(fs, s.id, *pane, app::FileOperation::Chmod, &e);
                        if (kit.glass_menu_item("删除", nullptr, cb.file_operation && !e.directory, true))
                            begin_file_action(fs, s.id, *pane, app::FileOperation::Delete, &e);
                        kit.end_glass_popup();
                    }
                    const float vpad = std::max(0.f, (row_h - font_sz) * 0.5f + y_off);
                    if (widgets::TableNextColumn()) {
                        widgets::SetCursorPosY(widgets::GetCursorPosY() + vpad);
                        kit.label(e.regular ? file_size(e.size) : "—");
                    }
                    if (wide && widgets::TableNextColumn()) {
                        widgets::SetCursorPosY(widgets::GetCursorPosY() + vpad);
                        kit.label(file_time(e.mtime));
                    }
                    widgets::PopID();
                }
            }
            widgets::PopStyleColor(3);
            widgets::EndTable();
            if (ready && s.connected) file_drop_target(fs, s.id, remote, pane->path, b, m, cb);
        }
        widgets::PopStyleVar();
        widgets::PopStyleColor(3);
    } else if (allowed && !busy) {
        kit.label("没有可显示的目录，请刷新或前往指定路径");
    }

    widgets::EndChild();
    widgets::PopStyleColor();
    widgets::PopID();
    if (navigation && allowed && cb.file_list) {
        b.transfer_feedback.clear();
        copy_to_buf(b.path, *navigation);
        cb.file_list(s.id, remote, std::move(*navigation));
    }
}

} // namespace

void watch_transfer_conflicts(WorkspaceState& state, const app::WorkspaceModel& m) {
    auto& fs = state.files;
    std::erase_if(fs.prompted_conflict_transfers, [&](std::uint64_t id) {
        return std::none_of(m.transfers.begin(), m.transfers.end(), [id](const auto& t) { return t.id == id; });
    });
    const bool had_front = !fs.pending_conflicts.empty();
    const std::string prev_src = had_front ? fs.pending_conflicts.front().source_path : std::string{};
    std::erase_if(fs.pending_conflicts, [&](const PendingConflict& c) {
        return std::none_of(m.sessions.begin(), m.sessions.end(), [&](const auto& s) {
            return s.id == c.session_id && s.connected;
        });
    });
    if (fs.pending_conflicts.empty()) {
        fs.conflict_batch_total = 0;
        fs.conflict_apply_all = false;
        fs.conflict_pending = false;
    } else if (had_front && fs.pending_conflicts.front().source_path != prev_src) {
        prepare_front_conflict(fs, m);
    }
    for (const auto& t : m.transfers) {
        if (t.state != app::TransferState::Failed || !t.conflict) continue;
        if (fs.prompted_conflict_transfers.contains(t.id)) continue;
        fs.prompted_conflict_transfers.insert(t.id);
        const bool session_ok = std::any_of(m.sessions.begin(), m.sessions.end(), [&](const auto& s) {
            return s.id == t.session_id && s.connected;
        });
        if (session_ok) enqueue_conflict(fs, conflict_from_task(t, m), m);
    }
}

void draw_files_view(FrameContext& ctx, UiKit& kit, const app::SessionView& s) {
    auto& fs = ctx.state.files;
    auto& ui = ctx.state.ui;
    const auto& theme = ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    auto& browser = fs.browsers[s.id];
    for (int i = 0; i < 2; ++i) {
        if (!browser.requested[i] && cb.file_list && (i == 0 || s.connected)) {
            browser.requested[i] = true;
            copy_to_buf(browser.panes[i].path, ".");
            cb.file_list(s.id, i == 1, ".");
        }
    }
    const app::FilePane* panes[2]{};
    for (const auto& p : m.file_panes) if (p.session_id == s.id) panes[p.remote ? 1 : 0] = &p;

    const auto avail = widgets::GetContentRegionAvail();
    const bool stacked = avail.x < tokens.breakpoint.sftp_stacked_width;
    const float target_queue_h = browser.show_queue
        ? std::clamp(avail.y * 0.24f, layout.file_queue_min_height, layout.file_queue_max_height)
        : 0.f;
    if (std::abs(browser.queue_spring.target() - target_queue_h) > 0.5)
        browser.queue_spring.retarget(target_queue_h, ui.now, ui.reduced_motion);
    const float queue_height = std::max(0.f, static_cast<float>(browser.queue_spring.update(ui.now, ui.reduced_motion)));
    const bool queue_visible = queue_height > 3.f;
    const float pane_space = avail.y - queue_height -
                             widgets::GetFrameHeightWithSpacing() * (avail.x >= tokens.breakpoint.sftp_inline_queue ? 1.f : 2.f) -
                             (queue_visible ? widgets::GetStyle().ItemSpacing.y : 0.f);
    const float height = std::max(layout.file_pane_min_height, stacked ? (pane_space - widgets::GetStyle().ItemSpacing.y) / 2.f : pane_space);
    const float width = stacked ? avail.x : (avail.x - layout.column_gap) / 2.f;

    const auto scope = std::to_string(s.id);
    widgets::PushID(scope.c_str());
    for (int i = 0; i < 2; ++i) {
        if (i && !stacked) widgets::SameLine(0, layout.column_gap);
        draw_file_browser_pane(ctx, kit, s, i == 1, browser.panes[i], panes[i], panes[1 - i], width, height);
    }

    int active = 0, done = 0;
    for (const auto& t : m.transfers) {
        if (t.session_id == s.id) {
            if (app::transfer_active(t.state)) ++active;
            else ++done;
        }
    }
    const std::string header = std::string(browser.show_queue ? "收起队列" : "展开队列") +
                               " · 未结束 " + std::to_string(active) + " / 已结束 " + std::to_string(done) + "###队列开关";
    if (kit.button(header.c_str(), Point(0, layout.button_height_small), "队列开关")) browser.show_queue = !browser.show_queue;
    if (avail.x >= tokens.breakpoint.sftp_inline_queue) widgets::SameLine();
    widgets::BeginDisabled(!done || !cb.file_clear_completed);
    const bool clear = kit.button("清除已结束", Point(0, layout.button_height_small), "清除队列");
    widgets::EndDisabled();

    if (queue_visible) {
        const float q_alpha = std::clamp(queue_height / std::max(40.f, target_queue_h > 1.f ? target_queue_h : layout.file_queue_min_height), 0.f, 1.f);
        const Point qp = widgets::GetCursorScreenPos();
        draw_glass_panel(widgets::GetWindowDrawList(), qp, Point(qp.x + avail.x, qp.y + queue_height),
                         layout.child_rounding - 3.f, theme, q_alpha * ui.page_alpha, false, tokens.elevation.local_pane_tint, true);
        widgets::PushStyleVar(widgets::StyleVar_Alpha, q_alpha * ui.page_alpha);
        widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
        widgets::BeginChild("传输队列", Point(0, queue_height), widgets::ChildFlags_AlwaysUseWindowPadding);
        if (!active && !done) {
            widgets::TextWrapped("拖拽普通文件到另一栏，或选择文件后点击上传 / 下载。Ctrl / Shift 可多选，右键打开文件菜单；遇到同名文件将询问覆盖或另存为。");
        }
        std::uint64_t cancel_id = 0, toggle_id = 0, resolve_id = 0;
        bool request_pause = false;
        auto task_row = [&](const app::TransferTask& t) {
            const bool finished = !app::transfer_active(t.state);
            widgets::PushID(static_cast<int>(t.id));
            using State = app::TransferState;
            const char* status = "";
            switch (t.state) {
                case State::Queued: status = "排队中"; break;
                case State::Running: status = "传输中"; break;
                case State::Pausing: status = "正在暂停"; break;
                case State::Paused: status = "已暂停"; break;
                case State::Resuming: status = "正在恢复"; break;
                case State::Completed: status = "已完成"; break;
                case State::Failed: status = t.conflict ? "同名冲突" : "失败"; break;
                case State::Cancelled: status = "已取消"; break;
            }
            if (t.cancel_requested && !finished) status = "正在取消";
            const Color tint = t.state == State::Failed ? (t.conflict ? theme.warning : theme.danger)
                               : (t.state == State::Paused ? theme.warning
                               : (t.state == State::Completed ? theme.success : theme.accent_text));
            const auto filename = file_leaf(t.source, !t.upload);
            const std::string title = std::string(t.upload ? "上传 · " : "下载 · ") + show_filename(filename);
            const bool has_bytes = t.total_bytes || t.state == State::Completed;
            const std::string bytes = has_bytes ? (file_size(t.completed_bytes) + " / " + file_size(t.total_bytes)) : "";
            const bool can_pause = !finished && cb.file_set_paused != nullptr;
            const bool can_cancel = !finished && cb.file_cancel != nullptr;
            const bool can_resolve = finished && t.state == State::Failed && t.conflict && s.connected && (cb.file_transfer_ex || cb.file_transfer);
            const bool resume = t.state == State::Paused || t.state == State::Resuming;
            const char* action = resume ? "恢复" : "暂停";
            const float gap = tokens.space.md;
            const float pause_w = can_pause ? widgets::CalcTextSize(action).x + 20.f : 0.f;
            const float cancel_w = can_cancel ? widgets::CalcTextSize("取消").x + 20.f : 0.f;
            const float resolve_w = can_resolve ? widgets::CalcTextSize("处理冲突").x + 20.f : 0.f;
            const float actions_w = can_resolve ? resolve_w : (pause_w + cancel_w + (can_pause && can_cancel ? gap : 0.f));
            const float bytes_w = has_bytes ? widgets::CalcTextSize(bytes.c_str()).x : 0.f;
            const float meta_w = actions_w + bytes_w + (actions_w && has_bytes ? gap : 0.f);
            const float row_w = widgets::GetContentRegionAvail().x;
            const float right = widgets::GetCursorPosX() + row_w;
            const bool inline_meta = row_w >= widgets::CalcTextSize(status).x + 2 * gap + 4 * widgets::GetFontSize() + meta_w;
            widgets::TextColored(tone(tint), "%s", status);
            widgets::SameLine(0, gap);
            widgets::TextUnformatted(elide(widgets::GetFont(), widgets::GetFontSize(), title,
                                           widgets::GetContentRegionAvail().x - (inline_meta ? meta_w + gap : 0.f)).c_str());
            if (widgets::IsItemHovered()) widgets::SetTooltip("源：%s\n目标：%s", t.source.c_str(), t.destination.c_str());
            if (inline_meta && meta_w) widgets::SameLine(right - meta_w);
            if (can_pause) {
                widgets::BeginDisabled(t.cancel_requested || t.state == State::Pausing || t.state == State::Resuming);
                const auto hover_id = "暂停任务" + std::to_string(t.id);
                if (kit.small_button(action, hover_id.c_str())) { toggle_id = t.id; request_pause = !resume; }
                widgets::EndDisabled();
                if (widgets::IsItemHovered())
                    widgets::SetTooltip("%s", resume ? "在当前连接内恢复传输" : "保留进度，仅在当前连接内可恢复");
            }
            if (can_cancel) {
                if (can_pause && row_w >= actions_w) widgets::SameLine(0, gap);
                widgets::BeginDisabled(t.cancel_requested);
                const auto hover_id = "取消任务" + std::to_string(t.id);
                if (kit.small_button("取消", hover_id.c_str())) cancel_id = t.id;
                widgets::EndDisabled();
            }
            if (can_resolve) {
                const auto hover_id = "处理冲突" + std::to_string(t.id);
                if (kit.small_button("处理冲突", hover_id.c_str())) resolve_id = t.id;
            }
            if (has_bytes) {
                if (actions_w && row_w >= meta_w) widgets::SameLine(0, gap);
                kit.label(bytes);
                const float ratio = t.total_bytes ? static_cast<float>(std::min(1.0, static_cast<double>(t.completed_bytes) / t.total_bytes)) : 1.f;
                kit.draw_glass_progress_bar(ratio, -1.f, layout.progress_bar_height, nullptr);
            }
            if (!t.error.empty()) widgets::TextWrapped("%s", t.error.c_str());
            widgets::Dummy(Point(0, 2.f));
            widgets::PopID();
        };
        for (const auto& t : m.transfers) if (t.session_id == s.id && app::transfer_active(t.state)) task_row(t);
        for (auto it = m.transfers.rbegin(); it != m.transfers.rend(); ++it)
            if (it->session_id == s.id && !app::transfer_active(it->state)) task_row(*it);
        widgets::EndChild();
        widgets::PopStyleColor();
        widgets::PopStyleVar();
        if (toggle_id) cb.file_set_paused(toggle_id, request_pause);
        if (cancel_id) cb.file_cancel(cancel_id);
        if (resolve_id) {
            for (const auto& t : m.transfers) {
                if (t.id == resolve_id) {
                    fs.prompted_conflict_transfers.insert(t.id);
                    enqueue_conflict(fs, conflict_from_task(t, m), m);
                    break;
                }
            }
        }
    }
    if (clear) cb.file_clear_completed(s.id);
    widgets::PopID();
}

void draw_file_dialogs(FrameContext& ctx, UiKit& kit) {
    auto& fs = ctx.state.files;
    const auto& theme = ctx.state.ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    if (fs.operation_pending) {
        fs.operation_pending = false;
        widgets::OpenPopup("确认文件操作");
        kit.begin_modal();
    } else if (fs.conflict_pending && !fs.pending_conflicts.empty() && !widgets::IsPopupOpen("确认文件操作")) {
        fs.conflict_pending = false;
        widgets::OpenPopup("目标文件已存在");
        kit.begin_modal();
    }

    const float mp = kit.modal_progress();
    const float a = std::clamp(mp, 0.f, 1.f);
    constexpr widgets::WindowFlags kConfirmFlags = widgets::WindowFlags_AlwaysAutoResize | widgets::WindowFlags_NoMove | widgets::WindowFlags_NoTitleBar;
    widgets::PushStyleVar(widgets::StyleVar_WindowRounding, layout.popup_rounding);
    widgets::PushStyleVar(widgets::StyleVar_WindowBorderSize, 0.f);
    widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize, 0.f);
    widgets::PushStyleVar(widgets::StyleVar_Alpha, a);
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.confirm_padding, layout.confirm_padding));

    const bool deleting = fs.operation.operation == app::FileOperation::Delete;
    const char* delete_file_note = "永久删除选中的文件或链接，不能撤销。";
    const std::string path_text = std::string(fs.operation.remote ? "远端：" : "本地：") + fs.operation.path;
    kit.constrain_confirmation(std::max(widgets::CalcTextSize(path_text.c_str()).x,
                                        deleting ? widgets::CalcTextSize(delete_file_note).x : 285.f),
                               layout.modal_width_operation, mp);
    if (widgets::BeginPopupModal("确认文件操作", nullptr, kConfirmFlags)) {
        kit.clamp_modal_to_viewport();
        if (kit.modal_sheet_header("确认文件操作")) widgets::CloseCurrentPopup();
        kit.begin_confirmation_body();
        static const char* action_labels[] = {"新建目录", "重命名", "删除文件", "修改权限"};
        widgets::TextColored(tone(deleting ? theme.danger : theme.accent), "%s",
                             action_labels[static_cast<int>(fs.operation.operation)]);
        kit.confirmation_note(path_text.c_str(), theme.muted);
        const bool target = fs.operation.operation == app::FileOperation::Mkdir || fs.operation.operation == app::FileOperation::Rename;
        if (target) {
            kit.required_label("新名称", true);
            kit.begin_frame_widget("新名称");
            widgets::SetNextItemWidth(-1);
            widgets::InputTextWithHint("##新名称", "输入单个文件或目录名称", fs.operation_target.data(), fs.operation_target.size());
            kit.end_frame_widget("新名称");
        }
        if (fs.operation.operation == app::FileOperation::Chmod) {
            kit.required_label("八进制权限", true);
            kit.begin_frame_widget("八进制权限");
            widgets::SetNextItemWidth(-1);
            widgets::InputTextWithHint("##八进制权限", "八进制权限，例如 0644", fs.permissions.data(), fs.permissions.size());
            kit.end_frame_widget("八进制权限");
        }
        if (deleting) kit.confirmation_note(delete_file_note, theme.warning);
        const bool available = std::any_of(m.sessions.begin(), m.sessions.end(), [&](const auto& s) {
            return s.id == fs.operation.session_id && (!fs.operation.remote || s.connected);
        });
        if (!available) kit.confirmation_note("原会话已关闭或连接已断开", theme.warning);
        const bool valid_target = !target || app::valid_file_leaf(fs.operation_target.data(), app::windows_file_path(fs.operation.remote));
        if (!valid_target && fs.operation_target[0]) kit.confirmation_note("名称无效：请输入当前目录下的单个名称", theme.warning);
        kit.end_modal_body();
        unsigned mode = 0;
        bool valid_mode = true;
        if (fs.operation.operation == app::FileOperation::Chmod) {
            valid_mode = fs.permissions[0] != 0;
            for (const char* p = fs.permissions.data(); *p; ++p) {
                if (*p < '0' || *p > '7') { valid_mode = false; break; }
                mode = mode * 8 + static_cast<unsigned>(*p - '0');
                if (mode > 07777) { valid_mode = false; break; }
            }
        }
        const float footer = kit.confirmation_buttons("确认执行", "取消");
        widgets::BeginDisabled(!available || !valid_target || !valid_mode || !cb.file_operation);
        if (kit.button("确认执行", Point(footer, layout.button_height), "确认执行",
                       fs.operation.operation == app::FileOperation::Delete ? ButtonKind::Danger : ButtonKind::Primary)) {
            fs.operation.permissions = fs.operation.operation == app::FileOperation::Mkdir ? 0755 : mode;
            if (target) fs.operation.target = app::file_child(fs.operation_parent, fs.operation_target.data(), fs.operation.remote);
            if (fs.operation.operation == app::FileOperation::Mkdir) fs.operation.path = fs.operation.target;
            cb.file_operation(fs.operation);
            widgets::CloseCurrentPopup();
        }
        widgets::EndDisabled();
        widgets::SameLine(0, layout.confirm_footer_gap);
        if (kit.button("取消", Point(footer, layout.button_height), "取消操作")) widgets::CloseCurrentPopup();
        widgets::EndPopup();
    }

    const float conflict_desired = fs.pending_conflicts.empty() ? 360.f : 430.f;
    kit.constrain_confirmation(conflict_desired, layout.modal_width_conflict, mp);
    if (widgets::BeginPopupModal("目标文件已存在", nullptr, kConfirmFlags)) {
        if (fs.pending_conflicts.empty()) {
            widgets::CloseCurrentPopup();
        } else {
            kit.clamp_modal_to_viewport();
            const bool cancel_header = kit.modal_sheet_header("目标文件已存在");
            auto& cur = fs.pending_conflicts.front();
            refresh_conflict_meta(cur, m);
            const bool session_ok = std::any_of(m.sessions.begin(), m.sessions.end(), [&](const auto& s) {
                return s.id == cur.session_id && s.connected;
            });
            const std::string full_target = app::file_child(cur.target_dir, cur.conflict_name, cur.upload);
            kit.begin_confirmation_body();
            if (fs.conflict_batch_total > 1 && fs.conflict_batch_total >= fs.pending_conflicts.size()) {
                const std::size_t idx = fs.conflict_batch_total - fs.pending_conflicts.size() + 1;
                widgets::TextColored(tone(theme.accent_text), "%s冲突 · 第 %zu / %zu 项",
                                     cur.upload ? "推送文件（上传）" : "获取文件（下载）", idx, fs.conflict_batch_total);
            } else {
                widgets::TextColored(tone(theme.accent_text), "%s时检测到同名目标",
                                     cur.upload ? "推送文件（上传）" : "获取文件（下载）");
            }
            const std::string target_line = std::string(cur.upload ? "远端目标：" : "本地目标：") + show_filename(full_target);
            kit.confirmation_note(target_line.c_str(), theme.muted);
            const std::string src_info = cur.has_source_meta ? (file_size(cur.source_size) + " · " + file_time(cur.source_mtime)) : "待传输普通文件";
            const std::string dst_info = cur.target_non_regular ? "同名目录或特殊文件（不可覆盖）"
                                                                : (cur.has_target_meta ? (file_size(cur.target_size) + " · " + file_time(cur.target_mtime)) : "已存在同名文件");
            widgets::TextWrapped("源文件：%s", src_info.c_str());
            widgets::TextWrapped("现有项：%s", dst_info.c_str());
            widgets::Spacing();
            kit.required_label("另存为文件名（保存在同一目标目录）", true);
            kit.begin_frame_widget("冲突另存名称");
            widgets::SetNextItemWidth(-1.f);
            const bool enter_save_as = widgets::InputTextWithHint("##冲突另存名称", "输入新的文件名称",
                                                                  fs.conflict_save_as.data(), fs.conflict_save_as.size(),
                                                                  widgets::InputTextFlags_EnterReturnsTrue);
            kit.end_frame_widget("冲突另存名称");
            const std::string save_as_name = fs.conflict_save_as.data();
            const bool leaf_ok = app::valid_file_leaf(save_as_name, app::windows_file_path(cur.upload));
            const bool same_as_conflict = leaf_ok && same_leaf_name(save_as_name, cur.conflict_name, cur.upload);
            const bool save_as_taken = leaf_ok && !same_as_conflict &&
                                       is_candidate_name_taken(cur.session_id, cur.upload, cur.target_dir, save_as_name, m, {});
            const bool can_save_as = session_ok && leaf_ok && !same_as_conflict && !save_as_taken && (cb.file_transfer_ex || cb.file_transfer);
            const bool overwrite_busy = has_active_transfer(m, cur.session_id, cur.upload, full_target);
            const bool can_overwrite = session_ok && !cur.target_non_regular && !overwrite_busy && cb.file_transfer_ex != nullptr;
            if (!session_ok) kit.confirmation_note("原会话已关闭或连接已断开。", theme.warning);
            else if (cur.target_non_regular) kit.confirmation_note("目标是目录或非常规文件，不支持覆盖，请使用「另存为」。", theme.warning);
            else if (!leaf_ok && !save_as_name.empty()) kit.confirmation_note("另存名称无效：请输入单个合法文件名（不含路径分隔符）。", theme.warning);
            else if (same_as_conflict) kit.confirmation_note("另存名称与原冲突文件名相同；如需替换现有文件请点击「覆盖」。", theme.warning);
            else if (save_as_taken) kit.confirmation_note("该名称在目标目录或传输队列中已存在，请换用其他名称。", theme.warning);
            else kit.confirmation_note("覆盖将通过临时文件校验后原子替换目标；另存为将保留现有文件。", theme.muted);
            if (fs.pending_conflicts.size() > 1) {
                kit.checkbox("对本次其余冲突文件执行相同操作（另存时自动编号）", &fs.conflict_apply_all, "冲突批量应用");
            }
            kit.end_modal_body();
            const char* skip_label = fs.pending_conflicts.size() > 1 ? "跳过" : "取消";
            const float btn_w = kit.confirmation_buttons_3("另存为", "覆盖", skip_label);
            widgets::BeginDisabled(!can_save_as);
            const bool do_save_as = kit.button("另存为", Point(btn_w, layout.button_height), "冲突另存为", ButtonKind::Primary) ||
                                    (enter_save_as && can_save_as);
            widgets::EndDisabled();
            widgets::SameLine(0, layout.confirm_footer_gap);
            widgets::BeginDisabled(!can_overwrite);
            const bool do_overwrite = kit.button("覆盖", Point(btn_w, layout.button_height), "冲突覆盖", ButtonKind::Danger);
            widgets::EndDisabled();
            widgets::SameLine(0, layout.confirm_footer_gap);
            const bool do_skip = kit.button(skip_label, Point(btn_w, layout.button_height), "冲突跳过");
            const bool abort_all = cancel_header || widgets::IsKeyPressed(widgets::Key_Escape, false);
            if (abort_all) {
                set_session_transfer_feedback(fs, cur.session_id, cur.upload, "已取消同名冲突处理");
                fs.pending_conflicts.clear();
                fs.conflict_batch_total = 0;
                fs.conflict_apply_all = false;
                widgets::CloseCurrentPopup();
            } else if (do_save_as) {
                const std::uint64_t sid = cur.session_id;
                const bool up = cur.upload;
                std::set<std::string> reserved{save_as_name};
                int queued = submit_transfer(cb, cur.session_id, cur.upload, cur.source_path,
                                             app::file_child(cur.target_dir, save_as_name, cur.upload), false) ? 1 : 0;
                fs.pending_conflicts.pop_front();
                if (fs.conflict_apply_all) {
                    while (!fs.pending_conflicts.empty()) {
                        auto next = std::move(fs.pending_conflicts.front());
                        fs.pending_conflicts.pop_front();
                        const std::string auto_name = suggest_unique_name(next.session_id, next.upload, next.target_dir, next.conflict_name, m, reserved);
                        reserved.insert(auto_name);
                        if (submit_transfer(cb, next.session_id, next.upload, next.source_path,
                                            app::file_child(next.target_dir, auto_name, next.upload), false))
                            ++queued;
                    }
                }
                set_session_transfer_feedback(fs, sid, up, queued > 1
                    ? ("已另存 " + std::to_string(queued) + " 个文件并加入队列")
                    : (queued ? "已另存为「" + show_filename(save_as_name) + "」并加入队列" : "未加入队列：可能队列已满"));
                if (fs.pending_conflicts.empty()) {
                    fs.conflict_batch_total = 0;
                    fs.conflict_apply_all = false;
                    widgets::CloseCurrentPopup();
                } else {
                    prepare_front_conflict(fs, m, reserved);
                }
            } else if (do_overwrite) {
                const std::uint64_t sid = cur.session_id;
                const bool up = cur.upload;
                const std::string cname = cur.conflict_name;
                int queued = submit_transfer(cb, cur.session_id, cur.upload, cur.source_path, full_target, true) ? 1 : 0;
                fs.pending_conflicts.pop_front();
                if (fs.conflict_apply_all) {
                    std::deque<PendingConflict> kept;
                    while (!fs.pending_conflicts.empty()) {
                        auto next = std::move(fs.pending_conflicts.front());
                        fs.pending_conflicts.pop_front();
                        const std::string next_dest = app::file_child(next.target_dir, next.conflict_name, next.upload);
                        if (next.target_non_regular || has_active_transfer(m, next.session_id, next.upload, next_dest)) {
                            kept.push_back(std::move(next));
                        } else if (submit_transfer(cb, next.session_id, next.upload, next.source_path, next_dest, true)) {
                            ++queued;
                        }
                    }
                    fs.pending_conflicts = std::move(kept);
                }
                set_session_transfer_feedback(fs, sid, up, queued > 1
                    ? ("已确认覆盖 " + std::to_string(queued) + " 个文件并加入队列")
                    : (queued ? "已确认覆盖「" + show_filename(cname) + "」并加入队列" : "未加入队列：可能队列已满"));
                if (fs.pending_conflicts.empty()) {
                    fs.conflict_batch_total = 0;
                    fs.conflict_apply_all = false;
                    widgets::CloseCurrentPopup();
                } else {
                    fs.conflict_apply_all = false;
                    prepare_front_conflict(fs, m);
                }
            } else if (do_skip) {
                const std::uint64_t sid = cur.session_id;
                const bool up = cur.upload;
                fs.pending_conflicts.pop_front();
                if (fs.conflict_apply_all) fs.pending_conflicts.clear();
                set_session_transfer_feedback(fs, sid, up, "已跳过同名冲突文件");
                if (fs.pending_conflicts.empty()) {
                    fs.conflict_batch_total = 0;
                    fs.conflict_apply_all = false;
                    widgets::CloseCurrentPopup();
                } else {
                    prepare_front_conflict(fs, m);
                }
            }
        }
        widgets::EndPopup();
    }
    widgets::PopStyleVar(5);
}

} // namespace jianssh::ui
