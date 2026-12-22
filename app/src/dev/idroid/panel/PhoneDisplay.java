// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

/** The phone's logical size and the pixels drawn per point, fixed for one boot. */
final class PhoneDisplay {
    static final String PREFS = "phone-display", WIDTH = "points", SCALE = "scale";
    static final String WIDTH_CONFIRMED = "width-after-status-bar-update";
    static final String PIXEL_PERFECT = "pixel-perfect";
    // SpringBoard knows the D27 status bar at 390 pt. The panel scales the
    // tall frame to the Pixel screen. Keep 360 pt selectable for 1:1 rendering.
    static final int DEFAULT_WIDTH = 390, DEFAULT_SCALE = 3;
    static final int AUTO = -1, BALANCED = -2;
    static final int[] WIDTHS = {320, 346, 360, 390, 406, 460, 520};
    private final int shortSide, longSide;
    final int requestedPoints, points, quality, scale, width, height;

    // Previous builds saved 360 at 3x before the D27 layout became the
    // default. An explicit selection in the new picker always wins.
    static int savedWidth(int width, int quality, boolean confirmed) {
        return !confirmed && width == 360 && quality == 3 ? DEFAULT_WIDTH : width;
    }

    PhoneDisplay(int requested, int quality) {
        this(requested, quality, false);
    }

    PhoneDisplay(int requested, int quality, boolean saving) {
        this(requested, quality, saving, 0, 0);
    }

    PhoneDisplay(int requested, int quality, boolean saving, int shortSide, int longSide) {
        this.shortSide = shortSide;
        this.longSide = longSide;
        int valid = 390;
        for (int w : WIDTHS) if (w == requested) valid = w;
        requestedPoints = valid;
        // Keep logical dp (points) completely independent from rendering resolution (scale).
        // Legacy BALANCED (-2) now keeps the requested dp width and renders at 2×.
        boolean balanced = quality == BALANCED;
        points = valid;
        this.quality = balanced ? BALANCED : quality == AUTO || quality == 2 ? quality : 3;
        scale = this.quality == 2 || balanced || (this.quality == AUTO && saving) ? 2 : 3;
        width = points * scale;
        // Round in points first so both backing scales have the same layout and even pixels.
        // Extend the iPhone layout on tall phones, up to 21:9. Keep the stock
        // layout on tablets, foldable inner displays and unusually long screens.
        float ratio = shortSide > 0 ? (float) longSide / shortSide : 0;
        if (ratio < 844f / 390 || ratio > 21f / 9) ratio = 844f / 390;
        height = 2 * Math.round(points * ratio / 2) * scale;
    }

    String spec() { return mode() + "@" + scale; }

    /** View pixels to drawing pixels on one axis, including a surface still at its old size. */
    static float surfaceScale(int view, int surface) {
        return view > 0 && surface > 0 && view != surface ? (float) surface / view : 1f;
    }

    /** Snap an initial contact at the host rim to the corresponding edge of a 1:1 frame. */
    static float snapToHostRim(float y, int hostHeight, float top, float bottom, float band) {
        if (y >= hostHeight - band) return bottom;
        if (y <= band) return top;
        return y;
    }

    PhoneDisplay effective(java.util.List<String> args) {
        int i = args.lastIndexOf("--phone-display");
        if (i < 0 && args.contains("--panel")) return null;
        if (i < 0) return standard() ? null : this;
        if (i + 1 < args.size()) {
            for (int w : WIDTHS) for (int s = 2; s <= 3; s++) {
                PhoneDisplay candidate = new PhoneDisplay(w, s);
                if (candidate.spec().equals(args.get(i + 1))) return candidate;
                candidate = new PhoneDisplay(w, s, false, shortSide, longSide);
                if (candidate.spec().equals(args.get(i + 1))) return candidate;
            }
        }
        throw new IllegalArgumentException("Invalid --phone-display");
    }

    boolean standard() { return width == 1170 && height == 2532; }
    String mode() { return width + "x" + height; }
}
