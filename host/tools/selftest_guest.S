// Guest x86-64 code (Win64 ABI) for the in-app engine self-test (host/src/ios_selftest.cpp). It is assembled with GNU as on
// any machine by host/tools/gen_selftest_guest.py into host/src/ios_selftest_guest.inc, which is committed, so no x86
// toolchain is needed to build the app. Position independent: every reference is a relative branch or a [rip + label] inside
// this one section, so the blob can be copied to any address. The functions are first run natively by
// host/tools/test_selftest_guest.sh (a Linux x86-64 harness with ms_abi) before they are trusted as expected values; on the
// phone they only ever run through FEXCore.
        .intel_syntax noprefix
        .text

// uint64 st_add3(a, b, c) = a + 2b + 4c
        .p2align 4, 0xcc
        .globl st_add3
st_add3:
        lea     rax, [rcx + rdx*2]
        lea     rax, [rax + r8*4]
        ret

// uint64 st_sum_to_n(n) = n + (n-1) + ... + 1, a counted loop (the JIT's hot path)
        .p2align 4, 0xcc
        .globl st_sum_to_n
st_sum_to_n:
        xor     eax, eax
        test    rcx, rcx
        jz      2f
1:      add     rax, rcx
        dec     rcx
        jnz     1b
2:      ret

// double st_fmuladd(double a, double b, double c) = sqrt(a*b + c), arguments and result in xmm
        .p2align 4, 0xcc
        .globl st_fmuladd
st_fmuladd:
        mulsd   xmm0, xmm1
        addsd   xmm0, xmm2
        sqrtsd  xmm0, xmm0
        ret

// uint64 st_bits(x) = popcnt(x) | bsr(x) << 8   (x != 0)
        .p2align 4, 0xcc
        .globl st_bits
st_bits:
        popcnt  rax, rcx
        bsr     rdx, rcx
        shl     rdx, 8
        or      rax, rdx
        ret

// uint64 st_copy(dst, src, n): rep movsb, rdi/rsi (callee-saved in Win64) preserved; returns n
        .p2align 4, 0xcc
        .globl st_copy
st_copy:
        push    rdi
        push    rsi
        mov     rdi, rcx
        mov     rsi, rdx
        mov     rcx, r8
        rep movsb
        pop     rsi
        pop     rdi
        mov     rax, r8
        ret

// uint64 st_cmpxchg(ptr, expected, desired): lock cmpxchg, returns the value found there
        .p2align 4, 0xcc
        .globl st_cmpxchg
st_cmpxchg:
        mov     rax, rdx
        lock cmpxchg qword ptr [rcx], r8
        ret

// uint64 st_xadd(ptr, delta): lock xadd, returns the value before the add
        .p2align 4, 0xcc
        .globl st_xadd
st_xadd:
        lock xadd qword ptr [rcx], rdx
        mov     rax, rdx
        ret

// uint64 st_call_host(fn, x) = fn(x): a call out of guest code (through a thunk on the phone), with shadow space
        .p2align 4, 0xcc
        .globl st_call_host
st_call_host:
        sub     rsp, 0x28
        mov     rax, rcx
        mov     rcx, rdx
        call    rax
        add     rsp, 0x28
        ret

// void st_vec(float out[4], const float a[4], const float b[4]): out = a*b + a (SSE, unaligned loads)
        .p2align 4, 0xcc
        .globl st_vec
st_vec:
        movups  xmm0, xmmword ptr [rdx]
        movups  xmm1, xmmword ptr [r8]
        mulps   xmm0, xmm1
        movups  xmm2, xmmword ptr [rdx]
        addps   xmm0, xmm2
        movups  xmmword ptr [rcx], xmm0
        xor     eax, eax
        ret

// uint64 st_fib(n): naive recursion (calls, returns, the guest stack)
        .p2align 4, 0xcc
        .globl st_fib
st_fib:
.Lfib:
        cmp     rcx, 2
        jb      1f
        push    rbx
        sub     rsp, 0x30
        mov     rbx, rcx
        lea     rcx, [rbx - 1]
        call    .Lfib
        mov     qword ptr [rsp + 0x20], rax
        lea     rcx, [rbx - 2]
        call    .Lfib
        add     rax, qword ptr [rsp + 0x20]
        add     rsp, 0x30
        pop     rbx
        ret
1:      mov     rax, rcx
        ret

// uint64 st_avx2(out[8 x int32], a[8 x int32], b[8 x int32]): out = a*b + a with 256-bit integer AVX2, returns 0.
// Only run when the host reports AVX2 for the guest (the fault path is not installed by the self-test).
        .p2align 4, 0xcc
        .globl st_avx2
st_avx2:
        vmovdqu ymm0, ymmword ptr [rdx]
        vmovdqu ymm1, ymmword ptr [r8]
        vpmulld ymm1, ymm0, ymm1
        vpaddd  ymm1, ymm1, ymm0
        vmovdqu ymmword ptr [rcx], ymm1
        vzeroupper
        xor     eax, eax
        ret

// ---- structured exception handling (run through seh/ on the phone only; the native Linux harness has no Windows unwinder) ----
// The host builds RUNTIME_FUNCTION / UNWIND_INFO for these at run time (host/src/ios_selftest.cpp), so the code below is the
// compiled shape of  __try { RaiseException } __except { return 0x55; }  and  __try { } __finally { counter++ }.
// `tbl` (rcx of the entry points) is a 64-byte table in host memory:
//   +0 RaiseException thunk  +16 count of termination-handler runs  +24 last exception code seen by the handler
//   +32 ExceptionInformation[1] of that record  +40 count of handler runs

// EXCEPTION_ROUTINE st_seh_handler(rec, establisher_frame, context, dispatcher): the language handler of st_seh_catch and
// st_seh_fault. Its handler data (dispatcher + 0x38 points at it) is { landing address, RtlUnwindEx thunk, tbl }.
// While unwinding it only says "continue the search"; otherwise it records the exception and unwinds to the landing address.
// RtlUnwindEx starts walking at its caller, this handler, so the handler has unwind data of its own (sub rsp, 0x38).
        .p2align 4, 0xcc
        .globl st_seh_handler
st_seh_handler:
        sub     rsp, 0x38
        test    dword ptr [rcx + 4], 6
        jnz     3f
        mov     r10, qword ptr [r9 + 0x38]
        mov     rax, qword ptr [r10 + 16]
        mov     r11d, dword ptr [rcx]
        mov     qword ptr [rax + 24], r11
        mov     r11, qword ptr [rcx + 0x28]
        mov     qword ptr [rax + 32], r11
        inc     qword ptr [rax + 40]
        mov     r11, qword ptr [r9 + 0x28]
        mov     qword ptr [rsp + 0x20], r11
        mov     r11, qword ptr [r9 + 0x40]
        mov     qword ptr [rsp + 0x28], r11
        mov     rax, qword ptr [r10 + 8]
        mov     r8, rcx
        mov     rcx, rdx
        mov     rdx, qword ptr [r10]
        mov     r9d, 0x55
        call    rax
3:      mov     eax, 1
        add     rsp, 0x38
        ret

// EXCEPTION_ROUTINE st_seh_finally(...): the termination handler of st_seh_mid. Handler data: { tbl }.
        .p2align 4, 0xcc
        .globl st_seh_finally
st_seh_finally:
        test    dword ptr [rcx + 4], 6
        jz      1f
        mov     rax, qword ptr [r9 + 0x38]
        mov     rax, qword ptr [rax]
        inc     qword ptr [rax + 16]
1:      mov     eax, 1
        ret

// The three functions below are compiled the way a compiler for Windows does it: their frames name __C_specific_handler, and a table of
// scopes names the filter and the __finally (host/src/ios_selftest.cpp makes both).
// LONG st_seh_filter(EXCEPTION_POINTERS*, establisher_frame): the filter of an __except in st_seh_catch and st_seh_fault, whose frames
// keep `tbl` at +0x30. Records the exception as st_seh_handler does and answers with tbl +48.
        .p2align 4, 0xcc
        .globl st_seh_filter
st_seh_filter:
        mov     r8, qword ptr [rdx + 0x30]
        mov     rcx, qword ptr [rcx]
        mov     eax, dword ptr [rcx]
        mov     qword ptr [r8 + 24], rax
        mov     rax, qword ptr [rcx + 0x28]
        mov     qword ptr [r8 + 32], rax
        inc     qword ptr [r8 + 40]
        mov     eax, dword ptr [r8 + 48]
        ret

// void st_seh_leave(abnormal, establisher_frame): the __finally of st_seh_try_finally; counts only an abnormal end.
        .p2align 4, 0xcc
        .globl st_seh_leave
st_seh_leave:
        mov     r8, qword ptr [rdx + 0x30]
        movzx   ecx, cl
        add     qword ptr [r8 + 16], rcx
        ret

// uint64 st_seh_try(tbl, mode): __try { mode 0: raise 0xE0000001, mode 1: st_seh_try_finally, mode 2: a write to address 0x10,
// mode 3: [tbl + 0x38] = [tbl + 0x38](tbl, 3, 5, 7), the function there called }
// __except (st_seh_filter) { return the exception's code; }. 1 when nothing was caught.
        .p2align 4, 0xcc
        .globl st_seh_try
st_seh_try:
        sub     rsp, 0x38
        mov     qword ptr [rsp + 0x30], rcx
st_seh_try_begin:
        cmp     edx, 1
        je      1f
        ja      2f
        mov     rax, qword ptr [rcx]
        mov     ecx, 0xE0000001
        xor     edx, edx
        xor     r8d, r8d
        xor     r9d, r9d
        call    rax
        jmp     3f
1:      call    .Ltry_finally
        jmp     3f
2:      cmp     edx, 3
        je      4f
        mov     eax, 0x10
        mov     qword ptr [rax], 1
4:      mov     r8d, 5
        mov     r9d, 7
        call    qword ptr [rcx + 0x38]
        mov     rcx, qword ptr [rsp + 0x30]
        mov     qword ptr [rcx + 0x38], rax
3:      nop
st_seh_try_end:
        mov     eax, 1
        add     rsp, 0x38
        ret
st_seh_try_land:
        add     rsp, 0x38
        ret

// uint64 st_seh_try_finally(tbl): __try { __try { raise 0xE0000002 } __finally { st_seh_leave } } __finally { st_seh_leave }
        .p2align 4, 0xcc
        .globl st_seh_try_finally
st_seh_try_finally:
.Ltry_finally:
        sub     rsp, 0x38
        mov     qword ptr [rsp + 0x30], rcx
st_seh_try_finally_begin:
        mov     rax, qword ptr [rcx]
        mov     ecx, 0xE0000002
        xor     edx, edx
        xor     r8d, r8d
        xor     r9d, r9d
        call    rax
        nop
st_seh_try_finally_end:
        mov     eax, 2
        add     rsp, 0x38
        ret

// LONG st_seh_veh(EXCEPTION_POINTERS*): a vectored handler that sets the context's rax to 0x100 for exception 0xE0000003 and
// continues execution (-1); any other exception is left alone (0).
        .p2align 4, 0xcc
        .globl st_seh_veh
st_seh_veh:
        mov     rdx, qword ptr [rcx]
        cmp     dword ptr [rdx], 0xE0000003
        jne     1f
        mov     rax, qword ptr [rcx + 8]
        mov     qword ptr [rax + 0x78], 0x100
        mov     eax, -1
        ret
1:      xor     eax, eax
        ret

// uint64 st_seh_catch(tbl, mode): mode 0 raises 0xE0000001 here, mode 1 calls st_seh_mid (which raises 0xE0000002 under a
// termination handler). The handler unwinds to st_seh_catch_land with rax = 0x55; falling through means nothing was caught (1).
        .p2align 4, 0xcc
        .globl st_seh_catch
st_seh_catch:
.Lcatch:
        sub     rsp, 0x38
        test    edx, edx
        jnz     1f
        mov     rax, qword ptr [rcx]
        mov     ecx, 0xE0000001
        xor     edx, edx
        xor     r8d, r8d
        xor     r9d, r9d
        call    rax
        jmp     2f
1:      call    .Lmid
2:      mov     eax, 1
        add     rsp, 0x38
        ret
st_seh_catch_land:
        add     rsp, 0x38
        ret

// uint64 st_seh_mid(tbl): raises 0xE0000002; has a termination handler (st_seh_finally) but no exception handler.
        .p2align 4, 0xcc
        .globl st_seh_mid
st_seh_mid:
.Lmid:
        sub     rsp, 0x38
        mov     rax, qword ptr [rcx]
        mov     ecx, 0xE0000002
        xor     edx, edx
        xor     r8d, r8d
        xor     r9d, r9d
        call    rax
        mov     eax, 2
        add     rsp, 0x38
        ret

// uint64 st_seh_fault(tbl): writes to address 0x10 (a hardware access violation, not a RaiseException call); the handler
// unwinds to st_seh_fault_land with rax = 0x55.
        .p2align 4, 0xcc
        .globl st_seh_fault
st_seh_fault:
        sub     rsp, 0x38
        mov     eax, 0x10
        mov     qword ptr [rax], 1
        mov     eax, 1
        add     rsp, 0x38
        ret
st_seh_fault_land:
        add     rsp, 0x38
        ret

// uint64 st_seh_veh_call(tbl): raises 0xE0000003 and returns rax as the vectored handler left it in the context (0x100).
        .p2align 4, 0xcc
        .globl st_seh_veh_call
st_seh_veh_call:
        sub     rsp, 0x28
        mov     rax, qword ptr [rcx]
        mov     ecx, 0xE0000003
        xor     edx, edx
        xor     r8d, r8d
        xor     r9d, r9d
        call    rax
        add     rsp, 0x28
        ret

// uint64 st_seh_loop(tbl, n): n times st_seh_catch (mode = n & 1); returns the sum of what they returned. One guest call
// that raises, unwinds and resumes n times in a row: a leak of guest stack or of call levels shows as a crash or a wrong sum.
        .p2align 4, 0xcc
        .globl st_seh_loop
st_seh_loop:
        push    rbx
        push    rsi
        push    rdi
        sub     rsp, 0x20
        mov     rsi, rcx
        mov     rdi, rdx
        xor     ebx, ebx
1:      test    rdi, rdi
        jz      2f
        mov     rcx, rsi
        mov     edx, edi
        and     edx, 1
        call    .Lcatch
        add     rbx, rax
        dec     rdi
        jmp     1b
2:      mov     rax, rbx
        add     rsp, 0x20
        pop     rdi
        pop     rsi
        pop     rbx
        ret

        .p2align 4, 0xcc
        .globl st_seh_end
st_seh_end:
        int3
