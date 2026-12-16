#if !defined(__x86_64__)

// arm64: the guest is x86-64 code under the ISA (FEXCore). It cannot be called as a native function and its stack is not
// the host's, so the dispatcher reaches guest handlers through gta6rt_isa_call_guest and the stack walker needs to know
// where those calls end (see call_boundary in seh_internal.h). Everything else in seh/ is architecture neutral.

#include <string.h>

#include <gta6rt/isa.h>

#include "seh_internal.h"

namespace seh {

namespace {

constexpr uint32_t kMaxBoundaries = 64;
thread_local call_boundary t_bound[kMaxBoundaries];
thread_local uint32_t t_nbound;

// The host->guest call level whose guest frames contain rsp (0: none, i.e. above every call).
uint32_t level_for_rsp(uint64_t rsp) {
    for (uint32_t level = gta6rt_isa_call_depth(); level >= 1; --level)
        if (rsp <= gta6rt_isa_call_boundary_rsp(level)) return level;
    return 0;
}

}  // namespace

uint64_t call_guest_handler(uint64_t fn, const uint64_t a[4], call_kind kind, const ctx_t* frame_ctx,
                            const dispatcher_context* prev) {
    const uint32_t level = gta6rt_isa_call_depth() + 1;
    // Boundaries of calls that a non-local exit abandoned (resume into an outer call) are still on the list: they are at
    // this level or above it.
    while (t_nbound && t_bound[t_nbound - 1].level >= level) --t_nbound;
    if (t_nbound >= kMaxBoundaries) fatal("exception dispatch nested more than %u guest calls deep", kMaxBoundaries);
    t_bound[t_nbound++] = call_boundary{level, kind, frame_ctx, prev};
    gta6rt_guest_args args{};
    args.count = 4;
    for (unsigned i = 0; i < 4; ++i) args.args[i] = a[i];
    gta6rt_guest_ret ret{};
    const gta6rt_status st = gta6rt_isa_call_guest(fn, &args, &ret);
    if (st != GTA6RT_OK) fatal("cannot call the guest function 0x%llx (status %d)", static_cast<unsigned long long>(fn), st);
    if (t_nbound && t_bound[t_nbound - 1].level == level) --t_nbound;
    return ret.rax;
}

const call_boundary* walk_boundary(ctx_t* c) {
    const uint64_t ra = gta6rt_isa_call_return_address();
    if (!ra || c->rip != ra) return nullptr;
    for (uint32_t level = gta6rt_isa_call_depth(); level >= 1; --level) {
        if (gta6rt_isa_call_boundary_rsp(level) != c->rsp) continue;
        for (uint32_t i = t_nbound; i-- > 0;) {
            const call_boundary& b = t_bound[i];
            if (b.level != level || !b.frame_ctx) continue;
            memcpy(c, b.frame_ctx, sizeof *c);
            return &b;
        }
        return nullptr;  // a call the dispatcher did not make
    }
    return nullptr;
}

[[noreturn]] void resume_guest(const ctx_t* c) {
    const uint32_t target = level_for_rsp(c->rsp);
    while (t_nbound && t_bound[t_nbound - 1].level > target) --t_nbound;
    gta6rt_isa_resume_guest_context(c);
}

bool guest_stack_bounds(uint64_t* lo, uint64_t* hi) {
    void* teb = gta6rt_isa_current_teb();
    if (!teb) return false;
    uint64_t base, limit;
    memcpy(&base, static_cast<char*>(teb) + 8, 8);
    memcpy(&limit, static_cast<char*>(teb) + 16, 8);
    if (!limit || limit >= base) return false;
    *lo = limit;
    *hi = base;
    return true;
}

}  // namespace seh

#endif
