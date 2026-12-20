// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.List;

public class GpuDriverTest {
    private static void checkAttempt(Gpu.Attempt a, Gpu.Driver driver, boolean small, Gpu.Probe mode) {
        if (a.driver != driver || a.small != small || a.probe != mode)
            throw new AssertionError(a.name() + " / small=" + a.small + " / " + a.probe);
    }

    private static void checkAttempts() {
        List<Gpu.Attempt> phone = Gpu.attempts(false, true);
        if (phone.size() != 2) throw new AssertionError("expected 2 attempts with cpu=true");
        checkAttempt(phone.get(0), Gpu.Driver.SYSTEM, false, Gpu.Probe.YES);
        checkAttempt(phone.get(1), Gpu.Driver.SYSTEM, true, Gpu.Probe.SERVICES);
        checkAttempt(Gpu.attempts(true, false).get(0), Gpu.Driver.SYSTEM, false, Gpu.Probe.APPS);
        List<Gpu.Attempt> gpuOnly = Gpu.attempts(false, false);
        if (gpuOnly.size() != 1) throw new AssertionError("attempts without CPU drawing");
        for (Gpu.Attempt a : gpuOnly)
            if (a.probe.cpuRendering()) throw new AssertionError(a.name() + " draws on the CPU");
    }

    private static void checkDriverCache(File home) throws Exception {
        File cache = new File(home, ".cache"), marker = new File(home, ".cache-version");
        File rt = new File(cache, "reims-vgpu-rt"), mesa = new File(cache, "mesa");
        String name = String.format("pipelines-%064x", 1);
        String old = "v2|old.apk|1:2|3:4|5:6|system", now = "v2|new.apk|7:8|9:0|5:6|system";
        String key = java.util.Base64.getEncoder().encodeToString(new byte[32]);
        File blob = new File(rt, name);
        Files.createDirectories(new File(rt, "g1").toPath());
        Files.createDirectories(mesa.toPath());
        Files.write(blob.toPath(), new byte[] { 42 });
        Files.createFile(new File(rt, name + ".tmp").toPath());
        Files.createFile(new File(rt, "g1/" + name).toPath());
        Files.createFile(new File(mesa, name).toPath());
        Files.createDirectory(new File(rt, name.replace('1', '2')).toPath());
        if (File.separatorChar == '/')
            Files.createSymbolicLink(new File(rt, name.replace('1', '3')).toPath(), blob.toPath());
        Gpu.updateCaches(home, marker, Arrays.asList(old, key), now, "changed");
        if (!Arrays.equals(Files.readAllBytes(blob.toPath()), new byte[] { 42 })
                || rt.list().length != 1 || mesa.exists())
            throw new AssertionError("only regular top-level driver blobs survive a GPU update");
        for (List<String> previous : Arrays.asList(Arrays.asList(old + "-ota", key),
                Arrays.asList("v1|old.apk|1:2|3:4|5:6|system", key), Arrays.asList("broken", key),
                Arrays.asList(old, "truncated"))) {
            Files.createDirectories(rt.toPath());
            Files.write(blob.toPath(), new byte[] { 42 });
            Gpu.updateCaches(home, marker, previous, now, "changed");
            if (rt.exists()) throw new AssertionError("driver blob survived a full reset");
        }
        Files.createDirectories(rt.toPath());
        Files.createFile(blob.toPath());
        Gpu.updateCaches(home, marker, Arrays.asList(old, key), now, null);
        if (rt.exists()) throw new AssertionError("driver blob survived an unknown GPU key");
        Files.delete(cache.toPath());
    }

    private static void checkCacheReset(File home) throws Exception {
        File cache = new File(home, ".cache"), marker = new File(home, ".cache-version");
        Files.write(marker.toPath(), Arrays.asList("old"));
        Files.createFile(cache.toPath());
        try {
            Gpu.updateCaches(home, marker, Files.readAllLines(marker.toPath()), "new", "key");
            throw new AssertionError("invalid cache root accepted");
        } catch (java.io.IOException expected) {
            if (marker.exists()) throw new AssertionError("failed cleanup left a reusable marker");
        }
        Files.delete(cache.toPath());
        File rt = new File(cache, "reims-vgpu-rt"), mesa = new File(cache, "mesa");
        for (File f : Arrays.asList(rt, mesa)) {
            Files.createDirectories(f.toPath());
            Files.createFile(new File(f, "stale").toPath());
        }
        Gpu.updateCaches(home, marker, java.util.Collections.emptyList(), "new", "key");
        if (rt.exists() || mesa.exists() || !Files.readAllLines(marker.toPath()).equals(Arrays.asList("new", "key")))
            throw new AssertionError("cache retry");
        Files.createDirectory(rt.toPath());
        Files.createDirectory(mesa.toPath());
        Gpu.updateCaches(home, marker, Files.readAllLines(marker.toPath()), "again", "key");
        if (!rt.exists() || !mesa.exists() || !Files.readAllLines(marker.toPath()).equals(Arrays.asList("again", "key")))
            throw new AssertionError("same GPU inputs lost the cache on reinstall");
        Gpu.updateCaches(home, marker, Files.readAllLines(marker.toPath()), "changed", "other");
        if (rt.exists() || mesa.exists()) throw new AssertionError("different GPU inputs kept stale cache");
        Files.createDirectory(rt.toPath());
        Gpu.updateCaches(home, marker, Files.readAllLines(marker.toPath()), "unknown", null);
        if (marker.exists() || rt.exists()) throw new AssertionError("unknown GPU inputs accepted");
        Files.delete(cache.toPath());
    }

    private static void checkCacheInputs(File home) throws Exception {
        File host = new File(home, Gpu.HOST), bundle = new File(home, "reims-graphics");
        File runtime = new File(home, "libreims_vgpu.so"), compiler = new File(home, "libreims_vgpu_compile.so");
        List<File> files = Arrays.asList(host, runtime, compiler, bundle);
        try {
            for (File f : files) Files.write(f.toPath(), new byte[]{1});
            String first = GpuCacheKey.content(host, bundle, "system");
            if (first.equals(GpuCacheKey.content(host, bundle, "new"))) throw new AssertionError("OS change");
            for (File f : files) {
                Files.write(f.toPath(), new byte[]{2});
                if (first.equals(GpuCacheKey.content(host, bundle, "system"))) throw new AssertionError(f);
                Files.write(f.toPath(), new byte[]{1});
            }
            if (!first.equals(GpuCacheKey.content(host, bundle, "system"))) throw new AssertionError("reinstall");
        } finally {
            for (File f : files) Files.deleteIfExists(f.toPath());
        }
    }

    private static void checkJournal() throws Exception {
        File home = Files.createTempDirectory("gpu-trace").toFile();
        File dir = new File(home, "gpu");
        Files.createDirectory(dir.toPath());
        File trace = new File(dir, "submit.trace");
        try {
            GpuJournal.prepare(home);
            java.nio.ByteBuffer page = java.nio.ByteBuffer.allocate(4096).order(java.nio.ByteOrder.LITTLE_ENDIAN);
            page.putLong(64).putLong(120).putLong(10).putLong(0).putLong(1).putLong(21).putLong((2L << 32) | 1).putLong(0);
            page.position(63 * 64);
            page.putLong(63).putLong(100).putLong(9).putLong(1).putLong(0).putLong(0).putLong(1).putLong(119);
            Files.write(trace.toPath(), page.array());
            GpuJournal.prepare(home);
            String old = GpuJournal.read(home, true);
            if (!old.contains("ns=19\n64 120 10 0 1 21 2 1 pending") || GpuJournal.read(home, false).contains("pending"))
                throw new AssertionError(old);
        } finally {
            Files.deleteIfExists(trace.toPath());
            Files.deleteIfExists(new File(dir, "submit.previous.trace").toPath());
            Files.delete(dir.toPath());
            Files.delete(home.toPath());
        }
    }

    public static void main(String[] args) throws Exception {
        checkJournal();
        if (!"manual_cpu_rendering".equals(Gpu.rendererKey("frankel")) || !"cpu_rendering".equals(Gpu.rendererKey("other")))
            throw new AssertionError("Do not inherit automatic CPU fallback");
        checkAttempts();
        ThermalRate pacing = new ThermalRate();
        int[] status = {2, 3, 2, 1, 4};
        float[] expectedHz = {120, 60, 60, 120, 60};
        for (int i = 0; i < status.length; ++i) {
            pacing.update(true, status[i]);
            if (pacing.limit(120) != expectedHz[i] || pacing.limit(48) != 48 || pacing.limit(0) != 0)
                throw new AssertionError("thermal pacing step " + i);
        }
        pacing.update(false, 4);
        if (pacing.limit(120) != 120) throw new AssertionError("thermal pacing disabled");
        if (!Gpu.Probe.SERVICES.cpuRendering() || !Gpu.Probe.NO_HOST.cpuRendering()
                || !Gpu.Probe.REFUSED.cpuRendering() || Gpu.Probe.YES.cpuRendering()
                || Gpu.Probe.EXPERIMENTAL.cpuRendering()
                || Gpu.Probe.APPS.cpuRendering()) throw new AssertionError("CPU performance notice");
        File home = Files.createTempDirectory("gpu-driver").toFile();
        File isp = new File(home, "root/System/Library/MediaCapture/ISP.mediacapture");
        try {
            checkCacheInputs(home);
            List<String> options = new java.util.ArrayList<>(), decoders = new java.util.ArrayList<>();
            Experiment.kernel(home, options, decoders);
            Experiment.gpu(home, options);
            if (!options.isEmpty() || !decoders.isEmpty()) throw new AssertionError("experiment defaults");
            for (Experiment option : Experiment.values())
                if (option.enabled(home) || !option.set(home, true)) throw new AssertionError(option);
            Experiment.recoverDisplay(home);
            if (Experiment.EARLY.enabled(home) || Experiment.NOBATCH.enabled(home) || Experiment.TRACE.enabled(home)
                    || !Experiment.DIRECT.enabled(home) || !Experiment.ISLAND.enabled(home))
                throw new AssertionError("restore display synchronization");
            Experiment.NOBATCH.set(home, true);
            Experiment.TRACE.set(home, true);
            Experiment.recoverDisplay(home);
            // A deliberate selection after the migration must persist.
            Experiment.kernel(home, options, decoders);
            Experiment.gpu(home, options);
            if (!options.containsAll(Arrays.asList("--dynamic-island", "always", "--no-frame-pace",
                    "--rcv-spin", "25", "--no-batch", "--surface-ram", "0", "-v", "--log", "frames",
                    "IDROID_DISPLAY_DIRECT=1")) ||
                    !decoders.equals(Arrays.asList("--avc-decoder", "--hevc-decoder")))
                throw new AssertionError(options);
            for (Experiment option : Experiment.values())
                if (!option.set(home, false) || option.enabled(home)) throw new AssertionError(option);
            Experiment.EARLY.set(home, true);
            options.clear();
            Experiment.gpu(home, options);
            if (!options.contains("IDROID_PRESENT_AT_COMMIT=1")) throw new AssertionError(options);
            for (int exitCode : new int[]{0, 1, 137, 143})
                if (Experiment.recoverEarly(home, true, exitCode)) throw new AssertionError(exitCode);
            if (Experiment.recoverEarly(home, false, 139) || !Experiment.EARLY.enabled(home))
                throw new AssertionError("manual or inactive experiment changed");
            for (int exitCode : new int[]{139, 134, 135}) {
                Experiment.EARLY.set(home, true);
                if (!Experiment.recoverEarly(home, true, exitCode) || Experiment.EARLY.enabled(home))
                    throw new AssertionError("early presentation after crash " + exitCode);
            }
            File stamp = new File(home, "display-sync-v3");
            Files.delete(stamp.toPath());
            File old = new File(home, "display-sync-v2");
            Files.createFile(old.toPath());
            Experiment.NOBATCH.set(home, true);
            Experiment.TRACE.set(home, true);
            Experiment.DIRECT.set(home, true);
            Experiment.recoverDisplay(home);
            options.clear();
            Experiment.gpu(home, options);
            Experiment.kernel(home, options, decoders);
            if (!options.equals(Arrays.asList("--env", "IDROID_DISPLAY_DIRECT=1")))
                throw new AssertionError("diagnostic settings after upgrade: " + options);
            Experiment.DIRECT.set(home, false);
            Files.delete(old.toPath());
            Files.delete(stamp.toPath());
            // Verify one-time Pixel 10 performance defaults.
            Experiment.NOBATCH.set(home, true);
            Experiment.TRACE.set(home, true);
            Experiment.EARLY.set(home, true);
            Experiment.HEVC.set(home, true);
            Experiment.applyPixelDefaults(home);
            if (!Experiment.DIRECT.enabled(home) || Experiment.EARLY.enabled(home)
                    || !Experiment.BLUR.enabled(home) || !Experiment.IPC.enabled(home)
                    || !Experiment.AVC.enabled(home) || Experiment.HEVC.enabled(home)
                    || Experiment.NOBATCH.enabled(home) || Experiment.TRACE.enabled(home))
                throw new AssertionError("pixel perf defaults not applied");
            // Subsequent user changes after stamp must persist.
            Experiment.AVC.set(home, false);
            Experiment.applyPixelDefaults(home);
            if (Experiment.AVC.enabled(home)) throw new AssertionError("pixel perf defaults re-applied");
            Files.delete(new File(home, "pixel-perf-v4").toPath());
            for (Experiment option : Experiment.values()) option.set(home, false);
            checkCacheReset(home);
            checkDriverCache(home);
            List<String> blur = new java.util.ArrayList<>();
            Gpu.variableBlurOptions(home, blur);
            if (!blur.isEmpty()) throw new AssertionError("variable blur enabled by default");
            File marker = new File(home, "render-pass-blur");
            Files.createFile(marker.toPath());
            try {
                Gpu.variableBlurOptions(home, blur);
                if (!blur.equals(Arrays.asList("--system-env", "CA_DISABLE_COMPUTE_COPY_BASE_MIP=1",
                        "--system-env", "CA_DISABLE_COMPUTE_DOWNSAMPLE_BLUR=1")))
                    throw new AssertionError("missing variable blur options");
            } finally {
                Files.delete(marker.toPath());
            }
            List<String> expected = new java.util.ArrayList<>(Arrays.asList(
                    "--gpu", "@dev.idroid.panel.gpu", "--gpu-only", "MercuryPosterExtension",
                    "--gpu-only", "CollectionsPoster"));
            if (!Gpu.serviceOptions(home, true, true).equals(expected)) throw new AssertionError("no ISP");
            List<String> noCapture = Arrays.asList("--gpu", "@dev.idroid.panel.gpu",
                    "--gpu-not", "cameracaptured");
            if (!Gpu.serviceOptions(home, false, true).equals(noCapture)) throw new AssertionError("no ISP, full");
            Files.createDirectories(isp.getParentFile().toPath());
            Files.createFile(isp.toPath());
            if (!Gpu.serviceOptions(home, true, false).equals(expected)) throw new AssertionError("off, restricted");
            if (!Gpu.serviceOptions(home, false, false).equals(noCapture)) throw new AssertionError("off, full");
            if (!Gpu.serviceOptions(home, false, true).equals(Arrays.asList("--gpu", "@dev.idroid.panel.gpu")))
                throw new AssertionError("on again, full");
            expected.addAll(Arrays.asList("--gpu-only", "cameracaptured"));
            if (!Gpu.serviceOptions(home, true, true).equals(expected)) throw new AssertionError("ISP preview");
        } finally {
            for (File f = isp; !f.equals(home); f = f.getParentFile()) Files.deleteIfExists(f.toPath());
            Files.deleteIfExists(home.toPath());
        }
    }
}
