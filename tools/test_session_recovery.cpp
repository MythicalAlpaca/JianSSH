// Linux controller integration test; run through test_session_recovery.py.
#include "jianssh/app/workspace_controller.hpp"
#include "jianssh/app/terminal.hpp"
#include "jianssh/ui/layout.hpp"
#include "jianssh/ui/surface.hpp"
#include <SDL.h>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
namespace app = jianssh::app;

// Deliver the same SDL events as the desktop loop to an off-screen SOUI canvas.
enum class Target { Footer, FirstTab, HostName, HostAddress };
static std::uint64_t double_click(app::WorkspaceController& controller, jianssh::ui::Surface& surface, Target target) {
    constexpr int width = 1100, height = 700;
    jianssh::ui::Workspace workspace;
    auto callbacks = controller.callbacks();
    const auto previous_settings = controller.model().settings;
    auto settings = previous_settings;
    settings.reduced_motion = true;
    callbacks.setting(settings);
    std::uint64_t copy = 0;
    int calls = 0;
    callbacks.duplicate = [&](std::uint64_t id) { ++calls; return copy = controller.callbacks().duplicate(id); };
    callbacks.open_host = [&](std::int64_t id) { ++calls; return copy = controller.callbacks().open_host(id); };
    auto frame = [&] {
        controller.tick();
        surface.begin(width, height, !workspace.terminal_input_active());
        workspace.draw(controller.model(), callbacks);
        surface.present(nullptr);
    };
    for (int i = 0; i < 4; ++i) frame();
    const auto& layout = jianssh::ui::layout;
    int x = 60, y = height - static_cast<int>(layout.session_padding + layout.status_bar_height / 2);
    if (target != Target::Footer) {
        const bool tab = target == Target::FirstTab;
        if (tab) {
            // Exercise the leading tab without relying on an earlier test's
            // scroll-to-reveal position for a newly created session.
            const auto bounds = surface.panel_bounds("会话标签");
            SDL_Event move{};
            move.type = SDL_MOUSEMOTION;
            move.motion.x = static_cast<int>(bounds[0] + 10);
            move.motion.y = static_cast<int>(bounds[1] + 10);
            surface.event(move); frame();
            SDL_Event wheel{};
            wheel.type = SDL_MOUSEWHEEL;
            wheel.wheel.preciseY = 100;
            surface.event(wheel); frame();
        }
        const auto bounds = surface.panel_bounds(tab ? "会话标签" : "设备滚动列表");
        if (bounds[2] <= bounds[0] || bounds[3] <= bounds[1]) throw std::runtime_error("click target not found");
        x = static_cast<int>(bounds[0] + (tab ? 35 : 60));
        const float row_offset = tab ? layout.tab_height / 2 :
            (target == Target::HostAddress ? layout.device_row_address_dy : layout.device_row_title_dy) + 8.f;
        y = static_cast<int>(bounds[1] + row_offset);
    }
    auto click = [&](unsigned count) {
        SDL_Event event{};
        event.button.type = SDL_MOUSEBUTTONDOWN;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.clicks = count;
        event.button.x = x;
        event.button.y = y;
        surface.event(event); frame();
        event.button.type = SDL_MOUSEBUTTONUP;
        surface.event(event); frame();
    };
    click(1); if (calls) throw std::runtime_error("single click duplicated a session");
    click(2); if (calls != 1) {
        std::cerr << "target=" << static_cast<int>(target) << " clicks=" << calls << " mouse=" << x << "," << y << '\n';
        throw std::runtime_error("double click did not dispatch exactly once");
    }
    callbacks.setting(previous_settings);
    return copy;
}

int main(int argc, char** argv) try {
    if (argc != 3) throw std::runtime_error("expected loopback port and temporary data directory");
    app::WorkspaceController controller(std::filesystem::path(argv[2]) / "jianssh.db");
    jianssh::ui::Surface surface;
    const auto& cb = controller.callbacks();
    const auto& model = controller.model();
    auto wait = [&](auto predicate, const char* message) {
        const auto deadline = std::chrono::steady_clock::now() + 8s;
        do {
            controller.tick();
            if (predicate()) return;
            std::this_thread::sleep_for(5ms);
        } while (std::chrono::steady_clock::now() < deadline);
        for (const auto& s : model.sessions) std::cerr << s.id << ": " << s.status << " " << s.error << '\n';
        throw std::runtime_error(message);
    };
    auto connect = [&](const char* user) {
        app::ConnectRequest request;
        request.host.hostname = "127.0.0.1";
        request.host.port = std::stoi(argv[1]);
        request.host.username = user;
        request.password = "wrong-1";
        cb.connect_saved(std::move(request));
    };
    auto session = [&](std::uint64_t id) -> const app::SessionView& {
        for (const auto& s : model.sessions) if (s.id == id) return s;
        throw std::runtime_error("session unexpectedly missing");
    };
    auto prompt = [&](std::uint64_t id, std::uint64_t previous = 0) {
        wait([&] { auto q = session(id).password_request_id; return q && q != previous; }, "missing password prompt");
        return session(id).password_request_id;
    };
    connect("recover");
    wait([&] { return model.trust.has_value(); }, "missing initial trust prompt");
    const auto original = model.trust->session_id;
    cb.trust(original, model.trust->request_id, true);
    const auto first = prompt(original);
    cb.answer_password(original, first, "wrong-2");
    const auto second = prompt(original, first);
    cb.answer_password(original, first, "stale-answer");
    cb.answer_password(original, second, "fixture-ok");
    wait([&] { return session(original).connected; }, "corrected password did not open a shell");

    const auto copy = double_click(controller, surface, Target::Footer);
    if (!copy || copy == original) throw std::runtime_error("no independent session");
    wait([&] { return model.sessions.size() == 2; }, "missing new tab");
    cb.answer_password(copy, prompt(copy), "fixture-ok");
    wait([&] { return session(copy).connected && session(original).connected; }, "copy disturbed original");
    cb.send(original, "drop-fixture");
    wait([&] { return session(original).can_retry; }, "transport loss did not enable retry");
    if (cb.duplicate(original)) throw std::runtime_error("duplicated a disconnected tab");
    cb.retry(original);
    cb.retry(original);  // A second click must not start another transport.
    cb.answer_password(original, prompt(original), "fixture-ok");
    wait([&] { return model.sessions.size() == 2 && session(original).connected; }, "retry did not restore tab");
    cb.send(copy, "still-alive");
    wait([&] { return session(copy).terminal->text().find("still-alive") != std::string::npos; }, "other shell was lost");

    connect("withdraw");
    wait([&] { return model.sessions.size() == 3 && model.sessions.back().can_retry; }, "peer withdrew password auth but client kept prompting");
    if (model.sessions.back().password_request_id) throw std::runtime_error("stale password prompt after refusal");
    connect("timeout");
    wait([&] { return model.sessions.size() == 4 && model.sessions.back().password_request_id; }, "missing prompt before peer timeout");
    wait([&] { const auto& s = model.sessions.back(); return s.can_retry && !s.password_request_id; }, "dead peer left an active password prompt");

    // Persist only in the test process. The rejected value must never be
    // reused when duplicating a session with a remembered credential.
    app::ConnectRequest remembered;
    remembered.host.hostname = "127.0.0.1";
    remembered.host.port = std::stoi(argv[1]);
    remembered.host.username = "remember";
    remembered.password = "wrong-1";
    remembered.save_to_workspace = remembered.save_password = true;
    remembered.policy = app::RememberPolicy::Session;
    cb.connect_saved(std::move(remembered));
    wait([&] { return model.sessions.size() == 5 && model.sessions.back().password_request_id; }, "missing saved-session prompt");
    const auto saved = model.sessions.back().id;
    cb.answer_password(saved, session(saved).password_request_id, "fixture-ok");
    wait([&] { return session(saved).connected && !model.connection_settings.empty() && model.connection_settings.front().has_saved_password; }, "corrected credential not remembered");
    auto auto_copy = cb.duplicate(saved);
    wait([&] { return model.sessions.size() == 6 && session(auto_copy).connected; }, "remembered session required a new password");
    for (auto target : {Target::HostName, Target::HostAddress, Target::FirstTab}) {
        const auto count = model.sessions.size();
        const auto id = double_click(controller, surface, target);
        if (!id) throw std::runtime_error("name/address did not create a session");
        wait([&] { return model.sessions.size() == count + 1; }, "double-click did not add one tab");
        // First tab is the transient 'recover' connection (not the active/last
        // tab or the saved 'remember' device). Its password must be requested.
        if (target == Target::FirstTab) cb.answer_password(id, prompt(id), "fixture-ok");
        wait([&] { return session(id).connected && session(saved).connected; }, "name/address connection failed");
    }
    // Home (no open tabs): double-click the saved address with Never policy.
    // Create the new tab and prompt locally without sending a blank password.
    auto host_id = model.hosts.front().id;
    cb.save_connection_settings(host_id, app::RememberPolicy::Never);
    for (const auto& s : model.sessions) cb.disconnect(s.id);
    wait([&] { return model.sessions.empty(); }, "did not return to the homepage");
    const auto home_id = double_click(controller, surface, Target::HostAddress);
    if (!home_id) throw std::runtime_error("homepage double click did not open the device");
    cb.answer_password(home_id, prompt(home_id), "fixture-ok");
    wait([&] { return session(home_id).connected; }, "homepage shortcut did not connect");
    controller.begin_shutdown();
    wait([&] { return controller.shutdown_complete(); }, "shutdown stalled");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
