#include "NativeMemoryBudget.h"
#include "StreamingBudget.h"
#include <os/proc.h>
int64_t via_ios_streaming_budget(int64_t engine_available, uint64_t reserve) {
 return pg_streaming_resource_budget(engine_available, os_proc_available_memory(), reserve);
}
