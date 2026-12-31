// The places, their ranges and the moment to write them: BareMetalVI-iOS (crates/baremetal-hle/src/modules/title_values, GPL-3.0), which
// measured them on an iPhone 17 Pro Max; sun_half: BareMetalVI (crates/baremetal-loader/src/sun_shadow.rs, GPL-3.0).
#include "title_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

namespace host::title {

namespace {
enum class Kind { Byte, Word, Real };
enum class Rule {
    Free,
    Lower,  // the title has room for its own number and no more
    Mask,   // only bits of its own are taken away
    Targets,  // a switch by which the title makes targets too: from its 1 to 0 only, and 1 again while it makes them
};
}  // namespace

struct Value {
    const char* key;
    std::uint32_t at;
    Kind kind;
    double least, most;
    Rule rule = Rule::Free;
    std::uint32_t phase = 0;  // the kind of the drawing phase it is in, `at` from that one's start; 0: `at` from the image's base
    std::uint32_t behind = 0;  // where the image has the pointer to the object it is in, `at` from that one's start
};

namespace {

constexpr Value kValues[] = {
    // People who walk about and who stand in scenes, a factor each; the title sets the second of each pair with the first.
    {"people", 0x6DD5870, Kind::Real, 0, 4},
    {"people2", 0x6DD5874, Kind::Real, 0, 4},
    {"scenario_people", 0x6DD5878, Kind::Real, 0, 4},
    {"scenario2", 0x6DD587C, Kind::Real, 0, 4},
    // Cars that drive, and that are parked.
    {"traffic", 0xA4A7D40, Kind::Real, 0, 4},
    {"parked", 0xA4A7D3C, Kind::Real, 0, 4},
    // A sun weaker than this throws no shadow and gives no light of its own.
    {"sun_min", 0x84DDBF0, Kind::Real, 0, 1e9},
    // The sun's shadow cascades that are drawn, a bit each, the nearest first; and how far they reach.
    {"cascades", 0x84DE7DA, Kind::Byte, 0, 255, Rule::Mask},
    {"cascade_dist", 0x84DDD30, Kind::Real, 0.1, 4},
    // Cascades that take all objects; the others take only coarse ones.
    {"cascade_limit", 0x84DDBE0, Kind::Word, 2, 4, Rule::Lower},
    // Shadow views the lamps get in a frame, and up to where their shadows are wanted.
    {"lamp_views", 0x6ADD8F4, Kind::Byte, 1, 16, Rule::Lower},
    {"lamp_distance", 0x6B520B8, Kind::Real, 0, 4},
    // The distances of the detail levels, a factor each, and those of people and vehicles.
    {"lod0", 0xA15E0AC, Kind::Real, 0.1, 4},
    {"lod1", 0xA15E0B0, Kind::Real, 0.1, 4},
    {"lod2", 0xA15E0B4, Kind::Real, 0.1, 4},
    {"lod3", 0xA15E0B8, Kind::Real, 0.1, 4},
    {"lod4", 0xA15E0BC, Kind::Real, 0.1, 4},
    {"lod5", 0xA15E0C0, Kind::Real, 0.1, 4},
    {"lod6", 0xA15E0C4, Kind::Real, 0.1, 4},
    {"people_lod", 0xA15E09C, Kind::Real, 0.1, 4},
    {"vehicle_lod", 0xA15E0A0, Kind::Real, 0.1, 4},
    {"decal_dist", 0xA95E698, Kind::Real, 0, 100},
    // Metres from which a face gets no shape of its own, and from which people are animated every third frame.
    {"far_faces", 0x7BDE77C, Kind::Real, 0, 1000},
    {"anim_far", 0x7BDE76C, Kind::Real, 0, 10000},
    // How far each level of a texture is wanted, and how much farther than it is an object counts when it is to be loaded.
    {"tex_distance", 0x7453E20, Kind::Real, 0.05, 4},
    {"stream_dist_a", 0x6842F80, Kind::Real, 0.25, 16},
    {"stream_dist_b", 0x6842F84, Kind::Real, 0.25, 16},
    // The passes that may go to the title's second queue, a bit each; 0 is its own way of working with one.
    {"queue_mask", 0x76B8FE0, Kind::Word, 0, 65535, Rule::Mask},
    // Sounds mixed at a time. Under 96 parts of them are missing.
    {"voices", 0x9CE1118, Kind::Word, 96, 255, Rule::Lower},
    // The sun's shadow is worked out for one pixel of each pair, and for the other only where their depths differ. The title does so itself
    // where little sun is left.
    {"sun_half", 0x109, Kind::Byte, 0, 1, Rule::Free, 0, 0x8527AA0},
    // The passes of indirect light.
    {"indirect", 0x876A0D8, Kind::Byte, 0, 1, Rule::Targets},
    // The title's own byte that leaves a phase out: the one that looks for what goes into the ray tracing structures.
    {"rt_off", 0x751, Kind::Byte, 0, 1, Rule::Free, 0x13},
};

// Code that uses what `sun_half` names, so that a build that has it elsewhere is left alone: the pointer, the object's size, the byte.
struct Code {
    std::uint32_t at;
    std::uint8_t length, bytes[7];
};
constexpr Code kSunHalfCode[] = {
    {0xCC2468, 7, {0x48, 0x89, 0x0D, 0x31, 0x56, 0x86, 0x07}},
    {0xCC244B, 5, {0xB9, 0x30, 0x01, 0x00, 0x00}},
    {0x688C9D, 7, {0x80, 0xBE, 0x09, 0x01, 0x00, 0x00, 0x00}},
    {0x688C3B, 6, {0x8A, 0x96, 0x0A, 0x01, 0x00, 0x00}},
    {0x688C83, 4, {0x41, 0xC1, 0xE2, 0x08}},
};

constexpr std::uint32_t kPhases = 0x983C0E0;      // u64: the manager of its drawing phases, 0 while it has no renderer
constexpr std::uint32_t kResetAsked = 0x75DE420;  // the byte its question answers with
constexpr std::uint32_t kFrameEnd = 0x23CF53D, kFrameOver = 0x23CF568, kLoading[] = {0x23CF2A0, 0x23CF309};
constexpr std::uint32_t kQueueMaskNow = 4;  // behind queue_mask: its copy for the frame its render threads work on

// The phase of the sun's shadows, and in it: takes part in frames, is left out, had a sun when it last drew.
constexpr std::uint32_t kSunPhase = 0x8012A48, kSunMethods = 0x63DD9C0, kTakesPart = 0x753, kLeftOut = 0x751, kHadSun = 0x4A05;
// The sun's two blocks of numbers, which take turns, the index of the one that is written next, and the map in a block.
constexpr std::uint32_t kSunBlocks = 0x84DF910, kSunBlock = 0x3360, kSunIndex = 0x8527A90, kSunMap = 0x3268;
constexpr int kSunlessFrames = 4;

// The manager's list of its phases, how many there are (this build makes 45), and in a phase its kind.
constexpr std::uint32_t kPhaseCount = 8, kPhaseKind = 8;
constexpr std::uint16_t kFewestPhases = 30, kMostPhases = 60;
constexpr int kLookAgain = 120;

const Value* const kCascades = value_named("cascades");
const Value* const kSunMin = value_named("sun_min");
const Value* const kQueueMask = value_named("queue_mask");

double number_of(const Value& v, std::uint32_t bits) {
    if (v.kind != Kind::Real) return bits;
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

bool leaves_out_a_cascade(std::optional<std::uint32_t> mask) { return mask && (*mask & 0xF) != 0xF; }

}  // namespace

const Value* value_named(std::string_view key) {
    const auto it = std::find_if(std::begin(kValues), std::end(kValues), [&](const Value& v) { return key == v.key; });
    return it == std::end(kValues) ? nullptr : it;
}

std::optional<std::uint32_t> bits_of(const Value& v, double number) {
    if (!(number >= v.least && number <= v.most)) return std::nullopt;
    if (v.kind != Kind::Real) return static_cast<std::uint32_t>(std::lround(number));
    const float f = static_cast<float>(number);
    std::uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

std::string text_of(const Held& h) {
    char text[64];
    std::snprintf(text, sizeof text, "%s %g", h.value->key, number_of(*h.value, h.bits));
    return text;
}

Held lighter_of(const Held& a, const Held& b) {
    if (a.value->rule == Rule::Mask) return {a.value, a.bits & b.bits};
    return number_of(*a.value, a.bits) <= number_of(*b.value, b.bits) ? a : b;
}

std::uint32_t Values::read(const Value& v) const {
    return v.kind == Kind::Byte ? __atomic_load_n(at<std::uint8_t>(v.at), __ATOMIC_RELAXED) : __atomic_load_n(at<std::uint32_t>(v.at), __ATOMIC_RELAXED);
}

void Values::write(const Value& v, std::uint32_t bits) const {
    if (v.kind == Kind::Byte) __atomic_store_n(at<std::uint8_t>(v.at), static_cast<std::uint8_t>(bits), __ATOMIC_RELAXED);
    else __atomic_store_n(at<std::uint32_t>(v.at), bits, __ATOMIC_RELAXED);
}

void Values::hold(std::vector<Held> all) {
    std::lock_guard lk(mu_);
    next_ = std::move(all);
    changed_.store(true, std::memory_order_release);
}

Values::Place& Values::place(const Value* v) {
    const auto it = std::find_if(places_.begin(), places_.end(), [&](const Place& p) { return p.value == v; });
    return it != places_.end() ? *it : places_.emplace_back(Place{v, {}, {}});
}

std::uint8_t Values::answer(std::uint32_t from, std::string* said) {
    const std::uint8_t reset = __atomic_load_n(at<std::uint8_t>(kResetAsked), __ATOMIC_ACQUIRE);
    // At the first question of a frame's end the title's main thread waits for the answer. When the title left that one out, it waits for
    // the second. In a loading screen, and when the main thread itself asks, there is no such moment.
    bool still = false;
    if (from == kFrameEnd) still = asked_at_the_end_ = true;
    else if (from == kFrameOver) still = !std::exchange(asked_at_the_end_, false);
    else if (from != kLoading[0] && from != kLoading[1]) return reset;
    if (reset) before_reset();
    else if (still) frame(said);
    return reset;
}

void Values::frame(std::string* said) {
    if (!*at<const std::uint64_t>(kPhases)) {
        clear_.clear(), waits_for_ = 0;  // the maps go with the renderer, and so do its phases
        for (Place& p : places_) p.phase = p.manager = 0;
        return;
    }
    const bool changed = changed_.load(std::memory_order_acquire);
    if (changed) {
        std::lock_guard lk(mu_);
        changed_.store(false, std::memory_order_relaxed);
        const std::uint32_t drawn = place(kCascades).asked.value_or(0xF);
        for (Place& p : places_) p.asked.reset();
        for (const Held& h : next_) place(h.value).asked = h.bits;
        if (drawn & ~place(kCascades).asked.value_or(0xF) & 0xF) clear_.clear();  // what this one drew last is in both maps
    }
    const bool clear = shadow_maps_are_clear();
    place(kSunMin);
    for (Place& p : places_)
        if (p.value->phase ? find_phase(p) : p.value->behind && find_object(p)) hold_byte(p);
        else if (!p.value->phase && !p.value->behind) look(p, p.value == kSunMin && !clear ? bits_of(*kSunMin, 1e9) : p.asked);
    if (!changed || !said) return;
    said->clear();
    for (const Place& p : places_) {
        if (!p.asked || ((p.value->phase || p.value->behind) && !p.phase)) continue;
        const std::uint32_t now = p.ours.value_or(p.own);
        *said += (said->empty() ? "" : ", ") + text_of({p.value, now});
        if (now != p.own) *said += " (the title's " + text_of({p.value, p.own}).substr(std::strlen(p.value->key) + 1) + ")";
    }
    if (said->empty()) *said = "the title's own";
}

void Values::hold_byte(Place& p) {
    const auto byte = reinterpret_cast<std::uint8_t*>(p.phase + p.value->at);
    const std::uint32_t now = *byte;
    if (p.ours != now) p.own = now;
    const std::uint32_t want = p.asked.value_or(p.own);
    if (want != now) *byte = static_cast<std::uint8_t>(want);
    p.ours = want == p.own ? std::nullopt : std::optional(want);
}

// The object is there from the title's start to its end; another one has the title's own number in it.
bool Values::find_object(Place& p) {
    const std::uint64_t object = *at<const std::uint64_t>(p.value->behind);
    if (object && object == p.phase) return true;
    p.phase = 0, p.ours.reset();
    if (!object || !p.asked || !peek_) return false;
    for (const Code& c : kSunHalfCode)
        if (std::memcmp(image_ + c.at, c.bytes, c.length)) return false;
    std::uint8_t now = 0;
    if (!peek_(object + p.value->at, &now, 1) || now > 1) return false;
    p.phase = object;
    return true;
}

// The title makes its phases over many frames of its first load and frees them only with their manager. Nothing of them is taken as mapped
// that was not read first.
bool Values::find_phase(Place& p) {
    const std::uint64_t manager = *at<const std::uint64_t>(kPhases);
    const auto word = [](std::uint64_t at) { return *reinterpret_cast<const std::uint64_t*>(at); };
    if (p.phase && p.manager == manager && word(manager) == p.list && word(p.list + p.index * 8u) == p.phase &&
        static_cast<std::uint32_t>(word(p.phase + kPhaseKind)) == p.value->phase)
        return true;
    p.phase = 0, p.ours.reset();
    if (!p.asked || !peek_) return false;
    if (p.manager == manager && p.wait-- > 0) return false;
    p.manager = manager, p.wait = kLookAgain;
    std::uint64_t list = 0, phases[kMostPhases];
    std::uint16_t count = 0;
    if (!peek_(manager, &list, sizeof list) || !peek_(manager + kPhaseCount, &count, sizeof count) || count < kFewestPhases || count > kMostPhases ||
        !peek_(list, phases, count * sizeof *phases))
        return false;
    for (std::uint16_t i = 0; i < count; ++i) {
        std::uint32_t kind = 0;
        std::uint8_t now = 0;
        if (phases[i] % 8 || !peek_(phases[i] + kPhaseKind, &kind, sizeof kind)) return false;
        if (kind != p.value->phase) continue;
        if (!peek_(phases[i] + p.value->at, &now, 1) || now > 1) return false;
        p.phase = phases[i], p.list = list, p.index = i;
        return true;
    }
    return false;
}

// What the title wrote there itself since is its own value from now on.
void Values::look(Place& p, std::optional<std::uint32_t> asked) {
    const Value& v = *p.value;
    const std::uint32_t now = read(v);
    if (p.ours != now) p.own = now;
    std::uint32_t want = asked.value_or(p.own);
    if (v.rule == Rule::Mask) want &= p.own;
    if (v.rule == Rule::Lower) want = std::min(want, p.own);
    if (v.rule == Rule::Targets && p.own != 1) want = p.own;
    if (want != now) write(v, want);
    p.ours = want == p.own ? std::nullopt : std::optional(want);
}

// In a frame without a sun the title clears the shadow map whole; in one with a sun the part of a cascade that is left out is not cleared any
// more, and what is in it would keep the sun from everything beyond the cascades that are drawn. So the sun stays away until the title has
// cleared the map the scene uses. It has two: play and most cutscenes take different ones.
bool Values::shadow_maps_are_clear() {
    if (!leaves_out_a_cascade(place(kCascades).asked)) {
        sunless_ = 0;
        return true;
    }
    std::uint64_t map = 0;
    bool cleared = false;
    const auto phase = reinterpret_cast<std::uint8_t*>(*at<const std::uint64_t>(kSunPhase));
    const std::uint32_t index = __atomic_load_n(at<std::uint32_t>(kSunIndex), __ATOMIC_ACQUIRE);
    if (phase && index <= 1 && *reinterpret_cast<const std::uint64_t*>(phase) == reinterpret_cast<std::uint64_t>(image_ + kSunMethods) &&
        phase[kTakesPart] == 1 && !phase[kLeftOut]) {
        map = *at<const std::uint64_t>(kSunBlocks + (index ^ 1) * kSunBlock + kSunMap);
        cleared = !phase[kHadSun];
        if (cleared && sunless_) phase[kHadSun] = 1;  // so that the next one is seen; a frame that draws writes it before it is read
    }
    if (!sunless_) {
        waits_for_ = cleared ? 0 : map;
    } else if (cleared && waits_for_) {
        clear_.insert(map);
        if (!--sunless_) clear_.insert(waits_for_);
    }
    const bool clear = !waits_for_ || clear_.count(waits_for_);
    if (clear) sunless_ = 0;
    else if (!sunless_) sunless_ = kSunlessFrames;
    return clear;
}

// Some targets are not made while their passes are off, and some are made another way when a pass stays on the first queue, so all are made
// with the title's own numbers, the mask in the copy too that is taken only as the next frame begins; the shadow maps are new ones afterwards.
void Values::before_reset() {
    for (Place& p : places_) {
        if (p.value->rule != Rule::Targets) continue;
        if (p.ours && read(*p.value) == *p.ours) write(*p.value, p.own);
        p.ours.reset();
    }
    Place& queues = place(kQueueMask);
    if (queues.ours && read(*queues.value) == *queues.ours) {
        write(*queues.value, queues.own);
        __atomic_store_n(at<std::uint32_t>(queues.value->at + kQueueMaskNow), queues.own, __ATOMIC_RELAXED);
    }
    queues.ours.reset();
    clear_.clear(), waits_for_ = 0;
}

}  // namespace host::title
