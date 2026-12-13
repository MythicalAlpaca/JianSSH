#include "jianssh/ui/workspace.hpp"
#include "jianssh/ui/motion.hpp"
#include "jianssh/ui/theme.hpp"
#include "jianssh/ui/layout.hpp"
#include "jianssh/ui/system_theme.hpp"
#include "jianssh/ui/interaction.hpp"
#include "jianssh/ui/glass.hpp"
#include "jianssh/app/terminal.hpp"
#include "jianssh/app/file_paths.hpp"
#include "jianssh/ui/surface.hpp"
#include <atomic>
#include "key_file_picker.hpp"
#include "jianssh/app/private_key_file.hpp"
#include <mutex>
#include <thread>
#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace jianssh::ui {
namespace {
// Visual weight of a button: primary commands wear the system accent, danger
// actions the destructive red, quiet actions only a tinted hover.
enum class ButtonKind { Secondary, Primary, Danger, Quiet };
std::atomic<bool> key_worker_busy{false};
void wipe(char* p, std::size_t n) { volatile char* v = p; while (n--) *v++ = 0; }
template<std::size_t N> void copy(std::array<char,N>& b, const std::string& s) {
    std::snprintf(b.data(), b.size(), "%s", s.c_str());
}
Tint tone(Color color) { return widgets::ColorConvertU32ToFloat4(color); }
// Shorten a string until it fits the width reserved for it. Single-pass UTF-8
// elision avoids per-character heap allocations on long SFTP paths and names.
std::string elide(const Font* font, float size, std::string_view text, float max_width) {
    return elide_fast(font, size, text, max_width);
}
} // namespace

struct Workspace::Impl {
    explicit Impl(std::string_view app_version):version(app_version) {}
    const std::string version;
    std::uint64_t selected = 0;
    std::uint64_t close_session = 0;
    std::string close_title;
    bool close_pending = false;
    std::int64_t selected_host = 0;
    std::array<char,160> search{};
    std::string group;
    store::Host draft;
    std::array<char,160> name{}, host{}, user{}, host_group{};
    std::array<char,4097> key{};
    std::array<char,512> note{};
    std::array<char,256> password{};
    int port=22, auth=0, remember=0;
    int connection_type=0, serial_baud=115200, serial_data_bits=8, serial_stop_bits=1, serial_parity=0, serial_flow=0;
    std::array<char,4097> serial_port{};
    bool save_to_workspace=false, show_password=false;
    bool has_saved_password=false;
    int view=0;
    struct BrowserPane {
        std::array<char,16385> path{};
        std::array<char,256> filter{};
        std::string listed_path, anchor, transfer_feedback;
        std::set<std::string> selection;
        std::vector<int> rows;
        std::uint64_t revision{};
        bool show_hidden=true, rebuild=true, reset_scroll=false;
        int sort_column=0;
        bool descending=false;
    };
    struct FileBrowser {
        BrowserPane panes[2];
        bool requested[2]{}, show_queue=false;
        Spring queue_spring{0.0, {21.0, 0.68, 0.3, 1.2, 0.44}};
    };
    std::unordered_map<std::uint64_t,FileBrowser> browsers;
    bool narrow_devices=false;
    std::array<char,4097> operation_target{};
    std::string operation_parent;
    app::FileOperationRequest operation;
    bool operation_pending=false;
    std::array<char,16> permissions{};
    struct PendingConflict {
        std::uint64_t session_id{};
        bool upload=false;
        std::string source_path, target_dir, conflict_name;
        bool has_source_meta=false;
        std::uint64_t source_size{};
        std::int64_t source_mtime{};
        bool has_target_meta=false;
        std::uint64_t target_size{};
        std::int64_t target_mtime{};
        bool target_non_regular=false;
    };
    std::deque<PendingConflict> pending_conflicts;
    std::size_t conflict_batch_total=0;
    bool conflict_pending=false;
    bool conflict_apply_all=false;
    std::array<char,4097> conflict_save_as{};
    std::unordered_set<std::uint64_t> prompted_conflict_transfers;
    void clear_connection_secret() { wipe(password.data(),password.size()); show_password=false; }
    void prepare_connection(const store::Host& h,const app::WorkspaceModel& m) {
        prepare(h); remember=0;save_to_workspace=false;has_saved_password=false;
        for(const auto& s:m.connection_settings)if(h.id&&s.host_id==h.id){remember=static_cast<int>(s.policy);has_saved_password=s.has_saved_password;break;}
    }
    bool edit_pending=false, connect_pending=false, delete_pending=false, settings_pending=false;
    bool terminal_focus=false, first=true;
    bool terminal_input_active=false;
    bool restore_terminal_focus=false;
    bool terminal_menu_open=false;
    std::uint64_t selection_session=0;
    int selection_anchor=0, selection_end=0;
    bool selecting=false, selection_valid=false;
    unsigned terminal_mouse_buttons=0;
    bool paste_pending=false;
    std::uint64_t paste_session=0;
    std::weak_ptr<app::Terminal> paste_terminal;
    std::string paste_text, paste_error;
    void clear_paste() {
        if(!paste_text.empty()) wipe(paste_text.data(),paste_text.size());
        paste_text.clear(); paste_error.clear(); paste_terminal.reset(); paste_session=0;
    }
    void request_paste(const app::SessionView& s) {
        clear_paste(); paste_session=s.id; paste_terminal=s.terminal;
        const char* text=widgets::GetClipboardText();
        constexpr std::size_t limit=64*1024;
        std::size_t n=0;
        if(text) while(n<=limit&&text[n])++n;
        if(!n) paste_error="剪贴板为空，没有发送任何内容。";
        else if(n>limit) paste_error="剪贴板超过 64 千字节安全上限，已拒绝粘贴。请分段并检查内容。";
        else {
            for(std::size_t i=0;i<n;++i) {
                const unsigned char c=static_cast<unsigned char>(text[i]);
                if((c<32&&c!='\n'&&c!='\r'&&c!='\t')||c==127) {
                    paste_error="内容包含不允许的控制字符（例如转义字符），已拒绝粘贴。";break;
                }
                if(c>=128) {
                    const unsigned count=c>=0xF0&&c<=0xF4?4:(c>=0xE0&&c<=0xEF?3:(c>=0xC2&&c<=0xDF?2:0));
                    bool valid=count&&i+count<=n;
                    for(unsigned j=1;valid&&j<count;++j)valid=(static_cast<unsigned char>(text[i+j])&0xC0)==0x80;
                    if(valid&&count>=3) {
                        const auto second=static_cast<unsigned char>(text[i+1]);
                        valid=!(c==0xE0&&second<0xA0)&&!(c==0xED&&second>=0xA0)&&!(c==0xF0&&second<0x90)&&!(c==0xF4&&second>=0x90);
                    }
                    if(!valid) {paste_error="剪贴板不是有效 UTF-8 文本，已拒绝粘贴。";break;}
                    // Reject Unicode C1 controls as well as ASCII terminal controls.
                    if(c==0xC2&&static_cast<unsigned char>(text[i+1])<=0x9F) {paste_error="内容包含高位控制字符，已拒绝粘贴。";break;}
                    i+=count-1;
                }
            }
            if(paste_error.empty())paste_text.assign(text,n);
        }
        paste_pending=true;
    }
    struct KeyTask { std::mutex mutex; bool done=false; KeyFilePickerResult result; };
    std::shared_ptr<KeyTask> key_task;
    int key_action=0; // 0 picker/preview, 1 save, 2 connect
    void discard_key_task() { key_task.reset();key_action=0; }
    void start_key_task(bool picker,int action) {
        discard_key_task();
        if(key_worker_busy.exchange(true)) {form_error="上一次文件选择或校验尚未结束，请稍后重试。";return;}
        auto task=std::make_shared<KeyTask>(); key_task=task;key_action=action;
        std::string existing=key.data();
        try { std::thread([task,picker,existing] {
            KeyFilePickerResult result;
            try {
                result=picker?choose_key_file():KeyFilePickerResult{existing,{}};
                if(!result.path.empty()&&result.error.empty()) {
                    if(result.path.size()>=4097) {result.path.clear();result.error="私钥路径过长，无法保存。";}
                    else result.error=app::validate_private_key_file(result.path);
                }
            } catch(...) { result.error="文件选择或校验失败。"; }
            { std::lock_guard<std::mutex> lock(task->mutex); task->result=std::move(result);task->done=true; }
            key_worker_busy.store(false);
        }).detach(); } catch(...) { key_worker_busy.store(false);discard_key_task();form_error="无法启动文件选择或校验线程。"; }
    }
    int poll_key_task() {
        if(!key_task)return 0;
        KeyFilePickerResult result;
        { std::lock_guard<std::mutex> lock(key_task->mutex);if(!key_task->done)return 0;result=std::move(key_task->result); }
        int action=key_action;discard_key_task();
        if(!result.error.empty()) {form_error=result.error;return 0;}
        if(result.path.empty())return 0;
        copy(key,result.path);form_error.clear();return action;
    }
    std::string form_error;
    std::uint64_t trust_id=0, trust_session=0;
    std::uint64_t password_session=0, password_id=0, first_connect_click=0, reveal_tab=0;
    std::array<char,256> auth_secret{};
    bool block_terminal_input=false;
    std::set<std::pair<std::uint64_t,std::uint64_t>> answered_prompts;
    void clear_auth_secret() { wipe(auth_secret.data(),auth_secret.size()); }
    int last_cols=0,last_rows=0;
    std::uint64_t resized_session=0;

    // ---- Appearance and motion state ------------------------------------
    Tween entrance{0}, selection{0}, hover{0}, modal{1};
    Tween theme_fade{1}, notice_fade{1};
    Theme theme{}, theme_from{}, theme_to{};
    bool theme_ready=false;
    bool hovered=false;
    HoverAnimator hover_anim;
    ToggleAnimator toggle_anim;
    LiquidPillAnimator pill_anim;
    SmoothScrollAnimator scroll_anim;
    LoadingIndicator loading;
    MotionClock::time_point now{};
    std::uint64_t frame_counter=0;
    bool reduced_motion=false;
    std::string notice_text;
    // Central page choreography: only one page is drawn at a time; the
    // transition engine fades out the old key, swaps, then glides the new one
    // in with directional liquid spring motion.
    PageTransition page;
    bool page_ready=false;
    std::uint64_t page_session=0;
    std::uint64_t last_desired_session=0;
    int last_desired_view=0;
    int page_view=0;
    float page_alpha=1.f;
    float page_offset_x=0.f;
    float page_offset_y=0.f;

    ~Impl() { clear_connection_secret();clear_auth_secret();clear_paste(); }
    void animate(Tween& t, double to, const app::WorkspaceModel& m, double seconds) {
        t.retarget(to, now, std::chrono::duration<double>(seconds), Easing::Smoothstep, m.settings.reduced_motion);
    }
    void prepare(const store::Host& h) {
        discard_key_task();
        draft=h; copy(name,h.name); copy(host,h.hostname); copy(user,h.username);
        connection_type=h.connection_type=="serial"?1:0; serial_port.fill(0);
        const bool serial_path_too_long=h.serial_port.size()>=serial_port.size();
        if(!serial_path_too_long) copy(serial_port,h.serial_port);
        serial_baud=static_cast<int>(h.serial_baud); serial_data_bits=static_cast<int>(h.serial_data_bits); serial_stop_bits=static_cast<int>(h.serial_stop_bits);
        serial_parity=h.serial_parity=="even"?1:(h.serial_parity=="odd"?2:0);
        serial_flow=h.serial_flow=="software"?1:(h.serial_flow=="hardware"?2:0);
        copy(host_group,h.group); key.fill(0); if(h.key_path.size()<key.size())copy(key,h.key_path); copy(note,h.note); port=h.port;
        auth=h.auth=="keyboard-interactive"?-1:(h.auth=="agent"?2:(h.auth=="publickey"?1:0));
        clear_connection_secret(); form_error.clear();
        if(serial_path_too_long) form_error="已保存的串口设备路径过长，请重新填写。";
        if(connection_type==0&&auth==1&&key[0])start_key_task(false,0);
    }
    store::Host form_host() const {
        auto h=draft; h.name=name.data(); h.hostname=host.data(); h.username=user.data();
        h.group=host_group.data(); h.key_path=key.data(); h.note=note.data(); h.port=port;
        h.auth=auth==2?"agent":(auth==1?"publickey":"password");
        h.connection_type=connection_type==1?"serial":"ssh"; h.serial_port=serial_port.data();
        h.serial_baud=static_cast<unsigned>(serial_baud); h.serial_data_bits=static_cast<unsigned>(serial_data_bits); h.serial_stop_bits=static_cast<unsigned>(serial_stop_bits);
        h.serial_parity=serial_parity==1?"even":(serial_parity==2?"odd":"none");
        h.serial_flow=serial_flow==1?"software":(serial_flow==2?"hardware":"none");
        if(h.name.empty()) h.name=connection_type==1?h.serial_port:h.hostname;
        return h;
    }
    bool valid_connection() {
        if(!draft.id&&auth<2&&remember!=0&&!save_to_workspace) {
            form_error="记忆连接口令需要勾选保存到工作空间设备。";return false;
        }
        return true;
    }
    bool valid() {
        if(connection_type==1) {
            if(!serial_port[0]||serial_baud<=0||serial_baud>4000000) {form_error="请填写串口设备，波特率须在 1–4000000 之间。";return false;}
            if(serial_data_bits==5&&serial_stop_bits==2) {form_error="不支持 5 数据位与 2 停止位的组合。";return false;}
            return true;
        }
        if(auth<0) {form_error="原交互式认证已不支持，请重新选择认证方式。";return false;}
        if(!host[0] || !user[0]) {form_error="请填写服务器地址和用户名。";return false;}
        if(port<1||port>65535) {form_error="端口必须在 1–65535 之间。";return false;}
        if(auth==1&&!key[0]) {form_error="请选择私钥文件（或已保存的路径过长）。";return false;}
        return true;
    }

    // ---- Theme resolution -------------------------------------------------
    // The palette is interpolated, so switching theme or following a desktop
    // change animates instead of cutting.
    void resolve_theme(const app::WorkspaceModel& m) {
        const Theme target=theme_for(m.settings.theme,system_theme());
        if(!theme_ready) {
            theme=target; theme_from=target; theme_to=target; theme_ready=true;
            theme_fade.start(1,1,now,std::chrono::duration<double>(0),Easing::Smoothstep,reduced_motion);
            return;
        }
        if(target!=theme_to) {
            theme_from=theme; theme_to=target;
            theme_fade.start(0,1,now,std::chrono::duration<double>(motion.theme),Easing::EaseInOutQuint,reduced_motion);
        }
        const double t=theme_fade.update(now,reduced_motion);
        theme=lerp_theme(theme_from,theme_to,static_cast<float>(t));
    }

    // ---- Animated Liquid Glass widgets ------------------------------------
    // Buttons and inputs use rounded vertex-shaded liquid glass reflections,
    // directional refractive rims and elastic press/hover springs.
    void button_depth(float rounding,float hover,float press,ButtonKind kind) {
        const Point raw_a=widgets::GetItemRectMin(),raw_b=widgets::GetItemRectMax();
        const float squish=std::clamp(press*1.15f,-0.6f,1.5f);
        const float lift=hover*0.8f*(1.f-std::clamp(press,0.f,1.f));
        const Point a(raw_a.x+squish,raw_a.y+squish*0.75f-lift);
        const Point b(raw_b.x-squish,raw_b.y-squish*0.75f-lift);
        const float r=std::min(rounding,std::min(b.x-a.x,b.y-a.y)*0.5f);
        auto* dl=widgets::GetWindowDrawList();
        if(kind==ButtonKind::Quiet) {
            if(hover>0.01f) {
                draw_gradient_rounded_rect(dl,a,b,fade_color(theme.accent,0.16f*hover),
                    fade_color(theme.accent,0.06f*hover),r);
                draw_glass_rim(dl,a,b,r,fade_color(theme.accent_hover,0.46f*hover),
                    fade_color(theme.accent,0.18f*hover),1.f,0,hover*0.4f,80.f);
            }
            return;
        }
        const bool vibrant=kind==ButtonKind::Primary||kind==ButtonKind::Danger;
        // Soft floating shadow + luminous hover halo around the glass capsule.
        dl->AddRectFilled(Point(a.x,a.y+1.8f),Point(b.x,b.y+3.2f),
                          fade_color(vibrant?(kind==ButtonKind::Primary?theme.accent:theme.danger):theme.shadow,
                                     vibrant?(0.22f+0.14f*hover):(theme.dark?0.34f:0.16f)),r+0.8f);
        if(hover>0.02f) {
            const Color glow=kind==ButtonKind::Primary?theme.accent_hover:(kind==ButtonKind::Danger?theme.danger:theme.glass_rim_top);
            dl->AddRect(Point(a.x-1.f,a.y-1.f),Point(b.x+1.f,b.y+1.f),
                        fade_color(glow,(vibrant?0.34f:(theme.dark?0.24f:0.36f))*hover),r+1.f,0,1.4f);
        }
        // Subtle perimeter dispersion contour + cursor refraction glint.
        const float sheen_alpha=vibrant?(0.38f+0.16f*hover):(theme.dark?0.20f+0.14f*hover:0.72f+0.18f*hover);
        draw_glass_sheen(dl,a,b,r,fade_color(rgba(255,255,255,255),sheen_alpha),14.f,0.32f);
        const Color rim_tl=vibrant?fade_color(rgba(255,255,255,255),0.68f+0.20f*hover)
                                  :(theme.dark?lerp_color(theme.glass_rim_top,rgba(255,255,255,255),0.28f*hover)
                                              :rgba(255,255,255,252));
        const Color rim_mid=vibrant?fade_color(rgba(255,255,255,255),0.22f)
                                   :fade_color(theme.border,theme.dark?0.48f:0.55f);
        const Color rim_br=vibrant?fade_color(rgba(190,236,255,255),0.38f+0.18f*hover)
                                  :theme.glass_rim_bottom;
        draw_fresnel_rim(dl,a,b,r,rim_tl,rim_mid,rim_br,1.05f,hover*0.55f,90.f);
        if(widgets::IsItemFocused()&&widgets::GetIO().NavActive)
            dl->AddRect(Point(a.x-1.5f,a.y-1.5f),Point(b.x+1.5f,b.y+1.5f),fade_color(theme.accent,0.75f),r+1.5f,0,1.5f);
    }
    bool button(const char* label_text, const Point& size, const char* id, ButtonKind kind=ButtonKind::Secondary) {
        const auto hs=hover_anim.state(id,now,reduced_motion);
        const float f=hs.hover;
        Color base=theme.button,hover=lerp_color(theme.button,theme.button_hovered,f),active=theme.button_active;
        Color text_color=theme.text;
        if(kind==ButtonKind::Primary) {
            base=fade_color(theme.accent,0.88f);
            hover=fade_color(lerp_color(theme.accent,theme.accent_hover,0.55f+0.45f*f),0.94f);
            active=theme.accent_active;
            text_color=rgba(255,255,255,255);
        } else if(kind==ButtonKind::Danger) {
            base=fade_color(theme.danger,0.88f);
            hover=fade_color(lerp_color(theme.danger,rgba(255,126,120,255),f),0.94f);
            active=lerp_color(theme.danger,rgba(180,30,24,255),0.55f);
            text_color=rgba(255,255,255,255);
        } else if(kind==ButtonKind::Quiet) {
            base=rgba(0,0,0,0);hover=fade_color(theme.accent,0.10f*f);active=fade_color(theme.accent,0.18f);
            text_color=theme.dark?theme.accent_hover:theme.accent;
        }
        const float eff_h=size.y>1.f?size.y:widgets::GetFrameHeight();
        const float r=eff_h*0.5f;
        widgets::PushStyleVar(widgets::StyleVar_FrameRounding,r);
        widgets::PushStyleColor(widgets::Col_Text,tone(text_color));
        widgets::PushStyleColor(widgets::Col_Button,tone(lerp_color(base,hover,f*0.65f)));
        widgets::PushStyleColor(widgets::Col_ButtonHovered,tone(hover));
        widgets::PushStyleColor(widgets::Col_ButtonActive,tone(active));
        const bool pressed=widgets::Button(label_text,size);
        button_depth(r,f,hs.press,kind);
        widgets::PopStyleColor(4);
        widgets::PopStyleVar();
        hover_anim.observe(id,widgets::IsItemHovered(),now,reduced_motion,widgets::IsItemActive());
        return pressed;
    }
    bool small_button(const char* label_text, const char* id) {
        const auto hs=hover_anim.state(id,now,reduced_motion);
        const float f=hs.hover;
        const float r=12.f;
        widgets::PushStyleColor(widgets::Col_Button,tone(lerp_color(theme.button,theme.button_hovered,f*0.65f)));
        widgets::PushStyleColor(widgets::Col_ButtonHovered,tone(lerp_color(theme.button,theme.button_hovered,f)));
        widgets::PushStyleColor(widgets::Col_ButtonActive,tone(theme.button_active));
        widgets::PushStyleVar(widgets::StyleVar_FrameRounding,r);
        widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(10.f,3.f));
        const bool pressed=widgets::Button(label_text);
        button_depth(r,f,hs.press,ButtonKind::Secondary);
        widgets::PopStyleVar(2);
        widgets::PopStyleColor(3);
        hover_anim.observe(id,widgets::IsItemHovered(),now,reduced_motion,widgets::IsItemActive());
        return pressed;
    }
    bool icon_button(NavIcon icon, const char* tooltip, const char* id, float size=28.f) {
        const auto hs=hover_anim.state(id,now,reduced_motion);
        const float f=hs.hover;
        const Point pos=widgets::GetCursorScreenPos();
        widgets::PushID(id);
        const bool clicked=widgets::InvisibleButton("##ibtn",Point(size,size));
        const bool hov=widgets::IsItemHovered();
        const bool act=widgets::IsItemActive();
        widgets::PopID();
        hover_anim.observe(id,hov,now,reduced_motion,act);
        const float squish=std::clamp(hs.press*1.1f,-0.5f,1.2f);
        const float lift=f*0.7f*(1.f-std::clamp(hs.press,0.f,1.f));
        const Point a(pos.x+squish,pos.y+squish-lift);
        const Point b(pos.x+size-squish,pos.y+size-squish-lift);
        const float r=(b.y-a.y)*0.5f;
        auto* dl=widgets::GetWindowDrawList();
        const float alpha_mul=widgets::GetStyle().Alpha;
        dl->AddRectFilled(Point(a.x,a.y+1.5f),Point(b.x,b.y+2.5f),
                          fade_color(theme.shadow,(theme.dark?0.30f:0.15f)*alpha_mul),r);
        draw_gradient_rounded_rect(dl,a,b,
            fade_color(lerp_color(theme.button,theme.button_hovered,f),alpha_mul),
            fade_color(lerp_color(theme.frame_bg,theme.button_hovered,f*0.7f),alpha_mul),r);
        draw_fresnel_rim(dl,a,b,r,
            fade_color(theme.dark?theme.glass_rim_top:rgba(255,255,255,255),(0.80f+0.20f*f)*alpha_mul),
            fade_color(theme.border,0.45f*alpha_mul),
            fade_color(theme.glass_rim_bottom,0.85f*alpha_mul),1.0f,f*0.5f,64.f);
        const Color ic=fade_color(lerp_color(theme.muted,theme.ink,0.55f+0.45f*f),alpha_mul);
        draw_nav_icon(dl,Point((a.x+b.x)*0.5f,(a.y+b.y)*0.5f),size*0.48f,icon,ic);
        if(hov&&tooltip&&*tooltip)widgets::SetTooltip("%s",tooltip);
        return clicked;
    }
    bool pill_chip(const char* label_text, bool* value, const char* id, float height=28.f) {
        const auto hs=hover_anim.state(id,now,reduced_motion);
        const float f=hs.hover;
        const bool on=*value;
        const float text_w=widgets::CalcTextSize(label_text).x;
        const float w=text_w+28.f;
        const Point pos=widgets::GetCursorScreenPos();
        widgets::PushID(id);
        const bool clicked=widgets::InvisibleButton("##chip",Point(w,height));
        if(clicked)*value=!*value;
        const bool hov=widgets::IsItemHovered();
        const bool act=widgets::IsItemActive();
        widgets::PopID();
        hover_anim.observe(id,hov,now,reduced_motion,act);
        const Point b(pos.x+w,pos.y+height);
        const float r=height*0.5f;
        auto* dl=widgets::GetWindowDrawList();
        if(on) {
            draw_jelly_pill(dl,pos,b,r,0.f,0.f,theme,true,1.f,0.f);
        } else {
            draw_glass_well(dl,pos,b,r,theme,f,false);
        }
        const Point dot_c(pos.x+10.5f,pos.y+height*0.5f);
        dl->AddCircleFilled(dot_c,3.0f,on?(theme.dark?theme.accent_hover:theme.accent):fade_color(theme.muted,0.55f),12);
        dl->AddText(Point(pos.x+17.5f,pos.y+(height-widgets::GetFontSize())*0.5f),
                    on?theme.ink:lerp_color(theme.muted,theme.ink,0.45f*f),label_text);
        return clicked;
    }
    bool selectable(const char* label_text, bool selected, int flags, const Point& size, const char* id, bool draw_selected_bg=true) {
        const std::uint64_t key=anim_key(id);
        const float f=hover_anim.factor(key,now,reduced_motion);
        const bool visible=label_text[0]!='#';
        widgets::PushStyleColor(widgets::Col_Header,rgba(0,0,0,0));
        widgets::PushStyleColor(widgets::Col_HeaderHovered,rgba(0,0,0,0));
        widgets::PushStyleColor(widgets::Col_HeaderActive,rgba(0,0,0,0));
        const bool compact=visible&&size.x>0.f;
        if(compact) {
            widgets::PushStyleVar(widgets::StyleVar_ItemSpacing,Point(0,0));
            widgets::PushStyleVar(widgets::StyleVar_SelectableTextAlign,Point(0.f,0.5f));
        }
        widgets::PushID(id);
        const bool pressed=widgets::Selectable("##sel",selected,flags,size);
        widgets::PopID();
        if(compact) widgets::PopStyleVar(2);
        widgets::PopStyleColor(3);
        if(visible) {
            const Point a=widgets::GetItemRectMin(),b=widgets::GetItemRectMax();
            const float width=std::max(1.f,b.x-a.x);
            const float rounding=std::min(15.f,(b.y-a.y)*0.5f);
            auto* dl=widgets::GetWindowDrawList();
            if(selected&&draw_selected_bg) {
                draw_jelly_pill(dl,a,b,rounding,0.f,0.f,theme,true);
            } else if(!selected&&f>0.01f) {
                dl->AddRectFilled(a,b,fade_color(theme.ink,theme.dark?0.06f*f:0.055f*f),rounding);
                draw_glass_rim(dl,a,b,rounding,fade_color(theme.glass_rim_top,0.40f*f),
                               fade_color(theme.glass_rim_bottom,0.28f*f),0.95f,0,f*0.4f,80.f);
            }
            const float inset=13.f;
            if(widgets::GetFont()) {
                const std::string shown=elide(widgets::GetFont(),widgets::GetFontSize(),label_text,std::max(10.f,width-inset*2.f));
                const float item_height=std::max(widgets::GetFontSize(),b.y-a.y);
                dl->AddText(Point(a.x+inset,a.y+(item_height-widgets::GetFontSize())*0.5f),
                            selected?theme.ink:lerp_color(theme.muted,theme.ink,0.65f+0.35f*f),shown.c_str());
            }
        }
        hover_anim.observe(key,widgets::IsItemHovered(),now,reduced_motion);
        return pressed;
    }
    void begin_frame_widget(const char* id) {
        const float f=hover_anim.factor(id,now,reduced_motion);
        widgets::PushStyleColor(widgets::Col_FrameBg,tone(lerp_color(theme.frame_bg,theme.frame_hovered,f)));
        widgets::PushStyleColor(widgets::Col_FrameBgHovered,tone(lerp_color(theme.frame_bg,theme.frame_hovered,f)));
        widgets::PushStyleColor(widgets::Col_FrameBgActive,tone(lerp_color(theme.frame_hovered,theme.frame_active,f)));
    }
    void end_frame_widget(const char* id) {
        const bool hovered_item=widgets::IsItemHovered();
        const bool active_item=widgets::IsItemActive();
        const float f=hover_anim.factor(id,now,reduced_motion);
        const Point a=widgets::GetItemRectMin(),b=widgets::GetItemRectMax();
        const float h=b.y-a.y;
        const float r=h>44.f?14.f:std::min(layout.frame_rounding,h*0.5f);
        auto* dl=widgets::GetWindowDrawList();
        if(active_item) {
            dl->AddRect(Point(a.x-1.f,a.y-1.f),Point(b.x+1.f,b.y+1.f),fade_color(theme.accent,0.82f),r+1.f,0,1.5f);
        } else {
            draw_fresnel_rim(dl,a,b,r,
                             fade_color(theme.border,theme.dark?0.78f:0.85f),
                             fade_color(theme.border,0.36f),
                             fade_color(theme.glass_rim_top,theme.dark?0.52f:0.88f),
                             1.0f,f*0.45f,96.f);
        }
        hover_anim.observe(id,hovered_item,now,reduced_motion);
        widgets::PopStyleColor(3);
    }
    bool checkbox(const char* label_text, bool* value, const char* id) {
        const float f=hover_anim.factor(id,now,reduced_motion);
        widgets::PushStyleVar(widgets::StyleVar_FrameRounding,7.f);
        widgets::PushStyleVar(widgets::StyleVar_FrameBorderSize,1.f);
        widgets::PushStyleColor(widgets::Col_Border,tone(fade_color(theme.border,0.88f)));
        widgets::PushStyleColor(widgets::Col_FrameBg,tone(lerp_color(theme.frame_bg,theme.frame_hovered,f)));
        widgets::PushStyleColor(widgets::Col_FrameBgHovered,tone(lerp_color(theme.frame_bg,theme.frame_hovered,f)));
        widgets::PushStyleColor(widgets::Col_FrameBgActive,tone(lerp_color(theme.frame_hovered,theme.frame_active,f)));
        const bool changed=widgets::Checkbox(label_text,value);
        hover_anim.observe(id,widgets::IsItemHovered(),now,reduced_motion);
        widgets::PopStyleColor(4);
        widgets::PopStyleVar(2);
        return changed;
    }
    // Rounded Liquid Glass context menu helpers (zero sharp square corners or
    // rectangular hover highlights).
    bool begin_glass_context_menu(const char* id=nullptr) {
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(6.f,6.f));
        widgets::PushStyleVar(widgets::StyleVar_PopupRounding,layout.menu_rounding);
        widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize,0.f);
        if(!widgets::BeginPopupContextItem(id)) {
            widgets::PopStyleVar(3);
            return false;
        }
        draw_glass_popup_chrome(widgets::GetWindowDrawList(),widgets::GetWindowPos(),widgets::GetWindowSize(),layout.menu_rounding,theme);
        return true;
    }
    bool begin_glass_popup(const char* id) {
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(6.f,6.f));
        widgets::PushStyleVar(widgets::StyleVar_PopupRounding,layout.menu_rounding);
        widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize,0.f);
        if(!widgets::BeginPopup(id)) {
            widgets::PopStyleVar(3);
            return false;
        }
        draw_glass_popup_chrome(widgets::GetWindowDrawList(),widgets::GetWindowPos(),widgets::GetWindowSize(),layout.menu_rounding,theme);
        return true;
    }
    void end_glass_popup() {
        widgets::EndPopup();
        widgets::PopStyleVar(3);
    }
    bool glass_menu_item(const char* label_text, const char* shortcut=nullptr, bool enabled=true, bool danger=false) {
        const Font* font=widgets::GetFont();
        const float fs=widgets::GetFontSize();
        const float label_w=font?font->measure(fs,1000.f,0.f,label_text).x:80.f;
        const float short_w=(shortcut&&*shortcut&&font)?(font->measure(fs,1000.f,0.f,shortcut).x+20.f):0.f;
        const float min_w=std::max(146.f,label_w+short_w+24.f);
        const float width=std::max(min_w,widgets::GetContentRegionAvail().x);
        constexpr float row_h=28.f;
        const std::uint64_t key=anim_key("menu",anim_key(label_text));
        const float f=enabled?hover_anim.factor(key,now,reduced_motion):0.f;

        widgets::PushStyleColor(widgets::Col_Header,rgba(0,0,0,0));
        widgets::PushStyleColor(widgets::Col_HeaderHovered,rgba(0,0,0,0));
        widgets::PushStyleColor(widgets::Col_HeaderActive,rgba(0,0,0,0));
        widgets::PushID(label_text);
        const bool clicked=widgets::Selectable("##mi",false,enabled?widgets::SelectableFlags_None:widgets::SelectableFlags_Disabled,Point(width,row_h));
        widgets::PopID();
        widgets::PopStyleColor(3);

        const bool hov=enabled&&widgets::IsItemHovered();
        hover_anim.observe(key,hov,now,reduced_motion);
        const Point a=widgets::GetItemRectMin(),b=widgets::GetItemRectMax();
        auto* dl=widgets::GetWindowDrawList();
        if(enabled&&f>0.01f) {
            const Color tint=danger?theme.danger:theme.accent;
            draw_gradient_rounded_rect(dl,a,b,fade_color(tint,(theme.dark?0.34f:0.20f)*f),
                                       fade_color(tint,(theme.dark?0.20f:0.12f)*f),10.f);
            draw_glass_rim(dl,a,b,10.f,fade_color(tint,0.58f*f),fade_color(tint,0.22f*f),0.95f);
        }
        const Color text_col=!enabled?theme.text_disabled
                                     :(danger?(f>0.2f?theme.danger:lerp_color(theme.danger,theme.ink,0.18f)):theme.ink);
        const float ty=a.y+(row_h-fs)*0.5f;
        if(font) {
            dl->AddText(font,fs,Point(a.x+10.f,ty),text_col,label_text);
            if(shortcut&&*shortcut) {
                const float sw=font->measure(fs,1000.f,0.f,shortcut).x;
                dl->AddText(font,fs,Point(b.x-10.f-sw,ty),enabled?theme.muted:theme.text_disabled,shortcut);
            }
        }
        if(clicked&&enabled) {
            widgets::CloseCurrentPopup();
            return true;
        }
        return false;
    }
    // Frosted capsule search field with a crisp hand-drawn magnifier and focus glow.
    bool search_field(const char* hint,char* buffer,std::size_t capacity,const char* id) {
        const float f=hover_anim.factor(id,now,reduced_motion);
        widgets::SetNextItemWidth(-1.f);
        widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(32.f,layout.frame_padding_y));
        widgets::PushStyleVar(widgets::StyleVar_FrameRounding,layout.frame_rounding);
        widgets::PushStyleColor(widgets::Col_FrameBg,tone(lerp_color(theme.frame_bg,theme.frame_hovered,f)));
        widgets::PushStyleColor(widgets::Col_FrameBgHovered,tone(lerp_color(theme.frame_bg,theme.frame_hovered,f)));
        widgets::PushStyleColor(widgets::Col_FrameBgActive,tone(theme.frame_active));
        const bool changed=widgets::InputTextWithHint("##搜索框",hint,buffer,capacity);
        const bool active_item=widgets::IsItemActive();
        const bool hovered_item=widgets::IsItemHovered();
        widgets::PopStyleColor(3);widgets::PopStyleVar(2);
        hover_anim.observe(id,hovered_item,now,reduced_motion);
        const Point a=widgets::GetItemRectMin(),b=widgets::GetItemRectMax();
        const float r=(b.y-a.y)*0.5f;
        auto* dl=widgets::GetWindowDrawList();
        if(active_item) {
            dl->AddRect(Point(a.x-1.f,a.y-1.f),Point(b.x+1.f,b.y+1.f),fade_color(theme.accent,0.75f),r+1.f,0,1.5f);
        } else {
            draw_fresnel_rim(dl,a,b,r,
                             fade_color(theme.border,theme.dark?0.78f:0.84f),
                             fade_color(theme.border,0.36f),
                             fade_color(theme.glass_rim_top,theme.dark?0.52f:0.88f),
                             1.0f,f*0.45f,96.f);
        }
        const Point center(a.x+16.f,(a.y+b.y)*0.5f);
        const Color tint=lerp_color(theme.muted,theme.accent,active_item?1.f:f*0.75f);
        dl->AddCircle(center,4.3f,tint,18,1.35f);
        dl->AddLine(Point(center.x+3.1f,center.y+3.1f),Point(center.x+6.8f,center.y+6.8f),tint,1.35f);
        return changed;
    }
    // Apple Liquid Glass segmented control: recessed stadium track and an
    // asymmetric leading/trailing liquid droplet lens that stretches across items.
    float segmented_width(const char* const* labels,int count) const {
        float total=layout.segment_padding*2.f;
        for(int i=0;i<count;++i)total+=std::max(64.f,widgets::CalcTextSize(labels[i]).x+32.f);
        return total;
    }
    int segmented(const char* id,const char* const* labels,int count,int selected,float* out_width=nullptr) {
        const Font* font=widgets::GetFont();const float fs=widgets::GetFontSize();
        std::array<float,4> widths{};
        std::array<float,4> local_xs{};
        float total=layout.segment_padding*2.f;
        float cursor=layout.segment_padding;
        for(int i=0;i<count&&i<4;++i){
            widths[i]=std::max(64.f,widgets::CalcTextSize(labels[i]).x+32.f);
            local_xs[i]=cursor;
            cursor+=widths[i];
            total+=widths[i];
        }
        const Point origin=widgets::GetCursorScreenPos();
        const float height=layout.segment_height;
        const float inner_h=height-layout.segment_padding*2.f;
        const float inner_r=inner_h*0.5f;
        auto* dl=widgets::GetWindowDrawList();
        draw_glass_well(dl,origin,Point(origin.x+total,origin.y+height),height*0.5f,theme,0.f,false);

        const int clamped_sel=std::clamp(selected,0,std::max(0,count-1));
        const auto pill=pill_anim.sample(anim_key("seg",anim_key(id)),static_cast<std::uint64_t>(clamped_sel+1),
                                         local_xs[clamped_sel],layout.segment_padding,
                                         widths[clamped_sel],inner_h,now,reduced_motion);

        widgets::PushID(id);
        int clicked=-1;
        std::array<float,4> hovers{};
        for(int i=0;i<count&&i<4;++i) {
            const Point a(origin.x+local_xs[i],origin.y+layout.segment_padding);
            const Point b(a.x+widths[i],a.y+inner_h);
            widgets::PushID(i);
            widgets::SetCursorScreenPos(a);
            const bool press=widgets::InvisibleButton("##segment",Point(b.x-a.x,b.y-a.y));
            const bool hovered_seg=widgets::IsItemHovered();
            const std::uint64_t key=anim_key(id,static_cast<std::uint64_t>(i));
            const float f=hover_anim.factor(key,now,reduced_motion);
            hovers[i]=f;
            if(press&&clicked<0)clicked=i;
            if(i!=clamped_sel&&f>0.01f) {
                dl->AddRectFilled(a,b,fade_color(theme.ink,theme.dark?0.055f*f:0.048f*f),inner_r);
            }
            hover_anim.observe(key,hovered_seg,now,reduced_motion);
            widgets::PopID();
        }

        const Point pill_a(origin.x+pill.x,origin.y+pill.y);
        const Point pill_b(pill_a.x+pill.w,pill_a.y+pill.h);
        draw_jelly_pill(dl,pill_a,pill_b,inner_r,pill.stretch_x,pill.stretch_y,theme,false,1.f,pill.glint);

        if(font) {
            for(int i=0;i<count&&i<4;++i) {
                const Point a(origin.x+local_xs[i],origin.y+layout.segment_padding);
                const Point b(a.x+widths[i],a.y+inner_h);
                const float overlap=std::max(0.f,std::min(b.x,pill_b.x)-std::max(a.x,pill_a.x))/std::max(1.f,widths[i]);
                const float emphasis=std::clamp(std::max(overlap,hovers[i]*0.38f),0.f,1.f);
                const Point ts=font->measure(fs,1000.f,0.f,labels[i]);
                dl->AddText(font,fs,Point(a.x+(b.x-a.x-ts.x)*0.5f,a.y+(b.y-a.y-ts.y)*0.5f),
                            lerp_color(theme.muted,theme.ink,emphasis),labels[i]);
            }
        }
        widgets::SetCursorScreenPos(origin);widgets::Dummy(Point(total,height));
        widgets::PopID();
        if(out_width)*out_width=total;
        return clicked;
    }
    // Liquid Glass spring toggle: crystal knob glides with soft overshoot and
    // stretches into a sleek capsule droplet proportional to velocity.
    bool toggle(const char* label_text,bool* value,const char* id) {
        const auto ts=toggle_anim.state(id,*value,now,reduced_motion);
        const float f_color=std::clamp(ts.pos,0.f,1.f);
        const float f_pos=std::clamp(ts.pos,-0.08f,1.08f);
        constexpr float width=44.f,height=24.f,knob_r=9.5f;
        const Point pos=widgets::GetCursorScreenPos();
        widgets::InvisibleButton(id,Point(width,height));
        const bool pressed=widgets::IsItemClicked();
        if(pressed)*value=!*value;
        const bool hovered_t=widgets::IsItemHovered();
        auto* dl=widgets::GetWindowDrawList();
        const Point track_b(pos.x+width,pos.y+height);
        const Color track_top=lerp_color(theme.glass_bg_subtle,lerp_color(theme.accent,theme.accent_hover,0.28f),f_color);
        const Color track_bot=lerp_color(theme.frame_bg,fade_color(theme.accent,0.92f),f_color);
        draw_gradient_rounded_rect(dl,pos,track_b,
            hovered_t?lerp_color(track_top,theme.accent_hover,0.16f):track_top,
            hovered_t?lerp_color(track_bot,theme.accent_hover,0.12f):track_bot,height*0.5f);
        draw_fresnel_rim(dl,pos,track_b,height*0.5f,
            fade_color(theme.glass_rim_top,0.62f+0.25f*f_color),
            fade_color(theme.border,0.42f),
            fade_color(theme.glass_rim_bottom,0.84f),1.f);

        const float travel=width-5.f-knob_r*2.f;
        const float cx=pos.x+2.5f+knob_r+travel*f_pos;
        const float cy=pos.y+height*0.5f;
        const float stretch_px=knob_r*ts.stretch*1.28f;
        const float squash_px=knob_r*ts.stretch*0.24f;
        const Point ka(cx-knob_r-stretch_px,cy-knob_r+squash_px);
        const Point kb(cx+knob_r+stretch_px,cy+knob_r-squash_px);
        const float kr=std::max(2.f,(kb.y-ka.y)*0.5f);
        dl->AddRectFilled(Point(ka.x,ka.y+1.5f),Point(kb.x,kb.y+2.5f),fade_color(theme.shadow,0.42f),kr);
        draw_gradient_rounded_rect(dl,ka,kb,rgba(255,255,255,255),rgba(238,245,255,252),kr);
        draw_glass_rim(dl,ka,kb,kr,rgba(255,255,255,255),fade_color(theme.shadow,0.20f),0.9f);
        dl->AddCircleFilled(Point(cx-knob_r*0.26f,cy-knob_r*0.30f),2.0f,fade_color(rgba(255,255,255,255),0.92f),10);
        widgets::SameLine(0,10.f);widgets::AlignTextToFramePadding();widgets::TextUnformatted(label_text);
        return pressed;
    }
    static std::string first_glyph(const std::string& text) {
        if(text.empty())return "?";
        const unsigned char c=static_cast<unsigned char>(text[0]);
        std::size_t n=(c&0xF8u)==0xF0u?4:((c&0xF0u)==0xE0u?3:((c&0xE0u)==0xC0u?2:1));
        if(n>text.size())n=text.size();
        return text.substr(0,n);
    }
    void draw_avatar(Point pos,float size,const std::string& name,std::uint64_t id) const {
        static const Color colors[]={rgba(18,136,255,255),rgba(118,92,250,255),rgba(22,192,222,255),rgba(255,148,32,255),rgba(214,88,238,255)};
        auto* dl=widgets::GetWindowDrawList();
        const Color color=colors[id%5];
        const Point b(pos.x+size,pos.y+size);
        const float r=size*0.32f;
        dl->AddRectFilled(Point(pos.x,pos.y+1.5f),Point(b.x,b.y+2.8f),fade_color(color,0.28f),r+1.f);
        draw_gradient_rounded_rect(dl,pos,b,lerp_color(color,rgba(255,255,255,255),0.24f),
                                   fade_color(lerp_color(color,rgba(8,16,36,255),0.16f),0.90f),r,0,true);
        draw_fresnel_rim(dl,pos,b,r,rgba(255,255,255,190),rgba(255,255,255,52),rgba(255,255,255,110),0.95f);
        const Font* font=widgets::GetFont();if(!font)return;
        const std::string glyph=first_glyph(name);
        const float fs=size*0.42f;
        const Point ts=font->measure(fs,1000.f,0.f,glyph.c_str());
        dl->AddText(font,fs,Point(pos.x+(size-ts.x)*0.5f,pos.y+(size-ts.y)*0.5f),rgba(255,255,255,250),glyph.c_str());
    }
    void draw_brand_icon(Point pos,float size) const {
        draw_brand_icon_glass(widgets::GetWindowDrawList(),pos,size,theme);
    }
    void draw_glass_progress_bar(float ratio, float width, float height, const char* overlay) const {
        const float avail=widgets::GetContentRegionAvail().x;
        const float w=width<0.f?std::max(20.f,avail+width+1.f):(width==0.f?avail:width);
        const Point a=widgets::GetCursorScreenPos();
        const Point b(a.x+w,a.y+height);
        const float r=height*0.5f;
        auto* dl=widgets::GetWindowDrawList();
        draw_glass_well(dl,a,b,r,theme,0.f,false);
        const float clamped=std::clamp(ratio,0.f,1.f);
        if(clamped>0.005f) {
            const float fw=std::max(r*2.f,w*clamped);
            const Point fb(std::min(b.x,a.x+fw),b.y);
            draw_gradient_rounded_rect(dl,a,fb,lerp_color(theme.accent_hover,theme.info,0.38f),theme.accent,r,0,true);
            dl->AddLine(Point(a.x+r,a.y+1.0f),Point(std::max(a.x+r,fb.x-r),a.y+1.0f),
                        fade_color(rgba(255,255,255,255),0.65f),1.0f);
        }
        if(overlay&&*overlay&&widgets::GetFont()) {
            const Point ts=widgets::CalcTextSize(overlay);
            const Color text_col=(!theme.dark&&clamped>=0.45f)?rgba(255,255,255,248):theme.ink;
            dl->AddText(Point(a.x+(w-ts.x)*0.5f,a.y+(height-ts.y)*0.5f),text_col,overlay);
        }
        widgets::Dummy(Point(w,height));
    }

    // ---- Modal sheet chrome & transition -----------------------------------
    bool modal_sheet_header(const char* title, bool allow_close=true) {
        bool closed=false;
        const float avail=widgets::GetContentRegionAvail().x;
        const float btn_sz=26.f;
        const Point start=widgets::GetCursorScreenPos();
        const Font* font=widgets::GetFont();
        const float fs=widgets::GetFontSize()*1.08f;
        if(font) {
            widgets::GetWindowDrawList()->AddText(font,fs,Point(start.x,start.y+(btn_sz-fs)*0.5f),theme.ink,title);
        }
        widgets::Dummy(Point(std::max(1.f,avail-(allow_close?btn_sz+8.f:0.f)),btn_sz));
        if(allow_close) {
            widgets::SameLine(0,8.f);
            closed=icon_button(NavIcon::Close,"关闭",title,btn_sz);
        }
        const Point sep=widgets::GetCursorScreenPos();
        widgets::GetWindowDrawList()->AddLine(Point(sep.x,sep.y+1.f),Point(sep.x+avail,sep.y+1.f),
                                            fade_color(theme.separator,0.65f),1.f);
        widgets::Dummy(Point(0,5.f));
        return closed;
    }
    void begin_modal() {
        modal.start(0,1,now,std::chrono::duration<double>(motion.modal),Easing::LiquidSpring,reduced_motion);
    }
    float modal_progress() { return static_cast<float>(modal.update(now,reduced_motion)); }
    float modal_alpha() { return std::clamp(modal_progress(),0.f,1.f); }
    void constrain_modal(float desired_width) {
        const Point available=widgets::GetMainViewport()->WorkSize;
        const float max_width=std::max(1.f,available.x-layout.modal_viewport_margin*2.f);
        const float max_height=std::max(1.f,available.y-layout.modal_viewport_margin*2.f);
        const float width=std::min(desired_width,max_width);
        widgets::SetNextWindowSize(Point(width,0),widgets::Cond_Always);
        widgets::SetNextWindowSizeConstraints(Point(std::min(layout.modal_min_width,max_width),0),Point(max_width,max_height));
    }
    void clamp_modal_to_viewport() {
        const Viewport* viewport=widgets::GetMainViewport();
        const Point pos=widgets::GetWindowPos();
        const Point size=widgets::GetWindowSize();
        const float min_x=viewport->WorkPos.x;
        const float min_y=viewport->WorkPos.y;
        const float max_x=std::max(min_x,viewport->WorkPos.x+viewport->WorkSize.x-size.x);
        const float max_y=std::max(min_y,viewport->WorkPos.y+viewport->WorkSize.y-size.y);
        const Point clamped(std::clamp(pos.x,min_x,max_x),std::clamp(pos.y,min_y,max_y));
        if(clamped.x!=pos.x||clamped.y!=pos.y)widgets::SetWindowPos(clamped);
        draw_glass_modal_chrome(widgets::GetWindowDrawList(),clamped,size,layout.popup_rounding,theme);
    }
    float modal_body_height(float desired) const {
        const Point available=widgets::GetMainViewport()->WorkSize;
        const float usable=available.y-layout.modal_viewport_margin*2.f;
        const float max_body=std::max(1.f,
                                      usable*layout.modal_body_max_ratio-layout.modal_chrome_height);
        return std::min(desired,max_body);
    }
    void begin_modal_body(float height) {
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild("##弹窗正文",Point(0,height),false);
    }
    float confirmation_width(float content,float limit) const {
        const float room=widgets::GetMainViewport()->WorkSize.x-layout.confirm_viewport_margin*2.f;
        return std::max(1.f,std::min(room,std::clamp(content+layout.confirm_padding*2.f,layout.confirm_min_width,limit)));
    }
    void constrain_confirmation(float content,float limit,float progress) {
        const auto available=widgets::GetMainViewport()->WorkSize;
        const float width=confirmation_width(content,limit);
        widgets::SetNextWindowSize(Point(width,0),widgets::Cond_Always);
        widgets::SetNextWindowSizeConstraints(Point(width,0),Point(width,std::max(1.f,available.y-layout.confirm_viewport_margin*2.f)));
        apply_modal_offset(progress);
    }
    void begin_confirmation_body() {
        const float usable=widgets::GetMainViewport()->WorkSize.y-layout.confirm_viewport_margin*2.f;
        const float chrome=38.f+layout.confirm_padding*2.f+layout.button_height_large+widgets::GetStyle().ItemSpacing.y*3.f+4.f;
        widgets::SetNextWindowSizeConstraints(Point(0,0),Point(FLT_MAX,std::max(1.f,usable-chrome)));
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild("##确认正文",Point(widgets::GetContentRegionAvail().x,0),widgets::ChildFlags_AutoResizeY|widgets::ChildFlags_AlwaysAutoResize);
    }
    float confirmation_buttons(const char* first,const char* second=nullptr) const {
        widgets::PushStyleColor(widgets::Col_Separator,tone(fade_color(theme.separator,0.65f)));
        widgets::Separator();
        widgets::PopStyleColor();
        const float avail=widgets::GetContentRegionAvail().x;
        const float gap=second?layout.confirm_footer_gap:0.f;
        const int count=second?2:1;
        const float text_width=std::max(widgets::CalcTextSize(first).x,second?widgets::CalcTextSize(second).x:0.f);
        const float preferred=std::max(layout.confirm_button_min,text_width+widgets::GetStyle().FramePadding.x*2.f);
        const float width=std::max(1.f,std::min(preferred,(avail-gap)/count));
        widgets::SetCursorPosX(widgets::GetCursorPosX()+std::max(0.f,(avail-width*count-gap)*0.5f));
        return width;
    }
    float confirmation_buttons_3(const char* first,const char* second,const char* third) const {
        widgets::PushStyleColor(widgets::Col_Separator,tone(fade_color(theme.separator,0.65f)));
        widgets::Separator();
        widgets::PopStyleColor();
        const float avail=widgets::GetContentRegionAvail().x;
        const float gap=layout.confirm_footer_gap;
        const float text_width=std::max({widgets::CalcTextSize(first).x,widgets::CalcTextSize(second).x,widgets::CalcTextSize(third).x});
        const float preferred=std::max(layout.confirm_button_min,text_width+widgets::GetStyle().FramePadding.x*2.f);
        const float width=std::max(1.f,std::min(preferred,(avail-gap*2.f)/3.f));
        widgets::SetCursorPosX(widgets::GetCursorPosX()+std::max(0.f,(avail-width*3.f-gap*2.f)*0.5f));
        return width;
    }
    void confirmation_note(const char* text,Color color) const {
        widgets::PushStyleColor(widgets::Col_Text,tone(color));
        widgets::TextWrapped("%s",text);
        widgets::PopStyleColor();
    }
    void end_modal_body() { widgets::EndChild(); widgets::PopStyleColor(); }
    // Two footer buttons share the row, so a long label can never push the
    // second button outside a narrow popup.
    float footer_pair_width(float desired) const {
        const float usable=std::max(1.f,widgets::GetContentRegionAvail().x-layout.item_spacing);
        return std::max(56.f,std::min(desired,usable*0.5f));
    }
    // Slide the popup up into place. The popup is always placed by the pivot,
    // so the resting position is the viewport centre and the animation cannot
    // The animated offset is relative to the current center on every frame.
    void apply_modal_offset(float alpha) {
        const float offset=(1.f-alpha)*static_cast<float>(motion.modal_slide);
        const Point center=widgets::GetMainViewport()->GetCenter();
        widgets::SetNextWindowPos(Point(center.x,center.y+offset),widgets::Cond_Always,Point(0.5f,0.5f));
    }

    void label(const char* text) { widgets::TextColored(tone(theme.muted),"%s",text); }
    void label(const std::string& text) { widgets::TextColored(tone(theme.muted),"%s",text.c_str()); }

    // Keep serial diagnostics within their parent and reserve room for the form
    // or terminal. The non-interactive preview does not enter keyboard navigation.
    void serial_error(const char* id, const std::string& text) {
        const float width=std::max(1.f,widgets::GetContentRegionAvail().x);
        const float line=widgets::GetTextLineHeight();
        const float text_height=widgets::CalcTextSize(text.c_str(),nullptr,false,width).y;
        const float height=std::min(text_height,line*3.f);
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(0,0));
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild(id,Point(width,std::max(1.f,height)),false,widgets::WindowFlags_NoNav);
        widgets::PushStyleColor(widgets::Col_Text,tone(theme.danger));
        widgets::PushTextWrapPos(widgets::GetCursorPosX()+std::max(1.f,widgets::GetContentRegionAvail().x));
        widgets::TextUnformatted(text.c_str());
        widgets::PopTextWrapPos();
        widgets::PopStyleColor();
        widgets::EndChild();
        widgets::PopStyleColor();
        widgets::PopStyleVar();
    }

    // ---- Terminal colours --------------------------------------------------
    Color term_color(const app::TerminalColor& c, bool foreground) const {
        if(c.kind==app::ColorKind::Default) return foreground?theme.terminal_fg:theme.terminal_bg;
        if(c.kind==app::ColorKind::TrueColor) return rgba(c.red,c.green,c.blue,255);
        unsigned i=c.index;
        if(i<16) return theme.ansi[i];
        if(i>=232) { unsigned v=8+(i-232)*10; return rgba(v,v,v,255); }
        i-=16; auto channel=[](unsigned n){return n ? 55+n*40 : 0;};
        return rgba(channel(i/36),channel((i/6)%6),channel(i%6),255);
    }
    // Labels occupy a bounded left column so a field can never push its label
    // out of the modal, even at the minimum popup width.
    void field_row(const char* text) {
        widgets::AlignTextToFramePadding();
        label(text);
        const float label_column=std::clamp(widgets::GetContentRegionAvail().x*0.30f,88.f,126.f);
        if(widgets::CalcTextSize(text).x+widgets::GetStyle().ItemSpacing.x<label_column)
            widgets::SameLine(label_column);
    }
    void host_fields(bool connecting) {
        field_row("设备名称");
        begin_frame_widget("设备名称");widgets::SetNextItemWidth(-1);widgets::InputText("##设备名称",name.data(),name.size());end_frame_widget("设备名称");
        field_row("服务器地址");
        begin_frame_widget("服务器地址");widgets::SetNextItemWidth(-1);widgets::InputText("##服务器地址",host.data(),host.size());end_frame_widget("服务器地址");
        field_row("SSH 端口");
        begin_frame_widget("SSH 端口");widgets::SetNextItemWidth(std::min(layout.input_port_width,widgets::GetContentRegionAvail().x));widgets::InputInt("##SSH 端口",&port,0,0);end_frame_widget("SSH 端口");
        field_row("用户名");
        begin_frame_widget("用户名");widgets::SetNextItemWidth(-1);widgets::InputText("##用户名",user.data(),user.size());end_frame_widget("用户名");
        field_row("认证方式");
        begin_frame_widget("认证方式");widgets::SetNextItemWidth(-1);
        if(widgets::Combo("##认证方式",&auth,"密码\0私钥\0SSH 代理\0")) {discard_key_task();clear_connection_secret();form_error.clear();if(auth==1&&key[0])start_key_task(false,0);}
        end_frame_widget("认证方式");
        if(draft.auth=="keyboard-interactive") widgets::TextWrapped("原交互式认证已停用，请先编辑设备并保存新的认证方式，再连接。");
        if(auth==1) {
            field_row("私钥路径");
            widgets::TextWrapped("%s",key[0]?key.data():"尚未选择文件");
            widgets::BeginDisabled(static_cast<bool>(key_task));
            if(button("选择私钥文件",Point(0,layout.button_height_small),"选择私钥文件"))start_key_task(true,0);
            widgets::EndDisabled();
            if(key_task)widgets::TextUnformatted("正在选择或校验私钥文件…");
        }
        if(connecting&&!draft.id) {
            checkbox("保存到工作空间设备",&save_to_workspace,"保存到工作空间设备");
            widgets::TextWrapped("记忆口令需保存设备；否则仅连接。");
        }
        if(connecting&&auth>=0&&auth<2) {
            field_row("连接口令");
            begin_frame_widget("连接口令");widgets::SetNextItemWidth(-1);
            widgets::InputText("##连接口令",password.data(),password.size(),widgets::InputTextFlags_NoUndoRedo|
                (show_password?widgets::InputTextFlags_None:widgets::InputTextFlags_Password));
            end_frame_widget("连接口令");
            checkbox("显示口令明文",&show_password,"显示口令明文");
            if(draft.id&&has_saved_password)
                widgets::TextWrapped("此设备已有保存口令：选择记忆策略后，留空使用保存口令，输入新口令替换；保存口令不会回填显示。");
            field_row("记忆策略");
            begin_frame_widget("记忆策略");widgets::SetNextItemWidth(-1);
            if(widgets::Combo("##此设备记忆策略",&remember,"从不记忆\0仅本次运行\0加密储存连接口令\0"))form_error.clear();
            end_frame_widget("记忆策略");
            widgets::TextWrapped("口令不写入设备资料；仅本次运行在退出时清除。隐藏仅为掩码，并非加密。");
            if(!draft.id&&!save_to_workspace&&remember!=0)
                widgets::TextColored(tone(theme.warning),"请勾选保存到工作空间设备，或改为从不记忆。");
        }
        if(!connecting) {
            field_row("分组");
            begin_frame_widget("分组");widgets::SetNextItemWidth(-1);widgets::InputText("##分组",host_group.data(),host_group.size());end_frame_widget("分组");
            field_row("备注");
            begin_frame_widget("备注");widgets::SetNextItemWidth(-1);widgets::InputTextMultiline("##备注",note.data(),note.size(),Point(-1,layout.note_field_height));end_frame_widget("备注");
            label("设备记录不包含密码；连接时再输入。");
        }
        if(!form_error.empty()) widgets::TextColored(tone(theme.danger),"%s",form_error.c_str());
    }
    void serial_fields(const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb, bool connecting) {
        if(!connecting) {
            field_row("设备名称");
            widgets::SetNextItemWidth(-1); widgets::InputText("##设备名称",name.data(),name.size());
        }
        field_row("串口设备");
        widgets::SetNextItemWidth(-1); widgets::InputText("##串口路径",serial_port.data(),serial_port.size());
        widgets::PushStyleVar(widgets::StyleVar_PopupRounding,layout.menu_rounding);
        widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize,0.f);
        if(widgets::BeginCombo("可用设备", "选择设备")) {
            draw_glass_popup_chrome(widgets::GetWindowDrawList(),widgets::GetWindowPos(),widgets::GetWindowSize(),layout.menu_rounding,theme);
            for(const auto& device:m.serial_ports) {
                widgets::PushID(device.c_str());
                if(widgets::Selectable(device.c_str())) {
                    if(device.size()>=serial_port.size()) {serial_port.fill(0);form_error="串口设备路径过长，请手动填写。";}
                    else {copy(serial_port,device);form_error.clear();}
                }
                widgets::PopID();
            }
            widgets::EndCombo();
        }
        widgets::PopStyleVar(2);
        widgets::BeginDisabled(m.serial_ports_loading||!cb.serial_refresh);
        if(button("刷新设备列表",Point(0,layout.button_height_small),"刷新串口")) cb.serial_refresh();
        widgets::EndDisabled();
        if(m.serial_ports_loading) label("正在枚举设备…");
        if(!m.serial_ports_error.empty()) serial_error("##串口枚举错误",m.serial_ports_error);
        // Narrow windows fall back to one column and vertical scrolling.
        const int columns=widgets::GetContentRegionAvail().x>=360.f?2:1;
        if(widgets::BeginTable("##串口参数",columns,widgets::TableFlags_SizingStretchSame)) {
            widgets::TableNextColumn(); label("波特率"); widgets::SetNextItemWidth(-1); widgets::InputInt("##波特率",&serial_baud,0,0);
            widgets::TableNextColumn(); label("数据位"); int data_index=serial_data_bits-5;
            widgets::SetNextItemWidth(-1); if(widgets::Combo("##数据位",&data_index,"5\0 6\0 7\0 8\0")) serial_data_bits=data_index+5;
            widgets::TableNextColumn(); label("停止位"); int stop_index=serial_stop_bits-1;
            widgets::SetNextItemWidth(-1); if(widgets::Combo("##停止位",&stop_index,"1\0 2\0")) serial_stop_bits=stop_index+1;
            widgets::TableNextColumn(); label("校验"); widgets::SetNextItemWidth(-1); widgets::Combo("##校验",&serial_parity,"无\0偶校验\0奇校验\0");
            widgets::TableNextColumn(); label("流控"); widgets::SetNextItemWidth(-1); widgets::Combo("##流控",&serial_flow,"无\0软件 XON/XOFF\0硬件 RTS/CTS\0");
            widgets::EndTable();
        }
        widgets::PushStyleColor(widgets::Col_Text,tone(theme.warning));
        widgets::TextWrapped("打开串口可能改变 DTR/RTS 并复位连接设备。");
        widgets::PopStyleColor();
        if(!connecting) {
            field_row("分组");
            widgets::SetNextItemWidth(-1); widgets::InputText("##分组",host_group.data(),host_group.size());
            field_row("备注");
            widgets::InputTextMultiline("##备注",note.data(),note.size(),Point(-1,layout.note_field_height));
        }
        widgets::TextWrapped("设备不支持的串口配置组合将由后台报告。");
        if(!form_error.empty()) serial_error("##串口表单错误",form_error);
    }
    void dialogs(const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb) {
        if(edit_pending) {widgets::OpenPopup("设备资料");edit_pending=false;begin_modal();}
        if(connect_pending) {widgets::OpenPopup("连接到服务器");connect_pending=false;begin_modal();}
        if(delete_pending) {widgets::OpenPopup("删除设备？");delete_pending=false;begin_modal();}
        if(settings_pending) {widgets::OpenPopup("偏好设置");settings_pending=false;begin_modal();}
        if(close_pending) {widgets::OpenPopup("关闭会话？");close_pending=false;begin_modal();}
        if(paste_pending) {widgets::OpenPopup("确认粘贴到远端");paste_pending=false;begin_modal();}
        // Never replace another sheet (or its unsent text) with a background
        // authentication request. Look up the displayed pair on every frame;
        // clicking Submit must never answer a different request or session.
        std::erase_if(answered_prompts,[&](const auto& key){
            return std::none_of(m.sessions.begin(),m.sessions.end(),[&](const auto& s){
                return s.id==key.first&&s.password_request_id==key.second;
            });
        });
        if(!operation_pending&&!conflict_pending&&!widgets::IsPopupOpen(nullptr,widgets::PopupFlags_AnyPopup)) {
            if(m.trust && (trust_id!=m.trust->request_id||trust_session!=m.trust->session_id)) {
                trust_id=m.trust->request_id;trust_session=m.trust->session_id;
                widgets::OpenPopup("验证服务器身份");begin_modal();
            } else if(cb.answer_password&&cb.disconnect) {
                for(const auto& s:m.sessions)if(s.password_request_id&&!answered_prompts.contains({s.id,s.password_request_id})) {
                    password_session=s.id;password_id=s.password_request_id;clear_auth_secret();
                    widgets::OpenPopup("连接认证");begin_modal();break;
                }
            }
        }
        const int key_ready=poll_key_task();
        const float mp=modal_progress();
        const float a=std::clamp(mp,0.f,1.f);
        constexpr widgets::WindowFlags kSheetFlags=widgets::WindowFlags_AlwaysAutoResize|widgets::WindowFlags_NoMove|widgets::WindowFlags_NoTitleBar;
        // Modals read WindowRounding / WindowBorderSize (not PopupRounding).
        // Match our glass modal chrome radius exactly so no square corners leak.
        widgets::PushStyleVar(widgets::StyleVar_WindowRounding,layout.popup_rounding);
        widgets::PushStyleVar(widgets::StyleVar_WindowBorderSize,0.f);
        widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize,0.f);
        widgets::PushStyleVar(widgets::StyleVar_Alpha,a);
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(20.f,18.f));
        constrain_modal(layout.modal_width_device);
        apply_modal_offset(mp);
        if(widgets::BeginPopupModal("设备资料",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("设备资料")) {discard_key_task();widgets::CloseCurrentPopup();}
            widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(12.f,7.f));
            widgets::PushStyleVar(widgets::StyleVar_ItemSpacing,Point(10.f,7.f));
            begin_modal_body(modal_body_height(380));
            widgets::BeginDisabled(static_cast<bool>(key_task)||key_ready!=0);
            field_row("连接方式");
            widgets::SetNextItemWidth(std::min(180.f,widgets::GetContentRegionAvail().x));
            if(widgets::Combo("##设备连接方式",&connection_type,"SSH\0串口\0")) {discard_key_task();clear_connection_secret();form_error.clear();if(connection_type==0&&auth==1&&key[0])start_key_task(false,0);}
            if(connection_type==0) host_fields(false); else serial_fields(m,cb,false);
            widgets::EndDisabled();
            end_modal_body();
            widgets::PopStyleVar(2);
            const float footer=footer_pair_width(136);
            const bool save_clicked=button("保存设备",Point(footer,layout.button_height),"保存设备",ButtonKind::Primary);
            if((save_clicked||key_ready==1)&&valid()&&cb.save_host&&!key_task) {
                if(connection_type==0&&auth==1&&key_ready!=1) start_key_task(false,1);
                else {cb.save_host(form_host());widgets::CloseCurrentPopup();}
            }
            widgets::SameLine();if(button("取消",Point(footer,layout.button_height),"取消设备")) {discard_key_task();widgets::CloseCurrentPopup();}
            widgets::EndPopup();
        }
        constrain_modal(layout.modal_width_device);
        apply_modal_offset(mp);
        if(widgets::BeginPopupModal("连接到服务器",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("连接到服务器")) {discard_key_task();clear_connection_secret();widgets::CloseCurrentPopup();}
            widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(12.f,7.f));
            widgets::PushStyleVar(widgets::StyleVar_ItemSpacing,Point(10.f,7.f));
            begin_modal_body(modal_body_height(500));
            widgets::BeginDisabled(static_cast<bool>(key_task)||key_ready!=0);
            widgets::SetNextItemWidth(std::min(180.f,widgets::GetContentRegionAvail().x));
            if(widgets::Combo("连接方式",&connection_type,"SSH\0串口\0")) {discard_key_task();clear_connection_secret();form_error.clear();if(connection_type==0&&auth==1&&key[0])start_key_task(false,0);}
            if(connection_type==0) host_fields(true); else serial_fields(m,cb,true);
            widgets::EndDisabled();
            end_modal_body();
            widgets::PopStyleVar(2);
            const float footer=footer_pair_width(154);
            const bool connect_clicked=button(connection_type==0?"发起安全连接":"连接串口",Point(footer,layout.button_height),"发起安全连接",ButtonKind::Primary);
            if(connect_clicked&&connection_type==1) {
                if(!valid()) {}
                else if(!cb.serial_connect) form_error="串口连接功能尚不可用。";
                else {
                    net::SerialOptions options; options.port=serial_port.data(); options.baud=static_cast<unsigned>(serial_baud);
                    options.data_bits=static_cast<unsigned>(serial_data_bits); options.stop_bits=static_cast<unsigned>(serial_stop_bits);
                    options.parity=static_cast<net::SerialParity>(serial_parity); options.flow=static_cast<net::SerialFlow>(serial_flow);
                    cb.serial_connect(std::move(options)); widgets::CloseCurrentPopup();
                }
            }
            if(connection_type==0&&(connect_clicked||key_ready==2)&&valid()&&valid_connection()&&(cb.connect_saved||cb.connect)&&!key_task) {
                if(auth==1&&key_ready!=2) start_key_task(false,2);
                else {
                auto h=form_host();std::string secret(password.data());clear_connection_secret();
                const auto method=static_cast<app::AuthMethod>(auth);
                if(cb.connect_saved) {
                    app::ConnectRequest r; r.host=h;r.password=std::move(secret);r.key_path=key.data();r.method=method;
                    r.save_to_workspace=!h.id&&save_to_workspace;
                    r.policy=auth<2?static_cast<app::RememberPolicy>(remember):app::RememberPolicy::Never;
                    r.save_password=auth<2&&remember!=0&&!r.password.empty();
                    r.use_saved_password=auth<2&&h.id&&has_saved_password&&remember!=0&&r.password.empty();
                    cb.connect_saved(std::move(r));
                } else cb.connect(h,std::move(secret),key.data(),method);
                widgets::CloseCurrentPopup();
                }
            }
            widgets::SameLine();if(button("取消",Point(footer,layout.button_height),"取消连接")) {discard_key_task();clear_connection_secret();widgets::CloseCurrentPopup();}
            widgets::EndPopup();
        }
        widgets::PopStyleVar();
        const std::string close_text="确定关闭「"+close_title+"」的会话？";
        const char* close_note="关闭后连接和正在进行的传输将被取消。";
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(layout.confirm_padding,layout.confirm_padding));
        constrain_confirmation(std::max(widgets::CalcTextSize(close_text.c_str()).x,widgets::CalcTextSize(close_note).x),layout.modal_width_confirm,mp);
        if(widgets::BeginPopupModal("关闭会话？",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("关闭会话？")) {close_session=0;widgets::CloseCurrentPopup();}
            begin_confirmation_body();
            widgets::TextWrapped("%s",close_text.c_str());
            confirmation_note(close_note,theme.muted);
            end_modal_body();
            const float footer=confirmation_buttons("确认关闭","取消");
            if(button("确认关闭",Point(footer,layout.button_height),"确认关闭会话",ButtonKind::Danger)) {
                if(cb.disconnect) cb.disconnect(close_session);
                close_session=0; widgets::CloseCurrentPopup();
            }
            widgets::SameLine(0,layout.confirm_footer_gap);
            if(button("取消",Point(footer,layout.button_height),"取消关闭会话")) {close_session=0; widgets::CloseCurrentPopup();}
            widgets::EndPopup();
        }
        const std::string delete_text="从设备库删除「"+draft.name+"」？";
        const char* delete_note="此操作不可撤销；不会自动关闭已有会话。";
        constrain_confirmation(std::max(widgets::CalcTextSize(delete_text.c_str()).x,widgets::CalcTextSize(delete_note).x),layout.modal_width_confirm,mp);
        if(widgets::BeginPopupModal("删除设备？",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("删除设备？")) widgets::CloseCurrentPopup();
            begin_confirmation_body();
            widgets::TextWrapped("%s",delete_text.c_str());
            widgets::PushStyleColor(widgets::Col_Text,tone(theme.muted));
            widgets::TextWrapped("%s",delete_note);
            widgets::PopStyleColor();
            end_modal_body();
            const float footer=confirmation_buttons("确认删除","保留设备");
            if(button("确认删除",Point(footer,layout.button_height),"确认删除",ButtonKind::Danger)&&cb.delete_host) {cb.delete_host(draft.id);widgets::CloseCurrentPopup();}
            widgets::SameLine(0,layout.confirm_footer_gap);if(button("保留设备",Point(footer,layout.button_height),"保留设备"))widgets::CloseCurrentPopup();
            widgets::EndPopup();
        }
        widgets::PopStyleVar();
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(20.f,18.f));
        constrain_modal(layout.modal_width_settings);
        apply_modal_offset(mp);
        if(widgets::BeginPopupModal("偏好设置",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("偏好设置")) widgets::CloseCurrentPopup();
            begin_modal_body(modal_body_height(290));
            if(!version.empty())widgets::TextColored(tone(theme.muted),"JianSSH %s",version.c_str());
            auto s=m.settings;
            bool changed=false;
            label("交互");
            changed=toggle("减少动态效果",&s.reduced_motion,"减少动态效果")||changed;
            widgets::Spacing();widgets::Separator();widgets::Spacing();
            label("外观");
            static const char* theme_labels[]={"跟随系统","深色","浅色"};
            const int theme_choice=segmented("主题选择",theme_labels,3,static_cast<int>(s.theme));
            if(theme_choice>=0){s.theme=static_cast<app::ThemeMode>(theme_choice);changed=true;}
            if(changed&&cb.setting)cb.setting(s);
            {
                const std::string effective=std::string("当前外观：")+theme_mode_label(s.theme)+
                    (s.theme==app::ThemeMode::System ? (theme.dark?"（系统 · 深色）":"（系统 · 浅色）"):"");
                label(effective);
            }
            label("采用 Apple Liquid Glass 高通透光学折射质感、双角菲涅尔高光与液态果冻动画。");
            end_modal_body();
            if(button("完成",Point(108,layout.button_height),"完成设置",ButtonKind::Primary))widgets::CloseCurrentPopup();
            widgets::EndPopup();
        }
        widgets::PopStyleVar();
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(layout.confirm_padding,layout.confirm_padding));
        constrain_confirmation(paste_error.empty()?420.f:widgets::CalcTextSize(paste_error.c_str()).x,layout.modal_width_paste,mp);
        if(widgets::BeginPopupModal("确认粘贴到远端",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("确认粘贴到远端")) {clear_paste();restore_terminal_focus=true;widgets::CloseCurrentPopup();}
            auto target=paste_terminal.lock();
            const app::SessionView* target_session=nullptr;
            for(const auto& s:m.sessions)if(s.id==paste_session&&s.connected&&s.terminal==target)target_session=&s;
            begin_confirmation_body();
            if(!paste_error.empty())widgets::TextWrapped("%s",paste_error.c_str());
            else {
                widgets::TextWrapped("目标：%s",target_session?target_session->title.c_str():"原会话已断开或关闭");
                const auto lines=1+std::count(paste_text.begin(),paste_text.end(),'\n');
                widgets::Text("%zu 字节 / %zu 行 · 上限 64 千字节",paste_text.size(),static_cast<std::size_t>(lines));
                widgets::PushStyleColor(widgets::Col_Text,tone(theme.warning));
                widgets::TextWrapped("换行可能立即执行命令。请检查来源及全部内容。");
                widgets::PopStyleColor();
                const float preview_width=widgets::GetContentRegionAvail().x;
                const float preview_cap=std::max(54.f,std::min(layout.paste_preview_height,widgets::GetMainViewport()->WorkSize.y*0.30f));
                const float preview_height=std::clamp(static_cast<float>(lines)*widgets::GetTextLineHeight()+18.f+widgets::GetStyle().ScrollbarSize,48.f,preview_cap);
                const Point pp=widgets::GetCursorScreenPos();
                draw_glass_well(widgets::GetWindowDrawList(),pp,Point(pp.x+preview_width,pp.y+preview_height),14.f,theme);
                widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
                widgets::BeginChild("粘贴预览",Point(preview_width,preview_height),widgets::ChildFlags_AlwaysUseWindowPadding,widgets::WindowFlags_HorizontalScrollbar);
                widgets::TextUnformatted(paste_text.data(),paste_text.data()+paste_text.size());
                widgets::EndChild();
                widgets::PopStyleColor();
                widgets::TextWrapped("仅预览，不会自动发送；确认后向原目标提交一次。");
            }
            end_modal_body();
            const bool show_send=paste_error.empty();
            const float footer=show_send?confirmation_buttons("确认，发送一次","取消，不发送"):confirmation_buttons("关闭");
            if(show_send) {
                widgets::BeginDisabled(!target_session||!target);
                if(button("确认，发送一次",Point(footer,layout.button_height),"确认发送",ButtonKind::Danger)) {
                    // Clear retained payload before sending: no retry or double-submit.
                    auto payload=std::move(paste_text); clear_paste();
                    try { target->write_utf8(payload); }
                    catch(const std::exception& e) { paste_error=e.what(); }
                    wipe(payload.data(),payload.size());
                    if(paste_error.empty()){restore_terminal_focus=true;widgets::CloseCurrentPopup();}
                }
                widgets::EndDisabled();widgets::SameLine(0,layout.confirm_footer_gap);
            }
            if(button(show_send?"取消，不发送":"关闭",Point(footer,layout.button_height),"取消粘贴")) {clear_paste();restore_terminal_focus=true;widgets::CloseCurrentPopup();}
            widgets::EndPopup();
        }
        constrain_confirmation(360.f,layout.modal_width_confirm,mp);
        if(widgets::BeginPopupModal("连接认证",nullptr,kSheetFlags)) {
            const auto target=std::find_if(m.sessions.begin(),m.sessions.end(),[&](const auto& s){
                return s.id==password_session&&s.password_request_id==password_id;
            });
            if(target==m.sessions.end()||!cb.answer_password||!cb.disconnect) {
                clear_auth_secret();widgets::CloseCurrentPopup();
            } else {
                clamp_modal_to_viewport();
                const bool cancel_header=modal_sheet_header("连接认证");
                const bool appearing=widgets::IsWindowAppearing();
                begin_confirmation_body();
                widgets::TextWrapped("会话：%s",target->title.c_str());
                widgets::TextWrapped("目标：%s",target->auth_target.c_str());
                confirmation_note(target->status.c_str(),theme.muted);
                label(target->key_passphrase?"私钥口令（未加密可留空）":"密码");
                // A fresh widget ID prevents the input selection state from
                // being reused by the next challenge, even on the same tab.
                widgets::PushID(std::to_string(password_id).c_str());
                begin_frame_widget("认证口令");widgets::SetNextItemWidth(-1);
                if(appearing)widgets::SetKeyboardFocusHere();
                const bool enter=widgets::InputText("##认证口令",auth_secret.data(),auth_secret.size(),
                    widgets::InputTextFlags_Password|widgets::InputTextFlags_NoUndoRedo|widgets::InputTextFlags_EnterReturnsTrue);
                end_frame_widget("认证口令");widgets::PopID();
                end_modal_body();
                const bool can_submit=auth_secret[0]||target->key_passphrase;
                const float footer=confirmation_buttons("继续认证","取消连接");
                widgets::BeginDisabled(!can_submit);
                const bool submit=button("继续认证",Point(footer,layout.button_height_large),"继续认证",ButtonKind::Primary);
                widgets::EndDisabled();widgets::SameLine(0,layout.confirm_footer_gap);
                const bool cancel=button("取消连接",Point(footer,layout.button_height_large),"取消认证")||cancel_header||widgets::IsKeyPressed(widgets::Key_Escape,false);
                if(cancel||(can_submit&&(submit||enter))) {
                    answered_prompts.emplace(password_session,password_id);
                    std::string secret;
                    if(!cancel)secret.assign(auth_secret.data());
                    clear_auth_secret();widgets::CloseCurrentPopup();
                    if(cancel)cb.disconnect(password_session);
                    else cb.answer_password(password_session,password_id,std::move(secret));
                }
            }
            widgets::EndPopup();
        }
        const bool matching_trust=m.trust&&m.trust->session_id==trust_session&&m.trust->request_id==trust_id;
        constrain_confirmation(matching_trust?std::max(360.f,widgets::CalcTextSize(m.trust->fingerprint.c_str()).x):200.f,layout.modal_width_trust,mp);
        if(widgets::BeginPopupModal("验证服务器身份",nullptr,kSheetFlags)) {
            clamp_modal_to_viewport();
            modal_sheet_header("验证服务器身份",false);
            begin_confirmation_body();
            if(matching_trust) {
                const auto& t=*m.trust;
                widgets::PushStyleColor(widgets::Col_Text,tone(theme.warning));
                widgets::TextWrapped("%s",t.mismatch?"警告：服务器密钥与已保存记录不一致":"首次连接 · 请独立核对服务器指纹");
                widgets::PopStyleColor();
                widgets::TextWrapped("%s:%d  /  %s",t.host.c_str(),t.port,t.algorithm.c_str());
                widgets::Separator();widgets::TextWrapped("%s",t.fingerprint.c_str());widgets::Separator();
                widgets::TextWrapped("首次信任无法自动证明服务器身份。请通过管理员或其他可信渠道核对完整 SHA-256 指纹，陌生指纹可能代表中间人攻击。");
                if(t.mismatch)widgets::TextWrapped("为保护连接，本界面不允许绕过密钥不匹配。请取消后由可信渠道调查密钥变更。");
            } else label("验证请求已结束。");
            end_modal_body();
            if(matching_trust) {
                const auto& t=*m.trust;
                const float footer=t.mismatch?confirmation_buttons("拒绝连接"):confirmation_buttons("核对后信任","拒绝连接");
                if(!t.mismatch) {
                    if(button("核对后信任",Point(footer,layout.button_height_large),"信任并继续",ButtonKind::Primary)&&cb.trust) {cb.trust(t.session_id,t.request_id,true);widgets::CloseCurrentPopup();}
                    widgets::SameLine(0,layout.confirm_footer_gap);
                }
                if(button("拒绝连接",Point(footer,layout.button_height_large),"拒绝连接")&&cb.trust){cb.trust(t.session_id,t.request_id,false);widgets::CloseCurrentPopup();}
            } else {
                widgets::CloseCurrentPopup();
            }
            widgets::EndPopup();
        }
        widgets::PopStyleVar(5);
        if(!widgets::IsPopupOpen("连接到服务器"))clear_connection_secret();
        if(!widgets::IsPopupOpen("连接到服务器")&&!widgets::IsPopupOpen("设备资料"))discard_key_task();
    }
    static std::string file_size(std::uint64_t value) {
        if(value<1024)return std::to_string(value)+" B";
        double size=static_cast<double>(value);
        const char* units[]={"B","KiB","MiB","GiB","TiB","PiB","EiB"};
        int unit=0;
        while(size>=1024&&unit<6){size/=1024;++unit;}
        char text[48];std::snprintf(text,sizeof(text),"%.1f %s",size,units[unit]);return text;
    }
    static std::string file_time(std::int64_t value) {
        if(!value)return "—";
        const auto t=static_cast<std::time_t>(value);
        char out[32];const auto* tm=std::localtime(&t);
        return tm&&std::strftime(out,sizeof(out),"%Y-%m-%d %H:%M",tm)?out:"—";
    }
    static std::string fold_ascii(std::string text) {
        for(char& c:text)if(c>='A'&&c<='Z')c+=('a'-'A');
        return text;
    }
    static std::string show_filename(std::string text) {
        for(char& c:text)if(static_cast<unsigned char>(c)<32||c==127)c='?';
        return text;
    }
    static std::string file_leaf(const std::string& path,bool remote) {
        const auto pos=app::windows_file_path(remote)?path.find_last_of("\\/"):path.rfind('/');
        return pos==std::string::npos?path:path.substr(pos+1);
    }
    static bool same_leaf_name(std::string_view a,std::string_view b,bool remote) {
        if(app::windows_file_path(remote)) return fold_ascii(std::string(a))==fold_ascii(std::string(b));
        return a==b;
    }
    static std::string truncate_utf8_bytes(std::string_view text,std::size_t max_bytes) {
        if(text.size()<=max_bytes) return std::string(text);
        std::size_t n=max_bytes;
        while(n>0&&(static_cast<unsigned char>(text[n])&0xC0u)==0x80u) --n;
        return std::string(text.substr(0,n));
    }
    static const app::FilePane* find_pane(const app::WorkspaceModel& m,std::uint64_t session_id,bool remote) {
        for(const auto& p:m.file_panes)if(p.session_id==session_id&&p.remote==remote)return &p;
        return nullptr;
    }
    static const app::FileEntry* find_entry(const app::FilePane* pane,std::string_view name,bool remote) {
        if(!pane)return nullptr;
        for(const auto& e:pane->entries)if(same_leaf_name(e.name,name,remote))return &e;
        return nullptr;
    }
    static bool has_active_transfer(const app::WorkspaceModel& m,std::uint64_t session_id,bool upload,const std::string& dest) {
        return std::any_of(m.transfers.begin(),m.transfers.end(),[&](const auto& t){
            return t.session_id==session_id&&t.upload==upload&&app::transfer_active(t.state)&&t.destination==dest;
        });
    }
    static bool has_unlisted_completed_transfer(const app::WorkspaceModel& m,const app::FilePane* target_pane,
                                                std::uint64_t session_id,bool target_remote,
                                                const std::string& target_dir,const std::string& dest) {
        if(target_pane&&!target_pane->loading&&target_pane->path==target_dir) return false;
        return std::any_of(m.transfers.begin(),m.transfers.end(),[&](const auto& t){
            return t.session_id==session_id&&t.upload==target_remote&&
                   t.state==app::TransferState::Completed&&t.destination==dest;
        });
    }
    static bool is_candidate_name_taken(std::uint64_t session_id,bool target_remote,const std::string& target_dir,
                                        std::string_view candidate_name,const app::WorkspaceModel& m,
                                        const std::set<std::string>& extra_reserved) {
        for(const auto& r:extra_reserved)if(same_leaf_name(r,candidate_name,target_remote))return true;
        const auto* target_pane=find_pane(m,session_id,target_remote);
        if(target_pane&&!target_pane->path.empty()&&target_pane->path==target_dir&&
           find_entry(target_pane,candidate_name,target_remote)!=nullptr) return true;
        const std::string dest=app::file_child(target_dir,std::string(candidate_name),target_remote);
        if(has_active_transfer(m,session_id,target_remote,dest)) return true;
        if(has_unlisted_completed_transfer(m,target_pane,session_id,target_remote,target_dir,dest)) return true;
        return false;
    }
    static std::string suggest_unique_name(std::uint64_t session_id,bool target_remote,const std::string& target_dir,
                                           const std::string& original_name,const app::WorkspaceModel& m,
                                           const std::set<std::string>& extra_reserved={}) {
        std::string stem=original_name,ext;
        const std::string lower=fold_ascii(original_name);
        static constexpr const char* kCompoundExts[]={".tar.gz",".tar.xz",".tar.bz2",".tar.zst",".tar.lz4"};
        bool split_done=false;
        for(const char* ce:kCompoundExts) {
            const std::size_t ce_len=std::strlen(ce);
            if(original_name.size()>ce_len&&lower.compare(lower.size()-ce_len,ce_len,ce)==0) {
                stem=original_name.substr(0,original_name.size()-ce_len);
                ext=original_name.substr(original_name.size()-ce_len);
                split_done=true;
                break;
            }
        }
        if(!split_done) {
            const auto dot=original_name.rfind('.');
            if(dot!=std::string::npos&&dot>0&&dot+1<original_name.size()) {
                stem=original_name.substr(0,dot);
                ext=original_name.substr(dot);
            }
        }
        // Strip an existing " (<digits>)" suffix so repeated saves increment cleanly.
        if(stem.size()>=4&&stem.back()==')') {
            const auto open=stem.rfind(" (");
            if(open!=std::string::npos&&open>0&&open+2<stem.size()-1) {
                bool digits=true;
                for(std::size_t i=open+2;i+1<stem.size();++i)
                    if(stem[i]<'0'||stem[i]>'9'){digits=false;break;}
                if(digits) stem.erase(open);
            }
        }
        const bool win=app::windows_file_path(target_remote);
        constexpr std::size_t kMaxLeafBytes=255;
        for(unsigned idx=1;idx<=9999;++idx) {
            const std::string suffix=" ("+std::to_string(idx)+")"+ext;
            const std::size_t budget=suffix.size()<kMaxLeafBytes?kMaxLeafBytes-suffix.size():0;
            std::string base=truncate_utf8_bytes(stem,budget);
            if(base.empty()&&budget>=1) base="file";
            std::string candidate=base+suffix;
            if(app::valid_file_leaf(candidate,win)&&
               !same_leaf_name(candidate,original_name,target_remote)&&
               !is_candidate_name_taken(session_id,target_remote,target_dir,candidate,m,extra_reserved)) {
                return candidate;
            }
        }
        return stem+" (1)"+ext;
    }
    static bool submit_transfer(const app::WorkspaceCallbacks& cb,std::uint64_t session_id,bool upload,
                                std::string source,std::string destination,bool overwrite) {
        if(cb.file_transfer_ex) return cb.file_transfer_ex(session_id,upload,std::move(source),std::move(destination),overwrite);
        if(!overwrite&&cb.file_transfer) return cb.file_transfer(session_id,upload,std::move(source),std::move(destination));
        return false;
    }
    void refresh_conflict_meta(PendingConflict& c,const app::WorkspaceModel& m) {
        if(!c.has_source_meta) {
            const auto* sp=find_pane(m,c.session_id,!c.upload);
            const std::string src_dir=app::file_parent(c.source_path,!c.upload);
            if(sp&&sp->path==src_dir) {
                if(const auto* se=find_entry(sp,file_leaf(c.source_path,!c.upload),!c.upload);se&&se->regular) {
                    c.has_source_meta=true;c.source_size=se->size;c.source_mtime=se->mtime;
                }
            }
        }
        const auto* dp=find_pane(m,c.session_id,c.upload);
        if(dp&&dp->path==c.target_dir) {
            if(const auto* de=find_entry(dp,c.conflict_name,c.upload)) {
                c.target_non_regular=!de->regular;
                if(de->regular){c.has_target_meta=true;c.target_size=de->size;c.target_mtime=de->mtime;}
            }
        }
    }
    void prepare_front_conflict(const app::WorkspaceModel& m,const std::set<std::string>& extra_reserved={}) {
        if(pending_conflicts.empty()) return;
        auto& front=pending_conflicts.front();
        refresh_conflict_meta(front,m);
        copy(conflict_save_as,suggest_unique_name(front.session_id,front.upload,front.target_dir,front.conflict_name,m,extra_reserved));
    }
    void enqueue_conflict(PendingConflict c,const app::WorkspaceModel& m) {
        const bool dup=std::any_of(pending_conflicts.begin(),pending_conflicts.end(),[&](const auto& item){
            return item.session_id==c.session_id&&item.upload==c.upload&&item.source_path==c.source_path&&
                   item.target_dir==c.target_dir&&same_leaf_name(item.conflict_name,c.conflict_name,c.upload);
        });
        if(dup) return;
        const bool was_empty=pending_conflicts.empty();
        refresh_conflict_meta(c,m);
        pending_conflicts.push_back(std::move(c));
        if(was_empty) {
            conflict_batch_total=1;
            conflict_apply_all=false;
            prepare_front_conflict(m);
            conflict_pending=true;
        } else {
            ++conflict_batch_total;
            if(!widgets::IsPopupOpen("目标文件已存在")) conflict_pending=true;
        }
    }
    PendingConflict conflict_from_task(const app::TransferTask& t,const app::WorkspaceModel& m) {
        PendingConflict c;
        c.session_id=t.session_id;
        c.upload=t.upload;
        c.source_path=t.source;
        c.target_dir=app::file_parent(t.destination,t.upload);
        c.conflict_name=file_leaf(t.destination,t.upload);
        c.target_non_regular=t.error.find("目录")!=std::string::npos||
                             t.error.find("不是普通文件")!=std::string::npos||
                             t.error.find("重解析点")!=std::string::npos;
        refresh_conflict_meta(c,m);
        return c;
    }
    void watch_transfer_conflicts(const app::WorkspaceModel& m) {
        std::erase_if(prompted_conflict_transfers,[&](std::uint64_t id){
            return std::none_of(m.transfers.begin(),m.transfers.end(),[id](const auto& t){return t.id==id;});
        });
        const bool had_front=!pending_conflicts.empty();
        const std::string prev_src=had_front?pending_conflicts.front().source_path:std::string{};
        std::erase_if(pending_conflicts,[&](const PendingConflict& c){
            return std::none_of(m.sessions.begin(),m.sessions.end(),[&](const auto& s){return s.id==c.session_id&&s.connected;});
        });
        if(pending_conflicts.empty()) {
            conflict_batch_total=0;
            conflict_apply_all=false;
            conflict_pending=false;
        } else if(had_front&&pending_conflicts.front().source_path!=prev_src) {
            prepare_front_conflict(m);
        }
        for(const auto& t:m.transfers) {
            if(t.state!=app::TransferState::Failed||!t.conflict) continue;
            if(prompted_conflict_transfers.contains(t.id)) continue;
            prompted_conflict_transfers.insert(t.id);
            const bool session_ok=std::any_of(m.sessions.begin(),m.sessions.end(),[&](const auto& s){return s.id==t.session_id&&s.connected;});
            if(session_ok) enqueue_conflict(conflict_from_task(t,m),m);
        }
    }
    void set_session_transfer_feedback(std::uint64_t session_id,bool upload,std::string message) {
        if(auto it=browsers.find(session_id);it!=browsers.end())
            it->second.panes[upload?0:1].transfer_feedback=std::move(message);
    }
    void request_transfers(std::uint64_t session_id,bool upload,const std::string& source_dir,
                           const std::string& target_dir,const std::vector<std::string>& names,
                           BrowserPane& b,const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb) {
        if(names.empty()) return;
        const bool source_remote=!upload;
        const bool target_remote=upload;
        const auto* src_pane=find_pane(m,session_id,source_remote);
        const auto* dst_pane=find_pane(m,session_id,target_remote);
        const bool dst_listed=dst_pane&&!dst_pane->loading&&dst_pane->path==target_dir;
        int added=0,conflicts=0,rejected=0;
        for(const auto& name:names) {
            const std::string src_path=app::file_child(source_dir,name,source_remote);
            const std::string dst_path=app::file_child(target_dir,name,target_remote);
            if(has_active_transfer(m,session_id,upload,dst_path)) {
                ++rejected;
                continue;
            }
            const app::FileEntry* dst_entry=dst_listed?find_entry(dst_pane,name,target_remote):nullptr;
            const bool exists=dst_entry!=nullptr||
                              has_unlisted_completed_transfer(m,dst_pane,session_id,target_remote,target_dir,dst_path);
            if(exists) {
                PendingConflict pc;
                pc.session_id=session_id;
                pc.upload=upload;
                pc.source_path=src_path;
                pc.target_dir=target_dir;
                pc.conflict_name=dst_entry?dst_entry->name:name;
                if(src_pane&&src_pane->path==source_dir) {
                    if(const auto* se=find_entry(src_pane,name,source_remote);se&&se->regular) {
                        pc.has_source_meta=true;pc.source_size=se->size;pc.source_mtime=se->mtime;
                    }
                }
                if(dst_entry) {
                    pc.target_non_regular=!dst_entry->regular;
                    if(dst_entry->regular){pc.has_target_meta=true;pc.target_size=dst_entry->size;pc.target_mtime=dst_entry->mtime;}
                }
                enqueue_conflict(std::move(pc),m);
                ++conflicts;
            } else if(submit_transfer(cb,session_id,upload,src_path,dst_path,false)) {
                ++added;
            } else {
                ++rejected;
            }
        }
        if(names.size()==1) {
            if(conflicts) b.transfer_feedback="目标已存在同名文件，请选择覆盖或另存为";
            else if(added) b.transfer_feedback="已加入传输队列";
            else b.transfer_feedback="未加入队列：可能已在队列中或队列已满";
        } else {
            b.transfer_feedback="已入队 "+std::to_string(added)+" / "+std::to_string(names.size())+" 个文件";
            if(conflicts) b.transfer_feedback+="（"+std::to_string(conflicts)+" 个同名待确认）";
            if(rejected) b.transfer_feedback+="（"+std::to_string(rejected)+" 个重复或已满）";
        }
    }
    struct DraggedFile {
        std::uint64_t session{}; bool remote=false;
        std::string name, dir;
    } dragged_file;
    void file_drop_target(std::uint64_t session,bool target_remote,const std::string& target_dir,BrowserPane& b,
                          const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb) {
        if(!widgets::BeginDragDropTarget())return;
        const auto& drag=dragged_file;
        if(drag.session==session&&drag.remote!=target_remote&&(cb.file_transfer_ex||cb.file_transfer)&&
           app::valid_file_leaf(drag.name,app::windows_file_path(target_remote))) {
            if(const auto* payload=widgets::AcceptDragDropPayload("JIANSSH_FILE");payload&&payload->IsDelivery())
                request_transfers(session,!drag.remote,drag.dir,target_dir,{drag.name},b,m,cb);
        }
        widgets::EndDragDropTarget();
    }
    void feature_dialogs(const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb) {
        if(operation_pending){operation_pending=false;widgets::OpenPopup("确认文件操作");begin_modal();}
        else if(conflict_pending&&!pending_conflicts.empty()&&!widgets::IsPopupOpen("确认文件操作")){
            conflict_pending=false;widgets::OpenPopup("目标文件已存在");begin_modal();
        }
        const float mp=modal_progress();
        const float a=std::clamp(mp,0.f,1.f);
        constexpr widgets::WindowFlags kConfirmFlags=widgets::WindowFlags_AlwaysAutoResize|widgets::WindowFlags_NoMove|widgets::WindowFlags_NoTitleBar;
        widgets::PushStyleVar(widgets::StyleVar_WindowRounding,layout.popup_rounding);
        widgets::PushStyleVar(widgets::StyleVar_WindowBorderSize,0.f);
        widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize,0.f);
        widgets::PushStyleVar(widgets::StyleVar_Alpha,a);
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(layout.confirm_padding,layout.confirm_padding));
        const bool deleting=operation.operation==app::FileOperation::Delete;
        const char* delete_file_note="永久删除选中的文件或链接，不能撤销。";
        const std::string path_text=std::string(operation.remote?"远端：":"本地：")+operation.path;
        constrain_confirmation(std::max(widgets::CalcTextSize(path_text.c_str()).x,deleting?widgets::CalcTextSize(delete_file_note).x:285.f),layout.modal_width_operation,mp);
        if(widgets::BeginPopupModal("确认文件操作",nullptr,kConfirmFlags)) {
            clamp_modal_to_viewport();
            if(modal_sheet_header("确认文件操作")) widgets::CloseCurrentPopup();
            begin_confirmation_body();
            static const char* action_labels[]={"新建目录","重命名","删除文件","修改权限"};
            widgets::TextColored(tone(deleting?theme.danger:theme.accent),"%s",action_labels[static_cast<int>(operation.operation)]);
            confirmation_note(path_text.c_str(),theme.muted);
            const bool target=operation.operation==app::FileOperation::Mkdir||operation.operation==app::FileOperation::Rename;
            if(target) {begin_frame_widget("新名称");widgets::SetNextItemWidth(-1);widgets::InputTextWithHint("##新名称","输入单个文件或目录名称",operation_target.data(),operation_target.size());end_frame_widget("新名称");}
            if(operation.operation==app::FileOperation::Chmod) {begin_frame_widget("八进制权限");widgets::SetNextItemWidth(-1);widgets::InputTextWithHint("##八进制权限","八进制权限，例如 0644",permissions.data(),permissions.size());end_frame_widget("八进制权限");}
            if(deleting)confirmation_note(delete_file_note,theme.warning);
            const bool available=std::any_of(m.sessions.begin(),m.sessions.end(),[&](const auto& s){return s.id==operation.session_id&&(!operation.remote||s.connected);});
            if(!available)confirmation_note("原会话已关闭或连接已断开",theme.warning);
            const bool valid_target=!target||app::valid_file_leaf(operation_target.data(),app::windows_file_path(operation.remote));
            if(!valid_target&&operation_target[0])confirmation_note("名称无效：请输入当前目录下的单个名称",theme.warning);
            end_modal_body();
            unsigned mode=0;bool valid_mode=true;
            if(operation.operation==app::FileOperation::Chmod){valid_mode=permissions[0]!=0;for(const char* p=permissions.data();*p;++p){if(*p<'0'||*p>'7'){valid_mode=false;break;}mode=mode*8+static_cast<unsigned>(*p-'0');if(mode>07777){valid_mode=false;break;}}}
            const float footer=confirmation_buttons("确认执行","取消");
            widgets::BeginDisabled(!available||!valid_target||!valid_mode||!cb.file_operation);
            if(button("确认执行",Point(footer,layout.button_height),"确认执行",operation.operation==app::FileOperation::Delete?ButtonKind::Danger:ButtonKind::Primary)) {
                operation.permissions=operation.operation==app::FileOperation::Mkdir?0755:mode;
                if(target)operation.target=app::file_child(operation_parent,operation_target.data(),operation.remote);
                if(operation.operation==app::FileOperation::Mkdir)operation.path=operation.target;
                cb.file_operation(operation);widgets::CloseCurrentPopup();
            }
            widgets::EndDisabled();widgets::SameLine(0,layout.confirm_footer_gap);if(button("取消",Point(footer,layout.button_height),"取消操作"))widgets::CloseCurrentPopup();widgets::EndPopup();
        }
        const float conflict_desired=pending_conflicts.empty()?360.f:430.f;
        constrain_confirmation(conflict_desired,layout.modal_width_conflict,mp);
        if(widgets::BeginPopupModal("目标文件已存在",nullptr,kConfirmFlags)) {
            if(pending_conflicts.empty()) {
                widgets::CloseCurrentPopup();
            } else {
                clamp_modal_to_viewport();
                const bool cancel_header=modal_sheet_header("目标文件已存在");
                auto& cur=pending_conflicts.front();
                refresh_conflict_meta(cur,m);
                const bool session_ok=std::any_of(m.sessions.begin(),m.sessions.end(),[&](const auto& s){
                    return s.id==cur.session_id&&s.connected;
                });
                const std::string full_target=app::file_child(cur.target_dir,cur.conflict_name,cur.upload);
                begin_confirmation_body();
                if(conflict_batch_total>1&&conflict_batch_total>=pending_conflicts.size()) {
                    const std::size_t idx=conflict_batch_total-pending_conflicts.size()+1;
                    widgets::TextColored(tone(theme.dark?theme.accent_hover:theme.accent),"%s冲突 · 第 %zu / %zu 项",
                                       cur.upload?"推送文件（上传）":"获取文件（下载）",idx,conflict_batch_total);
                } else {
                    widgets::TextColored(tone(theme.dark?theme.accent_hover:theme.accent),"%s时检测到同名目标",
                                       cur.upload?"推送文件（上传）":"获取文件（下载）");
                }
                const std::string target_line=std::string(cur.upload?"远端目标：":"本地目标：")+show_filename(full_target);
                confirmation_note(target_line.c_str(),theme.muted);
                const std::string src_info=cur.has_source_meta?(file_size(cur.source_size)+" · "+file_time(cur.source_mtime)):"待传输普通文件";
                const std::string dst_info=cur.target_non_regular?"同名目录或特殊文件（不可覆盖）"
                                                                  :(cur.has_target_meta?(file_size(cur.target_size)+" · "+file_time(cur.target_mtime)):"已存在同名文件");
                widgets::TextWrapped("源文件：%s",src_info.c_str());
                widgets::TextWrapped("现有项：%s",dst_info.c_str());
                widgets::Spacing();
                label("另存为文件名（保存在同一目标目录）");
                begin_frame_widget("冲突另存名称");
                widgets::SetNextItemWidth(-1.f);
                const bool enter_save_as=widgets::InputTextWithHint("##冲突另存名称","输入新的文件名称",
                    conflict_save_as.data(),conflict_save_as.size(),widgets::InputTextFlags_EnterReturnsTrue);
                end_frame_widget("冲突另存名称");
                const std::string save_as_name=conflict_save_as.data();
                const bool leaf_ok=app::valid_file_leaf(save_as_name,app::windows_file_path(cur.upload));
                const bool same_as_conflict=leaf_ok&&same_leaf_name(save_as_name,cur.conflict_name,cur.upload);
                const bool save_as_taken=leaf_ok&&!same_as_conflict&&
                    is_candidate_name_taken(cur.session_id,cur.upload,cur.target_dir,save_as_name,m,{});
                const bool can_save_as=session_ok&&leaf_ok&&!same_as_conflict&&!save_as_taken&&(cb.file_transfer_ex||cb.file_transfer);
                const bool overwrite_busy=has_active_transfer(m,cur.session_id,cur.upload,full_target);
                const bool can_overwrite=session_ok&&!cur.target_non_regular&&!overwrite_busy&&cb.file_transfer_ex!=nullptr;
                if(!session_ok) confirmation_note("原会话已关闭或连接已断开。",theme.warning);
                else if(cur.target_non_regular) confirmation_note("目标是目录或非常规文件，不支持覆盖，请使用「另存为」。",theme.warning);
                else if(!leaf_ok&&!save_as_name.empty()) confirmation_note("另存名称无效：请输入单个合法文件名（不含路径分隔符）。",theme.warning);
                else if(same_as_conflict) confirmation_note("另存名称与原冲突文件名相同；如需替换现有文件请点击「覆盖」。",theme.warning);
                else if(save_as_taken) confirmation_note("该名称在目标目录或传输队列中已存在，请换用其他名称。",theme.warning);
                else confirmation_note("覆盖将通过临时文件校验后原子替换目标；另存为将保留现有文件。",theme.muted);
                if(pending_conflicts.size()>1) {
                    checkbox("对本次其余冲突文件执行相同操作（另存时自动编号）",&conflict_apply_all,"冲突批量应用");
                }
                end_modal_body();
                const char* skip_label=pending_conflicts.size()>1?"跳过":"取消";
                const float btn_w=confirmation_buttons_3("另存为","覆盖",skip_label);
                widgets::BeginDisabled(!can_save_as);
                const bool do_save_as=button("另存为",Point(btn_w,layout.button_height),"冲突另存为",ButtonKind::Primary)||(enter_save_as&&can_save_as);
                widgets::EndDisabled();
                widgets::SameLine(0,layout.confirm_footer_gap);
                widgets::BeginDisabled(!can_overwrite);
                const bool do_overwrite=button("覆盖",Point(btn_w,layout.button_height),"冲突覆盖",ButtonKind::Danger);
                widgets::EndDisabled();
                widgets::SameLine(0,layout.confirm_footer_gap);
                const bool do_skip=button(skip_label,Point(btn_w,layout.button_height),"冲突跳过");
                const bool abort_all=cancel_header||widgets::IsKeyPressed(widgets::Key_Escape,false);
                if(abort_all) {
                    set_session_transfer_feedback(cur.session_id,cur.upload,"已取消同名冲突处理");
                    pending_conflicts.clear();
                    conflict_batch_total=0;
                    conflict_apply_all=false;
                    widgets::CloseCurrentPopup();
                } else if(do_save_as) {
                    const std::uint64_t sid=cur.session_id;
                    const bool up=cur.upload;
                    std::set<std::string> reserved{save_as_name};
                    int queued=submit_transfer(cb,cur.session_id,cur.upload,cur.source_path,
                                               app::file_child(cur.target_dir,save_as_name,cur.upload),false)?1:0;
                    pending_conflicts.pop_front();
                    if(conflict_apply_all) {
                        while(!pending_conflicts.empty()) {
                            auto next=std::move(pending_conflicts.front());
                            pending_conflicts.pop_front();
                            const std::string auto_name=suggest_unique_name(next.session_id,next.upload,next.target_dir,next.conflict_name,m,reserved);
                            reserved.insert(auto_name);
                            if(submit_transfer(cb,next.session_id,next.upload,next.source_path,
                                               app::file_child(next.target_dir,auto_name,next.upload),false))
                                ++queued;
                        }
                    }
                    set_session_transfer_feedback(sid,up,queued>1?("已另存 "+std::to_string(queued)+" 个文件并加入队列")
                                                                 :(queued?"已另存为「"+show_filename(save_as_name)+"」并加入队列":"未加入队列：可能队列已满"));
                    if(pending_conflicts.empty()) {
                        conflict_batch_total=0;conflict_apply_all=false;widgets::CloseCurrentPopup();
                    } else {
                        prepare_front_conflict(m,reserved);
                    }
                } else if(do_overwrite) {
                    const std::uint64_t sid=cur.session_id;
                    const bool up=cur.upload;
                    const std::string cname=cur.conflict_name;
                    int queued=submit_transfer(cb,cur.session_id,cur.upload,cur.source_path,full_target,true)?1:0;
                    pending_conflicts.pop_front();
                    if(conflict_apply_all) {
                        std::deque<PendingConflict> kept;
                        while(!pending_conflicts.empty()) {
                            auto next=std::move(pending_conflicts.front());
                            pending_conflicts.pop_front();
                            const std::string next_dest=app::file_child(next.target_dir,next.conflict_name,next.upload);
                            if(next.target_non_regular||has_active_transfer(m,next.session_id,next.upload,next_dest)) {
                                kept.push_back(std::move(next));
                            } else if(submit_transfer(cb,next.session_id,next.upload,next.source_path,next_dest,true)) {
                                ++queued;
                            }
                        }
                        pending_conflicts=std::move(kept);
                    }
                    set_session_transfer_feedback(sid,up,queued>1?("已确认覆盖 "+std::to_string(queued)+" 个文件并加入队列")
                                                                 :(queued?"已确认覆盖「"+show_filename(cname)+"」并加入队列":"未加入队列：可能队列已满"));
                    if(pending_conflicts.empty()) {
                        conflict_batch_total=0;conflict_apply_all=false;widgets::CloseCurrentPopup();
                    } else {
                        conflict_apply_all=false;
                        prepare_front_conflict(m);
                    }
                } else if(do_skip) {
                    const std::uint64_t sid=cur.session_id;
                    const bool up=cur.upload;
                    pending_conflicts.pop_front();
                    if(conflict_apply_all) pending_conflicts.clear();
                    set_session_transfer_feedback(sid,up,"已跳过同名冲突文件");
                    if(pending_conflicts.empty()) {
                        conflict_batch_total=0;conflict_apply_all=false;widgets::CloseCurrentPopup();
                    } else {
                        prepare_front_conflict(m);
                    }
                }
            }
            widgets::EndPopup();
        }
        widgets::PopStyleVar(5);
    }
    void file_action(std::uint64_t id,const app::FilePane& p,app::FileOperation kind,const app::FileEntry* entry=nullptr) {
        operation_parent=p.path;
        operation={id,p.remote,kind,entry?app::file_child(p.path,entry->name,p.remote):p.path,{},0,false};
        copy(operation_target,kind==app::FileOperation::Rename&&entry?entry->name:"");
        std::snprintf(permissions.data(),permissions.size(),"%04o",entry?entry->permissions&07777:0);
        operation_pending=true;
    }
    void file_rows(BrowserPane& b,const app::FilePane& p) {
        if(!b.rebuild)return;
        b.rebuild=false;b.rows.clear();
        const auto query=fold_ascii(b.filter.data());
        for(std::size_t i=0;i<p.entries.size();++i){
            const auto& name=p.entries[i].name;
            if(!b.show_hidden&&!name.empty()&&name.front()=='.')continue;
            if(query.empty()||fold_ascii(name).find(query)!=std::string::npos)b.rows.push_back(static_cast<int>(i));
        }
        std::sort(b.rows.begin(),b.rows.end(),[&](int a,int c){
            const auto& x=p.entries[a];const auto& y=p.entries[c];
            if(x.directory!=y.directory)return x.directory;
            if(b.sort_column==1&&x.size!=y.size)return b.descending?x.size>y.size:x.size<y.size;
            if(b.sort_column==2&&x.mtime!=y.mtime)return b.descending?x.mtime>y.mtime:x.mtime<y.mtime;
            return b.sort_column==0&&b.descending?x.name>y.name:x.name<y.name;
        });
        if(!b.selection.empty()){
            std::set<std::string> visible;
            for(int i:b.rows)if(b.selection.count(p.entries[i].name))visible.insert(p.entries[i].name);
            b.selection.swap(visible);
        }
    }
    struct PathCrumb { std::string label, full_path; };
    static std::vector<PathCrumb> split_path_crumbs(const std::string& path, bool remote) {
        std::vector<PathCrumb> out;
        if(path.empty()) return out;
        const bool win=app::windows_file_path(remote);
        if(win) {
            std::size_t pos=0;
            std::string acc;
            if(path.size()>=2&&path[0]=='\\'&&path[1]=='\\') {
                const auto s1=path.find_first_of("\\/",2);
                const auto s2=s1==std::string::npos?std::string::npos:path.find_first_of("\\/",s1+1);
                acc=s2==std::string::npos?path:path.substr(0,s2);
                out.push_back({show_filename(acc),acc});
                pos=s2==std::string::npos?path.size():s2+1;
            } else if(path.size()>=2&&path[1]==':') {
                acc=path.substr(0,2);
                if(path.size()>=3&&(path[2]=='\\'||path[2]=='/')){acc+='\\';pos=3;}else pos=2;
                out.push_back({acc,acc});
            }
            while(pos<path.size()) {
                while(pos<path.size()&&(path[pos]=='\\'||path[pos]=='/'))++pos;
                if(pos>=path.size())break;
                const auto next=path.find_first_of("\\/",pos);
                const std::string seg=path.substr(pos,next==std::string::npos?std::string::npos:next-pos);
                if(!acc.empty()&&acc.back()!='\\'&&acc.back()!='/')acc+='\\';
                acc+=seg;
                out.push_back({show_filename(seg),acc});
                if(next==std::string::npos)break;
                pos=next+1;
            }
            return out;
        }
        std::size_t pos=0;
        std::string acc;
        if(path.front()=='/') {
            out.push_back({"/","/"});
            acc="/";
            pos=1;
        }
        while(pos<path.size()) {
            while(pos<path.size()&&path[pos]=='/')++pos;
            if(pos>=path.size())break;
            const auto next=path.find('/',pos);
            const std::string seg=path.substr(pos,next==std::string::npos?std::string::npos:next-pos);
            if(!acc.empty()&&acc.back()!='/')acc+='/';
            acc+=seg;
            out.push_back({show_filename(seg),acc});
            if(next==std::string::npos)break;
            pos=next+1;
        }
        return out;
    }
    void draw_path_breadcrumbs(const std::string& raw_path, bool remote, bool can_nav,
                               std::optional<std::string>& navigation) {
        const float avail_w=std::max(40.f,widgets::GetContentRegionAvail().x);
        const float bar_h=layout.file_breadcrumb_height;
        const Point origin=widgets::GetCursorScreenPos();
        const Point end(origin.x+avail_w,origin.y+bar_h);
        auto* dl=widgets::GetWindowDrawList();
        draw_glass_well(dl,origin,end,bar_h*0.5f,theme,0.f,false);

        const float icon_sz=14.f;
        draw_folder_icon(dl,Point(origin.x+10.f,origin.y+(bar_h-icon_sz)*0.5f),icon_sz,theme,false);
        const auto crumbs=split_path_crumbs(raw_path,remote);
        const Font* font=widgets::GetFont();
        const float fs=widgets::GetFontSize();
        const float left_pad=10.f+icon_sz+7.f;
        const float right_pad=10.f;
        const float inner_w=std::max(20.f,avail_w-left_pad-right_pad);
        const float sep_w=font?font->measure(fs,1000.f,0.f," › ").x:12.f;
        const float ellip_w=font?font->measure(fs,1000.f,0.f,"…").x+6.f:16.f;

        if(crumbs.empty()||!font) {
            widgets::SetCursorScreenPos(origin);
            widgets::Dummy(Point(avail_w,bar_h));
            return;
        }
        std::vector<float> widths(crumbs.size(),0.f);
        float total_w=0.f;
        for(std::size_t i=0;i<crumbs.size();++i) {
            widths[i]=font->measure(fs,1000.f,0.f,crumbs[i].label.c_str()).x+12.f;
            total_w+=widths[i]+(i>0?sep_w:0.f);
        }
        std::size_t first_tail=0;
        bool collapsed=false;
        if(total_w>inner_w&&crumbs.size()>2) {
            collapsed=true;
            float used=widths[0]+sep_w+ellip_w+sep_w;
            first_tail=crumbs.size()-1;
            used+=widths.back();
            while(first_tail>1&&used+widths[first_tail-1]+sep_w<=inner_w) {
                --first_tail;
                used+=widths[first_tail]+sep_w;
            }
        }

        widgets::PushID("面包屑");
        dl->PushClipRect(Point(origin.x+left_pad-2.f,origin.y),Point(end.x-right_pad+2.f,end.y),true);
        float x=origin.x+left_pad;
        const float text_y=origin.y+(bar_h-fs)*0.5f;
        auto emit_sep=[&]{
            dl->AddText(font,fs,Point(x,text_y),fade_color(theme.muted,0.58f)," › ");
            x+=sep_w;
        };
        auto emit_crumb=[&](std::size_t idx,bool last,float max_chip_w){
            const auto& c=crumbs[idx];
            const std::string shown=elide(font,fs,c.label,std::max(14.f,max_chip_w-12.f));
            const float chip_w=std::min(max_chip_w,font->measure(fs,1000.f,0.f,shown.c_str()).x+12.f);
            const Point ca(x,origin.y+3.f),cb(x+chip_w,end.y-3.f);
            const float cr=(cb.y-ca.y)*0.5f;
            widgets::PushID(static_cast<int>(idx));
            widgets::SetCursorScreenPos(ca);
            const bool clicked=widgets::InvisibleButton("##段",Point(std::max(1.f,chip_w),std::max(1.f,cb.y-ca.y)));
            const bool hovered_c=widgets::IsItemHovered();
            if(last) {
                dl->AddRectFilled(ca,cb,fade_color(theme.ink,theme.dark?0.09f:0.06f),cr);
            } else if(hovered_c&&can_nav) {
                dl->AddRectFilled(ca,cb,fade_color(theme.accent,theme.dark?0.24f:0.14f),cr);
                draw_glass_rim(dl,ca,cb,cr,fade_color(theme.accent_hover,0.52f),fade_color(theme.accent,0.20f),0.9f);
            }
            if(hovered_c) widgets::SetTooltip("%s",c.full_path.c_str());
            if(clicked&&can_nav&&!last) navigation=c.full_path;
            const Color col=last?theme.ink:(hovered_c&&can_nav?(theme.dark?theme.accent_hover:theme.accent):theme.muted);
            dl->AddText(font,fs,Point(ca.x+6.f,text_y),col,shown.c_str());
            widgets::PopID();
            x+=chip_w;
        };
        if(collapsed) {
            emit_crumb(0,false,std::min(widths[0],inner_w*0.28f));
            emit_sep();
            dl->AddText(font,fs,Point(x+3.f,text_y),theme.muted,"…");
            x+=ellip_w;
            for(std::size_t i=first_tail;i<crumbs.size();++i) {
                emit_sep();
                const bool last=i+1==crumbs.size();
                const float rem=std::max(24.f,end.x-right_pad-x);
                emit_crumb(i,last,last?rem:std::min(widths[i],rem));
            }
        } else {
            for(std::size_t i=0;i<crumbs.size();++i) {
                if(i>0)emit_sep();
                const bool last=i+1==crumbs.size();
                const float rem=std::max(24.f,end.x-right_pad-x);
                emit_crumb(i,last,last?rem:std::min(widths[i],rem));
            }
        }
        dl->PopClipRect();
        widgets::SetCursorScreenPos(origin);
        widgets::Dummy(Point(avail_w,bar_h));
        if(widgets::IsItemHovered()) widgets::SetTooltip("当前目录：%s",raw_path.c_str());
        widgets::PopID();
    }
    void file_browser_pane(const app::SessionView& s,bool remote,BrowserPane& b,const app::FilePane* pane,
                           const app::FilePane* other,float width,float height,const app::WorkspaceModel& m,
                           const app::WorkspaceCallbacks& cb) {
        const bool allowed=!remote||s.connected;
        const bool busy=pane&&pane->loading;
        const bool ready=pane&&!pane->path.empty()&&!busy&&allowed;
        const bool can_transfer=ready&&s.connected&&(cb.file_transfer_ex||cb.file_transfer)&&other&&!other->path.empty()&&!other->loading;
        if(pane&&b.revision!=pane->revision){
            b.revision=pane->revision;b.rebuild=true;
            if(b.listed_path!=pane->path){b.selection.clear();b.anchor.clear();b.reset_scroll=true;}
            b.listed_path=pane->path;copy(b.path,pane->path);
        }
        if(pane)file_rows(b,*pane);
        std::optional<std::string> navigation;
        const std::string up=pane?app::file_parent(pane->path,remote):"";
        auto eligible=[&](const app::FileEntry& e){return e.regular&&app::valid_file_leaf(e.name,app::windows_file_path(!remote));};
        widgets::PushID(remote?1:0);
        const Point pane_origin=widgets::GetCursorScreenPos();
        draw_glass_panel(widgets::GetWindowDrawList(),pane_origin,Point(pane_origin.x+width,pane_origin.y+height),
                         layout.child_rounding-2.f,theme,page_alpha,false,remote?0.055f:0.030f,true);
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild("文件栏",Point(width,height),widgets::ChildFlags_AlwaysUseWindowPadding);

        // Row 1: Finder-style header badge + inline item summary + circular glass nav icons.
        {
            constexpr float nav_sz=26.f;
            const float nav_group_w=nav_sz*3.f+10.f;
            const float row_right=widgets::GetWindowContentRegionMax().x;
            const float row_y=widgets::GetCursorPosY();
            const Point badge_pos=widgets::GetCursorScreenPos();
            draw_pane_badge_icon(widgets::GetWindowDrawList(),Point(badge_pos.x,badge_pos.y+4.f),18.f,remote,theme);
            widgets::Dummy(Point(22.f,nav_sz));widgets::SameLine(0,4.f);
            const float text_dy=(nav_sz-widgets::GetFontSize())*0.5f;
            widgets::SetCursorPosY(row_y+text_dy);
            widgets::TextColored(tone(theme.dark?theme.accent_hover:theme.accent),"%s",remote?"远端 · SFTP":"本地文件");
            const float after_title_x=widgets::GetItemRectMax().x-widgets::GetWindowPos().x;
            if(row_right-after_title_x>nav_group_w+90.f) {
                widgets::SameLine(0,8.f);
                widgets::SetCursorPosY(row_y+text_dy);
                char summary[96];
                if(!allowed) std::snprintf(summary,sizeof(summary),"未连接");
                else if(busy) {
                    const char* steps[]={"读取中 .","读取中 ..","读取中 ..."};
                    const int step=loading.step(now,reduced_motion);
                    std::snprintf(summary,sizeof(summary),"%s",step<0?"读取中":steps[step]);
                } else {
                    std::snprintf(summary,sizeof(summary),"%zu 项 · 已选 %zu%s",
                                  b.rows.size(),b.selection.size(),pane&&pane->truncated?" · 已截断":"");
                }
                const float max_sum_w=std::max(20.f,row_right-nav_group_w-widgets::GetCursorPosX()-10.f);
                widgets::TextColored(tone(theme.muted),"%s",elide(widgets::GetFont(),widgets::GetFontSize(),summary,max_sum_w).c_str());
            }
            const float cur_x=widgets::GetItemRectMax().x-widgets::GetWindowPos().x;
            widgets::SameLine(std::max(cur_x+6.f,row_right-nav_group_w));
            widgets::SetCursorPosY(row_y);
            widgets::BeginDisabled(!allowed||busy||!cb.file_list);
            if(icon_button(NavIcon::Home,"前往主目录",remote?"远端主目录":"本地主目录",nav_sz))navigation=".";
            widgets::SameLine(0,5.f);widgets::SetCursorPosY(row_y);
            widgets::BeginDisabled(!ready||up==pane->path);
            if(icon_button(NavIcon::Up,"返回上一级",remote?"远端上一级":"本地上一级",nav_sz))navigation=up;
            widgets::EndDisabled();
            widgets::SameLine(0,5.f);widgets::SetCursorPosY(row_y);
            if(icon_button(NavIcon::Refresh,"刷新当前目录",remote?"远端刷新":"本地刷新",nav_sz))
                navigation=pane&&!pane->path.empty()?pane->path:std::string(b.path.data());
            widgets::EndDisabled();
        }

        // Row 2: Sleek stadium-capsule path bar + Go pill.
        widgets::BeginDisabled(!allowed||busy||!cb.file_list);
        widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(12.f,5.f));
        const float go_w=widgets::CalcTextSize("前往").x+24.f;
        widgets::SetNextItemWidth(std::max(36.f,widgets::GetContentRegionAvail().x-go_w-6.f));
        begin_frame_widget(remote?"远端路径":"本地路径");
        if(widgets::InputTextWithHint("##路径","输入目录路径",b.path.data(),b.path.size(),widgets::InputTextFlags_EnterReturnsTrue))navigation=b.path.data();
        end_frame_widget(remote?"远端路径":"本地路径");
        widgets::SameLine(0,6.f);
        if(button("前往",Point(go_w,widgets::GetFrameHeight()),remote?"远端前往":"本地前往"))navigation=b.path.data();
        widgets::PopStyleVar();
        widgets::EndDisabled();

        // Row 3: Finder action capsules + inline filter capsule + hidden-files pill chip.
        int selected_files=0;
        if(pane&&!b.selection.empty())for(int i:b.rows){const auto& e=pane->entries[i];if(b.selection.count(e.name)&&eligible(e))++selected_files;}
        const std::string send=std::string(remote?"下载":"上传")+(selected_files?" ("+std::to_string(selected_files)+")":"");
        constexpr float act_h=28.f;
        widgets::BeginDisabled(!can_transfer||!selected_files);
        if(button((send+"###传输").c_str(),Point(0,act_h),remote?"远端传输":"本地传输",ButtonKind::Primary)){
            std::vector<std::string> names;
            for(int i:b.rows){const auto& e=pane->entries[i];if(b.selection.count(e.name)&&eligible(e))names.push_back(e.name);}
            request_transfers(s.id,!remote,pane->path,other->path,names,b,m,cb);
        }
        widgets::EndDisabled();widgets::SameLine(0,6.f);
        widgets::BeginDisabled(!ready||!cb.file_operation);
        if(button("新建目录",Point(0,act_h),remote?"远端新建":"本地新建"))file_action(s.id,*pane,app::FileOperation::Mkdir);
        widgets::EndDisabled();widgets::SameLine(0,6.f);
        widgets::BeginDisabled(!ready||b.rows.empty());
        if(button("全选",Point(0,act_h),remote?"远端全选":"本地全选"))for(int i:b.rows)b.selection.insert(pane->entries[i].name);
        widgets::EndDisabled();

        const float chip_w=widgets::CalcTextSize("隐藏项").x+28.f;
        const float rem_after_btns=widgets::GetContentRegionAvail().x-
            (widgets::GetItemRectMax().x-widgets::GetWindowPos().x-widgets::GetStyle().WindowPadding.x);
        if(rem_after_btns>=chip_w+106.f) widgets::SameLine(0,6.f);
        const float filter_avail=widgets::GetContentRegionAvail().x;
        widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(11.f,5.f));
        widgets::SetNextItemWidth(std::max(36.f,filter_avail-chip_w-6.f));
        begin_frame_widget(remote?"远端筛选":"本地筛选");
        if(widgets::InputTextWithHint("##筛选","筛选…",b.filter.data(),b.filter.size())){b.rebuild=true;b.reset_scroll=true;}
        end_frame_widget(remote?"远端筛选":"本地筛选");
        widgets::PopStyleVar();
        widgets::SameLine(0,6.f);
        if(pill_chip("隐藏项",&b.show_hidden,remote?"远端隐藏":"本地隐藏",act_h)){b.rebuild=true;b.reset_scroll=true;}

        if(!allowed)label("等待 SSH 连接，远端文件暂不可用");
        else if(pane&&!pane->error.empty()){
            widgets::TextColored(tone(theme.danger),"%s",elide(widgets::GetFont(),widgets::GetFontSize(),pane->error,widgets::GetContentRegionAvail().x).c_str());
            if(widgets::IsItemHovered())widgets::SetTooltip("未进入：%s\n当前目录：%s",pane->requested_path.c_str(),pane->path.c_str());
        }
        if(!b.transfer_feedback.empty()){
            label(elide(widgets::GetFont(),widgets::GetFontSize(),b.transfer_feedback,widgets::GetContentRegionAvail().x));
            if(widgets::IsItemHovered())widgets::SetTooltip("%s",b.transfer_feedback.c_str());
        }
        if(pane&&!pane->operation_message.empty()){
            widgets::TextColored(tone(pane->operation_failed?theme.danger:theme.success),"%s",elide(widgets::GetFont(),widgets::GetFontSize(),pane->operation_message,widgets::GetContentRegionAvail().x).c_str());
            if(widgets::IsItemHovered())widgets::SetTooltip("%s",pane->operation_message.c_str());
        }
        if(pane&&!pane->path.empty()){
            draw_path_breadcrumbs(pane->path,remote,allowed&&!busy&&cb.file_list!=nullptr,navigation);
            const bool wide=widgets::GetContentRegionAvail().x>=355.f;
            // Clean borderless Apple Finder list (no spreadsheet grid lines).
            const auto flags=widgets::TableFlags_ScrollY|widgets::TableFlags_SizingStretchProp|
                widgets::TableFlags_Sortable|widgets::TableFlags_Resizable;
            widgets::PushStyleColor(widgets::Col_TableHeaderBg,tone(theme.table_header_bg));
            widgets::PushStyleColor(widgets::Col_TableBorderLight,tone(theme.table_border_light));
            widgets::PushStyleColor(widgets::Col_TableRowBgAlt,tone(theme.table_row_bg_alt));
            widgets::PushStyleVar(widgets::StyleVar_CellPadding,Point(7.f,2.f));
            const float table_h=std::max(64.f,widgets::GetContentRegionAvail().y-2.f);
            if(widgets::BeginTable(wide?"文件表格":"精简表格",wide?3:2,flags,Point(0,table_h))){
                widgets::TableSetupColumn("名称",widgets::TableColumnFlags_WidthStretch|widgets::TableColumnFlags_DefaultSort,1.f,0);
                widgets::TableSetupColumn("大小",widgets::TableColumnFlags_WidthFixed,74.f,1);
                if(wide)widgets::TableSetupColumn("修改时间",widgets::TableColumnFlags_WidthFixed,126.f,2);
                widgets::TableSetupScrollFreeze(0,1);widgets::TableHeadersRow();
                if(auto* spec=widgets::TableGetSortSpecs();spec&&spec->SpecsDirty&&spec->SpecsCount){
                    b.sort_column=spec->Specs[0].ColumnIndex;b.descending=spec->Specs[0].SortDirection==widgets::SortDirection_Descending;
                    spec->SpecsDirty=false;b.rebuild=true;file_rows(b,*pane);
                }
                const std::uint64_t scroll_key=anim_key(remote?"sftp_r":"sftp_l",s.id);
                if(b.reset_scroll){widgets::SetScrollY(0);scroll_anim.reset(scroll_key);b.reset_scroll=false;}
                const auto smooth=scroll_anim.update(scroll_key,widgets::GetScrollY(),widgets::GetScrollMaxY(),
                    widgets::GetIO().MouseWheel,widgets::IsWindowHovered(widgets::HoveredFlags_ChildWindows),
                    widgets::IsMouseDown(0),layout.file_row_height*3.5f,now,reduced_motion);
                if(smooth.apply_scroll)widgets::SetScrollY(smooth.scroll_y);

                if(b.rows.empty()){
                    widgets::TableNextRow();widgets::TableNextColumn();label(pane->entries.empty()?"此目录为空":"没有匹配的项目");
                }
                widgets::PushStyleColor(widgets::Col_Header,rgba(0,0,0,0));
                widgets::PushStyleColor(widgets::Col_HeaderHovered,rgba(0,0,0,0));
                widgets::PushStyleColor(widgets::Col_HeaderActive,rgba(0,0,0,0));
                const float row_h=layout.file_row_height;
                const float icon_sz=layout.file_icon_size;
                const float font_sz=widgets::GetFontSize();
                const Font* row_font=widgets::GetFont();
                auto* dl=widgets::GetWindowDrawList();
                const bool dragging_other=ready&&s.connected&&widgets::GetDragDropPayload()!=nullptr&&
                                          dragged_file.session==s.id&&dragged_file.remote!=remote;

                widgets::VisibleRows clipper;
                clipper.Begin(static_cast<int>(b.rows.size()),row_h+widgets::GetStyle().ItemSpacing.y);
                while(clipper.Step())for(int row=clipper.DisplayStart;row<clipper.DisplayEnd;++row){
                    const auto& e=pane->entries[b.rows[row]];
                    widgets::PushID(b.rows[row]);widgets::TableNextRow(0,row_h);widgets::TableNextColumn();
                    const bool chosen=b.selection.count(e.name)!=0;
                    const std::string clean_name=show_filename(e.name);
                    const std::uint64_t row_key=anim_key(remote?"fr":"fl",(s.id<<20)^static_cast<std::uint64_t>(b.rows[row]));
                    const float hover_f=hover_anim.factor(row_key,now,reduced_motion);
                    const Point origin=widgets::GetCursorScreenPos();
                    const float col0_avail=widgets::GetContentRegionAvail().x;
                    if(widgets::Selectable("##文件",chosen,widgets::SelectableFlags_SpanAllColumns|widgets::SelectableFlags_AllowDoubleClick|(!ready?widgets::SelectableFlags_Disabled:0),Point(0,row_h))){
                        if(e.directory&&widgets::IsMouseDoubleClicked(0)&&cb.file_list)navigation=app::file_child(pane->path,e.name,remote);
                        const auto& io=widgets::GetIO();
                        if(io.KeyShift){
                            const auto first=std::find_if(b.rows.begin(),b.rows.end(),[&](int i){return pane->entries[i].name==b.anchor;});
                            const int start=first==b.rows.end()?row:static_cast<int>(first-b.rows.begin());
                            if(!io.KeyCtrl&&!io.KeySuper)b.selection.clear();
                            for(int i=std::min(start,row);i<=std::max(start,row);++i)b.selection.insert(pane->entries[b.rows[i]].name);
                        } else {
                            if(!io.KeyCtrl&&!io.KeySuper)b.selection.clear();
                            if((io.KeyCtrl||io.KeySuper)&&chosen)b.selection.erase(e.name);else b.selection.insert(e.name);
                            b.anchor=e.name;
                        }
                    }
                    const bool row_hovered=widgets::IsItemHovered();
                    const Point row_a=widgets::GetItemRectMin();
                    const Point row_b=widgets::GetItemRectMax();
                    const bool drop_folder=dragging_other&&e.directory&&row_hovered;
                    // Airy Liquid Glass row pill highlight behind icon + text.
                    const Point pill_a(row_a.x-2.f,row_a.y+1.f+smooth.rubber_offset*0.35f);
                    const Point pill_b(row_b.x+2.f,row_b.y-1.f+smooth.rubber_offset*0.35f);
                    constexpr float row_r=10.f;
                    if(drop_folder) {
                        draw_gradient_rounded_rect(dl,pill_a,pill_b,fade_color(theme.accent,0.34f),fade_color(theme.accent,0.18f),row_r);
                        draw_glass_rim(dl,pill_a,pill_b,row_r,fade_color(theme.accent_hover,0.92f),fade_color(theme.accent,0.55f),1.25f);
                    } else if(chosen) {
                        draw_jelly_pill(dl,pill_a,pill_b,row_r,0.f,0.f,theme,true,0.92f,0.f);
                    } else if(hover_f>0.01f) {
                        dl->AddRectFilled(pill_a,pill_b,fade_color(theme.ink,(theme.dark?0.06f:0.055f)*hover_f),row_r);
                        draw_glass_rim(dl,pill_a,pill_b,row_r,fade_color(theme.glass_rim_top,0.42f*hover_f),
                            fade_color(theme.glass_rim_bottom,0.24f*hover_f),0.9f,0,hover_f*0.4f,90.f);
                    }

                    // Crisp procedural vector icon (folders always render folder icon, never text).
                    const float y_off=smooth.rubber_offset*0.35f;
                    const Point icon_pos(origin.x+4.f,origin.y+y_off+(row_h-icon_sz)*0.5f);
                    if(e.symlink) draw_symlink_icon(dl,icon_pos,icon_sz,e.directory,e.name,theme);
                    else if(e.directory) draw_folder_icon(dl,icon_pos,icon_sz,theme,drop_folder);
                    else if(e.regular) draw_file_icon(dl,icon_pos,icon_sz,e.name,theme);
                    else draw_other_file_icon(dl,icon_pos,icon_sz,theme);

                    const float text_x=origin.x+4.f+icon_sz+layout.file_icon_gap;
                    const float text_w=std::max(10.f,col0_avail-(text_x-origin.x)-2.f);
                    const std::string shown_name=elide(row_font,font_sz,clean_name,text_w);
                    const Color name_col=e.directory?lerp_color(theme.ink,theme.accent_hover,theme.dark?0.16f:0.08f)
                                                    :(e.symlink?theme.info:theme.ink);
                    dl->AddText(Point(text_x,origin.y+y_off+(row_h-font_sz)*0.5f),name_col,shown_name.c_str());

                    hover_anim.observe(row_key,row_hovered,now,reduced_motion);
                    if(row_hovered) {
                        const char* kind_tip=e.symlink?"符号链接":(e.directory?"文件夹":(e.regular?"文件":"特殊项"));
                        widgets::SetTooltip("%s · %s\n%s · 权限 %04o",kind_tip,clean_name.c_str(),file_time(e.mtime).c_str(),e.permissions&07777);
                    }
                    if(ready&&s.connected&&e.regular&&widgets::BeginDragDropSource()){
                        dragged_file={s.id,remote,e.name,pane->path};
                        widgets::SetDragDropPayload("JIANSSH_FILE",nullptr,0);
                        widgets::TextUnformatted(clean_name.c_str());widgets::EndDragDropSource();
                    }
                    if(ready&&s.connected&&widgets::GetDragDropPayload()){
                        const auto target=e.directory?app::file_child(pane->path,e.name,remote):pane->path;
                        file_drop_target(s.id,remote,target,b,m,cb);
                    }
                    if(ready&&begin_glass_context_menu()){
                        if(e.directory&&glass_menu_item("打开目录",nullptr,cb.file_list!=nullptr))navigation=app::file_child(pane->path,e.name,remote);
                        if(glass_menu_item(remote?"下载此文件":"上传此文件",nullptr,can_transfer&&eligible(e)))
                            request_transfers(s.id,!remote,pane->path,other->path,{e.name},b,m,cb);
                        if(glass_menu_item("复制完整路径"))widgets::SetClipboardText(app::file_child(pane->path,e.name,remote).c_str());
                        if(glass_menu_item("重命名",nullptr,cb.file_operation!=nullptr))file_action(s.id,*pane,app::FileOperation::Rename,&e);
                        if(glass_menu_item("权限",nullptr,cb.file_operation&&(e.regular||e.directory)&&!app::windows_file_path(remote)))file_action(s.id,*pane,app::FileOperation::Chmod,&e);
                        if(glass_menu_item("删除",nullptr,cb.file_operation&&!e.directory,true))file_action(s.id,*pane,app::FileOperation::Delete,&e);
                        end_glass_popup();
                    }
                    const float vpad=std::max(0.f,(row_h-font_sz)*0.5f+y_off);
                    if(widgets::TableNextColumn()){widgets::SetCursorPosY(widgets::GetCursorPosY()+vpad);label(e.regular?file_size(e.size):"—");}
                    if(wide&&widgets::TableNextColumn()){widgets::SetCursorPosY(widgets::GetCursorPosY()+vpad);label(file_time(e.mtime));}
                    widgets::PopID();
                }
                widgets::PopStyleColor(3);widgets::EndTable();
                if(ready&&s.connected)file_drop_target(s.id,remote,pane->path,b,m,cb);
            }
            widgets::PopStyleVar();
            widgets::PopStyleColor(3);
        } else if(allowed&&!busy)label("没有可显示的目录，请刷新或前往指定路径");
        widgets::EndChild();widgets::PopStyleColor();widgets::PopID();
        if(navigation&&allowed&&cb.file_list){b.transfer_feedback.clear();copy(b.path,*navigation);cb.file_list(s.id,remote,std::move(*navigation));}
    }
    void files(const app::SessionView& s,const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb) {
        auto& browser=browsers[s.id];
        for(int i=0;i<2;++i)if(!browser.requested[i]&&cb.file_list&&(i==0||s.connected)){
            browser.requested[i]=true;copy(browser.panes[i].path,".");cb.file_list(s.id,i==1,".");
        }
        const app::FilePane* panes[2]{};
        for(const auto& p:m.file_panes)if(p.session_id==s.id)panes[p.remote?1:0]=&p;
        const auto avail=widgets::GetContentRegionAvail();
        const bool stacked=avail.x<590.f;
        const float target_queue_h=browser.show_queue?std::clamp(avail.y*0.24f,84.f,148.f):0.f;
        if(std::abs(browser.queue_spring.target()-target_queue_h)>0.5)
            browser.queue_spring.retarget(target_queue_h,now,reduced_motion);
        const float queue_height=std::max(0.f,static_cast<float>(browser.queue_spring.update(now,reduced_motion)));
        const bool queue_visible=queue_height>3.f;
        const float pane_space=avail.y-queue_height-widgets::GetFrameHeightWithSpacing()*(avail.x>=320.f?1.f:2.f)
            -(queue_visible?widgets::GetStyle().ItemSpacing.y:0.f);
        const float height=std::max(242.f,stacked?(pane_space-widgets::GetStyle().ItemSpacing.y)/2.f:pane_space);
        const float width=stacked?avail.x:(avail.x-layout.column_gap)/2.f;
        const auto scope=std::to_string(s.id);
        widgets::PushID(scope.c_str());
        for(int i=0;i<2;++i){
            if(i&&!stacked)widgets::SameLine(0,layout.column_gap);
            file_browser_pane(s,i==1,browser.panes[i],panes[i],panes[1-i],width,height,m,cb);
        }
        int active=0,done=0;
        for(const auto& t:m.transfers)if(t.session_id==s.id){if(app::transfer_active(t.state))++active;else ++done;}
        const std::string header=std::string(browser.show_queue?"收起队列":"展开队列")+" · 未结束 "+std::to_string(active)+" / 已结束 "+std::to_string(done)+"###队列开关";
        if(button(header.c_str(),Point(0,layout.button_height_small),"队列开关"))browser.show_queue=!browser.show_queue;
        if(avail.x>=320.f)widgets::SameLine();
        widgets::BeginDisabled(!done||!cb.file_clear_completed);
        const bool clear=button("清除已结束",Point(0,layout.button_height_small),"清除队列");widgets::EndDisabled();
        if(queue_visible){
            const float q_alpha=std::clamp(queue_height/std::max(40.f,target_queue_h>1.f?target_queue_h:84.f),0.f,1.f);
            const Point qp=widgets::GetCursorScreenPos();
            draw_glass_panel(widgets::GetWindowDrawList(),qp,Point(qp.x+avail.x,qp.y+queue_height),
                             layout.child_rounding-3.f,theme,q_alpha*page_alpha,false,0.030f,true);
            widgets::PushStyleVar(widgets::StyleVar_Alpha,q_alpha*page_alpha);
            widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
            widgets::BeginChild("传输队列",Point(0,queue_height),widgets::ChildFlags_AlwaysUseWindowPadding);
            if(!active&&!done)widgets::TextWrapped("拖拽普通文件到另一栏，或选择文件后点击上传 / 下载。Ctrl / Shift 可多选，右键打开文件菜单；遇到同名文件将询问覆盖或另存为。");
            std::uint64_t cancel_id=0, toggle_id=0, resolve_id=0;
            bool request_pause=false;
            auto task_row=[&](const app::TransferTask& t){
                const bool finished=!app::transfer_active(t.state);
                widgets::PushID(static_cast<int>(t.id));
                using State=app::TransferState;
                const char* status="";
                switch(t.state){
                    case State::Queued: status="排队中";break;
                    case State::Running: status="传输中";break;
                    case State::Pausing: status="正在暂停";break;
                    case State::Paused: status="已暂停";break;
                    case State::Resuming: status="正在恢复";break;
                    case State::Completed: status="已完成";break;
                    case State::Failed: status=t.conflict?"同名冲突":"失败";break;
                    case State::Cancelled: status="已取消";break;
                }
                if(t.cancel_requested&&!finished)status="正在取消";
                const Color tint=t.state==State::Failed?(t.conflict?theme.warning:theme.danger):t.state==State::Paused?theme.warning:
                    t.state==State::Completed?theme.success:theme.dark?theme.accent_hover:theme.accent;
                const auto filename=file_leaf(t.source,!t.upload);
                const std::string title=std::string(t.upload?"上传 · ":"下载 · ")+show_filename(filename);
                const bool has_bytes=t.total_bytes||t.state==app::TransferState::Completed;
                const std::string bytes=has_bytes?(file_size(t.completed_bytes)+" / "+file_size(t.total_bytes)):"";
                const bool can_pause=!finished&&cb.file_set_paused!=nullptr;
                const bool can_cancel=!finished&&cb.file_cancel!=nullptr;
                const bool can_resolve=finished&&t.state==State::Failed&&t.conflict&&s.connected&&(cb.file_transfer_ex||cb.file_transfer);
                const bool resume=t.state==State::Paused||t.state==State::Resuming;
                const char* action=resume?"恢复":"暂停";
                constexpr float gap=8.f;
                // Match small_button's 10px horizontal padding on both sides.
                const float pause_w=can_pause?widgets::CalcTextSize(action).x+20.f:0.f;
                const float cancel_w=can_cancel?widgets::CalcTextSize("取消").x+20.f:0.f;
                const float resolve_w=can_resolve?widgets::CalcTextSize("处理冲突").x+20.f:0.f;
                const float actions_w=can_resolve?resolve_w:(pause_w+cancel_w+(can_pause&&can_cancel?gap:0.f));
                const float bytes_w=has_bytes?widgets::CalcTextSize(bytes.c_str()).x:0.f;
                const float meta_w=actions_w+bytes_w+(actions_w&&has_bytes?gap:0.f);
                const float row_w=widgets::GetContentRegionAvail().x;
                const float right=widgets::GetCursorPosX()+row_w;
                const bool inline_meta=row_w>=widgets::CalcTextSize(status).x+2*gap+4*widgets::GetFontSize()+meta_w;
                widgets::TextColored(tone(tint),"%s",status);widgets::SameLine(0,gap);
                widgets::TextUnformatted(elide(widgets::GetFont(),widgets::GetFontSize(),title,widgets::GetContentRegionAvail().x-(inline_meta?meta_w+gap:0.f)).c_str());
                if(widgets::IsItemHovered())widgets::SetTooltip("源：%s\n目标：%s",t.source.c_str(),t.destination.c_str());
                if(inline_meta&&meta_w)widgets::SameLine(right-meta_w);
                if(can_pause){
                    widgets::BeginDisabled(t.cancel_requested||t.state==State::Pausing||t.state==State::Resuming);
                    const auto hover_id="暂停任务"+std::to_string(t.id);
                    if(small_button(action,hover_id.c_str())){toggle_id=t.id;request_pause=!resume;}
                    widgets::EndDisabled();
                    if(widgets::IsItemHovered())widgets::SetTooltip("%s",resume?"在当前连接内恢复传输":"保留进度，仅在当前连接内可恢复");
                }
                if(can_cancel){
                    if(can_pause&&row_w>=actions_w)widgets::SameLine(0,gap);
                    widgets::BeginDisabled(t.cancel_requested);
                    const auto hover_id="取消任务"+std::to_string(t.id);
                    if(small_button("取消",hover_id.c_str()))cancel_id=t.id;
                    widgets::EndDisabled();
                }
                if(can_resolve){
                    const auto hover_id="处理冲突"+std::to_string(t.id);
                    if(small_button("处理冲突",hover_id.c_str()))resolve_id=t.id;
                }
                if(has_bytes){
                    if(actions_w&&row_w>=meta_w)widgets::SameLine(0,gap);
                    label(bytes);
                    const float ratio=t.total_bytes?static_cast<float>(std::min(1.0,static_cast<double>(t.completed_bytes)/t.total_bytes)):1.f;
                    draw_glass_progress_bar(ratio,-1.f,layout.progress_bar_height,nullptr);
                }
                if(!t.error.empty())widgets::TextWrapped("%s",t.error.c_str());
                widgets::Dummy(Point(0,2.f));
                widgets::PopID();
            };
            for(const auto& t:m.transfers)if(t.session_id==s.id&&app::transfer_active(t.state))task_row(t);
            for(auto it=m.transfers.rbegin();it!=m.transfers.rend();++it)if(it->session_id==s.id&&!app::transfer_active(it->state))task_row(*it);
            widgets::EndChild();widgets::PopStyleColor();widgets::PopStyleVar();
            if(toggle_id)cb.file_set_paused(toggle_id,request_pause);
            if(cancel_id)cb.file_cancel(cancel_id);
            if(resolve_id){
                for(const auto& t:m.transfers)if(t.id==resolve_id){
                    prompted_conflict_transfers.insert(t.id);
                    enqueue_conflict(conflict_from_task(t,m),m);
                    break;
                }
            }
        }
        if(clear)cb.file_clear_completed(s.id);
        widgets::PopID();
    }
    static std::string human_rate(double value) {
        char text[40];
        if(value>=1024.0*1024.0)std::snprintf(text,sizeof(text),"%.1f 兆字节/秒",value/(1024.0*1024.0));
        else if(value>=1024.0)std::snprintf(text,sizeof(text),"%.1f 千字节/秒",value/1024.0);
        else std::snprintf(text,sizeof(text),"%.0f 字节/秒",value);
        return text;
    }
    void metrics_bar(const app::SessionView& s,const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb) {
        (void)cb;
        const Point bar_pos=widgets::GetCursorScreenPos();
        const float bar_w=widgets::GetContentRegionAvail().x;
        draw_glass_well(widgets::GetWindowDrawList(),bar_pos,Point(bar_pos.x+bar_w,bar_pos.y+layout.metrics_bar_height),layout.metrics_bar_height*0.5f,theme);
        widgets::PushStyleVar(widgets::StyleVar_WindowPadding,Point(8,5));
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild("资源概况",Point(0,layout.metrics_bar_height),widgets::ChildFlags_AlwaysUseWindowPadding,widgets::WindowFlags_NoScrollbar|widgets::WindowFlags_NoScrollWithMouse);
        const app::MetricsView* data=nullptr;for(const auto& v:m.metrics)if(v.session_id==s.id)data=&v;
        const bool enabled=data&&data->enabled;
        label("资源");
        auto latest=[&](std::optional<double> app::MetricSample::*field) {
            std::optional<double> value;
            if(data)for(const auto& p:data->samples)if(p.timestamp>=data->now-300&&p.timestamp<=data->now&&(p.*field))value=p.*field;
            return value;
        };
        const struct {const char* name;std::optional<double> app::MetricSample::*field;} rows[]={
            {"处理器",&app::MetricSample::cpu_percent},{"内存",&app::MetricSample::memory_percent},{"磁盘",&app::MetricSample::disk_percent},
            {"接收",&app::MetricSample::net_rx_bytes_sec},{"发送",&app::MetricSample::net_tx_bytes_sec}};
        for(int i=0;i<5;++i) {
            widgets::SameLine(0,8.f);
            const auto value=latest(rows[i].field);
            if(!value)widgets::TextColored(tone(theme.muted),"%s —",rows[i].name);
            else if(i<3)widgets::Text("%s %.0f%%",rows[i].name,*value);
            else widgets::Text("%s %s",rows[i].name,human_rate(*value).c_str());
        }
        if(!enabled) {
            widgets::SameLine(0,8.f);label(s.connected?"监控启动中":"未连接");
        } else if(data&&!data->error.empty()&&widgets::GetContentRegionAvail().x>40.f) {
            widgets::SameLine(0,8.f);
            widgets::TextColored(tone(theme.muted),"%s",elide(widgets::GetFont(),widgets::GetFontSize(),data->error,widgets::GetContentRegionAvail().x).c_str());
        }
        widgets::EndChild();
        widgets::PopStyleColor();
        widgets::PopStyleVar();
    }
    void terminal(const app::SessionView& s,const app::WorkspaceCallbacks& cb,WorkspaceFonts fonts) {
        if(!s.terminal) {label("终端尚未就绪。连接状态由后台会话提供。");return;}
        const Font* font=fonts.mono?fonts.mono:widgets::GetFont();
        widgets::PushFont(font);
        const float size=widgets::GetFontSize();
        widgets::PopFont();
        const float cw=std::max(1.f,font->measure(size,1000,0,"M").x), ch=size+3;
        const auto avail=widgets::GetContentRegionAvail();
        const float grid_padding=2.f*layout.terminal_padding;
        const int cols=std::max(2,static_cast<int>((avail.x-grid_padding)/cw)),rows=std::max(1,static_cast<int>((avail.y-grid_padding)/ch));
        if((last_cols!=cols||last_rows!=rows||resized_session!=s.id)&&cb.resize) {
            selection_valid=false;selecting=false;
            last_cols=cols;last_rows=rows;resized_session=s.id;cb.resize(s.id,cols,rows);
        }
        auto origin=widgets::GetCursorScreenPos();
        widgets::InvisibleButton("终端输入区域",Point(std::max(1.f,avail.x),std::max(1.f,avail.y)));
        if(restore_terminal_focus&&!paste_pending&&!widgets::IsPopupOpen(nullptr,widgets::PopupFlags_AnyPopupId)) {
            widgets::SetWindowFocus();terminal_focus=true;restore_terminal_focus=false;
        }
        if(widgets::IsItemClicked()) {terminal_focus=true;widgets::SetWindowFocus();}
        if(widgets::IsMouseClicked(0)&&!widgets::IsItemHovered())terminal_focus=false;
        const bool report_mouse=!block_terminal_input&&s.connected&&s.terminal->scroll_offset()==0&&s.terminal->mouse_tracking()&&(!widgets::GetIO().KeyShift||terminal_mouse_buttons)&&!widgets::IsPopupOpen(nullptr,widgets::PopupFlags_AnyPopupId)&&page.phase()==PageTransition::Phase::Idle;
        if(!report_mouse&&widgets::IsItemHovered()&&widgets::GetIO().MouseWheel!=0.f&&!widgets::IsPopupOpen(nullptr,widgets::PopupFlags_AnyPopupId)&&page.phase()==PageTransition::Phase::Idle) {
            const float wheel=widgets::GetIO().MouseWheel;
            s.terminal->scroll(wheel>0?std::max(1,static_cast<int>(wheel*3)):std::min(-1,static_cast<int>(wheel*3)));
            selection_valid=false;selecting=false;
        }
        const bool context_requested=!report_mouse&&widgets::IsItemHovered()&&widgets::IsMouseClicked(widgets::MouseButton_Right);
        if(context_requested){terminal_focus=true;widgets::OpenPopup("终端操作");}
        auto* dl=widgets::GetWindowDrawList();
        const float fade=page_alpha;
        const Point term_end(origin.x+avail.x,origin.y+avail.y);
        dl->AddRectFilled(origin,term_end,fade_color(theme.terminal_bg,fade),layout.terminal_rounding);
        draw_glass_rim(dl,origin,term_end,layout.terminal_rounding,
                       fade_color(theme.glass_rim_top,0.62f*fade),
                       fade_color(theme.glass_rim_bottom,0.85f*fade),1.0f);
        const Point p(origin.x+layout.terminal_padding,origin.y+layout.terminal_padding);
        dl->PushClipRect(origin,term_end,true);
        // Only copy visible rows, even when browsing a full history buffer.
        auto snap=s.terminal->viewport_snapshot();
        if(selection_session!=s.id) {selection_session=s.id;selection_valid=false;selecting=false;terminal_mouse_buttons=0;}
        const int grid_rows=std::min(rows,snap.rows),grid_cols=std::min(cols,snap.cols);
        auto cell_at_mouse=[&] {
            const auto mouse=widgets::GetIO().MousePos;
            const int r=std::clamp(static_cast<int>((mouse.y-p.y)/ch),0,std::max(0,grid_rows-1));
            const int c=std::clamp(static_cast<int>((mouse.x-p.x)/cw),0,std::max(0,grid_cols-1));
            return r*grid_cols+c;
        };
        if(grid_rows>0&&grid_cols>0) {
            auto& io=widgets::GetIO();
            app::Modifier mouse_mod=app::Modifier::None;
            if(io.KeyCtrl)mouse_mod=mouse_mod|app::Modifier::Ctrl;
            if(io.KeyAlt)mouse_mod=mouse_mod|app::Modifier::Alt;
            if(io.KeyShift)mouse_mod=mouse_mod|app::Modifier::Shift;
            const auto mouse=io.MousePos;
            const bool in_grid=widgets::IsItemHovered()&&mouse.x>=p.x&&mouse.y>=p.y&&mouse.x<p.x+grid_cols*cw&&mouse.y<p.y+grid_rows*ch;
            const int cell=cell_at_mouse();
            if(report_mouse&&(in_grid||terminal_mouse_buttons)) {
                s.terminal->mouse_move(cell/grid_cols,cell%grid_cols,mouse_mod);
                const int buttons[]={widgets::MouseButton_Left,widgets::MouseButton_Middle,widgets::MouseButton_Right};
                for(int i=0;i<3;++i) {
                    const unsigned bit=1u<<i;
                    if(in_grid&&widgets::IsMouseClicked(buttons[i])) {
                        terminal_mouse_buttons|=bit; selection_valid=false; selecting=false;
                        terminal_focus=true; widgets::SetWindowFocus();
                        s.terminal->mouse_button(i+1,true,mouse_mod);
                    }
                    if((terminal_mouse_buttons&bit)&&widgets::IsMouseReleased(buttons[i])) {
                        s.terminal->mouse_button(i+1,false,mouse_mod); terminal_mouse_buttons&=~bit;
                    }
                }
                if(in_grid&&io.MouseWheel!=0.f) {
                    const int button=io.MouseWheel>0?4:5;
                    const int count=std::max(1,static_cast<int>(std::abs(io.MouseWheel)));
                    for(int i=0;i<count;++i)s.terminal->mouse_button(button,true,mouse_mod);
                }
            } else if(!report_mouse) {
                terminal_mouse_buttons=0;
                if(widgets::IsItemClicked()) {selection_anchor=selection_end=cell;selecting=true;selection_valid=false;}
                if(selecting&&widgets::IsMouseDown(0)) {selection_end=cell;selection_valid=selection_end!=selection_anchor;}
                if(selecting&&widgets::IsMouseReleased(0))selecting=false;
            }
        }
        const int selection_first=std::min(selection_anchor,selection_end),selection_last=std::max(selection_anchor,selection_end);
        auto copy_selection=[&] {
            if(!selection_valid||grid_cols<=0)return;
            std::string text;
            for(int r=selection_first/grid_cols;r<=selection_last/grid_cols&&r<grid_rows;++r) {
                std::string line;
                const int first=r==selection_first/grid_cols?selection_first%grid_cols:0;
                const int last=r==selection_last/grid_cols?selection_last%grid_cols:grid_cols-1;
                for(int c=first;c<=last&&c<static_cast<int>(snap.lines[r].size());++c) {
                    const auto& cell=snap.lines[r][c];
                    if(cell.width==0) {if(c==first&&c>0)line+=snap.lines[r][c-1].text;continue;}
                    line+=cell.text.empty()?" ":cell.text;
                }
                while(!line.empty()&&line.back()==' ')line.pop_back();
                if(r!=selection_first/grid_cols)text+='\n';
                text+=line;
            }
            widgets::SetClipboardText(text.c_str());
        };
        std::string text_run;
        for(int r=0;r<std::min(rows,snap.rows);++r) {
            if(r>=static_cast<int>(snap.lines.size()))break;
            const auto& line=snap.lines[r];
            const int line_cols=std::min(cols,static_cast<int>(line.size()));
            int run_start=-1;
            Color run_fg=0;
            bool run_bold=false;
            auto flush_run=[&] {
                if(!text_run.empty()) {
                    dl->AddText(font,size,Point(p.x+run_start*cw,p.y+r*ch),run_fg,text_run.c_str(),nullptr,0,nullptr,run_bold);
                    text_run.clear();
                    run_start=-1;
                }
            };
            for(int c=0;c<line_cols;++c) {
                const auto& cell=line[c];if(cell.width==0){flush_run();continue;}
                const bool custom_bg=cell.style.reverse||cell.bg.kind!=app::ColorKind::Default;
                auto fg=term_color(cell.fg,true),bg=term_color(cell.bg,false);if(cell.style.reverse)std::swap(fg,bg);
                fg=fade_color(fg,fade);
                const Point q(p.x+c*cw,p.y+r*ch),end(q.x+cw*std::max(1,cell.width),q.y+ch);
                // Skip emitting background quads that match the terminal fill
                // (eliminates ~85% of per-frame terminal vertices).
                if(custom_bg) dl->AddRectFilled(q,end,fade_color(bg,fade));
                if(selection_valid&&r*grid_cols+c<=selection_last&&r*grid_cols+c+std::max(1,cell.width)-1>=selection_first)
                    dl->AddRectFilled(q,end,rgba(100,145,210,110));
                if(!cell.style.conceal&&!cell.text.empty()) {
                    const bool batchable=cell.width==1&&cell.text.size()==1&&
                        static_cast<unsigned char>(cell.text[0])>=0x20&&
                        static_cast<unsigned char>(cell.text[0])<=0x7e;
                    if(batchable) {
                        if(run_start>=0&&(fg!=run_fg||cell.style.bold!=run_bold||c!=run_start+static_cast<int>(text_run.size()))) {
                            flush_run();
                        }
                        if(run_start<0){run_start=c;run_fg=fg;run_bold=cell.style.bold;}
                        text_run.push_back(cell.text[0]);
                    } else {
                        flush_run();
                        // Use the font's real bold glyphs. Drawing a second copy at a
                        // fractional offset produced uneven, blurred terminal bold.
                        dl->AddText(font,size,q,fg,cell.text.c_str(),nullptr,0,nullptr,cell.style.bold);
                    }
                    if(cell.style.underline)dl->AddLine(Point(q.x,end.y-2),Point(end.x,end.y-2),fg);
                    if(cell.style.strike)dl->AddLine(Point(q.x,q.y+ch*.55f),Point(end.x,q.y+ch*.55f),fg);
                } else {
                    flush_run();
                }
            }
            flush_run();
        }
        const auto& cur=snap.cursor;
        if(cur.visible&&cur.row>=0&&cur.row<rows&&cur.col>=0&&cur.col<cols) {
            const Point q(p.x+cur.col*cw,p.y+cur.row*ch);
            const Color cursor_color=fade_color(theme.terminal_cursor,fade);
            // Match the glyph height instead of the full cell box; the block and
            // outline cursors read as text markers, not oversized frames.
            constexpr float inset=3.f;
            if(cur.shape==2)dl->AddRectFilled(Point(q.x,q.y+ch-2),Point(q.x+cw,q.y+ch),cursor_color);
            else if(cur.shape==3)dl->AddRectFilled(Point(q.x,q.y+inset),Point(q.x+2,q.y+ch-inset),cursor_color);
            else dl->AddRect(Point(q.x,q.y+inset),Point(q.x+cw,q.y+ch-inset),fade_color(terminal_focus?theme.terminal_cursor:theme.muted,fade));
        }
        dl->PopClipRect();
        if(begin_glass_popup("终端操作")) {
            terminal_menu_open=true;
            if(glass_menu_item("回到实时输出",nullptr,s.terminal->scroll_offset()!=0)) {s.terminal->scroll_to_bottom();selection_valid=false;restore_terminal_focus=true;}
            if(glass_menu_item("复制选中内容", "Ctrl+Shift+C", selection_valid)) {copy_selection();restore_terminal_focus=true;}
            if(glass_menu_item("粘贴", "Ctrl+Shift+V", s.connected)) {request_paste(s);}
            end_glass_popup();
        } else if(terminal_menu_open) {terminal_menu_open=false;if(!paste_pending&&!widgets::IsMouseClicked(0))restore_terminal_focus=true;}
        if(block_terminal_input||!terminal_focus||!s.connected||widgets::IsPopupOpen(nullptr,widgets::PopupFlags_AnyPopupId)||!widgets::IsWindowFocused())return;
        if(page.phase()!=PageTransition::Phase::Idle)return;
        terminal_input_active=true;
        auto& io=widgets::GetIO();
        app::Modifier mod=app::Modifier::None;
        if(io.KeyCtrl) mod=mod|app::Modifier::Ctrl;
        if(io.KeyAlt) mod=mod|app::Modifier::Alt;
        if(io.KeyShift) mod=mod|app::Modifier::Shift;
        struct Map {widgets::Key input;app::Key terminal;};
        static constexpr Map keys[]={{widgets::Key_Enter,app::Key::Enter},{widgets::Key_KeypadEnter,app::Key::Enter},{widgets::Key_Tab,app::Key::Tab},{widgets::Key_Backspace,app::Key::Backspace},{widgets::Key_Escape,app::Key::Escape},{widgets::Key_UpArrow,app::Key::Up},{widgets::Key_DownArrow,app::Key::Down},{widgets::Key_LeftArrow,app::Key::Left},{widgets::Key_RightArrow,app::Key::Right},{widgets::Key_Insert,app::Key::Insert},{widgets::Key_Delete,app::Key::Delete},{widgets::Key_Home,app::Key::Home},{widgets::Key_End,app::Key::End},{widgets::Key_PageUp,app::Key::PageUp},{widgets::Key_PageDown,app::Key::PageDown}};
        if(io.KeyShift&&(widgets::IsKeyPressed(widgets::Key_PageUp)||widgets::IsKeyPressed(widgets::Key_PageDown))) {
            s.terminal->scroll(widgets::IsKeyPressed(widgets::Key_PageUp)?std::max(1,rows-1):-std::max(1,rows-1));
            selection_valid=false;selecting=false;
        }
        else if(io.KeyCtrl&&io.KeyShift&&widgets::IsKeyPressed(widgets::Key_C,false)) {
            copy_selection();
        }
        else if((io.KeyCtrl&&io.KeyShift&&widgets::IsKeyPressed(widgets::Key_V,false)) || (io.KeyShift&&!io.KeyCtrl&&widgets::IsKeyPressed(widgets::Key_Insert,false))) request_paste(s);
        else {
            bool typing=!io.InputQueueCharacters.empty();
            for(const auto& k:keys)typing|=widgets::IsKeyPressed(k.input);
            if(typing){s.terminal->scroll_to_bottom();selection_valid=false;}
            for(const auto& k:keys)if(widgets::IsKeyPressed(k.input))s.terminal->key(k.terminal,mod);
            for(int i=0;i<12;++i)if(widgets::IsKeyPressed(static_cast<widgets::Key>(widgets::Key_F1+i)))s.terminal->function_key(i+1,mod);
            if(io.KeyCtrl) {
                for(int i=0;i<26;++i)if(widgets::IsKeyPressed(static_cast<widgets::Key>(widgets::Key_A+i)))s.terminal->unichar(U'a'+i,mod);
                if(widgets::IsKeyPressed(widgets::Key_LeftBracket))s.terminal->unichar(U'[',mod);
                if(widgets::IsKeyPressed(widgets::Key_RightBracket))s.terminal->unichar(U']',mod);
                if(widgets::IsKeyPressed(widgets::Key_Backslash))s.terminal->unichar(U'\\',mod);
                if(widgets::IsKeyPressed(widgets::Key_Space))s.terminal->unichar(U' ',mod);
            } else for(const auto c:io.InputQueueCharacters) {
                // SDL text events already incorporate Shift and keyboard layout.
                if(c>=32&&c!=127)s.terminal->unichar(c,io.KeyAlt?app::Modifier::Alt:app::Modifier::None);
            }
        }
        io.WantTextInput=true;
    }
};
Workspace::Workspace():Workspace(std::string_view{}) {}
Workspace::Workspace(std::string_view version):impl_(std::make_unique<Impl>(version)) {}
Workspace::~Workspace()=default;
bool Workspace::terminal_input_active()const noexcept { return impl_->terminal_input_active; }
Rgba Workspace::background_color()const noexcept {
    const auto c=widgets::ColorConvertU32ToFloat4(impl_->theme.window_bg);
    return Rgba{c.x,c.y,c.z,c.w};
}
bool Workspace::theme_is_dark()const noexcept { return impl_->theme.dark; }

void Workspace::draw(const app::WorkspaceModel& m,const app::WorkspaceCallbacks& cb,WorkspaceFonts fonts) {
    auto& v=*impl_;const auto now=MotionClock::now();
    ++v.frame_counter;
    v.hover_anim.begin_frame(v.frame_counter);
    v.pill_anim.begin_frame(v.frame_counter);
    v.scroll_anim.begin_frame(v.frame_counter);
    v.terminal_input_active=false;
    v.block_terminal_input=m.trust.has_value()||std::any_of(m.sessions.begin(),m.sessions.end(),[](const auto& s){return s.password_request_id!=0;});
    if(v.block_terminal_input){v.terminal_focus=false;v.restore_terminal_focus=false;}
    v.now=now;
    v.reduced_motion=m.settings.reduced_motion;
    v.resolve_theme(m);
    if(v.first){v.first=false;v.entrance.start(0,1,now,std::chrono::duration<double>(motion.entrance),Easing::LiquidSpring,v.reduced_motion);}
    const float entry_raw=static_cast<float>(v.entrance.update(now,v.reduced_motion));
    const float entry=std::clamp(entry_raw,0.f,1.f);
    // The sidebar trails the content slightly during the entrance: a subtle
    // stagger reads as depth without lengthening the overall animation.
    const float entry_side=std::clamp((entry-0.12f)/0.88f,0.f,1.f);
    v.selection.update(now,v.reduced_motion);v.hover.update(now,v.reduced_motion);
    // A new notice fades in; the status bar never blinks.
    if(m.notice!=v.notice_text){v.notice_text=m.notice;v.notice_fade.start(0,1,now,std::chrono::duration<double>(motion.notice),Easing::EaseOutCubic,v.reduced_motion);}
    const float notice_alpha=static_cast<float>(v.notice_fade.update(now,v.reduced_motion));
    // Resolve the active session before drawing; the central page transition
    // needs to know its target key and directional slide before content emits.
    const app::SessionView* active=nullptr;
    for(const auto& s:m.sessions)if(s.id==v.selected){active=&s;break;}
    if(!active&&!m.sessions.empty()){active=&m.sessions.back();v.selected=active->id;}
    if(active) {
        if(v.view>1)v.view=1;
        if(!(active->type==app::SessionType::Ssh&&active->capabilities.file_transfer))v.view=0;
    }
    const std::uint64_t desired_session=active?active->id:0;
    const int desired_view=active?v.view:0;
    const std::string desired_page=active?("s"+std::to_string(active->id)+":v"+std::to_string(v.view)):"welcome";
    int slide_dir=0;
    if(v.page_ready) {
        if(desired_session!=0&&desired_session==v.last_desired_session&&desired_view!=v.last_desired_view) {
            slide_dir=desired_view>v.last_desired_view?1:-1;
        } else if(desired_session!=0&&v.last_desired_session!=0&&desired_session!=v.last_desired_session) {
            int old_idx=-1,new_idx=-1;
            for(int i=0;i<static_cast<int>(m.sessions.size());++i) {
                if(m.sessions[i].id==v.last_desired_session)old_idx=i;
                if(m.sessions[i].id==desired_session)new_idx=i;
            }
            if(old_idx>=0&&new_idx>=0) slide_dir=new_idx>old_idx?1:-1;
        }
    } else {
        v.page.reset(desired_page);v.page_ready=true;
    }
    v.last_desired_session=desired_session;
    v.last_desired_view=desired_view;
    v.page.update(desired_page,now,motion.page_out,motion.page_in,v.reduced_motion,slide_dir);
    if(v.page.displayed()=="welcome"){v.page_session=0;v.page_view=0;}
    else {unsigned long long id=0;int view=0;if(std::sscanf(v.page.displayed().c_str(),"s%llu:v%d",&id,&view)==2){v.page_session=static_cast<std::uint64_t>(id);v.page_view=view;}}
    v.page_alpha=v.page.alpha();
    const float page_shift=v.page.phase()==PageTransition::Phase::In
        ?v.page.incoming_offset(static_cast<float>(motion.page_slide))
        :-v.page.outgoing_offset(static_cast<float>(motion.page_out_slide));
    if(v.page.direction()!=0) {
        v.page_offset_x=page_shift*static_cast<float>(v.page.direction());
        v.page_offset_y=0.f;
    } else {
        v.page_offset_x=0.f;
        v.page_offset_y=page_shift;
    }
    std::erase_if(v.browsers,[&](const auto& item){return std::none_of(m.sessions.begin(),m.sessions.end(),[&](const auto& session){return session.id==item.first;});});
    v.watch_transfer_conflicts(m);
    if(v.conflict_pending){v.block_terminal_input=true;v.terminal_focus=false;v.restore_terminal_focus=false;}
    if(fonts.regular)widgets::PushFont(fonts.regular);
    const bool session_layout=active!=nullptr;
    const float item_spacing=session_layout?layout.session_spacing:layout.item_spacing;
    widgets::PushStyleVar(widgets::StyleVar_WindowPadding,session_layout?Point(layout.session_padding,layout.session_padding):Point(layout.window_padding_x,layout.window_padding_y));
    widgets::PushStyleVar(widgets::StyleVar_FramePadding,Point(layout.frame_padding_x,layout.frame_padding_y));
    widgets::PushStyleVar(widgets::StyleVar_ItemSpacing,Point(item_spacing,item_spacing));
    widgets::PushStyleVar(widgets::StyleVar_FrameRounding,layout.frame_rounding);
    widgets::PushStyleVar(widgets::StyleVar_ChildRounding,layout.child_rounding);
    widgets::PushStyleVar(widgets::StyleVar_PopupRounding,layout.menu_rounding);
    // Tooltips read WindowRounding and PopupBorderSize; keep tooltips/menus rounded
    // while explicitly zeroing WindowRounding only for the fullscreen root window.
    widgets::PushStyleVar(widgets::StyleVar_WindowRounding,layout.tooltip_rounding);
    widgets::PushStyleVar(widgets::StyleVar_WindowBorderSize,0.f);
    widgets::PushStyleVar(widgets::StyleVar_ChildBorderSize,0.f);
    widgets::PushStyleVar(widgets::StyleVar_PopupBorderSize,1.0f);
    widgets::PushStyleVar(widgets::StyleVar_WindowTitleAlign,Point(0.5f,0.5f));
    widgets::PushStyleVar(widgets::StyleVar_ScrollbarSize,layout.scrollbar_size);
    widgets::PushStyleVar(widgets::StyleVar_ScrollbarRounding,layout.scrollbar_rounding);
    widgets::PushStyleVar(widgets::StyleVar_GrabRounding,layout.grab_rounding);
    widgets::PushStyleVar(widgets::StyleVar_GrabMinSize,layout.grab_min_size);
    widgets::PushStyleVar(widgets::StyleVar_TabRounding,layout.tab_rounding);
    widgets::PushStyleVar(widgets::StyleVar_DisabledAlpha,layout.disabled_alpha);
    push_theme(v.theme);
    auto* viewport=widgets::GetMainViewport();
    widgets::SetNextWindowPos(viewport->WorkPos);widgets::SetNextWindowSize(viewport->WorkSize);
    widgets::PushStyleVar(widgets::StyleVar_WindowRounding,layout.window_rounding);
    widgets::Begin("JianSSH 工作空间",nullptr,widgets::WindowFlags_NoDecoration|widgets::WindowFlags_NoMove|widgets::WindowFlags_NoSavedSettings|widgets::WindowFlags_NoBringToFrontOnFocus|widgets::WindowFlags_NoScrollbar|widgets::WindowFlags_NoScrollWithMouse);
    widgets::PopStyleVar();
    {
        auto* dl=widgets::GetWindowDrawList();
        const Point p=viewport->Pos,q(viewport->Pos.x+viewport->Size.x,viewport->Pos.y+viewport->Size.y);
        draw_ambient_backdrop(dl,p,q,v.theme);
    }
    const auto full=widgets::GetContentRegionAvail();
    const bool narrow=session_layout&&(full.x<layout.session_sidebar_breakpoint||viewport->WorkSize.y<layout.session_sidebar_min_height);
    if(!narrow)v.narrow_devices=false;
    const bool devices_only=narrow&&v.narrow_devices;
    const bool show_devices=!narrow||devices_only;
    const Regions regions=compute_regions(full.x,layout);
    const float gap=session_layout?layout.session_sidebar_gap:layout.column_gap;
    const float sidebar_width=devices_only?full.x:session_layout?session_sidebar_width(full.x):regions.sidebar;
    const float central_width=show_devices?std::max(1.f,full.x-sidebar_width-gap):full.x;
    // Reserve the inter-item gap and the actual footer height, not just the
    // nominal status-bar height, so fixed panels do not overflow the viewport.
    const float footer_height=layout.status_bar_top_inset+std::max(18.f,widgets::GetTextLineHeight());
    const float height=std::max(1.f,full.y-widgets::GetStyle().ItemSpacing.y-std::max(layout.status_bar_height,footer_height));
    // Bind both presses to one item, even if the list changes between clicks.
    const auto previous_click=v.first_connect_click;
    if(widgets::IsMouseClicked(widgets::MouseButton_Left))v.first_connect_click=0;
    auto double_clicked=[&](std::uint64_t key){
        if(!widgets::IsItemClicked(widgets::MouseButton_Left))return false;
        v.first_connect_click=key;
        return key==previous_click&&widgets::IsMouseDoubleClicked(widgets::MouseButton_Left);
    };
    std::uint64_t duplicate_source=0,retry_source=0;
    std::int64_t open_host_id=0;
    auto duplicate_on_double_click=[&](const app::SessionView& s,const char* area){
        if(!s.connected||!widgets::IsItemHovered())return;
        if(s.type==app::SessionType::Serial){
            widgets::SetTooltip("串口由当前会话独占，不能建立独立连接。");return;
        }
        if(!cb.duplicate)return;
        if(double_clicked(anim_key(area,s.id)))duplicate_source=s.id;
        if(widgets::IsItemHovered(widgets::HoveredFlags_DelayShort))widgets::SetTooltip("双击为此 SSH 会话建立独立连接");
    };
    auto status_hit=[&](const char* area,Point size){
        widgets::InvisibleButton(area,size);
        if(active)duplicate_on_double_click(*active,area);
    };
    const store::Host* chosen=nullptr;for(const auto& h:m.hosts)if(h.id==v.selected_host){chosen=&h;break;}
    if(show_devices){
    const float side_alpha=.30f+.70f*entry_side;
    const Point side_origin=widgets::GetCursorScreenPos();
    draw_glass_panel(widgets::GetWindowDrawList(),side_origin,Point(side_origin.x+sidebar_width,side_origin.y+height),
                     layout.child_rounding,v.theme,side_alpha,true,0.060f);
    widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
    widgets::PushStyleVar(widgets::StyleVar_Alpha,side_alpha);
    widgets::BeginChild("设备导航",Point(sidebar_width,height),widgets::ChildFlags_AlwaysUseWindowPadding);
    widgets::SetCursorPosY(widgets::GetCursorPosY()+10.f*(1.f-entry_raw));
    const Point brand=widgets::GetCursorScreenPos();
    v.draw_brand_icon(brand,32.f);
    widgets::Dummy(Point(32,32));widgets::SameLine(0,8.f);
    widgets::BeginGroup();
    if(fonts.heading)widgets::PushFont(fonts.heading);
    widgets::TextUnformatted("JianSSH");
    if(fonts.heading)widgets::PopFont();
    if(!session_layout)widgets::TextColored(tone(v.theme.muted),"安全连接，从容抵达");
    widgets::EndGroup();
    if(!session_layout)widgets::Spacing();
    if(devices_only&&v.button("返回会话",Point(-1,layout.button_height_small),"返回会话"))v.narrow_devices=false;
    if(session_layout&&v.button("＋ 快速连接",Point(-1,layout.button_height_small),"快速连接",ButtonKind::Primary)){v.prepare_connection({},m);v.connect_pending=true;}
    if(session_layout){
        // Reserve this row before selection too: showing it on the first click
        // would move the device name/address away from the second click.
        widgets::BeginDisabled(!chosen);
        if(v.button("连接所选设备",Point(-1,layout.button_height_small),"连接所选设备")&&chosen){v.prepare_connection(*chosen,m);v.connect_pending=true;}
        widgets::EndDisabled();
    }
    v.search_field("搜索名称、地址或用户",v.search.data(),v.search.size(),"搜索设备");
    if(v.button("＋ 新增设备",Point(-1,layout.button_height),"新增设备")) {v.prepare_connection({},m);v.edit_pending=true;}
    widgets::Spacing();
    v.label("工作空间");
    const float item_width=std::max(80.f,widgets::GetContentRegionAvail().x-4.f);
    std::set<std::string> groups;for(const auto& h:m.hosts)if(!h.group.empty())groups.insert(h.group);
    {
        // Vertical Liquid Jelly sliding pill behind the active workspace group.
        const Point group_origin=widgets::GetCursorScreenPos();
        const float step_y=layout.select_height+widgets::GetStyle().ItemSpacing.y;
        int active_group_idx=0;
        std::uint64_t group_token=anim_key("__all__");
        int idx=1;
        for(const auto& g:groups) {
            if(v.group==g){active_group_idx=idx;group_token=anim_key("grp",anim_key(g));break;}
            ++idx;
        }
        const auto gpill=v.pill_anim.sample(anim_key("group_pill"),group_token,
                                            0.f,static_cast<float>(active_group_idx)*step_y,
                                            item_width,layout.select_height,now,v.reduced_motion);
        draw_jelly_pill(widgets::GetWindowDrawList(),
                        Point(group_origin.x+gpill.x,group_origin.y+gpill.y),
                        Point(group_origin.x+gpill.x+gpill.w,group_origin.y+gpill.y+gpill.h),
                        layout.select_height*0.5f,gpill.stretch_x,gpill.stretch_y,v.theme,true,1.f,gpill.glint);
    }
    if(v.selectable("全部设备",v.group.empty(),0,Point(item_width,layout.select_height),"分组全部",false))v.group.clear();
    for(const auto& g:groups)if(v.selectable(g.c_str(),v.group==g,0,Point(item_width,layout.select_height),("分组"+g).c_str(),false))v.group=g;
    v.label("设备列表");
    widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
    const float settings_space=layout.button_height_small+widgets::GetStyle().ItemSpacing.y;
    widgets::BeginChild("设备滚动列表",Point(0,std::max(layout.device_list_min_height,widgets::GetContentRegionAvail().y-settings_space)),false);
    const auto dev_scroll=v.scroll_anim.update(anim_key("device_list_scroll"),widgets::GetScrollY(),widgets::GetScrollMaxY(),
        widgets::GetIO().MouseWheel,widgets::IsWindowHovered(widgets::HoveredFlags_ChildWindows),
        widgets::IsMouseDown(0),layout.device_row_height*2.2f,now,v.reduced_motion);
    if(dev_scroll.apply_scroll)widgets::SetScrollY(dev_scroll.scroll_y);
    if(m.hosts.empty()) {
        widgets::TextColored(tone(v.theme.muted),"还没有设备");
        widgets::TextWrapped("新增一个设备，或使用快速连接开始。");
    }
    bool any_hover=false;
    widgets::VisibleRows clipper;
    std::vector<const store::Host*> filtered;
    int selected_row_idx=-1;
    for(const auto& h:m.hosts) {
        if(!v.group.empty()&&h.group!=v.group)continue;
        bool match=!v.search[0]||h.name.find(v.search.data())!=std::string::npos||h.hostname.find(v.search.data())!=std::string::npos||h.username.find(v.search.data())!=std::string::npos||h.serial_port.find(v.search.data())!=std::string::npos;
        if(!match)for(const auto& tag:h.tags)if(tag.find(v.search.data())!=std::string::npos){match=true;break;}
        if(match){if(h.id==v.selected_host)selected_row_idx=static_cast<int>(filtered.size());filtered.push_back(&h);}
    }
    const Point list_origin=widgets::GetCursorScreenPos();
    const float list_step=layout.device_row_height+widgets::GetStyle().ItemSpacing.y;
    const float list_w=widgets::GetContentRegionAvail().x;
    if(selected_row_idx>=0) {
        // Liquid sliding glass card + luminous accent bar for selected device.
        const auto dpill=v.pill_anim.sample(anim_key("device_pill"),static_cast<std::uint64_t>(v.selected_host),
                                            0.f,static_cast<float>(selected_row_idx)*list_step,
                                            list_w,layout.device_row_height,now,v.reduced_motion);
        auto* dl=widgets::GetWindowDrawList();
        const Point pa(list_origin.x+dpill.x,list_origin.y+dpill.y+dev_scroll.rubber_offset*0.4f);
        const Point pb(pa.x+dpill.w,pa.y+dpill.h);
        draw_jelly_pill(dl,pa,pb,layout.device_outline_rounding,dpill.stretch_x,dpill.stretch_y,v.theme,true,1.f,dpill.glint);
        const float bar_h=std::max(14.f,dpill.h*0.44f);
        const float bar_y=(pa.y+pb.y-bar_h)*0.5f;
        dl->AddRectFilled(Point(pa.x+3.5f,bar_y),Point(pa.x+6.2f,bar_y+bar_h),v.theme.accent_hover,2.f);
    }
    // The clipper step must equal the drawn row height, otherwise the visible
    // row estimate drifts and the list scrolls unevenly.
    clipper.Begin(static_cast<int>(filtered.size()),static_cast<int>(list_step));
    while(clipper.Step())for(int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
        const auto& h=*filtered[i];widgets::PushID(static_cast<int>(h.id));
        auto pos=widgets::GetCursorScreenPos();
        pos.y+=dev_scroll.rubber_offset*0.4f;
        const float row_width=widgets::GetContentRegionAvail().x;
        const std::uint64_t row_key=anim_key("devrow",static_cast<std::uint64_t>(h.id));
        const float hover_value=v.hover_anim.factor(row_key,now,v.reduced_motion);
        widgets::PushStyleColor(widgets::Col_Header,rgba(0,0,0,0));
        widgets::PushStyleColor(widgets::Col_HeaderHovered,rgba(0,0,0,0));
        widgets::PushStyleColor(widgets::Col_HeaderActive,rgba(0,0,0,0));
        if(widgets::Selectable("##设备",h.id==v.selected_host,widgets::SelectableFlags_AllowDoubleClick,Point(0,layout.device_row_height))) {
            v.selected_host=h.id;
            v.selection.start(0,1,now,std::chrono::duration<double>(motion.selection),Easing::EaseOutCubic,v.reduced_motion);
            v.prepare_connection(h,m);
        }
        if(double_clicked(row_key)) {
            if(h.connection_type=="ssh"&&cb.open_host)open_host_id=h.id;
            else v.connect_pending=true; // Keep the explicit serial-open confirmation.
        }
        widgets::PopStyleColor(3);
        const bool over=widgets::IsItemHovered();any_hover|=over;
        v.hover_anim.observe(row_key,over,now,v.reduced_motion);
        auto* dl=widgets::GetWindowDrawList();
        const bool selected=h.id==v.selected_host;
        if(!selected&&hover_value>0.005f) {
            const Point rb(pos.x+row_width,pos.y+layout.device_row_height);
            dl->AddRectFilled(pos,rb,fade_color(v.theme.ink,(v.theme.dark?0.06f:0.045f)*hover_value),layout.device_outline_rounding);
            draw_glass_rim(dl,pos,rb,layout.device_outline_rounding,
                           fade_color(v.theme.glass_rim_top,0.42f*hover_value),
                           fade_color(v.theme.glass_rim_bottom,0.28f*hover_value),0.9f);
        }
        const float avatar=layout.device_avatar_size;
        v.draw_avatar(Point(pos.x+8.f,pos.y+(layout.device_row_height-avatar)*0.5f),avatar,h.name,static_cast<std::uint64_t>(h.id));
        const float text_width=std::max(20.f,row_width-layout.device_row_text_x-12.f);
        const float font_size=widgets::GetFontSize();
        const Font* row_font=widgets::GetFont();
        dl->AddText(Point(pos.x+layout.device_row_text_x,pos.y+layout.device_row_title_dy),v.theme.ink,elide(row_font,font_size,h.name,text_width).c_str());
        const std::string address=h.connection_type=="serial"?"串口 · "+h.serial_port:h.username+"@"+h.hostname;
        dl->AddText(Point(pos.x+layout.device_row_text_x,pos.y+layout.device_row_address_dy),v.theme.muted,elide(row_font,font_size,address,text_width).c_str());
        if(v.begin_glass_context_menu("设备操作")) {
            if(v.glass_menu_item("连接")){v.prepare_connection(h,m);v.connect_pending=true;}
            if(v.glass_menu_item("编辑设备")){v.prepare_connection(h,m);v.edit_pending=true;}
            if(v.glass_menu_item("删除设备",nullptr,true,true)){v.prepare_connection(h,m);v.delete_pending=true;}
            v.end_glass_popup();
        }
        widgets::PopID();
    }
    if(any_hover!=v.hovered){v.hovered=any_hover;v.animate(v.hover,any_hover?1:0,m,motion.hover_in);}
    widgets::EndChild();
    widgets::PopStyleColor();
    if(v.button("偏好设置",Point(-1,layout.button_height_small),"偏好设置",ButtonKind::Quiet))v.settings_pending=true;
    widgets::EndChild();
    widgets::PopStyleVar();
    widgets::PopStyleColor();
    }
    if(!devices_only){
    if(show_devices)widgets::SameLine(0,gap);
    const Point central_origin=widgets::GetCursorScreenPos();
    draw_glass_panel(widgets::GetWindowDrawList(),central_origin,Point(central_origin.x+central_width,central_origin.y+height),
                     layout.child_rounding,v.theme,0.40f+0.60f*entry,false,0.040f);
    widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
    widgets::BeginChild("连接工作区",Point(central_width,height),widgets::ChildFlags_AlwaysUseWindowPadding,widgets::WindowFlags_NoScrollbar|widgets::WindowFlags_NoScrollWithMouse);
    widgets::SetCursorPosY(widgets::GetCursorPosY()+8.f*(1.f-entry_raw));
    const float header_width=widgets::GetContentRegionAvail().x;
    const float content_right=widgets::GetWindowContentRegionMax().x;
    if(!session_layout){
    const Point toolbar=widgets::GetCursorScreenPos();
    const char* quick_label="＋ 快速连接";
    constexpr float action_gap=6.f, title_gap=12.f;
    auto command_width=[](const char* text,float preferred){
        return std::max(preferred,widgets::CalcTextSize(text).x+2.f*widgets::GetStyle().FramePadding.x);
    };
    const float quick_w=std::min(header_width,command_width(quick_label,110.f));
    const float connect_w=command_width("连接设备",96.f), small_w=command_width("编辑",52.f);
    const float button_h=std::max(layout.button_height_small,widgets::GetFrameHeight());
    if(fonts.heading)widgets::PushFont(fonts.heading);
    const Point title_size=widgets::CalcTextSize("连接工作台");
    const float room=header_width-title_size.x-title_gap;
    const bool inline_actions=room>=quick_w;
    const bool show_connect=room>=quick_w+action_gap+connect_w;
    const bool full_actions=room>=quick_w+action_gap+connect_w+2.f*(action_gap+small_w);
    const float actions_w=quick_w+(show_connect?action_gap+connect_w:0.f)+(full_actions?2.f*(action_gap+small_w):0.f);
    const float row_h=std::max(title_size.y,button_h);
    if(inline_actions)widgets::SetCursorScreenPos(Point(toolbar.x,toolbar.y+(row_h-title_size.y)*0.5f));
    widgets::TextUnformatted("连接工作台");
    if(fonts.heading)widgets::PopFont();
    // Anchor to the actual padded content rectangle. If the primary command
    // doesn't fit beside the title, give it its own row (and full hit box).
    if(inline_actions)widgets::SetCursorScreenPos(Point(toolbar.x+header_width-actions_w,toolbar.y+(row_h-button_h)*0.5f));
    if(v.button(quick_label,Point(inline_actions?quick_w:header_width,button_h),"快速连接",ButtonKind::Primary)){v.prepare_connection({},m);v.connect_pending=true;}
    widgets::BeginDisabled(!chosen);
    if(show_connect) {
        widgets::SameLine(0,action_gap);
        if(v.button("连接设备",Point(connect_w,button_h),"连接设备")&&chosen){v.prepare_connection(*chosen,m);v.connect_pending=true;}
    }
    if(full_actions) {
        widgets::SameLine(0,action_gap);
        if(v.button("编辑",Point(small_w,button_h),"编辑设备")&&chosen){v.prepare_connection(*chosen,m);v.edit_pending=true;}
        widgets::SameLine(0,action_gap);
        if(v.button("删除",Point(small_w,button_h),"删除设备")&&chosen){v.prepare_connection(*chosen,m);v.delete_pending=true;}
    }
    widgets::EndDisabled();
    {
        const Point line_start=widgets::GetCursorScreenPos();
        widgets::GetWindowDrawList()->AddLine(Point(line_start.x,line_start.y+2.f),
            Point(line_start.x+widgets::GetContentRegionAvail().x,line_start.y+2.f),fade_color(v.theme.separator,0.55f));
        widgets::Dummy(Point(0,4.f));
    }
    }
    auto session_tabs=[&]{
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild("会话标签",Point(0,layout.session_tab_bar_height),false,widgets::WindowFlags_HorizontalScrollbar);
        if(narrow){
            if(v.button("设备",Point(0,layout.tab_height),"设备导航"))v.narrow_devices=true;
            widgets::SameLine(0,layout.tab_gap);
        }
        const Point rail_origin=widgets::GetCursorScreenPos();
        constexpr float text_padding=10.f, dot_gap=6.f, close_width=20.f;
        struct TabLayout { float local_x; float width; std::string title; };
        std::vector<TabLayout> tabs;
        tabs.reserve(m.sessions.size());
        float cursor_x=0.f;
        int active_tab_idx=-1;
        for(std::size_t i=0;i<m.sessions.size();++i) {
            const auto& s=m.sessions[i];
            std::string title=std::string(s.type==app::SessionType::Serial?"串口 · ":"")+s.title;
            const float w=std::clamp(6.f+dot_gap+widgets::CalcTextSize(title.c_str()).x+text_padding*2.f+6.f+close_width,layout.tab_min_width,layout.tab_max_width);
            if(v.selected==s.id) active_tab_idx=static_cast<int>(i);
            tabs.push_back({cursor_x,w,std::move(title)});
            cursor_x+=w+layout.tab_gap;
        }
        auto* dl=widgets::GetWindowDrawList();
        if(!tabs.empty()) {
            const float rail_w=std::max(1.f,cursor_x-layout.tab_gap+6.f);
            draw_glass_well(dl,Point(rail_origin.x-3.f,rail_origin.y-2.5f),
                            Point(rail_origin.x-3.f+rail_w,rail_origin.y+layout.tab_height+2.5f),
                            (layout.tab_height+5.f)*0.5f,v.theme);
        }
        LiquidPillAnimator::Rect tpill{};
        if(active_tab_idx>=0) {
            const auto& at=tabs[static_cast<std::size_t>(active_tab_idx)];
            tpill=v.pill_anim.sample(anim_key("session_tab_pill"),v.selected,
                                     at.local_x,0.f,at.width,layout.tab_height,now,v.reduced_motion);
            draw_jelly_pill(dl,
                            Point(rail_origin.x+tpill.x,rail_origin.y+tpill.y),
                            Point(rail_origin.x+tpill.x+tpill.w,rail_origin.y+tpill.y+tpill.h),
                            layout.tab_rounding,tpill.stretch_x,tpill.stretch_y,v.theme,false,1.f,tpill.glint);
        }
        for(std::size_t i=0;i<m.sessions.size();++i) {
            const auto& s=m.sessions[i];
            const auto& tl=tabs[i];
            widgets::PushID(static_cast<int>(s.id));
            const Point tab_pos(rail_origin.x+tl.local_x,rail_origin.y);
            const float tab_width=tl.width;
            const std::uint64_t tab_key=anim_key("stab",s.id);
            const float hover=v.hover_anim.factor(tab_key,now,v.reduced_motion);
            if(v.selected!=s.id&&hover>0.01f) {
                dl->AddRectFilled(tab_pos,Point(tab_pos.x+tab_width,tab_pos.y+layout.tab_height),
                    fade_color(v.theme.ink,(v.theme.dark?0.065f:0.048f)*hover),layout.tab_rounding);
            }
            const std::string visible_title=elide(widgets::GetFont(),widgets::GetFontSize(),tl.title,tab_width-text_padding*2.f-6.f-dot_gap-close_width);
            const float dot_x=tab_pos.x+text_padding+3.f;
            const float center_y=tab_pos.y+layout.tab_height*0.5f;
            dl->AddCircleFilled(Point(dot_x,center_y),3.f,s.connected?v.theme.success:v.theme.muted);
            if(s.connected)dl->AddCircle(Point(dot_x,center_y),5.5f,fade_color(v.theme.success,0.22f),16,1.f);
            dl->AddText(Point(dot_x+3.f+dot_gap,tab_pos.y+(layout.tab_height-widgets::GetFontSize())*0.5f),
                v.selected==s.id?v.theme.ink:lerp_color(v.theme.muted,v.theme.ink,0.35f*hover),visible_title.c_str());
            const float close_left=tab_pos.x+tab_width-text_padding-close_width+2.f;
            widgets::PushStyleVar(widgets::StyleVar_ItemSpacing,Point(0,0));
            widgets::SetCursorScreenPos(tab_pos);
            const bool activated=widgets::InvisibleButton("##选择会话",Point(close_left-tab_pos.x,layout.tab_height));
            // The release of a double-click must not switch back to the source
            // after its new tab has been selected. Keep keyboard activation.
            if(widgets::IsItemClicked()||(activated&&!widgets::IsMouseReleased(widgets::MouseButton_Left))) {
                v.selected=s.id;v.selection.start(0,1,now,std::chrono::duration<double>(motion.selection),Easing::EaseOutCubic,v.reduced_motion);v.terminal_focus=false;
            }
            const bool tab_hovered=widgets::IsItemHovered();
            duplicate_on_double_click(s,"会话标签名称");
            if(v.reveal_tab==s.id){widgets::SetScrollHereX(0.5f);v.reveal_tab=0;}
            widgets::SetCursorScreenPos(Point(close_left,tab_pos.y));
            if(widgets::InvisibleButton("##关闭会话",Point(close_width,layout.tab_height))) {v.close_session=s.id;v.close_title=s.title;v.close_pending=true;}
            const bool close_hovered=widgets::IsItemHovered();
            const Point close_center(close_left+close_width*0.5f,center_y);
            if(close_hovered)dl->AddCircleFilled(close_center,9.f,fade_color(v.theme.ink,0.12f),20);
            const Color cross=close_hovered?v.theme.ink:fade_color(v.theme.muted,0.85f);
            dl->AddLine(Point(close_center.x-3.f,close_center.y-3.f),Point(close_center.x+3.f,close_center.y+3.f),cross,1.25f);
            dl->AddLine(Point(close_center.x+3.f,close_center.y-3.f),Point(close_center.x-3.f,close_center.y+3.f),cross,1.25f);
            widgets::PopStyleVar();
            if(close_hovered)widgets::SetTooltip("断开或关闭此会话");
            v.hover_anim.observe(tab_key,tab_hovered,now,v.reduced_motion);
            widgets::PopID();
        }
        if(!tabs.empty()) {
            widgets::SetCursorScreenPos(rail_origin);
            widgets::Dummy(Point(std::max(1.f,cursor_x-layout.tab_gap),layout.tab_height));
        }
        widgets::EndChild();
        widgets::PopStyleColor();
    };
    if(session_layout)session_tabs();
    auto welcome_page=[&]{
        widgets::SetCursorPosY(widgets::GetCursorPosY()+std::clamp(v.page_offset_y,-16.f,20.f));
        widgets::PushStyleVar(widgets::StyleVar_Alpha,v.page_alpha);
        widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
        widgets::BeginChild("欢迎卡片",Point(0,0),false);
        const Point region=widgets::GetContentRegionAvail();
        const float block=std::max(1.f,std::min(560.f,region.x-std::min(48.f,region.x*0.08f)));
        const float center_x=widgets::GetCursorPosX()+region.x*0.5f;
        const bool compact=widgets::GetWindowHeight()<460.f||block<300.f;
        auto centered_text=[&](const char* text){
            const float w=std::min(block,widgets::CalcTextSize(text).x);
            widgets::SetCursorPosX(center_x-w*0.5f);
            widgets::PushTextWrapPos(center_x+block*0.5f);
            widgets::TextUnformatted(text);
            widgets::PopTextWrapPos();
        };
        const float icon_size=compact?48.f:62.f;
        widgets::SetCursorPosY(widgets::GetCursorPosY()+(compact?layout.welcome_top_min:std::max(layout.welcome_top_min,widgets::GetWindowHeight()*layout.welcome_top_ratio)));
        widgets::SetCursorPosX(center_x-icon_size*0.5f);
        const Point icon_pos=widgets::GetCursorScreenPos();
        const Point icon_c(icon_pos.x+icon_size*0.5f,icon_pos.y+icon_size*0.5f);
        auto* dl=widgets::GetWindowDrawList();
        draw_soft_orb(dl,icon_c,icon_size+10.f,fade_color(v.theme.accent,v.theme.dark?0.42f:0.32f));
        dl->AddCircleFilled(icon_c,icon_size*0.5f+11.f,fade_color(v.theme.glass_bg_strong,v.theme.dark?0.42f:0.68f),48);
        dl->AddCircle(icon_c,icon_size*0.5f+11.f,fade_color(v.theme.glass_rim_top,0.75f),48,1.15f);
        v.draw_brand_icon(icon_pos,icon_size);
        widgets::Dummy(Point(icon_size,icon_size+8.f));
        if(fonts.heading)widgets::PushFont(fonts.heading);
        centered_text("下一段旅程，从安全连接开始");
        if(fonts.heading)widgets::PopFont();
        const std::string sub_text=std::string("欢迎使用 JianSSH。设备库目前")+(m.hosts.empty()?"为空":"已就绪")+"。这里不展示模拟服务器或虚构的监控数据。";
        widgets::PushStyleColor(widgets::Col_Text,tone(v.theme.muted));
        centered_text(sub_text.c_str());
        widgets::PopStyleColor();

        // Allocate the whole card once. Paint and hit-test in that rectangle,
        // instead of advancing separate cursors for the glass, steps and CTA.
        const float card_w=std::min(block,452.f);
        const float pad_x=std::min(18.f,card_w*0.08f), pad_y=compact?9.f:12.f;
        const float inner_w=std::max(1.f,card_w-2.f*pad_x);
        const float steps_w=std::min(inner_w,320.f), text_w=std::max(1.f,steps_w-38.f);
        const char* steps[]={"新增设备或使用快速连接","独立核对首次连接的服务器指纹","在真实终端中开始工作"};
        std::array<float,3> text_h{};
        const float step_gap=compact?4.f:6.f;
        float steps_h=2.f*step_gap;
        for(int i=0;i<3;++i){
            text_h[i]=widgets::CalcTextSize(steps[i],nullptr,false,text_w).y;
            steps_h+=std::max(25.f,text_h[i]);
        }
        const float button_w=std::min(inner_w,layout.welcome_button_width);
        const float button_h=std::max(layout.button_height_xl,widgets::GetFrameHeight());
        const float card_h=2.f*pad_y+steps_h+layout.item_spacing+button_h;
        widgets::SetCursorPosX(center_x-card_w*0.5f);
        const Point card_a=widgets::GetCursorScreenPos();
        widgets::Dummy(Point(card_w,card_h));
        const Point after_card=widgets::GetCursorScreenPos();
        draw_glass_panel(dl,card_a,Point(card_a.x+card_w,card_a.y+card_h),20.f,v.theme,v.page_alpha,false,0.045f,true);
        const float steps_x=card_a.x+(card_w-steps_w)*0.5f;
        float y=card_a.y+pad_y;
        for(int i=0;i<3;++i){
            const float row_h=std::max(25.f,text_h[i]);
            const Point badge_c(steps_x+13.f,y+row_h*0.5f);
            dl->AddCircleFilled(badge_c,12.5f,fade_color(v.theme.accent,v.theme.dark?0.22f:0.14f),28);
            dl->AddCircle(badge_c,12.5f,fade_color(v.theme.dark?v.theme.accent_hover:v.theme.accent,0.58f),28,1.05f);
            char number[4];std::snprintf(number,sizeof(number),"%02d",i+1);
            const float nw=widgets::CalcTextSize(number).x;
            dl->AddText(Point(badge_c.x-nw*0.5f,badge_c.y-widgets::GetFontSize()*0.5f),
                        v.theme.dark?v.theme.accent_hover:v.theme.accent,number);
            dl->AddText(widgets::GetFont(),widgets::GetFontSize(),Point(steps_x+38.f,y+(row_h-text_h[i])*0.5f),v.theme.ink,steps[i],nullptr,text_w);
            y+=row_h+step_gap;
        }
        widgets::SetCursorScreenPos(Point(card_a.x+(card_w-button_w)*0.5f,card_a.y+card_h-pad_y-button_h));
        if(v.button("开始第一次连接",Point(button_w,button_h),"开始第一次连接",ButtonKind::Primary)){v.prepare_connection(chosen?*chosen:store::Host{},m);v.connect_pending=true;}
        widgets::SetCursorScreenPos(after_card);
        widgets::PushStyleColor(widgets::Col_Text,tone(v.theme.muted));
        centered_text("设备配置保存在本机；密码不写入设备库。连接与认证在后台执行，界面不会阻塞等待网络。");
        widgets::PopStyleColor();
        widgets::EndChild();
        widgets::PopStyleColor();
        widgets::PopStyleVar();
    };
    if(active) {
        const bool can_files=active->type==app::SessionType::Ssh&&active->capabilities.file_transfer;
        const bool offer_retry=active->can_retry&&cb.retry;
        const char* action_label=offer_retry?"重试连接":active->connected?"断开连接":"结束会话";
        static const char* view_labels[]={"终端","文件传输"};
        const float seg_width=can_files?v.segmented_width(view_labels,2):0.f;
        const float action_width=widgets::CalcTextSize(action_label).x+24.f;
        // The tab already has a close button. On a narrow toolbar keep Retry
        // available instead of hiding it along with the redundant close action.
        const bool show_action=offer_retry||header_width>=seg_width+action_width+95.f;
        const bool action_inline=!can_files||header_width>=seg_width+action_width+10.f;
        const float right_width=seg_width+(show_action&&action_inline?action_width+(can_files?10.f:0.f):0.f);
        const bool status_inline=widgets::GetContentRegionAvail().x>=right_width+85.f;
        const float status_max=status_inline?widgets::GetContentRegionAvail().x-right_width-28.f:widgets::GetContentRegionAvail().x-18.f;
        const Point status_pos=widgets::GetCursorScreenPos();
        const auto status_label=elide(widgets::GetFont(),widgets::GetFontSize(),active->status,status_max);
        const float status_width=widgets::GetContentRegionAvail().x-(status_inline&&right_width>0.f?right_width+12.f:0.f);
        status_hit("##会话状态栏",Point(std::max(1.f,status_width),std::max(18.f,widgets::GetTextLineHeight())));
        {
            auto* dl=widgets::GetWindowDrawList();
            const Color dot=active->connected?v.theme.success:v.theme.muted;
            dl->AddCircleFilled(Point(status_pos.x+5,status_pos.y+9),3.2f,dot);
            if(active->connected)dl->AddCircle(Point(status_pos.x+5,status_pos.y+9),6.2f,fade_color(dot,0.24f),18,1.f);
        }
        widgets::GetWindowDrawList()->AddText(Point(status_pos.x+14.f,status_pos.y),v.theme.muted,status_label.c_str());
        const float label_end=widgets::GetItemRectMax().x-widgets::GetWindowPos().x;
        if(status_inline&&right_width>0)widgets::SameLine(std::max(label_end+12.f,content_right-right_width));
        if(can_files) {
            const int clicked=v.segmented("视图切换",view_labels,2,v.view);
            if(clicked>=0)v.view=clicked;
            if(show_action&&action_inline)widgets::SameLine(0,10.f);
        }
        if(show_action&&v.button(action_label,Point(action_width,layout.button_height_small),offer_retry?"重试会话":"断开会话",offer_retry?ButtonKind::Primary:ButtonKind::Secondary)) {
            if(offer_retry)retry_source=active->id;
            else {v.close_session=active->id;v.close_title=active->title;v.close_pending=true;}
        }
        if(!active->error.empty()) {
            if(active->type==app::SessionType::Serial) v.serial_error("##串口会话错误",active->error);
            else widgets::TextColored(tone(v.theme.danger),"%s",active->error.c_str());
        }
        const app::SessionView* shown=nullptr;
        if(v.page_session)for(const auto& s:m.sessions)if(s.id==v.page_session)shown=&s;
        if(!shown) welcome_page();
        else {
            const bool shown_monitor=v.page_view==0&&shown->type==app::SessionType::Ssh&&shown->capabilities.monitor&&
                widgets::GetContentRegionAvail().x>=580.f&&widgets::GetContentRegionAvail().y>=300.f;
            const float bar_space=shown_monitor?layout.metrics_bar_height+widgets::GetStyle().ItemSpacing.y:0.f;
            const float sx=std::clamp(v.page_offset_x,-26.f,26.f);
            const float sy=std::clamp(v.page_offset_y,-18.f,18.f);
            const float base_x=widgets::GetCursorPosX();
            widgets::SetCursorPos(Point(base_x+sx,widgets::GetCursorPosY()+sy));
            widgets::PushStyleVar(widgets::StyleVar_Alpha,v.page_alpha);
            const float view_height=std::max(1.f,widgets::GetContentRegionAvail().y-bar_space);
            const widgets::WindowFlags scroll_flags=v.page_view==0?widgets::WindowFlags_NoScrollbar|widgets::WindowFlags_NoScrollWithMouse:widgets::WindowFlags_None;
            widgets::PushStyleColor(widgets::Col_ChildBg,rgba(0,0,0,0));
            widgets::BeginChild("会话视图",Point(std::max(1.f,header_width),view_height),false,scroll_flags);
            if(v.page_view==0)v.terminal(*shown,cb,fonts); else v.files(*shown,m,cb);
            widgets::EndChild();
            widgets::PopStyleColor();
            if(shown_monitor){widgets::SetCursorPosX(base_x);v.metrics_bar(*shown,m,cb);}
            widgets::PopStyleVar();
        }
    } else {
        welcome_page();
    }
    widgets::EndChild();
    widgets::PopStyleColor();
    }
    // Status bar: a hairline and a quiet summary, matching a macOS footer.
    {
        const Point status_origin=widgets::GetCursorScreenPos();
        const float status_width=std::min(layout.status_bar_max_width,widgets::GetContentRegionAvail().x);
        const float status_right=status_origin.x-widgets::GetWindowPos().x+status_width;
        auto* dl=widgets::GetWindowDrawList();
        dl->AddLine(Point(status_origin.x,status_origin.y+1.f),Point(status_origin.x+status_width,status_origin.y+1.f),fade_color(v.theme.separator,0.65f));
        widgets::SetCursorPosY(widgets::GetCursorPosY()+layout.status_bar_top_inset);
        const Point row=widgets::GetCursorScreenPos();
        dl->AddCircleFilled(Point(row.x+4.f,row.y+9.f),3.f,v.theme.accent);
        widgets::Dummy(Point(12,18));widgets::SameLine();
        widgets::TextColored(tone(v.theme.muted),"%zu 台设备  ·  %zu 个会话",m.hosts.size(),m.sessions.size());
        const float left_end=widgets::GetItemRectMax().x-widgets::GetWindowPos().x;
        std::string theme_status=std::string("外观：")+theme_mode_label(m.settings.theme);
        if(m.settings.theme==app::ThemeMode::System)theme_status+=v.theme.dark?" · 深色":" · 浅色";
        const float theme_room=status_right-left_end-20.f;
        if(widgets::CalcTextSize(theme_status.c_str()).x>theme_room)
            theme_status=elide(widgets::GetFont(),widgets::GetFontSize(),theme_status,theme_room);
        const float right_width=widgets::CalcTextSize(theme_status.c_str()).x;
        const float right_start=status_right-right_width;
        if(!m.notice.empty()) {
            const float notice_room=right_start-left_end-30.f;
            if(notice_room>40.f) {
                const std::string notice=elide(widgets::GetFont(),widgets::GetFontSize(),m.notice,notice_room);
                dl->AddText(widgets::GetFont(),widgets::GetFontSize(),Point(widgets::GetWindowPos().x+left_end+18.f,row.y+1.f),
                    fade_color(v.theme.muted,notice_alpha),notice.c_str());
            }
        }
        if(!theme_status.empty()&&right_start>=left_end+20.f){
            widgets::SameLine(right_start);
            v.label(theme_status);
        }
        if(active&&active->connected){
            widgets::SetCursorScreenPos(status_origin);
            status_hit("##全局状态栏",Point(status_width,footer_height));
        }
    }
    v.dialogs(m,cb);
    v.feature_dialogs(m,cb);
    widgets::End();pop_theme();widgets::PopStyleVar(17);
    if(fonts.regular)widgets::PopFont();
    // Dispatch only after releasing every reference to the current model:
    // a facade is allowed to publish/reallocate the session list immediately.
    if(retry_source){
        v.browsers.erase(retry_source);
        std::erase_if(v.pending_conflicts,[&](const auto& c){return c.session_id==retry_source;});
        if(v.pending_conflicts.empty()){v.conflict_batch_total=0;v.conflict_apply_all=false;v.conflict_pending=false;}
        if(v.paste_session==retry_source){v.clear_paste();v.paste_pending=false;}
        v.resized_session=0;v.selection_session=0;v.terminal_mouse_buttons=0;
        v.terminal_focus=v.restore_terminal_focus=false;
        cb.retry(retry_source);
    } else if(duplicate_source||open_host_id){
        const auto id=open_host_id?cb.open_host(open_host_id):cb.duplicate(duplicate_source);
        if(id){
            v.narrow_devices=false;
            v.selected=v.reveal_tab=id;v.view=0;
            v.terminal_focus=v.restore_terminal_focus=false;
            v.selection.start(0,1,now,std::chrono::duration<double>(motion.selection),Easing::EaseOutCubic,v.reduced_motion);
        }
    }
}
} // namespace jianssh::ui
