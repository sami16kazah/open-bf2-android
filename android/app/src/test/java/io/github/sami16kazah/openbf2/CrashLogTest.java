package io.github.sami16kazah.openbf2;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Random;

/** CrashLog on a PC (tools/test_crash_log.sh). Arguments: the test inbox's address, and logs of real games to try. */
public final class CrashLogTest {
    private static int checks, failed;

    private static void check(String name, boolean ok) {
        checks++;
        if (!ok) failed++;
        System.out.println((ok ? "ok   " : "FAIL ") + name);
    }

    private static void same(String name, String want, String got) {
        check(name, want.equals(got));
        if (!want.equals(got)) System.out.println("     want " + want + "\n     got  " + got);
    }

    public static void main(String[] args) throws Exception {
        CrashLog.Private mine = new CrashLog.Private().name("Sgt. Pepper").name("Default").name("x").name(null)
                .secret("hunter22").secret("123");
        String[][] lines = {
            // what the log says, what is sent
            {"[spawn] server: Sgt. Pepper, point 3, team 1, kit 2: waits (tick 5, spawn at 9)", "[spawn] server: <player>, point 3, team 1, kit 2: waits (tick 5, spawn at 9)"},
            {"[spawn] server: a, point 1b, point 3, team 1, kit 2: ok", "[spawn] server: <player>, point 3, team 1, kit 2: ok"},
            {"[spawn] script setSpawnTime 5 (Someone (ABC)) in init.py:12 f < g.py:3 h", "[spawn] script setSpawnTime 5 (<player>) in init.py:12 f < g.py:3 h"},
            {"[bots] revived Someone Else", "[bots] revived <player>"},
            {"[join] queued play.example.org port 16567 query port 29900: yes", "[join] queued <address> port 16567 query port 29900: yes"},
            {"[join] joining 192.168.1.20", "[join] joining <address>"},
            {"[join] network join 192.168.1.20:16567 -> 2 (password)", "[join] network join <address>:16567 -> 2 (password)"},
            {"[join] host.example.org refused: no profile is logged in", "[join] <address> refused: no profile is logged in"},
            {"[join] SwiffHost: 'host.example.org' does not resolve", "[join] SwiffHost: <address> does not resolve"},
            {"[lan] server info 10.0.0.7:29900 gamename 'battlefield2' matches", "[lan] server info <address>:29900 gamename 'battlefield2' matches"},
            {"[pr] SGT. PEPPER's server", "[pr] <player>'s server"},
            {"[pr] console: sv.password \"my word\" | done", "[pr] console: sv.password <secret> | done"},
            {"[pr] console: sv.password hunter22", "[pr] console: sv.password <secret>"},
            {"a line with hunter22 inside", "a line with <secret> inside"},
            {"mail someone.else+1@mail.example.org now", "mail <mail> now"},
            {"address fe80:0:0:0:1234:5678:9abc:def0 here", "address <address> here"},
            {"open /storage/emulated/0/Android/data/io.github.sami16kazah.openbf2/files/game", "open <storage>/Android/data/io.github.sami16kazah.openbf2/files/game"},
            {"open /storage/1A2B-3C4D/Android/data", "open <storage>/Android/data"},
            // and what must stay as it is
            {"16:15:04.715 [    0] RendDX9_base_ctor: Direct3DCreate9(0x20) -> 0xEA823B90", null},
            {"[android] build 20261228-1258 5246394+, Android 17, SM-S938B, RAM 11112 MB (5263 MB free), graphics High", null},
            {"version 1.5.3153.0, SDL 3.2.300.1, listening on 0.0.0.0 and 127.0.0.1", null},
            {"[GLES] gpu: Mali-G68 MC4, OpenGL ES 3.2 v1.r38p1-01eac0.1234", null},
            {"  #05 pc 0x75727c251c libbf2_client_pr.so+0x10bd51c _ZN4dice3hfe2ai12AIObjectUnit4initEv", null},
            {"LocalProfileManager: first-start Default profile at scheme 2, resolution 1280x720@60Hz, 123 x", null},
            {"render pass classes: 12, passed 7", null},
            // the details of a crash (android/jni/CrashReport.h)
            {"  thread \"SDLThread\" (12345), signal code 1", null},
            {"  Android says: Scudo ERROR: corrupted chunk header at address 0x200007a2c8f5e10", null},
            {"  the thread's stack is full (stack pointer 0x7a2c8f5e10)", null},
            {"  the address is in [anon:scudo:primary] (rw-p), 0x1f0 after its start, 0x3fe10 before its end", null},
            {"  the address is in no memory of the game: 0x40 after the end of libbf2_client.so (r-xp), 0x10 before base.apk (r--p)", null},
            {"  pc 0000006fbb6e271c  lr 0000006fbb6e254c  sp 0000007a2c8f5e10", null},
            {"  x25 0000000000000000 b400007b1c2d3e4f 0000000000000001 fffffffffffffff8 0000007a2c8f5e80", null},
            {"    thread \"Thread-12\" (12350) crashed too: signal 6, address 0x1a2b", null},
            {"    #03 pc 0x73250e984c [vdso]+0x84c __kernel_rt_sigreturn", null},
        };
        for (String[] l : lines) same(l[0].substring(0, Math.min(60, l[0].length())), l[1] == null ? l[0] : l[1], CrashLog.clean(l[0], mine));

        StringBuilder big = new StringBuilder("[android] mod bf2043\nfirst line\n");
        for (int i = 0; i < 60_000; i++) big.append("16:15:04 [trace] call ").append(i).append("\nline ").append(i).append(" of a long game\n");
        big.append("[crash] signal 11 (Segmentation fault), fault address 0x8\n  #00 pc 0x1 libbf2_client.so+0x1 main\n");
        File file = File.createTempFile("crashlog", ".log");
        file.deleteOnExit();
        Files.write(file.toPath(), big.toString().getBytes(StandardCharsets.UTF_8));
        String cut = CrashLog.read(file, mine);
        check("a long log keeps its start and its end", cut.startsWith("[android] mod bf2043\nfirst line\n") && cut.endsWith("libbf2_client.so+0x1 main\n")
                && cut.contains(" lines left out ...]") && cut.length() < CrashLog.HEAD + CrashLog.TAIL + 100);
        check("no call trace is sent", !cut.contains("[trace]"));
        same("the crash line", "[crash] signal 11 (Segmentation fault), fault address 0x8", CrashLog.crashLine(file));
        same("the mod", "bf2043", CrashLog.modOf(cut, "bf2"));
        same("the mod of an older log", "bf2", CrashLog.modOf("[android] build\n", "bf2"));
        File well = File.createTempFile("crashlog", ".log");
        well.deleteOnExit();
        Files.write(well.toPath(), "a game that ended well\n".getBytes(StandardCharsets.UTF_8));
        check("a good end is no crash", CrashLog.crashLine(well) == null);
        check("a missing log is no crash", CrashLog.crashLine(new File("/nonexistent/openbf2.log")) == null);

        // the same error is one, whatever else differs between two games
        String crash = "[android] build 20261228-1510 0522e97, Android 17\n%s\n[crash] signal 11 (Segmentation fault), fault address %s\n"
                + "  #00 pc 0x%s libbf2_client_pr.so+0x1c283c0 \n  #01 pc 0x2 libsigchain.so+0x7068 _ZN3art\n  #02 pc 0x3 [vdso]+0x848 __kernel_rt_sigreturn\n"
                + "  #03 pc 0x%s libaidll.so+%s \n  #04 pc 0x5 libc.so+0x77 abort\n  #05 pc 0x5 libaidll.so+0x19583c \n  #06 pc 0x6 libbf2_client_pr.so+0x10bd51c _ZN4dice\n  #07 pc 0x7 libSDL3.so+0x%s \n";
        String one = CrashLog.errorOf(String.format(crash, "map a", "0x8", "71", "72", "0x1f9058", "1"), "native crash: x", "pr");
        same("which error", "20261228-1510 0522e97 | signal 11 libaidll.so+0x1f9058 libaidll.so+0x19583c libbf2_client_pr.so+0x10bd51c", one);
        same("the same in another game", one, CrashLog.errorOf(String.format(crash, "map b", "0xffff10", "91", "92", "0x1f9058", "2"), "killed by signal 11", "pr"));
        same("the details of a newer build do not make it another error", one, CrashLog.errorOf(String.format(crash, "map a", "0x8", "71", "72", "0x1f9058", "1")
                .replace("  #00 pc", "  thread \"SDLThread\" (12345), signal code 1\n  Android says: Scudo ERROR: x\n  pc 01  lr 02  sp 03\n  #00 pc")
                + "  the other threads:\n    thread \"sound\" (12346)\n    #00 pc 0x1 libopenal.so+0x1 \n    #01 pc 0x2 [vdso]+0x84c __kernel_rt_sigreturn\n    #02 pc 0x3 libSDL3.so+0x4 \n",
                "native crash: x", "pr"));
        check("another place is another error", !one.equals(CrashLog.errorOf(String.format(crash, "map a", "0x8", "71", "72", "0x1f9060", "1"), "native crash: x", "pr")));
        check("another build too", !one.equals(CrashLog.errorOf(String.format(crash, "map a", "0x8", "71", "72", "0x1f9058", "1").replace("-1510", "-1700"), "native crash: x", "pr")));
        same("out of memory", "20261228-1510 0522e97 | low memory, mod bf2043", CrashLog.errorOf("[android] build 20261228-1510 0522e97, x\n", "low memory (lmk), memory 5120 MB PSS", "bf2043"));
        same("a Java error", "b | java.lang.IllegalStateException io.github.sami16kazah.openbf2.FpsPad.show(FpsPad.java:88)",
                CrashLog.errorOf("[android] build b, x\n[crash] Java, thread main: java.lang.IllegalStateException: 7\n\tat android.view.View.a(View.java:1)\n\tat io.github.sami16kazah.openbf2.FpsPad.show(FpsPad.java:88)\n", "Java crash", "bf2"));

        // the engine's own fatal message says what went wrong, not the crash of an unrelated thread behind it
        String said = "[android] build b, x\n%s\nFATAL ERROR: Debug assertion failed!\n\nVersion: 1.5\nModule: M\nFile: %s\nLine: %s\n\nText: %s\n\nCurrent confile:\n\n%s";
        String second = "FORTIFY: pthread_mutex_lock called on a destroyed mutex (0x7849b7b260)\n\n[crash] signal 6 (Aborted), fault address 0x1\n"
                + "  #00 pc 0x1 libbf2_client.so+0x1c1c440 \n  #01 pc 0x2 [vdso]+0x84c __kernel_rt_sigreturn\n  #02 pc 0x3 libminikin.so+0x110050 \n";
        String rpg = " subgeom 1 lod 2 not available. Object=bf4_rpg7v2 lodcount=2";
        String gun = CrashLog.errorOf(String.format(said, "map a", "Game/Objects/SingleFireComp.cpp", "149", rpg, second), "killed by signal 6: x", "BF2043");
        same("a fatal message", "b | error: subgeom 1 lod 2 not available. Object=bf4_rpg7v2 lodcount=2 (SingleFireComp.cpp:149)", gun);
        same("the same without the second crash", gun, CrashLog.errorOf(String.format(said, "map b", "Game/Objects/SingleFireComp.cpp", "149", rpg,
                "[crash] error: subgeom 1\n  #00 pc 0x9 libbf2_client.so+0x77 \n"), "quit with error 1", "BF2043"));
        check("two messages are two errors", !gun.equals(CrashLog.errorOf(String.format(said, "map a", "C:\\dice\\TextureManager.cpp", "535",
                "Failed to create dx texture. HRESULT 0x8876086C", second), "killed by signal 6: x", "BF2043")));
        same("a Windows path", "Failed to create dx texture. HRESULT 0x8876086C (TextureManager.cpp:535)",
                CrashLog.fatal(String.format(said, "", "C:\\dice\\TextureManager.cpp", "535", "Failed to create dx texture. HRESULT 0x8876086C", second)));
        same("a script's message names its error", "init_module failed: stderr: Traceback (most recent call last): ... SyntaxError: \"bad\" (PythonHost.cpp:281)",
                CrashLog.fatal(String.format(said, "", "Game/Python/PythonHost.cpp", "281", "init_module failed: stderr: Traceback (most recent call last):\n"
                        + "stderr:   File \"players.py\", line 1\nstderr: SyntaxError: \"bad\"", second)));
        check("no fatal message", CrashLog.fatal("[android] build b, x\n[crash] signal 11\n") == null);
        same("the crash line of a fatal message", "[crash] error: no files (GameLogic.cpp:1147)",
                CrashLog.crashLine(Files.write(File.createTempFile("crashlog", ".log").toPath(), "x\n[crash] error: no files (GameLogic.cpp:1147)\n  #00 pc 0x1 a.so+0x1\n".getBytes(StandardCharsets.UTF_8)).toFile()));

        Random random = new Random(5);
        StringBuilder noise = new StringBuilder("the start\n");
        while (noise.length() < 600_000) noise.append((char) (33 + random.nextInt(90)));
        byte[] packed = CrashLog.pack(noise + "\nthe end");
        check("a log that does not compress still fits (" + packed.length + " bytes)", packed.length <= CrashLog.MAX_BYTES);
        String back = new String(unzip(packed), StandardCharsets.UTF_8);
        check("and keeps its start and its end", back.startsWith("the start\n") && back.endsWith("\nthe end"));
        boolean codes = true;
        for (int i = 0; i < 5000; i++) codes &= CrashLog.newCode().matches("[A-HJ-NP-Z2-9]{6}");
        check("codes the inbox takes", codes);

        if (args.length > 0) {
            check("the inbox takes it", CrashLog.post(args[0] + "/v1/log", CrashLog.pack(report("TEST22", cut)), "TEST22") == CrashLog.Result.SENT);
            String odd = "[android] game folder x\n\u001b[2J \u202e \u0000 \ufeff caf\u00e9 \ud83d\ude00 \ud83d tab\there\n";
            check("odd characters in a game's log do not stop it", CrashLog.post(args[0] + "/v1/log", CrashLog.pack(report("TEST66", odd)), "TEST66") == CrashLog.Result.SENT);
            check("a large one that does not compress", CrashLog.post(args[0] + "/v1/log", CrashLog.pack(report("TEST77", lines(random, 640_000))), "TEST77") == CrashLog.Result.SENT);
            String again = report("TEST9A", "[android] game folder x\n" + String.format(crash, "map a", "0x8", "71", "72", "0x1f9058", "1"));
            check("a new error is kept", CrashLog.post(args[0] + "/v1/log", CrashLog.pack(again), "TEST9A") == CrashLog.Result.SENT);
            check("the same one again is only known", CrashLog.post(args[0] + "/v1/log", CrashLog.pack(again.replace("map a", "map b")), "TEST9A") == CrashLog.Result.KNOWN);
            check("another code than its own is refused", CrashLog.post(args[0] + "/v1/log", CrashLog.pack(report("TEST22", cut)), "TEST88") == CrashLog.Result.REFUSED);
            check("one it refuses is not tried again", CrashLog.post(args[0] + "/v1/log", "no log, only text here".getBytes(), "TEST33") == CrashLog.Result.REFUSED);
            check("a wrong address: later", CrashLog.post(args[0] + "/other", packed, "TEST44") == CrashLog.Result.LATER);
        }
        check("no connection: later", CrashLog.post("http://127.0.0.1:9/v1/log", packed, "TEST55") == CrashLog.Result.LATER);

        for (int i = 1; i < args.length; i++) {
            long from = System.nanoTime();
            String real = CrashLog.read(new File(args[i]), mine);
            String code = CrashLog.newCode();
            byte[] sent = CrashLog.pack(report(code, real));
            System.out.println("     real log " + new File(args[i]).length() + " bytes -> " + real.length() + " -> " + sent.length
                    + " packed, " + (System.nanoTime() - from) / 1_000_000 + " ms, crash: " + CrashLog.crashLine(new File(args[i])));
            check("a real log goes through", args.length == 0 || CrashLog.post(args[0] + "/v1/log", sent, code) == CrashLog.Result.SENT);
        }
        System.out.println(checks + " checks, " + failed + " failed");
        System.exit(failed == 0 ? 0 : 1);
    }

    /** A report as CrashSender makes it, with fields as strange as a phone may have them. */
    private static String report(String code, String log) {
        return CrashLog.report(code, "20261228-1510 0522e97+", "Marke & S\u00f6hne X-1, SoC A\nB (c), ABI arm64-v8a, 8 cores", "16 beta",
                "native crash: [crash] signal 11\n (x)", new java.util.Date(0), "bf 2043", "High, bots 32, bot skill 50, all weapons unlocked on",
                new File("/etc").listFiles(), log, "");
    }

    private static String lines(Random random, int length) {
        StringBuilder b = new StringBuilder("[android] game folder x\n");
        while (b.length() < length) {
            for (int i = 0; i < 120; i++) b.append((char) (33 + random.nextInt(90)));
            b.append('\n');
        }
        return b.toString();
    }

    private static byte[] unzip(byte[] packed) throws Exception {
        try (java.util.zip.GZIPInputStream in = new java.util.zip.GZIPInputStream(new ByteArrayInputStream(packed))) {
            java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            for (int n; (n = in.read(buf)) > 0; ) out.write(buf, 0, n);
            return out.toByteArray();
        }
    }
}
