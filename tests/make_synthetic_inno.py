#!/usr/bin/env python3
"""Build synthetic Inno Setup installers for InnoInstallerTest.

Real GOG installers can't be redistributed, so this writes minimal
Inno Setup 5.5.0 (unicode) packages with synthetic Creatures data:

  setup_creatures3_synthetic.exe  Creatures Exodus layout, LZMA2 solid
                                  chunk, one GOG Galaxy multi-part file,
                                  one call-instruction-filtered exe
  setup_albian_synthetic.exe      Creatures 2 layout, zlib chunk
  setup_split_synthetic.exe       Exodus layout but data entry points
                                  at slice 1 (missing .bin error case)

Usage: make_synthetic_inno.py <output-dir>
"""
import hashlib
import lzma
import os
import struct
import sys
import zlib


def u8(v):
    return struct.pack("<B", v)


def u16(v):
    return struct.pack("<H", v)


def u32(v):
    return struct.pack("<I", v & 0xFFFFFFFF)


def u64(v):
    return struct.pack("<Q", v)


def i16(v):
    return struct.pack("<h", v)


def string(s):
    data = s.encode("utf-16-le")
    return u32(len(data)) + data


def ansi_string(s):
    data = s.encode("latin-1")
    return u32(len(data)) + data


def flag_bytes(names, set_names):
    nbytes = (len(names) + 7) // 8
    out = bytearray(nbytes)
    for i, name in enumerate(names):
        if name in set_names:
            out[i // 8] |= 1 << (i % 8)
    if nbytes == 3:
        out.append(0)
    return bytes(out)


# Inno 5.5.0 (unicode) header flag order
HEADER_FLAGS = [
    "DisableStartupPrompt", "CreateAppDir", "AllowNoIcons", "AlwaysRestart",
    "AlwaysUsePersonalGroup", "WindowVisible", "WindowShowCaption",
    "WindowResizable", "WindowStartMaximized", "EnableDirDoesntExistWarning",
    "Password", "AllowRootDirectory", "DisableFinishedPage",
    "ChangesAssociations", "UsePreviousAppDir", "BackColorHorizontal",
    "UsePreviousGroup", "UpdateUninstallLogAppName", "UsePreviousSetupType",
    "DisableReadyMemo", "AlwaysShowComponentsList", "FlatComponentsList",
    "ShowComponentSizes", "UsePreviousTasks", "DisableReadyPage",
    "AlwaysShowDirOnReadyPage", "AlwaysShowGroupOnReadyPage", "AllowUNCPath",
    "UserInfoPage", "UsePreviousUserInfo", "UninstallRestartComputer",
    "RestartIfNeededByRun", "ShowTasksTreeLines", "AllowCancelDuringInstall",
    "WizardImageStretch", "AppendDefaultDirName", "AppendDefaultGroupName",
    "EncryptionUsed", "ChangesEnvironment", "SetupLogging",
    "SignedUninstaller", "UsePreviousLanguage", "DisableWelcomePage",
    "CloseApplications", "RestartApplications", "AllowNetworkDrive",
]

FILE_FLAGS = [
    "ConfirmOverwrite", "NeverUninstall", "RestartReplace",
    "DeleteAfterInstall", "RegisterServer", "RegisterTypeLib", "SharedFile",
    "CompareTimeStamp", "FontIsNotTrueType", "SkipIfSourceDoesntExist",
    "OverwriteReadOnly", "OverwriteSameVersion", "CustomDestName",
    "OnlyIfDestFileExists", "NoRegError", "UninsRestartDelete",
    "OnlyIfDoesntExist", "IgnoreVersion", "PromptIfOlder", "DontCopy",
    "UninsRemoveReadOnly", "RecurseSubDirsExternal",
    "ReplaceSameVersionIfContentsDiffer", "DontVerifyChecksum",
    "UninsNoSharedFilePrompt", "CreateAllSubDirs", "Bits32", "Bits64",
    "ExternalSizePreset", "SetNtfsCompression", "UnsetNtfsCompression",
    "GacInstall",
]

DATA_FLAGS = [
    "VersionInfoValid", "VersionInfoNotValid", "TimeStampInUTC",
    "IsUninstallerExe", "CallInstructionOptimized", "Touch",
    "ChunkEncrypted", "ChunkCompressed", "SolidBreak",
]

WINVER = bytes(20)


def header_block(app_name, publisher, base_filename, counts, compression):
    out = b""
    out += string(app_name)
    out += string("")          # app versioned name
    out += string(app_name)    # app id
    out += string("")          # app copyright
    out += string(publisher)
    out += string("https://www.gog.com" if publisher == "GOG.com" else "")
    out += string("")          # app support phone (>= 5.1.13)
    out += string("")          # app support url
    out += string("")          # app updates url
    out += string("1.0")       # app version
    out += string("{pf}\\" + app_name)  # default dir name
    out += string(app_name)    # default group name
    out += string(base_filename)
    out += string("{app}")     # uninstall files dir
    out += string("unins000")  # uninstall name
    out += string("")          # uninstall icon
    out += string("")          # app mutex
    out += string("")          # default user name
    out += string("")          # default user organisation
    out += string("")          # default serial
    out += string("")          # app readme file
    out += string("")          # app contact
    out += string("")          # app comments
    out += string("")          # app modify path
    out += string("yes")       # create uninstall registry key (>= 5.3.8)
    out += string("yes")       # uninstallable (>= 5.3.10)
    out += string("*.exe")     # close applications filter (>= 5.5.0)
    # license / info before / info after (>= 5.2.5, ansi)
    out += ansi_string("")
    out += ansi_string("")
    out += ansi_string("")
    out += string("")          # compiled code (>= 5.2.5)
    # counts: language, message, permission, type, component, task,
    # directory, file, data, icon, ini, registry, delete,
    # uninstall delete, run, uninstall run
    for key in ("language", "message", "permission", "type", "component",
                "task", "directory", "file", "data", "icon", "ini",
                "registry", "delete", "uninstall_delete", "run",
                "uninstall_run"):
        out += u32(counts.get(key, 0))
    out += WINVER
    out += u32(0)              # back color
    out += u32(0)              # back color 2
    out += u32(0)              # image back color (< 5.5.7)
    out += bytes(20)           # password SHA1
    out += bytes(8)            # password salt
    out += u64(0)              # extra disk space
    out += u32(1)              # slices per disk
    out += u8(0)               # uninstall log mode
    out += u8(0)               # dir exists warning
    out += u8(0)               # privileges required
    out += u8(0)               # show language dialog
    out += u8(0)               # language detection
    out += u8(compression)
    out += u8(0)               # architectures allowed
    out += u8(0)               # architectures installed in 64bit mode
    out += u8(0)               # disable dir page (>= 5.3.3)
    out += u8(0)               # disable program group page
    out += u64(0)              # uninstall display size (>= 5.5.0)
    out += flag_bytes(HEADER_FLAGS, {"CreateAppDir", "AllowNoIcons"})
    return out


def language_entry():
    out = b""
    out += string("english")   # name
    out += string("English")   # language name
    out += string("Tahoma")    # dialog font
    out += string("Tahoma")    # title font
    out += string("Tahoma")    # welcome font
    out += string("Tahoma")    # copyright font
    out += string("")          # data
    out += string("")          # license
    out += string("")          # info before
    out += string("")          # info after
    out += u32(0x0409)         # language id
    # unicode >= 5.3.0: no codepage field
    out += u32(8)              # dialog font size
    out += u32(12)             # title font size
    out += u32(12)             # welcome font size
    out += u32(8)              # copyright font size
    out += u8(0)               # right to left (>= 5.2.3)
    return out


def file_entry(destination, location, before_install="", after_install=""):
    out = b""
    out += string("")          # source
    out += string(destination)
    out += string("")          # install font name
    out += string("")          # strong assembly name (>= 5.2.5)
    out += string("")          # components
    out += string("")          # tasks
    out += string("")          # languages
    out += string("")          # check
    out += string(after_install)
    out += string(before_install)
    out += WINVER
    out += u32(location)
    out += u32(0)              # attributes
    out += u64(0)              # external size
    out += i16(-1)             # permission
    out += flag_bytes(FILE_FLAGS, set())
    out += u8(0)               # file type: user file
    return out


def data_entry(first_slice, chunk_offset, file_offset, file_size,
               chunk_size, checksum, call_optimized=False):
    out = b""
    out += u32(first_slice)
    out += u32(first_slice)    # last slice
    out += u32(chunk_offset)
    out += u64(file_offset)
    out += u64(file_size)
    out += u64(chunk_size)
    out += checksum            # SHA1
    out += u64(0)              # timestamp
    out += u32(0)              # file version MS
    out += u32(0)              # file version LS
    flags = {"ChunkCompressed"}
    if call_optimized:
        flags.add("CallInstructionOptimized")
    out += flag_bytes(DATA_FLAGS, flags)
    return out


def make_block(data):
    """Compressed header block: LZMA1 with CRC'd 4096-byte sub-chunks."""
    props = (2 * 5 + 0) * 9 + 3  # lc=3 lp=0 pb=2
    raw = lzma.compress(data, format=lzma.FORMAT_RAW, filters=[{
        "id": lzma.FILTER_LZMA1, "dict_size": 1 << 21,
        "lc": 3, "lp": 0, "pb": 2}])
    stream = bytes([props]) + u32(1 << 21) + raw
    stored = b""
    for i in range(0, len(stream), 4096):
        chunk = stream[i:i + 4096]
        stored += u32(zlib.crc32(chunk)) + chunk
    head = u32(len(stored)) + u8(1)
    return u32(zlib.crc32(head)) + head + stored


def exe_filter_encode(data):
    """Inverse of Inno's 5.2.0+ call-instruction filter (with the
    5.3.9+ high-byte flip), mirroring the decoder's scan."""
    out = bytearray(data)
    i = 0
    while i < len(out):
        b = out[i]
        offset = i + 1
        if b in (0xE8, 0xE9) and 0x10000 - ((offset - 1) % 0x10000) >= 5 \
                and i + 5 <= len(out):
            rel = struct.unpack_from("<I", out, i + 1)[0]
            if (rel >> 24) in (0x00, 0xFF):
                addr = (offset + 4) & 0xFFFFFF
                stored = (rel + addr) & 0xFFFFFF
                high = (rel >> 24) & 0xFF
                if rel & 0x800000:
                    high ^= 0xFF
                out[i + 1] = stored & 0xFF
                out[i + 2] = (stored >> 8) & 0xFF
                out[i + 3] = (stored >> 16) & 0xFF
                out[i + 4] = high
                i += 5
                continue
        i += 1
    return bytes(out)


def make_pe(offset_table):
    """Minimal PE32 with the offset table in resource type 10 name 11111."""
    # resource tree: root dir + entry, name dir + entry, lang dir +
    # entry, data leaf, then the table itself
    tree_size = 16 + 8 + 16 + 8 + 16 + 8 + 16
    section_rva = 0x1000
    section_raw = 0x200
    table_rva = section_rva + tree_size
    rsrc = b""
    rsrc += u32(0) + u32(0) + u16(0) + u16(0) + u16(0) + u16(1)  # root
    rsrc += u32(10) + u32(0x80000000 | 24)                        # type 10
    rsrc += u32(0) + u32(0) + u16(0) + u16(0) + u16(0) + u16(1)  # name dir
    rsrc += u32(11111) + u32(0x80000000 | 48)                     # name 11111
    rsrc += u32(0) + u32(0) + u16(0) + u16(0) + u16(0) + u16(1)  # lang dir
    rsrc += u32(0x0409) + u32(72)                                 # language
    rsrc += u32(table_rva) + u32(len(offset_table)) + u32(0) + u32(0)
    rsrc += offset_table
    section_size = (len(rsrc) + 0x1FF) & ~0x1FF

    dos = bytearray(0x80)
    dos[0:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 0x80)
    coff = b"PE\0\0" + u16(0x14C) + u16(1) + u32(0) + u32(0) + u32(0) \
        + u16(224) + u16(0x010F)
    optional = bytearray(224)
    struct.pack_into("<H", optional, 0, 0x10B)
    struct.pack_into("<I", optional, 92, 16)   # number of directories
    struct.pack_into("<I", optional, 96 + 2 * 8, section_rva)
    struct.pack_into("<I", optional, 96 + 2 * 8 + 4, len(rsrc))
    section = b".rsrc\0\0\0" + u32(len(rsrc)) + u32(section_rva) \
        + u32(section_size) + u32(section_raw) + bytes(16)
    pe = bytes(dos) + coff + bytes(optional) + section
    pe = pe.ljust(section_raw, b"\0")
    pe += rsrc.ljust(section_size, b"\0")
    return pe


def build_installer(path, app_name, publisher, base_filename, compression,
                    files, chunk_stream, first_slice=0, external_data=False):
    """files: list of dicts with destination, segment (bytes stored in
    the chunk), call_optimized, before_install, after_install.
    chunk_stream: compressed chunk bytes (without the zlb magic)."""
    chunk_size = len(chunk_stream)
    data_entries = b""
    offset = 0
    for f in files:
        segment = f["segment"]
        data_entries += data_entry(
            first_slice, 0, offset, len(segment), chunk_size,
            hashlib.sha1(f.get("final", segment)).digest(),
            f.get("call_optimized", False))
        offset += len(segment)
    counts = {"language": 1, "file": len(files), "data": len(files)}
    block1 = header_block(app_name, publisher, base_filename, counts,
                          compression)
    block1 += language_entry()
    for i, f in enumerate(files):
        block1 += file_entry(f["destination"], i,
                             f.get("before_install", ""),
                             f.get("after_install", ""))
    block1 += string("")       # wizard image
    block1 += string("")       # wizard image small
    if compression == 1:       # zlib: decompressor dll string present
        block1 += string("")
    block2 = data_entries

    version_field = b"Inno Setup Setup Data (5.5.0) (u)".ljust(64, b"\0")
    header_area = version_field + make_block(block1) + make_block(block2)
    chunk_area = b"zlb\x1a" + chunk_stream

    # PE size is fixed regardless of table contents
    pe_len = len(make_pe(bytes(44)))
    header_offset = pe_len
    data_offset = 0 if external_data else header_offset + len(header_area)

    magic = b"nS5W7dT\x83\xaa\x1b\x0fj"
    table = magic + u32(1) + u32(0) + u32(0) + u32(0) + u32(0) \
        + u32(header_offset) + u32(data_offset)
    table += u32(zlib.crc32(table))
    with open(path, "wb") as fh:
        fh.write(make_pe(table))
        fh.write(header_area)
        fh.write(chunk_area)


def lzma2_chunk(plain):
    raw = lzma.compress(plain, format=lzma.FORMAT_RAW, filters=[{
        "id": lzma.FILTER_LZMA2, "dict_size": 1 << 23,
        "lc": 3, "lp": 0, "pb": 2}])
    return bytes([22]) + raw   # dict prop for 8 MB


def main():
    outdir = sys.argv[1]
    os.makedirs(outdir, exist_ok=True)

    # --- Creatures Exodus, GOG-style: LZMA2 solid chunk, Galaxy file ---
    engine = bytearray(b"MZ" + bytes(200))
    engine[50] = 0xE8
    struct.pack_into("<I", engine, 51, 0x100)          # forward call
    engine[100] = 0xE9
    struct.pack_into("<I", engine, 101, 0xFFFFFFF0)    # backward jump
    engine = bytes(engine)
    galaxy_plain = (b"GALAXYFILE-CONTENTS " * 500) + bytes(range(256)) * 20
    galaxy_md5 = hashlib.md5(galaxy_plain).hexdigest()
    part1_plain = galaxy_plain[:4000]
    part2_plain = galaxy_plain[4000:]
    part1 = zlib.compress(part1_plain)
    part2 = zlib.compress(part2_plain)

    def galaxy_calls(dest):
        before = "before_install('%s','%s',2)" % (galaxy_md5, dest)
        return before

    def part_call(segment, plain):
        return "after_install('%s',%d,%d)" % (
            hashlib.md5(segment).hexdigest(), len(segment), len(plain))

    files = [
        {"destination": "{app}\\Creatures 3\\Catalogue\\Creatures 3.catalogue",
         "segment": b'"Creatures 3 catalogue"\n'},
        {"destination": "{app}\\Creatures 3\\machine.cfg",
         "segment": b'"Main Directory" "C:\\Games\\Creatures 3"\n' },
        {"destination": "{app}\\Docking Station\\Catalogue\\Docking Station.catalogue",
         "segment": b'"Docking Station catalogue"\n'},
        {"destination": "{app}\\Docking Station\\machine.cfg",
         "segment": b'"Main Directory" "C:\\Games\\Docking Station"\n' },
        {"destination": "{app}\\Creatures 3\\engine.exe",
         "segment": exe_filter_encode(engine), "final": engine,
         "call_optimized": True},
        {"destination": "{tmp}\\" + hashlib.md5(part1).hexdigest(),
         "segment": part1,
         "before_install": galaxy_calls("{app}\\Creatures 3\\Images\\galaxy.s16"),
         "after_install": part_call(part1, part1_plain)},
        {"destination": "{tmp}\\" + hashlib.md5(part2).hexdigest(),
         "segment": part2,
         "after_install": part_call(part2, part2_plain)},
    ]
    plain_chunk = b"".join(f["segment"] for f in files)
    build_installer(
        os.path.join(outdir, "setup_creatures3_synthetic.exe"),
        "Creatures Exodus", "GOG.com", "setup_creatures3_synthetic",
        compression=4, files=files, chunk_stream=lzma2_chunk(plain_chunk))
    # expected galaxy file + engine for the Java test to compare
    with open(os.path.join(outdir, "expected-galaxy.bin"), "wb") as fh:
        fh.write(galaxy_plain)
    with open(os.path.join(outdir, "expected-engine.bin"), "wb") as fh:
        fh.write(engine)

    # --- split variant: same shape, data on slice 1 ---
    build_installer(
        os.path.join(outdir, "setup_split_synthetic.exe"),
        "Creatures Exodus", "GOG.com", "setup_split_synthetic",
        compression=4, files=files, chunk_stream=lzma2_chunk(plain_chunk),
        external_data=True)

    # --- Creatures 2, zlib chunk ---
    files2 = [
        {"destination": "{app}\\Creatures 2\\Eden.sfc",
         "segment": b"EDEN-SFC-SYNTHETIC" * 100},
        {"destination": "{app}\\Creatures 2\\Images\\norn.s16",
         "segment": b"S16IMAGE" * 200},
        {"destination": "{app}\\Creatures 2\\Creatures2.exe",
         "segment": b"MZ" + bytes(500)},
    ]
    plain2 = b"".join(f["segment"] for f in files2)
    build_installer(
        os.path.join(outdir, "setup_albian_synthetic.exe"),
        "Creatures: The Albian Years", "GOG.com", "setup_albian_synthetic",
        compression=1, files=files2, chunk_stream=zlib.compress(plain2))

    print("fixtures written to", outdir)


if __name__ == "__main__":
    main()
