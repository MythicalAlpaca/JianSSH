package com.jianssh.android;

import android.graphics.Bitmap;

public final class NativeBridge {
    static {
        System.loadLibrary("jianssh_mobile");
    }

    public interface PlatformCallbacks {
        String getClipboard();
        void setClipboard(String text);
        String pickKeyFileBlocking();
    }

    private final PlatformCallbacks callbacks;

    public NativeBridge(PlatformCallbacks callbacks) {
        this.callbacks = callbacks;
    }

    @SuppressWarnings("unused")
    public String getClipboardFromNative() {
        return callbacks != null ? callbacks.getClipboard() : "";
    }

    @SuppressWarnings("unused")
    public void setClipboardFromNative(String text) {
        if (callbacks != null) callbacks.setClipboard(text);
    }

    @SuppressWarnings("unused")
    public String pickKeyFileFromNative() {
        return callbacks != null ? callbacks.pickKeyFileBlocking() : "";
    }

    public native boolean nativeInit(String dataDir, String cacheDir, float density);
    public native void nativeResize(int widthPx, int heightPx, float density);
    public native void nativeAdjustScale(float factor);
    public native int nativeLogicalWidth();
    public native int nativeLogicalHeight();
    public native boolean nativeRenderBitmap(Bitmap bitmap);
    public native void nativePointerMove(float xPx, float yPx);
    public native void nativePointerButton(int button, boolean down, float xPx, float yPx, boolean doubleClick);
    public native void nativePointerScroll(float deltaLines);
    public native void nativeKeyInput(int key, boolean down, boolean repeat,
                                      boolean ctrl, boolean shift, boolean alt, boolean superKey);
    public native void nativeTextInput(String utf8);
    public native void nativeFocusChanged(boolean focused);
    public native void nativeSetSystemDark(boolean dark);
    public native boolean nativeWantTextInput();
    public native void nativeShutdown();
}
