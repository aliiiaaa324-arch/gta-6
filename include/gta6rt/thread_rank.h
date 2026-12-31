// The places of the engine's and the title's threads among each other: by what a frame waits for. A phone has two fast cores and four slow
// ones for some ten threads that are ready at any time, and most of the title's are job workers that spin while they wait. After
// BareMetalVI-iOS (GPL-3.0, crates/baremetal-hle/src/thread_class.rs): recordings on an iPhone 17 Pro Max showed the thread that hands the
// work to the GPU ready without a core for 8 to 10 % of the time while it stood level with them, and those it waits for below them.
// LEONIDA_THREAD_RANKS: 1 on the iPhone, 0 elsewhere.
#pragma once

#include <cstdlib>

#ifdef __APPLE__
#include <TargetConditionals.h>
#include <pthread.h>
#include <sched.h>
#endif

namespace gta6rt {

// The system's base priorities. They all share time; what an application may ask for ends at 47.
enum class Rank : int {
    submit = 47,  // hands a frame to the GPU, or carries the GPU's answer back
    frame = 46,   // makes the frame
    sound = 37,   // has a deadline and takes most of a core
    decode = 36,  // makes what the sound plays
    work = 31,    // the title's job workers, and every thread that nobody ranked
    load = 28,    // reads what the world needs next
    idle = 21,    // nothing waits for it; from 20 down the system slows a thread's reads down
};

inline bool thread_ranks() {
    static const bool on = [] {
        const char* v = std::getenv("LEONIDA_THREAD_RANKS");
#if defined(__APPLE__) && TARGET_OS_IPHONE
        return !v || *v != '0';
#else
        return v && *v && *v != '0';
#endif
    }();
    return on;
}

// For a thread of the engine's own, as it starts. False: it stands where it stood.
inline bool take_rank(Rank rank) {
#ifdef __APPLE__
    if (!thread_ranks()) return false;
    sched_param param = {};
    param.sched_priority = static_cast<int>(rank);
    return pthread_setschedparam(pthread_self(), SCHED_OTHER, &param) == 0;
#else
    (void)rank;
    return false;
#endif
}

}  // namespace gta6rt
