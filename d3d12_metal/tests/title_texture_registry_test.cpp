// The registry's lists against a plain map walked from end to end, over random changes and marks, some of them made while a list
// is being walked. The textures are made up here.
#include "title_texture_registry.h"

#include <cstdio>
#include <random>

namespace {

int failed = 0, checks = 0;
void check(bool ok, const char* what) {
    ++checks;
    if (!ok && ++failed <= 20) std::printf("FAILED: %s\n", what);
}

int alive = 0;
struct Texture : leonida::TitleTextureEntry<Texture> {
    explicit Texture(int n) : name(n) { ++alive; }
    ~Texture() { --alive; }
    int name;
};
using Registry = leonida::TitleTextureRegistry<Texture>;
using Names = std::vector<std::pair<std::uint64_t, int>>;

Names names(const std::vector<Registry::Entry>& entries) {
    Names out;
    for (const auto& [address, t] : entries) out.emplace_back(address, t->name);
    return out;
}
Names every(const Registry& r) {
    Names out;
    for (const auto& [address, t] : r) out.emplace_back(address, t->name);
    return out;
}
Names asking(const Registry& r) {
    Names out;
    for (const auto& [address, t] : r)
        if (t->mapped || t->stale) out.emplace_back(address, t->name);
    return out;
}

void by_hand() {
    Registry r;
    check(r.list().empty() && r.marked().empty(), "an empty registry");
    auto a = std::make_shared<Texture>(1);
    a->stale = true;  // before it is in the registry
    r.put(0x3000, a);
    r.put(0x1000, std::make_shared<Texture>(2));
    check(names(r.list()) == Names{{0x1000, 2}, {0x3000, 1}}, "two textures in address order");
    check(names(r.marked()) == Names{{0x3000, 1}}, "a texture stale before it came is marked");
    r.find(0x1000)->second->mapped = true;
    check(names(r.marked()) == Names{{0x1000, 2}, {0x3000, 1}}, "a mapped one too");
    a->stale = false;
    check(names(r.marked()) == Names{{0x1000, 2}}, "one that is not stale any more leaves");
    a->stale = true;
    a->stale = false;
    a->stale = true;
    check(names(r.marked()) == Names{{0x1000, 2}, {0x3000, 1}}, "marked again, once");

    r.put(0x3000, std::make_shared<Texture>(3));  // another texture at the address
    check(names(r.list()) == Names{{0x1000, 2}, {0x3000, 3}}, "the texture that took an address over");
    check(names(r.marked()) == Names{{0x1000, 2}}, "the one it replaced asks no more");
    a->stale = true;
    check(names(r.marked()) == Names{{0x1000, 2}}, "a mark on a texture that left");
    a.reset();
    r.erase(0x1000);
    r.erase(0x5000);  // nothing there
    check(names(r.list()) == Names{{0x3000, 3}} && r.marked().empty() && r.size() == 1, "one erased");
    r.erase(r.find(0x3000));
    check(r.list().empty() && alive == 0, "nothing is kept once it is gone");
}

// What the pass relies on: the lists do not move under its feet.
void changed_during_a_walk() {
    Registry r;
    for (int i = 0; i < 100; ++i) {
        r.put(std::uint64_t(i) << 16, std::make_shared<Texture>(i));
        r.find(std::uint64_t(i) << 16)->second->stale = true;
    }
    int seen = 0;
    for (const auto& [address, t] : r.marked()) {
        check(t->name == seen++, "the next one in order");
        t->stale = false;
        r.erase(address);
        r.erase(address + 0x10000);
        r.put(address + 0x8000, std::make_shared<Texture>(1000 + t->name));
        r.find(address + 0x8000)->second->stale = true;
        if (seen > 3) t->stale = true;  // on one that has left
    }
    check(seen == 100, "every texture had its turn");
    const Names now = asking(r);
    check(now.size() == 100 && now.front().second == 1000, "those that came during the walk");
    check(names(r.marked()) == now && names(r.list()) == now, "wait for the next one");
}

void at_random(unsigned seed) {
    std::mt19937 rng(seed);
    const auto n = [&](unsigned below) { return rng() % below; };
    Registry r;
    std::map<std::uint64_t, std::shared_ptr<Texture>> plain;
    int next = 0;
    const auto change = [&] {
        const std::uint64_t address = std::uint64_t(n(400)) << 16;
        switch (n(6)) {
        case 0:
        case 1: {
            auto t = std::make_shared<Texture>(next++);
            if (n(2)) t->stale = true;
            plain[address] = t;
            r.put(address, std::move(t));
            break;
        }
        case 2:
            plain.erase(address);
            if (n(2)) r.erase(address);
            else if (const auto at = r.find(address); at != r.end()) r.erase(at);
            break;
        default:
            if (const auto at = r.lower_bound(address); at != r.end()) {
                if (n(8) == 0) at->second->mapped = n(4) != 0;
                else at->second->stale = n(2) != 0;
            }
        }
    };
    const auto expected = [&](bool marks) {
        Names out;
        for (const auto& [address, t] : plain)
            if (!marks || t->mapped || t->stale) out.emplace_back(address, t->name);
        return out;
    };
    for (int round = 0; round < 400; ++round) {
        for (unsigned i = n(12); i; --i) change();
        if (n(3)) {
            check(names(r.list()) == expected(false), "list() is the registry");
            if (!n(4))
                for (const auto& [address, t] : r.list()) {
                    if (t->name < 0) check(false, "alive");
                    if (!n(16)) change();
                }
        }
        if (n(3)) {
            const Names want = expected(true);
            std::size_t i = 0;
            for (const auto& [address, t] : r.marked()) {
                check(i < want.size() && want[i] == std::pair(address, t->name), "marked() are the mapped and the stale");
                ++i;
                if (!n(3)) t->stale = false;
                if (!n(16)) change();
            }
            check(i == want.size(), "marked() has them all");
        }
        check(every(r) == expected(false) && r.size() == plain.size(), "the registry itself");
    }
    check(names(r.marked()) == expected(true) && asking(r) == expected(true), "at the end");
}

}  // namespace

int main() {
    by_hand();
    changed_during_a_walk();
    for (unsigned seed = 1; seed <= 60; ++seed) at_random(seed);
    check(alive == 0, "no texture is left over");
    std::printf("title texture registry: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
