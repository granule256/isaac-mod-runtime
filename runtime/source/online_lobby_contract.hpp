#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace isaac::runtime::online {

inline constexpr unsigned kLegacyInputCadenceHz = 30;
inline constexpr unsigned kInputCadence60Hz = 60;
inline constexpr std::uint32_t kVeryNearMaxRttMs = 64;
inline constexpr std::uint32_t kNearMaxRttMs = 127;
inline constexpr std::uint32_t kMaximumLobbyRttMs = 60000;
inline constexpr std::uint32_t kMaximumFreshLobbyRttAgeMs = 30000;

enum class LobbyState : std::uint8_t {
    // Legacy ROOMINFO contains only joinable rooms and therefore maps to Open.
    Open,
    Full,
    Running,
};

enum class LobbyDistance : std::uint8_t {
    Any,
    VeryNear,
    Near,
    Far,
};

struct LobbyConfig {
    unsigned mode{};
    unsigned capacity{2};
    unsigned tag{};
    std::uint32_t seed{};
    int password{-1};
    unsigned challenge{};
    unsigned input_delay{3};
    unsigned input_cadence_hz{kLegacyInputCadenceHz};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return mode <= 5 && capacity >= 2 && capacity <= 4 && tag <= 5 &&
            password >= -1 && password <= 999999 && challenge <= 45 &&
            ((input_cadence_hz == kLegacyInputCadenceHz &&
              input_delay >= 1 && input_delay <= 5) ||
             (input_cadence_hz == kInputCadence60Hz &&
              input_delay >= 3 && input_delay <= 4)) &&
            (mode != 4 || challenge != 0);
    }
};

struct LobbyMember {
    std::int32_t character{};
    std::array<char, 33> name{};
};

struct LobbyListing {
    std::array<char, 7> code{};
    LobbyConfig config{};
    unsigned occupants{};
    bool locked{};
    std::array<char, 33> host{};
    std::array<char, 33> host_account{};
    LobbyState state{LobbyState::Open};
    // Legacy servers listed joinable rooms only. LOBBYSTATUS1 overrides this.
    bool joinable{true};
    std::array<char, 33> region{};
    std::uint32_t rtt_ms{};
    std::uint32_t rtt_age_ms{};
    // True only for a fresh relay-cached host RTTREPORT.
    bool rtt_known{};
};

struct QuickSearchResult {
    std::array<char, 65> token{};
    unsigned open{};
    unsigned running{};
};

struct ChatMessage {
    unsigned slot{};
    std::uint32_t nonce{};
    std::array<char, 33> name{};
    std::array<char, 241> text{};
};

[[nodiscard]] inline bool HostMatchesAccount(
    const LobbyListing& room, std::string_view account) noexcept {
    return !account.empty() && account == std::string_view(
        room.host_account[0] ? room.host_account.data() : room.host.data());
}

[[nodiscard]] inline bool ValidChatText(std::string_view text) noexcept {
    if (text.empty() || text.size() > 240) return false;
    bool nonblank = false;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        std::uint32_t value = first;
        unsigned extra{};
        if (first >= 0xc2 && first <= 0xdf) { value &= 0x1f; extra = 1; }
        else if (first >= 0xe0 && first <= 0xef) { value &= 0x0f; extra = 2; }
        else if (first >= 0xf0 && first <= 0xf4) { value &= 7; extra = 3; }
        else if (first >= 0x80) return false;
        if (i + extra > text.size()) return false;
        for (unsigned n = 0; n < extra; ++n) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0) != 0x80) return false;
            value = (value << 6) | (byte & 0x3f);
        }
        if ((extra == 1 && value < 0x80) || (extra == 2 && value < 0x800) ||
            (extra == 3 && value < 0x10000) || value > 0x10ffff ||
            (value >= 0xd800 && value <= 0xdfff) || value < 32 ||
            (value >= 0x7f && value <= 0x9f)) return false;
        if (value != 32 && value != 0x3000) nonblank = true;
    }
    return nonblank;
}

inline constexpr std::size_t kMaximumDisplayNameBytes = 32;

[[nodiscard]] inline bool ValidDisplayName(std::string_view text) noexcept {
    if (text.size() > kMaximumDisplayNameBytes || !ValidChatText(text) ||
        text.front() == ' ' || text.back() == ' ' ||
        text.substr(0, 3) == "\xe3\x80\x80" ||
        (text.size() >= 3 && text.substr(text.size() - 3) == "\xe3\x80\x80")) return false;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        unsigned extra = first < 0x80 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        std::uint32_t value = first & (extra == 0 ? 0x7f : extra == 1 ? 0x1f : extra == 2 ? 0xf : 7);
        while (extra--) value = (value << 6) | (static_cast<unsigned char>(text[i++]) & 0x3f);
        if ((value >= 0x200b && value <= 0x200f) ||
            (value >= 0x2028 && value <= 0x202e) ||
            (value >= 0x2066 && value <= 0x2069) || value == 0xfeff) return false;
    }
    return true;
}

// Keep the line protocol ASCII and the signed ticket's 32-byte name field.
[[nodiscard]] inline bool EncodeDisplayName(
    std::string_view name, std::array<char, 66>* token) noexcept {
    if (!token || !ValidDisplayName(name)) return false;
    *token = {};
    (*token)[0] = '~';
    constexpr char hex[] = "0123456789abcdef";
    std::size_t i = 1;
    for (const unsigned char byte : name) {
        (*token)[i++] = hex[byte >> 4];
        (*token)[i++] = hex[byte & 15];
    }
    return true;
}

[[nodiscard]] inline bool DecodeDisplayName(
    std::string_view token, std::array<char, 33>* name) noexcept {
    if (!name || token.empty()) return false;
    std::array<char, 33> decoded{};
    if (token.front() != '~') {
        if (token.size() > kMaximumDisplayNameBytes ||
            token.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") !=
                std::string_view::npos) return false;
        token.copy(decoded.data(), token.size());
    } else {
        token.remove_prefix(1);
        if (token.empty() || token.size() > kMaximumDisplayNameBytes * 2 || token.size() % 2) return false;
        const auto digit = [](unsigned char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        for (std::size_t i = 0; i < token.size(); i += 2) {
            const int hi = digit(token[i]), lo = digit(token[i + 1]);
            if (hi < 0 || lo < 0) return false;
            decoded[i / 2] = static_cast<char>((hi << 4) | lo);
        }
        if (!ValidDisplayName({decoded.data(), token.size() / 2})) return false;
    }
    *name = decoded;
    return true;
}

} // namespace isaac::runtime::online
