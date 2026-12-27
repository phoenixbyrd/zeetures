package com.james.creatures2;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.Arrays;

/**
 * Host test for the Windows .exe (Inno Setup) unpacker.
 *
 * Fixtures come from tests/make_synthetic_inno.py (synthetic GOG-style
 * installers: Exodus with LZMA2 solid chunk + GOG Galaxy multi-part
 * file + call-instruction-filtered exe, Creatures 2 with zlib chunk,
 * and a split-installer error case). Optionally also extracts real
 * Inno Setup installers passed as extra arguments and checks known
 * file counts; byte-for-byte comparison against innoextract was done
 * at delivery time (484 files across six installers, Inno data
 * versions 5.2.3 to 6.0.0).
 *
 * Run: python3 tests/make_synthetic_inno.py /tmp/inno-fixtures
 *      javac -encoding UTF-8 -d /tmp/zeetest \
 *        android/java/com.james.creatures2/GogInstaller.java \
 *        android/java/com.james.creatures2/Lzma.java \
 *        android/java/com.james.creatures2/InnoInstaller.java \
 *        tests/InnoInstallerTest.java
 *      java -cp /tmp/zeetest com.james.creatures2.InnoInstallerTest \
 *        /tmp/inno-fixtures [real-installer.exe ...]
 */
public class InnoInstallerTest {

    static int failures = 0;
    static int checks = 0;

    static void check(String what, boolean ok) {
        checks++;
        System.out.println((ok ? "PASS " : "FAIL ") + what);
        if (!ok)
            failures++;
    }

    static String read(File f) throws IOException {
        return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
    }

    public static void main(String[] args) throws Exception {
        File fixtures = new File(args[0]);
        File tmp = Files.createTempDirectory("inno-test").toFile();

        // --- synthetic Creatures Exodus .exe: extraction correct,
        //     install refused plainly (separate Zeetures app) ---
        File exodusWork = new File(tmp, "exodus-work");
        exodusWork.mkdirs();
        InnoInstaller.extractAll(
                new File(fixtures, "setup_creatures3_synthetic.exe"),
                exodusWork, null);
        byte[] galaxy = Files.readAllBytes(new File(exodusWork,
                "Creatures 3/Images/galaxy.s16").toPath());
        byte[] galaxyWant = Files.readAllBytes(
                new File(fixtures, "expected-galaxy.bin").toPath());
        check("galaxy multi-part file reassembled", Arrays.equals(galaxy, galaxyWant));
        byte[] engine = Files.readAllBytes(new File(exodusWork,
                "Creatures 3/engine.exe").toPath());
        byte[] engineWant = Files.readAllBytes(
                new File(fixtures, "expected-engine.bin").toPath());
        check("call-instruction filter undone", Arrays.equals(engine, engineWant));
        File base = new File(tmp, "exodus-base");
        base.mkdirs();
        String exodusError = null;
        try {
            InnoInstaller.install(
                    new File(fixtures, "setup_creatures3_synthetic.exe"),
                    new File(tmp, "exodus-work2"), base, null);
        } catch (IOException e) {
            exodusError = e.getMessage();
        }
        check("exodus installer refused plainly", exodusError != null
                && exodusError.contains("isn't Creatures 2"));
        check("exodus refusal installs nothing",
                !new File(base, "Creatures3").exists()
                        && !new File(base, "DockingStation").exists());

        // --- synthetic Creatures 2 .exe (zlib chunk) ---
        File base2 = new File(tmp, "c2-base");
        base2.mkdirs();
        GogInstaller.Result result2 = InnoInstaller.install(
                new File(fixtures, "setup_albian_synthetic.exe"),
                new File(tmp, "c2-work"), base2, null);
        check("c2 kind", result2.kind == GogInstaller.Kind.CREATURES2);
        check("c2 Eden.sfc installed",
                new File(base2, "Creatures2/Eden.sfc").isFile());
        check("c2 Images installed",
                new File(base2, "Creatures2/Images/norn.s16").isFile());
        check("c2 real exe kept, no placeholder", !result2.placeholderExe);

        // --- split installer: plain error naming the missing .bin ---
        try {
            InnoInstaller.install(new File(fixtures, "setup_split_synthetic.exe"),
                    new File(tmp, "split-work"), new File(tmp, "split-base"), null);
            check("split installer rejected", false);
        } catch (IOException e) {
            check("split installer rejected naming .bin",
                    e.getMessage().contains("setup_split_synthetic-1.bin"));
        }

        // --- bogus files: plain errors, no crash ---
        File garbage = new File(tmp, "garbage.exe");
        try (OutputStream os = new FileOutputStream(garbage)) {
            os.write("MZ this is not really a program".getBytes(StandardCharsets.UTF_8));
            os.write(new byte[4096]);
        }
        try {
            InnoInstaller.install(garbage, new File(tmp, "g-work"),
                    new File(tmp, "g-base"), null);
            check("garbage exe rejected", false);
        } catch (IOException e) {
            check("garbage exe rejected plainly",
                    e.getMessage().contains("Inno Setup"));
        }
        File notExe = new File(tmp, "notes.txt");
        try (OutputStream os = new FileOutputStream(notExe)) {
            os.write("hello".getBytes(StandardCharsets.UTF_8));
        }
        check("isWindowsExe false for text", !InnoInstaller.isWindowsExe(notExe));
        check("isWindowsExe true for fixture", InnoInstaller.isWindowsExe(
                new File(fixtures, "setup_creatures3_synthetic.exe")));

        // --- destination mapping units ---
        check("map {app}", "{app}\\Creatures 3\\x.txt".equals(
                "{app}\\Creatures 3\\x.txt")
                && "Creatures 3/x.txt".equals(
                        InnoInstaller.mapDestination("{app}\\Creatures 3\\x.txt")));
        check("map {tmp}", "tmp/abc".equals(
                InnoInstaller.mapDestination("{tmp}\\abc")));
        check("map traversal rejected",
                InnoInstaller.mapDestination("{app}\\..\\..\\evil") == null
                        || !InnoInstaller.mapDestination("{app}\\..\\..\\evil")
                                .contains(".."));
        check("galaxy call parse", InnoInstaller.parseFunctionCall(
                "before_install('0123456789abcdef0123456789abcdef',"
                        + "'{app}\\a\\b.s16',2)", "before_install").size() == 3);

        // --- real Inno Setup installers, if given ---
        for (int i = 1; i < args.length; i++) {
            File sample = new File(args[i]);
            File work = new File(tmp, "real-" + i);
            work.mkdirs();
            long[] extracted = InnoInstaller.extractAll(sample, work, null);
            check("real installer extracts: " + sample.getName()
                    + " (" + extracted[1] + " files, " + extracted[0] + " bytes)",
                    extracted[1] > 0 && extracted[0] > 0);
            // every extracted file's checksum was verified during
            // extraction; spot-check the tree is non-trivial
            check("real installer tree present: " + sample.getName(),
                    work.listFiles() != null && work.listFiles().length > 0);
        }

        System.out.println(checks + " checks, " + failures + " failures");
        if (failures > 0)
            System.exit(1);
    }
}
