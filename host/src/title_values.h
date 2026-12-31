#pragma once

// Numbers in the title's own data (build 1.0.2.1) that it reads anew in every frame: how many people and cars there are, which shadows the
// sun throws, how far details reach. One held at another value makes every frame cheaper, with none of the title's code changed. Its own
// value comes back when nothing is asked for in that place any more.
//
// Plain C++: host/tests/title_values_test.cpp runs on Linux and macOS.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace host::title {

struct Value;  // a place in the title's data

const Value* value_named(std::string_view key);
std::optional<std::uint32_t> bits_of(const Value& v, double number);  // nullopt: the place does not take it

struct Held {
    const Value* value;
    std::uint32_t bits;
};
std::string text_of(const Held& h);  // "traffic 0"
Held lighter_of(const Held& a, const Held& b);  // of two numbers for one place, neither of them the sun's

// Copies `size` bytes from anywhere; false when they are not all mapped.
using SafeRead = bool (*)(std::uint64_t from, void* to, std::size_t size);

class Values {
public:
    explicit Values(std::uint8_t* image, SafeRead peek = nullptr) : image_(image), peek_(peek) {}

    void hold(std::vector<Held> all);  // from the next frame's end on, instead of what was held; any thread

    // The title's render thread asks whether the frame's resources are to be made anew, and `from` (from the image's base) is where its call
    // returns to. At the end of a frame no job records and the next frame has not begun: only then a value is written. Returns the title's
    // own answer; `said` gets a line when other values are held from now on.
    std::uint8_t answer(std::uint32_t from, std::string* said);

private:
    struct Place {
        const Value* value;
        std::optional<std::uint32_t> asked, ours;
        std::uint32_t own = 0;
        std::uint64_t phase = 0, manager = 0, list = 0;  // of a value in a drawing phase or an object: where that was found
        std::uint16_t index = 0;
        int wait = 0;                          // frames until it is looked for again
    };

    Place& place(const Value* v);
    void frame(std::string* said);
    void before_reset();
    bool shadow_maps_are_clear();
    void look(Place& p, std::optional<std::uint32_t> asked);
    bool find_phase(Place& p);
    bool find_object(Place& p);
    void hold_byte(Place& p);

    template <class T>
    T* at(std::uint32_t rva) const { return reinterpret_cast<T*>(image_ + rva); }
    std::uint32_t read(const Value& v) const;
    void write(const Value& v, std::uint32_t bits) const;

    std::uint8_t* image_;
    SafeRead peek_;
    std::mutex mu_;
    std::vector<Held> next_;  // guarded by mu_
    std::atomic<bool> changed_{false};

    // Of the render thread alone.
    std::vector<Place> places_;
    bool asked_at_the_end_ = true;
    std::set<std::uint64_t> clear_;  // the sun's shadow maps the title has cleared since a cascade was left out
    std::uint64_t waits_for_ = 0;    // the map the scene uses
    int sunless_ = 0;                // frames the sun stays away for that at the most
};

}  // namespace host::title
