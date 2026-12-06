#pragma once

// Optional protocol handshake and bounded transport-neutral envelope for
// in-progress online joins. Clients that never send the capability request do
// not observe this codec or any late-join message.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

namespace isaac::runtime::online_latejoin_codec {

inline constexpr std::string_view kCapabilityRequest = "IJOINCAPS";
inline constexpr std::string_view kCapabilityLine = "CAPS LATEJOIN1";
inline constexpr std::string_view kCapabilityToken = "LATEJOIN1";
inline constexpr std::array<std::uint8_t, 8> kMagic = {
    'I', 'J', 'E', 'N', 'V', '0', '0', '1',
};
inline constexpr std::uint16_t kSchemaVersion = 1;
inline constexpr std::uint16_t kFlagNativeSnapshot = 1U << 0U;
inline constexpr std::uint16_t kKnownFlags = kFlagNativeSnapshot;
inline constexpr std::size_t kFixedHeaderBytes = 28;
inline constexpr std::size_t kMaxPayloadBytes = 16U * 1024U * 1024U;
inline constexpr std::size_t kMaxWireBytes =
    kFixedHeaderBytes + kMaxPayloadBytes;

enum class CapabilityObservation : std::uint8_t {
    Ignored,
    Available,
};

enum class Result : std::uint8_t {
    Ok,
    InvalidLengths,
    TooLarge,
    Truncated,
    BadMagic,
    UnsupportedVersion,
    InvalidFlags,
    TrailingBytes,
    BindingMismatch,
};

struct Frame {
    std::uint16_t flags{};
    std::vector<std::uint8_t> payload;
};

[[nodiscard]] constexpr bool IsCapabilityRequest(
    std::string_view line) noexcept {
    return line == kCapabilityRequest;
}

[[nodiscard]] constexpr CapabilityObservation ObserveCapability(
    std::string_view line) noexcept {
    return line == kCapabilityLine
               ? CapabilityObservation::Available
               : CapabilityObservation::Ignored;
}

[[nodiscard]] constexpr CapabilityObservation ObserveCapabilityToken(
    std::string_view token) noexcept {
    return token == kCapabilityToken
               ? CapabilityObservation::Available
               : CapabilityObservation::Ignored;
}

namespace detail {

inline constexpr std::uint64_t kBindingOffset =
    1469598103934665603ULL;
inline constexpr std::uint64_t kBindingPrime =
    1099511628211ULL;

inline void MixByte(std::uint64_t& hash, std::uint8_t byte) noexcept {
    hash ^= byte;
    hash *= kBindingPrime;
}

inline void MixBytes(
    std::uint64_t& hash, const void* data, std::size_t size) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t index = 0; index < size; ++index) {
        MixByte(hash, bytes[index]);
    }
}

inline void MixU16(std::uint64_t& hash, std::uint16_t value) noexcept {
    MixByte(hash, static_cast<std::uint8_t>(value));
    MixByte(hash, static_cast<std::uint8_t>(value >> 8U));
}

inline void MixU32(std::uint64_t& hash, std::uint32_t value) noexcept {
    for (unsigned shift = 0; shift < 32U; shift += 8U) {
        MixByte(hash, static_cast<std::uint8_t>(value >> shift));
    }
}

[[nodiscard]] inline std::uint16_t ReadU16(
    const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>(data[0]) |
           static_cast<std::uint16_t>(
               static_cast<std::uint16_t>(data[1]) << 8U);
}

[[nodiscard]] inline std::uint32_t ReadU32(
    const std::uint8_t* data) noexcept {
    std::uint32_t value = 0;
    for (unsigned shift = 0; shift < 32U; shift += 8U) {
        value |= static_cast<std::uint32_t>(data[shift / 8U]) << shift;
    }
    return value;
}

[[nodiscard]] inline std::uint64_t ReadU64(
    const std::uint8_t* data) noexcept {
    std::uint64_t value = 0;
    for (unsigned shift = 0; shift < 64U; shift += 8U) {
        value |= static_cast<std::uint64_t>(data[shift / 8U]) << shift;
    }
    return value;
}

inline void WriteU16(
    std::uint8_t* data, std::uint16_t value) noexcept {
    data[0] = static_cast<std::uint8_t>(value);
    data[1] = static_cast<std::uint8_t>(value >> 8U);
}

inline void WriteU32(
    std::uint8_t* data, std::uint32_t value) noexcept {
    for (unsigned shift = 0; shift < 32U; shift += 8U) {
        data[shift / 8U] =
            static_cast<std::uint8_t>(value >> shift);
    }
}

inline void WriteU64(
    std::uint8_t* data, std::uint64_t value) noexcept {
    for (unsigned shift = 0; shift < 64U; shift += 8U) {
        data[shift / 8U] =
            static_cast<std::uint8_t>(value >> shift);
    }
}

[[nodiscard]] inline std::uint64_t Binding(
    std::uint16_t flags,
    std::uint32_t total_size,
    std::uint32_t payload_size,
    const std::uint8_t* payload) noexcept {
    std::uint64_t hash = kBindingOffset;
    MixBytes(hash, kMagic.data(), kMagic.size());
    MixU16(hash, kSchemaVersion);
    MixU16(hash, flags);
    MixU32(hash, total_size);
    MixU32(hash, payload_size);
    MixBytes(hash, payload, payload_size);
    return hash;
}

} // namespace detail

[[nodiscard]] inline Result Encode(
    const Frame& frame, std::vector<std::uint8_t>& wire) noexcept {
    wire.clear();
    if (frame.payload.empty() ||
        frame.payload.size() > kMaxPayloadBytes ||
        frame.payload.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return frame.payload.size() > kMaxPayloadBytes
                   ? Result::TooLarge
                   : Result::InvalidLengths;
    }
    if ((frame.flags & ~kKnownFlags) != 0U) {
        return Result::InvalidFlags;
    }

    const auto payload_size =
        static_cast<std::uint32_t>(frame.payload.size());
    const auto total_size =
        static_cast<std::uint32_t>(kFixedHeaderBytes + frame.payload.size());
    const auto binding = detail::Binding(
        frame.flags, total_size, payload_size, frame.payload.data());

    wire.resize(total_size);
    std::memcpy(wire.data(), kMagic.data(), kMagic.size());
    detail::WriteU16(wire.data() + 8, kSchemaVersion);
    detail::WriteU16(wire.data() + 10, frame.flags);
    detail::WriteU32(wire.data() + 12, total_size);
    detail::WriteU32(wire.data() + 16, payload_size);
    detail::WriteU64(wire.data() + 20, binding);
    std::memcpy(
        wire.data() + kFixedHeaderBytes,
        frame.payload.data(), frame.payload.size());
    return Result::Ok;
}

[[nodiscard]] inline Result Decode(
    const std::uint8_t* wire, std::size_t size,
    Frame& frame) noexcept {
    if (wire == nullptr || size < kFixedHeaderBytes) {
        return Result::Truncated;
    }
    if (std::memcmp(wire, kMagic.data(), kMagic.size()) != 0) {
        return Result::BadMagic;
    }
    const auto version = detail::ReadU16(wire + 8);
    const auto flags = detail::ReadU16(wire + 10);
    const auto total_size = detail::ReadU32(wire + 12);
    const auto payload_size = detail::ReadU32(wire + 16);
    const auto binding = detail::ReadU64(wire + 20);
    if (version != kSchemaVersion) {
        return Result::UnsupportedVersion;
    }
    if ((flags & ~kKnownFlags) != 0U) {
        return Result::InvalidFlags;
    }
    if (total_size > kMaxWireBytes) {
        return Result::TooLarge;
    }
    if (total_size > size) {
        return Result::Truncated;
    }
    if (total_size < size) {
        return Result::TrailingBytes;
    }
    if (payload_size == 0U ||
        payload_size > kMaxPayloadBytes ||
        payload_size != total_size - kFixedHeaderBytes) {
        return Result::InvalidLengths;
    }
    const auto* payload = wire + kFixedHeaderBytes;
    if (binding !=
        detail::Binding(flags, total_size, payload_size, payload)) {
        return Result::BindingMismatch;
    }

    Frame decoded{};
    decoded.flags = flags;
    decoded.payload.resize(payload_size);
    std::memcpy(decoded.payload.data(), payload, payload_size);
    frame = std::move(decoded);
    return Result::Ok;
}

} // namespace isaac::runtime::online_latejoin_codec
