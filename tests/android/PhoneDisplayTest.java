// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

public final class PhoneDisplayTest {
    public static void main(String[] args) throws Exception {
        // A 1488 x 2266 panel fitted in a 2400 x 1080 view spans x = 378..2022.
        // With a portrait surface those edges must both fit inside its 1080 pixels.
        float shortAxis = PhoneDisplay.surfaceScale(2400, 1080);
        float longAxis = PhoneDisplay.surfaceScale(1080, 2400);
        if (Math.round(378 * shortAxis) != 170 || Math.round(2022 * shortAxis) != 910
                || Math.round(1080 * longAxis) != 2400 || Math.round(-200 * shortAxis) != -90)
            throw new AssertionError("rotated or zoomed surface");
        if (PhoneDisplay.surfaceScale(2400, 2400) != 1f || PhoneDisplay.surfaceScale(0, 1080) != 1f
                || PhoneDisplay.surfaceScale(1080, 0) != 1f)
            throw new AssertionError("settled or detached surface");
        java.nio.file.Path root = java.nio.file.Files.createTempDirectory("phone-mode");
        java.nio.file.Path cache = root.resolve("private/var/containers/Shared/SystemGroup/"
                + "systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist");
        java.nio.file.Path mobile = root.resolve("private/var/mobile/Library/Caches/com.apple.MobileGestalt.plist");
        try {
            for (java.nio.file.Path path : new java.nio.file.Path[]{cache, mobile}) {
                java.nio.file.Files.createDirectories(path.getParent());
                java.nio.file.Files.write(path, new byte[]{1});
            }
            Kernel.clearMobileGestaltCache(root.toFile());
            if (java.nio.file.Files.exists(cache) || java.nio.file.Files.exists(mobile))
                throw new AssertionError("stale display geometry");
        } finally {
            for (java.nio.file.Path path : new java.nio.file.Path[]{cache, mobile}) {
                for (; path.getNameCount() > root.getNameCount() + 2; path = path.getParent())
                    java.nio.file.Files.deleteIfExists(path);
            }
            java.nio.file.Files.deleteIfExists(root.resolve("private/var"));
            java.nio.file.Files.deleteIfExists(root.resolve("private"));
            java.nio.file.Files.deleteIfExists(root);
        }
        if (!new PhoneDisplay(-1, 0).standard()) throw new AssertionError();
        if (!new PhoneDisplay(390, 3).mode().equals("1170x2532")) throw new AssertionError();
        if (!new PhoneDisplay(390, 2).mode().equals("780x1688")) throw new AssertionError();
        PhoneDisplay tall = new PhoneDisplay(390, 3, false, 1200, 2670);
        if (!tall.spec().equals("1170x2604@3") || tall.standard()) throw new AssertionError(tall.spec());
        if (!new PhoneDisplay(390, 3, true, 1200, 2670).spec().equals(tall.spec()))
            throw new AssertionError("manual 3x in saver");
        if (!tall.effective(java.util.Arrays.asList("--phone-display", tall.spec())).spec().equals(tall.spec()))
            throw new AssertionError("tall override");
        if (!new PhoneDisplay(390, 3, false, 1600, 2400).standard()) throw new AssertionError("tablet fallback");
        if (!new PhoneDisplay(406, 3).spec().equals("1218x2634@3")) throw new AssertionError();
        if (!new PhoneDisplay(406, 2).spec().equals("812x1756@2")) throw new AssertionError();
        if (!new PhoneDisplay(406, 3, false, 1220, 2712).spec().equals("1218x2706@3"))
            throw new AssertionError("406 pt on a tall phone");
        for (boolean saving : new boolean[]{false, true}) {
            PhoneDisplay pixel = new PhoneDisplay(360, 3,
                    saving, 1080, 2424);
            if (!pixel.spec().equals("1080x2424@3")) throw new AssertionError(pixel.spec());
            PhoneDisplay compatible = new PhoneDisplay(PhoneDisplay.DEFAULT_WIDTH, PhoneDisplay.DEFAULT_SCALE,
                    saving, 1080, 2424);
            if (!compatible.spec().equals("1170x2628@3")) throw new AssertionError(compatible.spec());
            if (!compatible.effective(java.util.Arrays.asList("--phone-display", pixel.spec())).spec().equals(pixel.spec()))
                throw new AssertionError("native override");
        }
        if (PhoneDisplay.savedWidth(360, 3, false) != 390
                || PhoneDisplay.savedWidth(360, 3, true) != 360
                || PhoneDisplay.savedWidth(360, 2, false) != 360
                || PhoneDisplay.savedWidth(360, PhoneDisplay.AUTO, false) != 360
                || PhoneDisplay.savedWidth(406, 3, false) != 406)
            throw new AssertionError("D27 status bar preference migration");
        checkNativeRim();
        PhoneDisplay stock = new PhoneDisplay(390, 3);
        if (stock.effective(java.util.Collections.emptyList()) != null) throw new AssertionError();
        if (!stock.effective(java.util.Arrays.asList("--phone-display", stock.spec(),
                "--phone-display", "780x1688@2")).mode().equals("780x1688")) throw new AssertionError();
        try {
            stock.effective(java.util.Arrays.asList("--phone-display", "123x456@2"));
            throw new AssertionError();
        } catch (IllegalArgumentException expected) { }
        for (int w : PhoneDisplay.WIDTHS) {
            for (int side : new int[]{2600, 2670, 2800, 2801}) {
                PhoneDisplay other = new PhoneDisplay(w, 3, false, 1200, side);
                PhoneDisplay base = new PhoneDisplay(390, 3, false, 1200, side);
                if (!base.effective(java.util.Arrays.asList("--phone-display", other.spec())).spec().equals(other.spec()))
                    throw new AssertionError(other.spec());
                if (side > 2800 && !other.spec().equals(new PhoneDisplay(w, 3).spec()))
                    throw new AssertionError("above 21:9");
            }
            PhoneDisplay middle = new PhoneDisplay(w, PhoneDisplay.BALANCED, true, 1080, 2424);
            if (middle.requestedPoints != w || middle.points != w || middle.scale != 2
                    || middle.width != w * 2)
                throw new AssertionError(middle.spec());
            if (w == 390 && !middle.spec().equals("780x1752@2")) throw new AssertionError(middle.spec());
            if (!middle.effective(java.util.Arrays.asList("--phone-display", middle.spec()))
                    .spec().equals(middle.spec())) throw new AssertionError("balanced override");
            PhoneDisplay fast = new PhoneDisplay(w, 2), full = new PhoneDisplay(w, 3);
            if (fast.height * 3 != full.height * 2 || fast.width * 3 != full.width * 2
                    || full.height % 2 != 0 || full.width % 2 != 0) throw new AssertionError(w);
            for (boolean saving : new boolean[]{false, true}) {
                PhoneDisplay auto = new PhoneDisplay(w, PhoneDisplay.AUTO, saving);
                if (auto.quality != PhoneDisplay.AUTO || !auto.spec().equals((saving ? fast : full).spec()))
                    throw new AssertionError(auto.spec());
                if (!new PhoneDisplay(w, 3, saving).spec().equals(full.spec())
                        || !new PhoneDisplay(w, 2, saving).spec().equals(fast.spec()))
                    throw new AssertionError("manual");
                if (auto.effective(java.util.Arrays.asList("--panel", "1170x2532@460")) != null)
                    throw new AssertionError("explicit panel");
                PhoneDisplay forced = saving ? full : fast;
                if (!auto.effective(java.util.Arrays.asList("--phone-display", forced.spec()))
                        .spec().equals(forced.spec())) throw new AssertionError("override");
                if ((auto.effective(java.util.Collections.emptyList()) == null) != (w == 390 && !saving))
                    throw new AssertionError("standard");
            }
            for (PhoneDisplay p : new PhoneDisplay[]{fast, full})
                System.out.println(p.mode() + "@" + p.scale);
        }
    }

    private static void checkNativeRim() {
        float band = 5f / 25.4f * 500;
        // A centered 780 x 1688 frame in a 1440 x 3120 host at 500 dpi.
        if (PhoneDisplay.snapToHostRim(806, 3120, 716, 2404, band) != 806
                || PhoneDisplay.snapToHostRim(2314, 3120, 716, 2404, band) != 2314)
            throw new AssertionError("taps inside the frame keep their positions");
        if (PhoneDisplay.snapToHostRim(50, 3120, 716, 2404, band) != 716
                || PhoneDisplay.snapToHostRim(3060, 3120, 716, 2404, band) != 2404)
            throw new AssertionError("touches at the host rim reach the frame edge");
        if (PhoneDisplay.snapToHostRim(2613, 2712, 3, 2709, band) != 2613)
            throw new AssertionError("the band starts at the host edge with thin black bars");
    }
}
