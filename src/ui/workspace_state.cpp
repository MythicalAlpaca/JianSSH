#include "workspace_state.hpp"
#include "jianssh/app/private_key_file.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

namespace jianssh::ui {
namespace {
std::atomic<bool> key_worker_busy{false};
} // namespace

void DeviceFormState::clear_connection_secret() {
    wipe_bytes(password.data(), password.size());
    show_password = false;
}

void DeviceFormState::discard_key_task() {
    key_task.reset();
    key_action = 0;
}

void DeviceFormState::start_key_task(bool picker, int action) {
    discard_key_task();
    if (key_worker_busy.exchange(true)) {
        form_error = "上一次文件选择或校验尚未结束，请稍后重试。";
        return;
    }
    auto task = std::make_shared<KeyTask>();
    key_task = task;
    key_action = action;
    std::string existing = key.data();
    try {
        std::thread([task, picker, existing] {
            KeyFilePickerResult result;
            try {
                result = picker ? choose_key_file() : KeyFilePickerResult{existing, {}};
                if (!result.path.empty() && result.error.empty()) {
                    if (result.path.size() >= 4097) {
                        result.path.clear();
                        result.error = "私钥路径过长，无法保存。";
                    } else {
                        result.error = app::validate_private_key_file(result.path);
                    }
                }
            } catch (...) {
                result.error = "文件选择或校验失败。";
            }
            {
                std::lock_guard<std::mutex> lock(task->mutex);
                task->result = std::move(result);
                task->done = true;
            }
            key_worker_busy.store(false);
        }).detach();
    } catch (...) {
        key_worker_busy.store(false);
        discard_key_task();
        form_error = "无法启动文件选择或校验线程。";
    }
}

int DeviceFormState::poll_key_task() {
    if (!key_task) return 0;
    KeyFilePickerResult result;
    {
        std::lock_guard<std::mutex> lock(key_task->mutex);
        if (!key_task->done) return 0;
        result = std::move(key_task->result);
    }
    const int action = key_action;
    discard_key_task();
    if (!result.error.empty()) {
        form_error = result.error;
        return 0;
    }
    if (result.path.empty()) return 0;
    copy_to_buf(key, result.path);
    form_error.clear();
    return action;
}

void DeviceFormState::prepare(const store::Host& h) {
    discard_key_task();
    draft = h;
    copy_to_buf(name, h.name);
    copy_to_buf(host, h.hostname);
    copy_to_buf(user, h.username);
    connection_type = h.connection_type == "serial" ? 1 : 0;
    serial_port.fill(0);
    const bool serial_path_too_long = h.serial_port.size() >= serial_port.size();
    if (!serial_path_too_long) copy_to_buf(serial_port, h.serial_port);
    serial_baud = static_cast<int>(h.serial_baud);
    serial_data_bits = static_cast<int>(h.serial_data_bits);
    serial_stop_bits = static_cast<int>(h.serial_stop_bits);
    serial_parity = h.serial_parity == "even" ? 1 : (h.serial_parity == "odd" ? 2 : 0);
    serial_flow = h.serial_flow == "software" ? 1 : (h.serial_flow == "hardware" ? 2 : 0);
    copy_to_buf(host_group, h.group);
    key.fill(0);
    if (h.key_path.size() < key.size()) copy_to_buf(key, h.key_path);
    copy_to_buf(note, h.note);
    port = h.port;
    auth = h.auth == "keyboard-interactive" ? -1
           : (h.auth == "agent" ? 2 : (h.auth == "publickey" ? 1 : 0));
    clear_connection_secret();
    form_error.clear();
    if (serial_path_too_long) form_error = "已保存的串口设备路径过长，请重新填写。";
    if (connection_type == 0 && auth == 1 && key[0]) start_key_task(false, 0);
}

void DeviceFormState::prepare_connection(const store::Host& h, const app::WorkspaceModel& m) {
    prepare(h);
    remember = 0;
    save_to_workspace = false;
    has_saved_password = false;
    for (const auto& s : m.connection_settings) {
        if (h.id && s.host_id == h.id) {
            remember = static_cast<int>(s.policy);
            has_saved_password = s.has_saved_password;
            break;
        }
    }
}

store::Host DeviceFormState::form_host() const {
    auto h = draft;
    h.name = name.data();
    h.hostname = host.data();
    h.username = user.data();
    h.group = host_group.data();
    h.key_path = key.data();
    h.note = note.data();
    h.port = port;
    h.auth = auth == 2 ? "agent" : (auth == 1 ? "publickey" : "password");
    h.connection_type = connection_type == 1 ? "serial" : "ssh";
    h.serial_port = serial_port.data();
    h.serial_baud = static_cast<unsigned>(serial_baud);
    h.serial_data_bits = static_cast<unsigned>(serial_data_bits);
    h.serial_stop_bits = static_cast<unsigned>(serial_stop_bits);
    h.serial_parity = serial_parity == 1 ? "even" : (serial_parity == 2 ? "odd" : "none");
    h.serial_flow = serial_flow == 1 ? "software" : (serial_flow == 2 ? "hardware" : "none");
    if (h.name.empty()) h.name = connection_type == 1 ? h.serial_port : h.hostname;
    return h;
}

bool DeviceFormState::valid_connection() {
    if (!draft.id && auth < 2 && remember != 0 && !save_to_workspace) {
        form_error = "记忆连接口令需要勾选保存到工作空间设备。";
        return false;
    }
    return true;
}

bool DeviceFormState::valid() {
    if (connection_type == 1) {
        if (!serial_port[0] || serial_baud <= 0 || serial_baud > 4000000) {
            form_error = "请填写串口设备，波特率须在 1–4000000 之间。";
            return false;
        }
        if (serial_data_bits == 5 && serial_stop_bits == 2) {
            form_error = "不支持 5 数据位与 2 停止位的组合。";
            return false;
        }
        return true;
    }
    if (auth < 0) {
        form_error = "原交互式认证已不支持，请重新选择认证方式。";
        return false;
    }
    if (!host[0] || !user[0]) {
        form_error = "请填写服务器地址和用户名。";
        return false;
    }
    if (port < 1 || port > 65535) {
        form_error = "端口必须在 1–65535 之间。";
        return false;
    }
    if (auth == 1 && !key[0]) {
        form_error = "请选择私钥文件（或已保存的路径过长）。";
        return false;
    }
    return true;
}

void TerminalViewState::clear_paste() {
    if (!paste_text.empty()) wipe_bytes(paste_text.data(), paste_text.size());
    paste_text.clear();
    paste_error.clear();
    paste_terminal.reset();
    paste_session = 0;
}

void TerminalViewState::request_paste(const app::SessionView& s) {
    clear_paste();
    paste_session = s.id;
    paste_terminal = s.terminal;
    const char* text = widgets::GetClipboardText();
    constexpr std::size_t limit = 64 * 1024;
    std::size_t n = 0;
    if (text) while (n <= limit && text[n]) ++n;
    if (!n) {
        paste_error = "剪贴板为空，没有发送任何内容。";
    } else if (n > limit) {
        paste_error = "剪贴板超过 64 千字节安全上限，已拒绝粘贴。请分段并检查内容。";
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            if ((c < 32 && c != '\n' && c != '\r' && c != '\t') || c == 127) {
                paste_error = "内容包含不允许的控制字符（例如转义字符），已拒绝粘贴。";
                break;
            }
            if (c >= 128) {
                const unsigned count = c >= 0xF0 && c <= 0xF4 ? 4
                                       : (c >= 0xE0 && c <= 0xEF ? 3
                                       : (c >= 0xC2 && c <= 0xDF ? 2 : 0));
                bool valid = count && i + count <= n;
                for (unsigned j = 1; valid && j < count; ++j)
                    valid = (static_cast<unsigned char>(text[i + j]) & 0xC0u) == 0x80u;
                if (valid && count >= 3) {
                    const auto second = static_cast<unsigned char>(text[i + 1]);
                    valid = !(c == 0xE0 && second < 0xA0) &&
                            !(c == 0xED && second >= 0xA0) &&
                            !(c == 0xF0 && second < 0x90) &&
                            !(c == 0xF4 && second >= 0x90);
                }
                if (!valid) {
                    paste_error = "剪贴板不是有效 UTF-8 文本，已拒绝粘贴。";
                    break;
                }
                if (c == 0xC2 && static_cast<unsigned char>(text[i + 1]) <= 0x9F) {
                    paste_error = "内容包含高位控制字符，已拒绝粘贴。";
                    break;
                }
                i += count - 1;
            }
        }
        if (paste_error.empty()) paste_text.assign(text, n);
    }
    paste_pending = true;
}

void TerminalViewState::reset_for_retry(std::uint64_t session_id) {
    if (paste_session == session_id) {
        clear_paste();
        paste_pending = false;
    }
    resized_session = 0;
    selection_session = 0;
    terminal_mouse_buttons = 0;
    terminal_focus = false;
    restore_terminal_focus = false;
}

void DialogState::clear_auth_secret() {
    wipe_bytes(auth_secret.data(), auth_secret.size());
}

void MotionThemeState::animate(Tween& t, double to, const app::WorkspaceModel& m, double seconds) {
    t.retarget(to, now, std::chrono::duration<double>(seconds), Easing::Smoothstep, m.settings.reduced_motion);
}

void MotionThemeState::resolve_theme(const app::WorkspaceModel& m) {
    const Theme target = theme_for(m.settings.theme, system_theme());
    if (!theme_ready) {
        theme = target;
        theme_from = target;
        theme_to = target;
        theme_ready = true;
        theme_fade.start(1, 1, now, std::chrono::duration<double>(0), Easing::Smoothstep, reduced_motion);
        return;
    }
    if (target != theme_to) {
        theme_from = theme;
        theme_to = target;
        theme_fade.start(0, 1, now, std::chrono::duration<double>(motion.theme), Easing::EaseInOutQuint, reduced_motion);
    }
    const double t = theme_fade.update(now, reduced_motion);
    theme = lerp_theme(theme_from, theme_to, static_cast<float>(t));
}

bool FrameContext::double_clicked(std::uint64_t key) {
    if (!widgets::IsItemClicked(widgets::MouseButton_Left)) return false;
    state.nav.first_connect_click = key;
    return key == previous_click && widgets::IsMouseDoubleClicked(widgets::MouseButton_Left);
}

void FrameContext::duplicate_on_double_click(const app::SessionView& s, const char* area) {
    if (!s.connected || !widgets::IsItemHovered()) return;
    if (s.type == app::SessionType::Serial) {
        widgets::SetTooltip("串口由当前会话独占，不能建立独立连接。");
        return;
    }
    if (!cb.duplicate) return;
    if (double_clicked(anim_key(area, s.id))) duplicate_source = s.id;
    if (widgets::IsItemHovered(widgets::HoveredFlags_DelayShort))
        widgets::SetTooltip("双击为此 SSH 会话建立独立连接");
}

void FrameContext::status_hit(const char* area, Point size) {
    widgets::InvisibleButton(area, size);
    if (active) duplicate_on_double_click(*active, area);
}

} // namespace jianssh::ui
