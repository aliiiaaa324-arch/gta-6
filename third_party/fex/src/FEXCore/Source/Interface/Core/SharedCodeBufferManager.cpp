// SPDX-License-Identifier: MIT
#include "Interface/Core/LookupCache.h"
#include "Interface/Core/SharedCodeBufferManager.h"

#include <FEXCore/fextl/memory.h>
#include <FEXCore/Utils/AllocatorHooks.h>
#include <FEXCore/Utils/SplitJIT.h>
#include <FEXCore/Utils/LogManager.h>
#include <FEXCore/Utils/MathUtils.h>

#ifndef _WIN32
#include <FEXCore/Utils/PrctlUtils.h>
#endif

namespace FEXCore::CPU {
static constexpr size_t INITIAL_CODE_SIZE = 1024 * 1024 * 16;
// We don't want to move above 128MB atm because that means we will have to encode longer jumps
static constexpr size_t MAX_CODE_SIZE = 1024 * 1024 * 128;

// While the JIT memory is split (FEXCore::Allocator::SplitJIT) it is one fixed arena that cannot grow, so every code buffer has the
// size the embedder planned the arena for; otherwise FEXCore's own sizes.
static size_t InitialCodeSize() {
  const auto& Split = FEXCore::Allocator::SplitJIT;
  return Split.Size && Split.CodeBufferBytes ? Split.CodeBufferBytes : INITIAL_CODE_SIZE;
}

static size_t MaxCodeSize() {
  const auto& Split = FEXCore::Allocator::SplitJIT;
  return Split.Size && Split.CodeBufferBytes ? Split.CodeBufferBytes : MAX_CODE_SIZE;
}

CodeBuffer::CodeBuffer(size_t Size, bool ShouldBeNamed)
  : AllocatedSize(Size) {
  Ptr = static_cast<uint8_t*>(FEXCore::Allocator::VirtualAlloc(Size, true));
  if (!Ptr || Ptr == reinterpret_cast<uint8_t*>(~uintptr_t {0})) {
    ERROR_AND_DIE_FMT("Couldn't allocate a code buffer of {} MiB", Size >> 20);
  }

  // Protect the last page of the allocated buffer to trigger SIGSEGV on write access
#ifdef __APPLE__
  // XNU rejects mprotect on MAP_JIT pages (EACCES), so the last host page is only kept out of UsableSize(), not guarded.
#else
  uintptr_t LastPageAddr = AlignDown(reinterpret_cast<uintptr_t>(Ptr) + Size - 1, FEXCore::Utils::FEX_PAGE_SIZE);
  if (!FEXCore::Allocator::VirtualProtect(reinterpret_cast<void*>(LastPageAddr), FEXCore::Utils::FEX_PAGE_SIZE,
                                          FEXCore::Allocator::ProtectOptions::None)) {
    LogMan::Msg::EFmt("Failed to mprotect last page of code buffer.");
  }
#endif

  if (ShouldBeNamed) {
    FEXCore::Allocator::VirtualName("FEXMemJIT", Ptr, Size);
  }

  // Huge-pages reduce the amount of iTLB misses dramatically when it works.
  FEXCore::Allocator::VirtualTHPControl(Ptr, Size, FEXCore::Allocator::THPControl::Enable);

  LookupCache = fextl::make_unique<GuestToHostMap>();

  CodeBufferEnd = Ptr + UsableSize();
  CodeBufferOffset = Ptr;
}

CodeBuffer::~CodeBuffer() {
  FEXCore::Allocator::VirtualFree(Ptr, AllocatedSize);
}

SharedCodeBufferManager::SharedCodeBufferManager() {
  FEX_CONFIG_OPT(GlobalJITNaming, GLOBALJITNAMING);
  FEX_CONFIG_OPT(LibraryJITNaming, LIBRARYJITNAMING);
  FEX_CONFIG_OPT(BlockJITNaming, BLOCKJITNAMING);

  // Only name the JIT buffers if perf JIT naming is disabled.
  // `perf top` prefers VMA names over the JIT symbols file for some reason.
  // Breaks memory tracking when naming is enabled, but it's a debug feature so it isn't expected to be enabled by default.
  NameJITBuffers = !(GlobalJITNaming || LibraryJITNaming || BlockJITNaming);
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::AllocateNew(size_t Size) {
#ifndef _WIN32
  // MDWE (Memory-Deny-Write-Execute) is a new Linux 6.3 feature.
  // It's equivalent to systemd's `MemoryDenyWriteExecute` but implemented entirely in the kernel.
  //
  // MDWE prevents applications from creating RWX memory mappings.
  // This prevents FEX from doing anything JIT related, as FEX uses RWX for JIT memory mappings.
  //
  // A potential workaround to make FEX work with MDWE is to call mprotect every time we need to write or modify code.
  // Alternatively, FEX could use a memory mirror where one half is mapped as RW and the other is RX.
  //
  // Once MDWE is enabled with the prctl, the feature is sealed and it can /NOT/ be turned off.
  //
  // Status of MDWE is queried through prctl using `PR_GET_MDWE`:
  // -1: The kernel doesn't support MDWE
  // 0: MDWE is supported but disabled
  // >0: MDWE is enabled, hence prohibiting RWX mappings
  int MDWE = ::prctl(PR_GET_MDWE, 0, 0, 0, 0);
  if (MDWE != -1 && MDWE != 0) {
    LogMan::Msg::EFmt("MDWE was set to 0x{:x} which means FEX can't allocate executable memory", MDWE);
  }
#endif

  auto Buffer = fextl::make_shared<CodeBuffer>(Size, NameJITBuffers);
  Buffer->Generation = LatestGeneration.load(std::memory_order_relaxed) + 1;

  OnCodeBufferAllocated(Buffer);

  // The one before it is released outside of the lock: this can be its last reference.
  fextl::shared_ptr<CodeBuffer> Previous = Buffer;
  {
    std::scoped_lock lk {LatestMutex};
    Latest.swap(Previous);
  }
  LatestGeneration = Buffer->Generation;

  return Buffer;
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::CurrentLatest() {
  std::scoped_lock lk {LatestMutex};
  return Latest;
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::GetLatest() {
  if (auto Buffer = CurrentLatest()) {
    return Buffer;
  }

  std::scoped_lock lk {AllocationMutex};
  if (auto Buffer = CurrentLatest()) {
    return Buffer;
  }
  return AllocateNew(InitialCodeSize());
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::StartLargerCodeBuffer(const CodeBuffer* Full) {
  if (auto Buffer = GetLatest(); Buffer.get() != Full) {
    return Buffer;
  }

  std::scoped_lock lk {AllocationMutex};
  auto Buffer = CurrentLatest();
  if (Buffer.get() != Full) {
    return Buffer;
  }
  return AllocateNew(std::min<size_t>(Buffer->TotalAllocationSize() * 2, MaxCodeSize()));
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::StartMaximalCodeBuffer() {
  std::scoped_lock lk {AllocationMutex};
  return AllocateNew(MaxCodeSize());
}
} // namespace FEXCore::CPU
