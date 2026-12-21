// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.SystemClock;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.util.List;

/**
 * Optional translucent top-left indicator showing when GPU shaders/pipelines are compiling live.
 */
final class ShaderCompileOverlay extends TextView {
    private static final long SAMPLE_MS = 250;
    private static final long HOLD_MS = 700;
    private static final String FILE = "shader-overlay";

    private final File statusFile;
    private boolean running;
    private long lastCompleted = -1;
    private long holdUntil;

    private final Runnable sample = new Runnable() {
        @Override
        public void run() {
            if (!running) return;
            update();
            postDelayed(this, SAMPLE_MS);
        }
    };

    ShaderCompileOverlay(Context context) {
        super(context);
        statusFile = new File(context.getFilesDir(), "gpu/compile-status");
        setTextColor(0xCCFFFFFF);
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        setTypeface(Typeface.MONOSPACE);
        setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        setClickable(false);
        setLongClickable(false);
        setFocusable(false);
        setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        int horizontal = dp(8), vertical = dp(4);
        setPadding(horizontal, vertical, horizontal, vertical);
        GradientDrawable background = new GradientDrawable();
        background.setColor(0x7A000000);
        background.setCornerRadius(dp(8));
        setBackground(background);
        setVisibility(View.GONE);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        return false;  // touches pass straight through to the panel underneath
    }

    static boolean enabled(Context context) {
        return new File(context.getFilesDir(), FILE).exists();
    }

    static void setEnabled(Context context, boolean enabled) {
        File file = new File(context.getFilesDir(), FILE);
        try {
            if (enabled) file.createNewFile(); else file.delete();
        } catch (IOException e) {
            android.util.Log.w("iDroid", "cannot keep the shader overlay setting", e);
        }
    }

    void sync(boolean hidden) {
        if (hidden || !enabled(getContext())) {
            stop();
            setVisibility(View.GONE);
            return;
        }
        requestApplyInsets();
        if (running) return;
        running = true;
        lastCompleted = -1;
        holdUntil = 0;
        removeCallbacks(sample);
        post(sample);
    }

    private void stop() {
        running = false;
        removeCallbacks(sample);
    }

    @Override
    protected void onDetachedFromWindow() {
        stop();
        super.onDetachedFromWindow();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        int top = 0, left = 0;
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Insets bars = insets.getInsets(
                    WindowInsets.Type.statusBars() | WindowInsets.Type.displayCutout());
            top = bars.top;
            left = bars.left;
        } else if (Build.VERSION.SDK_INT >= 28 && insets.getDisplayCutout() != null) {
            top = insets.getDisplayCutout().getSafeInsetTop();
            left = insets.getDisplayCutout().getSafeInsetLeft();
        }
        FrameLayout.LayoutParams params = (FrameLayout.LayoutParams) getLayoutParams();
        int nextTop = top + dp(8);
        int nextLeft = left + dp(10);
        if (params != null && (params.topMargin != nextTop || params.leftMargin != nextLeft)) {
            params.topMargin = nextTop;
            params.leftMargin = nextLeft;
            setLayoutParams(params);
        }
        return super.onApplyWindowInsets(insets);
    }

    private void update() {
        int active = 0;
        long completed = lastCompleted;
        List<String> lines = Kernel.lines(statusFile);
        if (!lines.isEmpty()) {
            String[] parts = lines.get(0).trim().split("\\s+");
            if (parts.length >= 2) {
                try {
                    active = Math.max(0, Integer.parseInt(parts[0]));
                    completed = Long.parseLong(parts[1]);
                } catch (NumberFormatException ignored) {
                    active = 0;
                }
            }
        }
        long now = SystemClock.uptimeMillis();
        boolean progressed = lastCompleted >= 0 && completed > lastCompleted;
        lastCompleted = completed;
        if (active > 0 || progressed) {
            holdUntil = now + HOLD_MS;
            if (active > 0)
                setText(getContext().getString(R.string.shader_compiling_count, active));
            else
                setText(R.string.shader_compiling);
            if (getVisibility() != View.VISIBLE) setVisibility(View.VISIBLE);
        } else if (now >= holdUntil && getVisibility() != View.GONE) {
            setVisibility(View.GONE);
        }
    }

    private int dp(int value) {
        return Math.round(TypedValue.applyDimension(
                TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics()));
    }
}
