#include "jianssh_mobile_host.hpp"

#include <napi/native_api.h>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace {

std::mutex g_mutex;
std::unique_ptr<jianssh::mobile::MobileHost> g_host;
std::string g_clipboard;

std::string get_string_arg(napi_env env, napi_value val) {
    size_t len = 0;
    if (napi_get_value_string_utf8(env, val, nullptr, 0, &len) != napi_ok) return {};
    std::string s(len, '\0');
    napi_get_value_string_utf8(env, val, s.data(), len + 1, &len);
    return s;
}

double get_double_arg(napi_env env, napi_value val) {
    double v = 0;
    napi_get_value_double(env, val, &v);
    return v;
}

int32_t get_int_arg(napi_env env, napi_value val) {
    int32_t v = 0;
    napi_get_value_int32(env, val, &v);
    return v;
}

bool get_bool_arg(napi_env env, napi_value val) {
    bool v = false;
    napi_get_value_bool(env, val, &v);
    return v;
}

napi_value make_bool(napi_env env, bool v) {
    napi_value out = nullptr;
    napi_get_boolean(env, v, &out);
    return out;
}

napi_value make_int(napi_env env, int32_t v) {
    napi_value out = nullptr;
    napi_create_int32(env, v, &out);
    return out;
}

napi_value make_string(napi_env env, const std::string& s) {
    napi_value out = nullptr;
    napi_create_string_utf8(env, s.c_str(), s.size(), &out);
    return out;
}

napi_value napi_init_host(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    if (argc < 3) return make_bool(env, false);
    const std::string data_dir = get_string_arg(env, args[0]);
    const std::string cache_dir = get_string_arg(env, args[1]);
    const float density = static_cast<float>(get_double_arg(env, args[2]));
    std::lock_guard<std::mutex> lock(g_mutex);
    try {
        g_host = std::make_unique<jianssh::mobile::MobileHost>(data_dir, cache_dir, density);
        g_host->set_clipboard_handlers(
            []() { return g_clipboard; },
            [](std::string_view v) { g_clipboard.assign(v); }
        );
        return make_bool(env, true);
    } catch (...) {
        g_host.reset();
        return make_bool(env, false);
    }
}

napi_value napi_resize(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 3) {
        g_host->resize(get_int_arg(env, args[0]), get_int_arg(env, args[1]),
                       static_cast<float>(get_double_arg(env, args[2])));
    }
    return nullptr;
}

napi_value napi_adjust_scale(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 1) g_host->adjust_scale(static_cast<float>(get_double_arg(env, args[0])));
    return nullptr;
}

napi_value napi_logical_width(napi_env env, napi_callback_info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return make_int(env, g_host ? g_host->logical_width() : 540);
}

napi_value napi_logical_height(napi_env env, napi_callback_info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return make_int(env, g_host ? g_host->logical_height() : 960);
}

napi_value napi_render_frame(napi_env env, napi_callback_info info) {
    size_t argc = 3;
    napi_value args[3]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    if (argc < 3) return make_bool(env, false);
    void* data = nullptr;
    size_t byte_len = 0;
    if (napi_get_arraybuffer_info(env, args[0], &data, &byte_len) != napi_ok || !data) {
        return make_bool(env, false);
    }
    const int w = get_int_arg(env, args[1]);
    const int h = get_int_arg(env, args[2]);
    if (w <= 0 || h <= 0 || byte_len < static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) {
        return make_bool(env, false);
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_host) return make_bool(env, false);
    return make_bool(env, g_host->render_rgba(static_cast<std::uint8_t*>(data), w, h, w * 4));
}

napi_value napi_pointer_move(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 2) {
        g_host->pointer_move_px(static_cast<float>(get_double_arg(env, args[0])),
                                static_cast<float>(get_double_arg(env, args[1])));
    }
    return nullptr;
}

napi_value napi_pointer_button(napi_env env, napi_callback_info info) {
    size_t argc = 5;
    napi_value args[5]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 5) {
        g_host->pointer_button_px(get_int_arg(env, args[0]), get_bool_arg(env, args[1]),
                                  static_cast<float>(get_double_arg(env, args[2])),
                                  static_cast<float>(get_double_arg(env, args[3])),
                                  get_bool_arg(env, args[4]));
    }
    return nullptr;
}

napi_value napi_pointer_scroll(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 1) g_host->pointer_scroll(static_cast<float>(get_double_arg(env, args[0])));
    return nullptr;
}

napi_value napi_key_input(napi_env env, napi_callback_info info) {
    size_t argc = 7;
    napi_value args[7]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 7) {
        g_host->key_input(get_int_arg(env, args[0]), get_bool_arg(env, args[1]), get_bool_arg(env, args[2]),
                          get_bool_arg(env, args[3]), get_bool_arg(env, args[4]),
                          get_bool_arg(env, args[5]), get_bool_arg(env, args[6]));
    }
    return nullptr;
}

napi_value napi_text_input(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 1) g_host->text_input(get_string_arg(env, args[0]));
    return nullptr;
}

napi_value napi_set_system_dark(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host && argc >= 1) g_host->set_system_dark(get_bool_arg(env, args[0]));
    return nullptr;
}

napi_value napi_set_clipboard(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (argc >= 1) g_clipboard = get_string_arg(env, args[0]);
    return nullptr;
}

napi_value napi_get_clipboard(napi_env env, napi_callback_info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return make_string(env, g_clipboard);
}

napi_value napi_want_text_input(napi_env env, napi_callback_info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return make_bool(env, g_host && g_host->want_text_input());
}

napi_value napi_terminal_active(napi_env env, napi_callback_info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return make_bool(env, g_host && g_host->terminal_input_active());
}

napi_value napi_shutdown(napi_env, napi_callback_info) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) {
        g_host->shutdown();
        g_host.reset();
    }
    return nullptr;
}

EXTERN_C_START
static napi_value Init(napi_env env, napi_value exports) {
    napi_property_descriptor desc[] = {
        {"init", nullptr, napi_init_host, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"resize", nullptr, napi_resize, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"adjustScale", nullptr, napi_adjust_scale, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"logicalWidth", nullptr, napi_logical_width, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"logicalHeight", nullptr, napi_logical_height, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"renderFrame", nullptr, napi_render_frame, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"pointerMove", nullptr, napi_pointer_move, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"pointerButton", nullptr, napi_pointer_button, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"pointerScroll", nullptr, napi_pointer_scroll, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"keyInput", nullptr, napi_key_input, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"textInput", nullptr, napi_text_input, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setSystemDark", nullptr, napi_set_system_dark, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setClipboard", nullptr, napi_set_clipboard, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"getClipboard", nullptr, napi_get_clipboard, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"wantTextInput", nullptr, napi_want_text_input, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"terminalActive", nullptr, napi_terminal_active, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"shutdown", nullptr, napi_shutdown, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);
    return exports;
}
EXTERN_C_END

static napi_module jiansshOhosModule = {
    1, 0, nullptr, Init, "jianssh_ohos", nullptr, {0},
};

extern "C" __attribute__((constructor)) void RegisterJianSSHOhosModule(void) {
    napi_module_register(&jiansshOhosModule);
}

} // namespace
