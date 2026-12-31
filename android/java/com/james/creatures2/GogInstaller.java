package com.james.creatures2;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.Inflater;
import java.util.zip.InflaterInputStream;

/**
 * Unpacks a GOG Linux installer (.sh) without running it.
 *
 * A MojoSetup .sh is a shell script with a zip archive appended; the game
 * files sit inside under data/ (usually data/noarch/game/...). The zip's
 * offsets are relative to where the archive starts, not to the start of
 * the file, so the prepended script has to be accounted for: the End Of
 * Central Directory record is found from the end of the file, and the
 * archive start falls out of its numbers. A plain .zip (no script) works
 * the same way, with an archive start of 0.
 *
 * Pure Java, no Android imports, so it can be tested on the host against a
 * synthetic MojoSetup-style file (tests/GogInstallerTest.java).
 */
public final class GogInstaller {

    public interface Progress {
        void onProgress(long doneBytes, long totalBytes, String currentFile);
    }

    public enum Kind { CREATURES2, EXODUS }

    public static final class Result {
        public final Kind kind;
        /** Data folders to pass with -d, in order (Exodus: Docking Station, then Creatures 3). */
        public final List<File> dataDirs;
        public final int filesInstalled;
        public final boolean placeholderExe; // Creatures2.exe was absent (C2 only)

        Result(Kind kind, List<File> dataDirs, int filesInstalled, boolean placeholderExe) {
            this.kind = kind;
            this.dataDirs = dataDirs;
            this.filesInstalled = filesInstalled;
            this.placeholderExe = placeholderExe;
        }
    }

    private static final class Entry {
        String name;
        int method;
        long compressedSize;
        long uncompressedSize;
        long localHeaderOffset; // absolute, script offset included
    }

    private GogInstaller() {
    }

    /**
     * Extract the installer, find the game data inside it, and install it
     * under destBase: Creatures 2 into destBase/Creatures2, Creatures
     * Exodus into destBase/Creatures3 and destBase/DockingStation.
     * workDir is scratch space for the unpacked archive; it is emptied
     * before and after.
     */
    public static Result install(File installer, File workDir, File destBase, Progress progress)
            throws IOException {
        List<Entry> entries = readCentralDirectory(installer);
        long total = 0;
        List<Entry> wanted = new ArrayList<>();
        for (Entry e : entries) {
            String n = e.name.replace('\\', '/');
            // the game payload only: not the installer's own meta/scripts
            if (n.startsWith("data/") && !n.endsWith("/")) {
                wanted.add(e);
                total += e.uncompressedSize;
            }
        }
        if (wanted.isEmpty()) {
            // not a MojoSetup layout: take everything that is not installer
            // machinery and let the data-root search judge it
            for (Entry e : entries) {
                String n = e.name.replace('\\', '/');
                if (!n.endsWith("/") && !n.startsWith("meta/") && !n.startsWith("scripts/")) {
                    wanted.add(e);
                    total += e.uncompressedSize;
                }
            }
        }
        if (wanted.isEmpty())
            throw new IOException("That file has no game data in it. "
                    + "Pick the GOG Linux installer (.sh) for Creatures: The Albian Years.");

        deleteTree(workDir);
        if (!workDir.mkdirs() && !workDir.isDirectory())
            throw new IOException("Couldn't create the work folder " + workDir);

        long done = 0;
        try {
            try (RandomAccessFile raf = new RandomAccessFile(installer, "r")) {
                byte[] buf = new byte[64 * 1024];
                for (Entry e : wanted) {
                    String rel = e.name.replace('\\', '/');
                    File out = safeChild(workDir, rel);
                    File parent = out.getParentFile();
                    if (parent != null && !parent.mkdirs() && !parent.isDirectory())
                        throw new IOException("Couldn't create folder " + parent);
                    extractEntry(raf, e, out, buf);
                    done += e.uncompressedSize;
                    if (progress != null)
                        progress.onProgress(done, total, rel);
                }
            }
            return installFromExtractedTree(workDir, destBase, progress, done, total);
        } finally {
            // Scratch space is emptied on failure too, not just on
            // success: a half-unpacked tree must not linger.
            deleteTree(workDir);
        }
    }

    /**
     * The shared tail of an installer import: given the unpacked
     * installer tree in workDir, find the game data in it and install
     * it under destBase. Used by the .sh unpacker above and by
     * InnoInstaller for Windows .exe installers. workDir is emptied
     * afterwards either way.
     */
    static Result installFromExtractedTree(File workDir, File destBase, Progress progress,
                                           long done, long total) throws IOException {
        try {
            return installFromExtractedTreeInner(workDir, destBase, progress, done, total);
        } finally {
            // Emptied either way, including a copy that fails
            // halfway: no half-unpacked tree left behind.
            deleteTree(workDir);
        }
    }

    private static Result installFromExtractedTreeInner(File workDir, File destBase,
                                                        Progress progress,
                                                        long done, long total)
            throws IOException {
        File c2Root = findDataRoot(workDir);
        File c3Root = findCatalogueRoot(workDir, "Creatures 3.catalogue");
        File dsRoot = findCatalogueRoot(workDir, "Docking Station.catalogue");
        if (c2Root == null && c3Root == null && dsRoot == null) {
            throw new IOException("No Creatures 2 game data found in that installer. "
                    + "Looked for Eden.sfc beside an Images folder. "
                    + "Is it the Creatures: The Albian Years installer from GOG?");
        }

        if (c2Root == null) {
            // This app is Creatures 2 only; Exodus lives in the
            // separate Zeetures app beside it.
            throw new IOException("That installer isn't Creatures 2. This app needs "
                    + "Creatures: The Albian Years from GOG.");
        }
        int[] count = new int[1];
        List<File> dirs = new ArrayList<>();
        boolean placeholder = false;
        Kind kind;
        if (c2Root != null) {
            kind = Kind.CREATURES2;
            File destDir = new File(destBase, "Creatures2");
            copyTree(c2Root, destDir, count, progress, done, total);
            // The engine tells Creatures 2 from the other games by
            // Creatures2.exe, and reads the word list from it. A Linux
            // package may not carry the Windows program; an empty
            // stand-in lets the game start (the word list then comes
            // from Zeetures's own lists, with a warning in the log).
            if (childIgnoreCase(destDir, "Creatures2.exe") == null) {
                File exe = new File(destDir, "Creatures2.exe");
                try (OutputStream os = new FileOutputStream(exe)) {
                    // empty on purpose
                }
                placeholder = true;
            }
            if (childIgnoreCase(destDir, "Eden.sfc") == null
                    || childIgnoreCase(destDir, "Images") == null)
                throw new IOException("The installed data is incomplete (no Eden.sfc or Images).");
            dirs.add(destDir);
        } else {
            kind = Kind.EXODUS;
            // Docking Station first: it is the game that docks Creatures 3
            if (dsRoot != null) {
                File dest = new File(destBase, "DockingStation");
                copyTree(dsRoot, dest, count, progress, done, total);
                writeMachineCfg(dest);
                dirs.add(dest);
            }
            if (c3Root != null) {
                File dest = new File(destBase, "Creatures3");
                copyTree(c3Root, dest, count, progress, done, total);
                writeMachineCfg(dest);
                dirs.add(dest);
            }
        }
        return new Result(kind, dirs, count[0], placeholder);
    }

    /** A Creatures 3 / Docking Station root: Catalogue/<name> inside it. */
    public static File findCatalogueRoot(File dir, String catalogueName) {
        List<File> dirs = new ArrayList<>();
        collectDirs(dir, 0, dirs);
        File best = null;
        for (File d : dirs) {
            File catalogue = childIgnoreCase(d, "Catalogue");
            if (catalogue == null || !catalogue.isDirectory())
                continue;
            if (childIgnoreCase(catalogue, catalogueName) == null)
                continue;
            if (best == null || depth(d) < depth(best))
                best = d;
        }
        return best;
    }

    /**
     * machine.cfg as shipped points at Windows paths (C:\...). Rewrite the
     * directory keys relative to the game folder itself, which is the
     * layout the installer just laid down.
     *
     * Keys and values MUST be quoted: the engine's CFG parser
     * (src/fileformats/cfgFile.cpp) reads one bareword as the key and the
     * next as the value, so an unquoted line like
     *     Main Directory .
     * parses as key "Main", value "Directory", then dies on the "." with
     * "error parsing CFG file, expected newline after string but got: ."
     * (James's phone, android2, 2026-12-26). The shipped format quotes
     * anything containing a space: "Main Directory" "."
     */
    static void writeMachineCfg(File gameDir) throws IOException {
        String[][] keys = {
                {"Main Directory", "."},
                {"Backgrounds Directory", "Backgrounds"},
                {"Body Data Directory", "Body Data"},
                {"Bootstrap Directory", "Bootstrap"},
                {"Catalogue Directory", "Catalogue"},
                {"Creature Galleries Directory", "Creature Galleries"},
                {"Exported Creatures Directory", "My Creatures"},
                {"Genetics Directory", "Genetics"},
                {"Images Directory", "Images"},
                {"Journal Directory", "Journal"},
                {"Overlay Data Directory", "Overlay Data"},
                {"Resource Files Directory", "My Agents"},
                {"Sounds Directory", "Sounds"},
                {"Users Directory", "Users"},
                {"Worlds Directory", "My Worlds"},
        };
        File cfg = childIgnoreCase(gameDir, "machine.cfg");
        if (cfg == null)
            cfg = new File(gameDir, "machine.cfg");
        try (OutputStream os = new BufferedOutputStream(new FileOutputStream(cfg))) {
            for (String[] kv : keys)
                os.write(("\"" + kv[0] + "\" \"" + kv[1] + "\"\n").getBytes("UTF-8"));
        }
    }

    /**
     * Repair a machine.cfg already on the phone, in place, so an install
     * made by android1/android2 (which wrote the keys unquoted — see
     * writeMachineCfg) starts working without re-importing the game.
     * Also fixes a hand-copied Exodus folder whose machine.cfg still
     * points at Windows paths. A cfg that already parses and points
     * somewhere relative is left untouched. Returns true if rewritten.
     */
    public static boolean repairMachineCfg(File gameDir) throws IOException {
        if (gameDir == null || !gameDir.isDirectory())
            return false;
        File cfg = childIgnoreCase(gameDir, "machine.cfg");
        if (cfg == null) {
            writeMachineCfg(gameDir);
            return true;
        }
        String content;
        try (InputStream in = new BufferedInputStream(new FileInputStream(cfg))) {
            byte[] buf = new byte[(int) Math.min(cfg.length(), 1024 * 1024)];
            int n = 0;
            int r;
            while (n < buf.length && (r = in.read(buf, n, buf.length - n)) > 0)
                n += r;
            content = new String(buf, 0, n, "UTF-8");
        }
        if (!machineCfgNeedsRepair(content))
            return false;
        writeMachineCfg(gameDir);
        return true;
    }

    static boolean machineCfgNeedsRepair(String content) {
        // the android1/android2 shape: a known multi-word key, unquoted
        String[] knownKeys = {
                "Main Directory", "Backgrounds Directory", "Body Data Directory",
                "Bootstrap Directory", "Catalogue Directory",
                "Creature Galleries Directory", "Exported Creatures Directory",
                "Genetics Directory", "Images Directory", "Journal Directory",
                "Overlay Data Directory", "Resource Files Directory",
                "Sounds Directory", "Users Directory", "Worlds Directory",
        };
        for (String line : content.split("\n")) {
            String trimmed = line.trim();
            for (String key : knownKeys)
                if (trimmed.startsWith(key + " ") || trimmed.startsWith(key + "\t"))
                    return true;
            // a shipped/hand-copied cfg still pointing at a Windows path
            if (trimmed.matches(".*\"[A-Za-z]:[\\\\/].*")
                    || trimmed.matches(".*\\s[A-Za-z]:[\\\\/].*"))
                return true;
        }
        // no Main Directory at all: the engine refuses to start
        return !content.contains("\"Main Directory\"")
                && !content.contains("Main Directory");
    }

    /**
     * The folder holding Eden.sfc and Images, shallowest first.
     * Scoring is relative to {@code dir} (the work folder): the
     * work folder's own path -- /sdcard/Creatures2/.install-tmp
     * on the phone -- contains "creatures2", so scoring the
     * absolute path gave every candidate the name bonus and the
     * bonus meant nothing.
     */
    public static File findDataRoot(File dir) {
        List<File> dirs = new ArrayList<>();
        collectDirs(dir, 0, dirs);
        String base = dir.getAbsolutePath();
        File best = null;
        int bestScore = Integer.MAX_VALUE;
        for (File d : dirs) {
            if (childIgnoreCase(d, "Eden.sfc") == null)
                continue;
            File images = childIgnoreCase(d, "Images");
            if (images == null || !images.isDirectory())
                continue;
            String rel = d.getAbsolutePath().substring(base.length())
                    .replace('\\', '/').toLowerCase();
            int score = 0;
            for (int i = 0; i < rel.length(); i++)
                if (rel.charAt(i) == '/')
                    score++;
            if (rel.contains("creatures 2") || rel.contains("creatures2"))
                score -= 100;
            if (score < bestScore) {
                bestScore = score;
                best = d;
            }
        }
        return best;
    }

    public static File childIgnoreCase(File dir, String name) {
        File direct = new File(dir, name);
        if (direct.exists())
            return direct;
        File[] kids = dir.listFiles();
        if (kids == null)
            return null;
        for (File k : kids)
            if (k.getName().equalsIgnoreCase(name))
                return k;
        return null;
    }

    // ---- zip reading, with the prepended-script offset ----

    static List<Entry> readCentralDirectory(File file) throws IOException {
        long len = file.length();
        if (len < 22)
            throw new IOException("That file is too small to be a GOG installer.");
        try (RandomAccessFile raf = new RandomAccessFile(file, "r")) {
            int tail = (int) Math.min(len, 22 + 65536);
            byte[] buf = new byte[tail];
            raf.seek(len - tail);
            raf.readFully(buf);
            int eocd = -1;
            for (int i = tail - 22; i >= 0; i--) {
                if (u32(buf, i) == 0x06054b50L) {
                    int comment = u16(buf, i + 20);
                    if (i + 22 + comment == tail) {
                        eocd = i;
                        break;
                    }
                }
            }
            if (eocd < 0)
                throw new IOException("No zip archive found in that file. "
                        + "The GOG Linux installer (.sh) is the one to pick; "
                        + "it is never run, only unpacked.");
            long cdSize = u32(buf, eocd + 12);
            long cdOffset = u32(buf, eocd + 16);
            long eocdPos = len - tail + eocd;
            // where the archive really starts (the script before it)
            long zipStart = eocdPos - cdSize - cdOffset;
            if (zipStart < 0)
                throw new IOException("That installer's archive is damaged (bad offsets).");

            List<Entry> entries = new ArrayList<>();
            long pos = zipStart + cdOffset;
            long end = pos + cdSize;
            byte[] hdr = new byte[46];
            while (pos + 46 <= end) {
                raf.seek(pos);
                raf.readFully(hdr);
                if (u32(hdr, 0) != 0x02014b50L)
                    throw new IOException("That installer's archive is damaged (bad directory).");
                Entry e = new Entry();
                e.method = u16(hdr, 10);
                e.compressedSize = u32(hdr, 20);
                e.uncompressedSize = u32(hdr, 24);
                int nameLen = u16(hdr, 28);
                int extraLen = u16(hdr, 30);
                int commentLen = u16(hdr, 32);
                e.localHeaderOffset = zipStart + u32(hdr, 42);
                byte[] name = new byte[nameLen];
                raf.readFully(name);
                e.name = new String(name, "UTF-8");
                entries.add(e);
                pos += 46 + nameLen + extraLen + commentLen;
            }
            if (entries.isEmpty())
                throw new IOException("That installer's archive is empty.");
            return entries;
        }
    }

    private static void extractEntry(RandomAccessFile raf, Entry e, File out, byte[] buf)
            throws IOException {
        raf.seek(e.localHeaderOffset);
        byte[] hdr = new byte[30];
        raf.readFully(hdr);
        if (u32(hdr, 0) != 0x04034b50L)
            throw new IOException("That installer's archive is damaged (bad entry " + e.name + ").");
        int nameLen = u16(hdr, 26);
        int extraLen = u16(hdr, 28);
        raf.seek(e.localHeaderOffset + 30 + nameLen + extraLen);

        InputStream raw = new BoundedInputStream(raf, e.compressedSize);
        InputStream in;
        if (e.method == 0) {
            in = raw;
        } else if (e.method == 8) {
            in = new InflaterInputStream(raw, new Inflater(true));
        } else {
            throw new IOException("Unsupported compression in the installer (method "
                    + e.method + " for " + e.name + ").");
        }
        long written = 0;
        try (BufferedInputStream bin = new BufferedInputStream(in);
             BufferedOutputStream bout = new BufferedOutputStream(new FileOutputStream(out))) {
            int n;
            while ((n = bin.read(buf)) > 0) {
                // Cap during the loop, at the declared size --
                // including a declared zero: an entry that
                // inflates past its header must be stopped as
                // it grows, not measured after it has filled
                // the disk.
                if (n > e.uncompressedSize - written)
                    throw new IOException("Unpacking " + e.name
                            + " gave more than the " + e.uncompressedSize
                            + " bytes its header declares. "
                            + "The installer may be damaged.");
                bout.write(buf, 0, n);
                written += n;
            }
        }
        if (written != e.uncompressedSize)
            throw new IOException("Unpacking " + e.name + " gave " + written
                    + " bytes, expected " + e.uncompressedSize + ". The installer may be damaged.");
    }

    /** Reads at most {@code limit} bytes from the file's current position. */
    private static final class BoundedInputStream extends InputStream {
        private final RandomAccessFile raf;
        private long remaining;

        BoundedInputStream(RandomAccessFile raf, long limit) {
            this.raf = raf;
            this.remaining = limit;
        }

        @Override
        public int read() throws IOException {
            if (remaining <= 0)
                return -1;
            int b = raf.read();
            if (b >= 0)
                remaining--;
            return b;
        }

        @Override
        public int read(byte[] b, int off, int len) throws IOException {
            if (remaining <= 0)
                return -1;
            int n = raf.read(b, off, (int) Math.min(len, remaining));
            if (n > 0)
                remaining -= n;
            return n;
        }
    }

    // ---- file helpers ----

    static File safeChild(File dir, String rel) throws IOException {
        File out = new File(dir, rel);
        String base = dir.getCanonicalPath();
        String path = out.getCanonicalPath();
        if (!path.equals(base) && !path.startsWith(base + File.separator))
            throw new IOException("The installer contains a path outside its folder: " + rel);
        return out;
    }

    private static void collectDirs(File dir, int depth, List<File> out) {
        if (depth > 8 || !dir.isDirectory())
            return;
        out.add(dir);
        File[] kids = dir.listFiles();
        if (kids == null)
            return;
        for (File k : kids)
            if (k.isDirectory())
                collectDirs(k, depth + 1, out);
    }

    private static int depth(File f) {
        int d = 0;
        for (File p = f; p.getParentFile() != null; p = p.getParentFile())
            d++;
        return d;
    }

    private static void copyTree(File src, File dest, int[] count,
                                 Progress progress, long done, long total) throws IOException {
        if (!dest.mkdirs() && !dest.isDirectory())
            throw new IOException("Couldn't create folder " + dest);
        File[] kids = src.listFiles();
        if (kids == null)
            return;
        byte[] buf = new byte[64 * 1024];
        for (File k : kids) {
            File out = new File(dest, k.getName());
            if (k.isDirectory()) {
                copyTree(k, out, count, progress, done, total);
            } else {
                try (InputStream in = new BufferedInputStream(new FileInputStream(k));
                     OutputStream os = new BufferedOutputStream(new FileOutputStream(out))) {
                    int n;
                    while ((n = in.read(buf)) > 0)
                        os.write(buf, 0, n);
                }
                count[0]++;
                if (progress != null)
                    progress.onProgress(done, total, "Installing " + k.getName());
            }
        }
    }

    public static void deleteTree(File f) {
        if (f == null || !f.exists())
            return;
        File[] kids = f.listFiles();
        if (kids != null)
            for (File k : kids)
                deleteTree(k);
        f.delete();
    }

    private static int u16(byte[] b, int off) {
        return (b[off] & 0xff) | ((b[off + 1] & 0xff) << 8);
    }

    private static long u32(byte[] b, int off) {
        return (b[off] & 0xffL) | ((b[off + 1] & 0xffL) << 8)
                | ((b[off + 2] & 0xffL) << 16) | ((b[off + 3] & 0xffL) << 24);
    }
}
