// Guest x86-64 functions for the code memory tests. All are Win64: arguments in rcx and rdx, result in rax.
#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace turnover {

class Writer {
public:
    explicit Writer(uint8_t* at) : begin_(at), at_(at) {}
    Writer& bytes(std::initializer_list<uint8_t> b) {
        for (uint8_t v : b) *at_++ = v;
        return *this;
    }
    Writer& u32(uint32_t v) { return raw(&v, 4); }
    Writer& u64(uint64_t v) { return raw(&v, 8); }
    size_t size() const { return static_cast<size_t>(at_ - begin_); }

private:
    Writer& raw(const void* p, size_t n) {
        memcpy(at_, p, n);
        at_ += n;
        return *this;
    }
    uint8_t* begin_;
    uint8_t* at_;
};

inline uint32_t step_constant(uint32_t seed, uint32_t step) {
    return (seed * 2654435761u + step * 40503u) & 0x7fffffffu;
}

constexpr size_t fn_bytes(uint32_t steps) {
    return 64 + size_t(steps) * 24;
}

// f(a, b) = value(seed, steps, a, b) + callee(a, b). The pushfq is there because it becomes a lot of host code.
inline size_t write_fn(uint8_t* at, uint32_t seed, uint32_t steps, uint64_t callee) {
    Writer w(at);
    w.bytes({0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xC8});  // sub rsp,28h; mov rax,rcx
    for (uint32_t i = 0; i < steps; ++i) {
        w.bytes({0x48, 0x6B, 0xC0, 0x21, 0x48, 0x05}).u32(step_constant(seed, i));  // imul rax,rax,33; add rax,imm32
        w.bytes({0x9C, 0x48, 0x8D, 0x64, 0x24, 0x08});                              // pushfq; lea rsp,[rsp+8]
        w.bytes({0x48, 0xC1, 0xC0, 0x07, 0x48, 0x31, 0xD0});                        // rol rax,7; xor rax,rdx
    }
    w.bytes({0x48, 0x89, 0x44, 0x24, 0x20, 0x48, 0xB8}).u64(callee);        // mov [rsp+20h],rax; mov rax,callee
    w.bytes({0xFF, 0xD0, 0x48, 0x03, 0x44, 0x24, 0x20});                    // call rax; add rax,[rsp+20h]
    w.bytes({0x48, 0x83, 0xC4, 0x28, 0xC3});                                // add rsp,28h; ret
    return w.size();
}

inline uint64_t value(uint32_t seed, uint32_t steps, uint64_t a, uint64_t b) {
    uint64_t r = a;
    for (uint32_t i = 0; i < steps; ++i) {
        r = r * 33 + step_constant(seed, i);
        r = ((r << 7) | (r >> 57)) ^ b;
    }
    return r;
}

// f(flag, b): spins until *flag is not 0 without leaving guest code, then returns b + 1.
inline size_t write_spin(uint8_t* at) {
    Writer w(at);
    w.bytes({0xF3, 0x90, 0x83, 0x39, 0x00, 0x74, 0xF9});  // spin: pause; cmp dword [rcx],0; je spin
    w.bytes({0x48, 0x8D, 0x42, 0x01, 0xC3});              // lea rax,[rdx+1]; ret
    return w.size();
}

}  // namespace turnover
