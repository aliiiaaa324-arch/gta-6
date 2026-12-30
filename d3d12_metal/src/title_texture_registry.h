#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

// The title's textures by the address it names them by, and what a pass over them (Device::refresh_title_textures) walks.
//
// A loaded world holds 30,000 of them and the pass runs before most submissions, so it must not touch each one: list() is the
// whole registry in address order, kept from call to call and corrected only where textures came or went, and marked() are the
// textures that ask for a visit.
//
// A pass walks these lists and never the registry itself: a fill it makes can submit, a submission destroys a retired image, and
// that image's destructor changes the registry (DeviceState::title_texture_gone). The lists hold a reference to each texture
// and change only at the next call, so one erased during the walk is still alive when its turn comes.
//
// Everything here is under the registry's mutex (DeviceState::title_texture_mutex).
namespace leonida {

template <class Texture>
class TitleTextureRegistry;

// The base of a texture the registry can hold (made with std::make_shared).
template <class Texture>
class TitleTextureEntry : public std::enable_shared_from_this<Texture> {
public:
    // A reason to visit the texture. While it is set the texture is on its registry's list of marked ones.
    class Mark {
    public:
        explicit Mark(TitleTextureEntry& texture) : texture_(texture) {}
        Mark(const Mark&) = delete;
        Mark& operator=(const Mark&) = delete;
        Mark& operator=(bool on) {
            on_ = on;
            if (on) texture_.join_marked();
            return *this;
        }
        operator bool() const { return on_; }

    private:
        TitleTextureEntry& texture_;
        bool on_ = false;
    };
    Mark mapped{*this};  // a slot-133 texture the title mapped: checked before submissions
    Mark stale{*this};   // changed bytes not uploaded yet (budget, or no host copy then)

private:
    friend class TitleTextureRegistry<Texture>;
    void join_marked() {
        if (!registry_ || listed_ || !(mapped || stale)) return;
        listed_ = true;
        registry_->asked_.emplace_back(address_, this->shared_from_this());
    }
    TitleTextureRegistry<Texture>* registry_ = nullptr;  // the one that holds it now
    std::uint64_t address_ = 0;
    bool listed_ = false;  // on the list of marked textures, or about to be
};

template <class Texture>
class TitleTextureRegistry {
public:
    using Pointer = std::shared_ptr<Texture>;
    using Entry = std::pair<std::uint64_t, Pointer>;
    using iterator = typename std::map<std::uint64_t, Pointer>::const_iterator;

    iterator begin() const { return textures_.begin(); }
    iterator end() const { return textures_.end(); }
    iterator find(std::uint64_t address) const { return textures_.find(address); }
    iterator lower_bound(std::uint64_t address) const { return textures_.lower_bound(address); }
    iterator upper_bound(std::uint64_t address) const { return textures_.upper_bound(address); }
    std::size_t size() const { return textures_.size(); }

    // The texture at `address` from now on, in place of one that was there. A texture is put once.
    void put(std::uint64_t address, Pointer texture) {
        Pointer& at = textures_[address];
        if (at) at->registry_ = nullptr;
        at = std::move(texture);
        at->registry_ = this;
        at->address_ = address;
        at->join_marked();
        changed_.push_back(address);
    }
    iterator erase(iterator at) {
        at->second->registry_ = nullptr;
        changed_.push_back(at->first);
        return textures_.erase(at);
    }
    void erase(std::uint64_t address) {
        if (const auto at = find(address); at != end()) erase(at);
    }

    // Every texture in address order, as of this call.
    const std::vector<Entry>& list() {
        if (changed_.empty()) return list_;
        std::sort(changed_.begin(), changed_.end());
        changed_.erase(std::unique(changed_.begin(), changed_.end()), changed_.end());
        auto keep = std::lower_bound(list_.begin(), list_.end(), changed_.front(),
                                     [](const Entry& e, std::uint64_t address) { return e.first < address; });
        auto change = changed_.begin();
        for (auto it = keep; it != list_.end(); ++it) {
            while (change != changed_.end() && *change < it->first) ++change;
            if (change != changed_.end() && *change == it->first) continue;
            if (keep != it) *keep = std::move(*it);
            ++keep;
        }
        list_.erase(keep, list_.end());
        const auto kept = std::ptrdiff_t(list_.size());
        for (const std::uint64_t address : changed_)
            if (const auto at = find(address); at != end()) list_.emplace_back(*at);
        std::inplace_merge(list_.begin(), list_.begin() + kept, list_.end(), before);
        changed_.clear();
        return list_;
    }

    // The textures that are mapped or stale, in address order, as of this call.
    const std::vector<Entry>& marked() {
        std::sort(asked_.begin(), asked_.end(), before);
        const auto old = std::ptrdiff_t(marked_.size());
        marked_.insert(marked_.end(), std::make_move_iterator(asked_.begin()), std::make_move_iterator(asked_.end()));
        asked_.clear();
        std::inplace_merge(marked_.begin(), marked_.begin() + old, marked_.end(), before);
        std::erase_if(marked_, [this](const Entry& e) {
            TitleTextureEntry<Texture>& t = *e.second;
            if (t.registry_ == this && t.address_ == e.first && (t.mapped || t.stale)) return false;
            t.listed_ = false;
            return true;
        });
        return marked_;
    }

private:
    friend class TitleTextureEntry<Texture>;
    static bool before(const Entry& a, const Entry& b) { return a.first < b.first; }

    std::map<std::uint64_t, Pointer> textures_;
    std::vector<std::uint64_t> changed_;  // addresses put or erased since list_ was corrected
    std::vector<Entry> list_;
    std::vector<Entry> marked_, asked_;   // asked_: marked since the last call of marked()
};

}  // namespace leonida
