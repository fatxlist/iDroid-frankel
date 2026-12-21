// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.provider.Settings;
import android.util.Log;
import android.view.Display;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Hardware rendering (gpu/README.md): the GPU's host, a process of this app beside iOS's.
 * The package carries it as three native libraries, the one place an app may execute a
 * file from: libgpuhost.so (gpu-host), libreims_vgpu.so (the library it holds the device
 * of) and libreims_vgpu_compile.so (the library's shader compile helper). iOS's side, the
 * Metal bundle, is among the package's assets and goes into the root at every boot, so
 * the two ends are always of one build.
 */
final class Gpu {
    private static final String TAG = "iDroid";
    /** The host's socket, in the abstract namespace: this app's processes alone may connect. */
    private static final String SOCKET = "@dev.idroid.panel.gpu";
    /** The Metal bundle. */
    private static final String BUNDLE = "assets/gpu/reims-graphics.bundle/";
    /** The GPU's host, as the package carries it. */
    static final String HOST = "libgpuhost.so";
    static final String[] PROGRAMS = {HOST, "libreims_vgpu_compile.so", "libidroidrelay.so"};

    private Gpu() { }

    static boolean supportsHost() {
        return true;
    }

    enum Driver {
        SYSTEM("system", "the device's driver");
        final String id, label;
        Driver(String id, String label) { this.id = id; this.label = label; }
    }

    // The previous frankel preference could be set by the crash watcher.
    // Only an explicit user choice should disable hardware acceleration.
    static String rendererKey(String device) {
        return "frankel".equalsIgnoreCase(device) ? "manual_cpu_rendering" : "cpu_rendering";
    }

    static boolean cpuChosen(Context c) {
        return c.getSharedPreferences("panel", Context.MODE_PRIVATE)
                .getBoolean(rendererKey(Build.DEVICE), false);
    }

    static void chooseCpu(Context c, boolean on) {
        c.getSharedPreferences("panel", Context.MODE_PRIVATE).edit().putBoolean(rendererKey(Build.DEVICE), on).apply();
    }

    static boolean cpuAllowed(Context c, File home) {
        return cpuChosen(c) || new File(home, "no-gpu").exists();
    }

    /**
     * Starts the host and returns ikernel's options for a boot that draws with it; none
     * where there is no host to start. See attempts() for driver and compositor selection.
     */
    interface ProgressListener {
        void onProgress(String title, String detail);
    }

    static List<String> start(Context c, File home, PhoneDisplay display, boolean enableCamera) {
        return start(c, home, display, enableCamera, null);
    }

    static List<String> start(Context c, File home, PhoneDisplay display, boolean enableCamera,
                              ProgressListener progress) {
        if (cpuChosen(c) || !supportsHost()) return Collections.emptyList();
        String libs = c.getApplicationInfo().nativeLibraryDir;
        File host = new File(libs, HOST);
        if (!host.exists() || new File(home, "no-gpu").exists()) return Collections.emptyList();
        File dir = new File(home, "gpu"), log = new File(home, "gpu-host.log");
        File precompileDir = new File(dir, "precompile");
        new File(dir, "tmp").mkdirs();
        precompileDir.mkdirs();
        try {
            File bundleDst = new File(home, "root/System/Library/Extensions/reims-graphics.bundle");
            if (!installBundle(c, BUNDLE, bundleDst)) return Collections.emptyList();
            boolean cacheCold = invalidateStaleCache(c, dir, host, bundleDst);
            new File(precompileDir, "force").delete();
            new File(precompileDir, "stop").delete();
            new File(dir, "compile-status").delete();
            List<Attempt> order = attempts(home);
            if (log.exists() && !log.renameTo(new File(home, "gpu-host.previous.log")))
                Log.w(TAG, "Cannot rotate GPU host log");
            try {
                GpuJournal.prepare(home);
            } catch (IOException e) {
                Log.w(TAG, "Cannot prepare GPU trace", e);
            }
            for (Attempt a : order) {
                List<String> cmd = a.command(host);
                List<String> flags = Kernel.lines(new File(home, "gpu-host.args"));
                Experiment.gpu(home, cmd);
                boolean early = flags.isEmpty() && cmd.contains("IDROID_PRESENT_AT_COMMIT=1");
                int limit = RefreshMode.current(c).hz;
                if (limit > 0) Collections.addAll(cmd, "--env", "IDROID_HINT_MAX_HZ=" + limit);
                cmd.addAll(flags);
                if (display != null) {
                    Collections.addAll(cmd, "--mode", display.mode());
                } else {
                    int[] panel = panel(home);
                    if (panel != null)
                        Collections.addAll(cmd, "--mode", panel[0] + "x" + panel[1]);
                }
                if (a.probe != Probe.SERVICES) Collections.addAll(cmd, "--display", libs + "/libidroidrelay.so");
                cmd.add(SOCKET);
                long from = log.length();
                File precompile = a.small ? null : precompileDir;
                boolean warmPrecompile = precompile != null && cacheCold && hasPrecompileEntries(precompile);
                if (warmPrecompile) {
                    new File(precompile, "progress").delete();
                    try {
                        new File(precompile, "force").createNewFile();
                    } catch (IOException ignored) { }
                }
                Process p = launch(cmd, dir, log, a.small, precompile);
                // It listens once it has its device: a moment where there is one.
                if (listens(p, log, from, SOCKET)) {
                    if (warmPrecompile) waitForPrecompile(c, p, precompile, progress);
                    if (a.probe == Probe.YES)
                        Kernel.watchGpu(p, Kernel.generation(), home, early);
                    Log.i(TAG, "the GPU's host is up (" + a.name() + ", " + a.probe + ")");
                    try {
                        File root = new File(home, "root");
                        if (a.probe == Probe.SERVICES || a.probe == Probe.APPS)
                            PosterCache.refresh(root);
                        else PosterCache.refreshEmpty(root);
                    } catch (IOException e) {
                        Log.w(TAG, "cannot refresh wallpaper thumbnails", e);
                    }
                    if (a.probe == Probe.SERVICES)
                        return serviceOptions(home, true, enableCamera);
                    List<String> o = options(c, home, a.small, enableCamera);
                    if (a.probe == Probe.APPS) Collections.addAll(o, "--gpu-not", "backboardd");
                    return o;
                }
                boolean ended = end(p);
                Log.w(TAG, "the GPU's host did not start with " + a.name());
                // One that has not ended may still hold the socket: no other is tried.
                if (!ended) break;
            }
            Log.w(TAG, "no GPU's host (files/gpu-host.log): drawing on the CPU");
        } catch (IOException | InterruptedException e) {
            Log.w(TAG, "no GPU's host: drawing on the CPU", e);
        }
        return Collections.emptyList();
    }

    private static boolean hasCameraProvider(File home) {
        return new File(home, "root/System/Library/MediaCapture/ISP.mediacapture").isFile();
    }

    static List<String> serviceOptions(File home, boolean restricted, boolean enableCamera) {
        List<String> options = new ArrayList<>();
        Collections.addAll(options, "--gpu", SOCKET);
        // An earlier boot may have installed the ISP. Leave its files intact.
        // IOKit omits the camera if cameracaptured cannot use the GPU.
        boolean capture = enableCamera && hasCameraProvider(home);
        if (restricted) {
            Collections.addAll(options, "--gpu-only", "MercuryPosterExtension", "--gpu-only", "CollectionsPoster");
            if (capture) Collections.addAll(options, "--gpu-only", "cameracaptured");
        } else if (!capture) {
            Collections.addAll(options, "--gpu-not", "cameracaptured");
        }
        return options;
    }

    /**
     * EXPERIMENTAL: works through an experimental driver (e.g. PanVK on Mali).
     * APPS: for the apps alone, the window server compositing on the CPU.
     * SERVICES: built-in wallpapers (and camera on iPhone) use the GPU, the rest draws on the CPU.
     */
    enum Probe {
        YES, EXPERIMENTAL, APPS, SERVICES, NO_HOST, REFUSED;

        // Accelerating these services does not change scrolling or app rendering.
        boolean cpuRendering() {
            return this == SERVICES || this == NO_HOST || this == REFUSED;
        }
    }

    /**
     * Can this device's GPU draw for iOS? The host is started as a boot starts it (without
     * the display, on a socket of its own) and asked nothing: it listens once the library
     * has taken the device. With the device's driver, then bundled Mesa drivers where the
     * package carries them. A few seconds; not on the main thread.
     */
    static Probe probe(Context c) {
        if (!supportsHost()) return Probe.NO_HOST;
        File host = new File(c.getApplicationInfo().nativeLibraryDir, HOST);
        if (!host.exists()) return Probe.NO_HOST;
        File home = Kernel.home(c);
        File dir = new File(home, "gpu"), log = new File(home, "gpu-probe.log");
        new File(dir, "tmp").mkdirs();
        log.delete();
        try {
            for (Attempt a : attempts(home)) {
                List<String> cmd = a.command(host);
                Collections.addAll(cmd, "-v", SOCKET + "-probe");
                long from = log.length();
                Process p = launch(cmd, dir, log, a.small, null);
                boolean up = listens(p, log, from, SOCKET + "-probe");
                boolean ended = end(p);
                if (up) return a.probe;
                if (!ended) break;
            }
            Log.w(TAG, "the GPU's host did not start (files/gpu-probe.log)");
        } catch (IOException | InterruptedException e) {
            Log.w(TAG, "the GPU's host did not start", e);
        }
        return Probe.REFUSED;
    }

    /** The setup probe and the actual boot must agree about which processes can use Metal. */
    static final class Attempt {
        final Driver driver;
        final boolean small;
        final Probe probe;

        Attempt(Driver driver, boolean small, Probe probe) {
            this.driver = driver;
            this.small = small;
            this.probe = probe;
        }

        List<String> command(File host) {
            List<String> cmd = new ArrayList<>();
            cmd.add(host.getPath());
            return cmd;
        }

        String name() {
            return driver.label;
        }
    }

    private static List<Attempt> attempts(File home) {
        boolean appsOnly = Experiment.APPS.enabled(home);
        return attempts(appsOnly, new File(home, "no-gpu").exists());
    }

    static List<Attempt> attempts(boolean appsOnly, boolean cpu) {
        List<Attempt> order = new ArrayList<>();
        order.add(new Attempt(Driver.SYSTEM, false, appsOnly ? Probe.APPS : Probe.YES));
        if (cpu) order.add(new Attempt(Driver.SYSTEM, true, Probe.SERVICES));
        return order;
    }

    /**
     * Ends a host that did not take the device, and waits for it, so that its socket is free for
     * the next: SIGTERM first, which ends a host that has not started at once (gpu-host.cpp,
     * exit_on_sigterm), then SIGKILL after 3 s, waited for 3 s more. False where it has not ended
     * then (inside a call to the GPU's driver, which a SIGKILL waits for): its socket may still be
     * taken, and the caller tries no other host, so that iOS boots on the CPU without waiting.
     */
    private static boolean end(Process p) throws InterruptedException {
        p.destroy();
        if (p.waitFor(3, java.util.concurrent.TimeUnit.SECONDS)) return true;
        p.destroyForcibly();
        return p.waitFor(3, java.util.concurrent.TimeUnit.SECONDS);
    }

    private static boolean hasPrecompileEntries(File dir) {
        File entries = new File(dir, "entries");
        String[] names = entries.list();
        return names != null && names.length > 0;
    }

    private static void waitForPrecompile(Context c, Process p, File dir, ProgressListener progress)
            throws InterruptedException {
        File progressFile = new File(dir, "progress");
        String title = c.getString(R.string.status_precompiling);
        if (progress != null)
            progress.onProgress(title, c.getString(R.string.status_precompiling_preparing));
        long deadline = System.currentTimeMillis() + 90000L;
        while (p.isAlive() && System.currentTimeMillis() < deadline) {
            List<String> lines = Kernel.lines(progressFile);
            if (!lines.isEmpty()) {
                String state = lines.get(0).trim();
                if (state.startsWith("done ") || state.startsWith("stopped ")) {
                    Log.i(TAG, "precompile warm-up finished: " + state);
                    if (progress != null) progress.onProgress("", "");
                    return;
                }
                if (progress != null && state.startsWith("running ")) {
                    String[] parts = state.split("\\s+");
                    if (parts.length >= 3) {
                        try {
                            int done = Integer.parseInt(parts[1]);
                            int total = Integer.parseInt(parts[2]);
                            if (total > 0) {
                                int pct = Math.min(100, (int) ((done * 100L) / total));
                                progress.onProgress(title,
                                        c.getString(R.string.status_precompiling_progress, done, total, pct));
                            }
                        } catch (NumberFormatException ignored) { }
                    }
                }
            }
            Thread.sleep(200);
        }
        try {
            new File(dir, "stop").createNewFile();
        } catch (IOException ignored) { }
        if (progress != null) progress.onProgress("", "");
        Log.i(TAG, "precompile warm-up capped after 90s");
    }

    /** The host started in `dir`, its output added to `log`, its caches (compiled pipelines) under HOME. */
    private static Process launch(List<String> cmd, File dir, File log, boolean small, File precompile) throws IOException {
        File mesaCache = new File(dir, ".cache/mesa");
        mesaCache.mkdirs();
        ProcessBuilder b = new ProcessBuilder(cmd)
                .directory(dir)
                .redirectErrorStream(true)
                .redirectOutput(ProcessBuilder.Redirect.appendTo(log));
        b.environment().put("HOME", dir.getPath());
        b.environment().put("XDG_CACHE_HOME", new File(dir, ".cache").getPath());
        b.environment().put("MESA_SHADER_CACHE_DIR", mesaCache.getPath());
        b.environment().put("MESA_SHADER_CACHE_MAX_SIZE", "512M");
        if (small) b.environment().put("M2V_SMALL_FLOOR", "1");
        if (precompile != null) b.environment().put("REIMS_VGPU_PRECOMPILE", precompile.getPath());
        b.environment().put("TMPDIR", new File(dir, "tmp").getPath());
        return b.start();
    }

    /**
     * Whether the host listens on `socket` within 15 s, once it has its device, and is still
     * running then. A host that ends, even after saying it listens, or a driver the library
     * refuses (which it says, and then ends), is no. `from`: the log's length before the host
     * started, so that only its own output counts, however fast it comes.
     */
    private static boolean listens(Process p, File log, long from, String socket)
            throws InterruptedException {
        String ready = "gpu-host: listening on " + socket + "\n";
        for (int i = 0; i < 150; i++) {
            // Its line first, then whether it runs: a host that ends after the line is no.
            boolean said = says(log, from, ready);
            if (!p.isAlive()) return false;
            if (said) return true;
            Thread.sleep(100);
        }
        return false;
    }

    /**
     * The panel the guest draws, from the identity the firmware's preparation wrote
     * (kernel/identity.cpp), or null where there is none or it is the default's.
     */
    private static int[] panel(File home) {
        int w = 0, h = 0;
        for (String line : Kernel.lines(new File(home, "root/System/Library/Caches/idroid/identity"))) {
            try {
                if (line.startsWith("panel_width=")) w = Integer.parseInt(line.substring(12).trim());
                else if (line.startsWith("panel_height=")) h = Integer.parseInt(line.substring(13).trim());
            } catch (NumberFormatException ignored) {
                return null;
            }
        }
        return w > 0 && h > 0 ? new int[]{w, h} : null;
    }

    /** The probe's own log, kept short enough to read and paste from the setup screen. */
    static String probeDetail(Context c, Probe outcome) {
        StringBuilder detail = new StringBuilder();
        // NO_HOST did not run the host or replace a log left by an earlier probe.
        if (outcome != Probe.NO_HOST) {
            File log = new File(Kernel.home(c), "gpu-probe.log");
            try (RandomAccessFile r = new RandomAccessFile(log, "r")) {
                byte[] b = new byte[(int) Math.min(r.length(), 65536)];
                r.readFully(b);
                for (String line : new String(b, java.nio.charset.StandardCharsets.UTF_8).split("\n")) {
                    line = line.trim();
                    if (!line.contains("the device is below the runtime floor: it lacks")
                            && !line.contains("the device is below the runtime's floor: it lacks")
                            && !line.startsWith("gpu-host:")
                            && !line.startsWith("vulkan_adapt:")
                            && !line.startsWith("libidroid_vulkan:")) continue;
                    int limit = Math.min(1024, 4096 - detail.length() - (detail.length() > 0 ? 1 : 0));
                    if (limit < 2) break;
                    if (detail.length() > 0) detail.append('\n');
                    detail.append(line.length() > limit ? line.substring(0, limit - 1) + "…" : line);
                    if (detail.length() >= 4096) break;
                }
            } catch (IOException e) {
                // A missing or unreadable log is a finding too, not another probe.
            }
        }
        return outcome.name() + "\n" + (detail.length() == 0
                ? c.getString(R.string.gpu_detail_missing) : detail.toString());
    }

    // Upstream #2559 was reverted in this fork. Keep the two flags paired for device A/B runs.
    static void variableBlurOptions(File home, List<String> options) {
        if (Experiment.BLUR.enabled(home)) {
            Collections.addAll(options, "--system-env", "CA_DISABLE_COMPUTE_COPY_BASE_MIP=1",
                    "--system-env", "CA_DISABLE_COMPUTE_DOWNSAMPLE_BLUR=1");
        }
    }

    /** What scripts/boot-gpu.sh gives ikernel, and why, is said there. */
    private static List<String> options(Context c, File home, boolean small, boolean enableCamera) {
        List<String> o = serviceOptions(home, false, enableCamera);
        Collections.addAll(o, "--system-env", "CA_DISABLE_PRECOMPILED_PIPELINES=1",
                "--system-env", "CA_DISABLE_COMPRESSED_CG_IMAGES=1");
        if (small) Collections.addAll(o, "--system-env", "RB_DISABLE_GPU=1");
        Collections.addAll(o, "--system-env", "CA_DISABLE_COMPUTE_BLUR=1",
                "--system-env", "CA_DISABLE_BACKDROP_COMPUTE=1",
                "--system-env", "CA_DISABLE_GPU_PATH_FILLER=1",
                "--system-env", "CA_VIBRANT_CLAMP_LIMIT=1");
        variableBlurOptions(home, o);
        // iOS draws as often as this screen refreshes, up to the rate the system allows.
        // The fastest advertised mode can be above that (a 165 Hz mode on a panel capped
        // at 120 Hz): asking for it makes SurfaceFlinger repeat and drop frames unevenly.
        // Sampled at boot, this fixes the guest's beat for the session: kernel/main.cpp
        // takes it from --refresh into the guest's environment once, and nothing can
        // change it short of a reboot. The boot rate ignores battery saver: capping it
        // at 60 Hz under saver would latch the guest there for the whole session.
        // PanelView caps only its own window and layer requests at 60 Hz while saver
        // is on, and lets them back to the guest's rate when saver goes off. While
        // saver is on the guest may pace above the 60 Hz panel until saver turns off.
        // Settings' refresh rate lowers that rate, for this boot, the same way: the guest then
        // paces its frames at the limit and PanelView asks the panel for its reported rate.
        // Keep 60 Hz on small-floor GPUs (e.g. 2-core Mali-G57) so high-refresh panels do not saturate them.
        float allowed = allowedRate(c, small);
        int limit = RefreshMode.current(c).hz;
        if (limit > 0 && allowed > limit) allowed = limit;
        if (allowed >= 10) Collections.addAll(o, "--refresh", String.valueOf(Math.round(allowed)));
        return o;
    }

    /**
     * The refresh rate Settings gives iOS from the next boot: as fast as the screen allows, or
     * lowered to 60 or 30 Hz (steadier motion and less battery; the least work for a slow
     * processor). The one source of the guest's --refresh, with allowedRate.
     */
    enum RefreshMode {
        AUTO(R.string.settings_refresh_auto, R.string.settings_refresh_auto_detail, 0),
        HZ60(R.string.settings_refresh_60, R.string.settings_refresh_60_detail, 60),
        HZ30(R.string.settings_refresh_30, R.string.settings_refresh_30_detail, 30);

        private static final String PREF = "refresh_mode";
        /** The earlier "Limit to 60 Hz" switch: still read, so that a person who set it keeps it. */
        private static final String LEGACY_CAP_60 = "cap-60hz";
        final int label;
        final int detail;
        /** The limit in Hz; 0 for none. */
        final int hz;

        RefreshMode(int label, int detail, int hz) {
            this.label = label;
            this.detail = detail;
            this.hz = hz;
        }

        static RefreshMode current(Context c) {
            android.content.SharedPreferences prefs = c.getSharedPreferences("panel", Context.MODE_PRIVATE);
            String saved = prefs.getString(PREF, null);
            if (saved == null) return prefs.getBoolean(LEGACY_CAP_60, false) ? HZ60 : AUTO;
            try { return valueOf(saved); }
            catch (IllegalArgumentException e) { return AUTO; }
        }

        void save(Context c) {
            c.getSharedPreferences("panel", Context.MODE_PRIVATE).edit().putString(PREF, name()).apply();
        }
    }

    /**
     * ikernel's --refresh for a boot that draws on the CPU, where options() is not used: the
     * selected ceiling bounded by the screen, including equality; Auto remains 0.
     */
    static int limitedRate(Context c) {
        int limit = RefreshMode.current(c).hz;
        if (limit <= 0) return 0;
        float rate = Math.min(limit, allowedRate(c, false));
        return rate >= 10 ? Math.round(rate) : 0;
    }

    /**
     * The rate the active macOS or default display may refresh at: for macOS with a
     * connected presentation display, uses that external display's active mode rate
     * (capped at 60 Hz under battery saver); otherwise uses DEFAULT_DISPLAY's highest
     * mode at its current resolution at or under the peak the system allows (`saver`:
     * capped at 60 Hz). 0 with no display.
     */
    static float allowedRate(Context c, boolean saver) {
        DisplayManager dm = c.getSystemService(DisplayManager.class);
        Display d = dm != null ? dm.getDisplay(Display.DEFAULT_DISPLAY) : null;
        boolean external = false;
        if (d == null) return 0;
        Display.Mode now = d.getMode();
        if (now == null) return 0;
        float active = now.getRefreshRate();
        if (external) return saver ? Math.min(active, 60f) : active;
        float peak = Settings.System.getFloat(c.getContentResolver(), "peak_refresh_rate", 0);
        if (saver) peak = Math.min(peak == 0 ? 60 : peak, 60);
        float allowed = 0;
        // No known cap (no setting): keep the fastest mode at this resolution, as
        // before. With a cap but no mode fitting under it, clamp to the cap.
        for (Display.Mode m : d.getSupportedModes())
            if (m.getPhysicalWidth() == now.getPhysicalWidth()
                    && m.getPhysicalHeight() == now.getPhysicalHeight()
                    && (peak == 0 || m.getRefreshRate() <= peak + 1))
                allowed = Math.max(allowed, m.getRefreshRate());
        if (allowed == 0) allowed = peak == 0 ? active : Math.min(active, peak);
        return allowed;
    }

    /** An APK reinstall can change all the timestamps without changing any GPU code. Returns true when cache is cold or reset. */
    private static boolean invalidateStaleCache(Context c, File dir, File host, File bundleDst) {
        File bundleBin = new File(bundleDst, "reims-graphics");
        if (!bundleBin.exists()) bundleBin = new File(bundleDst, "Contents/MacOS/reims-graphics");
        File apk = new File(c.getApplicationInfo().sourceDir);
        String fp = "v2|" + apk.getPath() + "|" + apk.length() + ":" + apk.lastModified()
                + "|" + host.length() + ":" + host.lastModified()
                + "|" + bundleBin.length() + ":" + bundleBin.lastModified()
                + "|" + Build.FINGERPRINT;
        File marker = new File(dir, ".cache-version");
        List<String> prev = Kernel.lines(marker);
        boolean cold = !new File(dir, ".cache/reims-vgpu-rt/g1").isDirectory();
        if (prev.size() == 2 && prev.get(1).length() == 44 && fp.equals(prev.get(0))) return cold;
        String key = null;
        try {
            key = GpuCacheKey.content(host, bundleBin, Build.FINGERPRINT);
        } catch (IOException e) {
            Log.w(TAG, "cannot verify GPU cache compatibility", e);
        }
        try {
            if (key == null || prev.size() != 2 || !key.equals(prev.get(1))) cold = true;
            updateCaches(dir, marker, prev, fp, key);
        } catch (IOException e) {
            Log.w(TAG, "GPU cache invalidation incomplete; will retry", e);
        }
        return cold;
    }

    static void updateCaches(File dir, File marker, List<String> prev, String fp, String key) throws IOException {
        if (key == null || prev.size() != 2 || !key.equals(prev.get(1))) {
            // A failed cleanup must never leave a reusable key for a later rollback.
            Files.deleteIfExists(marker.toPath());
            resetCaches(dir, key != null && prev.size() == 2 && prev.get(1).matches("[A-Za-z0-9+/]{43}=")
                    && sameSystem(prev.get(0), fp));
            if (key == null) return;
        }
        try (FileOutputStream out = new FileOutputStream(marker)) {
            out.write((fp + "\n" + key + "\n").getBytes(StandardCharsets.UTF_8));
        }
    }

    // v2 records the Android build after the APK, host and bundle stamps.
    // A system update or an unrecognised marker still gets a full reset.
    private static boolean sameSystem(String old, String now) {
        String[] a = old.split("\\|", -1), b = now.split("\\|", -1);
        return a.length == 6 && b.length == 6 && a[0].equals("v2") && b[0].equals("v2")
                && !a[5].isEmpty() && a[5].equals(b[5]);
    }

    private static void resetCaches(File dir, boolean keepDriver) throws IOException {
        File cacheDir = new File(dir, ".cache");
        if (!Files.notExists(cacheDir.toPath(), LinkOption.NOFOLLOW_LINKS)
                && !Files.isDirectory(cacheDir.toPath(), LinkOption.NOFOLLOW_LINKS))
            throw new IOException("invalid GPU cache directory " + cacheDir);
        deleteTree(new File(cacheDir, "reims-vgpu-rt"), keepDriver);
        deleteTree(new File(cacheDir, "mesa"), false);
    }

    private static void deleteTree(File f, boolean keepDriver) throws IOException {
        if (Files.isDirectory(f.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            File[] children = f.listFiles();
            if (children == null) throw new IOException("cannot enumerate " + f);
            boolean kept = false;
            for (File child : children) {
                // The runtime validates the Vulkan header and checksum before loading.
                if (keepDriver && child.getName().matches("pipelines-[0-9a-f]{64}")
                        && Files.isRegularFile(child.toPath(), LinkOption.NOFOLLOW_LINKS))
                    kept = true;
                else
                    deleteTree(child, false);
            }
            if (kept) return;
        }
        Files.deleteIfExists(f.toPath());
    }

    /** The bundle's files (those under `from` in the package) into `to`, where they differ; false where the package has none. */
    private static boolean installBundle(Context c, String from, File to) throws IOException {
        File stamp = BundleAssets.stampFile(new File(c.getFilesDir(), "bundle-stamps"), from, to);
        return BundleAssets.install(
                new File(c.getApplicationInfo().sourceDir), from, to, false, GuestFiles::chmod, stamp) > 0;
    }

    /** Whether `log`, from byte `from` on (its first 64 KiB of that), says `what`. */
    private static boolean says(File log, long from, String what) {
        try (RandomAccessFile r = new RandomAccessFile(log, "r")) {
            r.seek(Math.min(from, r.length()));
            byte[] b = new byte[(int) Math.min(r.length() - r.getFilePointer(), 65536)];
            r.readFully(b);
            return new String(b, java.nio.charset.StandardCharsets.ISO_8859_1).contains(what);
        } catch (IOException e) {
            return false;
        }
    }
}
