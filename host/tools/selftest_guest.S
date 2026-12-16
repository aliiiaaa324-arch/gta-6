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
