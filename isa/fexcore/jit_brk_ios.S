// The two "JIT calls" an iPhone with TXM needs from the debugger, as StikDebug's universal.js script defines them (the script's header
// comment gives these exact instructions). Each one is a break instruction with the command number in x16; the debugger, which is
// attached to this very process, stops it there, does the work, steps the program counter over the break and lets the thread go on to
// the `ret`. Calling either of them without a debugger attached ends the process, so jit_split_ios.cpp only calls them after
// csops reports CS_DEBUGGED.
//
//   void* gta6rt_jit26_prepare_region(void* addr, size_t len)   x16 = 1   x0 = start, x1 = length; the debugger prepares every page
//                                                                         of the range and leaves the start address in x0
//   void  gta6rt_jit26_detach(void)                             x16 = 0   the debugger detaches
//
// (command 2, "send a script", is not used.)

.text

.globl _gta6rt_jit26_prepare_region
.p2align 2
_gta6rt_jit26_prepare_region:
    mov x16, #1
    brk #0xf00d
    ret

.globl _gta6rt_jit26_detach
.p2align 2
_gta6rt_jit26_detach:
    mov x16, #0
    brk #0xf00d
    ret
