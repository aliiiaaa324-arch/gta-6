// Which earlier work each new piece of a queue's work waits for. Metal orders nothing by itself here (every resource is untracked, any may be
// read through a descriptor table), so the title's barriers have to. A barrier says which stages of what came before it have to be over
// before which stages of what comes after it begin; with that the vertices of one pass run beside the pixels of the pass before it, and
// compute work beside both. Waiting for everything at every barrier, whatever it says, left the GPU with one stage at a time.
//
// A slot stands for one MTLFence. Vertices and pixels of a render pass have one each, a compute or copy encoder has one. The order against
// the rule itself: tests/work_order_test.cpp.
#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <unordered_map>

namespace leonida {

class WorkOrder {
public:
    using Slots = std::uint64_t;
    static constexpr unsigned kSlots = 48;
    enum Stage : std::uint32_t { vertices = 1, pixels = 2, compute = 4, every = 7 };  // compute: and copies

    struct Work {
        Slots wait = 0;         // before anything of it runs
        Slots wait_pixels = 0;  // more, before its pixels
        unsigned slot = 0;      // signalled when it is over; a render pass: when its pixels are
        unsigned vertices = 0;  // a render pass: signalled when its vertices are over
        bool target_again = false;
    };

    // Work of `after` that comes from now on starts when the work of `before` there is by now is over, and what that waited for.
    void barrier(std::uint32_t before, std::uint32_t after) {
        const Slots first = before_all(before);
        for (int c = 0; c < 3; ++c)
            if (after >> c & 1) must_[c] = reduced(must_[c] | first);
        if ((before & every) == every && (after & every) == every) targets_.clear();
        settle();
    }

    // A barrier from reading to reading: nothing waits for the reads of `before`, but `after` reads what those waited for.
    void hand_on(std::uint32_t before, std::uint32_t after) {
        const std::array<Slots, 3> was = must_;
        for (int b = 0; b < 3; ++b)
            for (int a = 0; a < 3; ++a)
                if (a != b && before >> b & 1 && after >> a & 1) must_[a] |= was[b];
        for (Slots& m : must_) m = reduced(m);
        settle();
    }

    // `everything`: it starts when all earlier work is over, though nothing after it has to wait for it. `also`: slots of encoders just
    // before it that it needs in any case.
    Work render(std::span<const void* const> targets, bool everything = false, Slots also = 0) {
        const bool full = make_room();
        Work w;
        w.wait = everything ? reduced(before_all(every)) : reduced(must_[0] | also);
        Slots more = must_[1];
        // Passes that draw into the same target stay in order without a barrier.
        for (const void* t : targets)
            if (const auto it = targets_.find(t); it != targets_.end()) {
                w.target_again |= (it->second & ~closure(w.wait | must_[1])) != 0;
                more |= it->second;
            }
        w.wait_pixels = reduced(more) & ~closure(w.wait);
        const Slots seen = closure(w.wait);
        w.vertices = take();
        covers_[w.vertices] = seen | bit(w.vertices);
        const Slots all = closure(w.wait | w.wait_pixels | bit(w.vertices));
        w.slot = take();
        covers_[w.slot] = all | bit(w.slot);
        done_[0] |= bit(w.vertices);
        done_[1] |= bit(w.slot);
        for (const void* t : targets) targets_[t] = bit(w.slot);
        finish(full);
        return w;
    }

    Work other(bool everything = false) {
        const bool full = make_room();
        Work w;
        w.wait = everything ? reduced(before_all(every)) : must_[2];
        const Slots all = closure(w.wait);
        w.slot = w.vertices = take();
        covers_[w.slot] = all | bit(w.slot);
        done_[2] |= bit(w.slot);
        finish(full);
        return w;
    }

    // Whether more work may go into the open compute encoder that has `slot`: it waited for all that such work has to wait for by now.
    bool stays(unsigned slot) const { return !(must_[2] & ~covers_[slot]); }
    // The same for an open render pass.
    bool stays_render(const Work& w) const { return !(must_[0] & ~(covers_[w.vertices] & ~bit(w.vertices))) && !(must_[1] & ~(covers_[w.slot] & ~bit(w.slot))); }
    // Whether such work has to wait for what is in that encoder already.
    bool waits_for(unsigned slot) const { return must_[2] & bit(slot); }

    // Slots that later work may still have to wait for.
    Slots live() const {
        Slots s = 0;
        for (int c = 0; c < 3; ++c) s |= done_[c] | must_[c];
        for (const auto& [t, slots] : targets_) s |= slots;
        return s;
    }

private:
    static constexpr Slots bit(unsigned slot) { return Slots(1) << slot; }
    static constexpr Slots kAll = (Slots(1) << kSlots) - 1;

    Slots before_all(std::uint32_t stages) const {
        Slots s = 0;
        for (int c = 0; c < 3; ++c)
            if (stages >> c & 1) s |= done_[c] | must_[c];  // must_: what these stages waited for comes before what waits for them
        return s;
    }
    // All that is over once `slots` are.
    Slots closure(Slots slots) const {
        Slots s = slots;
        for (Slots left = slots; left; left &= left - 1) s |= covers_[std::countr_zero(left)];
        return s;
    }
    // Without those that another of them stands for.
    Slots reduced(Slots slots) const {
        for (Slots left = slots; left; left &= left - 1) {
            const unsigned s = std::countr_zero(left);
            if (slots >> s & 1) slots &= ~(covers_[s] & ~bit(s));
        }
        return slots;
    }
    void settle() {
        Slots known = kAll;  // what all later work waits for in any case
        for (const Slots m : must_) known &= closure(m);
        for (Slots& d : done_) d = reduced(d & ~known);
    }
    bool make_room() {
        if (std::popcount(live()) <= int(kSlots) - 4) return false;
        barrier(every, every);
        return true;
    }
    unsigned take() {
        const unsigned slot = std::countr_zero(~(live() | taken_));
        for (Slots& c : covers_) c &= ~bit(slot);
        taken_ |= bit(slot);
        return slot;
    }
    void finish(bool full) {
        taken_ = 0;
        settle();
        if (full) barrier(every, every);  // the new one stands for all there was: the rest is free again
    }

    std::array<Slots, 3> done_{};  // the work of a stage that something may still have to wait for
    std::array<Slots, 3> must_{};  // what work of a stage has to wait for
    std::array<Slots, kSlots> covers_{};
    std::unordered_map<const void*, Slots> targets_;
    Slots taken_ = 0;
};

}  // namespace leonida
