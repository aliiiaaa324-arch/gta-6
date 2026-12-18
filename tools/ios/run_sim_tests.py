#!/usr/bin/env python3
"""Runs the engine's test programs, built for the iOS Simulator, inside a booted simulator and prints what happened.

  run_sim_tests.py BUILD_DIR --udid UDID [--timeout 120] [--skip NAME ...] [--show-output NAME ...] [--summary FILE] [--json FILE] [--codesign]

A test program is an executable inside a *.app bundle of BUILD_DIR whose name looks like a test (..._test, ..._selftest,
..._check, ..._probe, test_...). Each one is started with `xcrun simctl spawn UDID PATH`, so it runs as a process of the
simulator runtime (the iOS SDK build of the code, executed), with a time limit. Every program gets one of:

  pass      exit status 0
  fail      a non-zero exit status
  crash     ended by a signal (status above 128 or negative)
  timeout   still running after --timeout seconds (it is killed)
  skipped   named with --skip (needs a GPU window, a game package, ...)

A program whose name contains a --show-output TEXT has its whole output printed (up to 300 lines) even when it passes: for the programs
that report what happened step by step (xs_wall_test lists every call it makes into the proxies and what reached the fakes).
A longer output is cut in the middle, but the lines of the omitted part that report a failed check ("FAIL ..." or "N checks, M failed")
are kept, because stderr comes after stdout and the line that names the failed check would otherwise be the one that is hidden.

The exit status of this script is 0 whatever the results are: the table is the product (CI marks the job informational).
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

TEST_NAME = re.compile(r"(^|_)(test|selftest|check|probe)(_|$)|_test$")


def discover(build_dir):
    """(name, path) of every test program under *.app bundles, sorted by name. The app named PortBeta is never a test."""
    found = []
    for root, dirs, files in os.walk(build_dir):
        base = os.path.basename(root)
        if not base.endswith(".app"):
            continue
        dirs[:] = []  # a bundle is flat on iOS; nothing to look for deeper
        name = base[: -len(".app")]
        path = os.path.join(root, name)
        if name != "PortBeta" and TEST_NAME.search(name) and os.path.isfile(path) and os.access(path, os.X_OK):
            found.append((name, path))
    return sorted(found)


def classify(rc, timed_out):
    if timed_out:
        return "timeout"
    if rc == 0:
        return "pass"
    if rc < 0 or rc > 128:
        return "crash"
    return "fail"


def simctl_runner(udid, codesign=False):
    def run(path, timeout):
        if codesign:
            subprocess.run(["codesign", "--force", "--sign", "-", path], capture_output=True)
        try:
            p = subprocess.run(["xcrun", "simctl", "spawn", udid, path], capture_output=True, timeout=timeout)
            return p.returncode, (p.stdout + p.stderr).decode("utf-8", "replace"), False
        except subprocess.TimeoutExpired as e:
            return -9, ((e.stdout or b"") + (e.stderr or b"")).decode("utf-8", "replace"), True

    return run


_NOISE = re.compile(r"\[isa\] thread_attach: thread \d+ has a")  # one line per thread of the concurrency tests
_FAIL_WORDS = re.compile(r"FAIL|fail|assert|Assert|error|ERROR|wanted|expected|mismatch|abort|Abort|fatal|Fatal")


def summarize_output(lines, head=18, last=14):
    """The last `last` lines, preceded by up to `head` earlier lines that look like a failure (the reason is often not at the end)."""
    lines = [l for l in lines if not _NOISE.search(l)]
    tail = lines[-last:]
    earlier = [l for l in lines[:-last] if _FAIL_WORDS.search(l)][:head]
    if not earlier:
        return "\n".join(tail)
    return "\n".join(earlier + ["   ..."] + tail)


# A line that reports a failed check (the wall test prints "FAIL <what>" and ends with "N checks, M failed").
_FAILED_CHECK = re.compile(r"^\s*(FAIL|not ok)\b|\b\d+ checks?, \d+ failed\b")


def capped_output(lines, limit=300, keep_failed=60):
    """All the lines (noise removed), or the first and last limit/2 with a marker between when there are more.

    The runner puts a program's stderr after its stdout, so the line that names a failed check sits in the middle of a long
    output and the cap would hide exactly the line that matters. The omitted part is searched for those lines and up to
    `keep_failed` of them are kept, in order, right after the marker (a program with nothing to report gets the same output as before).
    """
    lines = [l for l in lines if not _NOISE.search(l)]
    if len(lines) <= limit:
        return "\n".join(lines)
    half = limit // 2
    middle = lines[half:len(lines) - half]
    kept = [l for l in middle if _FAILED_CHECK.search(l)]
    if not kept:
        return "\n".join(lines[:half] + ["   ... (%d lines left out)" % len(middle)] + lines[len(lines) - half:])
    shown = kept[:keep_failed]
    marker = "   ... (%d lines left out; the %d that report a failed check or the count of checks follow" % (len(middle), len(kept))
    marker += ")" if len(shown) == len(kept) else ", the first %d)" % len(shown)
    return "\n".join(lines[:half] + [marker] + shown + ["   ... (end of the part left out)"] + lines[len(lines) - half:])


def run_all(tests, runner, timeout, skip=(), show=()):
    results = []
    for name, path in tests:
        if any(s in name for s in skip):
            results.append({"name": name, "status": "skipped", "seconds": 0.0, "tail": ""})
            continue
        t0 = time.time()
        rc, out, timed_out = runner(path, timeout)
        lines = [l for l in out.splitlines() if l.strip()]
        status = classify(rc, timed_out)
        # A crash shows where the program stopped: keep much more of the end.
        result = {"name": name, "status": status, "seconds": round(time.time() - t0, 2), "rc": rc,
                  "tail": summarize_output(lines, last=40 if status == "crash" else 14)}
        if any(s in name for s in show):
            result["output"] = capped_output(lines)
        results.append(result)
    return results


def counts(results):
    c = {}
    for r in results:
        c[r["status"]] = c.get(r["status"], 0) + 1
    return c


def format_text(results):
    out = []
    for r in results:
        out.append("%-8s %-44s %6.1fs" % (r["status"].upper(), r["name"], r["seconds"]))
        if r.get("output"):
            out.extend("           > " + l for l in r["output"].splitlines())
        elif r["status"] not in ("pass", "skipped") and r["tail"]:
            out.extend("           | " + l for l in r["tail"].splitlines())
    c = counts(results)
    out.append("")
    out.append("%d programs: %s" % (len(results), ", ".join("%d %s" % (n, s) for s, n in sorted(c.items())) or "none"))
    return "\n".join(out)


def format_markdown(results):
    c = counts(results)
    head = "### iOS Simulator test programs: %s\n\n" % (", ".join("%d %s" % (n, s) for s, n in sorted(c.items())) or "none found")
    icon = {"pass": "✅", "fail": "❌", "crash": "💥", "timeout": "⏱", "skipped": "⏭"}
    rows = ["| | program | status | seconds |", "|---|---|---|---|"]
    for r in results:
        rows.append("| %s | %s | %s | %.1f |" % (icon.get(r["status"], "?"), r["name"], r["status"], r["seconds"]))
    bad = [r for r in results if r["status"] in ("fail", "crash", "timeout") and r["tail"] and not r.get("output")]
    body = "\n".join(rows) + "\n"
    for r in bad:
        body += "\n<details><summary>%s: %s</summary>\n\n```\n%s\n```\n</details>\n" % (r["name"], r["status"], r["tail"])
    for r in results:
        if r.get("output"):
            body += "\n<details><summary>%s: %s, whole output</summary>\n\n```\n%s\n```\n</details>\n" % (r["name"], r["status"], r["output"])
    return head + body


def main(argv=None, runner=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build_dir")
    ap.add_argument("--udid", help="the booted simulator (required unless a runner is injected)")
    ap.add_argument("--timeout", type=float, default=120.0)
    ap.add_argument("--skip", action="append", default=[], metavar="TEXT", help="skip programs whose name contains TEXT")
    ap.add_argument("--show-output", action="append", default=[], metavar="TEXT",
                    help="print the whole output of programs whose name contains TEXT, even when they pass")
    ap.add_argument("--summary", metavar="FILE", help="append a markdown summary (for $GITHUB_STEP_SUMMARY)")
    ap.add_argument("--json", metavar="FILE")
    ap.add_argument("--codesign", action="store_true", help="ad-hoc sign each program before it runs")
    args = ap.parse_args(argv)
    if runner is None:
        if not args.udid:
            ap.error("--udid is required")
        runner = simctl_runner(args.udid, args.codesign)
    tests = discover(args.build_dir)
    results = run_all(tests, runner, args.timeout, args.skip, args.show_output)
    print(format_text(results))
    if args.summary:
        with open(args.summary, "a") as f:
            f.write(format_markdown(results) + "\n")
    if args.json:
        with open(args.json, "w") as f:
            json.dump(results, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
