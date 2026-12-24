#pragma once

// The wait behind the title's MONITORX/MWAITX sites (x86_patch.h), shared by both backends: each registers two host functions of its
// own thunk kind that call zen_monitorx and zen_mwaitx.

#include <gta6rt/isa.h>

#include <cstdint>

namespace gta6rt::isa {

void zen_monitorx(uint64_t addr);
void zen_mwaitx(uint32_t ecx, uint32_t ebx);

void use_zen_wait(gta6rt_thunk_kind kind, const void* monitorx, const void* mwaitx);

}  // namespace gta6rt::isa
