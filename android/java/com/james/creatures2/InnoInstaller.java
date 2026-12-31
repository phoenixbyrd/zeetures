package com.james.creatures2;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.zip.CRC32;
import java.util.zip.Inflater;
import java.util.zip.InflaterInputStream;

/**
 * Unpacks a Windows Inno Setup installer (.exe) without running it —
 * the format GOG's Windows offline installers use, Creatures Exodus
 * included.
 *
 * Written from the Inno Setup format as documented and implemented by
 * innoextract (https://constexpr.org/innoextract/, Copyright (C)
 * 2011-2019 Daniel Scharrer, zlib-style licence; this is an
 * independent Java implementation of the same format, with thanks for
 * the reference). Supported: Inno Setup data versions 5.0.0 to 6.3.0
 * (ANSI and Unicode), stored/zlib/LZMA1/LZMA2 chunk compression,
 * solid chunks, the call-instruction exe filter, and GOG Galaxy
 * multi-part files (MD5-named parts in tmp, each zlib-deflated,
 * reassembled here). Not supported, with a plain error instead:
 * password-encrypted installers, bzip2 compression, and split
 * installers whose data lives in separate .bin files.
 *
 * The extracted tree is handed to GogInstaller's shared detection /
 * install tail, so Creatures 2 and Creatures Exodus layouts are
 * recognised exactly as with the .sh importer.
 *
 * Pure Java, no Android imports, so it can be tested on the host
 * against real Inno Setup installers (tests/InnoInstallerTest.java).
 */
public final class InnoInstaller {

    private InnoInstaller() {
    }

    /** True if the file looks like a Windows program (MZ header). */
    public static boolean isWindowsExe(File f) {
        try (RandomAccessFile raf = new RandomAccessFile(f, "r")) {
            return raf.length() >= 2 && raf.read() == 'M' && raf.read() == 'Z';
        } catch (IOException e) {
            return false;
        }
    }

    /**
     * Extract the installer, find the game data inside it, and install
     * it under destBase, exactly like GogInstaller.install does for
     * .sh installers. workDir is scratch space; it is emptied before
     * and after.
     */
    public static GogInstaller.Result install(File installer, File workDir, File destBase,
                                              GogInstaller.Progress progress) throws IOException {
        GogInstaller.deleteTree(workDir);
        if (!workDir.mkdirs() && !workDir.isDirectory())
            throw new IOException("Couldn't create the work folder " + workDir);
        try {
            long[] totals = extractAll(installer, workDir, progress);
            return GogInstaller.installFromExtractedTree(workDir, destBase, progress,
                    totals[0], totals[0]);
        } catch (IOException | RuntimeException e) {
            // Scratch space emptied on failure too (the shared
            // tail already cleans up after itself; an extract
            // failure before the tail must not leave a tree).
            GogInstaller.deleteTree(workDir);
            throw e;
        }
    }

    /**
     * Extract every file in the installer into workDir ({app} paths
     * land at the top, {tmp} under tmp/). Returns {bytesExtracted,
     * filesExtracted}. Exposed for the host tests.
     */
    static long[] extractAll(File installer, File workDir, GogInstaller.Progress progress)
            throws IOException {
        Parsed parsed = parse(installer);
        List<Job> jobs = buildJobs(parsed);
        if (jobs.isEmpty())
            throw new IOException("That installer contains no files to unpack. "
                    + "Is it the GOG Windows installer (.exe) for "
                    + "Creatures: The Albian Years?");

        long total = 0;
        for (Job j : jobs)
            total += j.totalSize;

        ChunkCache cache = new ChunkCache(installer, parsed, workDir);
        long done = 0;
        int files = 0;
        try {
            for (Job job : jobs) {
                File out = GogInstaller.safeChild(workDir, job.dest);
                File parent = out.getParentFile();
                if (parent != null && !parent.mkdirs() && !parent.isDirectory())
                    throw new IOException("Couldn't create folder " + parent);
                MessageDigest digest = newDigest(job.digestAlgorithm);
                try (OutputStream os = new BufferedOutputStream(new FileOutputStream(out))) {
                    for (Part part : job.parts) {
                        File chunkFile = cache.chunkFile(part.data);
                        writePart(chunkFile, part, parsed.version, os, digest);
                    }
                }
                if (job.expectedDigest != null && digest != null
                        && !MessageDigest.isEqual(digest.digest(), job.expectedDigest))
                    throw new IOException("Unpacking " + job.dest
                            + " gave the wrong checksum. The installer may be damaged.");
                files++;
                done += job.totalSize;
                if (progress != null)
                    progress.onProgress(done, total, job.dest);
            }
        } finally {
            cache.close();
        }
        return new long[] { done, files };
    }

    // ---- parsed structures ----

    private static final class Header {
        String appPublisher = "", appPublisherUrl = "", appSupportUrl = "", appUpdatesUrl = "";
        String baseFilename = "";
        int languageCount, messageCount, permissionCount, typeCount, componentCount, taskCount;
        int directoryCount, fileCount, dataEntryCount, iconCount, iniCount, registryCount;
        int deleteCount, uninstallDeleteCount, runCount, uninstallRunCount;
        int slicesPerDisk = 1;
        int compression; // 0 stored, 1 zlib, 2 bzip2, 3 lzma1, 4 lzma2
        boolean encryptionUsed, password;
    }

    private static final class FileEntry {
        String destination = "";
        String components = "", tasks = "", languages = "", check = "";
        String afterInstall = "", beforeInstall = "";
        long location = -1;
        boolean dontCopy;
        int type;
    }

    private static final class DataEntry {
        long firstSlice, lastSlice, chunkOffset;
        long fileOffset, fileSize, chunkSize;
        byte[] checksum;
        String checksumAlgorithm;
        boolean chunkEncrypted, chunkCompressed, callInstructionOptimized;
        String chunkKey() {
            return firstSlice + ":" + chunkOffset + ":" + chunkSize + ":"
                    + chunkCompressed + ":" + chunkEncrypted;
        }
    }

    private static final class Parsed {
        int version; // packed a<<24|b<<16|c<<8|d
        boolean unicode;
        long dataOffset;
        Header header;
        List<FileEntry> files;
        List<DataEntry> dataEntries;
        String installerName;
    }

    private static final class Part {
        DataEntry data;
        boolean zlibFilter; // GOG Galaxy part: segment is zlib-deflated
        long uncompressedSize;
    }

    private static final class Job {
        String dest;
        List<Part> parts = new ArrayList<>();
        long totalSize;
        byte[] expectedDigest;
        String digestAlgorithm;
        int languageRank; // extract language-specific files first, they lose ties
    }

    // ---- top-level parse ----

    private static Parsed parse(File installer) throws IOException {
        try (RandomAccessFile raf = new RandomAccessFile(installer, "r")) {
            long[] offsets = findOffsets(raf, installer);
            long headerOffset = offsets[0];
            long dataOffset = offsets[1];

            byte[] versionField = readAt(raf, headerOffset, 64);
            VersionInfo vi = parseVersionString(versionField);

            // Some data versions were not bumped when the format changed
            // (5.5.0 might be the BlackBox variant, 5.5.7 might really
            // be 5.6.0, ...). Try each candidate; the header blocks'
            // CRCs and exact-end checks tell the right one.
            IOException firstError = null;
            for (int candidate : vi.candidates) {
                try {
                    Parsed p = parseHeaders(raf, headerOffset + 64, candidate, vi.unicode);
                    p.dataOffset = dataOffset;
                    p.installerName = installer.getName();
                    return p;
                } catch (IOException e) {
                    if (firstError == null)
                        firstError = e;
                }
            }
            throw firstError;
        }
    }

    private static final class VersionInfo {
        boolean unicode;
        List<Integer> candidates = new ArrayList<>();
    }

    private static int ver(int a, int b, int c) {
        return (a << 24) | (b << 16) | (c << 8);
    }

    private static int ver(int a, int b, int c, int d) {
        return (a << 24) | (b << 16) | (c << 8) | d;
    }

    private static String versionName(int v) {
        String s = (v >>> 24) + "." + ((v >>> 16) & 0xFF) + "." + ((v >>> 8) & 0xFF);
        if ((v & 0xFF) != 0)
            s += "." + (v & 0xFF);
        return s;
    }

    private static VersionInfo parseVersionString(byte[] field) throws IOException {
        int end = 0;
        while (end < field.length && field[end] != 0)
            end++;
        String s = new String(field, 0, end, "ISO-8859-1");
        if (!s.contains("Inno Setup"))
            throw new IOException("That file doesn't look like an Inno Setup installer. "
                    + "Pick the GOG Windows installer (.exe) for Creatures: "
                    + "The Albian Years, or the Linux installer (.sh).");
        if (s.contains("ISX") || s.contains("Extensions"))
            throw new IOException("That installer was made with an Inno Setup variant "
                    + "this app can't unpack (" + s.trim() + ").");

        // "Inno Setup Setup Data (5.5.0) (u)" and friends
        int a = -1, b = -1, c = -1;
        for (int i = s.indexOf('('); i >= 0; i = s.indexOf('(', i + 1)) {
            String inside = s.substring(i + 1);
            int close = inside.indexOf(')');
            if (close < 0)
                continue;
            String[] parts = inside.substring(0, close).split("\\.");
            if (parts.length < 3)
                continue;
            try {
                int pa = Integer.parseInt(parts[0].trim());
                int pb = Integer.parseInt(parts[1].trim());
                String pc = parts[2].trim();
                if (pc.endsWith("a"))
                    pc = pc.substring(0, pc.length() - 1);
                int pcc = Integer.parseInt(pc);
                if (pa > a || (pa == a && (pb > b || (pb == b && pcc > c)))) {
                    a = pa; b = pb; c = pcc;
                }
            } catch (NumberFormatException ignored) {
            }
        }
        if (a < 0)
            throw new IOException("Couldn't read the Inno Setup version in that installer ("
                    + s.trim() + ").");

        VersionInfo vi = new VersionInfo();
        vi.unicode = s.contains("(u)") || s.contains("(U)") || ver(a, b, c) >= ver(6, 3, 0);
        int v = ver(a, b, c);
        if (v == ver(5, 5, 8))
            v = ver(5, 5, 7); // unofficial build, 5.5.7 data format
        if (v < ver(5, 0, 0) || v > ver(6, 3, 0))
            throw new IOException("That installer uses Inno Setup " + versionName(v)
                    + ", which this app can't unpack (it handles 5.0.0 to 6.3.0, "
                    + "which covers GOG's installers).");
        vi.candidates.add(v);
        if (v == ver(5, 3, 10))
            vi.candidates.add(ver(5, 3, 10, 1));
        else if (v == ver(5, 4, 2))
            vi.candidates.add(ver(5, 4, 2, 1));
        else if (v == ver(5, 5, 0))
            vi.candidates.add(ver(5, 5, 0, 1));
        else if (v == ver(5, 5, 7)) {
            vi.candidates.add(ver(5, 5, 7, 1));
            vi.candidates.add(ver(5, 6, 0));
        }
        return vi;
    }

    // ---- loader offset table ----

    private static final byte[][] LOADER_MAGICS = {
            { 'r', 'D', 'l', 'P', 't', 'S', '0', '2', (byte) 0x87, 'e', 'V', 'x' },
            { 'r', 'D', 'l', 'P', 't', 'S', '0', '4', (byte) 0x87, 'e', 'V', 'x' },
            { 'r', 'D', 'l', 'P', 't', 'S', '0', '5', (byte) 0x87, 'e', 'V', 'x' },
            { 'r', 'D', 'l', 'P', 't', 'S', '0', '6', (byte) 0x87, 'e', 'V', 'x' },
            { 'r', 'D', 'l', 'P', 't', 'S', '0', '7', (byte) 0x87, 'e', 'V', 'x' },
            { 'r', 'D', 'l', 'P', 't', 'S', (byte) 0xCD, (byte) 0xE6, (byte) 0xD7, '{', 0x0B, '*' },
            { 'n', 'S', '5', 'W', '7', 'd', 'T', (byte) 0x83, (byte) 0xAA, 0x1B, 0x0F, 'j' },
    };
    private static final int[] LOADER_VERSIONS = {
            ver(1, 2, 10), ver(4, 0, 0), ver(4, 0, 3), ver(4, 0, 10),
            ver(4, 1, 6), ver(5, 1, 5), ver(5, 1, 5),
    };

    /** Returns {headerOffset, dataOffset}. */
    private static long[] findOffsets(RandomAccessFile raf, File installer) throws IOException {
        long len = raf.length();
        if (len < 64)
            throw new IOException("That file is too small to be a GOG installer.");
        byte[] head = readAt(raf, 0, 64);
        if (head[0] != 'M' || head[1] != 'Z') {
            String s = new String(head, 0, 32, "ISO-8859-1");
            if (s.startsWith("Inno Setup Setup Data"))
                throw new IOException("That looks like a setup-0.bin data part, not the "
                        + "installer itself. Pick the setup_....exe file instead.");
            throw new IOException("That file doesn't look like a Windows installer (.exe). "
                    + "Pick the GOG Windows installer for Creatures: "
                    + "The Albian Years, or the Linux installer (.sh).");
        }

        // Pre-5.1.5: "Inno" magic at 0x30 pointing at the offset table.
        if (len > 0x3C && head[0x30] == 'I' && head[0x31] == 'n'
                && head[0x32] == 'n' && head[0x33] == 'o') {
            long tableOffset = u32(head, 0x34);
            long notTableOffset = u32(head, 0x38);
            if (tableOffset == (~notTableOffset & 0xFFFFFFFFL))
                return readOffsetTable(raf, tableOffset);
        }

        // 5.1.5+: offset table in PE resource type 10 (RCDATA), name 11111.
        long resourceOffset = findPeResource(raf, 10, 11111);
        if (resourceOffset > 0)
            return readOffsetTable(raf, resourceOffset);

        throw new IOException("That .exe doesn't look like an Inno Setup installer, "
                + "so it can't be unpacked here. GOG's Windows installer for "
                + "Creatures: The Albian Years is an Inno Setup package.");
    }

    private static long[] readOffsetTable(RandomAccessFile raf, long pos) throws IOException {
        byte[] magic = readAt(raf, pos, 12);
        int loaderVersion = 0;
        for (int i = 0; i < LOADER_MAGICS.length; i++) {
            boolean match = true;
            for (int j = 0; j < 12; j++)
                if (magic[j] != LOADER_MAGICS[i][j])
                    match = false;
            if (match) {
                loaderVersion = LOADER_VERSIONS[i];
                break;
            }
        }
        if (loaderVersion == 0)
            throw new IOException("That installer has an unrecognised Inno Setup loader. "
                    + "It may be a newer Inno Setup than this app can unpack.");

        // fields after the magic, all little-endian u32, CRC-32 covered
        int fields = 8;
        byte[] raw = readAt(raf, pos + 12, fields * 4);
        int i = 0;
        if (loaderVersion >= ver(5, 1, 5))
            i++; // revision, expected 1
        i++; // ignored
        i++; // exe_offset
        if (loaderVersion < ver(4, 1, 6))
            i++; // exe_compressed_size
        i++; // exe_uncompressed_size
        i++; // exe checksum
        if (loaderVersion < ver(4, 0, 0))
            i++; // message_offset (not CRC covered, not in our range)
        long headerOffset = u32(raw, i * 4);
        long dataOffset = u32(raw, (i + 1) * 4);
        if (headerOffset <= 0 || headerOffset + 64 > raf.length())
            throw new IOException("That installer's header offset is damaged.");
        return new long[] { headerOffset, dataOffset };
    }

    /** Minimal PE resource walk: type/name/first language. -1 if absent. */
    private static long findPeResource(RandomAccessFile raf, int type, int name)
            throws IOException {
        long len = raf.length();
        if (len < 0x40)
            return -1;
        long peOffset = u32(readAt(raf, 0x3C, 4), 0);
        if (peOffset <= 0 || peOffset + 24 > len)
            return -1;
        byte[] coff = readAt(raf, peOffset, 24);
        if (coff[0] != 'P' || coff[1] != 'E' || coff[2] != 0 || coff[3] != 0)
            return -1;
        int nSections = u16(coff, 6);
        int optionalSize = u16(coff, 20);
        long optionalOffset = peOffset + 24;
        if (optionalOffset + optionalSize > len || optionalSize < 96)
            return -1;
        byte[] optional = readAt(raf, optionalOffset, optionalSize);
        int magic = u16(optional, 0);
        int directoriesOffset = magic == 0x20B ? 112 : 96; // PE32+ / PE32
        if (directoriesOffset + 3 * 8 > optionalSize)
            return -1;
        long resourceRva = u32(optional, directoriesOffset + 2 * 8);
        long resourceSize = u32(optional, directoriesOffset + 2 * 8 + 4);
        if (resourceRva == 0 || resourceSize == 0)
            return -1;

        long sectionOffset = optionalOffset + optionalSize;
        long[][] sections = new long[nSections][3]; // vsize, vaddr, rawaddr
        for (int i = 0; i < nSections; i++) {
            byte[] s = readAt(raf, sectionOffset + i * 40L, 40);
            sections[i][0] = u32(s, 8);
            sections[i][1] = u32(s, 12);
            sections[i][2] = u32(s, 20);
        }
        long resourceOffset = rvaToOffset(sections, resourceRva);
        if (resourceOffset <= 0)
            return -1;

        long typeEntry = findResourceEntry(raf, resourceOffset, type);
        if (typeEntry < 0 || (typeEntry & 0x80000000L) == 0)
            return -1;
        long nameEntry = findResourceEntry(raf,
                resourceOffset + (typeEntry & 0x7FFFFFFFL), name);
        if (nameEntry < 0 || (nameEntry & 0x80000000L) == 0)
            return -1;
        long leafEntry = findResourceEntry(raf,
                resourceOffset + (nameEntry & 0x7FFFFFFFL), -1);
        if (leafEntry < 0 || (leafEntry & 0x80000000L) != 0)
            return -1;
        byte[] leaf = readAt(raf, resourceOffset + leafEntry, 8);
        long dataRva = u32(leaf, 0);
        return rvaToOffset(sections, dataRva);
    }

    private static long rvaToOffset(long[][] sections, long rva) {
        for (long[] s : sections)
            if (rva >= s[1] && rva < s[1] + s[0])
                return rva + s[2] - s[1];
        return -1;
    }

    /** Entry offset for id in a resource directory, or first entry if id < 0. */
    private static long findResourceEntry(RandomAccessFile raf, long dirOffset, int id)
            throws IOException {
        byte[] dir = readAt(raf, dirOffset, 16);
        int named = u16(dir, 12);
        int ids = u16(dir, 14);
        int total = named + ids;
        if (total <= 0 || total > 4096)
            return -1;
        byte[] entries = readAt(raf, dirOffset + 16, total * 8);
        if (id < 0)
            return u32(entries, 4);
        for (int i = named; i < total; i++)
            if (u32(entries, i * 8) == id)
                return u32(entries, i * 8 + 4);
        return -1;
    }

    // ---- header blocks ----

    private static Parsed parseHeaders(RandomAccessFile raf, long pos, int version,
                                       boolean unicode) throws IOException {
        BlockResult block1 = readBlock(raf, pos, version);
        Cursor c = new Cursor(block1.data, unicode);
        Parsed p = new Parsed();
        p.version = version;
        p.unicode = unicode;
        p.header = readHeader(c, version, unicode);
        Header h = p.header;

        for (int i = 0; i < h.languageCount; i++)
            readLanguage(c, version, unicode);
        for (int i = 0; i < h.messageCount; i++) {
            c.skipString(); c.skipString(); c.i32();
        }
        for (int i = 0; i < h.permissionCount; i++)
            c.skipString();
        for (int i = 0; i < h.typeCount; i++) {
            c.skipString(); c.skipString(); c.skipString(); c.skipString();
            c.skip(20); // windows version range (2 x 10)
            c.skip(1); // flags
            c.skip(1); // setup type enum
            c.u64();
        }
        for (int i = 0; i < h.componentCount; i++) {
            c.skipString(); c.skipString(); c.skipString(); c.skipString(); c.skipString();
            c.u64(); c.i32(); c.u8();
            c.skip(20); // windows version range
            c.skip(1); // flags
            c.u64();
        }
        for (int i = 0; i < h.taskCount; i++) {
            c.skipString(); c.skipString(); c.skipString(); c.skipString();
            c.skipString(); c.skipString();
            c.i32(); c.u8();
            c.skip(20); // windows version range
            c.skip(1); // flags
        }
        for (int i = 0; i < h.directoryCount; i++) {
            c.skipString();
            skipCondition(c);
            c.u32(); // attributes
            c.skip(20); // windows version range
            c.i16(); // permission
            c.skip(1); // flags
        }
        p.files = new ArrayList<>();
        for (int i = 0; i < h.fileCount; i++)
            p.files.add(readFileEntry(c, version));
        for (int i = 0; i < h.iconCount; i++) {
            c.skipString(); c.skipString(); c.skipString(); c.skipString();
            c.skipString(); c.skipString();
            skipCondition(c);
            if (version >= ver(5, 3, 5))
                c.skipString(); // app user model id
            if (version >= ver(6, 1, 0))
                c.skip(16); // toast activator CLSID
            c.skip(20); // windows version range
            c.i32(); // icon index
            c.i32(); // show command
            c.skip(1); // close on exit enum
            c.u16(); // hotkey
            c.skip(1); // flags
        }
        for (int i = 0; i < h.iniCount; i++) {
            c.skipString(); c.skipString(); c.skipString(); c.skipString();
            skipCondition(c);
            c.skip(20); // windows version range
            c.skip(1); // flags
        }
        for (int i = 0; i < h.registryCount; i++) {
            c.skipString(); c.skipString(); c.skipString();
            skipCondition(c);
            c.skip(20); // windows version range
            c.u32(); // hive
            c.i16(); // permission
            c.skip(1); // type enum
            c.skip(2); // flags
        }
        for (int i = 0; i < h.deleteCount + h.uninstallDeleteCount; i++) {
            c.skipString();
            skipCondition(c);
            c.skip(20); // windows version range
            c.skip(1); // type enum
        }
        for (int i = 0; i < h.runCount + h.uninstallRunCount; i++) {
            c.skipString(); c.skipString(); c.skipString(); c.skipString();
            c.skipString(); // status message
            if (version >= ver(5, 1, 13))
                c.skipString(); // verb
            c.skipString(); // description
            skipCondition(c);
            c.skip(20); // windows version range
            c.i32(); // show command
            c.skip(1); // wait enum
            c.skip(2); // flags
        }

        // wizard images, then decompressor / decrypt plugins
        readWizardImages(c, version);
        readWizardImages(c, version); // small images
        if (h.compression == 2 || (h.compression == 1 && version >= ver(4, 2, 6)))
            c.skipString(); // decompressor dll
        if (h.encryptionUsed && version < ver(6, 4, 0))
            c.skipString(); // decrypt dll
        c.requireEnd("primary header");

        BlockResult block2 = readBlock(raf, block1.nextPos, version);
        Cursor c2 = new Cursor(block2.data, unicode);
        p.dataEntries = new ArrayList<>();
        for (int i = 0; i < h.dataEntryCount; i++)
            p.dataEntries.add(readDataEntry(c2, version));
        c2.requireEnd("secondary header");
        return p;
    }

    private static void readWizardImages(Cursor c, int version) throws IOException {
        int count = version >= ver(5, 6, 0) ? (int) c.u32() : 1;
        if (count < 0 || count > 64)
            throw new IOException("Bad wizard image count in installer header.");
        for (int i = 0; i < count; i++)
            c.skipString();
    }

    private static void skipCondition(Cursor c) throws IOException {
        // components, tasks, languages, check, after_install, before_install
        for (int i = 0; i < 6; i++)
            c.skipString();
    }

    private static void readLanguage(Cursor c, int version, boolean unicode) throws IOException {
        c.skipString(); // name
        c.skipString(); // language name
        if (version == ver(5, 5, 7, 1))
            c.skipString();
        c.skipString(); c.skipString(); c.skipString(); c.skipString(); // fonts
        c.skipString(); // data
        c.skipString(); c.skipString(); c.skipString(); // license, info before/after
        c.u32(); // language id
        if (!unicode || version < ver(5, 3, 0))
            c.u32(); // codepage
        c.u32(); // dialog font size
        c.u32(); c.u32(); c.u32(); // title, welcome, copyright font sizes
        if (version == ver(5, 5, 7, 1))
            c.u32();
        if (version >= ver(5, 2, 3))
            c.u8(); // right to left
    }

    private static Header readHeader(Cursor c, int v, boolean unicode) throws IOException {
        Header h = new Header();
        c.skipString(); // app name
        c.skipString(); // app versioned name
        c.skipString(); // app id
        c.skipString(); // app copyright
        h.appPublisher = c.string();
        h.appPublisherUrl = c.string();
        if (v >= ver(5, 1, 13))
            c.skipString(); // app support phone
        h.appSupportUrl = c.string();
        h.appUpdatesUrl = c.string();
        c.skipString(); // app version
        c.skipString(); // default dir name
        c.skipString(); // default group name
        h.baseFilename = c.string();
        if (v < ver(5, 2, 5)) {
            c.skipString(); c.skipString(); c.skipString(); // license, info before/after
        }
        c.skipString(); // uninstall files dir
        c.skipString(); // uninstall name
        c.skipString(); // uninstall icon
        c.skipString(); // app mutex
        c.skipString(); // default user name
        c.skipString(); // default user organisation
        c.skipString(); // default serial
        if (v < ver(5, 2, 5))
            c.skipString(); // compiled code
        c.skipString(); // app readme file
        c.skipString(); // app contact
        c.skipString(); // app comments
        c.skipString(); // app modify path
        if (v >= ver(5, 3, 8))
            c.skipString(); // create uninstall registry key
        if (v >= ver(5, 3, 10))
            c.skipString(); // uninstallable
        if (v >= ver(5, 5, 0))
            c.skipString(); // close applications filter
        if (v >= ver(5, 5, 6))
            c.skipString(); // setup mutex
        if (v >= ver(5, 6, 1)) {
            c.skipString(); // changes environment
            c.skipString(); // changes associations
        }
        if (v >= ver(6, 3, 0)) {
            c.skipString(); // architectures allowed expr
            c.skipString(); // architectures installed in 64bit mode expr
        }
        if (v >= ver(5, 2, 5)) {
            c.skipString(); c.skipString(); c.skipString(); // license, info before/after
        }
        if (v >= ver(5, 2, 1) && v < ver(5, 3, 10))
            c.skipString(); // uninstaller signature
        if (v >= ver(5, 2, 5))
            c.skipString(); // compiled code

        if (!unicode)
            c.skip(32); // lead bytes charset

        h.languageCount = count(c, "language");
        h.messageCount = count(c, "message");
        h.permissionCount = count(c, "permission");
        h.typeCount = count(c, "type");
        h.componentCount = count(c, "component");
        h.taskCount = count(c, "task");
        h.directoryCount = count(c, "directory");
        h.fileCount = count(c, "file");
        h.dataEntryCount = count(c, "data entry");
        h.iconCount = count(c, "icon");
        h.iniCount = count(c, "ini");
        h.registryCount = count(c, "registry");
        h.deleteCount = count(c, "delete");
        h.uninstallDeleteCount = count(c, "uninstall delete");
        h.runCount = count(c, "run");
        h.uninstallRunCount = count(c, "uninstall run");

        c.skip(20); // windows version range
        c.u32(); // back color
        c.u32(); // back color 2
        if (v < ver(5, 5, 7))
            c.u32(); // image back color
        if (v < ver(5, 0, 4))
            c.u32(); // small image back color
        if (v >= ver(6, 0, 0)) {
            c.skip(1); // wizard style enum
            c.u32(); c.u32(); // wizard resize percent x/y
        }
        if (v >= ver(5, 5, 7))
            c.skip(1); // image alpha format enum
        c.skip(v >= ver(5, 3, 9) ? 20 : 16); // password hash (SHA1 / MD5)
        c.skip(8); // password salt
        c.u64(); // extra disk space required
        h.slicesPerDisk = (int) c.u32();
        c.skip(1); // uninstall log mode enum
        c.skip(1); // dir exists warning enum
        c.skip(1); // privileges required enum
        if (v >= ver(5, 7, 0))
            c.skip(1); // privileges required override flags
        c.skip(1); // show language dialog enum
        c.skip(1); // language detection enum
        int compression = c.u8();
        int maxCompression = v >= ver(5, 3, 9) ? 4 : 3;
        if (compression > maxCompression)
            throw new IOException("Bad compression method in installer header.");
        h.compression = compression;
        if (v < ver(6, 3, 0) && v >= ver(5, 1, 0)) {
            c.skip(1); // architectures allowed flags
            c.skip(1); // architectures installed in 64bit mode flags
        }
        if (v >= ver(5, 2, 1) && v < ver(5, 3, 10)) {
            c.u32(); // signed uninstaller original size
            c.u32(); // signed uninstaller header checksum
        }
        if (v >= ver(5, 3, 3)) {
            c.skip(1); // disable dir page enum
            c.skip(1); // disable program group page enum
        }
        if (v >= ver(5, 5, 0))
            c.u64(); // uninstall display size
        else if (v >= ver(5, 3, 6))
            c.u32();
        if (v == ver(5, 3, 10, 1) || v == ver(5, 4, 2, 1) || v == ver(5, 5, 0, 1))
            c.skip(1); // BlackBox variant extra byte

        List<String> flagNames = headerFlagNames(v, unicode);
        boolean[] flags = readFlags(c, flagNames);
        h.password = flag(flags, flagNames, "Password");
        h.encryptionUsed = flag(flags, flagNames, "EncryptionUsed");
        return h;
    }

    private static int count(Cursor c, String what) throws IOException {
        long n = c.u32();
        if (n > 1000000)
            throw new IOException("Bad " + what + " count in installer header.");
        return (int) n;
    }

    private static List<String> headerFlagNames(int v, boolean unicode) {
        List<String> f = new ArrayList<>();
        f.add("DisableStartupPrompt");
        if (v < ver(5, 3, 10)) f.add("Uninstallable");
        f.add("CreateAppDir");
        if (v < ver(5, 3, 3)) f.add("DisableDirPage");
        if (v < ver(5, 3, 3)) f.add("DisableProgramGroupPage");
        f.add("AllowNoIcons");
        f.add("AlwaysRestart");
        f.add("AlwaysUsePersonalGroup");
        f.add("WindowVisible");
        f.add("WindowShowCaption");
        f.add("WindowResizable");
        f.add("WindowStartMaximized");
        f.add("EnableDirDoesntExistWarning");
        f.add("Password");
        f.add("AllowRootDirectory");
        f.add("DisableFinishedPage");
        if (v < ver(5, 6, 1)) f.add("ChangesAssociations");
        if (v < ver(5, 3, 8)) f.add("CreateUninstallRegKey");
        f.add("UsePreviousAppDir");
        f.add("BackColorHorizontal");
        f.add("UsePreviousGroup");
        f.add("UpdateUninstallLogAppName");
        f.add("UsePreviousSetupType");
        f.add("DisableReadyMemo");
        f.add("AlwaysShowComponentsList");
        f.add("FlatComponentsList");
        f.add("ShowComponentSizes");
        f.add("UsePreviousTasks");
        f.add("DisableReadyPage");
        f.add("AlwaysShowDirOnReadyPage");
        f.add("AlwaysShowGroupOnReadyPage");
        f.add("AllowUNCPath");
        f.add("UserInfoPage");
        f.add("UsePreviousUserInfo");
        f.add("UninstallRestartComputer");
        f.add("RestartIfNeededByRun");
        f.add("ShowTasksTreeLines");
        f.add("AllowCancelDuringInstall");
        f.add("WizardImageStretch");
        f.add("AppendDefaultDirName");
        f.add("AppendDefaultGroupName");
        f.add("EncryptionUsed");
        if (v >= ver(5, 0, 4) && v < ver(5, 6, 1)) f.add("ChangesEnvironment");
        if (v >= ver(5, 1, 7) && !unicode) f.add("ShowUndisplayableLanguages");
        if (v >= ver(5, 1, 13)) f.add("SetupLogging");
        if (v >= ver(5, 2, 1)) f.add("SignedUninstaller");
        if (v >= ver(5, 3, 8)) f.add("UsePreviousLanguage");
        if (v >= ver(5, 3, 9)) f.add("DisableWelcomePage");
        if (v >= ver(5, 5, 0)) {
            f.add("CloseApplications");
            f.add("RestartApplications");
            f.add("AllowNetworkDrive");
        }
        if (v >= ver(5, 5, 7)) f.add("ForceCloseApplications");
        if (v >= ver(6, 0, 0)) {
            f.add("AppNameHasConsts");
            f.add("UsePreviousPrivileges");
            f.add("WizardResizable");
        }
        if (v >= ver(6, 3, 0)) f.add("UninstallLogging");
        return f;
    }

    private static FileEntry readFileEntry(Cursor c, int v) throws IOException {
        FileEntry f = new FileEntry();
        c.skipString(); // source
        f.destination = c.string();
        c.skipString(); // install font name
        if (v >= ver(5, 2, 5))
            c.skipString(); // strong assembly name
        f.components = c.string();
        f.tasks = c.string();
        f.languages = c.string();
        f.check = c.string();
        f.afterInstall = c.string();
        f.beforeInstall = c.string();
        c.skip(20); // windows version range (2 x 10)
        f.location = c.u32();
        if (f.location == 0xFFFFFFFFL)
            f.location = -1;
        c.u32(); // attributes
        c.u64(); // external size
        c.i16(); // permission
        List<String> names = fileFlagNames(v);
        boolean[] flags = readFlags(c, names);
        f.dontCopy = flag(flags, names, "DontCopy");
        f.type = c.u8();
        return f;
    }

    private static List<String> fileFlagNames(int v) {
        List<String> f = new ArrayList<>();
        f.add("ConfirmOverwrite");
        f.add("NeverUninstall");
        f.add("RestartReplace");
        f.add("DeleteAfterInstall");
        f.add("RegisterServer");
        f.add("RegisterTypeLib");
        f.add("SharedFile");
        f.add("CompareTimeStamp");
        f.add("FontIsNotTrueType");
        f.add("SkipIfSourceDoesntExist");
        f.add("OverwriteReadOnly");
        f.add("OverwriteSameVersion");
        f.add("CustomDestName");
        f.add("OnlyIfDestFileExists");
        f.add("NoRegError");
        f.add("UninsRestartDelete");
        f.add("OnlyIfDoesntExist");
        f.add("IgnoreVersion");
        f.add("PromptIfOlder");
        f.add("DontCopy");
        f.add("UninsRemoveReadOnly");
        f.add("RecurseSubDirsExternal");
        f.add("ReplaceSameVersionIfContentsDiffer");
        f.add("DontVerifyChecksum");
        if (v >= ver(5, 0, 3)) f.add("UninsNoSharedFilePrompt");
        if (v >= ver(5, 1, 0)) f.add("CreateAllSubDirs");
        if (v >= ver(5, 1, 2)) {
            f.add("Bits32");
            f.add("Bits64");
        }
        if (v >= ver(5, 2, 0)) {
            f.add("ExternalSizePreset");
            f.add("SetNtfsCompression");
            f.add("UnsetNtfsCompression");
        }
        if (v >= ver(5, 2, 5)) f.add("GacInstall");
        return f;
    }

    private static DataEntry readDataEntry(Cursor c, int v) throws IOException {
        DataEntry d = new DataEntry();
        d.firstSlice = c.u32();
        d.lastSlice = c.u32();
        d.chunkOffset = c.u32();
        d.fileOffset = c.u64();
        d.fileSize = c.u64();
        d.chunkSize = c.u64();
        if (v >= ver(5, 3, 9)) {
            d.checksum = c.bytes(20);
            d.checksumAlgorithm = "SHA-1";
        } else {
            d.checksum = c.bytes(16);
            d.checksumAlgorithm = "MD5";
        }
        c.u64(); // timestamp
        c.u32(); // file version MS
        c.u32(); // file version LS
        List<String> names = new ArrayList<>();
        names.add("VersionInfoValid");
        names.add("VersionInfoNotValid");
        names.add("TimeStampInUTC");
        names.add("IsUninstallerExe");
        names.add("CallInstructionOptimized");
        names.add("Touch");
        names.add("ChunkEncrypted");
        names.add("ChunkCompressed");
        if (v >= ver(5, 1, 13)) names.add("SolidBreak");
        if (v >= ver(5, 5, 7) && v < ver(6, 3, 0)) {
            names.add("Sign");
            names.add("SignOnce");
        }
        boolean[] flags = readFlags(c, names);
        d.callInstructionOptimized = flag(flags, names, "CallInstructionOptimized");
        d.chunkEncrypted = flag(flags, names, "ChunkEncrypted");
        d.chunkCompressed = flag(flags, names, "ChunkCompressed");
        if (v >= ver(6, 3, 0))
            c.skip(1); // sign mode enum
        return d;
    }

    /** Packed bitfield: 1 byte per 8 flags; a 3-byte set is padded to 4. */
    private static boolean[] readFlags(Cursor c, List<String> names) throws IOException {
        int bytes = (names.size() + 7) / 8;
        boolean[] result = new boolean[names.size()];
        for (int i = 0; i < bytes; i++) {
            int b = c.u8();
            for (int bit = 0; bit < 8; bit++) {
                int idx = i * 8 + bit;
                if (idx < result.length)
                    result[idx] = (b & (1 << bit)) != 0;
            }
        }
        if (bytes == 3)
            c.skip(1);
        return result;
    }

    private static boolean flag(boolean[] flags, List<String> names, String name) {
        int i = names.indexOf(name);
        return i >= 0 && flags[i];
    }

    // ---- compressed header block ----

    private static final class BlockResult {
        byte[] data;
        long nextPos;
    }

    private static BlockResult readBlock(RandomAccessFile raf, long pos, int version)
            throws IOException {
        byte[] head = readAt(raf, pos, 9);
        long expectedCrc = u32(head, 0);
        long storedSize = u32(head, 4);
        int compressed = head[8] & 0xFF;
        CRC32 crc = new CRC32();
        crc.update(head, 4, 5);
        if (crc.getValue() != expectedCrc)
            throw new IOException("That installer's header is damaged (block checksum).");
        if (storedSize > 512L * 1024 * 1024 || pos + 9 + storedSize > raf.length())
            throw new IOException("That installer's header is damaged (block size).");

        byte[] stored = readAt(raf, pos + 9, (int) storedSize);
        // 4096-byte sub-chunks, each preceded by its CRC-32
        ByteArrayOutputStream raw = new ByteArrayOutputStream();
        int p = 0;
        while (p < stored.length) {
            if (p + 4 > stored.length)
                throw new IOException("That installer's header is damaged (short block).");
            long chunkCrc = u32(stored, p);
            p += 4;
            int n = Math.min(4096, stored.length - p);
            CRC32 cc = new CRC32();
            cc.update(stored, p, n);
            if (cc.getValue() != chunkCrc)
                throw new IOException("That installer's header is damaged (chunk checksum).");
            raw.write(stored, p, n);
            p += n;
        }

        BlockResult result = new BlockResult();
        result.nextPos = pos + 9 + storedSize;
        if (compressed == 0) {
            result.data = raw.toByteArray();
        } else if (version >= ver(4, 1, 6)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            Lzma.decodeInnoLzma1(new ByteArrayInputStream(raw.toByteArray()), out,
                    512L * 1024 * 1024);
            result.data = out.toByteArray();
        } else {
            result.data = inflateAll(raw.toByteArray());
        }
        return result;
    }

    private static byte[] inflateAll(byte[] data) throws IOException {
        try (InputStream in = new InflaterInputStream(new ByteArrayInputStream(data))) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
                if (out.size() > 512 * 1024 * 1024)
                    throw new IOException("Installer header is implausibly large.");
            }
            return out.toByteArray();
        }
    }

    // ---- jobs: normal files and GOG Galaxy multi-part files ----

    private static List<Job> buildJobs(Parsed p) throws IOException {
        if (p.header.encryptionUsed)
            throw new IOException("That installer is password-encrypted, "
                    + "so this app can't unpack it.");
        if (p.header.compression == 2)
            throw new IOException("That installer uses bzip2 compression, "
                    + "which this app can't unpack. GOG's installers normally use LZMA.");

        boolean galaxy = isGog(p.header) || hasGalaxyPattern(p.files);
        List<Job> jobs = new ArrayList<>();
        Job currentGalaxy = null;
        int remainingParts = 0;

        for (FileEntry f : p.files) {
            List<String> startInfo = galaxy
                    ? parseFunctionCall(f.beforeInstall, "before_install") : null;
            if (startInfo == null || startInfo.isEmpty())
                startInfo = galaxy
                        ? parseFunctionCall(f.beforeInstall, "before_install_dependency") : null;
            List<String> partInfo = galaxy
                    ? parseFunctionCall(f.afterInstall, "after_install") : null;
            if (partInfo == null || partInfo.isEmpty())
                partInfo = galaxy
                        ? parseFunctionCall(f.afterInstall, "after_install_dependency") : null;

            if (startInfo != null && !startInfo.isEmpty()) {
                currentGalaxy = new Job();
                String dest = startInfo.size() >= 2 && !startInfo.get(1).isEmpty()
                        ? startInfo.get(1) : f.destination;
                currentGalaxy.dest = mapDestination(dest);
                currentGalaxy.expectedDigest = parseMd5Hex(startInfo.get(0));
                currentGalaxy.digestAlgorithm = "MD5";
                currentGalaxy.languageRank = languageRank(f);
                remainingParts = 1;
                if (startInfo.size() >= 3) {
                    try {
                        remainingParts = Math.max(1, Integer.parseInt(startInfo.get(2).trim()));
                    } catch (NumberFormatException ignored) {
                    }
                }
                if (currentGalaxy.dest != null)
                    jobs.add(currentGalaxy);
                else
                    currentGalaxy = null;
            }

            if (partInfo != null && !partInfo.isEmpty() && currentGalaxy != null
                    && remainingParts > 0) {
                remainingParts--;
                DataEntry data = dataEntry(p, f);
                if (data != null && partInfo.size() >= 3) {
                    Part part = new Part();
                    part.data = data;
                    part.zlibFilter = true;
                    try {
                        part.uncompressedSize = Long.parseLong(partInfo.get(2).trim());
                    } catch (NumberFormatException e) {
                        throw new IOException("Bad GOG Galaxy part size in that installer.");
                    }
                    currentGalaxy.parts.add(part);
                    currentGalaxy.totalSize += part.uncompressedSize;
                }
                if (remainingParts == 0)
                    currentGalaxy = null;
                continue;
            }
            if (startInfo != null && !startInfo.isEmpty())
                continue; // galaxy start without part info on the same entry

            // ordinary file (DontCopy temp files are extracted too,
            // like innoextract does; the data search ignores them)
            if (f.destination == null || f.destination.isEmpty())
                continue;
            DataEntry data = dataEntry(p, f);
            if (data == null)
                continue; // external file, not embedded in the installer
            String dest = mapDestination(f.destination);
            if (dest == null)
                continue;
            Job job = new Job();
            job.dest = dest;
            job.languageRank = languageRank(f);
            Part part = new Part();
            part.data = data;
            part.uncompressedSize = data.fileSize;
            job.parts.add(part);
            job.totalSize = data.fileSize;
            job.expectedDigest = data.checksum;
            job.digestAlgorithm = data.checksumAlgorithm;
            jobs.add(job);
        }

        // Language-specific variants first, so the unconstrained /
        // English file wins when destinations collide.
        Collections.sort(jobs, new Comparator<Job>() {
            @Override
            public int compare(Job a, Job b) {
                return a.languageRank - b.languageRank;
            }
        });
        return jobs;
    }

    private static int languageRank(FileEntry f) {
        if (f.languages == null || f.languages.isEmpty())
            return 1;
        return f.languages.toLowerCase().contains("english") ? 1 : 0;
    }

    private static DataEntry dataEntry(Parsed p, FileEntry f) {
        if (f.location < 0 || f.location >= p.dataEntries.size())
            return null;
        return p.dataEntries.get((int) f.location);
    }

    private static boolean isGog(Header h) {
        return containsIgnoreCase(h.appPublisher, "GOG.com")
                || containsIgnoreCase(h.appPublisherUrl, "www.gog.com")
                || containsIgnoreCase(h.appSupportUrl, "www.gog.com")
                || containsIgnoreCase(h.appUpdatesUrl, "www.gog.com");
    }

    private static boolean containsIgnoreCase(String s, String needle) {
        return s != null && s.toLowerCase().contains(needle.toLowerCase());
    }

    private static boolean hasGalaxyPattern(List<FileEntry> files) {
        for (FileEntry f : files) {
            List<String> info = parseFunctionCall(f.beforeInstall, "before_install");
            if (info != null && info.size() >= 3 && parseMd5Hex(info.get(0)) != null)
                return true;
        }
        return false;
    }

    private static byte[] parseMd5Hex(String s) {
        if (s == null || s.length() != 32)
            return null;
        byte[] out = new byte[16];
        for (int i = 0; i < 16; i++) {
            int hi = Character.digit(s.charAt(2 * i), 16);
            int lo = Character.digit(s.charAt(2 * i + 1), 16);
            if (hi < 0 || lo < 0)
                return null;
            out[i] = (byte) ((hi << 4) | lo);
        }
        return out;
    }

    /**
     * Parse a Pascal-style call like before_install('md5','{app}\x',3)
     * from a condition string. Returns the arguments, or null/empty if
     * the string is not a call to that function.
     */
    static List<String> parseFunctionCall(String code, String name) {
        if (code == null)
            return null;
        String s = code.trim();
        if (!s.startsWith(name))
            return null;
        int p = name.length();
        while (p < s.length() && Character.isWhitespace(s.charAt(p)))
            p++;
        if (p >= s.length() || s.charAt(p) != '(')
            return null;
        p++;
        List<String> args = new ArrayList<>();
        for (;;) {
            while (p < s.length() && Character.isWhitespace(s.charAt(p)))
                p++;
            if (p >= s.length())
                return null;
            StringBuilder arg = new StringBuilder();
            if (s.charAt(p) == '\'') {
                p++;
                for (;;) {
                    if (p >= s.length())
                        return null;
                    char ch = s.charAt(p++);
                    if (ch == '\'') {
                        if (p < s.length() && s.charAt(p) == '\'') {
                            arg.append('\'');
                            p++;
                        } else {
                            break;
                        }
                    } else {
                        arg.append(ch);
                    }
                }
            } else {
                while (p < s.length() && s.charAt(p) != ',' && s.charAt(p) != ')'
                        && !Character.isWhitespace(s.charAt(p)))
                    arg.append(s.charAt(p++));
            }
            args.add(arg.toString());
            while (p < s.length() && Character.isWhitespace(s.charAt(p)))
                p++;
            if (p >= s.length())
                return null;
            if (s.charAt(p) == ')')
                return args;
            if (s.charAt(p) != ',')
                return null;
            p++;
        }
    }

    /**
     * Map an Inno destination like {app}\Creatures 3\Catalogue\x to a
     * relative path under the work folder. {app} lands at the top,
     * {tmp} under tmp/, other constants under their own name. Returns
     * null for destinations that are just a folder.
     */
    static String mapDestination(String dest) {
        if (dest == null)
            return null;
        String s = dest.replace('\\', '/').trim();
        if (s.startsWith("{app}/"))
            s = s.substring(6);
        else if (s.equals("{app}"))
            return null;
        else if (s.startsWith("{")) {
            int close = s.indexOf('}');
            if (close > 1) {
                String constant = s.substring(1, close);
                String rest = s.substring(close + 1);
                if (rest.startsWith("/"))
                    rest = rest.substring(1);
                s = constant + "/" + rest;
            }
        }
        if (s.length() >= 3 && s.charAt(1) == ':' && s.charAt(2) == '/')
            s = s.substring(3); // drive letter
        List<String> segments = new ArrayList<>();
        for (String segment : s.split("/")) {
            if (segment.isEmpty() || segment.equals("."))
                continue;
            if (segment.equals("..")) {
                if (segments.isEmpty())
                    return null; // would escape the work folder
                segments.remove(segments.size() - 1);
                continue;
            }
            StringBuilder clean = new StringBuilder();
            for (int i = 0; i < segment.length(); i++) {
                char ch = segment.charAt(i);
                if (ch < 32 || "<>:\"|?*".indexOf(ch) >= 0)
                    clean.append('$');
                else
                    clean.append(ch);
            }
            segments.add(clean.toString());
        }
        if (segments.isEmpty())
            return null;
        StringBuilder joined = new StringBuilder();
        for (String segment : segments) {
            if (joined.length() > 0)
                joined.append('/');
            joined.append(segment);
        }
        return joined.toString();
    }

    // ---- chunk extraction ----

    /** Decompresses chunks to a temp file, caching the most recent one. */
    private static final class ChunkCache {
        private final File installer;
        private final Parsed parsed;
        private final File tempFile;
        private String cachedKey;

        ChunkCache(File installer, Parsed parsed, File workDir) {
            this.installer = installer;
            this.parsed = parsed;
            this.tempFile = new File(workDir, ".chunk-tmp");
        }

        File chunkFile(DataEntry data) throws IOException {
            if (data.chunkKey().equals(cachedKey))
                return tempFile;
            if (data.chunkEncrypted)
                throw new IOException("That installer is password-encrypted, "
                        + "so this app can't unpack it.");
            if (parsed.dataOffset == 0 || data.firstSlice != 0) {
                String base = parsed.installerName;
                if (base.toLowerCase().endsWith(".exe"))
                    base = base.substring(0, base.length() - 4);
                String binName;
                int slicesPerDisk = Math.max(1, parsed.header.slicesPerDisk);
                if (slicesPerDisk == 1) {
                    binName = base + "-" + (data.firstSlice + 1) + ".bin";
                } else {
                    long major = data.firstSlice / slicesPerDisk + 1;
                    char minor = (char) ('a' + (data.firstSlice % slicesPerDisk));
                    binName = base + "-" + major + minor + ".bin";
                }
                throw new IOException("That installer is split across several files and "
                        + "needs " + binName + " beside the .exe, which this app can't "
                        + "read. Download the single-file installer from GOG instead "
                        + "(one setup_....exe with no .bin parts).");
            }

            long maxEnd = 0;
            for (DataEntry d : parsed.dataEntries)
                if (d.chunkKey().equals(data.chunkKey()))
                    maxEnd = Math.max(maxEnd, d.fileOffset + d.fileSize);

            try (RandomAccessFile raf = new RandomAccessFile(installer, "r")) {
                long chunkPos = parsed.dataOffset + data.chunkOffset;
                byte[] magic = readAt(raf, chunkPos, 4);
                if (magic[0] != 'z' || magic[1] != 'l' || magic[2] != 'b' || magic[3] != 0x1A)
                    throw new IOException("That installer's data is damaged (bad chunk).");
                raf.seek(chunkPos + 4);
                InputStream bounded = new BoundedInputStream(raf, data.chunkSize);
                try (OutputStream out = new BufferedOutputStream(
                        new FileOutputStream(tempFile))) {
                    int compression = data.chunkCompressed ? parsed.header.compression : 0;
                    long cap = Math.max(maxEnd, 1024 * 1024) + 16L * 1024 * 1024;
                    switch (compression) {
                        case 0: // stored
                            copyBounded(bounded, out, cap);
                            break;
                        case 1: // zlib
                            copyBounded(new InflaterInputStream(bounded), out, cap);
                            break;
                        case 3: // LZMA1
                            Lzma.decodeInnoLzma1(new BufferedInputStream(bounded), out, cap);
                            break;
                        case 4: // LZMA2
                            Lzma.decodeInnoLzma2(new BufferedInputStream(bounded), out, cap);
                            break;
                        default:
                            throw new IOException("That installer uses compression this "
                                    + "app can't unpack (method " + compression + ").");
                    }
                }
            }
            cachedKey = data.chunkKey();
            return tempFile;
        }

        void close() {
            tempFile.delete();
        }
    }

    private static void copyBounded(InputStream in, OutputStream out, long cap)
            throws IOException {
        byte[] buf = new byte[64 * 1024];
        long total = 0;
        int n;
        BufferedInputStream bin = new BufferedInputStream(in);
        while ((n = bin.read(buf)) > 0) {
            total += n;
            if (total > cap)
                throw new IOException("Decompressed data is larger than expected.");
            out.write(buf, 0, n);
        }
    }

    /** Copy one file's segment out of a decompressed chunk. */
    private static void writePart(File chunkFile, Part part, int version,
                                  OutputStream out, MessageDigest digest) throws IOException {
        DataEntry data = part.data;
        if (data.fileOffset + data.fileSize > chunkFile.length())
            throw new IOException("That installer's data is damaged (file runs past its chunk).");
        try (RandomAccessFile raf = new RandomAccessFile(chunkFile, "r")) {
            raf.seek(data.fileOffset);
            InputStream segment = new BoundedInputStream(raf, data.fileSize);
            InputStream in = part.zlibFilter
                    ? new InflaterInputStream(segment) : segment;
            ExeFilter filter = !part.zlibFilter && data.callInstructionOptimized
                    ? new ExeFilter(version) : null;
            byte[] buf = new byte[64 * 1024];
            long written = 0;
            long read = 0;
            int n;
            BufferedInputStream bin = new BufferedInputStream(in);
            while (read < part.uncompressedSize && (n = bin.read(buf, 0,
                    (int) Math.min(buf.length, part.uncompressedSize - read))) > 0) {
                read += n;
                byte[] emit = filter != null ? filter.process(buf, n, false) : null;
                if (emit != null) {
                    out.write(emit);
                    if (digest != null)
                        digest.update(emit);
                    written += emit.length;
                } else {
                    out.write(buf, 0, n);
                    if (digest != null)
                        digest.update(buf, 0, n);
                    written += n;
                }
            }
            if (filter != null) {
                byte[] emit = filter.process(buf, 0, true);
                out.write(emit);
                if (digest != null)
                    digest.update(emit);
                written += emit.length;
            }
            if (written != part.uncompressedSize)
                throw new IOException("Unpacking gave " + written + " bytes, expected "
                        + part.uncompressedSize + ". The installer may be damaged.");
        }
    }

    /**
     * Undo Inno Setup's call-instruction optimization on exe/dll
     * files: CALL/JMP (0xE8/0xE9) relative addresses are stored
     * absolute-ish to compress better. Two variants: pre-5.2.0 and
     * 5.2.0+ (the latter with a high-byte flip from 5.3.9). The
     * 5.2.0+ variant holds back up to 4 address bytes until it can
     * decide whether they really are an address, so process()
     * returns the bytes to write (possibly fewer than fed in; the
     * rest come out on later calls or at end=true).
     */
    private static final class ExeFilter {
        private final boolean old4108;
        private final boolean flipHighByte;
        // 4108 state
        private int addr;
        private int addrBytesLeft;
        private int addrOffset = 5;
        // 5200 state
        private long offset; // input bytes consumed
        private final byte[] address = new byte[4];
        private int addressPos = -1; // -1 = scanning, 0..3 = collecting

        ExeFilter(int version) {
            old4108 = version < ver(5, 2, 0);
            flipHighByte = version >= ver(5, 3, 9);
        }

        byte[] process(byte[] buf, int len, boolean end) {
            if (old4108) {
                byte[] out = new byte[len];
                for (int i = 0; i < len; i++, addrOffset++) {
                    int b = buf[i] & 0xFF;
                    if (addrBytesLeft == 0) {
                        if (b == 0xE8 || b == 0xE9) {
                            addr = ~addrOffset + 1;
                            addrBytesLeft = 4;
                        }
                        out[i] = buf[i];
                    } else {
                        addr += b;
                        out[i] = (byte) addr;
                        addr >>>= 8;
                        addrBytesLeft--;
                    }
                }
                return out;
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream(len + 4);
            for (int i = 0; i < len; i++) {
                int b = buf[i] & 0xFF;
                offset++;
                if (addressPos >= 0) {
                    address[addressPos++] = buf[i];
                    if (addressPos == 4) {
                        transformAddress();
                        out.write(address, 0, 4);
                        addressPos = -1;
                    }
                    continue;
                }
                out.write(b);
                if (b == 0xE8 || b == 0xE9) {
                    long blockLeft = 0x10000 - ((offset - 1) % 0x10000);
                    if (blockLeft >= 5)
                        addressPos = 0;
                }
            }
            if (end && addressPos > 0) {
                // partial address at end of file: emit as stored
                out.write(address, 0, addressPos);
                addressPos = -1;
            }
            return out.toByteArray();
        }

        private void transformAddress() {
            if (address[3] != 0x00 && address[3] != (byte) 0xFF)
                return; // most likely not a CALL/JMP after all
            int rel = (address[0] & 0xFF) | ((address[1] & 0xFF) << 8)
                    | ((address[2] & 0xFF) << 16);
            rel -= (int) (offset & 0xFFFFFF);
            address[0] = (byte) rel;
            address[1] = (byte) (rel >> 8);
            address[2] = (byte) (rel >> 16);
            if (flipHighByte && (rel & 0x800000) != 0)
                address[3] = (byte) ~address[3];
        }
    }

    private static MessageDigest newDigest(String algorithm) {
        if (algorithm == null)
            return null;
        try {
            return MessageDigest.getInstance(algorithm);
        } catch (Exception e) {
            return null;
        }
    }

    // ---- low-level helpers ----

    private static byte[] readAt(RandomAccessFile raf, long pos, int len) throws IOException {
        if (pos < 0 || pos + len > raf.length())
            throw new IOException("That installer is truncated or damaged.");
        byte[] buf = new byte[len];
        raf.seek(pos);
        raf.readFully(buf);
        return buf;
    }

    private static int u16(byte[] b, int off) {
        return (b[off] & 0xFF) | ((b[off + 1] & 0xFF) << 8);
    }

    private static long u32(byte[] b, int off) {
        return (b[off] & 0xFFL) | ((b[off + 1] & 0xFFL) << 8)
                | ((b[off + 2] & 0xFFL) << 16) | ((b[off + 3] & 0xFFL) << 24);
    }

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

    /** Cursor over a decompressed header block. */
    private static final class Cursor {
        private final byte[] data;
        private final boolean unicode;
        private int pos;

        Cursor(byte[] data, boolean unicode) {
            this.data = data;
            this.unicode = unicode;
        }

        private void need(int n) throws IOException {
            if (n < 0 || pos + n > data.length)
                throw new IOException("That installer's header is damaged (short).");
        }

        int u8() throws IOException {
            need(1);
            return data[pos++] & 0xFF;
        }

        int u16() throws IOException {
            need(2);
            int v = (data[pos] & 0xFF) | ((data[pos + 1] & 0xFF) << 8);
            pos += 2;
            return v;
        }

        int i16() throws IOException {
            return (short) u16();
        }

        long u32() throws IOException {
            need(4);
            long v = InnoInstaller.u32(data, pos);
            pos += 4;
            return v;
        }

        int i32() throws IOException {
            return (int) u32();
        }

        long u64() throws IOException {
            need(8);
            long v = 0;
            for (int i = 7; i >= 0; i--)
                v = (v << 8) | (data[pos + i] & 0xFFL);
            pos += 8;
            return v;
        }

        void skip(int n) throws IOException {
            need(n);
            pos += n;
        }

        byte[] bytes(int n) throws IOException {
            need(n);
            byte[] out = new byte[n];
            System.arraycopy(data, pos, out, 0, n);
            pos += n;
            return out;
        }

        private int stringLength() throws IOException {
            long len = u32();
            if (len > 64L * 1024 * 1024)
                throw new IOException("That installer's header is damaged (string size).");
            need((int) len);
            return (int) len;
        }

        void skipString() throws IOException {
            int len = stringLength(); // advances past the length field
            pos += len;
        }

        String string() throws IOException {
            int len = stringLength();
            String s = new String(data, pos, len, unicode ? "UTF-16LE" : "windows-1252");
            pos += len;
            return s;
        }

        void requireEnd(String what) throws IOException {
            if (pos != data.length)
                throw new IOException("That installer's " + what + " has "
                        + (data.length - pos) + " unexpected bytes left.");
        }
    }
}
