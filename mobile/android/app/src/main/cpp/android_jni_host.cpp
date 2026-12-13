#include "jianssh_mobile_host.hpp"

#include <android/bitmap.h>
#include <android/log.h>
#include <atomic>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

JavaVM* g_vm = nullptr;
jobject g_bridge_obj = nullptr;
jmethodID g_get_clip = nullptr;
jmethodID g_set_clip = nullptr;
jmethodID g_pick_key = nullptr;

std::mutex g_render_mutex;
std::mutex g_input_mutex;
std::unique_ptr<jianssh::mobile::MobileHost> g_host;
std::atomic<int> g_logical_w{540};
std::atomic<int> g_logical_h{960};
std::atomic<bool> g_want_text_input{false};

struct PendingInput {
    enum class Kind {
        Resize, AdjustScale, PointerMove, PointerButton, PointerScroll,
        KeyInput, TextInput, FocusChanged, SystemDark
    } kind;
    int i1 = 0, i2 = 0;
    float f1 = 0.f, f2 = 0.f;
    bool b1 = false, b2 = false, b3 = false, b4 = false, b5 = false, b6 = false;
    std::string text;
};
std::vector<PendingInput> g_pending_inputs;

void enqueue_input(PendingInput item) {
    std::lock_guard<std::mutex> lock(g_input_mutex);
    if (item.kind == PendingInput::Kind::PointerMove && !g_pending_inputs.empty()
        && g_pending_inputs.back().kind == PendingInput::Kind::PointerMove) {
        g_pending_inputs.back() = std::move(item);
        return;
    }
    g_pending_inputs.push_back(std::move(item));
}

void drain_inputs_locked() {
    std::vector<PendingInput> batch;
    {
        std::lock_guard<std::mutex> lock(g_input_mutex);
        batch.swap(g_pending_inputs);
    }
    if (!g_host) return;
    for (const auto& ev : batch) {
        switch (ev.kind) {
            case PendingInput::Kind::Resize:
                g_host->resize(ev.i1, ev.i2, ev.f1);
                g_logical_w.store(g_host->logical_width(), std::memory_order_relaxed);
                g_logical_h.store(g_host->logical_height(), std::memory_order_relaxed);
                break;
            case PendingInput::Kind::AdjustScale:
                g_host->adjust_scale(ev.f1);
                g_logical_w.store(g_host->logical_width(), std::memory_order_relaxed);
                g_logical_h.store(g_host->logical_height(), std::memory_order_relaxed);
                break;
            case PendingInput::Kind::PointerMove:
                g_host->pointer_move_px(ev.f1, ev.f2);
                break;
            case PendingInput::Kind::PointerButton:
                g_host->pointer_button_px(ev.i1, ev.b1, ev.f1, ev.f2, ev.b2);
                break;
            case PendingInput::Kind::PointerScroll:
                g_host->pointer_scroll(ev.f1);
                break;
            case PendingInput::Kind::KeyInput:
                g_host->key_input(ev.i1, ev.b1, ev.b2, ev.b3, ev.b4, ev.b5, ev.b6);
                break;
            case PendingInput::Kind::TextInput:
                g_host->text_input(ev.text);
                break;
            case PendingInput::Kind::FocusChanged:
                g_host->focus_changed(ev.b1);
                break;
            case PendingInput::Kind::SystemDark:
                g_host->set_system_dark(ev.b1);
                break;
        }
    }
}

std::string jstring_to_utf8(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* chars = env->GetStringUTFChars(js, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(js, chars);
    return out;
}

JNIEnv* attach_env(bool& detached) {
    detached = false;
    if (!g_vm) return nullptr;
    JNIEnv* env = nullptr;
    const jint res = g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (res == JNI_OK) return env;
    if (res == JNI_EDETACHED && g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
        detached = true;
        return env;
    }
    return nullptr;
}

std::string call_java_get_clipboard() {
    bool detached = false;
    JNIEnv* env = attach_env(detached);
    if (!env || !g_bridge_obj || !g_get_clip) return {};
    auto js = static_cast<jstring>(env->CallObjectMethod(g_bridge_obj, g_get_clip));
    std::string out = jstring_to_utf8(env, js);
    if (js) env->DeleteLocalRef(js);
    if (detached) g_vm->DetachCurrentThread();
    return out;
}

void call_java_set_clipboard(std::string_view value) {
    bool detached = false;
    JNIEnv* env = attach_env(detached);
    if (!env || !g_bridge_obj || !g_set_clip) return;
    std::string tmp(value);
    jstring js = env->NewStringUTF(tmp.c_str());
    env->CallVoidMethod(g_bridge_obj, g_set_clip, js);
    if (js) env->DeleteLocalRef(js);
    if (detached) g_vm->DetachCurrentThread();
}

jianssh::mobile::PickerResult call_java_pick_key() {
    bool detached = false;
    JNIEnv* env = attach_env(detached);
    if (!env || !g_bridge_obj || !g_pick_key) return {{}, "文件选择器不可用。"};
    auto js = static_cast<jstring>(env->CallObjectMethod(g_bridge_obj, g_pick_key));
    std::string path = jstring_to_utf8(env, js);
    if (js) env->DeleteLocalRef(js);
    if (detached) g_vm->DetachCurrentThread();
    if (path.empty()) return {{}, {}};
    return {path, {}};
}

} // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    return JNI_VERSION_1_6;
}

JNIEXPORT jboolean JNICALL Java_com_jianssh_android_NativeBridge_nativeInit(
    JNIEnv* env, jobject thiz, jstring dataDir, jstring cacheDir, jfloat density) {
    std::lock_guard<std::mutex> lock(g_render_mutex);
    {
        std::lock_guard<std::mutex> ilock(g_input_mutex);
        g_pending_inputs.clear();
    }
    if (g_bridge_obj) {
        env->DeleteGlobalRef(g_bridge_obj);
        g_bridge_obj = nullptr;
    }
    g_bridge_obj = env->NewGlobalRef(thiz);
    jclass cls = env->GetObjectClass(thiz);
    g_get_clip = env->GetMethodID(cls, "getClipboardFromNative", "()Ljava/lang/String;");
    g_set_clip = env->GetMethodID(cls, "setClipboardFromNative", "(Ljava/lang/String;)V");
    g_pick_key = env->GetMethodID(cls, "pickKeyFileFromNative", "()Ljava/lang/String;");
    env->DeleteLocalRef(cls);

    try {
        g_host = std::make_unique<jianssh::mobile::MobileHost>(
            jstring_to_utf8(env, dataDir), jstring_to_utf8(env, cacheDir), static_cast<float>(density));
        g_host->set_clipboard_handlers(call_java_get_clipboard, call_java_set_clipboard);
        g_host->set_key_file_picker_handler(call_java_pick_key);
        g_logical_w.store(g_host->logical_width(), std::memory_order_relaxed);
        g_logical_h.store(g_host->logical_height(), std::memory_order_relaxed);
        return JNI_TRUE;
    } catch (const std::exception& e) {
        __android_log_print(ANDROID_LOG_ERROR, "JianSSH", "MobileHost init failed: %s", e.what());
        g_host.reset();
        return JNI_FALSE;
    }
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeResize(
    JNIEnv*, jobject, jint w, jint h, jfloat density) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::Resize;
    ev.i1 = w; ev.i2 = h; ev.f1 = density;
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeAdjustScale(
    JNIEnv*, jobject, jfloat factor) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::AdjustScale;
    ev.f1 = factor;
    enqueue_input(std::move(ev));
}

JNIEXPORT jint JNICALL Java_com_jianssh_android_NativeBridge_nativeLogicalWidth(JNIEnv*, jobject) {
    return g_logical_w.load(std::memory_order_relaxed);
}

JNIEXPORT jint JNICALL Java_com_jianssh_android_NativeBridge_nativeLogicalHeight(JNIEnv*, jobject) {
    return g_logical_h.load(std::memory_order_relaxed);
}

JNIEXPORT jboolean JNICALL Java_com_jianssh_android_NativeBridge_nativeRenderBitmap(
    JNIEnv* env, jobject, jobject bitmap) {
    if (!bitmap) return JNI_FALSE;
    AndroidBitmapInfo info{};
    if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS) return JNI_FALSE;
    if (info.format != ANDROID_BITMAP_FORMAT_RGBA_8888) return JNI_FALSE;
    void* pixels = nullptr;
    if (AndroidBitmap_lockPixels(env, bitmap, &pixels) != ANDROID_BITMAP_RESULT_SUCCESS || !pixels) return JNI_FALSE;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(g_render_mutex);
        drain_inputs_locked();
        if (g_host) {
            ok = g_host->render_rgba(static_cast<std::uint8_t*>(pixels),
                                     static_cast<int>(info.width),
                                     static_cast<int>(info.height),
                                     static_cast<int>(info.stride));
            g_want_text_input.store(g_host->want_text_input(), std::memory_order_relaxed);
        }
    }
    AndroidBitmap_unlockPixels(env, bitmap);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativePointerMove(
    JNIEnv*, jobject, jfloat x, jfloat y) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::PointerMove;
    ev.f1 = x; ev.f2 = y;
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativePointerButton(
    JNIEnv*, jobject, jint button, jboolean down, jfloat x, jfloat y, jboolean dbl) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::PointerButton;
    ev.i1 = button; ev.b1 = (down == JNI_TRUE); ev.f1 = x; ev.f2 = y; ev.b2 = (dbl == JNI_TRUE);
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativePointerScroll(
    JNIEnv*, jobject, jfloat dy) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::PointerScroll;
    ev.f1 = dy;
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeKeyInput(
    JNIEnv*, jobject, jint key, jboolean down, jboolean repeat,
    jboolean ctrl, jboolean shift, jboolean alt, jboolean superKey) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::KeyInput;
    ev.i1 = key;
    ev.b1 = (down == JNI_TRUE);
    ev.b2 = (repeat == JNI_TRUE);
    ev.b3 = (ctrl == JNI_TRUE);
    ev.b4 = (shift == JNI_TRUE);
    ev.b5 = (alt == JNI_TRUE);
    ev.b6 = (superKey == JNI_TRUE);
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeTextInput(
    JNIEnv* env, jobject, jstring text) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::TextInput;
    ev.text = jstring_to_utf8(env, text);
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeFocusChanged(
    JNIEnv*, jobject, jboolean focused) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::FocusChanged;
    ev.b1 = (focused == JNI_TRUE);
    enqueue_input(std::move(ev));
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeSetSystemDark(
    JNIEnv*, jobject, jboolean dark) {
    PendingInput ev{};
    ev.kind = PendingInput::Kind::SystemDark;
    ev.b1 = (dark == JNI_TRUE);
    enqueue_input(std::move(ev));
}

JNIEXPORT jboolean JNICALL Java_com_jianssh_android_NativeBridge_nativeWantTextInput(JNIEnv*, jobject) {
    return g_want_text_input.load(std::memory_order_relaxed) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeShutdown(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> lock(g_render_mutex);
    {
        std::lock_guard<std::mutex> ilock(g_input_mutex);
        g_pending_inputs.clear();
    }
    if (g_host) {
        g_host->shutdown();
        g_host.reset();
    }
    if (g_bridge_obj) {
        env->DeleteGlobalRef(g_bridge_obj);
        g_bridge_obj = nullptr;
    }
}

} // extern "C"
