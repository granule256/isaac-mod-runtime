#pragma once

#include "netplay_account_store.hpp"
#include "online_lobby_contract.hpp"

namespace isaac::runtime::online {

[[nodiscard]] inline std::array<char, 40> NicknameFileName(
    unsigned slot, std::uint64_t account) noexcept {
    std::array<char, 40> path{};
    std::snprintf(path.data(), path.size(), "netplay_nick_%u_%016llx.bin",
                  slot, static_cast<unsigned long long>(account));
    return path;
}

[[nodiscard]] inline Status SaveNickname(
    ISaveFilePort* files, unsigned slot, std::uint64_t account,
    std::string_view name) noexcept {
    if (!files || !netplay_account::ValidSlot(slot) || !account ||
        (!name.empty() && !ValidDisplayName(name))) return Status{StatusCode::InvalidArgument};
    const auto path = NicknameFileName(slot, account);
    if (name.empty()) return files->Remove(path.data());
    std::array<std::uint8_t, 53> bytes{};
    std::memcpy(bytes.data(), "INICK001", 8);
    netplay_account::detail::WriteLe64(bytes.data() + 8, account);
    bytes[16] = static_cast<std::uint8_t>(name.size());
    name.copy(reinterpret_cast<char*>(bytes.data() + 17), name.size());
    netplay_account::detail::WriteLe32(bytes.data() + 49,
        netplay_account::detail::Crc32(bytes.data(), 49));
    return files->Write(path.data(), {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

[[nodiscard]] inline bool LoadNickname(
    ISaveFilePort* files, unsigned slot, std::uint64_t account,
    std::array<char, 33>* name) noexcept {
    if (!name) return false;
    *name = {};
    if (!files || !netplay_account::ValidSlot(slot) || !account) return false;
    std::array<std::uint8_t, 53> bytes{};
    std::size_t size{};
    const auto path = NicknameFileName(slot, account);
    if (!files->Read(path.data(), reinterpret_cast<char*>(bytes.data()), bytes.size(), &size).ok() ||
        size != bytes.size() || std::memcmp(bytes.data(), "INICK001", 8) ||
        netplay_account::detail::ReadLe64(bytes.data() + 8) != account ||
        netplay_account::detail::ReadLe32(bytes.data() + 49) !=
            netplay_account::detail::Crc32(bytes.data(), 49) ||
        bytes[16] > kMaximumDisplayNameBytes) return false;
    const std::string_view value{reinterpret_cast<const char*>(bytes.data() + 17), bytes[16]};
    if (!ValidDisplayName(value)) return false;
    value.copy(name->data(), value.size());
    return true;
}

} // namespace isaac::runtime::online
