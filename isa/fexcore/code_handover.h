// Keeping FEXCore's code buffers reusable.
//
// FEXCore never takes a single block out of a code buffer. When a buffer is full it starts a new one, and frees the old one when the
// last thread has left it. A guest thread of this port would never leave: everything it runs is inside a host->guest call, for which
// FEXCore keeps all the buffers used since (SetReleaseCodeBuffersInCallbacks turns that off), and most threads sleep in a host call that
// the JIT made, so their stack returns into the buffer they were in. On a phone all code memory is one fixed arena of a few buffers
// (jit_arena.h): it would be filled once, and then the engine would stop.
//
// So a guest thread is always in one of two places. In guest code only the thread itself changes buffers. In host code it needs nothing of
// its buffer until it returns, so any thread may move it to the newest one (sweep), and it moves itself if it comes in late. A thunk that
// finds its thread moved does not return into the JIT but goes on through FEX's dispatcher.
//
// Only FEXCore's public headers are used here: tests/code_handover_test.cpp runs this file on arm64 Linux.
#pragma once

#include <FEXCore/Core/Context.h>
#include <FEXCore/Debug/InternalThreadState.h>

#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace gta6rt::fex {

// One guest thread, as the others see it.
struct CodeSeat {
    enum Place : uint32_t { kHost, kGuest, kMoving };
    std::atomic<uint32_t> place{kGuest};
    FEXCore::Core::InternalThreadState* thread = nullptr;
    CodeSeat* prev = nullptr;
    CodeSeat* next = nullptr;
};

class CodeHandover {
public:
    // Before the first guest thread.
    void start(FEXCore::Context::Context& ctx) {
        ctx.SetReleaseCodeBuffersInCallbacks(true);
        ctx_ = &ctx;
        latest_ = &ctx.GetLatestCodeBufferGeneration();
    }

    // The calling thread becomes a guest thread, or stops being one. It is in host code both times.
    void attach(CodeSeat& s, FEXCore::Core::InternalThreadState* thread) {
        s.thread = thread;
        {
            std::lock_guard<std::mutex> l(m_);
            s.next = first_;
            if (first_) first_->prev = &s;
            first_ = &s;
        }
        to_host(s);  // until here the seat says kGuest, so no other thread has touched it
    }

    void detach(CodeSeat& s) {
        std::lock_guard<std::mutex> l(m_);
        if (s.next) s.next->prev = s.prev;
        (s.prev ? s.prev->next : first_) = s.next;
        s.prev = s.next = nullptr;
    }

    // The calling thread has come out of guest code. Returns the number of the buffer that its JIT frame, if it has one, is in.
    uint64_t to_host(CodeSeat& s) {
        const uint64_t buffer = s.thread->CodeBufferGeneration;
        // In this order: either this thread sees the new buffer, or the sweep that follows a new buffer sees this thread here.
        s.place.store(CodeSeat::kHost);
        if (buffer != latest_->load()) move(s);
        return buffer;
    }

    // The calling thread goes into guest code. With the number to_host() returned: false when that JIT frame must not be returned into.
    bool to_guest(CodeSeat& s, uint64_t buffer = 0) {
        uint32_t host = CodeSeat::kHost;
        while (!s.place.compare_exchange_weak(host, CodeSeat::kGuest)) {
            if (host == CodeSeat::kGuest) __builtin_trap();  // guest code called from inside FEXCore
            if (host == CodeSeat::kMoving) usleep(20);
            host = CodeSeat::kHost;
        }
        return s.thread->CodeBufferGeneration == buffer;
    }

    static bool in_guest(const CodeSeat& s) { return s.place.load(std::memory_order_relaxed) == CodeSeat::kGuest; }

    // The calling thread, in guest code, is about to compile and holds no lock of FEXCore.
    void before_compile(CodeSeat& s) {
        const uint64_t latest = latest_->load();
        if (s.thread->CodeBufferGeneration != latest) ctx_->MoveToLatestCodeBuffer(s.thread);
        if (swept_.load(std::memory_order_relaxed) != latest) sweep();
    }

    // Moves every thread that is in host code to the newest buffer.
    void sweep() {
        std::unique_lock<std::mutex> l(m_, std::try_to_lock);
        if (!l) return;  // another thread is at it, or the list is changing: before_compile() asks again
        const uint64_t latest = latest_->load();
        for (CodeSeat* s = first_; s; s = s->next) move(*s);
        swept_.store(latest, std::memory_order_relaxed);
    }

    // The calling thread needs room for a new buffer. Threads in host code are moved off the old ones here, the others leave them at their
    // next host call or compilation. False: there is still no room after `timeout_ms`.
    template <typename HasRoom>
    bool wait_for_room(HasRoom&& has_room, unsigned timeout_ms) {
        for (unsigned ms = 0; !has_room(); ++ms) {
            if (ms >= timeout_ms) return false;
            sweep();
            usleep(1000);
        }
        return true;
    }

private:
    void move(CodeSeat& s) {
        uint32_t host = CodeSeat::kHost;
        if (!s.place.compare_exchange_strong(host, CodeSeat::kMoving)) return;
        ctx_->MoveToLatestCodeBuffer(s.thread);
        s.place.store(CodeSeat::kHost);
    }

    FEXCore::Context::Context* ctx_ = nullptr;
    const std::atomic<uint64_t>* latest_ = nullptr;
    std::atomic<uint64_t> swept_{0};
    std::mutex m_;  // the list
    CodeSeat* first_ = nullptr;
};

}  // namespace gta6rt::fex
