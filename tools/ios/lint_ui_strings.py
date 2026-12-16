#!/usr/bin/env python3
"""Lint for the app's Objective-C++ sources: no %s inside an NSString format.

NSString's %s reads a C string in the system's legacy (MacRoman) encoding, not UTF-8: "→" came out as ",Üí" on screen, and a folder
name in Arabic would be garbled in the log. Convert with [NSString stringWithUTF8String:] and use %@ instead.
Plain C formats (snprintf, printf, fprintf) are not Objective-C literals and are not looked at.

  lint_ui_strings.py [FILE-OR-DIR ...]      (default: ios/App)
Exit status 1 when a literal @"...%s..." is found.
"""
import os
import re
import sys

# An Objective-C string literal: @"...", with \" escapes inside. A %s that is not a literal percent ("%%s").
LITERAL = re.compile(r'@"((?:[^"\\]|\\.)*)"')
PERCENT_S = re.compile(r'(?<!%)(?:%%)*%[-+ #0-9.*]*l?s')


def findings(text):
    """[(line number, literal)] of every Objective-C literal that contains %s."""
    out = []
    for no, line in enumerate(text.splitlines(), 1):
        if line.lstrip().startswith("//"):
            continue
        for m in LITERAL.finditer(line):
            if PERCENT_S.search(m.group(1)):
                out.append((no, m.group(0)))
    return out


def sources(args):
    for a in args or [os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "ios", "App")]:
        if os.path.isfile(a):
            yield a
            continue
        for root, _, files in os.walk(a):
            for f in sorted(files):
                if f.endswith((".mm", ".m")):
                    yield os.path.join(root, f)


def main(argv):
    bad = 0
    for path in sources(argv[1:]):
        with open(path, encoding="utf-8") as f:
            for no, lit in findings(f.read()):
                print("%s:%d: %%s in an NSString format (use %%@ with stringWithUTF8String:): %s" % (os.path.normpath(path), no, lit))
                bad += 1
    print("lint_ui_strings: %s" % ("OK" if not bad else "%d problem(s)" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
