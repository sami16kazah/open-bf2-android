package io.github.sami16kazah.openbf2;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * The launcher's graphics quality: BF2's Low / Medium / High video presets, with texture detail to match,
 * Very low and Ultra low presets for older phones, and the frame rate limit.
 * The phone's GPU has no S3TC, so textures are unpacked on load; at full size a large level's textures
 * do not fit in a phone's memory (Android ends the game without a crash report). Medium loads them at
 * half size (a quarter of the memory), Low at a quarter, Very low at an eighth, Ultra low at a sixteenth.
 * <ul>
 * <li>BF2_SKIP_MIP_LEVELS: the skipped mip levels (4 / 3 / 2 / 1 / 0), the engine's GSSkipMipLevels.</li>
 * <li>BF2_VIDEO_SCHEME: the preset a new profile starts with (the engine's Low / Medium / High).</li>
 * <li>BF2_VIEW_DISTANCE: that preset's view distance for a new profile.</li>
 * <li>Profiles that exist already get the preset's rows in their Video.con.</li>
 * <li>Very low also draws the frame at 540 lines instead of 720 (the back buffer is scaled to the screen).</li>
 * <li>Ultra low goes below the game's own Low (BF2_ULTRA_LOW, the engine's VideoOptions.cpp): on the phones whose logs show
 * what limits them it is the processor, at about 23 ms for 1000 drawn objects on a Galaxy A25. Small and far objects are
 * left out sooner, there is no grass, and the fog comes closer with the view.</li>
 * <li>The player can choose the lines too (.render-lines), whatever the preset.</li>
 * <li>BF2_FPS_CAP: frames a second at most (0 = no limit), the engine's lockFps.</li>
 * <li>BF2_TEXTURE_LIMIT: the largest textures of vehicles, weapons, soldiers and buildings (.texture-size), for mods whose
 * textures are far larger than the game's. By itself the game makes them smaller as they fill the phone's memory
 * (gles/TextureLimit.h).</li>
 * </ul>
 */
final class Graphics {
    // stored indices stay 0 Low, 1 Medium, 2 High (older launchers' .graphics files); 3 Very low and 4 Ultra low came later
    static final String[] NAMES = {"Low", "Medium", "High", "Very low", "Ultra low"};
    static final int DEFAULT = 1;
    static final int ULTRA_LOW = 4;
    /** The launcher's order: the lightest first. */
    static final int[] SHOWN = {ULTRA_LOW, 3, 0, 1, 2};

    private static final String[] ROWS = {"TerrainQuality", "GeometryQuality", "LightingQuality",
            "DynamicLightingQuality", "DynamicShadowsQuality", "EffectsQuality", "TextureQuality", "TextureFilteringQuality"};
    // the engine's presets (VideoOptions applyQualityPreset); dynamic shadows stay off below High
    private static final int[][] VALUES = {
            {1, 1, 1, 0, 0, 1, 1, 1},
            {2, 2, 2, 2, 0, 2, 2, 2},
            {3, 3, 3, 3, 3, 3, 3, 3},
            {1, 1, 1, 0, 0, 1, 1, 1}, // Very low: the game's lowest of every row, as Low
            {1, 1, 1, 0, 0, 1, 1, 1},
    };
    private static final String[] VIEW_DISTANCE = {"0.75", "0.9", "1", "0.5", "0.35"};
    private static final int[] SKIP_MIP_LEVELS = {2, 1, 0, 3, 4};
    // VideoSettings.setVideoOptionScheme: the game's own Low / Medium / High
    private static final int[] SCHEME = {0, 1, 2, 0, 0};
    private static final int[] RENDER_LINES = {720, 720, 720, 540, 450};

    /** The frame rate limit's choices, frames a second (0 = no limit), and their names. */
    static final int[] FPS_CAPS = {20, 30, 45, 60, 90, 120, 0};
    static final String[] FPS_NAMES = {"20 fps (coolest)", "30 fps", "45 fps", "60 fps", "90 fps", "120 fps", "Off (no limit, runs hotter)"};
    static final int DEFAULT_FPS_CAP = 60;

    /** The resolution's choices, in lines (0 = the preset's), and their names. */
    static final int[] LINES = {0, 250, 360, 450, 540, 640, 720, 900, 1080};
    static final String[] LINES_NAMES = {"By quality (720 lines; 540 on Very low, 450 on Ultra low)", "250 lines (very blurry, small text is hard to read)",
            "360 lines (blurry)", "450 lines", "540 lines",
            "640 lines", "720 lines", "900 lines", "1080 lines (sharpest, needs a fast phone)"};

    /** The largest object textures' choices, in pixels a side (0 = as the memory allows, -1 = never smaller), and their names. */
    static final int[] TEXTURE_SIZES = {0, -1, 1024, 512, 256};
    static final String[] TEXTURE_NAMES = {"Automatic (smaller only when they fill the phone's memory)",
            "Always full size (Android may close the game with big mods)", "1024 pixels at most", "512 pixels at most (small phones)",
            "256 pixels at most (blurry)"};

    private Graphics() {}

    private static File marker(File game) { return new File(game, ".graphics"); }
    private static File fpsMarker(File game) { return new File(game, ".fps-cap"); }
    private static File linesMarker(File game) { return new File(game, ".render-lines"); }
    private static File showFpsMarker(File game) { return new File(game, ".show-fps"); }
    private static File textureMarker(File game) { return new File(game, ".texture-size"); }

    static int current(File game) {
        try (FileInputStream in = new FileInputStream(marker(game))) {
            int c = in.read() - '0';
            if (c >= 0 && c < NAMES.length) return c;
        } catch (Exception ignored) {
        }
        return DEFAULT;
    }

    static void set(File game, int preset) {
        try (FileOutputStream out = new FileOutputStream(marker(game))) {
            out.write('0' + preset);
        } catch (Exception ignored) {
        }
    }

    /** A preset's radio button label. */
    static String shownName(int preset) { return NAMES[preset] + (preset == 3 ? " (older phones)" : preset == ULTRA_LOW ? " (very old phones: fewer objects, no grass, close fog)" : ""); }

    static int fpsCap(File game) { return number(fpsMarker(game), FPS_CAPS, DEFAULT_FPS_CAP); }

    static void setFpsCap(File game, int cap) { setNumber(fpsMarker(game), cap); }

    /** The chosen lines, 0 for the preset's. */
    static int lines(File game) { return number(linesMarker(game), LINES, 0); }

    static void setLines(File game, int lines) { setNumber(linesMarker(game), lines); }

    static int textureSize(File game) { return number(textureMarker(game), TEXTURE_SIZES, 0); }

    static void setTextureSize(File game, int side) { setNumber(textureMarker(game), side); }

    /** The choice as the engine reads it (BF2_TEXTURE_LIMIT). */
    static String textureLimit(File game) {
        int side = textureSize(game);
        return side < 0 ? "full" : Integer.toString(side);
    }

    static boolean showFps(File game) { return number(showFpsMarker(game), new int[] {0, 1}, 0) == 1; }

    static void setShowFps(File game, boolean on) { setNumber(showFpsMarker(game), on ? 1 : 0); }

    /** The number a marker file holds, if it is one of the allowed. */
    private static int number(File marker, int[] allowed, int otherwise) {
        try (FileInputStream in = new FileInputStream(marker)) {
            byte[] b = new byte[8];
            int n = in.read(b);
            int v = Integer.parseInt(new String(b, 0, Math.max(0, n), "US-ASCII").trim());
            for (int a : allowed) if (a == v) return v;
        } catch (Exception ignored) {
        }
        return otherwise;
    }

    private static void setNumber(File marker, int value) {
        try (FileOutputStream out = new FileOutputStream(marker)) {
            out.write(Integer.toString(value).getBytes("US-ASCII"));
        } catch (Exception ignored) {
        }
    }

    static String skipMipLevels(int preset) { return Integer.toString(SKIP_MIP_LEVELS[preset]); }

    static int scheme(int preset) { return SCHEME[preset]; }

    static String viewDistance(int preset) { return VIEW_DISTANCE[preset]; }

    /** The lines the frame is drawn at (at most; a smaller screen keeps its own). */
    static int renderLines(File game) {
        int chosen = lines(game);
        return chosen != 0 ? chosen : RENDER_LINES[current(game)];
    }

    /** Every profile under state/OpenBF2/Profiles takes the preset (rows not named here stay). */
    static void applyToProfiles(File state, int preset) {
        File[] profiles = new File(state, "OpenBF2/Profiles").listFiles();
        if (profiles == null) return;
        for (File profile : profiles) {
            File con = new File(profile, "Video.con");
            if (!con.isFile()) continue;
            try {
                List<String> lines = new ArrayList<>();
                try (java.io.BufferedReader in = new java.io.BufferedReader(
                        new java.io.InputStreamReader(new FileInputStream(con), "ISO-8859-1"))) {
                    for (String line; (line = in.readLine()) != null; ) lines.add(line);
                }
                StringBuilder out = new StringBuilder();
                for (String line : lines) {
                    String name = line.trim().split("\\s+")[0];
                    for (int i = 0; i < ROWS.length; i++)
                        if (name.equalsIgnoreCase("VideoSettings.set" + ROWS[i])) line = "VideoSettings.set" + ROWS[i] + " " + VALUES[preset][i];
                    if (name.equalsIgnoreCase("VideoSettings.setVideoOptionScheme")) line = "VideoSettings.setVideoOptionScheme " + SCHEME[preset];
                    if (name.equalsIgnoreCase("VideoSettings.setViewDistanceScale")) line = "VideoSettings.setViewDistanceScale " + VIEW_DISTANCE[preset];
                    if (name.equalsIgnoreCase("VideoSettings.setAntialiasing")) line = "VideoSettings.setAntialiasing Off";
                    out.append(line).append('\n');   // the engine writes its profiles with \n
                }
                try (FileOutputStream w = new FileOutputStream(con)) {
                    w.write(out.toString().getBytes("ISO-8859-1"));
                }
            } catch (Exception ignored) {
            }
        }
    }
}
