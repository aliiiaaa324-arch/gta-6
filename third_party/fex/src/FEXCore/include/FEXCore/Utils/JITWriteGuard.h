// SPDX-License-Identifier: MIT
#pragma once

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

// iOS has no per-thread write toggle: pthread_jit_write_protect_np is API_UNAVAILABLE(ios). Code buffers there are plain
// RWX anonymous mappings (see ExecMapFlags in AllocatorHooks.h) that the kernel only grants to a process that is being
// debugged (CS_DEBUGGED), and every thread of such a process may write them, so the guard has nothing to do.
#if defined(__APPLE__) && defined(__aarch64__) && !TARGET_OS_IPHONE
#include <pthread.h>

namespace FEXCore::Utils {
// MAP_JIT memory on Apple silicon macOS is per-thread either writable or executable.
// Code writers hold this guard; nesting is counted so only the outermost scope toggles.
class JITWriteGuard final {
public:
  JITWriteGuard() {
    if (Depth()++ == 0) {
      pthread_jit_write_protect_np(0);
    }
  }
  ~JITWriteGuard() {
    if (--Depth() == 0) {
      pthread_jit_write_protect_np(1);
    }
  }
  JITWriteGuard(const JITWriteGuard&) = delete;
  JITWriteGuard& operator=(const JITWriteGuard&) = delete;

private:
  static int& Depth() {
    static thread_local int D = 0;
    return D;
  }
};
} // namespace FEXCore::Utils
#else
namespace FEXCore::Utils {
class JITWriteGuard final {
public:
  // User-provided (not "= default") so a guard variable that is only there for its scope is not an unused variable.
  JITWriteGuard() {}
  ~JITWriteGuard() {}
  JITWriteGuard(const JITWriteGuard&) = delete;
  JITWriteGuard& operator=(const JITWriteGuard&) = delete;
};
} // namespace FEXCore::Utils
#endif
