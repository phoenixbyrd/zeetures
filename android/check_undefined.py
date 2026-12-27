#!/usr/bin/env python3
"""Fail the build if libmain.so has undefined symbols nothing provides.

android1 shipped with X86::Application::state_point_wanted undefined
(defined in an excluded saved-state source, missing from the stub).
Shared-library linking allows that, packaging checks passed, and the
phone died at dlopen. This audit closes that hole: every GLOBAL
undefined dynamic symbol in libmain.so must be defined by one of its
DT_NEEDED libraries -- the packaged libSDL3.so / libc++_shared.so, or
the NDK sysroot stub for a bionic system library at the minSdk API
level (28). WEAK undefined symbols are reported but allowed (they
resolve to 0 when absent, e.g. libc++'s weak memfd_create reference,
which bionic only gained at API 30).
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path.home() / 'workspace/zeetures-android-port'
NDK = Path.home() / 'android-sdk/ndk/28.2.13676358'
BIN = NDK / 'toolchains/llvm/prebuilt/linux-x86_64/bin'
SYSROOT = NDK / 'toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android'
API = '28'  # minSdk; symbols newer than this must not be required
LIB = ROOT / 'android/lib/arm64-v8a/libmain.so'
PACKAGED = ROOT / 'android/lib/arm64-v8a'


def run(*args):
    return subprocess.run(args, capture_output=True, text=True, check=True).stdout


def undefined(lib):
    """(global, weak) undefined dynamic symbol names, version suffixes cut."""
    glob, weak = set(), set()
    for line in run(str(BIN / 'llvm-readelf'), '--dyn-syms', '-W', str(lib)).splitlines():
        m = re.match(r'\s*\d+:\s+\S+\s+\d+\s+\S+\s+(GLOBAL|WEAK)\s+\S+\s+UND\s+(\S+)', line)
        if m:
            (weak if m.group(1) == 'WEAK' else glob).add(m.group(2).split('@')[0])
    return glob, weak


def defined(lib):
    out = set()
    for line in run(str(BIN / 'llvm-nm'), '-D', '--defined-only', str(lib)).splitlines():
        parts = line.split()
        if len(parts) >= 3:
            out.add(parts[-1].split('@')[0])
    return out


def needed(lib):
    return re.findall(r'\(NEEDED\)\s+Shared library: \[([^\]]+)\]',
                      run(str(BIN / 'llvm-readelf'), '-d', '-W', str(lib)))


def provider_path(name):
    packaged = PACKAGED / name
    if packaged.exists():
        return packaged
    for candidate in (SYSROOT / API / name, SYSROOT / name):
        if candidate.exists():
            return candidate
    return None


def audit(lib):
    glob, weak = undefined(lib)
    providers = {}
    missing_libs = []
    for name in needed(lib):
        path = provider_path(name)
        if path is None:
            missing_libs.append(name)
        else:
            providers[name] = defined(path)
    provided = set().union(*providers.values()) if providers else set()
    unresolved = sorted(glob - provided)
    print(f'undefined-symbol audit: {len(glob)} GLOBAL + {len(weak)} WEAK undefined '
          f'in {lib.name}; DT_NEEDED: {", ".join(needed(lib))}')
    for name, symbols in providers.items():
        print(f'  {name}: provides {len(glob & symbols)}')
    if weak:
        print(f'  WEAK (allowed, resolve to 0 if absent): {", ".join(sorted(weak))}')
    if missing_libs:
        print(f'FAIL: no provider file found for DT_NEEDED: {", ".join(missing_libs)}')
        return 1
    if unresolved:
        demangled = run(str(BIN / 'llvm-cxxfilt'), *unresolved).splitlines()
        print(f'FAIL: {len(unresolved)} undefined symbol(s) provided by nothing '
              f'(dlopen would fail on the phone):')
        for raw, pretty in zip(unresolved, demangled):
            print(f'  {raw}  ({pretty})')
        return 1
    return 0


def main():
    # Every packaged native library, not just ours: SDL or libc++ with an
    # unresolved symbol would fail the same way at dlopen.
    rc = 0
    for lib in sorted(PACKAGED.glob('*.so')):
        rc |= audit(lib)
    if not rc:
        print('undefined-symbol audit: OK, every GLOBAL undefined symbol is provided')
    return rc


if __name__ == '__main__':
    sys.exit(main())
