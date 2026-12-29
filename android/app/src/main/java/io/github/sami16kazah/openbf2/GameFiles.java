package io.github.sami16kazah.openbf2;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * Finds game archives that a copy left incomplete, before the game starts: with a short Common_client.zip the engine ends
 * at its first texture, and a map with a cut server.zip has no game modes. Reads only the end of each archive. Plain Java
 * (tools/test_game_files.sh runs it on a PC).
 */
final class GameFiles {
    /** Battlefield 2's main archives and their sizes in 1.50. Much smaller ones lack files the engine needs. */
    private static final Object[][] MAIN = {
        {"Common_client.zip", 149828360L}, {"Common_server.zip", 80011L}, {"Fonts_client.zip", 12284200L},
        {"Menu_client.zip", 42196891L}, {"Menu_server.zip", 471665L}, {"Objects_client.zip", 641042098L},
        {"Objects_server.zip", 51331352L}, {"Shaders_client.zip", 224632L},
    };

    private GameFiles() {}

    /** One line for each archive of the mod (and of Battlefield 2 under it) that looks incomplete. Empty: all fine. */
    static List<String> problems(File game, String mod) {
        List<String> found = new ArrayList<>();
        File bf2 = new File(game, "mods/bf2");
        boolean alone = mod.equals(PR);         // Project Reality does not use Battlefield 2's files
        if (!alone && bf2.isDirectory()) {
            File[] files = list(bf2);
            for (Object[] main : MAIN) {
                String name = (String) main[0];
                long whole = (Long) main[1];
                File f = null;
                for (File x : files) if (x.getName().equalsIgnoreCase(name)) f = x;
                if (f == null) found.add("mods/bf2/" + name + " is missing");
                else if (f.length() < whole / 2) found.add("mods/bf2/" + f.getName() + " has " + size(f.length()) + ", the original "
                        + size(whole));
                else if (!whole(f)) found.add("mods/bf2/" + f.getName() + " is damaged or not completely copied");
            }
            levels(bf2, "mods/bf2/", found);
        }
        File own = new File(game, "mods/" + mod);
        if (!mod.equalsIgnoreCase("bf2") && own.isDirectory()) {
            for (File f : list(own)) zip(f, "mods/" + mod + "/", found);
            levels(own, "mods/" + mod + "/", found);
        }
        return found;
    }

    private static final String PR = "pr";

    private static void levels(File mod, String path, List<String> found) {
        for (File levels : list(mod)) {
            if (!levels.isDirectory() || !levels.getName().equalsIgnoreCase("levels")) continue;
            for (File level : list(levels))
                for (File f : list(level))
                    if (f.getName().equalsIgnoreCase("server.zip") || f.getName().equalsIgnoreCase("client.zip"))
                        zip(f, path + levels.getName() + "/" + level.getName() + "/", found);
        }
    }

    private static void zip(File f, String path, List<String> found) {
        if (f.isFile() && f.getName().toLowerCase(java.util.Locale.ROOT).endsWith(".zip") && !whole(f))
            found.add(path + f.getName() + " is damaged or not completely copied");
    }

    /**
     * Whether a zip has its end: the record after its list of entries, and the list where the record says. A file cut
     * short has neither. True as well when the file cannot be read: only what is certain is reported.
     */
    static boolean whole(File zip) {
        try (RandomAccessFile f = new RandomAccessFile(zip, "r")) {
            long length = f.length();
            if (length < 22) return false;
            for (int most : new int[] {22, 65535 + 22}) {       // nearly always there is no comment behind the record
                byte[] tail = new byte[(int) Math.min(length, most)];
                f.seek(length - tail.length);
                f.readFully(tail);
                for (int i = tail.length - 22; i >= 0; i--) {
                    if (tail[i] != 'P' || tail[i + 1] != 'K' || tail[i + 2] != 5 || tail[i + 3] != 6) continue;
                    long list = u32(tail, i + 12), start = u32(tail, i + 16), at = length - tail.length + i;
                    if (list == 0xFFFFFFFFL || start == 0xFFFFFFFFL) return true;       // zip64: sizes elsewhere
                    if (start + list > at) continue;
                    if (list == 0) return true;
                    byte[] first = new byte[4];
                    f.seek(at - list);          // also right for a zip with something in front of it
                    f.readFully(first);
                    if (first[0] == 'P' && first[1] == 'K' && first[2] == 1 && first[3] == 2) return true;
                }
            }
            return false;
        } catch (IOException e) {
            return true;
        }
    }

    private static long u32(byte[] b, int at) {
        return (b[at] & 255L) | (b[at + 1] & 255L) << 8 | (b[at + 2] & 255L) << 16 | (b[at + 3] & 255L) << 24;
    }

    private static String size(long bytes) {
        return bytes >= 1L << 20 ? (bytes >> 20) + " MB" : (bytes >> 10) + " KB";
    }

    private static File[] list(File dir) {
        File[] files = dir.listFiles();
        if (files == null) return new File[0];
        Arrays.sort(files);
        return files;
    }
}
