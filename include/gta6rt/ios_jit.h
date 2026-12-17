/* The engine's JIT memory on iOS: what the app asks for, and what it can read back.
 *
 * An iPhone with TXM (A15 and newer on iOS 26: both target phones, the iPhone 17 Pro Max and the iPhone 18 Pro Max) grants a debugged
 * process no mapping that is both writable and executable. The code FEXCore produces has to run through one mapping and be written
 * through a second mapping of the same pages, and the pages that run code have to be prepared through the debug connection while
 * the debugger is attached, before the debugger goes away (ios/STATUS.md, "JIT on a phone with TXM"; the engine side is
 * isa/fexcore/jit_arena.h and jit_split_ios.cpp). The engine does that once, up front, for one arena, and from then on every
 * executable allocation of FEXCore comes out of that arena.
 *
 * Order for the app, which has to be followed, because a break instruction without a debugger ends the process:
 *   1. gta6rt_ios_jit_acquire() BEFORE the first engine call (self-test, title). With a debugger attached by StikDebug's
 *      universal.js script (the app opens StikDebug and waits for gta6rt_ios_jit_status.debugged), it returns 0 once the arena
 *      is ready. It blocks while the debugger prepares the pages (seconds for a few hundred MiB): call it off the main thread.
 *   2. Everything else (self-test, host start) as before; FEXCore finds the arena by itself.
 * A phone without TXM keeps the plain mapping the debugger attach alone enables: do not call acquire there (mode UNIFIED).
 *
 * Nothing here has run on a physical phone yet; the Simulator runs the same code with the debugger steps left out
 * (mode SPLIT_STANDIN), which tests everything but the protocol itself.
 */
#ifndef GTA6RT_IOS_JIT_H
#define GTA6RT_IOS_JIT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum gta6rt_ios_jit_mode {
    GTA6RT_JIT_MODE_UNIFIED = 0,       /* one mapping written where it runs (not TXM). acquire is a no-op that returns 0 */
    GTA6RT_JIT_MODE_SPLIT = 1,         /* TXM: the debugger protocol (StikDebug universal.js) prepares the pages */
    GTA6RT_JIT_MODE_SPLIT_STANDIN = 2, /* the same two mappings without a debugger: the Simulator's stand-in, for tests */
};

enum gta6rt_ios_jit_state {
    GTA6RT_JIT_STATE_IDLE = 0,
    GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER = 1,
    GTA6RT_JIT_STATE_WORKING = 2,
    GTA6RT_JIT_STATE_READY = 3,
    GTA6RT_JIT_STATE_FAILED = 4,
};

enum gta6rt_ios_jit_result {
    GTA6RT_JIT_OK = 0,
    GTA6RT_JIT_E_ARGS = -1,        /* unknown mode, size zero or not a multiple of 16 KiB, or too large */
    GTA6RT_JIT_E_BUSY = -2,        /* an acquire is running, or the arena is already ready */
    GTA6RT_JIT_E_TOO_LATE = -3,    /* the engine already started with a plain mapping: restart the app */
    GTA6RT_JIT_E_FAILED = -4,      /* see gta6rt_ios_jit_status.message and .stage */
    GTA6RT_JIT_E_UNSUPPORTED = -5, /* this build has no split JIT (not iOS) */
};

typedef struct gta6rt_ios_jit_status {
    int32_t state;     /* enum gta6rt_ios_jit_state */
    int32_t mode;      /* enum gta6rt_ios_jit_mode of the last acquire (UNIFIED when none) */
    int32_t stage;     /* the last stage reached, or the one that failed (isa/fexcore/jit_arena.h, enum Stage) */
    int32_t debugged;  /* the process has CS_DEBUGGED (sticky: it stays after the debugger has gone) */
    int32_t attached;  /* a debugger is attached right now (CS_DEBUGGED and the process is traced): the only state in which a break instruction is safe */
    uint64_t arena_bytes;
    uint64_t used_bytes;
    uint64_t peak_bytes;
    uint64_t largest_free_bytes;
    uint64_t live_allocations;
    uint64_t refused_allocations; /* requests the arena could not serve: FEXCore stops on the first one it cannot do without */
    uint64_t code_buffer_bytes;
    uint64_t prepare_millis;      /* how long the debugger took to prepare the pages */
    int32_t previous_probe_killed; /* the marker of an earlier run's first-run probe was found: that run ended in the probe */
    char message[384]; /* the error, or what is going on */
    char log[2048];    /* the steps taken, one per line */
} gta6rt_ios_jit_status;

/* Where the marker of the first-run probe is kept (a directory the app can write, e.g. Library/Caches/PortBeta). Call first. */
void gta6rt_ios_jit_set_state_dir(const char* dir);

/* A debugger is attached right now: the process has CS_DEBUGGED (csops) and is being traced (sysctl, P_TRACED). 1 or 0.
 * CS_DEBUGGED alone is not enough to say so: it stays set after the debugger has detached, and the break instruction the
 * debugger protocol uses ends a process that has no debugger. */
int gta6rt_ios_jit_debugger_attached(void);

/* Makes the arena ready (mode SPLIT or SPLIT_STANDIN) or does nothing (UNIFIED). arena_mib: size in MiB (0: the default, 256).
 * wait_for_debugger_ms: how long to wait for the debugger to appear before giving up (SPLIT only; 0: fail at once without one).
 * Blocks. Returns enum gta6rt_ios_jit_result. */
int gta6rt_ios_jit_acquire(int mode, uint32_t arena_mib, uint32_t wait_for_debugger_ms);

/* A snapshot, safe from any thread, also while an acquire is running. */
void gta6rt_ios_jit_status_get(gta6rt_ios_jit_status* out);

#ifdef __cplusplus
}
#endif

#endif /* GTA6RT_IOS_JIT_H */
