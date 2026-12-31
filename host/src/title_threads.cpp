// The functions and what they do: BareMetalVI-iOS (crates/baremetal-hle/src/thread_class.rs, GPL-3.0).
#include "title_threads.h"

#include <gta6rt/os.h>
#include <gta6rt/thread_rank.h>

#ifdef __APPLE__
#include <mach/mach.h>

#include <gta6rt/mach_vm_compat.h>
#endif

#include <cstdio>
#include <cstring>

namespace host::title {

namespace {

using gta6rt::Rank;

// Every thread the title makes starts here; what it runs is the first word of its parameter.
constexpr std::uint64_t kStart = 0x2215EA0;
constexpr std::uint8_t kStartBytes[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x65, 0x48, 0x8B, 0x14, 0x25};

std::uint64_t g_base;

std::uint64_t first_word(std::uint64_t at) {
    std::uint64_t word = 0;
#ifdef __APPLE__
    mach_vm_size_t got = 0;
    if (mach_vm_read_overwrite(mach_task_self(), at, sizeof word, reinterpret_cast<mach_vm_address_t>(&word), &got) != KERN_SUCCESS || got != sizeof word) return 0;
#else
    std::memcpy(&word, reinterpret_cast<const void*>(at), sizeof word);
#endif
    return word;
}

const char* name_of(ThreadRole role) {
    switch (role) {
    case ThreadRole::main: return "main";
    case ThreadRole::render: return "makes the frame";
    case ThreadRole::recorder: return "records commands";
    case ThreadRole::streaming: return "asks for what the world needs next";
    case ThreadRole::jobs: return "job worker or sound mixer";
    default: return "by the priority it asks for";
    }
}

std::uint32_t role(const char* name, gta6rt_gva start, std::uint64_t param, void*) {
    if (!start) return std::uint32_t(name && !std::strcmp(name, "game main") ? ThreadRole::main : ThreadRole::none);
    std::uint64_t function = start;
    if (start == g_base + kStart && param)
        if (const std::uint64_t word = first_word(param)) function = word;
    const ThreadRole r = function > g_base ? role_of_function(function - g_base) : ThreadRole::other;
    std::fprintf(stderr, "[title] a thread starts at title+%#llx: %s\n", static_cast<unsigned long long>(function - g_base), name_of(r));
    return std::uint32_t(r);
}

int priority(std::uint32_t role, int asked, void*) { return priority_of(ThreadRole(role), asked); }

}  // namespace

ThreadRole role_of_function(std::uint64_t function) {
    switch (function) {
    case 0x23CEFB0: return ThreadRole::render;
    case 0x43C4140: return ThreadRole::recorder;  // five threads
    case 0x2592C40: return ThreadRole::streaming;
    case 0x221C1F0: return ThreadRole::jobs;
    default: return ThreadRole::other;
    }
}

int priority_of(ThreadRole role, int asked) {
    const int plain = int(asked > -2 ? Rank::work : Rank::idle);
    switch (role) {
    case ThreadRole::none: return 0;
    case ThreadRole::main: return int(Rank::submit);
    case ThreadRole::render:
    case ThreadRole::recorder: return int(Rank::frame);
    case ThreadRole::streaming: return int(Rank::idle);  // never sleeps while its budget is full: 45 % of a core for nothing
    case ThreadRole::jobs: return asked >= 3 ? int(Rank::sound) : plain;  // the mixer asks for 15, the workers for 2, one for -2
    case ThreadRole::other: return asked >= 2 ? int(Rank::frame) : asked == 1 ? int(Rank::sound) : plain;
    }
    return 0;
}

void rank_threads(std::uint64_t exe_base) {
    if (!gta6rt::thread_ranks() || std::memcmp(reinterpret_cast<const void*>(exe_base + kStart), kStartBytes, sizeof kStartBytes)) return;
    g_base = exe_base;
    const gta6rt_thread_ranks ranks{&role, &priority, nullptr};
    gta6rt_thread_set_ranks(&ranks);
}

}  // namespace host::title
