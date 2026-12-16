#pragma once

// <mach/mach_vm.h> is `#error unsupported` in the iOS SDK. The vm_* calls with the same meaning exist on every Apple
// 64-bit platform (vm_address_t and vm_size_t are 64 bits on arm64), so iOS uses those; macOS keeps mach_vm_*.
#include <TargetConditionals.h>
#include <mach/mach.h>
#if !TARGET_OS_IPHONE
#include <mach/mach_vm.h>
#endif

#include <cstddef>
#include <cstdint>

namespace rthost::machvm {

// The mapping that holds `address`, or the next one above it. false when there is none.
inline bool region(std::uint64_t address, std::uint64_t& start, std::uint64_t& size,
                   vm_region_basic_info_data_64_t& info) {
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
#if TARGET_OS_IPHONE
    vm_address_t a = static_cast<vm_address_t>(address);
    vm_size_t s = 0;
    const kern_return_t kr = vm_region_64(mach_task_self(), &a, &s, VM_REGION_BASIC_INFO_64,
                                          reinterpret_cast<vm_region_info_t>(&info), &count, &object);
#else
    mach_vm_address_t a = address;
    mach_vm_size_t s = 0;
    const kern_return_t kr = mach_vm_region(mach_task_self(), &a, &s, VM_REGION_BASIC_INFO_64,
                                            reinterpret_cast<vm_region_info_t>(&info), &count, &object);
#endif
    if (kr != KERN_SUCCESS) return false;
    start = a;
    size = s;
    return true;
}

// The kernel copies `bytes` from `from` to `to` by value; false on any fault (nothing is raised in this process).
inline bool read_overwrite(void* to, const void* from, std::size_t bytes) {
#if TARGET_OS_IPHONE
    vm_size_t copied = 0;
    return vm_read_overwrite(mach_task_self(), reinterpret_cast<vm_address_t>(from), bytes,
                             reinterpret_cast<vm_address_t>(to), &copied) == KERN_SUCCESS &&
           copied == bytes;
#else
    mach_vm_size_t copied = 0;
    return mach_vm_read_overwrite(mach_task_self(), reinterpret_cast<mach_vm_address_t>(from), bytes,
                                  reinterpret_cast<mach_vm_address_t>(to), &copied) == KERN_SUCCESS &&
           copied == bytes;
#endif
}

}  // namespace rthost::machvm
