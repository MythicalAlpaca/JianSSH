#include "workspace_dialogs.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace jianssh::ui {
namespace {

constexpr widgets::WindowFlags kSheetFlags =
    widgets::WindowFlags_AlwaysAutoResize | widgets::WindowFlags_NoMove | widgets::WindowFlags_NoTitleBar;

// Aligned two-column form row: vertically centers the label + red '*' marker
// against the input frame height and places the right-side widget cleanly on
// the same baseline without drifting.
void field_row(UiKit& kit, const Theme& theme, const char* text, bool required = false, bool text_value_row = false) {
    const float avail = widgets::GetContentRegionAvail().x;
    const float label_column = std::clamp(avail * 0.30f, 96.f, 134.f);
    const Font* font = widgets::GetFont();
    const float fs = widgets::GetFontSize();
    const float text_w = font ? font->measure(fs, 1000.f, 0.f, text).x : widgets::CalcTextSize(text).x;
    const float star_w = required ? (font ? font->measure(fs, 1000.f, 0.f, " *").x : widgets::CalcTextSize(" *").x) : 0.f;

    if (text_w + star_w + widgets::GetStyle().ItemSpacing.x < label_column) {
        const Point row_start = widgets::GetCursorScreenPos();
        const float frame_h = text_value_row ? std::max(fs, widgets::GetTextLineHeight()) : widgets::GetFrameHeight();
        const float text_y = row_start.y + std::max(0.f, (frame_h - fs) * 0.5f);
        auto* dl = widgets::GetWindowDrawList();
        if (font) {
            dl->AddText(font, fs, Point(row_start.x, text_y), theme.muted, text);
            if (required) dl->AddText(font, fs, Point(row_start.x + text_w, text_y), theme.danger, " *");
        }
        widgets::SetCursorScreenPos(Point(row_start.x + label_column, row_start.y));
    } else {
        kit.required_label(text, required);
    }
}

void draw_host_fields(DeviceFormState& f, UiKit& kit, const Theme& theme, bool connecting) {
    field_row(kit, theme, "设备名称", false);
    kit.begin_frame_widget("设备名称");
    widgets::SetNextItemWidth(-1);
    widgets::InputTextWithHint("##设备名称", "选填，默认使用服务器地址", f.name.data(), f.name.size());
    kit.end_frame_widget("设备名称");

    field_row(kit, theme, "服务器地址", true);
    kit.begin_frame_widget("服务器地址");
    widgets::SetNextItemWidth(-1);
    widgets::InputTextWithHint("##服务器地址", "IP 地址或主机名", f.host.data(), f.host.size());
    kit.end_frame_widget("服务器地址");

    field_row(kit, theme, "SSH 端口", true);
    kit.begin_frame_widget("SSH 端口");
    widgets::SetNextItemWidth(std::min(layout.input_port_width, widgets::GetContentRegionAvail().x));
    widgets::InputInt("##SSH 端口", &f.port, 0, 0);
    kit.end_frame_widget("SSH 端口");

    field_row(kit, theme, "用户名", true);
    kit.begin_frame_widget("用户名");
    widgets::SetNextItemWidth(-1);
    widgets::InputTextWithHint("##用户名", "登录用户名，如 root", f.user.data(), f.user.size());
    kit.end_frame_widget("用户名");

    field_row(kit, theme, "认证方式", true);
    kit.begin_frame_widget("认证方式");
    widgets::SetNextItemWidth(-1);
    if (widgets::Combo("##认证方式", &f.auth, "密码\0私钥\0SSH 代理\0")) {
        f.discard_key_task();
        f.clear_connection_secret();
        f.form_error.clear();
        if (f.auth == 1 && f.key[0]) f.start_key_task(false, 0);
    }
    kit.end_frame_widget("认证方式");

    if (f.draft.auth == "keyboard-interactive")
        widgets::TextWrapped("原交互式认证已停用，请先编辑设备并保存新的认证方式，再连接。");

    if (f.auth == 1) {
        field_row(kit, theme, "私钥路径", true, true);
        widgets::TextWrapped("%s", f.key[0] ? f.key.data() : "尚未选择文件");
        widgets::BeginDisabled(static_cast<bool>(f.key_task));
        if (kit.button("选择私钥文件", Point(0, layout.button_height_small), "选择私钥文件")) f.start_key_task(true, 0);
        widgets::EndDisabled();
        if (f.key_task) widgets::TextUnformatted("正在选择或校验私钥文件…");
    }

    if (connecting && !f.draft.id) {
        kit.checkbox("保存到工作空间设备", &f.save_to_workspace, "保存到工作空间设备");
        widgets::TextWrapped("记忆口令需保存设备；否则仅连接。");
    }

    if (connecting && f.auth >= 0 && f.auth < 2) {
        field_row(kit, theme, "连接口令", false);
        kit.begin_frame_widget("连接口令");
        widgets::SetNextItemWidth(-1);
        const char* pwd_hint = (f.draft.id && f.has_saved_password)
            ? "留空使用已保存口令，输入则替换"
            : "选填，留空将在连接时按需输入";
        widgets::InputTextWithHint("##连接口令", pwd_hint, f.password.data(), f.password.size(),
                                   widgets::InputTextFlags_NoUndoRedo |
                                   (f.show_password ? widgets::InputTextFlags_None : widgets::InputTextFlags_Password));
        kit.end_frame_widget("连接口令");
        kit.checkbox("显示口令明文", &f.show_password, "显示口令明文");
        if (f.draft.id && f.has_saved_password)
            widgets::TextWrapped("此设备已有保存口令：选择记忆策略后，留空使用保存口令，输入新口令替换；保存口令不会回填显示。");
        field_row(kit, theme, "记忆策略", false);
        kit.begin_frame_widget("记忆策略");
        widgets::SetNextItemWidth(-1);
        if (widgets::Combo("##此设备记忆策略", &f.remember, "从不记忆\0仅本次运行\0加密储存连接口令\0")) f.form_error.clear();
        kit.end_frame_widget("记忆策略");
        widgets::TextWrapped("口令不写入设备资料；仅本次运行在退出时清除。隐藏仅为掩码，并非加密。");
        if (!f.draft.id && !f.save_to_workspace && f.remember != 0)
            widgets::TextColored(tone(theme.warning), "请勾选保存到工作空间设备，或改为从不记忆。");
    }

    if (!connecting) {
        field_row(kit, theme, "分组", false);
        kit.begin_frame_widget("分组");
        widgets::SetNextItemWidth(-1);
        widgets::InputTextWithHint("##分组", "选填，例如 生产集群", f.host_group.data(), f.host_group.size());
        kit.end_frame_widget("分组");

        field_row(kit, theme, "备注", false);
        kit.begin_frame_widget("备注");
        widgets::SetNextItemWidth(-1);
        widgets::InputTextMultiline("##备注", f.note.data(), f.note.size(), Point(-1, layout.note_field_height));
        kit.end_frame_widget("备注");
        kit.label("设备记录不包含密码；连接时再输入。");
    }
    if (!f.form_error.empty()) widgets::TextColored(tone(theme.danger), "%s", f.form_error.c_str());
}

void draw_serial_fields(DeviceFormState& f, UiKit& kit, const Theme& theme,
                        const app::WorkspaceModel& m, const app::WorkspaceCallbacks& cb, bool connecting) {
    if (!connecting) {
        field_row(kit, theme, "设备名称", false);
        kit.begin_frame_widget("串口设备名称");
        widgets::SetNextItemWidth(-1);
        widgets::InputTextWithHint("##设备名称", "选填，默认使用串口路径", f.name.data(), f.name.size());
        kit.end_frame_widget("串口设备名称");
    }
    field_row(kit, theme, "串口设备", true);
    kit.begin_frame_widget("串口设备");
    widgets::SetNextItemWidth(-1);
    widgets::InputTextWithHint("##串口路径", "例如 COM3 或 /dev/ttyUSB0", f.serial_port.data(), f.serial_port.size());
    kit.end_frame_widget("串口设备");

    field_row(kit, theme, "可用设备", false);
    kit.begin_frame_widget("可用设备");
    widgets::SetNextItemWidth(-1);
    const char* serial_preview = m.serial_ports.empty() ? "选择设备（暂无可用项）" : "选择检测到的串口设备";
    if (widgets::BeginCombo("##可用设备", serial_preview)) {
        if (m.serial_ports.empty()) {
            widgets::Selectable("暂未检测到可用串口", false, widgets::SelectableFlags_Disabled, Point(0, 30.f));
        } else {
            for (const auto& device : m.serial_ports) {
                widgets::PushID(device.c_str());
                const bool is_selected = std::string_view(f.serial_port.data()) == device;
                if (widgets::Selectable(device.c_str(), is_selected, 0, Point(0, 30.f))) {
                    if (device.size() >= f.serial_port.size()) {
                        f.serial_port.fill(0);
                        f.form_error = "串口设备路径过长，请手动填写。";
                    } else {
                        copy_to_buf(f.serial_port, device);
                        f.form_error.clear();
                    }
                    widgets::CloseCurrentPopup();
                }
                widgets::PopID();
            }
        }
        widgets::EndCombo();
    }
    kit.end_frame_widget("可用设备");

    widgets::BeginDisabled(m.serial_ports_loading || !cb.serial_refresh);
    if (kit.button("刷新设备列表", Point(0, layout.button_height_small), "刷新串口")) cb.serial_refresh();
    widgets::EndDisabled();
    if (m.serial_ports_loading) kit.label("正在枚举设备…");
    if (!m.serial_ports_error.empty()) kit.serial_error("##串口枚举错误", m.serial_ports_error);

    const int columns = widgets::GetContentRegionAvail().x >= tokens.breakpoint.serial_two_col_width ? 2 : 1;
    if (widgets::BeginTable("##串口参数", columns, widgets::TableFlags_SizingStretchSame)) {
        widgets::TableNextColumn();
        kit.required_label("波特率", true);
        kit.begin_frame_widget("波特率");
        widgets::SetNextItemWidth(-1);
        widgets::InputInt("##波特率", &f.serial_baud, 0, 0);
        kit.end_frame_widget("波特率");

        widgets::TableNextColumn();
        kit.label("数据位");
        int data_index = f.serial_data_bits - 5;
        kit.begin_frame_widget("数据位");
        widgets::SetNextItemWidth(-1);
        if (widgets::Combo("##数据位", &data_index, "5\0 6\0 7\0 8\0")) f.serial_data_bits = data_index + 5;
        kit.end_frame_widget("数据位");

        widgets::TableNextColumn();
        kit.label("停止位");
        int stop_index = f.serial_stop_bits - 1;
        kit.begin_frame_widget("停止位");
        widgets::SetNextItemWidth(-1);
        if (widgets::Combo("##停止位", &stop_index, "1\0 2\0")) f.serial_stop_bits = stop_index + 1;
        kit.end_frame_widget("停止位");

        widgets::TableNextColumn();
        kit.label("校验");
        kit.begin_frame_widget("校验");
        widgets::SetNextItemWidth(-1);
        widgets::Combo("##校验", &f.serial_parity, "无\0偶校验\0奇校验\0");
        kit.end_frame_widget("校验");

        widgets::TableNextColumn();
        kit.label("流控");
        kit.begin_frame_widget("流控");
        widgets::SetNextItemWidth(-1);
        widgets::Combo("##流控", &f.serial_flow, "无\0软件 XON/XOFF\0硬件 RTS/CTS\0");
        kit.end_frame_widget("流控");

        widgets::EndTable();
    }
    widgets::PushStyleColor(widgets::Col_Text, tone(theme.warning));
    widgets::TextWrapped("打开串口可能改变 DTR/RTS 并复位连接设备。");
    widgets::PopStyleColor();
    if (!connecting) {
        field_row(kit, theme, "分组", false);
        kit.begin_frame_widget("串口分组");
        widgets::SetNextItemWidth(-1);
        widgets::InputTextWithHint("##分组", "选填，例如 嵌入式", f.host_group.data(), f.host_group.size());
        kit.end_frame_widget("串口分组");

        field_row(kit, theme, "备注", false);
        kit.begin_frame_widget("串口备注");
        widgets::SetNextItemWidth(-1);
        widgets::InputTextMultiline("##备注", f.note.data(), f.note.size(), Point(-1, layout.note_field_height));
        kit.end_frame_widget("串口备注");
    }
    widgets::TextWrapped("设备不支持的串口配置组合将由后台报告。");
    if (!f.form_error.empty()) kit.serial_error("##串口表单错误", f.form_error);
}

void draw_device_modal(FrameContext& ctx, UiKit& kit, float mp, int key_ready) {
    auto& f = ctx.state.form;
    const auto& theme = ctx.state.ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    kit.constrain_modal(layout.modal_width_device);
    kit.apply_modal_offset(mp);
    if (!widgets::BeginPopupModal("设备资料", nullptr, kSheetFlags)) return;

    kit.clamp_modal_to_viewport();
    if (kit.modal_sheet_header("设备资料")) {
        f.discard_key_task();
        widgets::CloseCurrentPopup();
    }
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(12.f, 7.f));
    widgets::PushStyleVar(widgets::StyleVar_ItemSpacing, Point(10.f, 7.f));
    kit.begin_modal_body(kit.modal_body_height(410));
    kit.required_legend();
    widgets::BeginDisabled(static_cast<bool>(f.key_task) || key_ready != 0);
    field_row(kit, theme, "连接方式", true);
    kit.begin_frame_widget("设备连接方式");
    widgets::SetNextItemWidth(-1);
    if (widgets::Combo("##设备连接方式", &f.connection_type, "SSH\0串口\0")) {
        f.discard_key_task();
        f.clear_connection_secret();
        f.form_error.clear();
        if (f.connection_type == 0 && f.auth == 1 && f.key[0]) f.start_key_task(false, 0);
    }
    kit.end_frame_widget("设备连接方式");
    if (f.connection_type == 0) draw_host_fields(f, kit, theme, false);
    else draw_serial_fields(f, kit, theme, m, cb, false);
    widgets::EndDisabled();
    kit.end_modal_body();
    widgets::PopStyleVar(2);

    const float footer = kit.footer_pair_width(136);
    const bool save_clicked = kit.button("保存设备", Point(footer, layout.button_height), "保存设备", ButtonKind::Primary);
    if ((save_clicked || key_ready == 1) && f.valid() && cb.save_host && !f.key_task) {
        if (f.connection_type == 0 && f.auth == 1 && key_ready != 1) f.start_key_task(false, 1);
        else { cb.save_host(f.form_host()); widgets::CloseCurrentPopup(); }
    }
    widgets::SameLine();
    if (kit.button("取消", Point(footer, layout.button_height), "取消设备")) {
        f.discard_key_task();
        widgets::CloseCurrentPopup();
    }
    widgets::EndPopup();
}

void draw_connect_modal(FrameContext& ctx, UiKit& kit, float mp, int key_ready) {
    auto& f = ctx.state.form;
    const auto& theme = ctx.state.ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    kit.constrain_modal(layout.modal_width_device);
    kit.apply_modal_offset(mp);
    if (!widgets::BeginPopupModal("连接到服务器", nullptr, kSheetFlags)) return;

    kit.clamp_modal_to_viewport();
    if (kit.modal_sheet_header("连接到服务器")) {
        f.discard_key_task();
        f.clear_connection_secret();
        widgets::CloseCurrentPopup();
    }
    widgets::PushStyleVar(widgets::StyleVar_FramePadding, Point(12.f, 7.f));
    widgets::PushStyleVar(widgets::StyleVar_ItemSpacing, Point(10.f, 7.f));
    kit.begin_modal_body(kit.modal_body_height(520));
    kit.required_legend();
    widgets::BeginDisabled(static_cast<bool>(f.key_task) || key_ready != 0);
    field_row(kit, theme, "连接方式", true);
    kit.begin_frame_widget("连接方式");
    widgets::SetNextItemWidth(-1);
    if (widgets::Combo("##连接方式", &f.connection_type, "SSH\0串口\0")) {
        f.discard_key_task();
        f.clear_connection_secret();
        f.form_error.clear();
        if (f.connection_type == 0 && f.auth == 1 && f.key[0]) f.start_key_task(false, 0);
    }
    kit.end_frame_widget("连接方式");
    if (f.connection_type == 0) draw_host_fields(f, kit, theme, true);
    else draw_serial_fields(f, kit, theme, m, cb, true);
    widgets::EndDisabled();
    kit.end_modal_body();
    widgets::PopStyleVar(2);

    const float footer = kit.footer_pair_width(154);
    const bool connect_clicked = kit.button(f.connection_type == 0 ? "发起安全连接" : "连接串口",
                                            Point(footer, layout.button_height), "发起安全连接", ButtonKind::Primary);
    if (connect_clicked && f.connection_type == 1) {
        if (!f.valid()) {}
        else if (!cb.serial_connect) f.form_error = "串口连接功能尚不可用。";
        else {
            net::SerialOptions options;
            options.port = f.serial_port.data();
            options.baud = static_cast<unsigned>(f.serial_baud);
            options.data_bits = static_cast<unsigned>(f.serial_data_bits);
            options.stop_bits = static_cast<unsigned>(f.serial_stop_bits);
            options.parity = static_cast<net::SerialParity>(f.serial_parity);
            options.flow = static_cast<net::SerialFlow>(f.serial_flow);
            cb.serial_connect(std::move(options));
            widgets::CloseCurrentPopup();
        }
    }
    if (f.connection_type == 0 && (connect_clicked || key_ready == 2) && f.valid() && f.valid_connection() &&
        (cb.connect_saved || cb.connect) && !f.key_task) {
        if (f.auth == 1 && key_ready != 2) {
            f.start_key_task(false, 2);
        } else {
            auto h = f.form_host();
            std::string secret(f.password.data());
            f.clear_connection_secret();
            const auto method = static_cast<app::AuthMethod>(f.auth);
            if (cb.connect_saved) {
                app::ConnectRequest r;
                r.host = h;
                r.password = std::move(secret);
                r.key_path = f.key.data();
                r.method = method;
                r.save_to_workspace = !h.id && f.save_to_workspace;
                r.policy = f.auth < 2 ? static_cast<app::RememberPolicy>(f.remember) : app::RememberPolicy::Never;
                r.save_password = f.auth < 2 && f.remember != 0 && !r.password.empty();
                r.use_saved_password = f.auth < 2 && h.id && f.has_saved_password && f.remember != 0 && r.password.empty();
                cb.connect_saved(std::move(r));
            } else {
                cb.connect(h, std::move(secret), f.key.data(), method);
            }
            widgets::CloseCurrentPopup();
        }
    }
    widgets::SameLine();
    if (kit.button("取消", Point(footer, layout.button_height), "取消连接")) {
        f.discard_key_task();
        f.clear_connection_secret();
        widgets::CloseCurrentPopup();
    }
    widgets::EndPopup();
}

void draw_close_and_delete_modals(FrameContext& ctx, UiKit& kit, float mp) {
    auto& d = ctx.state.dialogs;
    const auto& f = ctx.state.form;
    const auto& theme = ctx.state.ui.theme;
    const auto& cb = ctx.cb;

    const std::string close_text = "确定关闭「" + d.close_title + "」的会话？";
    const char* close_note = "关闭后连接和正在进行的传输将被取消。";
    kit.constrain_confirmation(std::max(widgets::CalcTextSize(close_text.c_str()).x, widgets::CalcTextSize(close_note).x),
                               layout.modal_width_confirm, mp);
    if (widgets::BeginPopupModal("关闭会话？", nullptr, kSheetFlags)) {
        kit.clamp_modal_to_viewport();
        if (kit.modal_sheet_header("关闭会话？")) { d.close_session = 0; widgets::CloseCurrentPopup(); }
        kit.begin_confirmation_body();
        widgets::TextWrapped("%s", close_text.c_str());
        kit.confirmation_note(close_note, theme.muted);
        kit.end_modal_body();
        const float footer = kit.confirmation_buttons("确认关闭", "取消");
        if (kit.button("确认关闭", Point(footer, layout.button_height), "确认关闭会话", ButtonKind::Danger)) {
            if (cb.disconnect) cb.disconnect(d.close_session);
            d.close_session = 0;
            widgets::CloseCurrentPopup();
        }
        widgets::SameLine(0, layout.confirm_footer_gap);
        if (kit.button("取消", Point(footer, layout.button_height), "取消关闭会话")) {
            d.close_session = 0;
            widgets::CloseCurrentPopup();
        }
        widgets::EndPopup();
    }

    const std::string delete_text = "从设备库删除「" + f.draft.name + "」？";
    const char* delete_note = "此操作不可撤销；不会自动关闭已有会话。";
    kit.constrain_confirmation(std::max(widgets::CalcTextSize(delete_text.c_str()).x, widgets::CalcTextSize(delete_note).x),
                               layout.modal_width_confirm, mp);
    if (widgets::BeginPopupModal("删除设备？", nullptr, kSheetFlags)) {
        kit.clamp_modal_to_viewport();
        if (kit.modal_sheet_header("删除设备？")) widgets::CloseCurrentPopup();
        kit.begin_confirmation_body();
        widgets::TextWrapped("%s", delete_text.c_str());
        kit.confirmation_note(delete_note, theme.muted);
        kit.end_modal_body();
        const float footer = kit.confirmation_buttons("确认删除", "保留设备");
        if (kit.button("确认删除", Point(footer, layout.button_height), "确认删除", ButtonKind::Danger) && cb.delete_host) {
            cb.delete_host(f.draft.id);
            widgets::CloseCurrentPopup();
        }
        widgets::SameLine(0, layout.confirm_footer_gap);
        if (kit.button("保留设备", Point(footer, layout.button_height), "保留设备")) widgets::CloseCurrentPopup();
        widgets::EndPopup();
    }
}

void draw_settings_modal(FrameContext& ctx, UiKit& kit, float mp) {
    const auto& theme = ctx.state.ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    kit.constrain_modal(layout.modal_width_settings);
    kit.apply_modal_offset(mp);
    if (!widgets::BeginPopupModal("偏好设置", nullptr, kSheetFlags)) return;

    kit.clamp_modal_to_viewport();
    if (kit.modal_sheet_header("偏好设置")) widgets::CloseCurrentPopup();
    kit.begin_modal_body(kit.modal_body_height(290));
    if (!ctx.state.version.empty()) widgets::TextColored(tone(theme.muted), "JianSSH %s", ctx.state.version.c_str());
    auto s = m.settings;
    bool changed = false;
    kit.section_header("交互");
    changed = kit.toggle("减少动态效果", &s.reduced_motion, "减少动态效果") || changed;
    kit.hairline_divider(tokens.space.md, tokens.space.md);
    kit.section_header("外观");
    static const char* theme_labels[] = {"跟随系统", "深色", "浅色"};
    const int theme_choice = kit.segmented("主题选择", theme_labels, 3, static_cast<int>(s.theme));
    if (theme_choice >= 0) {
        s.theme = static_cast<app::ThemeMode>(theme_choice);
        changed = true;
    }
    if (changed && cb.setting) cb.setting(s);
    {
        const std::string effective = std::string("当前外观：") + theme_mode_label(s.theme) +
            (s.theme == app::ThemeMode::System ? (theme.dark ? "（系统 · 深色）" : "（系统 · 浅色）") : "");
        kit.label(effective);
    }
    kit.label("采用 Apple Liquid Glass 高通透光学折射质感、双角菲涅尔高光与液态果冻动画。");
    kit.end_modal_body();
    if (kit.button("完成", Point(108, layout.button_height), "完成设置", ButtonKind::Primary)) widgets::CloseCurrentPopup();
    widgets::EndPopup();
}

void draw_paste_auth_trust_modals(FrameContext& ctx, UiKit& kit, float mp) {
    auto& term = ctx.state.term;
    auto& d = ctx.state.dialogs;
    const auto& theme = ctx.state.ui.theme;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    kit.constrain_confirmation(term.paste_error.empty() ? 420.f : widgets::CalcTextSize(term.paste_error.c_str()).x,
                               layout.modal_width_paste, mp);
    if (widgets::BeginPopupModal("确认粘贴到远端", nullptr, kSheetFlags)) {
        kit.clamp_modal_to_viewport();
        if (kit.modal_sheet_header("确认粘贴到远端")) {
            term.clear_paste();
            term.restore_terminal_focus = true;
            widgets::CloseCurrentPopup();
        }
        auto target = term.paste_terminal.lock();
        const app::SessionView* target_session = nullptr;
        for (const auto& s : m.sessions) if (s.id == term.paste_session && s.connected && s.terminal == target) target_session = &s;
        kit.begin_confirmation_body();
        if (!term.paste_error.empty()) {
            widgets::TextWrapped("%s", term.paste_error.c_str());
        } else {
            widgets::TextWrapped("目标：%s", target_session ? target_session->title.c_str() : "原会话已断开或关闭");
            const auto lines = 1 + std::count(term.paste_text.begin(), term.paste_text.end(), '\n');
            widgets::Text("%zu 字节 / %zu 行 · 上限 64 千字节", term.paste_text.size(), static_cast<std::size_t>(lines));
            kit.confirmation_note("换行可能立即执行命令。请检查来源及全部内容。", theme.warning);
            const float preview_width = widgets::GetContentRegionAvail().x;
            const float preview_cap = std::max(54.f, std::min(layout.paste_preview_height, widgets::GetMainViewport()->WorkSize.y * 0.30f));
            const float preview_height = std::clamp(static_cast<float>(lines) * widgets::GetTextLineHeight() + 18.f + widgets::GetStyle().ScrollbarSize,
                                                    48.f, preview_cap);
            const Point pp = widgets::GetCursorScreenPos();
            draw_glass_well(widgets::GetWindowDrawList(), pp, Point(pp.x + preview_width, pp.y + preview_height), tokens.radius.lg, theme);
            widgets::PushStyleColor(widgets::Col_ChildBg, rgba(0, 0, 0, 0));
            widgets::BeginChild("粘贴预览", Point(preview_width, preview_height),
                                widgets::ChildFlags_AlwaysUseWindowPadding, widgets::WindowFlags_HorizontalScrollbar);
            widgets::TextUnformatted(term.paste_text.data(), term.paste_text.data() + term.paste_text.size());
            widgets::EndChild();
            widgets::PopStyleColor();
            widgets::TextWrapped("仅预览，不会自动发送；确认后向原目标提交一次。");
        }
        kit.end_modal_body();
        const bool show_send = term.paste_error.empty();
        const float footer = show_send ? kit.confirmation_buttons("确认，发送一次", "取消，不发送")
                                       : kit.confirmation_buttons("关闭");
        if (show_send) {
            widgets::BeginDisabled(!target_session || !target);
            if (kit.button("确认，发送一次", Point(footer, layout.button_height), "确认发送", ButtonKind::Danger)) {
                auto payload = std::move(term.paste_text);
                term.clear_paste();
                try { target->write_utf8(payload); }
                catch (const std::exception& e) { term.paste_error = e.what(); }
                wipe_bytes(payload.data(), payload.size());
                if (term.paste_error.empty()) {
                    term.restore_terminal_focus = true;
                    widgets::CloseCurrentPopup();
                }
            }
            widgets::EndDisabled();
            widgets::SameLine(0, layout.confirm_footer_gap);
        }
        if (kit.button(show_send ? "取消，不发送" : "关闭", Point(footer, layout.button_height), "取消粘贴")) {
            term.clear_paste();
            term.restore_terminal_focus = true;
            widgets::CloseCurrentPopup();
        }
        widgets::EndPopup();
    }

    kit.constrain_confirmation(360.f, layout.modal_width_confirm, mp);
    if (widgets::BeginPopupModal("连接认证", nullptr, kSheetFlags)) {
        const auto target = std::find_if(m.sessions.begin(), m.sessions.end(), [&](const auto& s) {
            return s.id == d.password_session && s.password_request_id == d.password_id;
        });
        if (target == m.sessions.end() || !cb.answer_password || !cb.disconnect) {
            d.clear_auth_secret();
            widgets::CloseCurrentPopup();
        } else {
            kit.clamp_modal_to_viewport();
            const bool cancel_header = kit.modal_sheet_header("连接认证");
            const bool appearing = widgets::IsWindowAppearing();
            kit.begin_confirmation_body();
            widgets::TextWrapped("会话：%s", target->title.c_str());
            widgets::TextWrapped("目标：%s", target->auth_target.c_str());
            kit.confirmation_note(target->status.c_str(), theme.muted);
            kit.required_label(target->key_passphrase ? "私钥口令（未加密可留空）" : "密码", !target->key_passphrase);
            widgets::PushID(std::to_string(d.password_id).c_str());
            kit.begin_frame_widget("认证口令");
            widgets::SetNextItemWidth(-1);
            if (appearing) widgets::SetKeyboardFocusHere();
            const bool enter = widgets::InputText("##认证口令", d.auth_secret.data(), d.auth_secret.size(),
                                                  widgets::InputTextFlags_Password | widgets::InputTextFlags_NoUndoRedo |
                                                  widgets::InputTextFlags_EnterReturnsTrue);
            kit.end_frame_widget("认证口令");
            widgets::PopID();
            kit.end_modal_body();
            const bool can_submit = d.auth_secret[0] || target->key_passphrase;
            const float footer = kit.confirmation_buttons("继续认证", "取消连接");
            widgets::BeginDisabled(!can_submit);
            const bool submit = kit.button("继续认证", Point(footer, layout.button_height_large), "继续认证", ButtonKind::Primary);
            widgets::EndDisabled();
            widgets::SameLine(0, layout.confirm_footer_gap);
            const bool cancel = kit.button("取消连接", Point(footer, layout.button_height_large), "取消认证") ||
                                cancel_header || widgets::IsKeyPressed(widgets::Key_Escape, false);
            if (cancel || (can_submit && (submit || enter))) {
                d.answered_prompts.emplace(d.password_session, d.password_id);
                std::string secret;
                if (!cancel) secret.assign(d.auth_secret.data());
                d.clear_auth_secret();
                widgets::CloseCurrentPopup();
                if (cancel) cb.disconnect(d.password_session);
                else cb.answer_password(d.password_session, d.password_id, std::move(secret));
            }
        }
        widgets::EndPopup();
    }

    const bool matching_trust = m.trust && m.trust->session_id == d.trust_session && m.trust->request_id == d.trust_id;
    kit.constrain_confirmation(matching_trust ? std::max(360.f, widgets::CalcTextSize(m.trust->fingerprint.c_str()).x) : 200.f,
                               layout.modal_width_trust, mp);
    if (widgets::BeginPopupModal("验证服务器身份", nullptr, kSheetFlags)) {
        kit.clamp_modal_to_viewport();
        kit.modal_sheet_header("验证服务器身份", false);
        kit.begin_confirmation_body();
        if (matching_trust) {
            const auto& t = *m.trust;
            kit.confirmation_note(t.mismatch ? "警告：服务器密钥与已保存记录不一致" : "首次连接 · 请独立核对服务器指纹", theme.warning);
            widgets::TextWrapped("%s:%d  /  %s", t.host.c_str(), t.port, t.algorithm.c_str());
            widgets::Separator();
            widgets::TextWrapped("%s", t.fingerprint.c_str());
            widgets::Separator();
            widgets::TextWrapped("首次信任无法自动证明服务器身份。请通过管理员或其他可信渠道核对完整 SHA-256 指纹，陌生指纹可能代表中间人攻击。");
            if (t.mismatch) widgets::TextWrapped("为保护连接，本界面不允许绕过密钥不匹配。请取消后由可信渠道调查密钥变更。");
        } else {
            kit.label("验证请求已结束。");
        }
        kit.end_modal_body();
        if (matching_trust) {
            const auto& t = *m.trust;
            const float footer = t.mismatch ? kit.confirmation_buttons("拒绝连接")
                                            : kit.confirmation_buttons("核对后信任", "拒绝连接");
            if (!t.mismatch) {
                if (kit.button("核对后信任", Point(footer, layout.button_height_large), "信任并继续", ButtonKind::Primary) && cb.trust) {
                    cb.trust(t.session_id, t.request_id, true);
                    widgets::CloseCurrentPopup();
                }
                widgets::SameLine(0, layout.confirm_footer_gap);
            }
            if (kit.button("拒绝连接", Point(footer, layout.button_height_large), "拒绝连接") && cb.trust) {
                cb.trust(t.session_id, t.request_id, false);
                widgets::CloseCurrentPopup();
            }
        } else {
            widgets::CloseCurrentPopup();
        }
        widgets::EndPopup();
    }
}

} // namespace

void draw_core_dialogs(FrameContext& ctx, UiKit& kit) {
    auto& state = ctx.state;
    auto& d = state.dialogs;
    auto& f = state.form;
    auto& term = state.term;
    const auto& m = ctx.model;
    const auto& cb = ctx.cb;

    if (d.edit_pending) { widgets::OpenPopup("设备资料"); d.edit_pending = false; kit.begin_modal(); }
    if (d.connect_pending) { widgets::OpenPopup("连接到服务器"); d.connect_pending = false; kit.begin_modal(); }
    if (d.delete_pending) { widgets::OpenPopup("删除设备？"); d.delete_pending = false; kit.begin_modal(); }
    if (d.settings_pending) { widgets::OpenPopup("偏好设置"); d.settings_pending = false; kit.begin_modal(); }
    if (d.close_pending) { widgets::OpenPopup("关闭会话？"); d.close_pending = false; kit.begin_modal(); }
    if (term.paste_pending) { widgets::OpenPopup("确认粘贴到远端"); term.paste_pending = false; kit.begin_modal(); }

    std::erase_if(d.answered_prompts, [&](const auto& key) {
        return std::none_of(m.sessions.begin(), m.sessions.end(), [&](const auto& s) {
            return s.id == key.first && s.password_request_id == key.second;
        });
    });

    if (!state.files.operation_pending && !state.files.conflict_pending &&
        !widgets::IsPopupOpen(nullptr, widgets::PopupFlags_AnyPopup)) {
        if (m.trust && (d.trust_id != m.trust->request_id || d.trust_session != m.trust->session_id)) {
            d.trust_id = m.trust->request_id;
            d.trust_session = m.trust->session_id;
            widgets::OpenPopup("验证服务器身份");
            kit.begin_modal();
        } else if (cb.answer_password && cb.disconnect) {
            for (const auto& s : m.sessions) {
                if (s.password_request_id && !d.answered_prompts.contains({s.id, s.password_request_id})) {
                    d.password_session = s.id;
                    d.password_id = s.password_request_id;
                    d.clear_auth_secret();
                    widgets::OpenPopup("连接认证");
                    kit.begin_modal();
                    break;
                }
            }
        }
    }

    const int key_ready = f.poll_key_task();
    const float mp = kit.modal_progress();
    const float a = std::clamp(mp, 0.f, 1.f);

    widgets::PushStyleVar(widgets::StyleVar_WindowRounding, layout.popup_rounding);
    widgets::PushStyleVar(widgets::StyleVar_WindowBorderSize, 0.f);
    widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize, 0.f);
    widgets::PushStyleVar(widgets::StyleVar_Alpha, a);

    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.modal_padding_x, layout.modal_padding_y));
    draw_device_modal(ctx, kit, mp, key_ready);
    draw_connect_modal(ctx, kit, mp, key_ready);
    widgets::PopStyleVar();

    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.confirm_padding, layout.confirm_padding));
    draw_close_and_delete_modals(ctx, kit, mp);
    widgets::PopStyleVar();

    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.modal_padding_x, layout.modal_padding_y));
    draw_settings_modal(ctx, kit, mp);
    widgets::PopStyleVar();

    widgets::PushStyleVar(widgets::StyleVar_WindowPadding, Point(layout.confirm_padding, layout.confirm_padding));
    draw_paste_auth_trust_modals(ctx, kit, mp);
    widgets::PopStyleVar();

    widgets::PopStyleVar(4);

    if (!widgets::IsPopupOpen("连接到服务器")) f.clear_connection_secret();
    if (!widgets::IsPopupOpen("连接到服务器") && !widgets::IsPopupOpen("设备资料")) f.discard_key_task();
}

} // namespace jianssh::ui
