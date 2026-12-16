#pragma once

/*
 * <mach/mach_vm.h> is unavailable on iOS (the header is an #error). The 64-bit vm_* calls take the same arguments and
 * vm_address_t / vm_size_t are 64 bits wide on arm64, so on iOS the mach_vm_* names map onto them. Include this
 * instead of <mach/mach_vm.h>.
 */

#include <TargetConditionals.h>
#include <mach/mach.h>

#if TARGET_OS_IPHONE
#include <mach/vm_map.h>
#define mach_vm_address_t vm_address_t
#define mach_vm_size_t vm_size_t
#define mach_vm_region vm_region_64
#define mach_vm_read_overwrite vm_read_overwrite
#define mach_vm_remap vm_remap
#define mach_vm_deallocate vm_deallocate
#define mach_vm_allocate vm_allocate
#define mach_vm_protect vm_protect
#define mach_vm_map vm_map
#define mach_vm_region_recurse vm_region_recurse_64
#else
#include <mach/mach_vm.h>
#endif
