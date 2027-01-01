// What a Metal encoder already holds. Every draw used to hand over all it needs, whatever the draw before it had left there: the pipeline, the
// depth state, the viewport, each descriptor table, the push data of both stages, some twenty calls. Most of it is the same from one draw to
// the next, and each call costs the processor its time all the same. So a draw sets only what differs.
//
// Metal keeps what was set until the encoder ends, and a new encoder holds nothing (forget()). Whoever sets something on the encoder without
// asking here says so (lost()). The encoder retains the buffers bound to it, so a buffer's address names one buffer for as long as it is held
// here. Against the rule itself: tests/bound_state_test.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gta6rt::metal {

class BoundState {
public:
    enum Stage : unsigned { vertex, fragment, kernel, object, mesh, stages };
    enum class Set : unsigned char {
        nothing,  // it is there already
        offset,   // the buffer is; its offset (and stride) is another one
        all,
    };
    static constexpr unsigned kSlots = 31;  // buffer indices of a stage
    static constexpr std::uint64_t kNoStride = ~std::uint64_t(0);
    static constexpr std::size_t kMostBytes = 256;  // longer push data is set every time

    struct View {
        double x = 0, y = 0, width = 0, height = 0, near = 0, far = 0;
        bool operator==(const View&) const = default;
    };
    struct Box {
        std::uint64_t x = 0, y = 0, width = 0, height = 0;
        bool operator==(const Box&) const = default;
    };
    struct Bias {
        float constant = 0, slope = 0, clamp = 0;
        bool operator==(const Bias&) const = default;
    };
    struct Refs {
        std::uint32_t front = 0, back = 0;
        bool operator==(const Refs&) const = default;
    };
    using Colour = std::array<float, 4>;

    // `on` false: everything is set every time.
    explicit BoundState(bool on = true) : on_(on) {}
    bool on() const { return on_; }

    // A new encoder: nothing is set.
    void forget() {
        known_ = 0;
        if (++epoch_) return;
        slots_ = {};  // after 2^32 encoders the numbers start again
        bytes_ = {};
        epoch_ = 1;
    }
    // Something was bound at `index` past this class.
    void lost(Stage s, unsigned index) {
        if (index < kSlots) slots_[s][index].epoch = 0;
        for (Bytes& b : bytes_[s])
            if (b.index == index) b.epoch = 0;
    }

    // Each says whether the encoder has to be told, and takes it as told.
    bool pipeline(const void* p) { return differs(0, pipeline_, p); }
    bool depth_state(const void* p) { return differs(1, depth_state_, p); }
    bool cull(unsigned v) { return differs(2, cull_, v); }
    bool winding(unsigned v) { return differs(3, winding_, v); }
    bool fill(unsigned v) { return differs(4, fill_, v); }
    bool clip(unsigned v) { return differs(5, clip_, v); }
    bool bias(const Bias& v) { return differs(6, bias_, v); }
    bool viewport(const View& v) { return differs(7, viewport_, v); }
    bool scissor(const Box& v) { return differs(8, scissor_, v); }
    bool blend(const Colour& v) { return differs(9, blend_, v); }
    bool stencil(const Refs& v) { return differs(10, stencil_, v); }

    Set buffer(Stage s, unsigned index, const void* buffer, std::uint64_t offset, std::uint64_t stride = kNoStride) {
        if (index >= kSlots) return Set::all;
        Slot& x = slots_[s][index];
        // A buffer bound with a stride of its own and one bound without are two kinds of binding: the offset alone does not turn one into the other.
        const bool held = on_ && buffer && x.epoch == epoch_ && x.buffer == buffer && (x.stride == kNoStride) == (stride == kNoStride);
        if (held && x.offset == offset && x.stride == stride) return Set::nothing;
        x = {buffer, offset, stride, buffer ? epoch_ : 0};
        for (Bytes& b : bytes_[s])
            if (b.index == index) b.epoch = 0;
        return held ? Set::offset : Set::all;
    }

    bool bytes(Stage s, unsigned index, const void* data, std::size_t size) {
        if (index >= kSlots) return true;
        std::array<Bytes, 2>& pair = bytes_[s];
        Bytes* at = nullptr;
        for (Bytes& b : pair)
            if (b.epoch == epoch_ && b.index == index) at = &b;
        if (on_ && at && at->size == size && !std::memcmp(at->data.data(), data, size)) {
            at->used = ++clock_;
            return false;
        }
        slots_[s][index].epoch = 0;
        if (!at) at = pair[0].epoch != epoch_ ? &pair[0] : pair[1].epoch != epoch_ ? &pair[1] : pair[0].used < pair[1].used ? &pair[0] : &pair[1];
        at->epoch = size <= kMostBytes ? epoch_ : 0;
        at->index = index;
        at->size = std::uint32_t(size);
        at->used = ++clock_;
        if (size <= kMostBytes) std::memcpy(at->data.data(), data, size);
        return true;
    }

private:
    struct Slot {
        const void* buffer = nullptr;
        std::uint64_t offset = 0, stride = 0;
        std::uint32_t epoch = 0;
    };
    struct Bytes {
        std::uint32_t epoch = 0, index = 0, size = 0;
        std::uint64_t used = 0;
        std::array<std::uint8_t, kMostBytes> data{};
    };
    template <class T> bool differs(unsigned what, T& have, const T& want) {
        const std::uint32_t bit = 1u << what;
        if (on_ && (known_ & bit) && have == want) return false;
        have = want;
        known_ |= bit;
        return true;
    }

    bool on_;
    std::uint32_t epoch_ = 1, known_ = 0;
    std::uint64_t clock_ = 0;
    const void* pipeline_ = nullptr;
    const void* depth_state_ = nullptr;
    unsigned cull_ = 0, winding_ = 0, fill_ = 0, clip_ = 0;
    Bias bias_;
    View viewport_;
    Box scissor_;
    Colour blend_{};
    Refs stencil_;
    std::array<std::array<Slot, kSlots>, stages> slots_{};
    std::array<std::array<Bytes, 2>, stages> bytes_{};
};

}  // namespace gta6rt::metal
