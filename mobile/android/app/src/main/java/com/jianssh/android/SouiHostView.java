package com.jianssh.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.text.InputType;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.VelocityTracker;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.widget.OverScroller;

public final class SouiHostView extends View implements Choreographer.FrameCallback {
    // Must stay in exact sync with jianssh::ui::widgets::Key in include/jianssh/ui/surface.hpp
    public static final int KEY_A = 0;
    public static final int KEY_F1 = 26;
    public static final int KEY_ENTER = 38;
    public static final int KEY_KEYPAD_ENTER = 39;
    public static final int KEY_TAB = 40;
    public static final int KEY_BACKSPACE = 41;
    public static final int KEY_ESCAPE = 42;
    public static final int KEY_UP = 43;
    public static final int KEY_DOWN = 44;
    public static final int KEY_LEFT = 45;
    public static final int KEY_RIGHT = 46;
    public static final int KEY_INSERT = 47;
    public static final int KEY_DELETE = 48;
    public static final int KEY_HOME = 49;
    public static final int KEY_END = 50;
    public static final int KEY_PAGE_UP = 51;
    public static final int KEY_PAGE_DOWN = 52;
    public static final int KEY_LEFT_BRACKET = 53;
    public static final int KEY_RIGHT_BRACKET = 54;
    public static final int KEY_BACKSLASH = 55;
    public static final int KEY_SPACE = 56;

    // Cap software-rendered pixel count on 3K+ tablets so animations stay smooth
    // while preserving crisp ~330 DPI font rasterization (~1.5x on 3K, 1:1 on 1080p).
    private static final double MAX_RENDER_PIXELS = 2_800_000.0;

    public interface StickyModifierConsumer {
        int consumeModifiers(); // bit 0 = ctrl, bit 1 = alt
    }

    private final NativeBridge bridge;
    private final ScaleGestureDetector scaleDetector;
    private final OverScroller scroller;
    private final Paint bitmapPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Rect srcRect = new Rect();
    private final RectF dstRect = new RectF();
    private final Object bitmapLock = new Object();
    private final Object renderLock = new Object();

    private StickyModifierConsumer stickyConsumer;
    private VelocityTracker velocityTracker;
    private Bitmap frontBitmap;
    private Bitmap backBitmap;
    private Thread renderThread;
    private volatile boolean running = false;
    private volatile int viewWidth = 0;
    private volatile int viewHeight = 0;
    private boolean frameRequested = false;

    private long lastDownTime = 0;
    private float lastTouchY = 0;
    private int lastFlingY = 0;
    private boolean scaling = false;

    public SouiHostView(Context context, NativeBridge bridge) {
        super(context);
        this.bridge = bridge;
        this.scroller = new OverScroller(context);
        this.scaleDetector = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            @Override
            public boolean onScaleBegin(ScaleGestureDetector detector) {
                scaling = true;
                return true;
            }
            @Override
            public boolean onScale(ScaleGestureDetector detector) {
                bridge.nativeAdjustScale(detector.getScaleFactor());
                requestRenderFrame();
                return true;
            }
            @Override
            public void onScaleEnd(ScaleGestureDetector detector) {
                scaling = false;
            }
        });
        setFocusable(true);
        setFocusableInTouchMode(true);
    }

    public void setStickyModifierConsumer(StickyModifierConsumer consumer) {
        this.stickyConsumer = consumer;
    }

    public void startLoop() {
        if (!running) {
            running = true;
            renderThread = new Thread(this::renderLoop, "JianSSH-Render");
            renderThread.start();
            requestRenderFrame();
            Choreographer.getInstance().postFrameCallback(this);
        }
    }

    public void stopLoop() {
        running = false;
        Choreographer.getInstance().removeFrameCallback(this);
        synchronized (renderLock) {
            renderLock.notifyAll();
        }
        Thread t = renderThread;
        renderThread = null;
        if (t != null) {
            try {
                t.join(1500);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
        }
    }

    private void requestRenderFrame() {
        synchronized (renderLock) {
            frameRequested = true;
            renderLock.notify();
        }
    }

    private void renderLoop() {
        while (running) {
            synchronized (renderLock) {
                while (running && !frameRequested) {
                    try {
                        renderLock.wait(50);
                    } catch (InterruptedException ignored) {
                        return;
                    }
                }
                if (!running) break;
                frameRequested = false;
            }

            int vw = viewWidth;
            int vh = viewHeight;
            if (vw <= 0 || vh <= 0) continue;

            int bw = vw;
            int bh = vh;
            double pixels = (double) vw * (double) vh;
            if (pixels > MAX_RENDER_PIXELS) {
                double ratio = Math.sqrt(MAX_RENDER_PIXELS / pixels);
                bw = Math.max(320, (int) Math.round(vw * ratio));
                bh = Math.max(320, (int) Math.round(vh * ratio));
            }

            if (backBitmap == null || backBitmap.getWidth() != bw || backBitmap.getHeight() != bh) {
                if (backBitmap != null) backBitmap.recycle();
                backBitmap = Bitmap.createBitmap(bw, bh, Bitmap.Config.ARGB_8888);
            }

            if (bridge.nativeRenderBitmap(backBitmap)) {
                synchronized (bitmapLock) {
                    Bitmap tmp = frontBitmap;
                    frontBitmap = backBitmap;
                    backBitmap = tmp;
                }
                postInvalidate();
            }
        }
    }

    @Override
    public void doFrame(long frameTimeNanos) {
        if (!running) return;
        if (scroller.computeScrollOffset()) {
            int curY = scroller.getCurrY();
            int dy = curY - lastFlingY;
            lastFlingY = curY;
            if (dy != 0) bridge.nativePointerScroll(dy / 48.0f);
        }
        requestRenderFrame();
        Choreographer.getInstance().postFrameCallback(this);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        viewWidth = w;
        viewHeight = h;
        if (w > 0 && h > 0) {
            bridge.nativeResize(w, h, getResources().getDisplayMetrics().density);
            requestRenderFrame();
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        synchronized (bitmapLock) {
            if (frontBitmap != null && !frontBitmap.isRecycled()) {
                srcRect.set(0, 0, frontBitmap.getWidth(), frontBitmap.getHeight());
                dstRect.set(0f, 0f, getWidth(), getHeight());
                canvas.drawBitmap(frontBitmap, srcRect, dstRect, bitmapPaint);
            }
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        scaleDetector.onTouchEvent(event);
        if (scaling || event.getPointerCount() > 1) return true;
        if (velocityTracker == null) velocityTracker = VelocityTracker.obtain();
        velocityTracker.addMovement(event);

        float x = event.getX();
        float y = event.getY();
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: {
                if (!scroller.isFinished()) scroller.abortAnimation();
                requestFocus();
                long now = event.getEventTime();
                boolean dbl = (now - lastDownTime) < 320;
                lastDownTime = now;
                lastTouchY = y;
                bridge.nativePointerButton(0, true, x, y, dbl);
                requestRenderFrame();
                return true;
            }
            case MotionEvent.ACTION_MOVE: {
                float dy = y - lastTouchY;
                lastTouchY = y;
                bridge.nativePointerMove(x, y);
                if (Math.abs(dy) > 3.0f) {
                    bridge.nativePointerScroll(dy / 48.0f);
                }
                requestRenderFrame();
                return true;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL: {
                bridge.nativePointerButton(0, false, x, y, false);
                velocityTracker.computeCurrentVelocity(1000);
                int vy = (int) velocityTracker.getYVelocity();
                if (Math.abs(vy) > 400) {
                    lastFlingY = 0;
                    scroller.fling(0, 0, 0, vy, 0, 0, -20000, 20000);
                }
                velocityTracker.recycle();
                velocityTracker = null;
                requestRenderFrame();
                return true;
            }
            default:
                return super.onTouchEvent(event);
        }
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return true;
    }

    private void sendKeyTap(int key, boolean ctrl, boolean alt) {
        bridge.nativeKeyInput(key, true, false, ctrl, false, alt, false);
        bridge.nativeKeyInput(key, false, false, false, false, false, false);
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_NONE;
        return new BaseInputConnection(this, false) {
            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                if (text != null && text.length() > 0) {
                    String s = text.toString();
                    int sticky = (stickyConsumer != null) ? stickyConsumer.consumeModifiers() : 0;
                    boolean ctrl = (sticky & 1) != 0;
                    boolean alt = (sticky & 2) != 0;
                    if ((ctrl || alt) && s.length() == 1) {
                        char ch = s.charAt(0);
                        int mapped = mapAsciiCtrlKey(ch);
                        if (mapped >= 0) {
                            sendKeyTap(mapped, ctrl, alt);
                            requestRenderFrame();
                            return true;
                        }
                    }
                    StringBuilder chunk = new StringBuilder();
                    for (int i = 0; i < s.length(); ++i) {
                        char ch = s.charAt(i);
                        if (ch == '\n' || ch == '\r') {
                            if (chunk.length() > 0) {
                                bridge.nativeTextInput(chunk.toString());
                                chunk.setLength(0);
                            }
                            sendKeyTap(KEY_ENTER, false, false);
                        } else {
                            chunk.append(ch);
                        }
                    }
                    if (chunk.length() > 0) {
                        bridge.nativeTextInput(chunk.toString());
                    }
                    requestRenderFrame();
                }
                return true;
            }

            @Override
            public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                for (int i = 0; i < beforeLength; ++i) {
                    sendKeyTap(KEY_BACKSPACE, false, false);
                }
                requestRenderFrame();
                return true;
            }
        };
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int action = event.getAction();
        boolean down = (action == KeyEvent.ACTION_DOWN);
        boolean up = (action == KeyEvent.ACTION_UP);
        if (!down && !up) return super.dispatchKeyEvent(event);
        int keyCode = event.getKeyCode();
        if (keyCode == KeyEvent.KEYCODE_VOLUME_UP || keyCode == KeyEvent.KEYCODE_VOLUME_DOWN) {
            return super.dispatchKeyEvent(event);
        }
        boolean ctrl = event.isCtrlPressed();
        boolean shift = event.isShiftPressed();
        boolean alt = event.isAltPressed();
        boolean meta = event.isMetaPressed();
        if (down && !ctrl && !alt && stickyConsumer != null) {
            int sticky = stickyConsumer.consumeModifiers();
            ctrl = (sticky & 1) != 0;
            alt = (sticky & 2) != 0;
        }
        int mapped = mapAndroidKey(keyCode);
        if (mapped >= 0) {
            bridge.nativeKeyInput(mapped, down, event.getRepeatCount() > 0, ctrl, shift, alt, meta);
            if (down && !ctrl && !alt && !meta) {
                int unicode = event.getUnicodeChar();
                if (unicode >= 32) {
                    bridge.nativeTextInput(new String(Character.toChars(unicode)));
                }
            }
            requestRenderFrame();
            return true;
        }
        if (down) {
            int unicode = event.getUnicodeChar();
            if (unicode >= 32) {
                bridge.nativeTextInput(new String(Character.toChars(unicode)));
                requestRenderFrame();
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private static int mapAsciiCtrlKey(char ch) {
        if (ch >= 'a' && ch <= 'z') return KEY_A + (ch - 'a');
        if (ch >= 'A' && ch <= 'Z') return KEY_A + (ch - 'A');
        if (ch == '[') return KEY_LEFT_BRACKET;
        if (ch == ']') return KEY_RIGHT_BRACKET;
        if (ch == '\\') return KEY_BACKSLASH;
        if (ch == ' ') return KEY_SPACE;
        return -1;
    }

    private static int mapAndroidKey(int kc) {
        if (kc >= KeyEvent.KEYCODE_A && kc <= KeyEvent.KEYCODE_Z) return KEY_A + (kc - KeyEvent.KEYCODE_A);
        if (kc >= KeyEvent.KEYCODE_F1 && kc <= KeyEvent.KEYCODE_F12) return KEY_F1 + (kc - KeyEvent.KEYCODE_F1);
        switch (kc) {
            case KeyEvent.KEYCODE_TAB: return KEY_TAB;
            case KeyEvent.KEYCODE_DPAD_LEFT: return KEY_LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return KEY_RIGHT;
            case KeyEvent.KEYCODE_DPAD_UP: return KEY_UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return KEY_DOWN;
            case KeyEvent.KEYCODE_PAGE_UP: return KEY_PAGE_UP;
            case KeyEvent.KEYCODE_PAGE_DOWN: return KEY_PAGE_DOWN;
            case KeyEvent.KEYCODE_MOVE_HOME: return KEY_HOME;
            case KeyEvent.KEYCODE_MOVE_END: return KEY_END;
            case KeyEvent.KEYCODE_INSERT: return KEY_INSERT;
            case KeyEvent.KEYCODE_FORWARD_DEL: return KEY_DELETE;
            case KeyEvent.KEYCODE_DEL: return KEY_BACKSPACE;
            case KeyEvent.KEYCODE_SPACE: return KEY_SPACE;
            case KeyEvent.KEYCODE_ENTER: return KEY_ENTER;
            case KeyEvent.KEYCODE_NUMPAD_ENTER: return KEY_KEYPAD_ENTER;
            case KeyEvent.KEYCODE_ESCAPE: return KEY_ESCAPE;
            case KeyEvent.KEYCODE_LEFT_BRACKET: return KEY_LEFT_BRACKET;
            case KeyEvent.KEYCODE_RIGHT_BRACKET: return KEY_RIGHT_BRACKET;
            case KeyEvent.KEYCODE_BACKSLASH: return KEY_BACKSLASH;
            default: return -1;
        }
    }
}
