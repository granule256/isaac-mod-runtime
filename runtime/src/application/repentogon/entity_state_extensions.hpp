#pragma once

#include "application/player/innate_collectibles.hpp"
#include "application/repentogon/entity_save_state_file.hpp"
#include "domain/persistence/persistence_codec.hpp"
#include <span>

namespace isaac::runtime::entity_state_extensions {

using Kind = save_state_ids::Kind;
enum class Error : std::uint8_t {
    Ok, Argument, Kind, Length, Version, Count, Duplicate, Amount, Deadline,
    Mapping, Capacity
};
struct Result {
    Error error{Error::Ok};
    bool ok() const noexcept { return error == Error::Ok; }
};
inline constexpr std::size_t kMaximumBytes = PersistenceCodec::kMaximumFileSize;

// Process ESSM IDs are zero-based, including ID 0. No entity dereference or
// Lua calls: Player capture/restore uses only the existing innate value store.
// Non-player Store erases a recycled ID's old snapshot; Restore is a no-op.
Result Store(std::uint32_t id, Kind, std::uintptr_t entity);
// PC creates an empty Player extension when absent: both missing and captured
// empty snapshots clear named groups. Restore is silent and retains the
// destination's legacy unnamed groups.
Result Restore(std::uint32_t id, Kind, std::uintptr_t entity);
// Reads every source before changing any destination (overlap is supported).
// Missing sources erase destination snapshots. Conflicting aliases fail.
Result Copy(std::span<const std::uint32_t> sourceIds,
            std::span<const std::uint32_t> targetIds);
void Clear(std::span<const std::uint32_t> ids) noexcept;

struct Encoded : Result { std::vector<std::uint8_t> bytes; };
struct Record {
    std::uint32_t fileIndex{};
    innate_collectibles::Player player;
};
struct Staged : Result {
    std::uint32_t fileRecordCount{};
    std::vector<Record> records;
};
// SourceIds[fileIndex] is a zero-based process ID, NOT a Lua (id+1) value.
// Wire v1: magic8, version/totalBytes/fileRecordCount/snapshotCount u32 LE;
// each record: index/bodyBytes u32, then exactly two kinds. Each kind contains
// tick u64, groupCount u32. A group: keyBytes u32 + key, persistentCount and
// temporaryCount u32, (item i32, amount i32)*P, (item, amount, deadline u64)*T.
// Derived totals/deadline caches are never persisted. Outer bundle owns its
// integrity checksum. maximumBytes may lower the existing persistence bound.
Encoded Encode(std::span<const std::uint32_t> zeroBasedNativeSourceIds,
               std::size_t maximumBytes = kMaximumBytes);
Staged Decode(std::span<const std::uint8_t> bytes, std::size_t fileRecordCount,
              std::size_t maximumBytes = kMaximumBytes);
// All three mapping spans describe native decoded carriers. File IDs are
// zero-based positions, runtime IDs are zero-based process IDs. One file ID
// may map to multiple runtime IDs; a runtime ID cannot have conflicting inputs.
// Validate everything (including caller-edited staging) before changing the
// repository. Only Player mappings acquire snapshots; absent/non-player
// entries erase stale destination snapshots. Unreferenced staged records stay
// staged and are not installed. No live g_Players mutation until Restore.
Result Import(const Staged&, std::span<const std::uint32_t> fileIds,
              std::span<const std::uint32_t> runtimeIds,
              std::span<const Kind> kinds);

} // namespace isaac::runtime::entity_state_extensions
