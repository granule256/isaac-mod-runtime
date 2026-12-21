#pragma once

#include <cstdint>
#include <atomic>
#include "interfaces/lua/engine_color_mod_value.hpp"

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {
int RepentogonEntitySetInvincible(lua_State* state);
int RepentogonEntityGetBossStatusEffectCooldown(lua_State* state);
int RepentogonEntitySetBossStatusEffectCooldown(lua_State* state);

enum class EntityStatusField : std::uint8_t {
    DamageCountdown,
    FreezeCountdown,
    PoisonCountdown,
    SlowingCountdown,
    CharmedCountdown,
    ConfusionCountdown,
    MidasFreezeCountdown,
    FearCountdown,
    BurnCountdown,
    ShrinkCountdown,
    PoisonDamageTimer,
    BurnDamageTimer,
    BleedingCountdown,
    MagnetizedCountdown,
    BaitedCountdown,
    KnockbackCountdown,
    WeaknessCountdown,
    IceCountdown,
    BrimstoneMarkCountdown,
    KnockbackDirection,
    PoisonDamage,
    BurnDamage,
};
template <EntityStatusField Field> int RepentogonEntityGetStatusField(lua_State* state);
template <EntityStatusField Field> int RepentogonEntitySetStatusField(lua_State* state);
int RepentogonEntityGetType(lua_State* state);

struct RepentogonEntityVector {
    float x{},y{};
};

namespace status_effect {
// Values are owned for the duration of one native apply call. Source remains the
// original EntityRef; callbacks cannot replace it by returning a table.
struct Parameters {
    std::int32_t status{}, duration{};
    std::uintptr_t entity{}, source{};
    float amount{};
    RepentogonEntityVector direction{};
    EngineColorMod color{};
    bool flag{}; // ImpactDamage for Knockback, IgnoreBossStatusCooldown otherwise.
};

constexpr bool HasReturnTable(std::int32_t status) noexcept {
    return status == 3 || (status >= 4 && status <= 7) || status == 9 ||
           (status >= 11 && status <= 14);
}

template<class Arguments>
void AppendArguments(Arguments& arguments, const Parameters& value) noexcept {
    arguments.AddInteger(value.status);
    arguments.AddEntity(value.entity);
    arguments.AddReference(value.source);
    arguments.AddInteger(value.duration);
    if (value.status == 9) arguments.AddVector(value.direction.x, value.direction.y);
    else if (value.status == 3 || value.status == 12 || value.status == 14)
        arguments.AddFloat(value.amount);
    if (value.status == 14)
        arguments.AddColor(reinterpret_cast<std::uintptr_t>(&value.color));
    arguments.AddBoolean(value.flag);
}

// Called on the final result of the pinned additive Lua callback dispatcher.
// False is cancellation. Invalid results leave the native inputs unchanged.
bool DecodeReturn(lua_State* state, int index, Parameters& value) noexcept;
// Protected per-listener merge used by the shared Lua callback iterator.
// (Status, Result, Duration, Extra1, Extra2, Extra3, Combined) -> five values.
int CombineReturn(lua_State* state);

// Existing API entry guards must recognize the exact owned entry relay after
// native callback installation, while rejecting unknown patches.
using NativeEntryVerifier = bool(*)(std::uintptr_t base, std::uintptr_t offset,
                                  const std::uint8_t* guard, std::size_t size) noexcept;
inline std::atomic<NativeEntryVerifier> g_NativeEntryVerifier{};
inline void SetNativeEntryVerifier(NativeEntryVerifier verifier) noexcept {
    g_NativeEntryVerifier.store(verifier, std::memory_order_release);
}
inline bool VerifiedNativeEntry(std::uintptr_t base, std::uintptr_t offset,
                         const std::uint8_t* guard, std::size_t size) noexcept {
    const auto verify = g_NativeEntryVerifier.load(std::memory_order_acquire);
    return verify && verify(base, offset, guard, size);
}
} // namespace status_effect

int RepentogonEntityGiveMinecart(lua_State* state);
int RepentogonEntityGetMinecart(lua_State* state);
int RepentogonEntityToSlot(lua_State* state);
int RepentogonEntitySlotGetPrizeCollectible(lua_State* state);
int RepentogonEntitySlotGetState(lua_State* state);
int RepentogonEntitySlotSetState(lua_State* state);
int RepentogonEntitySlotGetDonationValue(lua_State* state);
int RepentogonEntitySlotSetDonationValue(lua_State* state);
int RepentogonEntityPickupGetCollectibleCycle(lua_State* state);
int RepentogonEntityPickupGetPickupGhost(lua_State* state);
int RepentogonEntityPickupRemoveCollectibleCycle(lua_State* state);
int RepentogonEntityPickupGetFlipCollectible(lua_State* state);
int RepentogonEntityPickupInitFlipState(lua_State* state);
int RepentogonEntityPickupGetDropDelay(lua_State* state);
int RepentogonEntityPickupSetDropDelay(lua_State* state);
int RepentogonEntityPickupGetVarData(lua_State* state);
int RepentogonEntityPickupSetVarData(lua_State* state);
int RepentogonEntityPickupAddCollectibleCycle(lua_State* state);
int RepentogonEntityPickupGetCanRerollOverride(lua_State* state);
int RepentogonEntityPickupSetCanRerollOverride(lua_State* state);
int RepentogonEntityPickupClearCanRerollOverride(lua_State* state);

#if !defined(__SWITCH__)
struct RepentogonEntityNativeTestBindings {
    void* (*giveMinecart)(void*,const RepentogonEntityVector&,const RepentogonEntityVector&){};
};
void SetRepentogonEntityNativeTestBindings(RepentogonEntityNativeTestBindings) noexcept;
#endif
}
