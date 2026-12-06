#pragma once

#include "ports/save_file_port.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace isaac::runtime::netplay_account {

// Public account state contains no production endpoint, certificate pin,
// password, or server-side secret. Deployment configuration belongs to the
// private build.
inline constexpr std::size_t kMinimumUsernameBytes = 3;
inline constexpr std::size_t kMaximumUsernameBytes = 32;
inline constexpr std::size_t kMinimumTokenBytes = 32;
inline constexpr std::size_t kMaximumTokenBytes = 512;
inline constexpr std::size_t kMaximumRecordBytes = 576;
inline constexpr std::size_t kMaximumFileNameBytes = 40;

struct Account {
    std::uint64_t id{};
    std::array<char, kMaximumUsernameBytes + 1> username{};
};

struct Session {
    Account account{};
    std::array<char, kMaximumTokenBytes + 1> token{};
};

[[nodiscard]] inline bool IsAsciiAlpha(char value) noexcept {
    return (value >= 'A' && value <= 'Z') ||
           (value >= 'a' && value <= 'z');
}

[[nodiscard]] inline bool IsAsciiDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

[[nodiscard]] inline bool ValidUsername(std::string_view username) noexcept {
    if (username.size() < kMinimumUsernameBytes ||
        username.size() > kMaximumUsernameBytes ||
        !IsAsciiAlpha(username.front())) {
        return false;
    }
    for (const char value : username) {
        if (!IsAsciiAlpha(value) && !IsAsciiDigit(value) &&
            value != '.' && value != '_' && value != '-') {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool ValidToken(std::string_view token) noexcept {
    if (token.size() < kMinimumTokenBytes ||
        token.size() > kMaximumTokenBytes) {
        return false;
    }
    for (const char value : token) {
        if (!IsAsciiAlpha(value) && !IsAsciiDigit(value) &&
            value != '-' && value != '_') {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool ValidSlot(unsigned slot) noexcept {
    return slot >= 1 && slot <= 3;
}

[[nodiscard]] inline std::array<char, kMaximumFileNameBytes> FileName(
    unsigned slot) noexcept {
    std::array<char, kMaximumFileNameBytes> name{};
    if (ValidSlot(slot)) {
        std::snprintf(name.data(), name.size(), "netplay_account_%u.bin", slot);
    }
    return name;
}

namespace detail {

inline constexpr std::array<std::uint8_t, 8> kMagic{
    'I', 'N', 'A', 'C', 'C', 'T', '0', '1'};
inline constexpr std::uint16_t kVersion = 1;
inline constexpr std::size_t kVersionOffset = 8;
inline constexpr std::size_t kSlotOffset = 10;
inline constexpr std::size_t kUsernameLengthOffset = 11;
inline constexpr std::size_t kTokenLengthOffset = 12;
inline constexpr std::size_t kAccountIdOffset = 14;
inline constexpr std::size_t kPayloadOffset = 22;

inline std::uint16_t ReadLe16(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint16_t>(bytes[0]) |
           static_cast<std::uint16_t>(
               static_cast<std::uint16_t>(bytes[1]) << 8);
}

inline std::uint64_t ReadLe64(const std::uint8_t* bytes) noexcept {
    std::uint64_t value = 0;
    for (unsigned index = 0; index < 8; ++index)
        value |= static_cast<std::uint64_t>(bytes[index]) << (index * 8);
    return value;
}

inline std::uint32_t ReadLe32(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

inline void WriteLe16(std::uint8_t* bytes, std::uint16_t value) noexcept {
    bytes[0] = static_cast<std::uint8_t>(value);
    bytes[1] = static_cast<std::uint8_t>(value >> 8);
}

inline void WriteLe64(std::uint8_t* bytes, std::uint64_t value) noexcept {
    for (unsigned index = 0; index < 8; ++index)
        bytes[index] = static_cast<std::uint8_t>(value >> (index * 8));
}

inline void WriteLe32(std::uint8_t* bytes, std::uint32_t value) noexcept {
    bytes[0] = static_cast<std::uint8_t>(value);
    bytes[1] = static_cast<std::uint8_t>(value >> 8);
    bytes[2] = static_cast<std::uint8_t>(value >> 16);
    bytes[3] = static_cast<std::uint8_t>(value >> 24);
}

inline std::uint32_t Crc32(
    const std::uint8_t* bytes, std::size_t size) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t index = 0; index < size; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

template <std::size_t Size>
[[nodiscard]] inline std::size_t BoundedLength(
    const std::array<char, Size>& text) noexcept {
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] == 0) return index;
    }
    return text.size();
}

[[nodiscard]] inline bool SessionValid(const Session& session) noexcept {
    const std::size_t usernameLength =
        BoundedLength(session.account.username);
    const std::size_t tokenLength = BoundedLength(session.token);
    return session.account.id != 0 &&
           usernameLength < session.account.username.size() &&
           tokenLength < session.token.size() &&
           ValidUsername(std::string_view(
               session.account.username.data(), usernameLength)) &&
           ValidToken(std::string_view(session.token.data(), tokenLength));
}

inline std::size_t EncodeSession(
    unsigned slot, const Session& session,
    std::array<std::uint8_t, kMaximumRecordBytes>& bytes) noexcept {
    const std::string_view username(
        session.account.username.data(),
        BoundedLength(session.account.username));
    const std::string_view token(
        session.token.data(), BoundedLength(session.token));
    const std::size_t total =
        kPayloadOffset + username.size() + token.size() + sizeof(std::uint32_t);
    if (!ValidSlot(slot) || !SessionValid(session) || total > bytes.size())
        return 0;

    std::memcpy(bytes.data(), kMagic.data(), kMagic.size());
    WriteLe16(bytes.data() + kVersionOffset, kVersion);
    bytes[kSlotOffset] = static_cast<std::uint8_t>(slot);
    bytes[kUsernameLengthOffset] = static_cast<std::uint8_t>(username.size());
    WriteLe16(bytes.data() + kTokenLengthOffset,
              static_cast<std::uint16_t>(token.size()));
    WriteLe64(bytes.data() + kAccountIdOffset, session.account.id);
    std::memcpy(bytes.data() + kPayloadOffset, username.data(), username.size());
    std::memcpy(bytes.data() + kPayloadOffset + username.size(),
                token.data(), token.size());
    const std::size_t checksumOffset = total - sizeof(std::uint32_t);
    WriteLe32(bytes.data() + checksumOffset,
              Crc32(bytes.data(), checksumOffset));
    return total;
}

[[nodiscard]] inline bool DecodeSession(
    unsigned slot, std::string_view encoded, Session* output) noexcept {
    if (!output || !ValidSlot(slot) ||
        encoded.size() < kPayloadOffset + sizeof(std::uint32_t) ||
        encoded.size() > kMaximumRecordBytes) {
        return false;
    }
    const auto* bytes =
        reinterpret_cast<const std::uint8_t*>(encoded.data());
    if (!std::equal(kMagic.begin(), kMagic.end(), bytes) ||
        ReadLe16(bytes + kVersionOffset) != kVersion ||
        bytes[kSlotOffset] != slot) {
        return false;
    }

    const std::size_t usernameSize = bytes[kUsernameLengthOffset];
    const std::size_t tokenSize = ReadLe16(bytes + kTokenLengthOffset);
    const std::size_t expected =
        kPayloadOffset + usernameSize + tokenSize + sizeof(std::uint32_t);
    if (usernameSize < kMinimumUsernameBytes ||
        usernameSize > kMaximumUsernameBytes ||
        tokenSize < kMinimumTokenBytes ||
        tokenSize > kMaximumTokenBytes ||
        expected != encoded.size()) {
        return false;
    }

    const std::size_t checksumOffset =
        encoded.size() - sizeof(std::uint32_t);
    if (ReadLe32(bytes + checksumOffset) !=
        Crc32(bytes, checksumOffset)) {
        return false;
    }

    Session decoded{};
    decoded.account.id = ReadLe64(bytes + kAccountIdOffset);
    if (decoded.account.id == 0) return false;
    std::memcpy(decoded.account.username.data(),
                bytes + kPayloadOffset, usernameSize);
    decoded.account.username[usernameSize] = 0;
    std::memcpy(decoded.token.data(),
                bytes + kPayloadOffset + usernameSize, tokenSize);
    decoded.token[tokenSize] = 0;
    if (!SessionValid(decoded)) return false;
    *output = decoded;
    return true;
}

} // namespace detail

[[nodiscard]] inline Status LoadSession(
    ISaveFilePort* files, unsigned slot, Session* session) noexcept {
    if (!files || !session || !ValidSlot(slot))
        return Status{StatusCode::InvalidArgument};

    std::array<std::uint8_t, kMaximumRecordBytes> bytes{};
    std::size_t size = 0;
    const auto name = FileName(slot);
    const auto read = files->Read(
        name.data(), reinterpret_cast<char*>(bytes.data()), bytes.size(), &size);
    if (!read.ok()) return read;
    if (!detail::DecodeSession(
            slot,
            std::string_view(reinterpret_cast<const char*>(bytes.data()), size),
            session)) {
        return Status{StatusCode::Corrupted};
    }
    return Status::Ok();
}

[[nodiscard]] inline Status SaveSession(
    ISaveFilePort* files, unsigned slot, const Session& session) noexcept {
    if (!files || !ValidSlot(slot) || !detail::SessionValid(session))
        return Status{StatusCode::InvalidArgument};

    std::array<std::uint8_t, kMaximumRecordBytes> bytes{};
    const std::size_t size = detail::EncodeSession(slot, session, bytes);
    if (!size) return Status{StatusCode::InvalidArgument};
    const auto name = FileName(slot);
    return files->Write(
        name.data(),
        std::string_view(reinterpret_cast<const char*>(bytes.data()), size));
}

[[nodiscard]] inline Status ClearSession(
    ISaveFilePort* files, unsigned slot) noexcept {
    if (!files || !ValidSlot(slot))
        return Status{StatusCode::InvalidArgument};
    const auto name = FileName(slot);
    return files->Remove(name.data());
}

} // namespace isaac::runtime::netplay_account
