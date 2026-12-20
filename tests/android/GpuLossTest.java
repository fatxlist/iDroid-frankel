// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Arrays;

public class GpuLossTest {
    private static byte[] ascii(String s) {
        return s.getBytes(StandardCharsets.ISO_8859_1);
    }

    private static byte[] repeat(byte b, int count) {
        byte[] out = new byte[count];
        Arrays.fill(out, b);
        return out;
    }

    private static void append(File file, byte[] data) throws IOException {
        Files.write(file.toPath(), data, StandardOpenOption.CREATE, StandardOpenOption.APPEND);
    }

    private static void write(File file, byte[] data) throws IOException {
        Files.write(file.toPath(), data);
    }

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static final String REAL_VULKAN_LINE =
            "2026-12-20T14:08:49.672970Z reims-vgpu: newLinearTextureWithDescriptor:offset:bytesPerRow:bytesPerImage:: "
            + "metal2vulkan-runtime refused it (vkWaitSemaphores failed: The logical device has been lost. "
            + "See <https://registry.khronos.org/vulkan/specs/1.3-extensions/html/vkspec.html#devsandqueues-lost-device>); "
            + "refused (rt-refused-vulkan), the first of its kind\n";

    private static void markerInNewText(Path dir) throws IOException {
        File log = dir.resolve("new-text.log").toFile();
        write(log, ascii("boot ok\n"));
        GpuLoss loss = new GpuLoss(log, log.length());
        check(!loss.seen(), "no new text yet");
        append(log, ascii("frame 1\n"));
        check(!loss.seen(), "new text without marker");
        check(!loss.seen(), "nothing new after harmless line");
        append(log, ascii("err " + GpuLoss.MARKER + " fatal\n"));
        check(loss.seen(), "marker in new text");

        File vk = dir.resolve("new-vulkan.log").toFile();
        write(vk, ascii("boot ok\n"));
        GpuLoss vkLoss = new GpuLoss(vk, vk.length());
        check(!vkLoss.seen(), "no new vulkan text yet");
        append(vk, ascii(REAL_VULKAN_LINE));
        check(vkLoss.seen(), "real vulkan device-lost line in new text");
    }

    private static void nonMatchingLines(Path dir) throws IOException {
        String[] benign = {
            "reims-vgpu: draw: metal2vulkan-runtime refused it (unsupported format); refused (rt-refused-vulkan), the first of its kind\n",
            "reims-vgpu: metal2vulkan-runtime refused it (vkCreateImage failed: out of memory); refused (rt-refused-vulkan)\n",
            "reims-vgpu: call refused (rt-refused-unsupported)\n",
            "connection lost while reading socket\n",
            "frame lost due to late present\n",
            "device lost?\n",
            "The logical device was lost\n",
            "the logical device has been lost\n",
        };
        File log = dir.resolve("benign.log").toFile();
        write(log, new byte[0]);
        GpuLoss loss = new GpuLoss(log, 0);
        for (String line : benign) {
            append(log, ascii(line));
            check(!loss.seen(), "must not match benign line: " + line.trim());
        }
    }

    private static void markerOnlyBeforeStart(Path dir) throws IOException {
        File log = dir.resolve("before-start.log").toFile();
        // Marker ends at the exact start offset, so overlap must not re-include its first byte.
        write(log, ascii("old " + GpuLoss.MARKER));
        GpuLoss loss = new GpuLoss(log, log.length());
        check(!loss.seen(), "marker before start with nothing new");
        append(log, ascii(" new benign line\n"));
        check(!loss.seen(), "marker ending right at start offset must not count");
        append(log, ascii("more text\n"));
        check(!loss.seen(), "subsequent benign text must not count");

        File vk = dir.resolve("before-start-vulkan.log").toFile();
        write(vk, ascii("old " + GpuLoss.VULKAN));
        GpuLoss vkLoss = new GpuLoss(vk, vk.length());
        check(!vkLoss.seen(), "vulkan marker before start with nothing new");
        append(vk, ascii(" new benign line\n"));
        check(!vkLoss.seen(), "vulkan marker ending right at start offset must not count");
    }

    private static void checkSplitAcrossLooks(Path dir, String prefix, String m) throws IOException {
        for (int split = 1; split < m.length(); split++) {
            File f = dir.resolve(prefix + "-split-" + split + ".log").toFile();
            write(f, ascii("hdr\n"));
            GpuLoss l = new GpuLoss(f, f.length());
            append(f, ascii(m.substring(0, split)));
            check(!l.seen(), prefix + " partial marker at split " + split);
            append(f, ascii(m.substring(split)));
            check(l.seen(), prefix + " marker completed across two looks at split " + split);
        }
        // Also split a marker so it starts before the start offset and finishes after it.
        File log = dir.resolve(prefix + "-split-looks.log").toFile();
        write(log, ascii("prefix "));
        int cut = m.length() / 2;
        append(log, ascii(m.substring(0, cut)));
        GpuLoss fromMid = new GpuLoss(log, log.length());
        append(log, ascii(m.substring(cut)));
        check(fromMid.seen(), prefix + " marker crossing start offset");
    }

    private static void markerSplitAcrossLooks(Path dir) throws IOException {
        checkSplitAcrossLooks(dir, "rt", GpuLoss.MARKER);
        checkSplitAcrossLooks(dir, "vk", GpuLoss.VULKAN);
    }

    private static void checkAcross64KiB(Path dir, String prefix, String marker) throws IOException {
        byte[] m = ascii(marker);
        for (int tail = 1; tail < m.length; tail++) {
            File log = dir.resolve(prefix + "-chunk-" + tail + ".log").toFile();
            write(log, new byte[0]);
            GpuLoss loss = new GpuLoss(log, 0);
            int pad = 65536 - tail;
            append(log, repeat((byte) 'a', pad));
            append(log, m);
            append(log, ascii("\n"));
            check(loss.seen(), prefix + " marker crossing 64 KiB boundary with " + tail + " bytes in first chunk");
        }
        // Non-zero start offset with more than 64 KiB before the marker.
        File log = dir.resolve(prefix + "-chunk-offset.log").toFile();
        write(log, ascii("previous boot " + marker + "\n"));
        long start = log.length();
        GpuLoss loss = new GpuLoss(log, start);
        append(log, repeat((byte) 'x', 65536 - 3));
        append(log, m);
        check(loss.seen(), prefix + " marker crossing 64 KiB boundary from non-zero start");
    }

    private static void markerAcross64KiB(Path dir) throws IOException {
        checkAcross64KiB(dir, "rt", GpuLoss.MARKER);
        checkAcross64KiB(dir, "vk", GpuLoss.VULKAN);

        // Large harmless region spanning multiple chunks must not false-positive.
        File clean = dir.resolve("chunk-clean.log").toFile();
        write(clean, new byte[0]);
        GpuLoss cleanLoss = new GpuLoss(clean, 0);
        append(clean, repeat((byte) 'z', 200_000));
        check(!cleanLoss.seen(), "large log without marker");
    }

    private static void logTruncatedOrReplaced(Path dir) throws IOException {
        File log = dir.resolve("truncated.log").toFile();
        write(log, repeat((byte) 'a', 200));
        GpuLoss loss = new GpuLoss(log, log.length());
        check(!loss.seen(), "initial clean log");

        // Truncated to a shorter file that immediately contains the marker.
        write(log, ascii(GpuLoss.MARKER + "\n"));
        check(loss.seen(), "marker after truncation/replacement with shorter file");

        // Truncated to a shorter benign file, then marker appended.
        File log2 = dir.resolve("truncated-benign.log").toFile();
        write(log2, repeat((byte) 'b', 200));
        GpuLoss loss2 = new GpuLoss(log2, log2.length());
        write(log2, ascii("reset\n"));
        check(!loss2.seen(), "truncated to shorter benign file");
        append(log2, ascii(GpuLoss.MARKER));
        check(loss2.seen(), "marker appended after benign truncation");

        // Truncated to empty, then replaced with marker shorter than old offset.
        File log3 = dir.resolve("truncated-empty.log").toFile();
        write(log3, repeat((byte) 'c', 200));
        GpuLoss loss3 = new GpuLoss(log3, log3.length());
        write(log3, new byte[0]);
        check(!loss3.seen(), "truncated to empty");
        append(log3, ascii("x" + GpuLoss.MARKER));
        check(loss3.seen(), "marker appended after empty truncation");
    }

    private static void logMissing(Path dir) throws IOException {
        File log = dir.resolve("missing.log").toFile();
        check(!log.exists(), "missing file precondition");
        GpuLoss loss = new GpuLoss(log, 0);
        check(!loss.seen(), "missing log returns false");
        append(log, ascii("created later\n"));
        check(!loss.seen(), "created without marker");
        append(log, ascii(GpuLoss.MARKER + "\n"));
        check(loss.seen(), "created later then marker appended");

        // Log deleted after reading some bytes, then recreated shorter with marker.
        File gone = dir.resolve("deleted.log").toFile();
        write(gone, repeat((byte) 'd', 128));
        GpuLoss goneLoss = new GpuLoss(gone, gone.length());
        check(gone.delete(), "delete log");
        check(!goneLoss.seen(), "deleted log returns false");
        write(gone, ascii(GpuLoss.MARKER));
        check(goneLoss.seen(), "recreated shorter log with marker after deletion");

        // An entry with non-zero length that cannot be opened as a file (IOException path).
        File asDir = dir.resolve("unreadable-dir").toFile();
        check(asDir.mkdir(), "create directory stand-in");
        GpuLoss dirLoss = new GpuLoss(asDir, 0);
        check(!dirLoss.seen(), "unreadable log (IOException) returns false");
    }

    private static void nothingNew(Path dir) throws IOException {
        File log = dir.resolve("idle.log").toFile();
        write(log, ascii("hello\n"));
        GpuLoss loss = new GpuLoss(log, 0);
        check(!loss.seen(), "first read without marker");
        check(!loss.seen(), "second read with nothing new");
        GpuLoss atEnd = new GpuLoss(log, log.length());
        check(!atEnd.seen(), "start at end with nothing new");
        check(!atEnd.seen(), "still nothing new");

        // Overwrite early bytes in place after benign read; cursor must already be past them.
        File advance = dir.resolve("advance.log").toFile();
        write(advance, repeat((byte) 'p', 128));
        GpuLoss advLoss = new GpuLoss(advance, 0);
        check(!advLoss.seen(), "initial benign scan");
        try (java.io.RandomAccessFile w = new java.io.RandomAccessFile(advance, "rw")) {
            w.seek(0);
            w.write(ascii(GpuLoss.MARKER));
        }
        append(advance, ascii("tail\n"));
        check(!advLoss.seen(), "already-scanned region is not re-read");
    }

    private static void restartsBoundary() {
        check(GpuLoss.AGAIN_MS == 180_000, "AGAIN_MS is 180 s");
        check(GpuLoss.restarts(false, 0), "first loss at 0 ms restarts");
        check(GpuLoss.restarts(false, 1), "first loss at 1 ms restarts");
        check(GpuLoss.restarts(false, GpuLoss.AGAIN_MS - 1), "first loss just before 180 s restarts");
        check(GpuLoss.restarts(false, GpuLoss.AGAIN_MS), "first loss at 180 s restarts");
        check(!GpuLoss.restarts(true, 0), "repeated loss at 0 ms does not restart");
        check(!GpuLoss.restarts(true, GpuLoss.AGAIN_MS - 1), "repeated loss at 179999 ms does not restart");
        check(GpuLoss.restarts(true, GpuLoss.AGAIN_MS), "repeated loss at 180000 ms restarts");
        check(GpuLoss.restarts(true, GpuLoss.AGAIN_MS + 1), "repeated loss at 180001 ms restarts");
    }

    private static void deleteTree(Path dir) throws IOException {
        File[] files = dir.toFile().listFiles();
        if (files != null) {
            for (File f : files) f.delete();
        }
        Files.deleteIfExists(dir);
    }

    public static void main(String[] args) throws IOException {
        Path dir = Files.createTempDirectory("gpu-loss-test");
        try {
            markerInNewText(dir);
            nonMatchingLines(dir);
            markerOnlyBeforeStart(dir);
            markerSplitAcrossLooks(dir);
            markerAcross64KiB(dir);
            logTruncatedOrReplaced(dir);
            logMissing(dir);
            nothingNew(dir);
            restartsBoundary();
            System.out.println("GpuLossTest OK");
        } finally {
            deleteTree(dir);
        }
    }
}
