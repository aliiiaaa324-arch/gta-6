#pragma once
#include <TargetConditionals.h>
#if TARGET_OS_IOS
#include <mach/mach.h>
#include <mach/vm_map.h>
#define mach_vm_address_t vm_address_t
#define mach_vm_size_t vm_size_t
#define mach_vm_offset_t vm_offset_t
#define mach_vm_map vm_map
#define mach_vm_allocate vm_allocate
#define mach_vm_deallocate vm_deallocate
#define mach_vm_region vm_region_64
#define mach_vm_remap vm_remap
#define mach_vm_read_overwrite vm_read_overwrite
#define mach_vm_write vm_write
#else
#include <mach/mach_vm.h>
#endif
