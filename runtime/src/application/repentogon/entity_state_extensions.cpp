#include "application/repentogon/entity_state_extensions.hpp"
#include <bit>
#include <cstring>

namespace isaac::runtime::entity_state_extensions {
namespace {
namespace innate = innate_collectibles;
using Player = innate::Player;
using Snapshots = std::unordered_map<std::uint32_t, Player>;
Snapshots g_Snapshots;
constexpr std::array<std::uint8_t, 8> kMagic{'I','S','E','X','I','N','1',0};
constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kHeaderBytes = 24;

bool ValidKind(Kind kind) noexcept {
    return kind == Kind::Entity || kind == Kind::Player || kind == Kind::Familiar;
}
// All authoritative values are checked before rebuilding derived caches.
// No cap on item IDs is invented for collectibles; trinket IDs are already
// normalized by innate::Sanitize to the low 16 bits in the existing API.
Error Canonicalize(Player& player) {
    for (std::size_t kind = 0; kind < player.kinds.size(); ++kind) {
        auto& items = player.kinds[kind];
        if (items.groups.size() > UINT32_MAX) return Error::Count;
        items.totals.clear(); items.nextDeadline = innate::kNever;
        for (auto& [key, group] : items.groups) {
            if (key.empty()) return Error::Argument;
            if (key.size() > UINT32_MAX || group.persistent.size() > UINT32_MAX ||
                group.temporary.size() > UINT32_MAX) return Error::Count;
            group.totals.clear();
            auto add = [&](std::int32_t id, std::int32_t amount) {
                if (amount <= 0 || (kind && innate::Sanitize(id, true) != id)) return false;
                auto& total = items.totals[id];
                if (total > INT32_MAX - static_cast<std::int64_t>(amount)) return false;
                total += amount;
                group.totals[id] += amount; // bounded by the kind-wide total
                return true;
            };
            for (const auto& [id, amount] : group.persistent)
                if (!add(id, amount)) return Error::Amount;
            for (const auto& entry : group.temporary) {
                if (entry.deadline < items.tick) return Error::Deadline;
                if (!add(entry.item, entry.amount)) return Error::Amount;
                items.nextDeadline = std::min(items.nextDeadline, entry.deadline);
            }
        }
    }
    return Error::Ok;
}

struct Size {
    std::size_t value{}, limit{};
    bool Add(std::size_t n) noexcept {
        if (value > limit || n > limit - value) return false;
        value += n; return true;
    }
    bool Entries(std::size_t count, std::size_t width) noexcept {
        return count <= limit / width && Add(count * width);
    }
};
bool Measure(const Player& player, Size& size) noexcept {
    for (const auto& items : player.kinds) {
        if (!size.Add(12)) return false;
        for (const auto& [key, group] : items.groups)
            if (!size.Add(12) || !size.Add(key.size()) ||
                !size.Entries(group.persistent.size(), 8) ||
                !size.Entries(group.temporary.size(), 16)) return false;
    }
    return true;
}

void Put32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (unsigned n = 0; n < 4; ++n) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * n)));
}
void Put64(std::vector<std::uint8_t>& bytes, std::uint64_t value) {
    for (unsigned n = 0; n < 8; ++n) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * n)));
}
void PutPlayer(std::vector<std::uint8_t>& bytes, const Player& player) {
    for (const auto& items : player.kinds) {
        Put64(bytes, items.tick); Put32(bytes, static_cast<std::uint32_t>(items.groups.size()));
        for (const auto& [key, group] : items.groups) {
            Put32(bytes, static_cast<std::uint32_t>(key.size()));
            bytes.insert(bytes.end(), key.begin(), key.end());
            Put32(bytes, static_cast<std::uint32_t>(group.persistent.size()));
            Put32(bytes, static_cast<std::uint32_t>(group.temporary.size()));
            // unordered_map iteration order must not change encoded snapshots.
            std::vector<std::pair<std::int32_t, std::int32_t>> ordered(
                group.persistent.begin(), group.persistent.end());
            std::sort(ordered.begin(), ordered.end());
            for (const auto& [id, amount] : ordered) {
                Put32(bytes, static_cast<std::uint32_t>(id));
                Put32(bytes, static_cast<std::uint32_t>(amount));
            }
            for (const auto& entry : group.temporary) {
                Put32(bytes, static_cast<std::uint32_t>(entry.item));
                Put32(bytes, static_cast<std::uint32_t>(entry.amount)); Put64(bytes, entry.deadline);
            }
        }
    }
}

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t position{};
    std::size_t Remaining() const noexcept { return bytes.size() - position; }
    bool Take(std::size_t count, std::span<const std::uint8_t>* out) noexcept {
        if (count > Remaining()) return false;
        *out = bytes.subspan(position, count); position += count; return true;
    }
    bool U32(std::uint32_t* value) noexcept {
        std::span<const std::uint8_t> word;
        if (!Take(4, &word)) return false;
        *value = 0;
        for (unsigned n = 0; n < 4; ++n) *value |= static_cast<std::uint32_t>(word[n]) << (8 * n);
        return true;
    }
    bool U64(std::uint64_t* value) noexcept {
        std::span<const std::uint8_t> word;
        if (!Take(8, &word)) return false;
        *value = 0;
        for (unsigned n = 0; n < 8; ++n) *value |= static_cast<std::uint64_t>(word[n]) << (8 * n);
        return true;
    }
};
Error GetPlayer(Reader& reader, Player& player) {
    for (auto& items : player.kinds) {
        std::uint32_t count{};
        if (!reader.U64(&items.tick) || !reader.U32(&count)) return Error::Length;
        // Even an empty named group needs a length, one name byte and counts.
        if (count > reader.Remaining() / 13) return Error::Count;
        for (std::uint32_t n = 0; n < count; ++n) {
            std::uint32_t length{}, persistent{}, temporary{};
            std::span<const std::uint8_t> name;
            if (!reader.U32(&length) || !reader.Take(length, &name)) return Error::Length;
            if (!length) return Error::Argument;
            if (!reader.U32(&persistent) || !reader.U32(&temporary)) return Error::Length;
            if (static_cast<std::uint64_t>(persistent) * 8 +
                static_cast<std::uint64_t>(temporary) * 16 > reader.Remaining()) return Error::Count;
            std::string key(reinterpret_cast<const char*>(name.data()), name.size());
            auto [found, inserted] = items.groups.try_emplace(std::move(key));
            if (!inserted) return Error::Duplicate;
            auto& group = found->second;
            // Never reserve a claimed count. Allocation follows parsed entries.
            for (std::uint32_t p = 0; p < persistent; ++p) {
                std::uint32_t id{}, amount{};
                if (!reader.U32(&id) || !reader.U32(&amount)) return Error::Length;
                if (!group.persistent.emplace(std::bit_cast<std::int32_t>(id),
                        std::bit_cast<std::int32_t>(amount)).second) return Error::Duplicate;
            }
            for (std::uint32_t t = 0; t < temporary; ++t) {
                std::uint32_t id{}, amount{}; std::uint64_t deadline{};
                if (!reader.U32(&id) || !reader.U32(&amount) || !reader.U64(&deadline)) return Error::Length;
                group.temporary.push_back({std::bit_cast<std::int32_t>(id),
                    std::bit_cast<std::int32_t>(amount), deadline});
            }
        }
    }
    return reader.Remaining() ? Error::Length : Canonicalize(player);
}

struct Mapping { std::uint32_t source{}; Kind kind{}; };
using Mappings = std::unordered_map<std::uint32_t, Mapping>;
Result Commit(Snapshots& updates, const Mappings& targets) {
    // Any allocation required for the final repository's bucket table occurs
    // before deleting old values. Nodes themselves are moved from staging.
    if (updates.size() > g_Snapshots.max_size() - g_Snapshots.size()) return {Error::Capacity};
    const auto required = g_Snapshots.size() + updates.size();
    if (static_cast<double>(required) > static_cast<double>(g_Snapshots.bucket_count()) *
            g_Snapshots.max_load_factor()) g_Snapshots.reserve(required);
    for (const auto& [target, mapping] : targets) {
        static_cast<void>(mapping); g_Snapshots.erase(target);
    }
    g_Snapshots.merge(updates);
    return {};
}
} // namespace

Result Store(std::uint32_t id, Kind kind, std::uintptr_t entity) {
    if (!ValidKind(kind)) return {Error::Kind};
    if (kind != Kind::Player) { g_Snapshots.erase(id); return {}; }
    if (!entity) return {Error::Argument};
    auto player = innate::Save(entity);
    if (auto error = Canonicalize(player); error != Error::Ok) return {error};
    Size size{0, kMaximumBytes};
    if (!Measure(player, size)) return {Error::Capacity};
    g_Snapshots.insert_or_assign(id, std::move(player));
    return {};
}
Result Restore(std::uint32_t id, Kind kind, std::uintptr_t entity) {
    if (!ValidKind(kind)) return {Error::Kind};
    if (kind != Kind::Player) return {};
    if (!entity) return {Error::Argument};
    const auto found = g_Snapshots.find(id);
    if (found == g_Snapshots.end()) { innate::Restore(entity, {}); return {}; }
    const auto owner = innate::g_Players.find(entity);
    for (std::size_t kindIndex = 0; kindIndex < 2; ++kindIndex) {
        const auto tick = owner == innate::g_Players.end() ? 0 : owner->second.kinds[kindIndex].tick;
        const auto& items = found->second.kinds[kindIndex];
        for (const auto& [key, group] : items.groups) {
            static_cast<void>(key);
            for (const auto& entry : group.temporary)
                if (entry.deadline - items.tick > UINT64_MAX - tick) return {Error::Deadline};
        }
    }
    innate::Restore(entity, found->second);
    return {};
}
Result Copy(std::span<const std::uint32_t> sources, std::span<const std::uint32_t> targets) {
    if (sources.size() != targets.size()) return {Error::Mapping};
    if (sources.size() > save_state_ids::kMaxFileStates) return {Error::Count};
    Mappings mappings;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto [found, inserted] = mappings.emplace(targets[i], Mapping{sources[i], Kind::Player});
        if (!inserted && found->second.source != sources[i]) return {Error::Mapping};
    }
    Snapshots updates;
    for (const auto& [target, mapping] : mappings)
        if (const auto found = g_Snapshots.find(mapping.source); found != g_Snapshots.end())
            updates.emplace(target, found->second);
    return Commit(updates, mappings);
}
void Clear(std::span<const std::uint32_t> ids) noexcept {
    for (auto id : ids) g_Snapshots.erase(id);
}

Encoded Encode(std::span<const std::uint32_t> sources, std::size_t maximumBytes) {
    if (sources.size() > save_state_ids::kMaxFileStates) return {{Error::Count}, {}};
    Size size{0, std::min(maximumBytes, kMaximumBytes)};
    if (!size.Add(kHeaderBytes)) return {{Error::Capacity}, {}};
    std::uint32_t count{};
    for (auto id : sources) if (const auto found = g_Snapshots.find(id); found != g_Snapshots.end()) {
        if (!size.Add(8) || !Measure(found->second, size)) return {{Error::Capacity}, {}};
        ++count;
    }
    Encoded result;
    result.bytes.reserve(size.value); // computed from actual stored values, not file claims
    result.bytes.insert(result.bytes.end(), kMagic.begin(), kMagic.end());
    Put32(result.bytes, kVersion); Put32(result.bytes, static_cast<std::uint32_t>(size.value));
    Put32(result.bytes, static_cast<std::uint32_t>(sources.size())); Put32(result.bytes, count);
    for (std::size_t i = 0; i < sources.size(); ++i)
        if (const auto found = g_Snapshots.find(sources[i]); found != g_Snapshots.end()) {
            Size body{0, kMaximumBytes}; static_cast<void>(Measure(found->second, body));
            Put32(result.bytes, static_cast<std::uint32_t>(i));
            Put32(result.bytes, static_cast<std::uint32_t>(body.value)); PutPlayer(result.bytes, found->second);
        }
    return result;
}
Staged Decode(std::span<const std::uint8_t> bytes, std::size_t fileRecordCount,
              std::size_t maximumBytes) {
    auto fail = [](Error error) { return Staged{{error}, 0, {}}; };
    if (bytes.size() > std::min(maximumBytes, kMaximumBytes)) return fail(Error::Capacity);
    if (fileRecordCount > save_state_ids::kMaxFileStates) return fail(Error::Count);
    if (bytes.size() < kHeaderBytes) return fail(Error::Length);
    if (std::memcmp(bytes.data(), kMagic.data(), kMagic.size())) return fail(Error::Version);
    Reader reader{bytes, 8};
    std::uint32_t version{}, length{}, fileCount{}, count{};
    if (!reader.U32(&version) || !reader.U32(&length) ||
        !reader.U32(&fileCount) || !reader.U32(&count)) return fail(Error::Length);
    if (version != kVersion) return fail(Error::Version);
    if (length != bytes.size()) return fail(Error::Length);
    if (fileCount != fileRecordCount || count > fileCount || count > reader.Remaining() / 32)
        return fail(Error::Count);
    Staged result; result.fileRecordCount = fileCount;
    std::unordered_map<std::uint32_t, bool> seen;
    for (std::uint32_t n = 0; n < count; ++n) {
        std::uint32_t index{}, bodyLength{};
        std::span<const std::uint8_t> body;
        if (!reader.U32(&index) || !reader.U32(&bodyLength) || !reader.Take(bodyLength, &body))
            return fail(Error::Length);
        if (index >= fileCount) return fail(Error::Mapping);
        if (!seen.emplace(index, true).second) return fail(Error::Duplicate);
        Reader sub{body}; Player player;
        if (auto error = GetPlayer(sub, player); error != Error::Ok) return fail(error);
        result.records.push_back({index, std::move(player)});
    }
    if (reader.Remaining()) return fail(Error::Length);
    return result;
}
Result Import(const Staged& staged, std::span<const std::uint32_t> fileIds,
              std::span<const std::uint32_t> runtimeIds, std::span<const Kind> kinds) {
    if (!staged.ok()) return {staged.error};
    if (fileIds.size() != runtimeIds.size() || fileIds.size() != kinds.size()) return {Error::Mapping};
    if (staged.fileRecordCount > save_state_ids::kMaxFileStates ||
        fileIds.size() > save_state_ids::kMaxFileStates || staged.records.size() > staged.fileRecordCount)
        return {Error::Count};
    // Public staging can be edited by a caller: validate and rebuild it again.
    Snapshots canonical;
    Size size{kHeaderBytes, kMaximumBytes};
    for (const auto& record : staged.records) {
        if (record.fileIndex >= staged.fileRecordCount) return {Error::Mapping};
        if (canonical.contains(record.fileIndex)) return {Error::Duplicate};
        auto player = record.player;
        if (auto error = Canonicalize(player); error != Error::Ok) return {error};
        if (!size.Add(8) || !Measure(player, size)) return {Error::Capacity};
        canonical.emplace(record.fileIndex, std::move(player));
    }
    Mappings targets;
    std::unordered_map<std::uint32_t, Kind> sourceKinds;
    for (std::size_t i = 0; i < fileIds.size(); ++i) {
        if (fileIds[i] >= staged.fileRecordCount) return {Error::Mapping};
        if (!ValidKind(kinds[i])) return {Error::Kind};
        const auto [source, fresh] = sourceKinds.emplace(fileIds[i], kinds[i]);
        if (!fresh && source->second != kinds[i]) return {Error::Mapping};
        if (canonical.contains(fileIds[i]) && kinds[i] != Kind::Player) return {Error::Mapping};
        const auto [target, inserted] = targets.emplace(runtimeIds[i], Mapping{fileIds[i], kinds[i]});
        if (!inserted && (target->second.source != fileIds[i] || target->second.kind != kinds[i]))
            return {Error::Mapping};
    }
    Snapshots updates;
    for (const auto& [target, mapping] : targets)
        if (mapping.kind == Kind::Player)
            if (const auto saved = canonical.find(mapping.source); saved != canonical.end())
                updates.emplace(target, saved->second);
    return Commit(updates, targets);
}
} // namespace isaac::runtime::entity_state_extensions
