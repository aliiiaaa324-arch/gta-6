#include "JitSetup.h"

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace via::app {

namespace {

std::string strf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string strf(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}

// "iPhone18,2" -> 18, 2. False for anything else (an iPad, an iPod, the Simulator's suffix is stripped by the caller).
bool parse_iphone(const std::string& machine, int* major, int* minor) {
    static const char kPrefix[] = "iPhone";
    if (machine.compare(0, sizeof kPrefix - 1, kPrefix) != 0) return false;
    const char* p = machine.c_str() + sizeof kPrefix - 1;
    char* end = nullptr;
    const long a = std::strtol(p, &end, 10);
    if (end == p || *end != ',') return false;
    p = end + 1;
    const long b = std::strtol(p, &end, 10);
    if (end == p) return false;
    *major = static_cast<int>(a);
    *minor = static_cast<int>(b);
    return true;
}

std::string mib_text(uint64_t bytes) { return strf("%llu MiB", static_cast<unsigned long long>(bytes >> 20)); }

}  // namespace

int os_major_of(const std::string& version) {
    if (version.empty() || !std::isdigit(static_cast<unsigned char>(version[0]))) return 0;
    return static_cast<int>(std::strtol(version.c_str(), nullptr, 10));
}

Txm classify_txm(const std::string& machine, int os_major) {
    if (os_major <= 0) return Txm::Unknown;
    int major = 0, minor = 0;
    if (!parse_iphone(machine, &major, &minor)) return Txm::Unknown;
    const bool a15_or_newer = major > 14 || (major == 14 && minor >= 2);
    if (os_major < 26) return Txm::Absent;  // iOS before 26 does not use TXM, whatever the chip
    return a15_or_newer ? Txm::Present : (os_major >= 27 ? Txm::Unknown : Txm::Absent);
}

const char* txm_name(Txm t) {
    switch (t) {
        case Txm::Present: return "present";
        case Txm::Absent: return "absent";
        case Txm::Unknown: break;
    }
    return "not known";
}

std::string percent_encode(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

std::string stikdebug_enable_jit_url(const std::string& bundle_id, int pid, const std::string& script_name) {
    return "stikdebug://enable-jit?bundle-id=" + percent_encode(bundle_id) + "&pid=" + std::to_string(pid) +
           "&script-name=" + percent_encode(script_name);
}

std::string format_millis(uint64_t ms) {
    if (ms < 1000) return strf("%llu ms", static_cast<unsigned long long>(ms));
    return strf("%.1f s", static_cast<double>(ms) / 1000.0);
}

JitAdvice advise(const JitFacts& f) {
    JitAdvice a;
    if (!f.engine_linked) {
        a.headline = "No engine in this build";
        a.detail = "This build has no engine linked in, so there is no code memory to prepare.";
        return a;
    }

    // ---- the Simulator: it grants an ordinary writable and executable mapping. The split stand-in is a test of the phone's path.
    if (f.simulator) {
        switch (f.arena) {
            case ArenaState::Ready:
                a.mode = JitMode::StandIn;
                a.health = JitHealth::Ready;
                a.headline = "Code memory ready (simulator stand-in)";
                a.detail = strf("%s in two mappings of the same pages, as on a phone with TXM: the translator writes through one, the code runs through the other. "
                                "The Simulator needs no debugger for it.",
                                mib_text(f.arena_bytes).c_str());
                return a;
            case ArenaState::WaitingForDebugger:
            case ArenaState::Working:
                a.mode = JitMode::StandIn;
                a.health = JitHealth::Waiting;
                a.headline = "Preparing the code memory";
                a.detail = f.message;
                return a;
            case ArenaState::Failed:
                a.mode = JitMode::StandIn;
                a.health = JitHealth::Failed;
                a.can_prepare = true;
                a.headline = "Preparing the code memory failed";
                a.detail = f.message;
                return a;
            case ArenaState::Idle:
                break;
        }
        a.mode = JitMode::Ordinary;
        a.health = JitHealth::Ready;
        a.can_prepare = true;
        a.headline = "Code memory: ordinary mapping (Simulator)";
        a.detail = "The Simulator grants one writable and executable mapping. Prepare makes the two-mapping stand-in of a phone with TXM instead, to test that path.";
        return a;
    }

    // ---- a phone
    a.needs_split = f.txm != Txm::Absent;
    a.can_open_stikdebug = true;
    if (!a.needs_split) {
        a.mode = JitMode::Ordinary;
        if (f.debugged) {
            a.health = JitHealth::Ready;
            a.headline = "JIT is enabled";
            a.detail = "This phone has no TXM, so a debugger attached once is enough: executable memory can be mapped writable.";
        } else {
            a.health = JitHealth::Needs;
            a.headline = "JIT is off for this process";
            a.detail = "x86-64 translation needs executable memory. Start the app through a JIT-enabling tool such as StikDebug: a debugger has to be attached once. "
                       "This phone has no TXM, so nothing else is needed.";
        }
        return a;
    }

    a.mode = JitMode::Split;
    const std::string why = f.txm == Txm::Present
                                ? "This phone has TXM, so the pages that run translated code are prepared through the debug connection before the engine starts."
                                : "The app could not tell whether this phone has TXM. Both phones this port is built for have it, so it is treated as present.";
    switch (f.arena) {
        case ArenaState::Ready:
            a.health = JitHealth::Ready;
            a.headline = "JIT is ready";
            a.detail = strf("%s of code memory prepared%s. The engine writes its code through one mapping and runs it through the other.",
                            mib_text(f.arena_bytes).c_str(),
                            f.prepare_millis ? strf(" in %s", format_millis(f.prepare_millis).c_str()).c_str() : "");
            return a;
        case ArenaState::Working:
            a.health = JitHealth::Waiting;
            a.headline = "Preparing the code memory";
            a.detail = "The debugger is preparing the pages. The app can stop responding for a few seconds meanwhile. " + f.message;
            return a;
        case ArenaState::WaitingForDebugger:
            a.health = JitHealth::Waiting;
            a.headline = "Waiting for the debugger";
            a.detail = "In StikDebug, enable JIT for this app with the universal.js script, then come back here. The code memory is prepared as soon as the debugger is attached.";
            return a;
        case ArenaState::Failed:
            a.health = JitHealth::Failed;
            a.can_prepare = true;
            a.headline = "Preparing the JIT failed";
            a.detail = f.message;
            if (f.previous_probe_killed) a.detail += " An earlier launch ended in the first run of the prepared pages.";
            return a;
        case ArenaState::Idle:
            break;
    }
    a.can_prepare = true;
    a.health = JitHealth::Needs;
    if (f.attached) {
        a.headline = "Debugger attached: prepare the code memory";
        a.detail = why + " Tap Prepare JIT.";
    } else {
        a.headline = "JIT needs the debugger first";
        a.detail = why + " Tap Enable JIT: it opens StikDebug, which attaches with its universal.js script. Then come back to this app.";
    }
    if (f.previous_probe_killed) a.detail += " An earlier launch ended in the first run of the prepared pages; the same steps are tried again.";
    return a;
}

std::string format_jit_report(const JitFacts& f) {
    const JitAdvice a = advise(f);
    const char* scheme = "none";
    switch (a.mode) {
        case JitMode::None: break;
        case JitMode::Ordinary: scheme = "ordinary (one mapping, written where it runs)"; break;
        case JitMode::Split: scheme = "split (two mappings of the same pages, the pages that run code prepared by the debugger)"; break;
        case JitMode::StandIn: scheme = "split stand-in (two mappings, no debugger: the Simulator)"; break;
    }
    static const char* const kArena[] = {"not prepared", "waiting for the debugger", "being prepared", "ready", "failed"};
    std::string out = "JIT (code memory)\n";
    out += strf("phone: %s, iOS %s, TXM: %s\n", f.machine.empty() ? "unknown" : f.machine.c_str(), f.os_version.empty() ? "unknown" : f.os_version.c_str(),
                f.simulator ? "not applicable (Simulator)" : txm_name(f.txm));
    out += strf("scheme: %s\n", scheme);
    out += strf("debugger attached right now: %s, code signing flag CS_DEBUGGED: %s\n", f.attached ? "yes" : "no", f.debugged ? "set" : "not set");
    out += strf("code arena: %s", kArena[static_cast<int>(f.arena)]);
    if (f.arena == ArenaState::Ready) {
        out += strf(", %s", mib_text(f.arena_bytes).c_str());
        if (f.prepare_millis) out += strf(", prepared in %s", format_millis(f.prepare_millis).c_str());
    }
    out += "\n";
    if (!f.message.empty() && f.arena != ArenaState::Ready) out += strf("message: %s\n", f.message.c_str());
    out += strf("an earlier launch ended in the first run of the prepared pages: %s\n", f.previous_probe_killed ? "yes" : "no");
    out += strf("verdict: %s (%s)\n", a.headline.c_str(), a.health == JitHealth::Ready ? "the engine may start" : "the engine is not started");
    return out;
}

}  // namespace via::app
