// Host test of DevTests.cpp: the rules of the developer suite's runner. What it must do is what makes the suite useful on a phone:
// a check that ends the app is remembered and not repeated by itself, the finished checks of a run that was cut short survive, an
// exception is one failed check and not the end, and the report says plainly what happened.
#include "../DevTests.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

using namespace via::app::dev;

static int g_checks = 0;
static std::vector<std::string> g_failures;
#define CHECK(c) do { ++g_checks; if (!(c)) g_failures.push_back("line " + std::to_string(__LINE__) + ": " #c); } while (0)

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

static std::string slurp(const std::string& path) {
    std::string out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    char b[4096];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
    std::fclose(f);
    return out;
}

static bool exists(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

static Case make(const char* id, Result r, int* runs = nullptr) {
    Case c;
    c.id = id;
    c.group = "G";
    c.title = std::string("check ") + id;
    c.run = [r, runs] {
        if (runs) ++*runs;
        return r;
    };
    return c;
}

int main() {
    const char* base = std::getenv("TMPDIR");
    std::string tmpl_s = std::string(base && *base ? base : "/tmp");
    if (tmpl_s.back() != '/') tmpl_s += '/';
    tmpl_s += "dev_tests_test_XXXXXX";
    std::vector<char> tmpl_buf(tmpl_s.begin(), tmpl_s.end());
    tmpl_buf.push_back('\0');
    if (!mkdtemp(tmpl_buf.data())) return 2;
    const std::string root = tmpl_buf.data();
    int dir_count = 0;
    auto fresh_dir = [&] {
        const std::string d = root + "/s" + std::to_string(++dir_count);
        ::mkdir(d.c_str(), 0755);
        return d;
    };

    // ---- names, counts, small helpers
    CHECK(std::string(verdict_name(Verdict::Pass)) == "pass");
    CHECK(std::string(verdict_name(Verdict::Fail)) == "FAIL");
    CHECK(std::string(verdict_name(Verdict::Skip)) == "skip");
    CHECK(std::string(verdict_name(Verdict::Info)) == "info");
    CHECK(first_line("one\ntwo") == "one" && first_line("one") == "one" && first_line("").empty());
    {
        std::vector<Outcome> o(5);
        o[0].verdict = Verdict::Pass;
        o[1].verdict = Verdict::Pass;
        o[2].verdict = Verdict::Fail;
        o[3].verdict = Verdict::Skip;
        o[4].verdict = Verdict::Info;
        const Counts c = count(o);
        CHECK(c.pass == 2 && c.fail == 1 && c.skip == 1 && c.info == 1 && c.total() == 5);
        CHECK(format_counts(c) == "2 pass, 1 FAIL, 1 skip, 1 info");
    }

    // ---- the list is validated
    CHECK(validate_cases({make("a.x", pass("ok")), make("a.y", pass("ok"))}).empty());
    CHECK(has(validate_cases({make("a.x", pass("")), make("a.x", pass(""))}), "a.x"));
    CHECK(has(validate_cases({make("", pass(""))}), "no id"));
    {
        Case no_fn = make("a.nofn", pass(""));
        no_fn.run = nullptr;
        CHECK(has(validate_cases({no_fn}), "no function"));
        Case tab = make("a.tab", pass(""));
        tab.title = "has\ttab";
        CHECK(has(validate_cases({tab}), "tab"));
    }

    // ---- a run without a state directory: results in order, timing, exceptions are a failed check
    {
        int runs = 0;
        std::vector<Case> cases = {make("a.pass", pass("fine"), &runs), make("a.fail", fail("broken\nmore"), &runs),
                                   make("a.skip", skip("no GPU"), &runs), make("a.info", info("12 MB/s"), &runs)};
        Case thrower = make("a.throw", pass(""));
        thrower.run = []() -> Result { throw std::runtime_error("boom"); };
        cases.push_back(thrower);
        Case odd = make("a.odd", pass(""));
        odd.run = []() -> Result { throw 42; };
        cases.push_back(odd);
        cases.push_back(make("a.after", pass("still runs"), &runs));
        const std::vector<Outcome> out = run_suite(cases, {});
        CHECK(out.size() == 7 && runs == 5);
        CHECK(out[0].verdict == Verdict::Pass && out[0].detail == "fine" && out[0].group == "G" && out[0].title == "check a.pass");
        CHECK(out[1].verdict == Verdict::Fail && out[1].detail == "broken\nmore");
        CHECK(out[2].verdict == Verdict::Skip && out[3].verdict == Verdict::Info);
        CHECK(out[4].verdict == Verdict::Fail && has(out[4].detail, "boom"));
        CHECK(out[5].verdict == Verdict::Fail && has(out[5].detail, "not an exception"));
        CHECK(out[6].verdict == Verdict::Pass);
        CHECK(out[0].millis >= 0 && !out[0].ended_app);
        const Counts c = count(out);
        CHECK(c.pass == 2 && c.fail == 3 && c.skip == 1 && c.info == 1);
    }

    // ---- progress callbacks and cancelling
    {
        std::vector<std::string> before, after;
        int polls = 0;
        RunOptions opt;
        opt.before = [&](size_t i, size_t n, const Case& c) { before.push_back(std::to_string(i) + "/" + std::to_string(n) + ":" + c.id); };
        opt.after = [&](size_t i, const Outcome& o) { after.push_back(std::to_string(i) + ":" + o.id + ":" + verdict_name(o.verdict)); };
        opt.cancelled = [&] { return ++polls > 2; };  // allows two checks, stops before the third
        const std::vector<Outcome> out = run_suite({make("c.a", pass("")), make("c.b", fail("")), make("c.c", pass(""))}, opt);
        CHECK(out.size() == 2);
        CHECK(before.size() == 2 && before[0] == "0/3:c.a" && before[1] == "1/3:c.b");
        CHECK(after.size() == 2 && after[0] == "0:c.a:pass" && after[1] == "1:c.b:FAIL");
    }

    // ---- the mark: set while a check runs, gone when it returned
    {
        const std::string dir = fresh_dir();
        bool marked_inside = false;
        std::string inside_id;
        Case c = make("m.inside", pass("done"));
        c.run = [&] {
            inside_id = slurp(dir + "/devtests.running");
            marked_inside = true;
            return pass("done");
        };
        RunOptions opt;
        opt.state_dir = dir;
        const std::vector<Outcome> out = run_suite({c}, opt);
        CHECK(marked_inside && inside_id == "m.inside");
        CHECK(!exists(dir + "/devtests.running"));
        CHECK(out.size() == 1 && out[0].verdict == Verdict::Pass);
        CHECK(ended_cases(dir).empty());
    }

    // ---- a check that ends the app: its mark stays, the next run lists it, reports it and does not run it
    {
        const std::string dir = fresh_dir();
        // The run that was cut short: the app ended inside "e.crash" after "e.first" finished. These are the files such a run leaves.
        FILE* f = std::fopen((dir + "/devtests.running").c_str(), "wb");
        std::fputs("e.crash", f);
        std::fclose(f);
        f = std::fopen((dir + "/devtests.partial").c_str(), "wb");
        std::fputs("e.first\tG\tfirst check\tpass\t2500\t0\tfine\\nwith a second line\\tand a tab and a back\\\\slash\n", f);
        std::fputs("e.cut\tG\tcut", f);  // the run ended in the middle of writing this line
        std::fclose(f);

        // before any new run, the app can already tell
        const std::vector<std::string> ended = ended_cases(dir);
        CHECK(ended.size() == 1 && ended[0] == "e.crash");
        CHECK(!exists(dir + "/devtests.running"));  // adopted into the list
        const std::vector<Outcome> partial = load_partial(dir);
        CHECK(partial.size() == 1);  // the half line is ignored
        if (partial.size() == 1) {
            CHECK(partial[0].id == "e.first" && partial[0].group == "G" && partial[0].title == "first check");
            CHECK(partial[0].verdict == Verdict::Pass && partial[0].millis == 2.5 && !partial[0].ended_app);
            CHECK(partial[0].detail == "fine\nwith a second line\tand a tab and a back\\slash");
        }

        int crash_runs = 0, other_runs = 0;
        RunOptions opt;
        opt.state_dir = dir;
        std::vector<Case> cases = {make("e.first", pass("again"), &other_runs), make("e.crash", pass("it survived"), &crash_runs),
                                   make("e.last", pass("ok"), &other_runs)};
        std::vector<Outcome> out = run_suite(cases, opt);
        CHECK(crash_runs == 0 && other_runs == 2 && out.size() == 3);
        CHECK(out[1].id == "e.crash" && out[1].verdict == Verdict::Fail && out[1].ended_app && has(out[1].detail, "ended"));
        CHECK(out[0].verdict == Verdict::Pass && out[2].verdict == Verdict::Pass);
        CHECK(ended_cases(dir).size() == 1);  // still on the list: only a retry takes it off
        const std::string text = format_report("Header line", out, ended_cases(dir));
        CHECK(has(text, "Header line") && has(text, "[FAIL] e.crash") && has(text, "not run") && has(text, "Ended the app in an earlier run: e.crash"));
        CHECK(has(text, "Result: 2 pass, 1 FAIL, 0 skip, 0 info"));
        // the partial file of the new run holds the three results (a new run starts a new list)
        CHECK(load_partial(dir).size() == 3);

        // retry: it runs; when it returns it leaves the list
        opt.retry_ended = true;
        out = run_suite(cases, opt);
        CHECK(crash_runs == 1 && out[1].verdict == Verdict::Pass && !out[1].ended_app && out[1].detail == "it survived");
        CHECK(ended_cases(dir).empty());

        // forget_ended: one id, then all
        FILE* g = std::fopen((dir + "/devtests.ended").c_str(), "wb");
        std::fputs("x.one\nx.two\nx.three\n", g);
        std::fclose(g);
        forget_ended(dir, "x.two");
        CHECK(ended_cases(dir) == std::vector<std::string>({"x.one", "x.three"}));
        forget_ended(dir);
        CHECK(ended_cases(dir).empty() && !exists(dir + "/devtests.ended"));
    }

    // ---- a mark of a check that is not in the list any more stays on the list (the report shows it) and breaks nothing
    {
        const std::string dir = fresh_dir();
        FILE* f = std::fopen((dir + "/devtests.running").c_str(), "wb");
        std::fputs("gone.check", f);
        std::fclose(f);
        RunOptions opt;
        opt.state_dir = dir;
        const std::vector<Outcome> out = run_suite({make("n.a", pass("ok"))}, opt);
        CHECK(out.size() == 1 && out[0].verdict == Verdict::Pass);
        CHECK(ended_cases(dir) == std::vector<std::string>({"gone.check"}));
    }

    // ---- a mark twice for the same check is one entry
    {
        const std::string dir = fresh_dir();
        FILE* f = std::fopen((dir + "/devtests.ended").c_str(), "wb");
        std::fputs("t.twice\n", f);
        std::fclose(f);
        f = std::fopen((dir + "/devtests.running").c_str(), "wb");
        std::fputs("t.twice", f);
        std::fclose(f);
        CHECK(ended_cases(dir) == std::vector<std::string>({"t.twice"}));
    }

    // ---- the stored report
    {
        const std::string dir = fresh_dir();
        CHECK(load_report(dir).empty());
        store_report(dir, "first");
        store_report(dir, "second\nline");
        CHECK(load_report(dir) == "second\nline");
        CHECK(load_report("").empty());
        store_report("", "nowhere");  // no directory: nothing happens
        CHECK(ended_cases("").empty() && load_partial("").empty());
    }

    // ---- the report text
    {
        std::vector<Outcome> o(3);
        o[0].id = "a.one";
        o[0].title = "First";
        o[0].verdict = Verdict::Pass;
        o[0].detail = "line one\nline two";
        o[0].millis = 0.4;
        o[1].id = "a.two";
        o[1].title = "Second";
        o[1].verdict = Verdict::Skip;
        o[1].detail = "no GPU";
        o[1].millis = 1234.0;
        o[2].id = "a.three";
        o[2].title = "Third";
        o[2].verdict = Verdict::Info;
        const std::string t = format_report("GTA VI Port\nphone: test", o);
        CHECK(t.rfind("GTA VI Port\nphone: test\n\n", 0) == 0);
        CHECK(has(t, "[pass] a.one - First  (<1 ms)\n       line one\n       line two\n"));
        CHECK(has(t, "[skip] a.two - Second  (1234 ms)\n       no GPU\n"));
        CHECK(has(t, "[info] a.three - Third"));
        CHECK(has(t, "Result: 1 pass, 0 FAIL, 1 skip, 1 info\n"));
        CHECK(!has(t, "Ended the app"));
    }

    // ---- report
    for (const std::string& f : g_failures) std::printf("FAIL %s\n", f.c_str());
    std::printf("%d checks, %zu failed\n", g_checks, g_failures.size());
    return g_failures.empty() ? 0 : 1;
}
