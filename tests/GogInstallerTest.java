import com.james.creatures2.GogInstaller;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/**
 * Host test for the GOG .sh unpacker: builds synthetic MojoSetup-style
 * installers (shell script header + appended zip with data/noarch/game/...)
 * for both layouts and proves extraction + data discovery + install.
 * Run: javac -d /tmp/zeetest android/java/com.james.creatures2/GogInstaller.java
 *      tests/GogInstallerTest.java && java -cp /tmp/zeetest GogInstallerTest
 */
public class GogInstallerTest {

    static int failures = 0;

    static void check(String what, boolean ok) {
        System.out.println((ok ? "PASS " : "FAIL ") + what);
        if (!ok)
            failures++;
    }

    /**
     * Faithful port of the engine's CFG grammar
     * (zeetures-src/src/fileformats/cfgFile.cpp: cfglex + readcfgfile),
     * so the cfg our importer writes is judged by the same rules the
     * game applies on the phone. Regression for 2026-12-26: android2
     * wrote `Main Directory .` unquoted and the game died with
     * "error parsing CFG file, expected newline after string but got: ."
     */
    static Map<String, String> parseCfg(String data) {
        // token types: S=string B=bareword N=newline W=whitespace E=eoi X=error
        List<String[]> tokens = new ArrayList<>();
        int i = 0;
        while (true) {
            if (i >= data.length()) {
                tokens.add(new String[] {"E", ""});
                break;
            }
            char c = data.charAt(i);
            if ((c == '\r' && i + 1 < data.length() && data.charAt(i + 1) == '\n') || c == '\n') {
                int start = i;
                if (c == '\r')
                    i++;
                i++;
                tokens.add(new String[] {"N", data.substring(start, i)});
            } else if (c == ' ' || c == '\t' || c == '\r') {
                int start = i;
                while (i < data.length() && " \t\r".indexOf(data.charAt(i)) >= 0)
                    i++;
                tokens.add(new String[] {"W", data.substring(start, i)});
            } else if (c == '"') {
                int start = i++;
                boolean closed = false;
                while (i < data.length()) {
                    char d = data.charAt(i);
                    if (d == '\\') {
                        i += 2;
                    } else if (d == '"') {
                        i++;
                        closed = true;
                        break;
                    } else if (d == '\r' || d == '\n') {
                        break;
                    } else {
                        i++;
                    }
                }
                tokens.add(new String[] {closed ? "S" : "X", data.substring(start, Math.min(i, data.length()))});
            } else {
                int start = i;
                while (i < data.length() && " \t\r\n\"".indexOf(data.charAt(i)) < 0)
                    i++;
                tokens.add(new String[] {"B", data.substring(start, i)});
            }
        }
        java.util.function.Function<String[], String> value = t -> {
            if (t[0].equals("B"))
                return t[1];
            String raw = t[1];
            StringBuilder sb = new StringBuilder();
            for (int k = 1; k < raw.length() - 1; k++) {
                if (raw.charAt(k) == '\\') {
                    char e = raw.charAt(++k);
                    sb.append(e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : e);
                } else {
                    sb.append(raw.charAt(k));
                }
            }
            return sb.toString();
        };
        Map<String, String> result = new LinkedHashMap<>();
        int p = 0;
        while (true) {
            while (tokens.get(p)[0].equals("W") || tokens.get(p)[0].equals("N"))
                p++;
            if (tokens.get(p)[0].equals("E"))
                break;
            String key;
            if (tokens.get(p)[0].equals("B") || tokens.get(p)[0].equals("S"))
                key = value.apply(tokens.get(p));
            else
                throw new RuntimeException("error parsing CFG file, expected key but got: " + tokens.get(p)[1]);
            p++;
            if (!tokens.get(p)[0].equals("W"))
                throw new RuntimeException("error parsing CFG file, expected whitespace after string but got: " + tokens.get(p)[1]);
            p++;
            StringBuilder val = new StringBuilder();
            boolean gotOne = false;
            while (true) {
                if (tokens.get(p)[0].equals("S")) {
                    val.append(value.apply(tokens.get(p)));
                    p++;
                    break;
                } else if (tokens.get(p)[0].equals("B")) {
                    val.append(value.apply(tokens.get(p)));
                } else {
                    if (!gotOne)
                        throw new RuntimeException("error parsing CFG file, expected value but got: " + tokens.get(p)[1]);
                    break;
                }
                gotOne = true;
                p++;
            }
            if (tokens.get(p)[0].equals("W"))
                p++;
            if (!tokens.get(p)[0].equals("N"))
                throw new RuntimeException("error parsing CFG file, expected newline after string but got: " + tokens.get(p)[1]);
            p++;
            if (result.containsKey(key))
                throw new RuntimeException("error: duplicate key " + key);
            result.put(key, val.toString());
        }
        return result;
    }

    static File makeInstaller(File dir, String name, String[][] entries) throws Exception {
        File f = new File(dir, name);
        try (OutputStream os = new FileOutputStream(f)) {
            // MojoSetup-style script header before the zip archive
            os.write(("#!/bin/sh\n# synthetic GOG installer for testing\n"
                    + "echo this script must never run\nexit 99\n").getBytes(StandardCharsets.UTF_8));
            ZipOutputStream zip = new ZipOutputStream(os);
            for (String[] e : entries) {
                zip.putNextEntry(new ZipEntry(e[0]));
                zip.write(e[1].getBytes(StandardCharsets.UTF_8));
                zip.closeEntry();
            }
            zip.finish();
        }
        return f;
    }

    public static void main(String[] args) throws Exception {
        File tmp = Files.createTempDirectory("zeetures-test").toFile();
        System.out.println("work dir " + tmp);

        // ---- Creatures 2 layout, with Creatures2.exe ----
        String eden = "EDEN-SFC-CONTENT-".repeat(200);
        File c2 = makeInstaller(tmp, "creatures_albian_years.sh", new String[][] {
                {"meta/goggame-123.info", "{}"},
                {"scripts/config.lua", "-- mojosetup"},
                {"data/noarch/game/Creatures The Albian Years/Creatures 2/Eden.sfc", eden},
                {"data/noarch/game/Creatures The Albian Years/Creatures 2/Creatures2.exe", "MZ-fake"},
                {"data/noarch/game/Creatures The Albian Years/Creatures 2/Images/hand.s16", "sprite"},
                {"data/noarch/game/Creatures The Albian Years/Creatures 2/Sounds/boing.wav", "wav"},
                {"data/noarch/game/Creatures The Albian Years/Creatures 1/Creatures.exe", "MZ-c1"},
        });
        File base1 = new File(tmp, "phone1/Zeetures");
        GogInstaller.Result r1 = GogInstaller.install(c2, new File(base1, ".install-tmp"), base1, null);
        check("C2 kind", r1.kind == GogInstaller.Kind.CREATURES2);
        check("C2 one data dir", r1.dataDirs.size() == 1
                && r1.dataDirs.get(0).getName().equals("Creatures2"));
        check("C2 Eden.sfc installed intact",
                eden.equals(Files.readString(new File(base1, "Creatures2/Eden.sfc").toPath())));
        check("C2 Images installed", new File(base1, "Creatures2/Images/hand.s16").exists());
        check("C2 exe present, no placeholder", !r1.placeholderExe
                && Files.readString(new File(base1, "Creatures2/Creatures2.exe").toPath()).equals("MZ-fake"));
        check("C2 installer machinery not installed",
                !new File(base1, "Creatures2/meta").exists() && !new File(tmp, "phone1/Zeetures/.install-tmp").exists());

        // ---- Creatures 2 without the exe: placeholder made ----
        File c2noexe = makeInstaller(tmp, "c2-noexe.sh", new String[][] {
                {"data/noarch/game/Creatures2/Eden.sfc", eden},
                {"data/noarch/game/Creatures2/Images/x.s16", "s"},
        });
        File base2 = new File(tmp, "phone2/Creatures2");
        GogInstaller.Result r2 = GogInstaller.install(c2noexe, new File(base2, ".install-tmp"), base2, null);
        check("C2 no-exe placeholder", r2.placeholderExe
                && new File(base2, "Creatures2/Creatures2.exe").exists());

        // ---- Exodus layout: refused plainly (separate Zeetures app) ----
        File exodus = makeInstaller(tmp, "creatures_exodus.sh", new String[][] {
                {"meta/goggame-456.info", "{}"},
                {"data/noarch/game/Creatures Exodus/Creatures 3/Catalogue/Creatures 3.catalogue", "cat"},
                {"data/noarch/game/Creatures Exodus/Docking Station/Catalogue/Docking Station.catalogue", "cat"},
        });
        File base3 = new File(tmp, "phone3/Creatures2");
        String exodusError = null;
        try {
            GogInstaller.install(exodus, new File(base3, ".install-tmp"), base3, null);
        } catch (java.io.IOException e) {
            exodusError = e.getMessage();
        }
        check("Exodus installer refused plainly", exodusError != null
                && exodusError.contains("isn't Creatures 2"));
        check("Exodus refusal installs nothing",
                !new File(base3, "Creatures3").exists()
                        && !new File(base3, "DockingStation").exists());
        check("Exodus refusal cleans the work folder",
                !new File(base3, ".install-tmp").exists());
        // the cfg we write must parse under the engine's own grammar
        File cfgDir = new File(tmp, "cfg-check");
        cfgDir.mkdirs();
        GogInstaller.repairMachineCfg(cfgDir);
        String cfg = Files.readString(new File(cfgDir, "machine.cfg").toPath());
        Map<String, String> parsed = parseCfg(cfg);
        check("written machine.cfg parses (engine grammar)",
                ".".equals(parsed.get("Main Directory"))
                        && "Body Data".equals(parsed.get("Body Data Directory"))
                        && "My Worlds".equals(parsed.get("Worlds Directory"))
                        && parsed.size() == 15);

        // ---- regression 2026-12-26: android2's unquoted cfg ----
        String brokenCfg = "Main Directory .\nBackgrounds Directory Backgrounds\n"
                + "Body Data Directory Body Data\n";
        String parseError = null;
        try {
            parseCfg(brokenCfg);
        } catch (RuntimeException e) {
            parseError = e.getMessage();
        }
        check("android2 unquoted cfg reproduces phone error",
                "error parsing CFG file, expected newline after string but got: ."
                        .equals(parseError));
        // repair in place: broken cfg on disk -> fixed, no re-import
        File repairDir = new File(tmp, "phone-repair/DockingStation");
        repairDir.mkdirs();
        Files.writeString(new File(repairDir, "machine.cfg").toPath(), brokenCfg);
        check("repairMachineCfg rewrites broken cfg",
                GogInstaller.repairMachineCfg(repairDir));
        Map<String, String> repaired = parseCfg(
                Files.readString(new File(repairDir, "machine.cfg").toPath()));
        check("repaired cfg parses with relative dirs",
                ".".equals(repaired.get("Main Directory"))
                        && "Catalogue".equals(repaired.get("Catalogue Directory")));
        check("repairMachineCfg leaves a good cfg alone",
                !GogInstaller.repairMachineCfg(repairDir));
        // hand-copied folder still pointing at Windows paths
        File winDir = new File(tmp, "phone-repair/Creatures3");
        winDir.mkdirs();
        Files.writeString(new File(winDir, "machine.cfg").toPath(),
                "\"Main Directory\" \"C:\\\\GOG Games\\\\Creatures Exodus\\\\Creatures 3\"\n");
        check("repairMachineCfg fixes Windows-path cfg",
                GogInstaller.repairMachineCfg(winDir)
                        && ".".equals(parseCfg(Files.readString(
                                new File(winDir, "machine.cfg").toPath()))
                                .get("Main Directory")));

        // ---- wrong file: plain text, no archive ----
        File bogus = new File(tmp, "not-an-installer.sh");
        Files.writeString(bogus.toPath(), "#!/bin/sh\necho hello\n");
        boolean threw = false;
        try {
            GogInstaller.install(bogus, new File(tmp, "w"), new File(tmp, "b"), null);
        } catch (Exception e) {
            threw = true;
            System.out.println("  bogus file error: " + e.getMessage());
        }
        check("bogus file rejected plainly", threw);

        // ---- archive with no game data ----
        File empty = makeInstaller(tmp, "empty.sh", new String[][] {
                {"data/noarch/game/readme.txt", "nothing here"},
        });
        threw = false;
        try {
            GogInstaller.install(empty, new File(tmp, "w2"), new File(tmp, "b2"), null);
        } catch (Exception e) {
            threw = true;
            System.out.println("  empty installer error: " + e.getMessage());
        }
        check("no-data installer rejected plainly", threw);
        check("no-data failure cleans the work folder",
                !new File(tmp, "w2").exists());

        // ---- zip cap: an entry inflating past its declared
        // size (including a declared zero) is stopped during
        // extraction, and the work folder is cleaned up ----
        for (int declared : new int[] {0, 10}) {
            File lying = makeInstaller(tmp, "lying-" + declared + ".sh", new String[][] {
                    {"data/noarch/game/Creatures2/Eden.sfc", eden},
                    {"data/noarch/game/Creatures2/Images/x.s16", "s"},
            });
            byte[] bytes = Files.readAllBytes(lying.toPath());
            int central = -1;
            for (int i = 0; i + 28 < bytes.length; i++) {
                if (bytes[i] == 'P' && bytes[i + 1] == 'K'
                        && bytes[i + 2] == 1 && bytes[i + 3] == 2) {
                    central = i;
                    break;
                }
            }
            // central directory uncompressed-size field, little-endian
            bytes[central + 24] = (byte) declared;
            bytes[central + 25] = 0;
            bytes[central + 26] = 0;
            bytes[central + 27] = 0;
            Files.write(lying.toPath(), bytes);
            File lyingBase = new File(tmp, "phone-lying-" + declared + "/Creatures2");
            File lyingWork = new File(lyingBase, ".install-tmp");
            String capError = null;
            try {
                GogInstaller.install(lying, lyingWork, lyingBase, null);
            } catch (java.io.IOException e) {
                capError = e.getMessage();
            }
            check("entry declaring " + declared + " bytes capped during unpack",
                    capError != null && capError.contains("more than the "
                            + declared + " bytes"));
            check("cap failure cleans the work folder", !lyingWork.exists());
            check("cap failure installs nothing",
                    !new File(lyingBase, "Creatures2/Eden.sfc").exists());
        }

        // ---- data-root score is relative to the work folder:
        // the work path itself contains "Creatures2", which must
        // not give every candidate the name bonus ----
        File scoreWork = new File(tmp, "Creatures2/.install-tmp");
        File shallowGeneric = new File(scoreWork, "game");
        File deepNamed = new File(scoreWork, "data/noarch/game/Creatures 2");
        for (File root : new File[] {shallowGeneric, deepNamed}) {
            new File(root, "Images").mkdirs();
            Files.writeString(new File(root, "Eden.sfc").toPath(), eden);
        }
        File chosen = GogInstaller.findDataRoot(scoreWork);
        check("data root name bonus scored relative to work folder",
                chosen != null && chosen.getAbsolutePath()
                        .equals(deepNamed.getAbsolutePath()));

        System.out.println(failures == 0 ? "ALL PASS" : failures + " FAILURES");
        System.exit(failures == 0 ? 0 : 1);
    }
}
