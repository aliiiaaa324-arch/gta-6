#!/usr/bin/env python3
"""Tests of make_variants.py: fake app bundles built in a temp dir, packed as the normal and the developer IPA, read back.

Also the contract with the app: the source Info.plist has the switch off, and the default developer name fits CFBundleName.
"""
import os
import plistlib
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_variants as mv  # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, "..", ".."))

BASE = {
    "CFBundleExecutable": "PortBeta",
    "CFBundleIdentifier": "com.portbeta.app",
    "CFBundleName": "Pocket VI",
    "CFBundleDisplayName": "Pocket VI",
    "MinimumOSVersion": "18.0",
    mv.KEY: False,
}


def make_app(root, name="PortBeta.app", info=None, binary_plist=False, extra=None):
    """A small bundle: Info.plist, an executable (mode 755), an icon, a licence in a folder. Returns its path."""
    app = os.path.join(root, name)
    os.makedirs(os.path.join(app, "Licenses"))
    info = dict(BASE if info is None else info)
    with open(os.path.join(app, "Info.plist"), "wb") as f:
        f.write(plistlib.dumps(info, fmt=plistlib.FMT_BINARY if binary_plist else plistlib.FMT_XML))
    exe = os.path.join(app, info.get("CFBundleExecutable", "PortBeta"))
    with open(exe, "wb") as f:
        f.write(b"\xcf\xfa\xed\xfe" + bytes(range(256)) * 8)  # not a real Mach-O: the script never looks inside
    os.chmod(exe, 0o755)
    with open(os.path.join(app, "AppIcon60x60@2x.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + b"icon")
    with open(os.path.join(app, "Licenses", "MoltenVK-LICENSE.txt"), "w") as f:
        f.write("licence text\n")
    for rel, data in (extra or {}).items():
        with open(os.path.join(app, rel), "wb") as f:
            f.write(data)
    return app


def run(tmp, app, **kw):
    normal = os.path.join(tmp, "out", "normal.ipa")
    developer = os.path.join(tmp, "out", "developer.ipa")
    argv = [app, "--normal-ipa", normal, "--developer-ipa", developer]
    for k, v in kw.items():
        argv += ["--" + k.replace("_", "-"), v]
    return mv.main(argv), normal, developer


def plist_in(ipa, app="PortBeta.app"):
    with zipfile.ZipFile(ipa) as z:
        raw = z.read("Payload/%s/Info.plist" % app)
    return raw, plistlib.loads(raw)


class Variants(unittest.TestCase):
    def test_xml_plist(self):
        with tempfile.TemporaryDirectory() as tmp:
            status, normal, developer = run(tmp, make_app(tmp))
            self.assertEqual(status, 0)
            raw_n, info_n = plist_in(normal)
            raw_d, info_d = plist_in(developer)
            self.assertIs(info_n[mv.KEY], False)
            self.assertIs(info_d[mv.KEY], True)
            self.assertEqual(info_n["CFBundleDisplayName"], "Pocket VI")
            self.assertEqual(info_d["CFBundleDisplayName"], mv.DEVELOPER_NAME)
            self.assertEqual(info_d["CFBundleName"], mv.DEVELOPER_NAME)
            self.assertEqual(info_n["CFBundleIdentifier"], info_d["CFBundleIdentifier"])
            self.assertTrue(raw_n.lstrip().startswith(b"<?xml") and raw_d.lstrip().startswith(b"<?xml"))

    def test_binary_plist_stays_binary(self):
        with tempfile.TemporaryDirectory() as tmp:
            status, normal, developer = run(tmp, make_app(tmp, binary_plist=True))
            self.assertEqual(status, 0)
            for ipa in (normal, developer):
                self.assertTrue(plist_in(ipa)[0].startswith(b"bplist"), ipa)

    def test_everything_but_info_plist_is_identical(self):
        with tempfile.TemporaryDirectory() as tmp:
            status, normal, developer = run(tmp, make_app(tmp))
            self.assertEqual(status, 0)
            n, d = mv.read_ipa(normal), mv.read_ipa(developer)
            self.assertEqual(sorted(n), sorted(d))
            for name in n:
                if name.endswith("/Info.plist"):
                    continue
                self.assertEqual(n[name], d[name], name)
            self.assertIn("Payload/PortBeta.app/Licenses/MoltenVK-LICENSE.txt", n)

    def test_executable_keeps_its_mode(self):
        with tempfile.TemporaryDirectory() as tmp:
            _, normal, developer = run(tmp, make_app(tmp))
            for ipa in (normal, developer):
                members = mv.read_ipa(ipa)
                self.assertTrue(members["Payload/PortBeta.app/PortBeta"][1] & 0o111, ipa)
                self.assertFalse(members["Payload/PortBeta.app/Info.plist"][1] & 0o111, ipa)

    def test_zip_layout_has_payload_at_the_top(self):
        with tempfile.TemporaryDirectory() as tmp:
            _, normal, _ = run(tmp, make_app(tmp))
            with zipfile.ZipFile(normal) as z:
                names = z.namelist()
                self.assertEqual(names[0], "Payload/")
                self.assertIn("Payload/PortBeta.app/", names)
                self.assertTrue(all(n.startswith("Payload/") for n in names))
                self.assertIsNone(z.testzip())

    def test_a_plist_without_the_key_gets_it(self):
        info = dict(BASE)
        del info[mv.KEY]
        with tempfile.TemporaryDirectory() as tmp:
            status, normal, developer = run(tmp, make_app(tmp, info=info))
            self.assertEqual(status, 0)
            self.assertIs(plist_in(normal)[1][mv.KEY], False)
            self.assertIs(plist_in(developer)[1][mv.KEY], True)

    def test_another_app_name_and_a_custom_developer_name(self):
        info = dict(BASE, CFBundleExecutable="Other")
        with tempfile.TemporaryDirectory() as tmp:
            status, normal, developer = run(tmp, make_app(tmp, name="Other.app", info=info), developer_name="Port Dev")
            self.assertEqual(status, 0)
            self.assertEqual(plist_in(developer, "Other.app")[1]["CFBundleDisplayName"], "Port Dev")
            self.assertIn("Payload/Other.app/Other", mv.read_ipa(normal))

    def test_summary_file_gets_a_table(self):
        with tempfile.TemporaryDirectory() as tmp:
            summary = os.path.join(tmp, "summary.md")
            status, _, _ = run(tmp, make_app(tmp), summary=summary)
            self.assertEqual(status, 0)
            text = open(summary).read()
            self.assertIn("| normal |", text)
            self.assertIn("| developer |", text)
            self.assertIn("Same binary and files in both", text)

    def test_a_bundle_without_info_plist_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            empty = os.path.join(tmp, "Empty.app")
            os.makedirs(empty)
            status, _, _ = run(tmp, empty)
            self.assertEqual(status, 2)


class Verification(unittest.TestCase):
    """verify() reads the finished IPAs, so it must notice a pair that is not what the script would have made."""

    def build(self, tmp):
        status, normal, developer = run(tmp, make_app(tmp))
        self.assertEqual(status, 0)
        return normal, developer

    def test_a_good_pair_has_no_problems(self):
        with tempfile.TemporaryDirectory() as tmp:
            normal, developer = self.build(tmp)
            rows, problems = mv.verify(normal, developer, mv.DEVELOPER_NAME)
            self.assertEqual(problems, [])
            self.assertEqual([r[0] for r in rows], ["normal", "developer"])
            self.assertEqual(rows[0][5], rows[1][5])  # the same binary

    def test_the_same_ipa_twice_is_caught(self):
        with tempfile.TemporaryDirectory() as tmp:
            normal, _ = self.build(tmp)
            _, problems = mv.verify(normal, normal, mv.DEVELOPER_NAME)
            self.assertTrue(any("developer IPA" in p for p in problems), problems)

    def test_swapped_ipas_are_caught(self):
        with tempfile.TemporaryDirectory() as tmp:
            normal, developer = self.build(tmp)
            _, problems = mv.verify(developer, normal, mv.DEVELOPER_NAME)
            self.assertTrue(any("normal IPA" in p for p in problems), problems)
            self.assertTrue(any("developer IPA" in p for p in problems), problems)

    def test_a_different_binary_is_caught(self):
        with tempfile.TemporaryDirectory() as tmp:
            normal, developer = self.build(tmp)
            other = os.path.join(tmp, "other")
            app = make_app(other)
            with open(os.path.join(app, "PortBeta"), "ab") as f:
                f.write(b"changed")
            out = os.path.join(tmp, "other-developer.ipa")
            root = os.path.join(tmp, "root")
            mv.make_variant_tree(app, root, True, mv.DEVELOPER_NAME)
            mv.pack_ipa(root, out)
            _, problems = mv.verify(normal, out, mv.DEVELOPER_NAME)
            self.assertTrue(any("PortBeta differs" in p for p in problems), problems)

    def test_an_extra_changed_key_is_caught(self):
        with tempfile.TemporaryDirectory() as tmp:
            normal, _ = self.build(tmp)
            other = os.path.join(tmp, "other")
            app = make_app(other, info=dict(BASE, CFBundleIdentifier="com.example.other"))
            root = os.path.join(tmp, "root")
            mv.make_variant_tree(app, root, True, mv.DEVELOPER_NAME)
            out = os.path.join(tmp, "other-developer.ipa")
            mv.pack_ipa(root, out)
            _, problems = mv.verify(normal, out, mv.DEVELOPER_NAME)
            self.assertTrue(any("bundle identifiers" in p for p in problems), problems)

    def test_a_member_outside_payload_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = os.path.join(tmp, "bad.ipa")
            with zipfile.ZipFile(bad, "w") as z:
                z.writestr("Payload/X.app/Info.plist", b"")
                z.writestr("Payload/../evil", b"x")
            with self.assertRaises(ValueError):
                mv.read_ipa(bad)
            with zipfile.ZipFile(bad, "w") as z:
                z.writestr("/abs/path", b"x")
            with self.assertRaises(ValueError):
                mv.read_ipa(bad)


class SourceContract(unittest.TestCase):
    def test_source_plist_is_the_normal_build(self):
        with open(os.path.join(REPO, "ios", "App", "Info.plist"), "rb") as f:
            info = plistlib.load(f)
        self.assertIs(info.get(mv.KEY), False)

    def test_default_developer_name_fits_cfbundlename(self):
        self.assertLessEqual(len(mv.DEVELOPER_NAME), 15)
        self.assertNotEqual(mv.DEVELOPER_NAME, BASE["CFBundleName"])

    def test_the_app_reads_the_same_key(self):
        with open(os.path.join(REPO, "ios", "App", "UI", "DeveloperMode.mm"), encoding="utf-8") as f:
            self.assertIn('@"%s"' % mv.KEY, f.read())

    def test_webhook_for_error_logs(self):
        with open(os.path.join(REPO, "ios", "App", "UI", "Reports.mm"), encoding="utf-8") as f:
            self.assertIn('@"%s"' % mv.WEBHOOK_KEY, f.read())
        good = "https://discord.com/api/webhooks/123/ab-C_9"
        for value, wanted in (("", None), (good + "\n", good), (good.replace("discord.com", "discordapp.com"), good)):
            with tempfile.TemporaryDirectory() as tmp, mock.patch.dict(os.environ, {"LOG_WEBHOOK": value}):
                status, normal, developer = run(tmp, make_app(tmp))
                self.assertEqual(status, 0)
                for ipa in (normal, developer):
                    self.assertEqual(plist_in(ipa)[1].get(mv.WEBHOOK_KEY), wanted)
        with mock.patch.dict(os.environ, {"LOG_WEBHOOK": "https://example.org/secret"}):
            with self.assertRaises(SystemExit) as failed:
                mv.build_keys()
        self.assertNotIn("secret", str(failed.exception))


if __name__ == "__main__":
    unittest.main(verbosity=1)
