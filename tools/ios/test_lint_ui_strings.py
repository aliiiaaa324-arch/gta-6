#!/usr/bin/env python3
"""Tests of lint_ui_strings.py, and the real sources of the app."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import lint_ui_strings as lint  # noqa: E402


class FindingsTests(unittest.TestCase):
    def test_flags_percent_s_in_objc_literals(self):
        text = '[NSString stringWithFormat:@"%s%s", a, b];\n[VIaLog add:@"x %-9s y", c];\nNSLog(@"%ls", w);\n'
        self.assertEqual([n for n, _ in lint.findings(text)], [1, 2, 3])

    def test_allows_at_and_literal_percent(self):
        text = '[NSString stringWithFormat:@"%@ %d %.2f 100%% sure 50%%s", a, 1, 2.0];\n'
        self.assertEqual(lint.findings(text), [])

    def test_does_not_look_at_c_formats_or_comments(self):
        text = 'std::snprintf(buf, n, "%-9s→ %s", a, b);\n// [NSString stringWithFormat:@"%s", a]\nprintf("%s\\n", c);\n'
        self.assertEqual(lint.findings(text), [])

    def test_escaped_quote_inside_literal(self):
        self.assertEqual(len(lint.findings('x = @"say \\"hi\\" %s";\n')), 1)

    def test_command_line_exit_codes(self):
        with tempfile.TemporaryDirectory() as d:
            good, bad = os.path.join(d, "good.mm"), os.path.join(d, "bad.mm")
            for path, text in ((good, 'NSString* a = @"%@";\n'), (bad, 'NSString* a = [NSString stringWithFormat:@"%s", c];\n')):
                with open(path, "w") as f:
                    f.write(text)
            run = lambda *a: subprocess.run([sys.executable, "-I", "-B", os.path.join(HERE, "lint_ui_strings.py"), *a], capture_output=True, text=True)
            self.assertEqual(run(good).returncode, 0)
            r = run(bad)
            self.assertEqual(r.returncode, 1)
            self.assertIn("bad.mm:1:", r.stdout)


class RealSourcesTests(unittest.TestCase):
    def test_the_app_has_no_percent_s_in_nsstring_formats(self):
        found = []
        for path in lint.sources([]):
            with open(path, encoding="utf-8") as f:
                found += [(os.path.basename(path), n) for n, _ in lint.findings(f.read())]
        self.assertEqual(found, [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
