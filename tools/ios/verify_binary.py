#!/usr/bin/env python3
"""Check that a linked GTA VI Port binary really is an iOS arm64 executable and that nothing macOS-only or unresolved is in it.

Pure Python (no otool/nm), so it runs the same on the macOS CI runner and on a Linux box. It reads the Mach-O load commands and
the symbol table, nothing more, and never executes the binary.

  verify_binary.py PortBeta [--simulator] [--max-minos 18.0]
                   [--require-defined _gta6rt_host_ios_main] [--require-defined-contains FEXCore]
                   [--allow-undefined SYMBOL ...] [--allow-undefined-weak HEADER] [--summary FILE]

Failures (exit status 1):
  * not a thin 64-bit little-endian arm64 MH_EXECUTE image, or the namespace is flat (ordinals would mean nothing)
  * the build platform is not iOS (or iOS Simulator with --simulator), or the minimum OS is newer than --max-minos
  * a dylib that does not exist on iOS or must never be in this app: AppKit, Cocoa, Carbon, IOKit, Rosetta ("oah"), AudioUnit
  * an undefined symbol that no dylib provides (self ordinal or dynamic lookup): at run time dyld would fail the launch
    (except the names given with --allow-undefined, and the functions that HEADER declares weak_import: the engine's, which the
    launcher-only build has none of)
  * a --require-defined symbol that is missing, or no defined symbol contains a --require-defined-contains text
"""
import argparse
import re
import struct
import sys

MH_MAGIC_64 = 0xFEEDFACF
FAT_MAGICS = (0xCAFEBABE, 0xBEBAFECA, 0xCAFEBABF, 0xBFBAFECA)
CPU_TYPE_ARM64 = 0x0100000C
MH_EXECUTE = 2
MH_TWOLEVEL = 0x80

LC_SYMTAB = 0x2
LC_LOAD_DYLIB = 0xC
LC_VERSION_MIN_IPHONEOS = 0x25
LC_LOAD_WEAK_DYLIB = 0x80000018
LC_REEXPORT_DYLIB = 0x8000001F
LC_LAZY_LOAD_DYLIB = 0x20
LC_LOAD_UPWARD_DYLIB = 0x80000023
LC_BUILD_VERSION = 0x32
DYLIB_COMMANDS = (LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB, LC_LAZY_LOAD_DYLIB, LC_LOAD_UPWARD_DYLIB)

PLATFORM_IOS = 2
PLATFORM_IOSSIMULATOR = 7

N_STAB = 0xE0
N_TYPE = 0x0E
N_UNDF = 0x00
N_EXT = 0x01
SELF_LIBRARY_ORDINAL = 0x00
DYNAMIC_LOOKUP_ORDINAL = 0xFE
EXECUTABLE_ORDINAL = 0xFF

# Dylibs that are macOS-only (AppKit and friends), a macOS host's Rosetta runtime, or headers-only frameworks on iOS.
# Matched against the framework / library name in the install path, not a substring of the whole path.
FORBIDDEN_DYLIBS = {
    "AppKit": "macOS UI framework; the iOS UI is UIKit",
    "Cocoa": "macOS umbrella framework",
    "Carbon": "macOS framework",
    "IOKit": "not available to iOS apps",
    "AudioUnit": "headers only in the iOS SDK; its symbols are in AudioToolbox",
    "libRosetta": "Rosetta does not exist on iOS (FEXCore is the ISA backend)",
    "liboah": "Rosetta runtime",
}


class MachOError(Exception):
    pass


class Image:
    def __init__(self):
        self.cputype = 0
        self.filetype = 0
        self.flags = 0
        self.platform = None  # PLATFORM_* from LC_BUILD_VERSION
        self.minos = None  # (major, minor, patch)
        self.dylibs = []  # install names, 1-based ordinal = index + 1
        self.defined = []  # names of defined external symbols
        self.undefined = []  # (name, ordinal)


def _version(v):
    return (v >> 16, (v >> 8) & 0xFF, v & 0xFF)


def _cstr(blob, off):
    end = blob.find(b"\0", off)
    return blob[off:end if end >= 0 else len(blob)].decode("utf-8", "replace")


def parse(data):
    if len(data) < 32:
        raise MachOError("file too short for a Mach-O header")
    magic = struct.unpack_from("<I", data, 0)[0]
    if magic in FAT_MAGICS:
        raise MachOError("fat (universal) binary: expected a thin arm64 image")
    if magic != MH_MAGIC_64:
        raise MachOError("not a 64-bit little-endian Mach-O (magic 0x%08x)" % magic)
    img = Image()
    _, img.cputype, _, img.filetype, ncmds, sizeofcmds, img.flags, _ = struct.unpack_from("<8I", data, 0)
    off = 32
    end = 32 + sizeofcmds
    if end > len(data):
        raise MachOError("load commands run past the end of the file")
    symtab = None
    for _ in range(ncmds):
        if off + 8 > end:
            raise MachOError("truncated load command")
        cmd, cmdsize = struct.unpack_from("<II", data, off)
        if cmdsize < 8 or off + cmdsize > end:
            raise MachOError("bad load command size %d" % cmdsize)
        if cmd in DYLIB_COMMANDS:
            name_off = struct.unpack_from("<I", data, off + 8)[0]
            img.dylibs.append(_cstr(data[off:off + cmdsize], name_off))
        elif cmd == LC_BUILD_VERSION:
            platform, minos = struct.unpack_from("<II", data, off + 8)
            img.platform, img.minos = platform, _version(minos)
        elif cmd == LC_VERSION_MIN_IPHONEOS:
            img.platform, img.minos = PLATFORM_IOS, _version(struct.unpack_from("<I", data, off + 8)[0])
        elif cmd == LC_SYMTAB:
            symtab = struct.unpack_from("<4I", data, off + 8)
        off += cmdsize
    if symtab:
        symoff, nsyms, stroff, strsize = symtab
        if symoff + nsyms * 16 > len(data) or stroff + strsize > len(data):
            raise MachOError("symbol table runs past the end of the file")
        strtab = data[stroff:stroff + strsize]
        for i in range(nsyms):
            n_strx, n_type, _n_sect, n_desc, _n_value = struct.unpack_from("<IBBHQ", data, symoff + i * 16)
            if n_type & N_STAB or not n_type & N_EXT:
                continue
            name = _cstr(strtab, n_strx)
            if n_type & N_TYPE == N_UNDF:
                img.undefined.append((name, (n_desc >> 8) & 0xFF))
            else:
                img.defined.append(name)
    return img


def _forbidden(install_name):
    base = install_name.rsplit("/", 1)[-1]
    base = base.split(".framework")[0] if ".framework" in install_name else base
    stem = base.split(".")[0] if base.startswith("lib") else base
    for key, why in FORBIDDEN_DYLIBS.items():
        if base == key or stem == key:
            return why
    return None


def check(img, simulator=False, max_minos=(18, 0), require_defined=(), require_defined_contains=(), allow_undefined=()):
    """Returns (results, imports): results is a list of (ok, text); imports maps dylib name -> number of imported symbols."""
    res = []

    def ok(cond, good, bad):
        res.append((bool(cond), good if cond else bad))

    ok(img.cputype == CPU_TYPE_ARM64, "arm64", "cputype 0x%x is not arm64" % img.cputype)
    ok(img.filetype == MH_EXECUTE, "executable image (MH_EXECUTE)", "filetype %d is not MH_EXECUTE" % img.filetype)
    ok(img.flags & MH_TWOLEVEL, "two-level namespace", "flat namespace: library ordinals are meaningless")
    want = PLATFORM_IOSSIMULATOR if simulator else PLATFORM_IOS
    ok(img.platform == want, "platform %s" % ("iOS Simulator" if simulator else "iOS"),
       "build platform is %r, expected %d (%s)" % (img.platform, want, "iOS Simulator" if simulator else "iOS"))
    if img.minos is not None:
        ok(img.minos[:2] <= tuple(max_minos), "minimum OS %d.%d" % img.minos[:2],
           "minimum OS %d.%d is newer than %d.%d" % (img.minos[0], img.minos[1], max_minos[0], max_minos[1]))
    else:
        ok(False, "", "no LC_BUILD_VERSION / LC_VERSION_MIN_IPHONEOS")

    for name in img.dylibs:
        why = _forbidden(name)
        ok(why is None, "links %s" % name, "links %s: %s" % (name, why))

    imports = {}
    allowed = set(allow_undefined)
    unresolved = []
    for name, ordinal in img.undefined:
        if ordinal in (SELF_LIBRARY_ORDINAL, DYNAMIC_LOOKUP_ORDINAL, EXECUTABLE_ORDINAL) or ordinal > len(img.dylibs):
            if name not in allowed:
                unresolved.append(name)
            continue
        lib = img.dylibs[ordinal - 1].rsplit("/", 1)[-1]
        imports[lib] = imports.get(lib, 0) + 1
    ok(not unresolved, "no unresolved symbols (%d imports from %d dylibs)" % (sum(imports.values()), len(imports)),
       "%d unresolved symbols, first: %s" % (len(unresolved), ", ".join(unresolved[:8])))

    defined = set(img.defined)
    for name in require_defined:
        ok(name in defined, "defines %s" % name, "%s is not defined" % name)
    for text in require_defined_contains:
        n = sum(1 for d in img.defined if text in d)
        ok(n > 0, "%d defined symbols contain %r" % (n, text), "no defined symbol contains %r" % text)
    return res, imports


def weak_functions(header):
    """The symbols of the functions that a C header's text declares with weak_import (ios/CMakeLists.txt reads them the same way)."""
    return ["_" + name for name in re.findall(r"(gta6rt_[a-z0-9_]+)\([^;]*weak_import", re.sub(r"//[^\n]*", "", header))]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("binary")
    ap.add_argument("--simulator", action="store_true", help="expect the iOS Simulator platform instead of iOS")
    ap.add_argument("--max-minos", default="18.0", help="newest allowed minimum OS (default 18.0)")
    ap.add_argument("--require-defined", action="append", default=[], metavar="SYMBOL")
    ap.add_argument("--require-defined-contains", action="append", default=[], metavar="TEXT")
    ap.add_argument("--allow-undefined", action="append", default=[], metavar="SYMBOL")
    ap.add_argument("--allow-undefined-weak", metavar="HEADER")
    ap.add_argument("--summary", metavar="FILE", help="append a markdown summary (for $GITHUB_STEP_SUMMARY)")
    args = ap.parse_args(argv)

    try:
        with open(args.binary, "rb") as f:
            data = f.read()
        img = parse(data)
        if args.allow_undefined_weak:
            with open(args.allow_undefined_weak, encoding="utf-8") as f:
                args.allow_undefined += weak_functions(f.read())
    except (OSError, MachOError, struct.error) as e:
        print("FAIL: %s: %s" % (args.binary, e))
        return 1
    major, minor = (int(x) for x in args.max_minos.split(".")[:2])
    res, imports = check(img, args.simulator, (major, minor), args.require_defined, args.require_defined_contains,
                         args.allow_undefined)
    for good, text in res:
        print(("ok:   " if good else "FAIL: ") + text)
    print("size %d bytes, %d defined and %d undefined external symbols" % (len(data), len(img.defined), len(img.undefined)))
    for lib, n in sorted(imports.items(), key=lambda kv: -kv[1]):
        print("  %5d from %s" % (n, lib))
    failed = [t for good, t in res if not good]
    if args.summary:
        with open(args.summary, "a") as f:
            f.write("### %s: %s\n\n" % (args.binary.rsplit("/", 1)[-1], "OK" if not failed else "%d problem(s)" % len(failed)))
            for good, text in res:
                f.write("- %s %s\n" % ("✅" if good else "❌", text))
            f.write("\n%d bytes, %d imports\n\n" % (len(data), sum(imports.values())))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
