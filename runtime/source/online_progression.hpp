#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace isaac::runtime::online_progression {

// Semantic progress only; native headers, slot names and pointers stay local.
// Schema 1 targets the Switch 1.7.9b progression fields.
inline constexpr std::size_t kAchievementCount = 638;
inline constexpr std::size_t kEventCount = 496;
inline constexpr std::size_t kCollectionCount = 733;
inline constexpr std::size_t kWireBytes = 3680;
inline constexpr std::size_t kChunkBytes = 192;
inline constexpr std::size_t kChunkCount = (kWireBytes + kChunkBytes - 1) / kChunkBytes;
using Wire = std::array<std::uint8_t, kWireBytes>;

struct Snapshot {
    std::array<std::uint8_t, kAchievementCount> achievements{};
    std::array<std::uint32_t, kEventCount> events{};
    std::array<std::uint8_t, kCollectionCount> collection{};
    std::array<std::uint32_t, 14> levels{};
    std::array<std::uint8_t, 7> minibosses{};
    std::array<std::uint8_t, 104> bosses{};
    std::array<std::uint8_t, 46> challenges{};
    std::array<std::int32_t, 27> cutscenes{};
};

template<class Value, class Flags, class Unsigned, class Signed>
inline void Fields(Value& value, Flags flags, Unsigned counters, Signed signedCounters) noexcept {
    flags(value.achievements); counters(value.events); flags(value.collection);
    counters(value.levels); flags(value.minibosses); flags(value.bosses);
    flags(value.challenges); signedCounters(value.cutscenes);
}

struct EventRules {
    // Completion marks and best scores are maxima, not additive statistics.
    std::array<bool, kEventCount> maximum{};
};

[[nodiscard]] inline Snapshot MergeEarned(
    const Snapshot& personal, const Snapshot& baseline,
    const Snapshot& current, const EventRules& rules) noexcept {
    auto result = personal;
    for (std::size_t i = 0; i < result.achievements.size(); ++i)
        result.achievements[i] |= current.achievements[i] & ~baseline.achievements[i];
    for (std::size_t i = 0; i < result.collection.size(); ++i)
        result.collection[i] |= current.collection[i] & ~baseline.collection[i];
    const auto flags = [](auto& target, const auto& start, const auto& end) {
        for (std::size_t i = 0; i < target.size(); ++i) target[i] |= end[i] & ~start[i];
    };
    flags(result.minibosses, baseline.minibosses, current.minibosses);
    flags(result.bosses, baseline.bosses, current.bosses);
    flags(result.challenges, baseline.challenges, current.challenges);
    for (std::size_t i = 0; i < result.levels.size(); ++i) {
        if (current.levels[i] > baseline.levels[i])
            result.levels[i] = static_cast<std::uint32_t>(std::min<std::uint64_t>(UINT32_MAX,
                static_cast<std::uint64_t>(personal.levels[i]) + current.levels[i] - baseline.levels[i]));
    }
    for (std::size_t i = 0; i < result.cutscenes.size(); ++i) {
        const auto delta = std::max<std::int64_t>(0,
            static_cast<std::int64_t>(current.cutscenes[i]) - baseline.cutscenes[i]);
        result.cutscenes[i] = static_cast<std::int32_t>(std::clamp<std::int64_t>(
            static_cast<std::int64_t>(personal.cutscenes[i]) + delta, INT32_MIN, INT32_MAX));
    }
    for (std::size_t i = 0; i < result.events.size(); ++i) {
        if (current.events[i] == baseline.events[i]) continue;
        if (rules.maximum[i]) {
            result.events[i] = std::max(personal.events[i], current.events[i]);
        } else {
            // Native counters use a 32-bit signed increment (also for token
            // consumption). Widen before adding and clamp to the wire range.
            auto delta = static_cast<std::int64_t>(current.events[i]) - baseline.events[i];
            // Token and next-run Blessing consumption is relative to the shared
            // baseline; a lower shared allowance must not replace the own one.
            if (i != 21 && i != 114) delta = std::max<std::int64_t>(0, delta);
            const auto value = static_cast<std::int64_t>(personal.events[i]) + delta;
            result.events[i] = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(value, 0, UINT32_MAX));
        }
    }
    return result;
}

inline void Intersect(Snapshot& shared, const Snapshot& peer) noexcept {
    for (std::size_t i = 0; i < shared.achievements.size(); ++i)
        shared.achievements[i] &= peer.achievements[i];
    for (std::size_t i = 0; i < shared.events.size(); ++i)
        shared.events[i] = std::min(shared.events[i], peer.events[i]);
    for (std::size_t i = 0; i < shared.collection.size(); ++i)
        shared.collection[i] &= peer.collection[i];
    for (std::size_t i = 0; i < shared.levels.size(); ++i)
        shared.levels[i] = std::min(shared.levels[i], peer.levels[i]);
    for (std::size_t i = 0; i < shared.minibosses.size(); ++i)
        shared.minibosses[i] &= peer.minibosses[i];
    for (std::size_t i = 0; i < shared.bosses.size(); ++i) shared.bosses[i] &= peer.bosses[i];
    for (std::size_t i = 0; i < shared.challenges.size(); ++i)
        shared.challenges[i] &= peer.challenges[i];
    for (std::size_t i = 0; i < shared.cutscenes.size(); ++i)
        shared.cutscenes[i] = std::min(shared.cutscenes[i], peer.cutscenes[i]);
}

[[nodiscard]] inline Wire Encode(const Snapshot& value) noexcept {
    Wire wire{};
    wire[0] = 1;
    std::size_t pos = 4;
    const auto flags = [&](const auto& values) {
        for (const auto flag : values) wire[pos++] = flag != 0;
    };
    const auto counters = [&](const auto& values) {
        for (const auto count : values)
            for (unsigned shift = 0; shift != 32; shift += 8)
                wire[pos++] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(count) >> shift);
    };
    Fields(value, flags, counters, counters);
    return wire;
}

[[nodiscard]] inline bool Decode(const std::uint8_t* bytes, std::size_t size,
                                  Snapshot& output) noexcept {
    if (!bytes || size != kWireBytes || bytes[0] != 1 || bytes[1] || bytes[2] || bytes[3])
        return false;
    Snapshot next{};
    std::size_t pos = 4;
    bool valid = true;
    const auto flags = [&](auto& values) {
        for (auto& flag : values) { flag = bytes[pos++]; if (flag > 1) valid = false; }
    };
    const auto counters = [&](auto& values) {
        for (auto& count : values) {
            std::uint32_t word{};
            for (unsigned shift = 0; shift != 32; shift += 8)
                word |= static_cast<std::uint32_t>(bytes[pos++]) << shift;
            count = static_cast<std::remove_reference_t<decltype(count)>>(word);
        }
    };
    Fields(next, flags, counters, counters);
    if (!valid) return false;
    output = next;
    return true;
}

[[nodiscard]] inline std::uint32_t Checksum(const Wire& wire) noexcept {
    std::uint32_t sum = 2166136261u;
    for (const auto byte : wire) sum = (sum ^ byte) * 16777619u;
    return sum;
}

[[nodiscard]] inline std::string ChunkHex(const Wire& wire, std::size_t index) {
    if (index >= kChunkCount) return {};
    constexpr char hex[] = "0123456789abcdef";
    const auto start = index * kChunkBytes;
    const auto count = std::min(kChunkBytes, wire.size() - start);
    std::string result(count * 2, '\0');
    for (std::size_t i = 0; i < count; ++i) {
        result[i * 2] = hex[wire[start + i] >> 4];
        result[i * 2 + 1] = hex[wire[start + i] & 15];
    }
    return result;
}

class Transfer {
public:
    void Reset() noexcept { id_ = 0; seen_.fill(false); }
    [[nodiscard]] bool Begin(std::uint64_t id, std::size_t size,
                              std::uint32_t checksum) noexcept {
        Reset();
        if (!id || size != kWireBytes) return false;
        id_ = id;
        checksum_ = checksum;
        return true;
    }
    [[nodiscard]] bool Chunk(std::uint64_t id, std::size_t index,
                              std::string_view hex) noexcept {
        if (!id_ || id != id_ || index >= kChunkCount) return false;
        const auto start = index * kChunkBytes;
        const auto count = std::min(kChunkBytes, wire_.size() - start);
        if (hex.size() != count * 2) return false;
        std::array<std::uint8_t, kChunkBytes> decoded{};
        const auto digit = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            return -1;
        };
        for (std::size_t i = 0; i < count; ++i) {
            const int high = digit(hex[i*2]), low = digit(hex[i*2+1]);
            if (high < 0 || low < 0) return false;
            decoded[i] = static_cast<std::uint8_t>(high * 16 + low);
        }
        if (seen_[index])
            return std::equal(decoded.begin(), decoded.begin()+count, wire_.begin()+start);
        std::copy_n(decoded.begin(), count, wire_.begin()+start);
        seen_[index] = true;
        return true;
    }
    [[nodiscard]] bool Finish(std::uint64_t id, Snapshot& output) const noexcept {
        return id_ && id_ == id &&
            std::all_of(seen_.begin(), seen_.end(), [](bool seen) { return seen; }) &&
            Checksum(wire_) == checksum_ && Decode(wire_.data(), wire_.size(), output);
    }
private:
    Wire wire_{};
    std::array<bool, kChunkCount> seen_{};
    std::uint64_t id_{};
    std::uint32_t checksum_{};
};

} // namespace isaac::runtime::online_progression
