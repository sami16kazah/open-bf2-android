package io.github.sami16kazah.openbf2;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.GZIPOutputStream;

/**
 * A game log made ready for the developer's inbox (server/crash-logs): private words taken out, cut to a size a
 * phone sends in a moment, and posted. Plain Java (tools/test_crash_log.sh runs it on a PC); CrashSender decides
 * when, and asks the player.
 */
final class CrashLog {
    /** The inbox's address. Empty: the app has nowhere to send logs and does not offer it. */
    static final String INBOX = "https://openbf2-logs.crash-logs.workers.dev/v1/log";

    /** The start of a log names the phone, the driver and the mod, its end the crash: both are kept. */
    static final int HEAD = 160_000, TAIL = 480_000, LINE = 1500;
    /** What the inbox takes (server/crash-logs/worker.js). */
    static final int MAX_BYTES = 300 * 1024;

    /** Letters and digits nobody mixes up when typing a report's code into an issue. */
    private static final String LETTERS = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

    private CrashLog() {}

    static String newCode() {
        SecureRandom random = new SecureRandom();
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < 6; i++) b.append(LETTERS.charAt(random.nextInt(LETTERS.length())));
        return b.toString();
    }

    // ---- private words ----------------------------------------------------------------------------------

    private static final Pattern MAIL = Pattern.compile("[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)*\\.[A-Za-z]{2,}");
    private static final Pattern IP4 = Pattern.compile("(?<![\\d.])(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})(?![\\d.])");
    private static final Pattern IP6 = Pattern.compile("(?<![0-9A-Fa-f:])(?:[0-9A-Fa-f]{1,4}:){4,7}[0-9A-Fa-f]{1,4}(?![0-9A-Fa-f:])");
    private static final Pattern PASSWORD = Pattern.compile("(?i)(passw(?:or)?d\"?(?:\\s*[=:,]\\s*|\\s+)|\\bpass[=:])(\"[^\"]*\"|\\S+)");
    private static final Pattern STORAGE = Pattern.compile("/storage/(?:emulated/\\d+|[^/\\s]+)");
    /** The engine's own lines that name players or servers (ServerGameLogic, PythonHost, BF2Engine, SwiffHost). */
    private static final Pattern SPAWN = Pattern.compile("^(\\[spawn\\] server: ).*(, point \\d)");
    private static final Pattern SCRIPT = Pattern.compile("^(\\[spawn\\] script [^(]*)\\(.*\\)( in )");
    private static final Pattern REVIVED = Pattern.compile("^(\\[bots\\] revived ).*");
    private static final Pattern JOIN = Pattern.compile("^(\\[join\\] (?:queued|joining|network join) )[^\\s:]+");
    private static final Pattern REFUSED = Pattern.compile("^(\\[join\\] )\\S+( refused)");
    private static final Pattern RESOLVE = Pattern.compile("^(\\[join\\] SwiffHost: )'.*'");

    /** The words of this phone's player to take out: names as whole words, passwords and keys anywhere. */
    static final class Private {
        private final List<Pattern> names = new ArrayList<>();
        private final List<String> secrets = new ArrayList<>();

        Private name(String name) {
            String n = name == null ? "" : name.trim();
            // the game's own profile name stands in thousands of lines ("Default")
            if (n.length() >= 2 && !n.equalsIgnoreCase("Default"))
                names.add(Pattern.compile("(?<![\\p{L}\\p{N}_])" + Pattern.quote(n) + "(?![\\p{L}\\p{N}_])",
                        Pattern.CASE_INSENSITIVE | Pattern.UNICODE_CASE));
            return this;
        }

        /** Shorter ones would hit ordinary words and numbers; PASSWORD finds those where the log names them. */
        Private secret(String secret) {
            String s = secret == null ? "" : secret.trim();
            if (s.length() >= 4) secrets.add(s);
            return this;
        }
    }

    static String clean(String line, Private mine) {
        String s = line;
        for (String secret : mine.secrets) s = s.replace(secret, "<secret>");
        if (s.startsWith("[")) {
            s = SPAWN.matcher(s).replaceFirst("$1<player>$2");
            s = SCRIPT.matcher(s).replaceFirst("$1(<player>)$2");
            s = REVIVED.matcher(s).replaceFirst("$1<player>");
            s = JOIN.matcher(s).replaceFirst("$1<address>");
            s = REFUSED.matcher(s).replaceFirst("$1<address>$2");
            s = RESOLVE.matcher(s).replaceFirst("$1<address>");
        }
        for (Pattern name : mine.names) s = name.matcher(s).replaceAll("<player>");
        if (s.indexOf('@') >= 0) s = MAIL.matcher(s).replaceAll("<mail>");
        if (s.indexOf("ass") >= 0 || s.indexOf("ASS") >= 0) s = PASSWORD.matcher(s).replaceAll("$1<secret>");
        if (s.indexOf("/storage/") >= 0) s = STORAGE.matcher(s).replaceAll("<storage>");
        if (s.indexOf(':') >= 0) s = IP6.matcher(s).replaceAll("<address>");
        return addresses(s);
    }

    /** Internet and home network addresses; 127.0.0.1, 0.0.0.0 and version numbers past 255 stay. */
    private static String addresses(String s) {
        Matcher m = IP4.matcher(s);
        StringBuffer out = null;
        while (m.find()) {
            boolean address = !m.group().equals("0.0.0.0") && !m.group(1).equals("127");
            for (int i = 1; i <= 4; i++) address &= Integer.parseInt(m.group(i)) <= 255;
            if (!address) continue;
            if (out == null) out = new StringBuffer();
            m.appendReplacement(out, "<address>");
        }
        return out == null ? s : m.appendTail(out).toString();
    }

    /**
     * The log without private words and without the renderer's call trace (a third of a log, no use here): its
     * first {@link #HEAD} and last {@link #TAIL} characters.
     */
    static String read(InputStream in, Private mine) throws IOException {
        StringBuilder head = new StringBuilder();
        ArrayDeque<String> tail = new ArrayDeque<>();
        long kept = 0, left = 0;
        BufferedReader lines = new BufferedReader(new InputStreamReader(in, StandardCharsets.UTF_8), 1 << 16);
        for (String line; (line = lines.readLine()) != null; ) {
            if (line.contains("[trace]")) continue;
            if (line.length() > LINE) line = line.substring(0, LINE) + "...";
            line = clean(line, mine);
            if (kept == 0 && head.length() + line.length() < HEAD) {
                head.append(line).append('\n');
                continue;
            }
            tail.add(line);
            kept += line.length() + 1;
            while (kept > TAIL) {
                left++;
                kept -= tail.remove().length() + 1;
            }
        }
        if (left > 0) head.append("[... ").append(left).append(" lines left out ...]\n");
        for (String line : tail) head.append(line).append('\n');
        return head.toString();
    }

    static String read(File log, Private mine) throws IOException {
        try (InputStream in = new FileInputStream(log)) {
            return read(in, mine);
        }
    }

    // ---- what happened ----------------------------------------------------------------------------------

    /** The crash line at the end of a log ("[crash] signal 11 (Segmentation fault), ..."), or null. */
    static String crashLine(File log) {
        String found = null;
        try (RandomAccessFile f = new RandomAccessFile(log, "r")) {
            byte[] tail = new byte[(int) Math.min(f.length(), 64 * 1024)];
            f.seek(f.length() - tail.length);
            f.readFully(tail);
            for (String line : new String(tail, StandardCharsets.UTF_8).split("\n"))
                if (line.startsWith("[crash] ")) found = line.trim();
        } catch (IOException e) {
            return null;
        }
        return found;
    }

    private static final Pattern MOD = Pattern.compile("(?m)^\\[android\\] mod ([A-Za-z0-9_.-]+)");

    /** The mod a log says it ran (GameActivity writes it since v2026.12.28.6), or the given one. */
    static String modOf(String log, String otherwise) {
        Matcher m = MOD.matcher(log);
        return m.find() ? m.group(1) : otherwise;
    }

    private static final Pattern BUILD = Pattern.compile("(?m)^\\[android\\] build ([^,\n]{1,60}),");
    private static final Pattern FRAME = Pattern.compile("(?m)^ {2}#\\d\\d pc \\S+ ([^\\s+]{1,60}\\+0x[0-9a-f]{1,16})");
    private static final Pattern OURS = Pattern.compile("(?:libbf2_client(?:_pr)?|libaidll|libdice_py(?:27)?|libSDL3|libopenal)\\.so\\+.*");
    private static final Pattern JAVA = Pattern.compile("([A-Za-z0-9_.$]+(?:Exception|Error))");

    private static final Pattern SAYS = Pattern.compile("(?m)^(?:Text|Expression): *(\\S.*)$");
    private static final Pattern PLACE = Pattern.compile("(?m)^File: *(?:.*[/\\\\])?([^/\\\\\n]+)\nLine: *(\\d+)");
    /** The last line of a Python error ("stderr: SyntaxError: ..."), not its indented trace. */
    private static final Pattern PYTHON = Pattern.compile("(?m)^stderr: (?!Traceback)(\\S.*)$");

    /**
     * The engine's own fatal message in a log, on one line with its place in the source, or null. The game ends right
     * after it; before v2026.12.29 a second crash with nothing to do with it followed (exit() under Android's threads).
     */
    static String fatal(String log) {
        int at = log.lastIndexOf("\nFATAL ERROR: ");
        if (at < 0) return null;
        String text = log.substring(at + 1, Math.min(log.length(), at + 6000));
        int end = text.indexOf("\nCurrent confile:");
        if (end > 0) text = text.substring(0, end);
        Matcher says = SAYS.matcher(text), place = PLACE.matcher(text), python = PYTHON.matcher(text);
        String what = says.find() ? says.group(1) : text.substring(13).split("\n", 2)[0];
        String last = null;
        while (python.find()) last = python.group(1);
        what = one(what, 160) + (last == null ? "" : " ... " + one(last, 160));
        return what + (place.find() ? " (" + place.group(1) + ":" + place.group(2) + ")" : "");
    }

    /**
     * Which error a log shows: the build, and the engine's fatal message, or where in the program it crashed (or how it
     * ended, and the mod). The same error is sent once. The inbox sorts what arrives in the same way (server/crash-logs/errors.js), for itself.
     */
    static String errorOf(String log, String ended, String mod) {
        Matcher b = BUILD.matcher(log);
        String build = b.find() ? b.group(1) : "?", what = "";
        String crash = log.substring(log.lastIndexOf("\n[crash] ") + 1), fatal = fatal(log);
        if (fatal != null) {
            what = "error: " + fatal.replaceAll("0x[0-9a-fA-F]{9,}|\\b\\d{7,}\\b", "#");       // not the addresses of one run
        } else if (crash.startsWith("[crash] signal ")) {
            List<String> frames = new ArrayList<>();
            int from = 2;               // the crash report's own frames, up to the kernel's jump into it
            for (Matcher m = FRAME.matcher(crash); m.find(); ) {
                frames.add(m.group(1));
                if (m.group(1).contains("vdso")) from = frames.size();
            }
            int found = 0;
            for (int i = from; i < frames.size() && found < 3; i++)
                if (OURS.matcher(frames.get(i)).matches()) {
                    what += " " + frames.get(i);
                    found++;
                }
            if (found > 0) what = crash.substring(8, Math.min(crash.length(), 17)).trim() + what;
        } else if (crash.startsWith("[crash] Java")) {
            Matcher kind = JAVA.matcher(crash);
            int at = crash.indexOf("\n\tat io.github.");
            if (kind.find()) what = kind.group(1) + (at < 0 ? "" : " " + crash.substring(at + 5).split("\n", 2)[0]);
        }
        if (what.isEmpty()) what = ended.split("[:,(]", 2)[0].trim() + ", mod " + mod;
        return (build + " | " + what).replace('\n', ' ');
    }

    // ---- the report -------------------------------------------------------------------------------------

    /** What the inbox refuses: control characters and invisible or direction-changing ones (worker.js NOT_TEXT). */
    private static final Pattern NOT_TEXT = Pattern.compile("[\\x00-\\x08\\x0B-\\x1F\\x7F-\\x9F\\u200B-\\u200F\\u202A-\\u202E\\u2060-\\u206F\\uFEFF]");
    /** The first line of every game's log (nativeSetGameDir). */
    private static final String FIRST = "[android] game folder ";

    /** One line of the report's header: no line breaks, not empty, not endless. */
    private static String one(String text, int most) {
        String s = text == null ? "" : text.replaceAll("\\s+", " ").trim();
        return s.isEmpty() ? "?" : s.substring(0, Math.min(s.length(), most));
    }

    /**
     * The text that is sent. The inbox checks this format line by line (server/crash-logs/worker.js) and keeps nothing
     * else, so a change here needs the same change there.
     */
    static String report(String code, String build, String phone, String android, String ended, java.util.Date written, String mod,
                         String settings, File[] files, String log, String threads) {
        java.text.SimpleDateFormat utc = new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss 'UTC'", Locale.ROOT);
        utc.setTimeZone(java.util.TimeZone.getTimeZone("UTC"));
        String name = mod.replaceAll("[^A-Za-z0-9_.-]", "_");
        StringBuilder b = new StringBuilder("OpenBF2 log report 1\ncode: ").append(code)
                .append("\nlauncher: build ").append(one(build, 100))
                .append("\nphone: ").append(one(phone, 300)).append(", Android ").append(one(android, 20).replace(' ', '_'))
                .append("\nended: ").append(one(ended, 600))
                .append("\nwritten: ").append(utc.format(written))
                .append("\nmod: ").append(name)
                .append("\nsettings now: graphics ").append(one(settings, 300))
                .append("\nfiles of mods/").append(name).append(":\n");
        // a mod copied without its main archives crashes too: its files by name and size
        if (files != null) for (int i = 0; i < files.length && i < 80; i++)
            b.append("  ").append(one(files[i].getName(), 100)).append(files[i].isDirectory() ? "/" : " " + files[i].length()).append('\n');
        b.append("---- log ----\n");
        if (!log.startsWith(FIRST)) b.append(FIRST).append("(not in this log)\n");
        b.append(log);
        if (!threads.isEmpty()) b.append("---- threads ----\n").append(threads);
        return NOT_TEXT.matcher(b).replaceAll("?");
    }

    // ---- sending ----------------------------------------------------------------------------------------

    /** The report compressed; one that is still too large loses the middle of its log. */
    static byte[] pack(String report) throws IOException {
        byte[] packed = gzip(report);
        for (int keep = TAIL; packed.length > MAX_BYTES && keep > 20_000; keep /= 2) {
            int from = Math.max(0, report.length() - keep), to = Math.min(from, 40_000);
            packed = gzip(report.substring(0, to) + "\n[... cut to size ...]\n" + report.substring(from));
        }
        return packed;
    }

    private static byte[] gzip(String text) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (OutputStream zip = new GZIPOutputStream(out)) {
            zip.write(text.getBytes(StandardCharsets.UTF_8));
        }
        return out.toByteArray();
    }

    enum Result { SENT, KNOWN, LATER, REFUSED }

    /**
     * Posts a packed report. KNOWN: the inbox has enough logs of this error and only counted it; LATER: no connection, or
     * the inbox is full or busy (the next launcher start tries again); REFUSED: the inbox will never take this one.
     */
    static Result post(String inbox, byte[] packed, String code) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL(inbox).openConnection();
            c.setRequestMethod("POST");
            c.setInstanceFollowRedirects(false);
            c.setUseCaches(false);
            c.setConnectTimeout(15_000);
            c.setReadTimeout(30_000);
            c.setDoOutput(true);
            c.setFixedLengthStreamingMode(packed.length);
            c.setRequestProperty("User-Agent", "OpenBF2");
            c.setRequestProperty("Content-Type", "application/gzip");
            c.setRequestProperty("X-Report", code);
            try (OutputStream out = c.getOutputStream()) {
                out.write(packed);
            }
            int status = c.getResponseCode();
            if (status == 200) {
                try (InputStream in = c.getInputStream()) {
                    return in.read() == 'k' && in.read() == 'n' ? Result.KNOWN : Result.SENT;      // "known" or "kept"
                }
            }
            return status == 400 || status == 413 || status == 415 ? Result.REFUSED : Result.LATER;
        } catch (IOException | RuntimeException e) {
            return Result.LATER;
        } finally {
            if (c != null) c.disconnect();
        }
    }
}
