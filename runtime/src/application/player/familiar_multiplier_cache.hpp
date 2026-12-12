#pragma once
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace isaac::runtime::familiar_multipliers {
class Cache {
public:
    std::optional<float> Find(std::uintptr_t familiar,std::uintptr_t owner) const noexcept {
        const auto found=entries_.find(familiar);
        if(found==entries_.end()||found->second.owner!=owner)return {};
        const auto epoch=owners_.find(owner);
        if(epoch==owners_.end()||epoch->second!=found->second.epoch)return {};
        return found->second.value;
    }
    std::uint64_t Begin(std::uintptr_t familiar,std::uintptr_t owner) {
        const auto epoch=Owner(owner);
        auto [entry,created]=entries_.try_emplace(familiar);
        if(created)entry->second.generation=Next();
        entry->second.owner=owner;entry->second.epoch=epoch;
        entry->second.value.reset();return entry->second.generation;
    }
    bool Publish(std::uintptr_t familiar,std::uint64_t generation,
                 std::uintptr_t owner,float value) {
        const auto entry=entries_.find(familiar);
        if(entry==entries_.end()||entry->second.generation!=generation)return false;
        entry->second.owner=owner;entry->second.epoch=Owner(owner);
        entry->second.value=value;return true;
    }
    void InvalidateOwner(std::uintptr_t owner) noexcept {
        if(const auto found=owners_.find(owner);found!=owners_.end())found->second=Next();
    }
    void Forget(std::uintptr_t entity) noexcept {
        entries_.erase(entity);owners_.erase(entity);
    }
    void Reset() noexcept {entries_.clear();owners_.clear();}
private:
    struct Entry {
        std::uintptr_t owner{};
        std::uint64_t epoch{},generation{};
        std::optional<float> value;
    };
    std::uint64_t Next() noexcept {if(++serial_==0)++serial_;return serial_;}
    std::uint64_t Owner(std::uintptr_t owner) {
        const auto found=owners_.find(owner);
        if(found!=owners_.end())return found->second;
        const auto value=Next();owners_.emplace(owner,value);return value;
    }
    // Per-owner generations make invalidation independent of the entity count.
    // Entity Init/D2 retires address identities before memory can be reused.
    std::unordered_map<std::uintptr_t,Entry> entries_;
    std::unordered_map<std::uintptr_t,std::uint64_t> owners_;
    std::uint64_t serial_{};
};
inline Cache g_Cache;
inline Cache& Shared() noexcept {return g_Cache;}
}
