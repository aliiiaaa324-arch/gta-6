// SPDX-License-Identifier: MIT
#pragma once

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

// An iOS device has no per-thread write toggle: pthread_jit_write_protect_np is API_UNAVAILABLE(ios). Code buffers there are
// plain RWX anonymous mappings (see ExecMapFlags in AllocatorHooks.h) that the kernel only grants to a process that is being
// debugged (CS_DEBUGGED), and every thread of such a process may write them, so the guard has nothing to do.
// The iOS Simulator is different: it runs on the macOS kernel, which refuses plain RWX and offers MAP_JIT with the toggle.
#if defined(__APPLE__) && defined(__aarch64__) && (!TARGET_OS_IPHONE || TARGET_OS_SIMULATOR)
#include <pthread.h>
#if TARGET_OS_SIMULATOR
#include <dlfcn.h>
#endif

namespace FEXCore::Utils {
// The calling thread's MAP_JIT write protection: 0 = writable, 1 = executable.
inline void SetJITWriteProtect(int Enabled) {
#if TARGET_OS_SIMULATOR
  // The iOS SDK declares pthread_jit_write_protect_np unavailable, Simulator included, although the Simulator's libsystem has
  // it. It is looked up once instead of called directly. If it is missing, writing JIT memory will fault at once, loudly.
  using ToggleFn = void (*)(int);
  static const ToggleFn Toggle = reinterpret_cast<ToggleFn>(dlsym(RTLD_DEFAULT, "pthread_jit_write_protect_np"));
  if (Toggle) {
    Toggle(Enabled);
  }
#else
  pthread_jit_write_protect_np(Enabled);
#endif
}

// MAP_JIT memory on Apple silicon macOS is per-thread either writable or executable.
// Code writers hold this guard; nesting is counted so only the outermost scope toggles.
class JITWriteGuard final {
public:
  JITWriteGuard() {
    if (Depth()++ == 0) {
      SetJITWriteProtect(0);
    }
  }
  ~JITWriteGuard() {
    if (--Depth() == 0) {
      SetJITWriteProtect(1);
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
