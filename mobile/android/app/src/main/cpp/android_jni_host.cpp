#include "jianssh_mobile_host.hpp"

#include <android/bitmap.h>
#include <android/log.h>
#include <jni.h>
#include <memory>
#include <mutex>
#include <string>

namespace {

JavaVM* g_vm = nullptr;
jobject g_bridge_obj = nullptr;
jmethodID g_get_clip = nullptr;
jmethodID g_set_clip = nullptr;
jmethodID g_pick_key = nullptr;

std::mutex g_mutex;
std::unique_ptr<jianssh::mobile::MobileHost> g_host;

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
    std::lock_guard<std::mutex> lock(g_mutex);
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
        return JNI_TRUE;
    } catch (const std::exception& e) {
        __android_log_print(ANDROID_LOG_ERROR, "JianSSH", "MobileHost init failed: %s", e.what());
        g_host.reset();
        return JNI_FALSE;
    }
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeResize(
    JNIEnv*, jobject, jint w, jint h, jfloat density) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->resize(w, h, density);
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeAdjustScale(
    JNIEnv*, jobject, jfloat factor) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->adjust_scale(factor);
}

JNIEXPORT jint JNICALL Java_com_jianssh_android_NativeBridge_nativeLogicalWidth(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_host ? g_host->logical_width() : 540;
}

JNIEXPORT jint JNICALL Java_com_jianssh_android_NativeBridge_nativeLogicalHeight(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_host ? g_host->logical_height() : 960;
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
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_host) {
            ok = g_host->render_rgba(static_cast<std::uint8_t*>(pixels),
                                     static_cast<int>(info.width),
                                     static_cast<int>(info.height),
                                     static_cast<int>(info.stride));
        }
    }
    AndroidBitmap_unlockPixels(env, bitmap);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativePointerMove(
    JNIEnv*, jobject, jfloat x, jfloat y) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->pointer_move_px(x, y);
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativePointerButton(
    JNIEnv*, jobject, jint button, jboolean down, jfloat x, jfloat y, jboolean dbl) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->pointer_button_px(button, down == JNI_TRUE, x, y, dbl == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativePointerScroll(
    JNIEnv*, jobject, jfloat dy) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->pointer_scroll(dy);
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeKeyInput(
    JNIEnv*, jobject, jint key, jboolean down, jboolean repeat,
    jboolean ctrl, jboolean shift, jboolean alt, jboolean superKey) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) {
        g_host->key_input(key, down == JNI_TRUE, repeat == JNI_TRUE,
                          ctrl == JNI_TRUE, shift == JNI_TRUE, alt == JNI_TRUE, superKey == JNI_TRUE);
    }
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeTextInput(
    JNIEnv* env, jobject, jstring text) {
    std::string s = jstring_to_utf8(env, text);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->text_input(s);
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeFocusChanged(
    JNIEnv*, jobject, jboolean focused) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->focus_changed(focused == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeSetSystemDark(
    JNIEnv*, jobject, jboolean dark) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_host) g_host->set_system_dark(dark == JNI_TRUE);
}

JNIEXPORT jboolean JNICALL Java_com_jianssh_android_NativeBridge_nativeWantTextInput(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return (g_host && g_host->want_text_input()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_jianssh_android_NativeBridge_nativeShutdown(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> lock(g_mutex);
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
