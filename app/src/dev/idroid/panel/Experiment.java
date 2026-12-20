// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

import java.io.File;
import java.io.IOException;
import java.util.Collections;
import java.util.List;

/** Per-device boot markers. Manual argument files stay untouched. */
enum Experiment {
    IPC("rcv-spin", R.string.exp_ipc, R.string.exp_ipc_detail),
    DIRECT("display-direct", R.string.exp_direct, R.string.exp_direct_detail),
    EARLY("present-at-commit", R.string.exp_early, R.string.exp_early_detail),
    BLUR("render-pass-blur", R.string.exp_blur, R.string.exp_blur_detail),
    UNPACED("no-frame-pace", R.string.exp_unpaced, R.string.exp_unpaced_detail),
    APPS("gpu-apps-only", R.string.exp_apps, R.string.exp_apps_detail),
    NOBATCH("no-batch", R.string.exp_nobatch, R.string.exp_nobatch_detail),
    COPY("copy-surfaces", R.string.exp_copy, R.string.exp_copy_detail),
    TRACE("trace-frames", R.string.exp_trace, R.string.exp_trace_detail),
    AVC("avc-decoder", R.string.exp_avc, R.string.exp_avc_detail),
    HEVC("hevc-decoder", R.string.exp_hevc, R.string.exp_hevc_detail),
    ISLAND("dynamic-island", R.string.exp_island, R.string.exp_island_detail),
    FILL("island-fill", R.string.exp_fill, R.string.exp_fill_detail);

    final String marker;
    final int title, detail;

    Experiment(String marker, int title, int detail) {
        this.marker = marker;
        this.title = title;
        this.detail = detail;
    }

    boolean enabled(File home) { return new File(home, marker).isFile(); }

    boolean set(File home, boolean on) {
        File file = new File(home, marker);
        try {
            if (on) file.createNewFile();
            else if (file.isFile()) file.delete();
            return enabled(home) == on;
        } catch (IOException | SecurityException e) {
            return false;
        }
    }

    // Restore batching after a diagnostic run or an old early-copy conflict.
    // Keep individual experiments selectable after the upgrade.
    static void recoverDisplay(File home) {
        File stamp = new File(home, "display-sync-v3");
        if (stamp.exists()) return;
        if (NOBATCH.enabled(home) && (EARLY.enabled(home) || TRACE.enabled(home))) {
            if (!EARLY.set(home, false) || !NOBATCH.set(home, false) || !TRACE.set(home, false)) return;
        }
        try {
            stamp.createNewFile();
        } catch (IOException ignored) { }
    }

    // One-time Pixel 10 defaults: enable hardware H.264 video decode, direct
    // display, render-pass blur, and IPC adaptive spin; clear diagnostic flags
    // (NOBATCH, TRACE), EARLY (present-at-commit, which flickers on PowerVR),
    // and HEVC (c2.google.hevc.decoder lacks decode-order mode and stalls B-frame
    // streams at 3 frames).
    static void applyPixelDefaults(File home) {
        File stamp = new File(home, "pixel-perf-v4");
        if (stamp.exists()) return;
        if (!DIRECT.set(home, true) || !BLUR.set(home, true) || !IPC.set(home, true)
                || !AVC.set(home, true)) return;
        if (!NOBATCH.set(home, false) || !TRACE.set(home, false) || !EARLY.set(home, false)
                || !HEVC.set(home, false)) return;
        try {
            stamp.createNewFile();
        } catch (IOException ignored) { }
    }

    // Only retire an active UI experiment on a native crash. Normal shutdown,
    // low-memory kills and manual gpu-host.args runs carry no such evidence.
    static boolean recoverEarly(File home, boolean active, int status) {
        if (!active || (status != 128 + 11 && status != 128 + 6 && status != 128 + 7)) return false;
        return EARLY.enabled(home) && EARLY.set(home, false);
    }

    static void gpu(File home, List<String> flags) {
        if (DIRECT.enabled(home)) Collections.addAll(flags, "--env", "IDROID_DISPLAY_DIRECT=1");
        if (EARLY.enabled(home) && !NOBATCH.enabled(home)) Collections.addAll(flags, "--env", "IDROID_PRESENT_AT_COMMIT=1");
        if (NOBATCH.enabled(home)) flags.add("--no-batch");
        if (COPY.enabled(home)) Collections.addAll(flags, "--surface-ram", "0");
        if (TRACE.enabled(home)) flags.add("-v");
    }

    static void kernel(File home, List<String> cmd, List<String> decoders) {
        if (IPC.enabled(home)) Collections.addAll(cmd, "--rcv-spin", "25");
        if (UNPACED.enabled(home)) cmd.add("--no-frame-pace");
        if (TRACE.enabled(home)) Collections.addAll(cmd, "--log", "frames");
        if (ISLAND.enabled(home)) Collections.addAll(cmd, "--dynamic-island",
                FILL.enabled(home) ? "always" : "activities");
        if (AVC.enabled(home) && !decoders.contains("--avc-decoder")) decoders.add("--avc-decoder");
        if (HEVC.enabled(home) && !decoders.contains("--hevc-decoder")) decoders.add("--hevc-decoder");
    }
}
