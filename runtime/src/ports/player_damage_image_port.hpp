#pragma once
#include <cstddef>
#include <cstdint>
namespace isaac::runtime {
struct PlayerDamageImageOverlay {std::uintptr_t source{};std::uint32_t original{};};
using PlayerDamageImageVerifier=bool(*)(const std::uint8_t*,std::size_t,PlayerDamageImageOverlay*) noexcept;
inline PlayerDamageImageVerifier& PlayerDamageImageVerifierSlot() noexcept {
    static PlayerDamageImageVerifier verifier{};return verifier;
}
inline void SetPlayerDamageImageVerifier(PlayerDamageImageVerifier verifier) noexcept {
    PlayerDamageImageVerifierSlot()=verifier;
}
}
