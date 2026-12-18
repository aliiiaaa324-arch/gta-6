#!/usr/bin/env python3
"""Tests of tools/ios/run_sim_tests.py with fake bundles and a fake runner (no simulator needed).

  python3 -I tools/ios/test_run_sim_tests.py
"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run_sim_tests as rt  # noqa: E402


def make_app(root, rel, name, executable=True, extra_files=()):
    d = os.path.join(root, rel, name + ".app")
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, name)
    with open(path, "w") as f:
        f.write("#!/bin/sh\n")
    os.chmod(path, 0o755 if executable else 0o644)
    for e in extra_files:
        open(os.path.join(d, e), "w").close()
    return path


class Discover(unittest.TestCase):
    def test_finds_test_programs_in_bundles(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "os", "os_test_vm")
            make_app(d, "loader", "loader_selftest")
            make_app(d, "portable", "portable_link_check")
            make_app(d, "isa/fexcore/tests", "fex_futex_test")
            make_app(d, "x", "some_probe")
            make_app(d, "x", "test_first")
            names = [n for n, _ in rt.discover(d)]
            self.assertEqual(names, sorted(["os_test_vm", "loader_selftest", "portable_link_check", "fex_futex_test",
                                            "some_probe", "test_first"]))

    def test_ignores_the_app_other_programs_and_non_executables(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "ios", "PortBeta")
            make_app(d, "ios", "PortBeta_test")  # a test is fine; the app itself is not
            make_app(d, "tools", "converter")  # not named like a test
            make_app(d, "os", "os_test_files", executable=False)
            os.makedirs(os.path.join(d, "plain_dir_test"))  # not a bundle
            open(os.path.join(d, "stray_test"), "w").close()  # not in a bundle
            self.assertEqual([n for n, _ in rt.discover(d)], ["PortBeta_test"])

    def test_name_pattern(self):
        for n in ("a_test", "a_test_b", "os_test_vm", "x_selftest", "link_check", "m_probe", "test_x", "test"):
            self.assertTrue(rt.TEST_NAME.search(n), n)
        for n in ("PortBeta", "latest", "contest_runner", "checker", "probes"):
            self.assertFalse(rt.TEST_NAME.search(n), n)


class Classify(unittest.TestCase):
    def test_classify(self):
        self.assertEqual(rt.classify(0, False), "pass")
        self.assertEqual(rt.classify(1, False), "fail")
        self.assertEqual(rt.classify(2, False), "fail")
        self.assertEqual(rt.classify(139, False), "crash")  # 128 + SIGSEGV
        self.assertEqual(rt.classify(-11, False), "crash")
        self.assertEqual(rt.classify(0, True), "timeout")
        self.assertEqual(rt.classify(-9, True), "timeout")


class RunAll(unittest.TestCase):
    def fake(self, table):
        calls = []

        def run(path, timeout):
            calls.append((path, timeout))
            return table[os.path.basename(path)]

        return run, calls

    def test_results_and_counts(self):
        with tempfile.TemporaryDirectory() as d:
            for n in ("a_test", "b_test", "c_test", "d_test", "e_test"):
                make_app(d, "m", n)
            run, calls = self.fake({
                "a_test": (0, "all good\n", False),
                "b_test": (1, "line1\nFAIL x\n", False),
                "c_test": (139, "boom\n", False),
                "d_test": (-9, "", True),
                "e_test": (0, "never run\n", False),
            })
            results = rt.run_all(rt.discover(d), run, 30, skip=["e_"])
            by = {r["name"]: r for r in results}
            self.assertEqual({k: v["status"] for k, v in by.items()},
                             {"a_test": "pass", "b_test": "fail", "c_test": "crash", "d_test": "timeout", "e_test": "skipped"})
            self.assertEqual(rt.counts(results), {"pass": 1, "fail": 1, "crash": 1, "timeout": 1, "skipped": 1})
            self.assertEqual(len(calls), 4)  # the skipped one never ran
            self.assertTrue(all(t == 30 for _, t in calls))
            self.assertIn("FAIL x", by["b_test"]["tail"])
            text = rt.format_text(results)
            self.assertIn("5 programs: 1 crash, 1 fail, 1 pass, 1 skipped, 1 timeout", text)
            self.assertIn("| FAIL x", text)
            md = rt.format_markdown(results)
            self.assertIn("1 crash, 1 fail, 1 pass, 1 skipped, 1 timeout", md)
            self.assertIn("<summary>b_test: fail</summary>", md)
            self.assertNotIn("<summary>a_test", md)  # a pass has no details

    def test_tail_keeps_the_last_lines_only(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "m", "a_test")
            out = "".join("line %d\n" % i for i in range(100)) + "\n\n"
            run, _ = self.fake({"a_test": (1, out, False)})
            r = rt.run_all(rt.discover(d), run, 5)[0]
            self.assertEqual(r["tail"].splitlines()[0], "line 86")
            self.assertEqual(r["tail"].splitlines()[-1], "line 99")

    def test_tail_also_keeps_earlier_failure_lines(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "m", "a_test")
            out = "".join("line %d\n" % i for i in range(100))
            out = out.replace("line 20\n", "FAIL x.cpp:7: got 1 wanted 2\n")
            run, _ = self.fake({"a_test": (1, out, False)})
            tail = rt.run_all(rt.discover(d), run, 5)[0]["tail"].splitlines()
            self.assertEqual(tail[0], "FAIL x.cpp:7: got 1 wanted 2")
            self.assertEqual(tail[-1], "line 99")
            self.assertIn("line 86", tail)

    def test_main_writes_summary_and_json_and_always_returns_zero(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "m", "a_test")
            make_app(d, "m", "b_test")
            run, _ = self.fake({"a_test": (0, "", False), "b_test": (3, "bad\n", False)})
            summary, js = os.path.join(d, "s.md"), os.path.join(d, "r.json")
            rc = rt.main([d, "--summary", summary, "--json", js, "--timeout", "7"], runner=run)
            self.assertEqual(rc, 0)
            with open(summary) as f:
                self.assertIn("1 fail, 1 pass", f.read())
            with open(js) as f:
                data = json.load(f)
            self.assertEqual([(r["name"], r["status"]) for r in data], [("a_test", "pass"), ("b_test", "fail")])

    def test_show_output_keeps_the_whole_output_of_named_programs_even_when_they_pass(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "m", "wall_extra_test")
            make_app(d, "m", "other_test")
            out = "".join("info line %d\n" % i for i in range(5)) + "[isa] thread_attach: thread 3 has a stack\n"
            run, _ = self.fake({"wall_extra_test": (0, out, False), "other_test": (0, out, False)})
            by = {r["name"]: r for r in rt.run_all(rt.discover(d), run, 5, show=["extra"])}
            self.assertEqual(by["wall_extra_test"]["status"], "pass")
            self.assertEqual(by["wall_extra_test"]["output"].splitlines(), ["info line %d" % i for i in range(5)])  # the noise line is gone
            self.assertNotIn("output", by["other_test"])
            text = rt.format_text(list(by.values()))
            self.assertIn("           > info line 4", text)
            self.assertEqual(text.count("info line 4"), 1)  # only the named program
            md = rt.format_markdown(list(by.values()))
            self.assertIn("<summary>wall_extra_test: pass, whole output</summary>", md)
            self.assertNotIn("other_test: pass", md)

    def test_show_output_is_capped_in_the_middle(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "m", "a_extra_test")
            out = "".join("line %d\n" % i for i in range(1000))
            run, _ = self.fake({"a_extra_test": (1, out, False)})
            r = rt.run_all(rt.discover(d), run, 5, show=["extra"])[0]
            lines = r["output"].splitlines()
            self.assertEqual(len(lines), 301)
            self.assertEqual(lines[0], "line 0")
            self.assertEqual(lines[-1], "line 999")
            self.assertIn("700 lines left out", "\n".join(lines))
            self.assertIn("   > line 999", "\n".join("   > " + l for l in lines))
            # a failing program with the output kept is shown once, as the output, not twice
            self.assertEqual(rt.format_text([r]).count("line 999"), 1)
            self.assertNotIn("<summary>a_extra_test: fail</summary>", rt.format_markdown([r]))

    def test_main_passes_show_output_through(self):
        with tempfile.TemporaryDirectory() as d:
            make_app(d, "m", "a_extra_test")
            run, _ = self.fake({"a_extra_test": (0, "found: x\n", False)})
            js = os.path.join(d, "r.json")
            self.assertEqual(rt.main([d, "--show-output", "extra", "--json", js], runner=run), 0)
            with open(js) as f:
                self.assertEqual(json.load(f)[0]["output"], "found: x")

    def test_no_programs(self):
        with tempfile.TemporaryDirectory() as d:
            run, calls = self.fake({})
            self.assertEqual(rt.main([d], runner=run), 0)
            self.assertEqual(calls, [])
            self.assertIn("none found", rt.format_markdown([]))


if __name__ == "__main__":
    unittest.main(verbosity=2)
