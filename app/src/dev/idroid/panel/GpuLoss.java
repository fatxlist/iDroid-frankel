// SPDX-License-Identifier: GPL-3.0-or-later

package dev.idroid.panel;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;

/**
 * Looks for the loss of the GPU's device in the GPU host's log. Once a driver loses it, every
 * command buffer fails and nothing makes the device again: iOS keeps running behind a black or
 * frozen screen and never ends by itself, so only the log says that it has to start again.
 * Reads what was added since the last look, and nothing where nothing was.
 */
final class GpuLoss {
    static final String MARKER = "(rt-device-lost)";
    /**
     * Vulkan's own words for it, in the report of a call that failed. Where such a call is the
     * first to meet the loss, the host goes on without writing its own line.
     */
    static final String VULKAN = "The logical device has been lost";

    /** A boot lost again this soon after a restart for a loss is not restarted once more. */
    static final long AGAIN_MS = 180_000;
    private static final int CHUNK = 65536;

    private final File log;
    private long at;

    /** Looks from byte `from` on: an earlier driver's failed start may have left its own loss before it. */
    GpuLoss(File log, long from) {
        this.log = log;
        at = from;
    }

    /** Whether the log says so since the last look. A log that cannot be read says nothing yet. */
    boolean seen() {
        long length = log.length();
        if (length < at) at = 0;  // truncated or replaced
        if (length == at) return false;
        int overlap = Math.max(MARKER.length(), VULKAN.length()) - 1;  // a line may be half written at a look, or cross two chunks
        try (RandomAccessFile r = new RandomAccessFile(log, "r")) {
            byte[] b = new byte[CHUNK];
            for (long from = at; from < length; ) {
                long start = Math.max(0, from - overlap);
                int n = (int) Math.min(b.length, length - start);
                r.seek(start);
                r.readFully(b, 0, n);
                String part = new String(b, 0, n, StandardCharsets.ISO_8859_1);
                int seen = (int) (from - start);  // what ends before here is from before the last look
                if (endsAfter(part, MARKER, seen) || endsAfter(part, VULKAN, seen)) return true;
                from = start + n;
            }
            at = length;
        } catch (IOException e) {
            return false;  // looked at again next time
        }
        return false;
    }

    private static boolean endsAfter(String text, String words, int seen) {
        return text.indexOf(words, Math.max(0, seen - words.length() + 1)) >= 0;
    }

    /**
     * Whether a boot that lost its GPU is to start again by itself. `restartedForLoss`: it was
     * itself such a restart. One that soon fails the same way would only do so again and again.
     */
    static boolean restarts(boolean restartedForLoss, long bootAgeMs) {
        return !restartedForLoss || bootAgeMs >= AGAIN_MS;
    }
}
