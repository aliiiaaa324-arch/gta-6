#!/usr/bin/env python3
"""Packs the two builds of the Pocket VI app from one built bundle: the NORMAL IPA and the DEVELOPER IPA.

The two are the same binary. What tells them apart is one Info.plist key, VIADeveloperBuild (ios/App/UI/DeveloperMode.h):

  normal     VIADeveloperBuild = false. No developer options at all: no seven taps, no question for a code, no Code page, no console,
             and the Simulator launch arguments are ignored. This is the app as the source tree has it.
  developer  VIADeveloperBuild = true. The Code page, the console and the developer options behind the secret code, and "Developer
             build" under the title of the Play page. The app is called "Pocket VI Dev" on the home screen, so that the two can be told
             apart on a phone. The bundle identifier is the same (a signing profile names one), so installing one replaces the other.

The script copies the bundle twice, changes Info.plist in each copy (and nothing else), packs both as IPAs, then reads the two IPAs
back and checks them: the key and the names are as above, every other file is byte for byte the same in both, and the identifier is
the same. Pure Python (plistlib + zipfile), so it runs the same on the macOS CI runner and on a Linux box; it reads files and never
executes anything.

  make_variants.py BUNDLE.app --normal-ipa OUT.ipa --developer-ipa OUT.ipa [--developer-name NAME] [--summary FILE]

Exit status 1 when a check of the packed IPAs fails.
"""
import argparse
import hashlib
import os
import plistlib
import re
import shutil
import stat
import sys
import tempfile
import time
import zipfile

KEY = "VIADeveloperBuild"
WEBHOOK_KEY = "VIALogWebhook"  # ios/App/UI/Reports.h; from the environment, so that it is in no file of the repository
DEVELOPER_NAME = "Pocket VI Dev"  # at most 15 characters: CFBundleName is meant to be short


def load_plist(raw):
    return plistlib.loads(raw)  # reads the XML and the binary form alike


def dump_plist(original, info):
    """`info` in the format `original` was in: Xcode turns a bundle's Info.plist into the binary form, a Ninja build leaves XML."""
    fmt = plistlib.FMT_BINARY if original.startswith(b"bplist") else plistlib.FMT_XML
    return plistlib.dumps(info, fmt=fmt, sort_keys=False)


def build_keys():
    """What the environment adds to both Info.plists: the commit, and the webhook for error logs. A wrong webhook fails without being printed."""
    keys = {}
    if os.environ.get("GITHUB_SHA"):
        keys["VIACommit"] = os.environ["GITHUB_SHA"][:7]
    webhook = os.environ.get("LOG_WEBHOOK", "").strip().replace("https://discordapp.com/", "https://discord.com/")
    if webhook:
        if not re.fullmatch(r"https://discord\.com/api/webhooks/[0-9]+/[A-Za-z0-9_-]+", webhook):
            raise SystemExit("make_variants: LOG_WEBHOOK is not a Discord webhook URL")
        keys[WEBHOOK_KEY] = webhook
    return keys


def make_variant_tree(app, root, developer, developer_name):
    """Copies `app` to root/Payload/<name>.app and sets the variant's Info.plist keys there. Returns the copy's path."""
    dest = os.path.join(root, "Payload", os.path.basename(os.path.normpath(app)))
    shutil.copytree(app, dest, symlinks=True)
    path = os.path.join(dest, "Info.plist")
    with open(path, "rb") as f:
        raw = f.read()
    info = load_plist(raw)
    info[KEY] = bool(developer)
    info.update(build_keys())
    if developer:
        info["CFBundleDisplayName"] = developer_name
        info["CFBundleName"] = developer_name
    with open(path, "wb") as f:
        f.write(dump_plist(raw, info))
    return dest


def pack_ipa(root, out):
    """Payload/ of `root` as a ZIP with Payload/ at its top: what `zip -qry` made before, with the file modes kept."""
    parent = os.path.dirname(os.path.abspath(out))
    os.makedirs(parent, exist_ok=True)
    if os.path.exists(out):
        os.remove(out)
    now = time.localtime()[:6]
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for current, dirs, files in os.walk(os.path.join(root, "Payload")):
            dirs.sort()
            arc = os.path.relpath(current, root).replace(os.sep, "/")
            info = zipfile.ZipInfo(arc + "/", now)
            info.external_attr = ((stat.S_IFDIR | 0o755) << 16) | 0x10
            z.writestr(info, b"")
            for name in sorted(files):
                full = os.path.join(current, name)
                member = zipfile.ZipInfo(arc + "/" + name, now)
                member.compress_type = zipfile.ZIP_DEFLATED
                if os.path.islink(full):  # an iOS bundle is flat, so this is only for completeness
                    member.external_attr = (stat.S_IFLNK | 0o755) << 16
                    z.writestr(member, os.readlink(full))
                    continue
                mode = os.stat(full).st_mode & 0o777
                member.external_attr = (stat.S_IFREG | mode) << 16
                with open(full, "rb") as f:
                    z.writestr(member, f.read())


def read_ipa(path):
    """{member name: (bytes, unix mode)} of an IPA, refusing a name that leaves Payload/."""
    members = {}
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            name = info.filename
            if name.startswith("/") or ".." in name.split("/") or not name.startswith("Payload/"):
                raise ValueError("%s: unexpected member name %r" % (path, name))
            if info.is_dir():
                continue
            members[name] = (z.read(info), (info.external_attr >> 16) & 0o7777)
    return members


def app_dir_of(members):
    apps = {n.split("/")[1] for n in members if n.count("/") >= 2}
    if len(apps) != 1:
        raise ValueError("expected one .app in Payload/, found %s" % sorted(apps))
    return "Payload/" + apps.pop()


def verify(normal_ipa, developer_ipa, developer_name):
    """Returns (rows, problems): rows for the summary table, problems the list of what is wrong (empty when all is well)."""
    problems, rows = [], []
    normal, developer = read_ipa(normal_ipa), read_ipa(developer_ipa)
    app_n, app_d = app_dir_of(normal), app_dir_of(developer)
    if app_n != app_d:
        problems.append("the two IPAs hold different apps: %s and %s" % (app_n, app_d))
    plist_n, plist_d = app_n + "/Info.plist", app_d + "/Info.plist"
    if plist_n not in normal or plist_d not in developer:
        problems.append("Info.plist is missing from an IPA")
        return rows, problems
    info_n, info_d = load_plist(normal[plist_n][0]), load_plist(developer[plist_d][0])

    if info_n.get(KEY) is not False:
        problems.append("normal IPA: %s is %r, wanted false" % (KEY, info_n.get(KEY)))
    if info_d.get(KEY) is not True:
        problems.append("developer IPA: %s is %r, wanted true" % (KEY, info_d.get(KEY)))
    if info_d.get("CFBundleDisplayName") != developer_name or info_d.get("CFBundleName") != developer_name:
        problems.append("developer IPA: the app is not called %r" % developer_name)
    if info_n.get("CFBundleDisplayName") == developer_name:
        problems.append("normal IPA: the app carries the developer name")
    if info_n.get("CFBundleIdentifier") != info_d.get("CFBundleIdentifier"):
        problems.append("the two IPAs have different bundle identifiers")
    changed = {k for k in set(info_n) | set(info_d) if info_n.get(k) != info_d.get(k)}
    allowed = {KEY, "CFBundleDisplayName", "CFBundleName"}
    if changed - allowed:
        problems.append("Info.plist differs in more than the variant keys: %s" % sorted(changed - allowed))

    # Everything but Info.plist is the same in both: the names, the bytes and the modes.
    others_n = {n: v for n, v in normal.items() if n != plist_n}
    others_d = {n: v for n, v in developer.items() if n != plist_d}
    if set(others_n) != set(others_d):
        problems.append("the IPAs hold different files: %s" % sorted(set(others_n) ^ set(others_d))[:5])
    for name in sorted(set(others_n) & set(others_d)):
        if others_n[name] != others_d[name]:
            problems.append("%s differs between the two IPAs" % name)
    exe = info_n.get("CFBundleExecutable")
    exe_member = app_n + "/" + str(exe)
    if exe_member not in normal:
        problems.append("the executable %s is not in the IPA" % exe)
    elif not normal[exe_member][1] & 0o111:
        problems.append("the executable %s has no execute permission" % exe)

    for label, ipa, info, members in (("normal", normal_ipa, info_n, normal), ("developer", developer_ipa, info_d, developer)):
        digest = hashlib.sha256(members.get(exe_member, (b"", 0))[0]).hexdigest()[:12]
        rows.append((label, os.path.basename(ipa), os.path.getsize(ipa), info.get("CFBundleDisplayName"), info.get(KEY), digest))
    return rows, problems


def summary_text(rows, problems):
    lines = ["### The two builds of the app", "",
             "| build | file | size | app name | %s | binary sha256 |" % KEY, "|---|---|---|---|---|---|"]
    for label, name, size, app_name, flag, digest in rows:
        lines.append("| %s | %s | %.2f MiB | %s | %s | %s |" % (label, name, size / 1048576.0, app_name, str(flag).lower(), digest))
    lines.append("")
    if problems:
        lines += ["**Problems:**", ""] + ["- " + p for p in problems]
    else:
        lines.append("Same binary and files in both; only Info.plist differs (%s and the app name)." % KEY)
    return "\n".join(lines) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("bundle", help="a built Pocket VI .app")
    ap.add_argument("--normal-ipa", required=True)
    ap.add_argument("--developer-ipa", required=True)
    ap.add_argument("--developer-name", default=DEVELOPER_NAME)
    ap.add_argument("--summary", help="a file to append the Markdown table to ($GITHUB_STEP_SUMMARY)")
    args = ap.parse_args(argv)
    if not os.path.isfile(os.path.join(args.bundle, "Info.plist")):
        print("make_variants: %s has no Info.plist" % args.bundle, file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory() as tmp:
        for developer, out in ((False, args.normal_ipa), (True, args.developer_ipa)):
            root = os.path.join(tmp, "developer" if developer else "normal")
            make_variant_tree(args.bundle, root, developer, args.developer_name)
            pack_ipa(root, out)
    rows, problems = verify(args.normal_ipa, args.developer_ipa, args.developer_name)
    text = summary_text(rows, problems)
    print(text)
    if args.summary:
        with open(args.summary, "a") as f:
            f.write(text)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
