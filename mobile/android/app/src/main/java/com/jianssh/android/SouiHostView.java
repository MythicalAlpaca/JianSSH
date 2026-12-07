package com.jianssh.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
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
    public static final int KEY_TAB = 0;
    public static final int KEY_LEFT = 1;
    public static final int KEY_RIGHT = 2;
    public static final int KEY_UP = 3;
    public static final int KEY_DOWN = 4;
    public static final int KEY_PAGE_UP = 5;
    public static final int KEY_PAGE_DOWN = 6;
    public static final int KEY_HOME = 7;
    public static final int KEY_END = 8;
    public static final int KEY_INSERT = 9;
    public static final int KEY_DELETE = 10;
    public static final int KEY_BACKSPACE = 11;
    public static final int KEY_SPACE = 12;
    public static final int KEY_ENTER = 13;
    public static final int KEY_ESCAPE = 14;
    public static final int KEY_A = 16;
    public static final int KEY_F1 = 42;

    private final NativeBridge bridge;
    private final ScaleGestureDetector scaleDetector;
    private final OverScroller scroller;
    private VelocityTracker velocityTracker;
    private Bitmap frameBitmap;
    private final Rect srcRect = new Rect();
    private final RectF dstRect = new RectF();
    private boolean running = false;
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

    public void startLoop() {
        if (!running) {
            running = true;
            Choreographer.getInstance().postFrameCallback(this);
        }
    }

    public void stopLoop() {
        running = false;
        Choreographer.getInstance().removeFrameCallback(this);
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
        invalidate();
        Choreographer.getInstance().postFrameCallback(this);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w > 0 && h > 0) {
            bridge.nativeResize(w, h, getResources().getDisplayMetrics().density);
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        int lw = bridge.nativeLogicalWidth();
        int lh = bridge.nativeLogicalHeight();
        if (lw <= 0 || lh <= 0) return;
        if (frameBitmap == null || frameBitmap.getWidth() != lw || frameBitmap.getHeight() != lh) {
            if (frameBitmap != null) frameBitmap.recycle();
            frameBitmap = Bitmap.createBitmap(lw, lh, Bitmap.Config.ARGB_8888);
        }
        if (bridge.nativeRenderBitmap(frameBitmap)) {
            srcRect.set(0, 0, lw, lh);
            dstRect.set(0, 0, getWidth(), getHeight());
            canvas.drawBitmap(frameBitmap, srcRect, dstRect, null);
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
                return true;
            }
            case MotionEvent.ACTION_MOVE: {
                float dy = y - lastTouchY;
                lastTouchY = y;
                bridge.nativePointerMove(x, y);
                if (Math.abs(dy) > 3.0f) {
                    bridge.nativePointerScroll(dy / 48.0f);
                }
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

    @Override
    public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_NONE;
        return new BaseInputConnection(this, false) {
            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                if (text != null && text.length() > 0) {
                    bridge.nativeTextInput(text.toString());
                }
                return true;
            }

            @Override
            public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                for (int i = 0; i < beforeLength; ++i) {
                    bridge.nativeKeyInput(KEY_BACKSPACE, true, false, false, false, false, false);
                    bridge.nativeKeyInput(KEY_BACKSPACE, false, false, false, false, false, false);
                }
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
        int mapped = mapAndroidKey(keyCode);
        if (mapped >= 0) {
            bridge.nativeKeyInput(mapped, down, event.getRepeatCount() > 0, ctrl, shift, alt, meta);
            if (down && !ctrl && !alt && !meta) {
                int unicode = event.getUnicodeChar();
                if (unicode >= 32) {
                    bridge.nativeTextInput(new String(Character.toChars(unicode)));
                }
            }
            return true;
        }
        if (down) {
            int unicode = event.getUnicodeChar();
            if (unicode >= 32) {
                bridge.nativeTextInput(new String(Character.toChars(unicode)));
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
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
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER: return KEY_ENTER;
            case KeyEvent.KEYCODE_ESCAPE: return KEY_ESCAPE;
            default: return -1;
        }
    }
}
