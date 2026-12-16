#import <Metal/Metal.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <os/proc.h>
#endif

#include "metal_memory.h"

namespace gta6rt::metal_memory {

namespace {
id<MTLDevice> device() {
    static id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    return d;
}
}  // namespace

Sizes query() {
    Sizes s;
    id<MTLDevice> d = device();
    if (!d) return s;
    s.valid = true;
    s.current_allocated = [d currentAllocatedSize];
#if TARGET_OS_IPHONE
    // iOS has no recommendedMaxWorkingSetSize: the GPU shares the app's memory limit (jetsam), so what the GPU may hold
    // is what it holds now plus what the whole process may still allocate before the limit.
    s.recommended_working_set = s.current_allocated + os_proc_available_memory();
#else
    s.recommended_working_set = [d recommendedMaxWorkingSetSize];
#endif
    return s;
}

}  // namespace gta6rt::metal_memory
