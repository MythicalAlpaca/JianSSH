package com.jianssh.android;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.LinearLayout;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

public final class MainActivity extends Activity implements NativeBridge.PlatformCallbacks {
    private static final int REQ_PICK_KEY = 4101;

    private NativeBridge bridge;
    private LinearLayout rootLayout;
    private LinearLayout shortcutBar;
    private SouiHostView hostView;
    private volatile boolean ctrlSticky = false;
    private volatile boolean altSticky = false;
    private boolean currentDark = true;
    private Button ctrlBtn;
    private Button altBtn;
    private final java.util.List<Button> shortcutButtons = new java.util.ArrayList<>();
    private final AtomicReference<CountDownLatch> pickerLatch = new AtomicReference<>();
    private final AtomicReference<String> pickerResult = new AtomicReference<>("");

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);

        bridge = new NativeBridge(this);
        float density = getResources().getDisplayMetrics().density;
        bridge.nativeInit(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath(), density);

        rootLayout = new LinearLayout(this);
        rootLayout.setOrientation(LinearLayout.VERTICAL);
        rootLayout.setBackgroundColor(Color.parseColor("#0B1120"));
        rootLayout.setOnApplyWindowInsetsListener((v, insets) -> {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                Insets sys = insets.getInsets(
                        WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout()
                        | WindowInsets.Type.ime());
                Log.i("JianSSH", "applyWindowInsets L=" + sys.left + " T=" + sys.top
                        + " R=" + sys.right + " B=" + sys.bottom);
                v.setPadding(sys.left, sys.top, sys.right, sys.bottom);
                return WindowInsets.CONSUMED;
            } else {
                int l = insets.getSystemWindowInsetLeft();
                int t = insets.getSystemWindowInsetTop();
                int r = insets.getSystemWindowInsetRight();
                int b = insets.getSystemWindowInsetBottom();
                Log.i("JianSSH", "applyWindowInsets(legacy) L=" + l + " T=" + t + " R=" + r + " B=" + b);
                v.setPadding(l, t, r, b);
                return insets.consumeSystemWindowInsets();
            }
        });

        hostView = new SouiHostView(this, bridge);
        hostView.setStickyModifierConsumer(() -> {
            int bits = (ctrlSticky ? 1 : 0) | (altSticky ? 2 : 0);
            if (bits != 0) {
                ctrlSticky = false;
                altSticky = false;
                runOnUiThread(this::updateModifierStyles);
            }
            return bits;
        });
        rootLayout.addView(hostView, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1.0f));

        shortcutBar = buildShortcutBar();
        rootLayout.addView(shortcutBar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        setContentView(rootLayout);
        syncSystemTheme(getResources().getConfiguration());
        rootLayout.requestApplyInsets();
    }

    private LinearLayout buildShortcutBar() {
        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(Color.parseColor("#0F172A"));
        bar.setPadding(8, 6, 8, 6);

        bar.addView(makeKeyButton("Esc", () -> sendKey(SouiHostView.KEY_ESCAPE)));
        bar.addView(makeKeyButton("Tab", () -> sendKey(SouiHostView.KEY_TAB)));
        ctrlBtn = makeKeyButton("Ctrl", () -> {
            ctrlSticky = !ctrlSticky;
            updateModifierStyles();
        });
        bar.addView(ctrlBtn);
        altBtn = makeKeyButton("Alt", () -> {
            altSticky = !altSticky;
            updateModifierStyles();
        });
        bar.addView(altBtn);
        bar.addView(makeKeyButton("↑", () -> sendKey(SouiHostView.KEY_UP)));
        bar.addView(makeKeyButton("↓", () -> sendKey(SouiHostView.KEY_DOWN)));
        bar.addView(makeKeyButton("←", () -> sendKey(SouiHostView.KEY_LEFT)));
        bar.addView(makeKeyButton("→", () -> sendKey(SouiHostView.KEY_RIGHT)));
        bar.addView(makeKeyButton("KB", this::toggleKeyboard));
        updateModifierStyles();
        return bar;
    }

    private Button makeKeyButton(String label, Runnable action) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(12);
        b.setTextColor(Color.WHITE);
        b.setBackgroundColor(Color.parseColor("#1E293B"));
        b.setPadding(12, 6, 12, 6);
        b.setMinimumWidth(0);
        b.setMinWidth(0);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1.0f);
        lp.setMargins(3, 0, 3, 0);
        b.setLayoutParams(lp);
        b.setOnClickListener(v -> action.run());
        shortcutButtons.add(b);
        return b;
    }

    private void updateModifierStyles() {
        int normalBg = Color.parseColor(currentDark ? "#242E42" : "#DCE5F2");
        int activeBg = Color.parseColor(currentDark ? "#1C90FF" : "#0060E0");
        int normalFg = Color.parseColor(currentDark ? "#F6F9FF" : "#0F172A");
        for (Button b : shortcutButtons) {
            boolean active = (b == ctrlBtn && ctrlSticky) || (b == altBtn && altSticky);
            b.setBackgroundColor(active ? activeBg : normalBg);
            b.setTextColor(active ? Color.WHITE : normalFg);
        }
    }

    private void sendKey(int key) {
        bridge.nativeKeyInput(key, true, false, ctrlSticky, false, altSticky, false);
        bridge.nativeKeyInput(key, false, false, false, false, false, false);
        ctrlSticky = false;
        altSticky = false;
        updateModifierStyles();
    }

    private void toggleKeyboard() {
        hostView.requestFocus();
        InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null) imm.toggleSoftInput(InputMethodManager.SHOW_FORCED, 0);
    }

    private void syncSystemTheme(Configuration config) {
        boolean dark = (config.uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        currentDark = dark;
        bridge.nativeSetSystemDark(dark);
        if (rootLayout != null) {
            rootLayout.setBackgroundColor(Color.parseColor(dark ? "#0B0E14" : "#E2E8F0"));
        }
        if (shortcutBar != null) {
            shortcutBar.setBackgroundColor(Color.parseColor(dark ? "#121721" : "#F5F8FC"));
        }
        updateModifierStyles();
        if (getWindow().peekDecorView() == null) return;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                        | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                controller.setSystemBarsAppearance(dark ? 0 : mask, mask);
            }
        } else {
            View decor = getWindow().getDecorView();
            int flags = decor.getSystemUiVisibility();
            if (dark) {
                flags &= ~View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            } else {
                flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            }
            decor.setSystemUiVisibility(flags);
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        syncSystemTheme(newConfig);
    }

    @Override
    protected void onResume() {
        super.onResume();
        bridge.nativeFocusChanged(true);
        hostView.startLoop();
    }

    @Override
    protected void onPause() {
        hostView.stopLoop();
        bridge.nativeFocusChanged(false);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        hostView.stopLoop();
        bridge.nativeShutdown();
        super.onDestroy();
    }

    @Override
    public String getClipboard() {
        final AtomicReference<String> out = new AtomicReference<>("");
        final CountDownLatch latch = new CountDownLatch(1);
        runOnUiThread(() -> {
            try {
                ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                if (cm != null && cm.hasPrimaryClip() && cm.getPrimaryClip() != null
                        && cm.getPrimaryClip().getItemCount() > 0) {
                    CharSequence cs = cm.getPrimaryClip().getItemAt(0).coerceToText(this);
                    if (cs != null) out.set(cs.toString());
                }
            } finally {
                latch.countDown();
            }
        });
        try { latch.await(1, TimeUnit.SECONDS); } catch (InterruptedException ignored) {}
        return out.get();
    }

    @Override
    public void setClipboard(String text) {
        runOnUiThread(() -> {
            ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (cm != null) cm.setPrimaryClip(ClipData.newPlainText("JianSSH", text != null ? text : ""));
        });
    }

    @Override
    public String pickKeyFileBlocking() {
        CountDownLatch latch = new CountDownLatch(1);
        pickerResult.set("");
        pickerLatch.set(latch);
        runOnUiThread(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, REQ_PICK_KEY);
        });
        try { latch.await(5, TimeUnit.MINUTES); } catch (InterruptedException ignored) {}
        return pickerResult.get();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PICK_KEY) {
            String path = "";
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                path = stageUriToTempKey(data.getData());
            }
            pickerResult.set(path);
            CountDownLatch latch = pickerLatch.getAndSet(null);
            if (latch != null) latch.countDown();
        }
    }

    private String stageUriToTempKey(Uri uri) {
        File tmp = new File(getCacheDir(), "picked_key.tmp");
        try (InputStream in = getContentResolver().openInputStream(uri);
             FileOutputStream out = new FileOutputStream(tmp)) {
            if (in == null) return "";
            byte[] buf = new byte[4096];
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
            tmp.setReadable(true, true);
            tmp.setWritable(true, true);
            return tmp.getAbsolutePath();
        } catch (Exception e) {
            return "";
        }
    }
}
