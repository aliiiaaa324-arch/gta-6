// Which ways of giving a process a writable alias of its own executable memory does this system allow?
//
// The JIT of an iPhone with TXM (iOS 26 on A15 and newer) has to write its code through one mapping and run it through another
// mapping of the same pages, never both through one (see ios/STATUS.md, "JIT on a phone with TXM"). This program asks the system
// which such layouts it accepts, one variant per process, so that a variant the kernel refuses or kills does not hide the others.
// It runs in CI inside the iOS Simulator (a Mac kernel) as information: it decides whether the Simulator can stand in for a phone
// when the split JIT is tested. It does not prove anything about a phone.
//
//   split_view_probe N     run variant N (1 to 4) and print one line: "variant N <name>: <outcome>"
//   split_view_probe       print the list of variants
//
// Exit status 0 only when the variant ran the code through both views and saw both results.

#include <dlfcn.h>
#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/vm_map.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#if !defined(__arm64__)
#error "this probe runs arm64 code"
#endif

#ifndef MAP_JIT
#define MAP_JIT 0x800
#endif

#define REGION 0x4000  // one 16 KiB page

static const uint32_t kReturn42[] = {0x52800540u /* mov w0, #42 */, 0xD65F03C0u /* ret */};
static const uint32_t kReturn99[] = {0x52800C60u /* mov w0, #99 */, 0xD65F03C0u /* ret */};

typedef int (*Fn)(void);

static void jit_mode(int executable) {
    // The iOS SDK declares pthread_jit_write_protect_np unavailable although the Simulator's libsystem has it.
    static void (*toggle)(int);
    if (!toggle) toggle = (void (*)(int))dlsym(RTLD_DEFAULT, "pthread_jit_write_protect_np");
    if (toggle) toggle(executable);
}

static int fail_kr(const char* step, kern_return_t kr) {
    printf("%s failed, kern_return %d (%s)\n", step, kr, mach_error_string(kr));
    return 2;
}

static int fail_errno(const char* step) {
    printf("%s failed, errno %d (%s)\n", step, errno, strerror(errno));
    return 2;
}

static int finish(int first, int second) {
    printf("ran both views: %d then %d%s\n", first, second, (first == 42 && second == 99) ? "" : " (expected 42 then 99)");
    return (first == 42 && second == 99) ? 0 : 3;
}

// 1: plain read/write memory; a second mapping of the same pages made with vm_remap and protected read+execute. Code is written
//    through the first, run through the second. This is the layout the TXM debugger protocol uses.
static int variant_anon_rw_remap_rx(void) {
    void* rw = mmap(NULL, REGION, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (rw == MAP_FAILED) return fail_errno("mmap read+write");
    vm_address_t rx = 0;
    vm_prot_t cur = 0, max = 0;
    kern_return_t kr = vm_remap(mach_task_self(), &rx, REGION, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (vm_address_t)rw, FALSE, &cur, &max,
                                VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) return fail_kr("vm_remap", kr);
    printf("remap ok: source %p, alias %p, protections %d/%d\n", rw, (void*)rx, cur, max);
    kr = vm_protect(mach_task_self(), rx, REGION, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS) return fail_kr("vm_protect alias read+execute", kr);
    memcpy(rw, kReturn42, sizeof kReturn42);
    sys_icache_invalidate((void*)rx, REGION);
    fflush(stdout);
    const int first = ((Fn)rx)();
    memcpy(rw, kReturn99, sizeof kReturn99);
    sys_icache_invalidate((void*)rx, REGION);
    const int second = ((Fn)rx)();
    return finish(first, second);
}

// 2: a MAP_JIT region that is run in place, and a read/write alias of it made with vm_remap. Code is written through the alias only.
//    If the system accepts this, it can stand in for the split layout of a TXM phone.
static int variant_jit_run_in_place_alias_rw(void) {
    void* jit = mmap(NULL, REGION, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE | MAP_JIT, -1, 0);
    if (jit == MAP_FAILED) return fail_errno("mmap read+write+execute MAP_JIT");
    vm_address_t alias = 0;
    vm_prot_t cur = 0, max = 0;
    kern_return_t kr = vm_remap(mach_task_self(), &alias, REGION, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (vm_address_t)jit, FALSE, &cur, &max,
                                VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) return fail_kr("vm_remap of the MAP_JIT region", kr);
    printf("remap ok: source %p, alias %p, protections %d/%d\n", jit, (void*)alias, cur, max);
    kr = vm_protect(mach_task_self(), alias, REGION, FALSE, VM_PROT_READ | VM_PROT_WRITE);
    if (kr != KERN_SUCCESS) return fail_kr("vm_protect alias read+write", kr);
    jit_mode(1);  // this thread may run the MAP_JIT region and may not write it
    memcpy((void*)alias, kReturn42, sizeof kReturn42);
    sys_icache_invalidate(jit, REGION);
    fflush(stdout);
    const int first = ((Fn)jit)();
    memcpy((void*)alias, kReturn99, sizeof kReturn99);
    sys_icache_invalidate(jit, REGION);
    const int second = ((Fn)jit)();
    return finish(first, second);
}

// 3: a MAP_JIT region written in place, and a read+execute alias of it made with vm_remap. Code is run through the alias.
static int variant_jit_write_in_place_alias_rx(void) {
    void* jit = mmap(NULL, REGION, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE | MAP_JIT, -1, 0);
    if (jit == MAP_FAILED) return fail_errno("mmap read+write+execute MAP_JIT");
    vm_address_t alias = 0;
    vm_prot_t cur = 0, max = 0;
    kern_return_t kr = vm_remap(mach_task_self(), &alias, REGION, 0, VM_FLAGS_ANYWHERE, mach_task_self(), (vm_address_t)jit, FALSE, &cur, &max,
                                VM_INHERIT_NONE);
    if (kr != KERN_SUCCESS) return fail_kr("vm_remap of the MAP_JIT region", kr);
    kr = vm_protect(mach_task_self(), alias, REGION, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
    if (kr != KERN_SUCCESS) return fail_kr("vm_protect alias read+execute", kr);
    jit_mode(0);
    memcpy(jit, kReturn42, sizeof kReturn42);
    jit_mode(1);
    sys_icache_invalidate((void*)alias, REGION);
    fflush(stdout);
    const int first = ((Fn)alias)();
    jit_mode(0);
    memcpy(jit, kReturn99, sizeof kReturn99);
    jit_mode(1);
    sys_icache_invalidate((void*)alias, REGION);
    const int second = ((Fn)alias)();
    return finish(first, second);
}

// 4: the layout every Mac and Simulator JIT uses today: one MAP_JIT mapping, writable or executable per thread. The baseline.
static int variant_jit_toggle(void) {
    void* jit = mmap(NULL, REGION, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE | MAP_JIT, -1, 0);
    if (jit == MAP_FAILED) return fail_errno("mmap read+write+execute MAP_JIT");
    jit_mode(0);
    memcpy(jit, kReturn42, sizeof kReturn42);
    jit_mode(1);
    sys_icache_invalidate(jit, REGION);
    fflush(stdout);
    const int first = ((Fn)jit)();
    jit_mode(0);
    memcpy(jit, kReturn99, sizeof kReturn99);
    jit_mode(1);
    sys_icache_invalidate(jit, REGION);
    const int second = ((Fn)jit)();
    return finish(first, second);
}

static const struct {
    const char* name;
    int (*run)(void);
} kVariants[] = {
    {"plain memory, executable alias (the TXM layout)", variant_anon_rw_remap_rx},
    {"MAP_JIT run in place, writable alias", variant_jit_run_in_place_alias_rw},
    {"MAP_JIT written in place, executable alias", variant_jit_write_in_place_alias_rx},
    {"MAP_JIT with the per-thread toggle (what the Simulator runs today)", variant_jit_toggle},
};

int main(int argc, char** argv) {
    const int count = (int)(sizeof kVariants / sizeof kVariants[0]);
    if (argc < 2) {
        for (int i = 0; i < count; i++) printf("%d: %s\n", i + 1, kVariants[i].name);
        return 0;
    }
    const int n = atoi(argv[1]);
    if (n < 1 || n > count) {
        fprintf(stderr, "no variant %s\n", argv[1]);
        return 64;
    }
    printf("variant %d, %s:\n", n, kVariants[n - 1].name);
    fflush(stdout);
    return kVariants[n - 1].run();
}
