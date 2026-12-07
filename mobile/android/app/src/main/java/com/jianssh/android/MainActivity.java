package com.jianssh.android;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.view.ViewGroup;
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
    private SouiHostView hostView;
    private boolean ctrlSticky = false;
    private boolean altSticky = false;
    private Button ctrlBtn;
    private Button altBtn;
    private final AtomicReference<CountDownLatch> pickerLatch = new AtomicReference<>();
    private final AtomicReference<String> pickerResult = new AtomicReference<>("");

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);

        bridge = new NativeBridge(this);
        float density = getResources().getDisplayMetrics().density;
        bridge.nativeInit(getFilesDir().getAbsolutePath(), getCacheDir().getAbsolutePath(), density);
        syncSystemTheme(getResources().getConfiguration());

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.parseColor("#0B1120"));

        hostView = new SouiHostView(this, bridge);
        root.addView(hostView, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1.0f));

        LinearLayout bar = buildShortcutBar();
        root.addView(bar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        setContentView(root);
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
        return b;
    }

    private void updateModifierStyles() {
        if (ctrlBtn != null) ctrlBtn.setBackgroundColor(Color.parseColor(ctrlSticky ? "#2563EB" : "#1E293B"));
        if (altBtn != null) altBtn.setBackgroundColor(Color.parseColor(altSticky ? "#2563EB" : "#1E293B"));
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
        bridge.nativeSetSystemDark(dark);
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
