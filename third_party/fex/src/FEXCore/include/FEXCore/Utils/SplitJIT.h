// SPDX-License-Identifier: MIT
#pragma once

#include <FEXCore/Utils/CompilerDefs.h>

#include <cstddef>
#include <cstdint>

// Split ("W^X") JIT memory.
//
// Normally code memory is one mapping that is written where it runs (Linux RWX, macOS MAP_JIT with a per-thread write toggle).
// An iPhone with TXM allows no such mapping: its code has to run through one mapping and be written through a second, writable
// mapping of the same pages. The embedder that has set that up fills in SplitJIT before FEXCore allocates any executable memory
// (FEXCore::Allocator::mmap must hand out addresses of the run view; see isa/fexcore/jit_arena.h in the embedding project).
//
// Everything FEXCore holds (code pointers, labels, the emitter cursor, PC-relative math) stays an address of the run view. The
// few places that store into code (block copy, link/unlink patching, unaligned-access backpatching, the dispatcher's emitter) add
// the delta below to get the byte they may write. With Size == 0 nothing changes and every helper returns its argument.
namespace FEXCore::Allocator {

struct SplitJITView {
  uintptr_t RunBase {};     // first byte of the run view
  uintptr_t Size {};        // bytes of the run view; 0: not split
  uintptr_t WriteDelta {};  // write address - run address (added with wrap-around, like a pointer difference)
  uintptr_t CodeBufferBytes {}; // size of every code buffer while split (0: FEXCore's own sizes). The arena is fixed, so the
                                // buffers are sized to it instead of growing from 16 MiB to 128 MiB.
};

FEX_DEFAULT_VISIBILITY extern SplitJITView SplitJIT;

inline bool IsSplitJIT() {
  return SplitJIT.Size != 0;
}

// The delta to write through for a byte at RunAddress (0 when it is not in the split view).
inline uintptr_t CodeWriteDelta(const void* RunAddress) {
  const auto A = reinterpret_cast<uintptr_t>(RunAddress);
  return (A - SplitJIT.RunBase < SplitJIT.Size) ? SplitJIT.WriteDelta : 0;
}

// The address to store through for the byte at RunAddress (RunAddress itself when it is not in the split view).
inline void* WritableCodeAddress(const void* RunAddress) {
  return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(RunAddress) + CodeWriteDelta(RunAddress));
}

template<typename T>
inline T* WritableCodeAddress(T* RunAddress) {
  return reinterpret_cast<T*>(WritableCodeAddress(static_cast<const void*>(RunAddress)));
}

} // namespace FEXCore::Allocator
