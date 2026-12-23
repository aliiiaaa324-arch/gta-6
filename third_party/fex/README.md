# third_party/fex: vendored libFEXCore (arm64 hosts only)

| item | value |
|---|---|
| upstream | https://github.com/FEX-Emu/FEX, commit `3ee25399232a6431c77c6314c437ea523ec29d0c` (2026-11-25), the X6 spike pin |
| licence | MIT (`src/LICENSE`); bundled externals keep their own licences (`src/External/*/LICENSE*`) |
| copied from | `spike/x6-fexcore/src/fex` (the spike's clone with `patches/0001` applied), without `.git` |
| used by | `isa/fexcore` only (`include("${GTA6RT_THIRD_PARTY}/fex/fex.cmake")`); never built for x86_64 |

## What is here

- `src/`: FEX at the pin plus the patches below. Pruned (not needed to build FEXCore, see `verify_vendor.sh`):
  `Source/` (Linux and Windows frontends), `ThunkLibs/`, `docs/`, `unittests/`, `Data/{AppConfig,binfmts,CI,nix}`,
  `External/{vixl,zydis,rpmalloc,Catch2,Vulkan-Headers,drm-headers,fex-*,jemalloc_glibc,tracy,code-format-helper}`,
  the tests/docs/examples of `External/{fmt,range-v3,unordered_dense,xxhash}`, and the top-level
  `AGENTS.md`, `CLAUDE.md`, `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`, nix files. Kept submodules: fmt `c07e2aa`,
  range-v3 `ca1388f`, unordered_dense `3234af2`, xxhash `e626a72`; tiny-json, SoftFloat-3e, cephes are in-tree.
- `patches/0001-fex-darwin.diff`: the X6 Darwin patch (18 files, +131/-13; table in `spike/x6-fexcore/RESULT.md`).
- `patches/0002-callback-level-sp.diff`: new here. The JIT callback entry stores its stack pointer in
  `CpuStateFrame::ReturningStackLocation`, so the embedder can re-enter that callback level at
  `AbsoluteLoopTopAddressFillSRA` after a guest exception. 7 lines, `__APPLE__` only.
- `patches/0003-ios-jit.diff`: new here, iOS (`TARGET_OS_IPHONE`) only; macOS behaviour is unchanged. 3 files:
  on an iOS *device*, `pthread_jit_write_protect_np` is `API_UNAVAILABLE(ios)`, so `JITWriteGuard` is empty there and `ExecMapFlags` is 0
  (code buffers are plain RWX anonymous mappings, which the kernel grants only to a debugged, `CS_DEBUGGED`, process;
  a device or OS version that needs another scheme replaces `FEXCore::Allocator::mmap`, which `VirtualAlloc` goes
  through); `Allocator.cpp` no longer includes `<sys/user.h>` (not in the iOS SDK, nothing from it is used).
  The iOS *Simulator* (`TARGET_OS_SIMULATOR`) keeps the macOS scheme, because its processes run on the macOS kernel, which
  refuses plain RWX: `ExecMapFlags` is `MAP_JIT` and `JITWriteGuard` toggles through `pthread_jit_write_protect_np`, looked up
  with `dlsym` because the iOS SDK declares it unavailable. Not run on a device: whether the kernel of a given iPhone and iOS
  version grants the RWX mapping has not been tested.
- `patches/0004-split-jit.diff`: new here, for an iOS phone with TXM, where no mapping is both writable and executable. 9 files
  (`FEXCore/Utils/SplitJIT.h` is new, the rest are small edits). Code memory can be a *split arena*: two mappings of the same pages, the
  run view (read+execute, where the code lives and runs) and the write view (read+write, at a fixed distance, `SplitJIT.WriteDelta`).
  The embedder (`isa/fexcore/jit_split_ios.cpp`) fills in `FEXCore::Allocator::SplitJIT` and points `FEXCore::Allocator::mmap` at the
  arena. When it does, every store into code memory goes through `WritableCodeAddress()`: the emitter's `dcn`/`EmitString`/`Align` and
  the label binds (`CodeEmitter/Buffer.h`, `Emitter.h`; `Buffer.h` keeps a `WriteDelta`, set by `Dispatcher.cpp` for the dispatcher),
  block linking and unlinking, the block copy from the temporary buffer and `LoadCachedCode` (`JIT.cpp`), and the unaligned-access
  backpatching in the signal handler (`Arm64.cpp`). Instruction-cache maintenance stays on the run view addresses. The shared code
  buffer sizes come from `SplitJIT.CodeBufferBytes` (`SharedCodeBufferManager.cpp`) so that several fit in the arena, which cannot grow.
  With `SplitJIT.Size == 0` (the default) `WritableCodeAddress` is the identity and nothing changes: macOS, the Simulator's ordinary mode
  and a phone without TXM run the old paths. The disk code cache (`CodeCache.cpp`) is not supported in split mode.
  `isa/fexcore/tests/emitter_split_test.cpp` emits through the real emitter into a real double mapping on Linux and compares the bytes
  with an ordinary buffer. Not run on a phone.
- `patches/0005-code-buffer-turnover.diff`: new here. 13 files. Code memory of a fixed size can be used again and again:
  - upstream, a thread inside a callback keeps every code buffer it has used since the callback began, and a sleeping thread keeps the one
    it slept in. `Context::SetReleaseCodeBuffersInCallbacks`, `GetLatestCodeBufferGeneration` and `MoveToLatestCodeBuffer` let the embedder
    take a thread off its old buffer while it is in host code; `isa/fexcore/code_handover.h` is the rule for when that is allowed. Two
    threads that find the same buffer full start one new buffer, not two, and a failed allocation of code memory stops with a message;
  - `VirtualDontNeed` really drops the pages on Darwin, whose `MADV_DONTNEED` keeps their contents: FEXCore drops tables of code addresses
    this way and then depends on reading zero;
  - a thread's lookup cache no longer reserves the 256 MiB of the L2 part while L2 is disabled (the default), and its L1 part is at most
    4 MiB instead of 16 on iOS;
  - the callback entry of patch 0002 stores its stack pointer on every OS, and without FEX's `Source/` directory the CMake project builds
    only the library, so that `isa/fexcore/tests/code_handover_linux.sh` can test all this on arm64 Linux.
- `compat/`: the spike's Darwin shim (`fex_darwin_compat.{h,cpp}`, `malloc.h`, `syscall.h`, `linux/`, `sys/`),
  force-included into every FEX translation unit and into `isa/fexcore`'s C++ sources (FEX headers use `SYS_futex`
  and `MADV_*` inline). Changed from the spike (review round 3): futex emulates Linux on `os_sync_wait_on_address`;
  a wake filtered by bitset (`FUTEX_WAKE_BITSET` without `MATCH_ANY`) wakes every waiter, because `os_sync` cannot
  select by bitset and FEX's `WritePriorityMutex` deadlocked when "wake one writer" woke a reader; `FUTEX_WAIT_BITSET`
  honours its absolute deadline; unknown futex ops and unimplemented syscalls log `[fex compat] ... unimplemented`
  and return ENOSYS. Tested by `isa/fexcore/tests/fex_futex_test`.
- `fex.cmake`: the build (below). It passes `-DCMAKE_SYSTEM_PROCESSOR=arm64` to the nested configure: CMake leaves that
  variable empty when cross-compiling for iOS and FEX's own configure stops with "Unsupported processor type .".
  It also passes `-DCMAKE_CXX_SCAN_FOR_MODULES=OFF` (FEX has no C++ modules; CMake 3.28+ would run a clang-scan-deps pass
  per source and fail wherever the scanner and the compiler do not see the same flags).
- `verify_vendor.sh`: rebuilds `src/` from a FEX clone (`git archive` of the pin and of the four submodules, then the patches) and
  compares. It applies every patch in `patches/` and needs the FEX clone of the X6 spike, which is not in this repository; it was last run
  before patches 0003 to 0005 existed.

FEX's `AGENTS.md` says AI must not be used to generate code for contributions to FEX. All five patches are AI-written, so
they stay a private fork and are rebased by us on every pin bump; an upstream Darwin port would have to be written by
a person.

## Build (`fex.cmake`)

- FEX is its own CMake project (own options, generated headers under its build dir), so it is configured and built in
  `${CMAKE_BINARY_DIR}/third_party/fex-build` with `-DCMAKE_BUILD_TYPE=Release` (`GTA6RT_FEX_BUILD_TYPE`), clang from
  the outer project, `-arch arm64`, LTO/jemalloc/FEX allocator/ccache/tests off.
- The first build runs at **configure time** with `GTA6RT_FEX_JOBS` (default 3) jobs, so it never overlaps the outer
  ninja (project rule: at most `-j3`). Measured: 32.7 s for the whole configure of `build/fexcore-arm64` including
  FEX's 170 steps (load average about 6). It is redone only when the patches, the compat files or the arguments change
  (a stamp holds their hash).
- At build time `gta6rt_fex_libs` re-runs FEX's own ninja (a no-op unless `src/` changed) with the same job count.
- Result: INTERFACE target `gta6rt_fex` (7 static archives: FEXCore, FEXCore_Base, JemallocDummy, fmt, xxhash,
  softfloat_3e, cephes_128bit; include dirs; `ARCHITECTURE_arm64=1`; the compat force-include for C++).
- Warnings: 0 `warning:` lines in FEX's build log.
