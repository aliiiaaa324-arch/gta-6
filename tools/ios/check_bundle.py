#!/usr/bin/env python3
"""Check the identity of the app: its name, bundle id and executable, and that the icon files Info.plist names are in the bundle.

Pure Python (plistlib + a PNG header reader), so it runs the same on the macOS CI runner and on a Linux box. It reads files,
nothing more, and never executes anything.

  check_bundle.py BUNDLE.app [--summary FILE]      a built app: Info.plist, CFBundleIcons, the icon PNGs next to the executable
  check_bundle.py --source ios/App [--summary FILE] the sources (Info.plist + Resources/), before anything is built

Failures (exit status 1):
  * CFBundleDisplayName or CFBundleName is not the name of ios/App/AppName.h
  * any Info.plist string still holds a build-setting placeholder, $(...) or ${...}: Xcode expands those, a Ninja or Makefile
    build does not, and an app whose CFBundleExecutable is "$(EXECUTABLE_NAME)" cannot be installed
  * CFBundleExecutable is not a file of the bundle (built bundles only), or CFBundleIdentifier is not a reverse-DNS name
  * MinimumOSVersion is missing or not a version number (Xcode adds it; a Ninja build only has what Info.plist holds, and the signing
    tools read it)
  * CFBundleIcons / CFBundlePrimaryIcon / CFBundleIconFiles is missing or empty
  * an icon file named there has no "@2x" (120 px) or "@3x" (180 px) PNG, or one is the wrong size, or one has an alpha channel
    (iOS rejects transparent app icons; a PNG that Xcode converted to its own optimized format cannot be judged and is noted)
"""
import argparse
import os
import plistlib
import re
import struct
import sys


def app_name():
    """VIA_APP_NAME of ios/App/AppName.h, the one place where the app's name is written."""
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "ios", "App", "AppName.h"), encoding="utf-8") as f:
        return re.search(r'^#define VIA_APP_NAME "([^"]+)"$', f.read(), re.M).group(1)


APP_NAME = app_name()
ICON_PX = {"@2x": 120, "@3x": 180}  # a 60 pt iPhone icon at 2x and 3x
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
IDENTIFIER = re.compile(r"^[A-Za-z0-9][A-Za-z0-9-]*(\.[A-Za-z0-9-]+)+$")
VERSION = re.compile(r"^[0-9]+(\.[0-9]+){1,2}$")


class PngInfo:
    def __init__(self, width, height, colour_type, optimized, has_trns):
        self.width, self.height, self.colour_type = width, height, colour_type
        self.optimized = optimized  # Apple's CgBI flavour (always BGRA on disk): opacity cannot be read from the header
        self.has_alpha = colour_type in (4, 6) or has_trns


def read_png(path):
    """Header facts of a PNG, read chunk by chunk up to the first IDAT. Raises ValueError for anything that is not a PNG."""
    with open(path, "rb") as f:
        if f.read(8) != PNG_MAGIC:
            raise ValueError("not a PNG")
        ihdr, optimized, has_trns = None, False, False
        while True:
            head = f.read(8)
            if len(head) < 8:
                raise ValueError("truncated PNG")
            length, kind = struct.unpack(">I4s", head)
            if kind == b"IDAT":
                break
            body = f.read(length)
            if len(body) < length or len(f.read(4)) < 4:  # the chunk body and its CRC must be there
                raise ValueError("truncated PNG")
            if kind == b"CgBI":
                optimized = True
            elif kind == b"IHDR":
                if len(body) != 13:
                    raise ValueError("bad IHDR")
                ihdr = struct.unpack(">IIBBBBB", body)
            elif kind == b"tRNS":
                has_trns = True
        if ihdr is None:
            raise ValueError("no IHDR before the image data")
        return PngInfo(ihdr[0], ihdr[1], ihdr[3], optimized, has_trns)


def check_icon_file(path, px):
    """(ok, text) for one icon PNG that must be px x px and opaque."""
    name = os.path.basename(path)
    if not os.path.isfile(path):
        return False, "%s is missing" % name
    try:
        info = read_png(path)
    except (OSError, ValueError, struct.error) as e:
        return False, "%s: %s" % (name, e)
    if (info.width, info.height) != (px, px):
        return False, "%s is %dx%d, expected %dx%d" % (name, info.width, info.height, px, px)
    if info.optimized:
        return True, "%s: %dx%d (Xcode-optimized PNG, opacity not checked)" % (name, px, px)
    if info.has_alpha:
        return False, "%s has an alpha channel; iOS wants an opaque app icon" % name
    return True, "%s: %dx%d, opaque" % (name, px, px)


def icon_names(plist):
    """The CFBundleIconFiles entries, or None when the key path is missing or empty."""
    try:
        names = plist["CFBundleIcons"]["CFBundlePrimaryIcon"]["CFBundleIconFiles"]
    except (KeyError, TypeError):
        return None
    if not isinstance(names, list) or not names or not all(isinstance(n, str) and n for n in names):
        return None
    return names


def placeholders(value, path="Info.plist"):
    """'path = value' for every string in the plist that still holds a build-setting placeholder, $(...) or ${...}."""
    found = []
    if isinstance(value, str):
        if "$(" in value or "${" in value:
            found.append("%s = %r" % (path, value))
    elif isinstance(value, dict):
        for k, v in value.items():
            found += placeholders(v, "%s/%s" % (path, k))
    elif isinstance(value, list):
        for i, v in enumerate(value):
            found += placeholders(v, "%s[%d]" % (path, i))
    return found


def check_plist(plist_path, icon_dir, bundle_dir=None):
    """Results [(ok, text)] for an Info.plist, the folder its icon files should be in, and (built bundles) the bundle itself."""
    res = []
    try:
        with open(plist_path, "rb") as f:
            plist = plistlib.load(f)
    except (OSError, plistlib.InvalidFileException, ValueError) as e:
        return [(False, "Info.plist cannot be read: %s" % e)]
    for key in ("CFBundleDisplayName", "CFBundleName"):
        v = plist.get(key)
        res.append((v == APP_NAME, "%s is %r%s" % (key, v, "" if v == APP_NAME else ", expected %r" % APP_NAME)))
    holes = placeholders(plist)
    if holes:
        res.append((False, "Info.plist has unexpanded placeholders (Xcode expands them, a Ninja or Makefile build does not): %s"
                    % "; ".join(holes[:4])))
    else:
        res.append((True, "Info.plist has no unexpanded placeholders"))
    exe = plist.get("CFBundleExecutable")
    if not isinstance(exe, str) or not exe:
        res.append((False, "CFBundleExecutable is missing"))
    elif bundle_dir is None:
        res.append((True, "CFBundleExecutable: %s" % exe))
    else:
        there = os.path.isfile(os.path.join(bundle_dir, exe))
        res.append((there, "CFBundleExecutable %r %s" % (exe, "is a file of the bundle" if there else "is not a file of the bundle")))
    ident = plist.get("CFBundleIdentifier")
    good_id = isinstance(ident, str) and IDENTIFIER.match(ident) is not None
    res.append((good_id, "CFBundleIdentifier is %r%s" % (ident, "" if good_id else ", not a reverse-DNS identifier")))
    minimum = plist.get("MinimumOSVersion")
    good_min = isinstance(minimum, str) and VERSION.match(minimum) is not None
    res.append((good_min, "MinimumOSVersion is %r%s" % (minimum, "" if good_min else ", expected a version such as '18.0'")))
    names = icon_names(plist)
    if names is None:
        res.append((False, "Info.plist has no CFBundleIcons / CFBundlePrimaryIcon / CFBundleIconFiles"))
        return res
    res.append((True, "CFBundleIconFiles: %s" % ", ".join(names)))
    for n in names:
        for suffix, px in ICON_PX.items():
            res.append(check_icon_file(os.path.join(icon_dir, "%s%s.png" % (n, suffix)), px))
    return res


def check_frame_test(bundle_dir):
    """What the frame test of the app runs (ios/App/UI/FrameTestScreen.h)."""
    there = [(os.path.isfile(os.path.join(bundle_dir, "FrameTest", *name.split("/"))), "FrameTest/" + name)
             for name in ("test_title.exe", "shaders/apple/spirv/index.json", "shaders/apple/metal/runs/main/manifest.tsv")]
    return [(ok, name + (" is there" if ok else " is missing")) for ok, name in there]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("path", help="the .app bundle (or, with --source, the ios/App folder)")
    ap.add_argument("--source", action="store_true", help="check the sources instead of a built bundle")
    ap.add_argument("--summary", metavar="FILE", help="append a markdown summary (for $GITHUB_STEP_SUMMARY)")
    args = ap.parse_args()
    if args.source:
        res = check_plist(os.path.join(args.path, "Info.plist"), os.path.join(args.path, "Resources"))
        title = "App sources"
    else:
        res = check_plist(os.path.join(args.path, "Info.plist"), args.path, bundle_dir=args.path) + check_frame_test(args.path)
        title = os.path.basename(os.path.normpath(args.path))
    for good, text in res:
        print(("ok:   " if good else "FAIL: ") + text)
    failed = [t for good, t in res if not good]
    if args.summary:
        with open(args.summary, "a", encoding="utf-8") as f:
            f.write("### %s name and icon: %s\n\n" % (title, "OK" if not failed else "%d problem(s)" % len(failed)))
            for good, text in res:
                f.write("- %s %s\n" % ("✅" if good else "❌", text))
            f.write("\n")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
