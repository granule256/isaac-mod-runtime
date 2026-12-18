#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace isaac::runtime::innate_collectibles {

struct Notification {
    std::uint32_t id{};
    std::uintptr_t player{};
    std::int32_t item{}, amount{}, duration{-1};
    bool added{}, trinket{}, expired{};
    std::string key;
};
// Engine effects and EvaluateItems must finish before the post notification.
// No pointers or iterators into the store survive a call through this port.
struct Port {
    void (*changed)(std::uintptr_t, bool trinket, std::int32_t item,
                    std::int32_t amount, bool added, bool costume,
                    bool legacyRemove, bool evaluate){};
    void (*evaluate)(std::uintptr_t){};
    void (*notify)(const Notification&){};
};
struct TemporaryItem {
    std::int32_t item{}, amount{};
    std::uint64_t deadline{};
};
struct Group {
    std::unordered_map<std::int32_t, std::int32_t> persistent;
    std::unordered_map<std::int32_t, std::int32_t> totals;
    std::vector<TemporaryItem> temporary; // insertion order: remove oldest first
    bool Empty() const noexcept { return persistent.empty() && temporary.empty(); }
};
inline constexpr auto kNever = std::numeric_limits<std::uint64_t>::max();
struct Items {
    std::map<std::string, Group, std::less<>> groups;
    std::unordered_map<std::int32_t, std::int64_t> totals;
    std::uint64_t nextDeadline{kNever};
    std::uint64_t tick{};
};
struct TypeItem {
    std::int32_t id,amount;
    bool trinket;
};
using TypeItems=std::vector<TypeItem>;
inline void ParseTypeItems(TypeItems& items,const char* list,bool trinket) {
    while (list && *list) {
        const long id=std::strtol(list,nullptr,10);
        if (id>0 && id<=(trinket ? 0xffff : INT32_MAX)) {
            auto it=std::find_if(items.begin(),items.end(),[=](const TypeItem& item){
                return item.id==id && item.trinket==trinket;
            });
            if (it==items.end()) items.push_back({static_cast<int>(id),1,trinket});
            else ++it->amount;
        }
        while (*list && *list!=',') ++list;
        if (*list) ++list;
    }
}
struct Player {
    std::array<Items, 2> kinds;
    std::array<std::vector<std::int32_t>, 2> blocked;
    int type{-1};
    TypeItems byType;
};
inline std::unordered_map<std::uintptr_t, Player> g_Players;
// Reworks belong to the VM. Blocks belong to a single player and run.
inline std::array<bool, 733> g_ReworkedCollectibles{};
inline std::array<bool, 190> g_ReworkedTrinkets{};
inline std::array<std::array<bool, 733>, 2> g_BlockCandidates{};
inline bool g_ReworksSealed{};
inline void BeginReworks() noexcept {
    g_ReworkedCollectibles.fill(false);
    g_ReworkedTrinkets.fill(false);
    g_ReworksSealed = false;
}
inline bool Reworked(bool trinket, int id) noexcept {
    if (id <= 0) return false;
    const auto i = static_cast<std::size_t>(id);
    return trinket ? i < g_ReworkedTrinkets.size() && g_ReworkedTrinkets[i]
                   : i < g_ReworkedCollectibles.size() && g_ReworkedCollectibles[i];
}
inline bool Blocked(std::uintptr_t player, bool trinket, int id) noexcept {
    if (trinket) id &= 0x7fff;
    if (static_cast<unsigned>(id) < g_BlockCandidates[trinket].size() &&
        !g_BlockCandidates[trinket][id]) return false;
    if (g_Players.empty()) return false;
    const auto it = g_Players.find(player);
    if (it == g_Players.end()) return false;
    const auto& list = it->second.blocked[trinket];
    return std::find(list.begin(), list.end(), id) != list.end();
}
inline void SetBlocked(std::uintptr_t player, bool trinket, int id, bool block) {
    if (trinket) id &= 0x7fff;
    if (block && static_cast<unsigned>(id) < g_BlockCandidates[trinket].size())
        g_BlockCandidates[trinket][id] = true;
    auto& list = g_Players[player].blocked[trinket];
    const auto it = std::find(list.begin(), list.end(), id);
    if (block && it == list.end()) list.push_back(id);
    else if (!block && it != list.end()) list.erase(it);
}
// Unlike collectible GOT hooks, both trinket entry hooks also see Lua calls.
struct TrinketQuery {
    std::uintptr_t player{};
    int id{};
};
inline TrinketQuery g_LuaTrinketQuery{};
inline bool HiddenFromEngine(std::uintptr_t player, bool trinket, int id, bool ignore) noexcept {
    const bool lua = trinket && player == g_LuaTrinketQuery.player && id == g_LuaTrinketQuery.id;
    return (!lua && Reworked(trinket, id)) || (!ignore && Blocked(player, trinket, id));
}
inline std::int32_t Sanitize(std::int32_t item, bool trinket) noexcept {
    return trinket ? item & 0xffff : item;
}
inline std::int32_t Total(std::uintptr_t player, bool trinket, std::int32_t item,
                          bool includeType=false) noexcept {
    const auto owner = g_Players.find(player);
    if (owner == g_Players.end()) return 0;
    const auto& totals = owner->second.kinds[trinket].totals;
    item=Sanitize(item,trinket);
    const auto found = totals.find(item);
    std::int64_t total=found==totals.end() ? 0 : found->second;
    if (includeType) for (const auto& entry:owner->second.byType)
        if (entry.trinket==trinket && entry.id==item) {total+=entry.amount;break;}
    return static_cast<std::int32_t>(std::min<std::int64_t>(total,INT32_MAX));
}
inline std::int32_t Count(std::uintptr_t player, std::int32_t item) noexcept {
    return Total(player, false, item, true);
}
inline std::int32_t TrinketCount(std::uintptr_t player, std::int32_t item) noexcept {
    return Total(player, true, item, true);
}
inline std::int32_t GroupCount(std::uintptr_t player, bool trinket,
                               std::int32_t item, std::string_view key) noexcept {
    const auto owner = g_Players.find(player);
    if (owner == g_Players.end()) return 0;
    const auto& groups = owner->second.kinds[trinket].groups;
    const auto found = groups.find(key);
    if (found == groups.end()) return 0;
    const auto count = found->second.totals.find(Sanitize(item, trinket));
    return count == found->second.totals.end() ? 0 : count->second;
}
inline void Subtract(Items& items, std::int32_t item, std::int32_t amount) {
    const auto found = items.totals.find(item);
    if (found == items.totals.end()) return;
    found->second -= amount;
    if (!found->second) items.totals.erase(found);
}
inline void Notify(const Port& port, Notification event) {
    if (port.notify) port.notify(event);
}
inline std::int32_t Add(std::uintptr_t player, bool trinket, std::int32_t item,
                        std::int32_t amount, const std::string& key,
                        std::int32_t duration, bool costume, const Port& port) {
    if (amount <= 0) return 0;
    item = Sanitize(item, trinket);
    amount = std::min(amount, std::numeric_limits<std::int32_t>::max() - Total(player, trinket, item));
    if (!amount) return 0;
    Notification event{trinket ? 1055U : 1054U, player, item, amount,
                       duration, true, trinket, false, key};
    auto& owner = g_Players[player];
    auto& items = owner.kinds[trinket];
    auto& group = items.groups[key];
    if (duration > 0) {
        const auto deadline = items.tick + static_cast<std::uint32_t>(duration);
        group.temporary.push_back({item, amount, deadline});
        items.nextDeadline = std::min(items.nextDeadline, deadline);
    } else group.persistent[item] += amount;
    items.totals[item] += amount;
    group.totals[item] += amount;
    if (port.changed) port.changed(player, trinket, item, amount, true, costume, false, true);
    Notify(port, std::move(event));
    return amount;
}
inline std::int32_t Remove(std::uintptr_t player, bool trinket, std::int32_t item,
                           std::int32_t amount, const std::string& key,
                           bool legacy, const Port& port) {
    if (amount <= 0) return 0;
    const auto owner = g_Players.find(player);
    if (owner == g_Players.end()) return 0;
    auto& items = owner->second.kinds[trinket];
    const auto found = items.groups.find(key);
    if (found == items.groups.end()) return 0;
    item = Sanitize(item, trinket);
    Notification event{trinket ? 1057U : 1056U, player, item, 0,
                       -1, false, trinket, false, key};
    auto& group = found->second;
    auto remaining = amount;
    for (auto& temporary : group.temporary) {
        if (temporary.item != item || !remaining) continue;
        const auto removed = std::min(remaining, temporary.amount);
        remaining -= removed;
        temporary.amount -= removed;
    }
    group.temporary.erase(std::remove_if(group.temporary.begin(), group.temporary.end(),
        [](const auto& entry) { return !entry.amount; }), group.temporary.end());
    if (const auto persistent = group.persistent.find(item); persistent != group.persistent.end()) {
        const auto removed = std::min(remaining, persistent->second);
        remaining -= removed;
        persistent->second -= removed;
        if (!persistent->second) group.persistent.erase(persistent);
    }
    event.amount = amount - remaining;
    if (event.amount) {
        const auto total = group.totals.find(item);
        if ((total->second -= event.amount) == 0) group.totals.erase(total);
    }
    if (group.Empty()) items.groups.erase(found);
    if (!event.amount) return 0;
    Subtract(items, item, event.amount);
    if (port.changed) port.changed(player, trinket, item, event.amount, false, false, legacy, true);
    const auto removed = event.amount;
    Notify(port, std::move(event));
    return removed;
}
inline void ClearGroup(std::uintptr_t player, const std::string& key, const Port& port) {
    for (bool trinket : {false, true}) {
        std::map<int,int> removed;
        {
            const auto owner = g_Players.find(player);
            if (owner == g_Players.end()) return;
            auto& items = owner->second.kinds[trinket];
            const auto group = items.groups.find(key);
            if (group == items.groups.end()) continue;
            removed.insert(group->second.totals.begin(), group->second.totals.end());
            items.groups.erase(group);
            for (const auto& [id, count] : removed) Subtract(items, id, count);
        }
        // Native reevaluation and listeners can mutate or remove the owner.
        if (port.changed) for (const auto& [id, count] : removed)
            port.changed(player, trinket, id, count, false, false, false, false);
        if (port.evaluate) port.evaluate(player);
        for (const auto& [id, count] : removed)
            Notify(port, {trinket ? 1057U : 1056U, player, id, count, -1, false, trinket, false, key});
    }
}
inline std::int32_t SetCount(std::uintptr_t player, bool trinket, std::int32_t item,
                             std::int32_t desired, const std::string& key,
                             bool costume, const Port& port) {
    const auto delta = std::max(desired, 0) - GroupCount(player, trinket, item, key);
    if (delta > 0) return Add(player, trinket, item, delta, key, -1, costume, port);
    return delta < 0 ? -Remove(player, trinket, item, -delta, key, false, port) : 0;
}
// Raw legacy mutation remains silent for state loading and existing callers.
inline void Change(std::uintptr_t player, std::int32_t item, std::int32_t amount) {
    if (amount > 0) Add(player, false, item, amount, "", -1, false, {});
    else if (amount < 0) Remove(player, false, item, static_cast<std::int32_t>(
        std::min<std::int64_t>(-static_cast<std::int64_t>(amount), INT32_MAX)), "", true, {});
}
inline void UpdateKindTimers(std::uintptr_t player, bool trinket, const Port& port) {
    const auto owner = g_Players.find(player);
    if (owner == g_Players.end()) return;
    auto& items = owner->second.kinds[trinket];
    const auto tick = ++items.tick;
    if (tick < items.nextDeadline) return; // ordinary frame: no allocation or scan
    std::vector<Notification> events;
    std::map<std::int32_t, std::int32_t> combined;
    items.nextDeadline = kNever;
    for (auto group = items.groups.begin(); group != items.groups.end();) {
        std::map<std::int32_t, std::int32_t> removed;
        auto& temporary = group->second.temporary;
        temporary.erase(std::remove_if(temporary.begin(), temporary.end(), [&](const auto& entry) {
            if (entry.deadline > tick) {
                items.nextDeadline = std::min(items.nextDeadline, entry.deadline);
                return false;
            }
            removed[entry.item] += entry.amount;
            combined[entry.item] += entry.amount;
            Subtract(items, entry.item, entry.amount);
            const auto total = group->second.totals.find(entry.item);
            if ((total->second -= entry.amount) == 0) group->second.totals.erase(total);
            return true;
        }), temporary.end());
        for (const auto& [item, amount] : removed)
            events.push_back({trinket ? 1057U : 1056U, player, item, amount,
                              -1, false, trinket, true, group->first});
        if (group->second.Empty()) group = items.groups.erase(group);
        else ++group;
    }
    if (events.empty()) return;
    for (const auto& [item, amount] : combined)
        if (port.changed) port.changed(player, trinket, item, amount, false, false, false, false);
    if (port.evaluate) port.evaluate(player);
    for (auto& event : events) Notify(port, std::move(event));
}
inline void UpdateTemporaryTimers(std::uintptr_t player, const Port& port) {
    const auto owner = g_Players.find(player);
    if (owner == g_Players.end()) return;
    UpdateKindTimers(player, false, port);
    UpdateKindTimers(player, true, port);
}
inline void Rebuild(Items& items) {
    items.totals.clear(); items.nextDeadline = kNever;
    for (const auto& [key, group] : items.groups) {
        for (const auto& [item, amount] : group.persistent) items.totals[item] += amount;
        for (const auto& entry : group.temporary) {
            items.totals[entry.item] += entry.amount;
            items.nextDeadline = std::min(items.nextDeadline, entry.deadline);
        }
    }
}
// Value snapshots let the owning game-state adapter persist named groups.
// Loading is silent; the unnamed legacy group is retained (PC LoadInnateItems).
inline Player Save(std::uintptr_t player) {
    const auto owner = g_Players.find(player);
    if (owner == g_Players.end()) return {};
    auto saved = owner->second;
    saved.type=-1;
    saved.byType.clear();
    for (auto& items : saved.kinds) { items.groups.erase(""); Rebuild(items); }
    return saved;
}
inline void Restore(std::uintptr_t player, Player saved) {
    auto& owner = g_Players[player];
    for (std::size_t kind = 0; kind < 2; ++kind) {
        auto& groups = saved.kinds[kind].groups;
        groups.erase("");
        if (auto legacy = owner.kinds[kind].groups.find(""); legacy != owner.kinds[kind].groups.end())
            groups.emplace("", legacy->second);
        // Saved timer deadlines are relative to the saved player tick.
        for (auto& [key, group] : groups) if (!key.empty())
            for (auto& entry : group.temporary) entry.deadline = owner.kinds[kind].tick + (entry.deadline - saved.kinds[kind].tick);
        saved.kinds[kind].tick = owner.kinds[kind].tick;
        Rebuild(saved.kinds[kind]);
    }
    owner.kinds = std::move(saved.kinds);
}
inline std::int32_t EffectiveCount(std::uintptr_t player, std::int32_t item,
                                   std::int32_t native, bool ignore) noexcept {
    if (ignore) return native;
    return static_cast<std::int32_t>(std::min<std::int64_t>(
        static_cast<std::int64_t>(native) + Count(player, item), INT32_MAX));
}
inline bool EffectiveHas(std::uintptr_t player, std::int32_t item,
                         bool native, bool ignore) noexcept {
    return native || (!ignore && Count(player, item) > 0);
}
inline bool EffectiveTrinketHas(std::uintptr_t player, std::int32_t item,
                                bool native, bool ignore) noexcept {
    return native || (!ignore && (TrinketCount(player, item & 0x7fff) > 0 ||
                                  TrinketCount(player, item | 0x8000) > 0));
}
inline std::int32_t EffectiveTrinketMultiplier(std::uintptr_t player, std::int32_t item,
                                              std::int32_t native, bool momsBox,
                                              bool ignore = false) noexcept {
    if (ignore) return native;
    auto extra = static_cast<std::int64_t>(TrinketCount(player, item & 0x7fff)) +
                 static_cast<std::int64_t>(TrinketCount(player, item | 0x8000)) * 2;
    if (extra > 0 && native == 0 && momsBox) ++extra;
    return static_cast<std::int32_t>(std::min<std::int64_t>(native + extra, INT32_MAX));
}
inline void ResetPlayer(std::uintptr_t player) noexcept { g_Players.erase(player); }
inline void Reset() noexcept { g_Players.clear(); g_BlockCandidates = {}; }

}  // namespace isaac::runtime::innate_collectibles
