"""Focused host checks for the isolated REPENTOGON player API batch."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


SOURCE = Path(__file__).resolve().parents[1] / "source"
BATCH_CPP = SOURCE.parent / "src/interfaces/lua/repentogon_batch_player.cpp"
NATIVE_CPP = SOURCE.parent / "src/interfaces/lua/api100_native.cpp"


DRIVER = r'''
#include "interfaces/lua/repentogon_batch_player.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/rng_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Batch = isaac::runtime::RepentogonPlayerBatchNative;
constexpr std::size_t kMethodCount =
    static_cast<std::size_t>(Batch::Count);

std::vector<unsigned char> g_module;
std::uintptr_t g_moduleBase{};
std::uintptr_t g_gameAddress{};
std::uintptr_t g_gameSlot{};
std::uintptr_t g_player{};
std::uintptr_t g_otherPlayer{};
std::uintptr_t g_pickup{};
std::uintptr_t g_newPickup{};
std::uintptr_t g_familiar{};
std::array<unsigned int, kMethodCount> g_calls{};
std::array<std::int32_t, kMethodCount> g_lastInteger{};
std::array<std::int32_t, kMethodCount> g_lastInteger2{};
std::array<std::int32_t, kMethodCount> g_lastInteger3{};
std::array<bool, kMethodCount> g_lastBoolean{};
std::array<bool, kMethodCount> g_lastBoolean2{};
std::array<void*, kMethodCount> g_lastPointer{};
std::array<float, kMethodCount> g_lastFloat{};
std::string g_lastString;
LuaRuntime::VectorHandle g_lastVector{};
std::array<std::uint32_t, 4> g_shuffleSeeds{};
std::size_t g_shuffleCalls{};
unsigned g_randomSeedCalls{};

struct PlayerHudHandle {
    std::uintptr_t hud;
    std::size_t index;
};

struct Heart {
    std::uint8_t visible;
    std::uint8_t eternal;
    std::uint8_t golden;
    std::uint8_t fading;
    std::uint8_t flash;
    std::array<unsigned char, 3> unused;
    std::uintptr_t animation;
    std::uintptr_t overlayAnimation;
};

static_assert(sizeof(PlayerHudHandle) == 16);
static_assert(sizeof(Heart) == 0x18);

void Count(Batch method, std::int32_t argument = 0) {
    ++g_calls[static_cast<std::size_t>(method)];
    g_lastInteger[static_cast<std::size_t>(method)] = argument;
}

void ExpectPlayer(void* player) {
    assert(reinterpret_cast<std::uintptr_t>(player) == g_player);
}

void ExpectOtherPlayer(void* player) {
    assert(reinterpret_cast<std::uintptr_t>(player) == g_otherPlayer);
}

void ExpectPickup(void* pickup) {
    assert(reinterpret_cast<std::uintptr_t>(pickup) == g_pickup);
}

std::int32_t GlitchBabySubType(void* player) {
    ExpectPlayer(player);
    Count(Batch::GetGlitchBabySubType);
    return 11;
}

std::int32_t GreedsGulletHearts(void* player) {
    ExpectPlayer(player);
    Count(Batch::GetGreedsGulletHearts);
    return 12;
}

bool HasInstantDeathCurse(void* player) {
    ExpectPlayer(player);
    Count(Batch::HasInstantDeathCurse);
    return true;
}

bool HasPoisonImmunity(void* player) {
    ExpectPlayer(player);
    Count(Batch::HasPoisonImmunity);
    return false;
}

bool IsHologram(void* player) {
    ExpectPlayer(player);
    Count(Batch::IsHologram);
    return true;
}

bool CanCrushRocks(void* player) {
    ExpectPlayer(player);
    Count(Batch::CanCrushRocks);
    return true;
}

bool CanAddCollectibleToInventory(void* player, std::int32_t item) {
    ExpectPlayer(player);
    Count(Batch::CanAddCollectibleToInventory, item);
    return item == 501;
}

bool CanOverrideActiveItem(void* player, std::int32_t slot) {
    ExpectPlayer(player);
    Count(Batch::CanOverrideActiveItem, slot);
    return slot == 3;
}

bool HasGoldenTrinket(void* player, std::int32_t trinket) {
    ExpectPlayer(player);
    Count(Batch::HasGoldenTrinket, trinket);
    return trinket == 502;
}

bool VoidHasCollectible(void* player, std::int32_t item) {
    ExpectPlayer(player);
    Count(Batch::VoidHasCollectible, item);
    return false;
}

void AddLeprosy(void* player) {
    ExpectPlayer(player);
    Count(Batch::AddLeprosy);
}

void TryRemoveSmeltedTrinket(void* player, std::int32_t trinket) {
    ExpectPlayer(player);
    Count(Batch::TryRemoveSmeltedTrinket, trinket);
}

std::int32_t GetTotalActiveCharge(void* player, std::int32_t slot) {
    ExpectPlayer(player);
    Count(Batch::GetTotalActiveCharge, slot);
    return 42 + slot;
}

bool IsHeadless(void* player) {
    ExpectPlayer(player);
    Count(Batch::IsHeadless);
    return true;
}

LuaRuntime::VectorHandle GetEnterPosition(void* player) {
    ExpectPlayer(player);
    Count(Batch::GetEnterPosition);
    return {1.25F, -2.5F};
}

std::uintptr_t GetFocusEntity(void* player) {
    ExpectPlayer(player);
    Count(Batch::GetFocusEntity);
    return g_player;
}

void AddUrnSouls(void* player, std::int32_t count) {
    ExpectPlayer(player);
    Count(Batch::AddUrnSouls, count);
    assert(count == 0 || count == 5);
}

bool CanUsePill(void* player, std::int32_t effect) {
    ExpectPlayer(player);
    Count(Batch::CanUsePill, effect);
    return effect == 11;
}

void IncrementPlayerFormCounter(void* player, std::int32_t form,
                                std::int32_t amount) {
    ExpectPlayer(player);
    Count(Batch::IncrementPlayerFormCounter, form);
    g_lastInteger2[static_cast<std::size_t>(
        Batch::IncrementPlayerFormCounter)] = amount;
    assert(form == 3);
    assert(amount == -2);
}

bool IsPacifist(void* player) {
    ExpectPlayer(player);
    Count(Batch::IsPacifist);
    return true;
}

void MorphToCoopGhost(void* player) {
    ExpectPlayer(player);
    Count(Batch::MorphToCoopGhost);
}

bool PlayItemNullAnimation(void* player, const char* animation) {
    ExpectPlayer(player);
    Count(Batch::PlayItemNullAnimation);
    g_lastString = animation;
    return std::strcmp(animation, "HoldItem") == 0;
}

void RemoveCollectibleByHistoryIndex(void* player, std::int32_t index,
                                     bool removeFromForm) {
    ExpectPlayer(player);
    Count(Batch::RemoveCollectibleByHistoryIndex, index);
    g_lastBoolean[static_cast<std::size_t>(
        Batch::RemoveCollectibleByHistoryIndex)] = removeFromForm;
    assert(index == 8);
    assert(removeFromForm);
}

void RemovePocketItem(void* player, std::uint32_t slot) {
    ExpectPlayer(player);
    Count(Batch::RemovePocketItem, static_cast<std::int32_t>(slot));
    assert(slot == 2);
}

void SetActiveVarData(void* player, std::int32_t varData,
                      std::int32_t slot) {
    ExpectPlayer(player);
    Count(Batch::SetActiveVarData, varData);
    g_lastInteger2[static_cast<std::size_t>(Batch::SetActiveVarData)] = slot;
    assert(varData == 300);
    assert(slot == 3);
}

void SetControllerIndex(void* player, std::uint32_t index,
                        bool includePlayerOwned) {
    ExpectPlayer(player);
    Count(Batch::SetControllerIndex, static_cast<std::int32_t>(index));
    g_lastBoolean[static_cast<std::size_t>(Batch::SetControllerIndex)] =
        includePlayerOwned;
    assert((index == 2 && !includePlayerOwned) ||
           (index == 3 && includePlayerOwned));
}

void SetItemState(void* player, std::int32_t item) {
    ExpectPlayer(player);
    Count(Batch::SetItemState, item);
    assert(item == 502);
}

std::int32_t SpawnSaturnusTears(void* player) {
    ExpectPlayer(player);
    Count(Batch::SpawnSaturnusTears);
    return 7;
}

void TryDecreaseGlowingHourglassUses(void* player, std::int32_t uses,
                                     bool force) {
    ExpectPlayer(player);
    Count(Batch::TryDecreaseGlowingHourglassUses, uses);
    g_lastBoolean[static_cast<std::size_t>(
        Batch::TryDecreaseGlowingHourglassUses)] = force;
    assert(uses == 2);
    assert(force);
}

bool TryFakeDeath(void* player) {
    ExpectPlayer(player);
    Count(Batch::TryFakeDeath);
    return true;
}

bool TryForgottenThrow(void* player,
                       const LuaRuntime::VectorHandle& direction) {
    ExpectPlayer(player);
    Count(Batch::TryForgottenThrow);
    g_lastVector = direction;
    return direction.x == 1.5F && direction.y == -2.5F;
}

bool TryPreventDeath(void* player) {
    ExpectPlayer(player);
    Count(Batch::TryPreventDeath);
    return false;
}

std::uintptr_t AddBoneOrbital(void* player,
                              const LuaRuntime::VectorHandle& position) {
    ExpectPlayer(player);
    Count(Batch::AddBoneOrbital);
    g_lastVector = position;
    return g_familiar;
}

std::uintptr_t DropCollectible(void* player, std::int32_t item,
                               void* pickup, bool removeFromForm) {
    ExpectPlayer(player);
    Count(Batch::DropCollectible, item);
    g_lastPointer[static_cast<std::size_t>(Batch::DropCollectible)] = pickup;
    g_lastBoolean[static_cast<std::size_t>(Batch::DropCollectible)] =
        removeFromForm;
    assert(pickup == reinterpret_cast<void*>(g_pickup));
    assert(removeFromForm);
    return g_newPickup;
}

void DropCollectibleByHistoryIndex(void* player, std::int32_t index,
                                   void* pickup, bool removeFromForm) {
    ExpectPlayer(player);
    Count(Batch::DropCollectibleByHistoryIndex, index);
    g_lastPointer[static_cast<std::size_t>(
        Batch::DropCollectibleByHistoryIndex)] = pickup;
    assert(pickup == reinterpret_cast<void*>(g_pickup));
    assert(!removeFromForm);
}

std::uintptr_t InitTwin(void* player, std::int32_t playerType) {
    ExpectPlayer(player);
    Count(Batch::InitTwin, playerType);
    return g_otherPlayer;
}

void PlayDelayedSFX(void* player, std::uint32_t soundEffect,
                    float soundDelay, std::int32_t frameDelay,
                    std::int32_t volume) {
    ExpectPlayer(player);
    Count(Batch::PlayDelayedSFX,
          static_cast<std::int32_t>(soundEffect));
    g_lastFloat[static_cast<std::size_t>(Batch::PlayDelayedSFX)] =
        soundDelay;
    g_lastInteger2[static_cast<std::size_t>(Batch::PlayDelayedSFX)] =
        frameDelay;
    g_lastInteger3[static_cast<std::size_t>(Batch::PlayDelayedSFX)] =
        volume;
}

void RerollAllCollectibles(void* player, void* rng, bool includeActives) {
    ExpectPlayer(player);
    Count(Batch::RerollAllCollectibles);
    g_lastPointer[static_cast<std::size_t>(
        Batch::RerollAllCollectibles)] = rng;
    g_lastBoolean[static_cast<std::size_t>(
        Batch::RerollAllCollectibles)] = includeActives;
    assert(rng != nullptr);
}

void SetFootprintColor(void* player, const LuaRuntime::ColorHandle* color,
                       bool flag) {
    ExpectPlayer(player);
    Count(Batch::SetFootprintColor);
    g_lastPointer[static_cast<std::size_t>(
        Batch::SetFootprintColor)] = const_cast<LuaRuntime::ColorHandle*>(color);
    g_lastBoolean[static_cast<std::size_t>(
        Batch::SetFootprintColor)] = flag;
    assert(color != nullptr);
    assert(color->red == 0.25F);
    assert(color->green == 0.5F);
    assert(color->blue == 0.75F);
    assert(flag);
}

void SyncConsumableCounts(void* player, void* other, std::uint32_t flags) {
    ExpectPlayer(player);
    ExpectOtherPlayer(other);
    Count(Batch::SyncConsumableCounts, static_cast<std::int32_t>(flags));
    g_lastPointer[static_cast<std::size_t>(
        Batch::SyncConsumableCounts)] = other;
}

void Teleport(void* player, const LuaRuntime::VectorHandle& position,
              bool doEffects, bool teleportTwinPlayers) {
    ExpectPlayer(player);
    Count(Batch::Teleport);
    g_lastVector = position;
    g_lastBoolean[static_cast<std::size_t>(Batch::Teleport)] = doEffects;
    g_lastBoolean2[static_cast<std::size_t>(Batch::Teleport)] =
        teleportTwinPlayers;
}

bool TryAddToBagOfCrafting(void* player, void* pickup) {
    ExpectPlayer(player);
    ExpectPickup(pickup);
    Count(Batch::TryAddToBagOfCrafting);
    return true;
}

void ShuffleCostumes(void* player, std::uint32_t seed) {
    ExpectPlayer(player);
    assert(g_shuffleCalls < g_shuffleSeeds.size());
    g_shuffleSeeds[g_shuffleCalls++] = seed;
}

struct ExpectedNative {
    std::uintptr_t offset;
    std::array<std::uint8_t, 16> guard;
};

constexpr ExpectedNative kExpectedNewNatives[] = {
    {0x2FF0FC, {0x08, 0xA0, 0x64, 0xB9, 0x08, 0x01, 0x01, 0x0B,
                0x21, 0x00, 0x80, 0x52, 0x1F, 0x51, 0x00, 0x71}},
    {0x2FBDF4, {0xFD, 0x7B, 0xBE, 0xA9, 0xF3, 0x0B, 0x00, 0xF9,
                0xFD, 0x03, 0x00, 0x91, 0xF3, 0x03, 0x00, 0xAA}},
    {0x29813C, {0xFF, 0x83, 0x01, 0xD1, 0xFD, 0x7B, 0x02, 0xA9,
                0xFD, 0x83, 0x00, 0x91, 0xF8, 0x5F, 0x03, 0xA9}},
    {0x27CBA0, {0x88, 0x41, 0x00, 0x90, 0x08, 0x4D, 0x43, 0xF9,
                0x08, 0x01, 0x40, 0xF9, 0x09, 0xAA, 0x82, 0x52}},
    {0x2E788C, {0xFD, 0x7B, 0xBB, 0xA9, 0xF9, 0x0B, 0x00, 0xF9,
                0xFD, 0x03, 0x00, 0x91, 0xF8, 0x5F, 0x02, 0xA9}},
    {0x2B94B8, {0xFF, 0x83, 0x06, 0xD1, 0xFD, 0x7B, 0x16, 0xA9,
                0xFD, 0x83, 0x05, 0x91, 0xFC, 0xBB, 0x00, 0xF9}},
    {0x2DC95C, {0xFD, 0x7B, 0xBB, 0xA9, 0xF9, 0x0B, 0x00, 0xF9,
                0xFD, 0x03, 0x00, 0x91, 0xF8, 0x5F, 0x02, 0xA9}},
    {0x2B0A60, {0x3F, 0x04, 0x00, 0x31, 0x40, 0x01, 0x00, 0x54,
                0x08, 0x4C, 0x21, 0x8B, 0x08, 0x11, 0x5C, 0xB9}},
    {0x2DCF5C, {0x88, 0x03, 0x80, 0x52, 0x48, 0x00, 0x28, 0x9B,
                0x01, 0x7D, 0x19, 0xB9, 0xC0, 0x03, 0x5F, 0xD6}},
    {0x29B6FC, {0xFD, 0x7B, 0xBC, 0xA9, 0xF7, 0x0B, 0x00, 0xF9,
                0xFD, 0x03, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9}},
    {0x2985C0, {0xFD, 0x7B, 0xBE, 0xA9, 0xF4, 0x4F, 0x01, 0xA9,
                0xFD, 0x03, 0x00, 0x91, 0xF3, 0x03, 0x01, 0x2A}},
    {0x29A314, {0xFF, 0x03, 0x03, 0xD1, 0xEE, 0x13, 0x00, 0xFD,
                0xED, 0x33, 0x03, 0x6D, 0xEB, 0x2B, 0x04, 0x6D}},
    {0x2F9D68, {0xFD, 0x7B, 0xBD, 0xA9, 0xF6, 0x57, 0x01, 0xA9,
                0xFD, 0x03, 0x00, 0x91, 0xF4, 0x4F, 0x02, 0xA9}},
    {0x2A9808, {0xFF, 0x43, 0x06, 0xD1, 0xFD, 0x7B, 0x16, 0xA9,
                0xFD, 0x83, 0x05, 0x91, 0xFC, 0x57, 0x17, 0xA9}},
    {0x2B8004, {0xFF, 0x83, 0x06, 0xD1, 0xFD, 0x7B, 0x16, 0xA9,
                0xFD, 0x83, 0x05, 0x91, 0xFC, 0xBB, 0x00, 0xF9}},
    {0x299518, {0xFD, 0x7B, 0xBE, 0xA9, 0xF4, 0x4F, 0x01, 0xA9,
                0xFD, 0x03, 0x00, 0x91, 0x08, 0xBC, 0x56, 0xB9}},
};

constexpr ExpectedNative kExpectedSecondTrancheNatives[] = {
    {0x28D4A4, {0xFF, 0x03, 0x01, 0xD1, 0xFD, 0x7B, 0x01, 0xA9,
                0xFD, 0x43, 0x00, 0x91, 0xF5, 0x13, 0x00, 0xF9}},
    {0x2AD408, {0xFF, 0x43, 0x01, 0xD1, 0xFD, 0x7B, 0x01, 0xA9,
                0xFD, 0x43, 0x00, 0x91, 0xF8, 0x5F, 0x02, 0xA9}},
    {0x2DCC04, {0xFD, 0x7B, 0xBC, 0xA9, 0xF8, 0x5F, 0x01, 0xA9,
                0xFD, 0x03, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9}},
    {0x2FADA0, {0xFF, 0x43, 0x01, 0xD1, 0xE8, 0x0B, 0x00, 0xFD,
                0xF7, 0x17, 0x00, 0xF9, 0xFD, 0xFB, 0x01, 0xA9}},
    {0x292860, {0xE9, 0x23, 0xBC, 0x6D, 0xFD, 0x7B, 0x01, 0xA9,
                0xFD, 0x43, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9}},
    {0x31C148, {0xFF, 0xC3, 0x03, 0xD1, 0xE9, 0x23, 0x08, 0x6D,
                0xFD, 0x7B, 0x09, 0xA9, 0xFD, 0x43, 0x02, 0x91}},
    {0x2F9B78, {0xFD, 0x7B, 0xBD, 0xA9, 0xF6, 0x57, 0x01, 0xA9,
                0xFD, 0x03, 0x00, 0x91, 0xF4, 0x4F, 0x02, 0xA9}},
    {0x2806C0, {0xFD, 0x7B, 0xBD, 0xA9, 0xF6, 0x57, 0x01, 0xA9,
                0xFD, 0x03, 0x00, 0x91, 0xF4, 0x4F, 0x02, 0xA9}},
    {0x2DF45C, {0xE8, 0x0F, 0x1A, 0xFC, 0xFD, 0xFB, 0x00, 0xA9,
                0xFD, 0x23, 0x00, 0x91, 0xFC, 0x0F, 0x00, 0xF9}},
    {0x2FF160, {0xFF, 0x43, 0x02, 0xD1, 0xFD, 0x7B, 0x04, 0xA9,
                0xFD, 0x03, 0x01, 0x91, 0xF9, 0x2B, 0x00, 0xF9}},
};

void CheckPinnedNativeEntries() {
    static_assert(sizeof(kExpectedNewNatives) /
                      sizeof(kExpectedNewNatives[0]) ==
                  16);
    const auto& entries =
        isaac::runtime::kRepentogonPlayerBatchNativeEntries;
    assert(entries.size() == 43);
    for (std::size_t index = 0;
         index < sizeof(kExpectedNewNatives) /
                     sizeof(kExpectedNewNatives[0]);
         ++index) {
        const auto& actual = entries[16 + index];
        const auto& expected = kExpectedNewNatives[index];
        assert(actual.offset == expected.offset);
        assert(actual.guard == expected.guard);
    }
    static_assert(sizeof(kExpectedSecondTrancheNatives) /
                      sizeof(kExpectedSecondTrancheNatives[0]) ==
                  10);
    for (std::size_t index = 0;
         index < sizeof(kExpectedSecondTrancheNatives) /
                     sizeof(kExpectedSecondTrancheNatives[0]);
         ++index) {
        const auto& actual = entries[32 + index];
        const auto& expected = kExpectedSecondTrancheNatives[index];
        assert(actual.offset == expected.offset);
        assert(actual.guard == expected.guard);
    }
    const ExpectedNative shuffle{
        0x291E60,
        {0xFF, 0x83, 0x02, 0xD1, 0xFD, 0x7B, 0x04, 0xA9,
         0xFD, 0x03, 0x01, 0x91, 0xFC, 0x6F, 0x05, 0xA9},
    };
    assert(entries[42].offset == shuffle.offset);
    assert(entries[42].guard == shuffle.guard);
}

void FillModuleGuards() {
    std::size_t moduleSize = 0;
    for (const auto& entry :
         isaac::runtime::kRepentogonPlayerBatchNativeEntries) {
        moduleSize = std::max(
            moduleSize, entry.offset + entry.guard.size());
    }
    g_module.assign(moduleSize, 0);
    g_moduleBase = reinterpret_cast<std::uintptr_t>(g_module.data());
    for (const auto& entry :
         isaac::runtime::kRepentogonPlayerBatchNativeEntries) {
        std::memcpy(g_module.data() + entry.offset, entry.guard.data(),
                    entry.guard.size());
    }
}

void FillNativeBindings() {
    isaac::runtime::RepentogonPlayerBatchNativeTestBindings bindings{};
    bindings.methods[static_cast<std::size_t>(Batch::GetGlitchBabySubType)] =
        isaac::runtime::engine_call::AddressOfFunction(&GlitchBabySubType);
    bindings.methods[static_cast<std::size_t>(Batch::GetGreedsGulletHearts)] =
        isaac::runtime::engine_call::AddressOfFunction(&GreedsGulletHearts);
    bindings.methods[static_cast<std::size_t>(Batch::HasInstantDeathCurse)] =
        isaac::runtime::engine_call::AddressOfFunction(&HasInstantDeathCurse);
    bindings.methods[static_cast<std::size_t>(Batch::HasPoisonImmunity)] =
        isaac::runtime::engine_call::AddressOfFunction(&HasPoisonImmunity);
    bindings.methods[static_cast<std::size_t>(Batch::IsHologram)] =
        isaac::runtime::engine_call::AddressOfFunction(&IsHologram);
    bindings.methods[static_cast<std::size_t>(Batch::CanCrushRocks)] =
        isaac::runtime::engine_call::AddressOfFunction(&CanCrushRocks);
    bindings.methods[static_cast<std::size_t>(
        Batch::CanAddCollectibleToInventory)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &CanAddCollectibleToInventory);
    bindings.methods[static_cast<std::size_t>(Batch::CanOverrideActiveItem)] =
        isaac::runtime::engine_call::AddressOfFunction(&CanOverrideActiveItem);
    bindings.methods[static_cast<std::size_t>(Batch::HasGoldenTrinket)] =
        isaac::runtime::engine_call::AddressOfFunction(&HasGoldenTrinket);
    bindings.methods[static_cast<std::size_t>(Batch::VoidHasCollectible)] =
        isaac::runtime::engine_call::AddressOfFunction(&VoidHasCollectible);
    bindings.methods[static_cast<std::size_t>(Batch::AddLeprosy)] =
        isaac::runtime::engine_call::AddressOfFunction(&AddLeprosy);
    bindings.methods[static_cast<std::size_t>(
        Batch::TryRemoveSmeltedTrinket)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &TryRemoveSmeltedTrinket);
    bindings.methods[static_cast<std::size_t>(Batch::GetTotalActiveCharge)] =
        isaac::runtime::engine_call::AddressOfFunction(&GetTotalActiveCharge);
    bindings.methods[static_cast<std::size_t>(Batch::IsHeadless)] =
        isaac::runtime::engine_call::AddressOfFunction(&IsHeadless);
    bindings.methods[static_cast<std::size_t>(Batch::GetEnterPosition)] =
        isaac::runtime::engine_call::AddressOfFunction(&GetEnterPosition);
    bindings.methods[static_cast<std::size_t>(Batch::GetFocusEntity)] =
        isaac::runtime::engine_call::AddressOfFunction(&GetFocusEntity);
    bindings.methods[static_cast<std::size_t>(Batch::AddUrnSouls)] =
        isaac::runtime::engine_call::AddressOfFunction(&AddUrnSouls);
    bindings.methods[static_cast<std::size_t>(Batch::CanUsePill)] =
        isaac::runtime::engine_call::AddressOfFunction(&CanUsePill);
    bindings.methods[static_cast<std::size_t>(
        Batch::IncrementPlayerFormCounter)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &IncrementPlayerFormCounter);
    bindings.methods[static_cast<std::size_t>(Batch::IsPacifist)] =
        isaac::runtime::engine_call::AddressOfFunction(&IsPacifist);
    bindings.methods[static_cast<std::size_t>(Batch::MorphToCoopGhost)] =
        isaac::runtime::engine_call::AddressOfFunction(&MorphToCoopGhost);
    bindings.methods[static_cast<std::size_t>(
        Batch::PlayItemNullAnimation)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &PlayItemNullAnimation);
    bindings.methods[static_cast<std::size_t>(
        Batch::RemoveCollectibleByHistoryIndex)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &RemoveCollectibleByHistoryIndex);
    bindings.methods[static_cast<std::size_t>(Batch::RemovePocketItem)] =
        isaac::runtime::engine_call::AddressOfFunction(&RemovePocketItem);
    bindings.methods[static_cast<std::size_t>(Batch::SetActiveVarData)] =
        isaac::runtime::engine_call::AddressOfFunction(&SetActiveVarData);
    bindings.methods[static_cast<std::size_t>(Batch::SetControllerIndex)] =
        isaac::runtime::engine_call::AddressOfFunction(&SetControllerIndex);
    bindings.methods[static_cast<std::size_t>(Batch::SetItemState)] =
        isaac::runtime::engine_call::AddressOfFunction(&SetItemState);
    bindings.methods[static_cast<std::size_t>(Batch::SpawnSaturnusTears)] =
        isaac::runtime::engine_call::AddressOfFunction(&SpawnSaturnusTears);
    bindings.methods[static_cast<std::size_t>(
        Batch::TryDecreaseGlowingHourglassUses)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &TryDecreaseGlowingHourglassUses);
    bindings.methods[static_cast<std::size_t>(Batch::TryFakeDeath)] =
        isaac::runtime::engine_call::AddressOfFunction(&TryFakeDeath);
    bindings.methods[static_cast<std::size_t>(Batch::TryForgottenThrow)] =
        isaac::runtime::engine_call::AddressOfFunction(&TryForgottenThrow);
    bindings.methods[static_cast<std::size_t>(Batch::TryPreventDeath)] =
        isaac::runtime::engine_call::AddressOfFunction(&TryPreventDeath);
    bindings.methods[static_cast<std::size_t>(Batch::AddBoneOrbital)] =
        isaac::runtime::engine_call::AddressOfFunction(&AddBoneOrbital);
    bindings.methods[static_cast<std::size_t>(Batch::DropCollectible)] =
        isaac::runtime::engine_call::AddressOfFunction(&DropCollectible);
    bindings.methods[static_cast<std::size_t>(
        Batch::DropCollectibleByHistoryIndex)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &DropCollectibleByHistoryIndex);
    bindings.methods[static_cast<std::size_t>(Batch::InitTwin)] =
        isaac::runtime::engine_call::AddressOfFunction(&InitTwin);
    bindings.methods[static_cast<std::size_t>(Batch::PlayDelayedSFX)] =
        isaac::runtime::engine_call::AddressOfFunction(&PlayDelayedSFX);
    bindings.methods[static_cast<std::size_t>(
        Batch::RerollAllCollectibles)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &RerollAllCollectibles);
    bindings.methods[static_cast<std::size_t>(Batch::SetFootprintColor)] =
        isaac::runtime::engine_call::AddressOfFunction(&SetFootprintColor);
    bindings.methods[static_cast<std::size_t>(Batch::SyncConsumableCounts)] =
        isaac::runtime::engine_call::AddressOfFunction(&SyncConsumableCounts);
    bindings.methods[static_cast<std::size_t>(Batch::Teleport)] =
        isaac::runtime::engine_call::AddressOfFunction(&Teleport);
    bindings.methods[static_cast<std::size_t>(
        Batch::TryAddToBagOfCrafting)] =
        isaac::runtime::engine_call::AddressOfFunction(
            &TryAddToBagOfCrafting);
    for (auto& method : bindings.methods) {
        if (method == 0) {
            method = isaac::runtime::engine_call::AddressOfFunction(
                &ShuffleCostumes);
        }
    }
    isaac::runtime::SetRepentogonPlayerBatchNativeTestBindings(bindings);
}

void NewOwner(lua_State* state, const char* name) {
    luaL_newmetatable(state, name);
    lua_pushvalue(state, -1);
    lua_setfield(state, -2, "__index");
    lua_pushstring(state, name);
    lua_setfield(state, -2, "__name");
    lua_pop(state, 1);
}

void AttachRows(lua_State* state) {
    const auto& batch = isaac::runtime::PlayerBatch();
    for (std::size_t index = 0; index < batch.apiCount; ++index) {
        const auto& row = batch.apis[index];
        const char* metatable =
            std::string_view(row.descriptor.owner) == "EntityPlayer"
                ? LuaRuntime::kEntityPlayerMetatable
                : "IsaacRuntime.PlayerHUD";
        luaL_getmetatable(state, metatable);
        assert(lua_istable(state, -1));
        lua_pushcfunction(state, row.handler);
        lua_setfield(state, -2, row.descriptor.name);
        lua_pop(state, 1);
    }
}

void PushHandle(lua_State* state, const char* metatable,
                const void* value, std::size_t size) {
    void* target = lua_newuserdata(state, size);
    std::memcpy(target, value, size);
    luaL_setmetatable(state, metatable);
}

void CheckBatchMetadata() {
    const auto& batch = isaac::runtime::PlayerBatch();
    assert(std::string_view(batch.name) == "player");
    assert(batch.apiCount == 52);
    assert(batch.enumCount == 0 && batch.enums == nullptr);
    assert(batch.callbackCount == 0 && batch.callbacks == nullptr);
    assert(batch.initialize != nullptr);
    assert(batch.reset == nullptr);
    assert(batch.ready == nullptr);

    struct Expected {
        std::uint32_t id;
        const char* owner;
        const char* name;
    };
    constexpr Expected expected[] = {
        {0x0E02F001U, "EntityPlayer", "GetGlitchBabySubType"},
        {0x0E02F002U, "EntityPlayer", "GetGreedsGulletHearts"},
        {0x0E02F003U, "EntityPlayer", "HasInstantDeathCurse"},
        {0x0E02F004U, "EntityPlayer", "HasPoisonImmunity"},
        {0x0E02F005U, "EntityPlayer", "IsHologram"},
        {0x0E02F006U, "EntityPlayer", "CanCrushRocks"},
        {0x0E02F007U, "EntityPlayer", "CanAddCollectibleToInventory"},
        {0x0E02F008U, "EntityPlayer", "CanOverrideActiveItem"},
        {0x0E02F009U, "EntityPlayer", "HasGoldenTrinket"},
        {0x0E02F00AU, "EntityPlayer", "VoidHasCollectible"},
        {0x0E02F00BU, "EntityPlayer", "AddLeprosy"},
        {0x0E02F00CU, "EntityPlayer", "TryRemoveSmeltedTrinket"},
        {0x0E02F00DU, "EntityPlayer", "GetTotalActiveCharge"},
        {0x0E02F00FU, "EntityPlayer", "IsHeadless"},
        {0x0E02F010U, "EntityPlayer", "GetEnterPosition"},
        {0x0E02F011U, "EntityPlayer", "GetFocusEntity"},
        {0x0E02F020U, "EntityPlayer", "AddUrnSouls"},
        {0x0E02F021U, "EntityPlayer", "CanUsePill"},
        {0x0E02F022U, "EntityPlayer", "IncrementPlayerFormCounter"},
        {0x0E02F023U, "EntityPlayer", "IsPacifist"},
        {0x0E02F024U, "EntityPlayer", "MorphToCoopGhost"},
        {0x0E02F025U, "EntityPlayer", "PlayItemNullAnimation"},
        {0x0E02F026U, "EntityPlayer", "RemoveCollectibleByHistoryIndex"},
        {0x0E02F027U, "EntityPlayer", "RemovePocketItem"},
        {0x0E02F028U, "EntityPlayer", "SetActiveVarData"},
        {0x0E02F029U, "EntityPlayer", "SetControllerIndex"},
        {0x0E02F02AU, "EntityPlayer", "SetItemState"},
        {0x0E02F02BU, "EntityPlayer", "SpawnSaturnusTears"},
        {0x0E02F02CU, "EntityPlayer", "TryDecreaseGlowingHourglassUses"},
        {0x0E02F02DU, "EntityPlayer", "TryFakeDeath"},
        {0x0E02F02EU, "EntityPlayer", "TryForgottenThrow"},
        {0x0E02F02FU, "EntityPlayer", "TryPreventDeath"},
        {0x0E02F040U, "EntityPlayer", "AddBoneOrbital"},
        {0x0E02F041U, "EntityPlayer", "DropCollectible"},
        {0x0E02F042U, "EntityPlayer", "DropCollectibleByHistoryIndex"},
        {0x0E02F043U, "EntityPlayer", "InitTwin"},
        {0x0E02F044U, "EntityPlayer", "PlayDelayedSFX"},
        {0x0E02F045U, "EntityPlayer", "RerollAllCollectibles"},
        {0x0E02F046U, "EntityPlayer", "SetFootprintColor"},
        {0x0E02F047U, "EntityPlayer", "SyncConsumableCounts"},
        {0x0E02F048U, "EntityPlayer", "Teleport"},
        {0x0E02F049U, "EntityPlayer", "TryAddToBagOfCrafting"},
        {0x0E02F04AU, "EntityPlayer", "ShuffleCostumes"},
        {0x1102F001U, "PlayerHUD", "GetPlayer"},
        {0x1102F002U, "PlayerHUD", "GetHUD"},
        {0x1102F003U, "PlayerHUD", "GetHeartByIndex"},
        {0x1102F004U, "PlayerHUD", "GetFlashRedHearts"},
        {0x1102F005U, "PlayerHUD", "SetFlashRedHearts"},
        {0x1102F006U, "PlayerHUD", "GetFlashSoulHearts"},
        {0x1102F007U, "PlayerHUD", "SetFlashSoulHearts"},
        {0x1102F008U, "PlayerHUD", "GetFlashGoldHearts"},
        {0x1102F009U, "PlayerHUD", "SetFlashGoldHearts"},
    };
    assert(std::size(expected) == batch.apiCount);
    for (std::size_t index = 0; index < batch.apiCount; ++index) {
        const auto& row = batch.apis[index];
        assert(row.descriptor.id == expected[index].id);
        assert(row.descriptor.domain ==
               (index < 43
                    ? isaac::runtime::ApiDomain::Isaac
                    : isaac::runtime::ApiDomain::Hud));
        assert(std::string_view(row.descriptor.owner) ==
               expected[index].owner);
        assert(std::string_view(row.descriptor.name) == expected[index].name);
        assert(row.handler != nullptr);
        assert(row.field == nullptr && row.method == nullptr);
        assert(!row.replaceExisting);
        for (std::size_t other = 0; other < index; ++other) {
            assert(row.descriptor.id != batch.apis[other].descriptor.id);
            assert(!(std::string_view(row.descriptor.owner) ==
                         batch.apis[other].descriptor.owner &&
                     std::string_view(row.descriptor.name) ==
                         batch.apis[other].descriptor.name));
        }
    }
}
}  // namespace

bool LuaRuntime::IsOnGameThread() noexcept { return true; }

bool isaac::runtime::TryEngineRandomU32(std::uint32_t* value) noexcept {
    assert(value != nullptr);
    ++g_randomSeedCalls;
    *value = 0;
    return true;
}

std::uintptr_t LuaRuntime::GameOwnerSlot() noexcept {
    return reinterpret_cast<std::uintptr_t>(&g_gameSlot);
}

std::uintptr_t LuaRuntime::EngineModuleBase() noexcept {
    return g_moduleBase;
}

int LuaRuntime::ReportAndRecordLuaError(lua_State* state, const char* format,
                                        ...) {
    std::va_list arguments;
    va_start(arguments, format);
    lua_pushvfstring(state, format, arguments);
    va_end(arguments);
    return lua_error(state);
}

std::uintptr_t isaac::runtime::ResolveEngineReceiver(
    lua_State*, isaac::runtime::FieldReceipt receipt, int index) {
    if (receipt == isaac::runtime::FieldReceipt::EntityPlayer) {
        return index == 2 ? g_otherPlayer : g_player;
    }
    assert(receipt == isaac::runtime::FieldReceipt::Entity);
    return g_pickup;
}

void isaac::runtime::PushEntityCallbackArgument(
    lua_State* state, std::uintptr_t entity) noexcept {
    if (!entity) {
        lua_pushnil(state);
        return;
    }
    auto* value =
        static_cast<std::uintptr_t*>(lua_newuserdata(state, sizeof(entity)));
    *value = entity;
    luaL_setmetatable(state, LuaRuntime::kEntityPlayerMetatable);
}

void isaac::runtime::PushEntityCallbackArgument(
    lua_State* state, std::uintptr_t entity,
    const char* resolvedView) noexcept {
    if (!entity) {
        lua_pushnil(state);
        return;
    }
    auto* value =
        static_cast<std::uintptr_t*>(lua_newuserdata(state, sizeof(entity)));
    *value = entity;
    luaL_setmetatable(state, resolvedView ? resolvedView :
                                             LuaRuntime::kEntityPlayerMetatable);
}

void* isaac::runtime::TryResolveRngObject(LuaRuntime::RngHandle* handle,
                                           bool) noexcept {
    if (!handle) return nullptr;
    return handle->storage.data();
}

LuaRuntime::VectorHandle* isaac::runtime::RequireVectorArgument(
    lua_State* state, int index) {
    return static_cast<LuaRuntime::VectorHandle*>(
        luaL_checkudata(state, index, "IsaacRuntime.Vector"));
}

void isaac::runtime::PushLuaVector(lua_State* state, float x, float y) {
    lua_createtable(state, 0, 2);
    lua_pushnumber(state, x);
    lua_setfield(state, -2, "X");
    lua_pushnumber(state, y);
    lua_setfield(state, -2, "Y");
}

std::size_t isaac::runtime::AttachOwnerMethods(
    lua_State*, const char*, const isaac::runtime::LuaHandlerBinding*,
    std::size_t, const isaac::runtime::FieldApiRow*, std::size_t,
    const isaac::runtime::EngineMethodRow*, std::size_t) noexcept {
    return 0;
}

int main() {
    FillModuleGuards();
    FillNativeBindings();
    CheckPinnedNativeEntries();

    CheckBatchMetadata();
    const auto& batch = isaac::runtime::PlayerBatch();
    assert(batch.apiCount == 52);

    auto* state = luaL_newstate();
    assert(state);
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    NewOwner(state, LuaRuntime::kEntityPlayerMetatable);
    NewOwner(state, LuaRuntime::kHudMetatable);
    NewOwner(state, "IsaacRuntime.PlayerHUD");
    NewOwner(state, "IsaacRuntime.PlayerHUDHeart");
    NewOwner(state, LuaRuntime::kEntityPickupMetatable);
    NewOwner(state, LuaRuntime::kEntityFamiliarMetatable);
    NewOwner(state, LuaRuntime::kColorMetatable);
    NewOwner(state, LuaRuntime::kRngMetatable);
    NewOwner(state, "IsaacRuntime.Vector");
    AttachRows(state);

    std::vector<unsigned char> game(kGameHudObjectOffset + 8 * 0x908);
    g_gameAddress = reinterpret_cast<std::uintptr_t>(game.data());
    std::memcpy(game.data(), &g_gameAddress, sizeof(g_gameAddress));
    g_gameSlot = g_gameAddress;
    g_player = reinterpret_cast<std::uintptr_t>(game.data() + 0x1000);
    std::array<std::uintptr_t, 4> objectStorage{};
    g_otherPlayer =
        reinterpret_cast<std::uintptr_t>(&objectStorage[0]);
    g_pickup = reinterpret_cast<std::uintptr_t>(&objectStorage[1]);
    g_newPickup = reinterpret_cast<std::uintptr_t>(&objectStorage[2]);
    g_familiar = reinterpret_cast<std::uintptr_t>(&objectStorage[3]);

    const auto hud = g_gameAddress + kGameHudObjectOffset;
    const auto playerHudOffset = kGameHudObjectOffset + 2 * 0x908;
    std::memcpy(game.data() + playerHudOffset, &g_player, sizeof(g_player));
    std::memcpy(game.data() + playerHudOffset + 8, &hud, sizeof(hud));
    const std::int8_t red = 11;
    const std::int8_t soul = 12;
    const std::int8_t gold = 13;
    std::memcpy(game.data() + playerHudOffset + 0x14, &red, sizeof(red));
    std::memcpy(game.data() + playerHudOffset + 0x15, &soul, sizeof(soul));
    std::memcpy(game.data() + playerHudOffset + 0x16, &gold, sizeof(gold));

    Heart heart{};
    heart.visible = 1;
    heart.eternal = 1;
    heart.golden = 1;
    heart.fading = 1;
    heart.flash = 4;
    const char normal[] = "FullHeart";
    const char overlay[] = "EternalHeartOverlay";
    heart.animation = reinterpret_cast<std::uintptr_t>(normal);
    heart.overlayAnimation = reinterpret_cast<std::uintptr_t>(overlay);
    std::memcpy(game.data() + playerHudOffset + 0x18, &heart, sizeof(heart));

    const PlayerHudHandle playerHudHandle{hud, 2};
    PushHandle(state, LuaRuntime::kEntityPlayerMetatable, &g_player,
               sizeof(g_player));
    lua_setglobal(state, "player");
    PushHandle(state, LuaRuntime::kEntityPlayerMetatable, &g_otherPlayer,
               sizeof(g_otherPlayer));
    lua_setglobal(state, "other_player");
    PushHandle(state, LuaRuntime::kEntityPickupMetatable, &g_pickup,
               sizeof(g_pickup));
    lua_setglobal(state, "pickup");
    const unsigned char hudReserved = 0;
    PushHandle(state, LuaRuntime::kHudMetatable, &hudReserved,
               sizeof(hudReserved));
    lua_setglobal(state, "hud");
    PushHandle(state, "IsaacRuntime.PlayerHUD", &playerHudHandle,
               sizeof(playerHudHandle));
    lua_setglobal(state, "player_hud");
    const LuaRuntime::VectorHandle direction{1.5F, -2.5F};
    PushHandle(state, "IsaacRuntime.Vector", &direction, sizeof(direction));
    lua_setglobal(state, "direction");
    LuaRuntime::ColorHandle color{};
    color.red = 0.25F;
    color.green = 0.5F;
    color.blue = 0.75F;
    color.alpha = 1.0F;
    PushHandle(state, LuaRuntime::kColorMetatable, &color, sizeof(color));
    lua_setglobal(state, "color");
    LuaRuntime::RngHandle rng{};
    rng.storage[0] = 7;
    PushHandle(state, LuaRuntime::kRngMetatable, &rng, sizeof(rng));
    lua_setglobal(state, "rng");

    const char script[] = R"lua(
local function fails(call)
    local ok = pcall(call)
    assert(not ok)
end

assert(player:GetGlitchBabySubType() == 11)
assert(player:GetGreedsGulletHearts() == 12)
assert(player:HasInstantDeathCurse() == true)
assert(player:HasPoisonImmunity() == false)
assert(player:IsHologram() == true)
assert(player:CanCrushRocks() == true)
assert(player:CanAddCollectibleToInventory(501) == true)
assert(player:CanOverrideActiveItem(3) == true)
assert(player:HasGoldenTrinket(502) == true)
assert(player:VoidHasCollectible(503) == false)
assert(player:AddLeprosy() == nil)
assert(player:TryRemoveSmeltedTrinket(504) == nil)
assert(player:GetTotalActiveCharge(2) == 44)
assert(player:IsHeadless() == true)
local enter = player:GetEnterPosition()
assert(enter.X == 1.25 and enter.Y == -2.5)
assert(player:GetFocusEntity() ~= nil)

assert(player:AddUrnSouls() == nil)
assert(player:AddUrnSouls(5) == nil)
assert(player:CanUsePill(11) == true)
assert(player:IncrementPlayerFormCounter(3, -2) == nil)
assert(player:IsPacifist() == true)
assert(player:MorphToCoopGhost() == nil)
assert(player:PlayItemNullAnimation("HoldItem") == true)
assert(player:RemoveCollectibleByHistoryIndex(8) == nil)
assert(player:RemovePocketItem(2) == nil)
assert(player:SetActiveVarData(300, 3) == nil)
assert(player:SetControllerIndex(2) == nil)
assert(player:SetControllerIndex(3, true) == nil)
assert(player:SetItemState(502) == nil)
assert(player:SpawnSaturnusTears() == 7)
assert(player:TryDecreaseGlowingHourglassUses(2, true) == nil)
assert(player:TryFakeDeath() == true)
assert(player:TryForgottenThrow(direction) == true)
assert(player:TryPreventDeath() == false)

assert(player:AddBoneOrbital(direction) ~= nil)
assert(player:DropCollectible(510, pickup, true) ~= nil)
assert(player:DropCollectibleByHistoryIndex(9, pickup) ~= nil)
assert(player:InitTwin(9) ~= nil)
assert(player:PlayDelayedSFX(123, 7, 3, 1.75) == nil)
assert(player:RerollAllCollectibles() == nil)
assert(player:RerollAllCollectibles(rng, true) == nil)
assert(player:SetFootprintColor(color, true) == nil)
assert(player:SyncConsumableCounts(other_player, 0x55) == nil)
assert(player:Teleport(direction) == nil)
assert(player:Teleport(direction, false, true) == nil)
assert(player:TryAddToBagOfCrafting(pickup) == true)
assert(player:ShuffleCostumes(0x12345678) == nil)
assert(player:ShuffleCostumes() == nil)
assert(player:ShuffleCostumes(-1) == nil)
local ok_extra, extra_error = pcall(function()
    return player:ShuffleCostumes(0x01020304, 99)
end)
assert(ok_extra, extra_error)

local copied_player = player_hud:GetPlayer()
assert(copied_player ~= nil)
assert(player_hud:GetHUD() ~= nil)
local heart = player_hud:GetHeartByIndex(0)
assert(heart ~= nil)
assert(player_hud:GetFlashRedHearts() == 11)
assert(player_hud:GetFlashSoulHearts() == 12)
assert(player_hud:GetFlashGoldHearts() == 13)
player_hud:SetFlashRedHearts(-5)
player_hud:SetFlashSoulHearts(200)
player_hud:SetFlashGoldHearts()
assert(player_hud:GetFlashRedHearts() == 0)
assert(player_hud:GetFlashSoulHearts() == 127)
assert(player_hud:GetFlashGoldHearts() == 4)

fails(function() player:GetGlitchBabySubType(1) end)
fails(function() player:GetGreedsGulletHearts(1) end)
fails(function() player:HasInstantDeathCurse(1) end)
fails(function() player:HasPoisonImmunity(1) end)
fails(function() player:IsHologram(1) end)
fails(function() player:CanCrushRocks(1) end)
fails(function() player:CanAddCollectibleToInventory() end)
fails(function() player:CanOverrideActiveItem(4) end)
fails(function() player:HasGoldenTrinket() end)
fails(function() player:VoidHasCollectible() end)
fails(function() player:AddLeprosy(1) end)
fails(function() player:TryRemoveSmeltedTrinket() end)
fails(function() player:GetTotalActiveCharge(-1) end)
fails(function() player:IsHeadless(1) end)
fails(function() player:GetEnterPosition(1) end)
fails(function() player:GetFocusEntity(1) end)
fails(function() player:AddUrnSouls(1, 2) end)
fails(function() player:CanUsePill() end)
fails(function() player:CanUsePill(1, 2) end)
fails(function() player:IncrementPlayerFormCounter(3) end)
fails(function() player:IncrementPlayerFormCounter(15, 1) end)
fails(function() player:IsPacifist(1) end)
fails(function() player:MorphToCoopGhost(1) end)
fails(function() player:PlayItemNullAnimation() end)
fails(function() player:PlayItemNullAnimation(1) end)
fails(function() player:RemoveCollectibleByHistoryIndex() end)
fails(function() player:RemoveCollectibleByHistoryIndex(1, 2) end)
fails(function() player:RemoveCollectibleByHistoryIndex(-1) end)
fails(function() player:RemovePocketItem() end)
fails(function() player:RemovePocketItem(4) end)
fails(function() player:SetActiveVarData(1, 4) end)
fails(function() player:SetControllerIndex() end)
fails(function() player:SetControllerIndex(-1) end)
fails(function() player:SetControllerIndex(1, false, true) end)
fails(function() player:SetItemState() end)
fails(function() player:SpawnSaturnusTears(1) end)
fails(function() player:TryDecreaseGlowingHourglassUses(1) end)
fails(function() player:TryDecreaseGlowingHourglassUses(1, 1) end)
fails(function() player:TryFakeDeath(1) end)
fails(function() player:TryForgottenThrow() end)
fails(function() player:TryForgottenThrow(1) end)
fails(function() player:TryPreventDeath(1) end)
fails(function() player:AddBoneOrbital() end)
fails(function() player:AddBoneOrbital(direction, true) end)
fails(function() player:DropCollectible() end)
fails(function() player:DropCollectible(1, {}) end)
fails(function() player:DropCollectible(1, nil, 1) end)
fails(function() player:DropCollectibleByHistoryIndex() end)
fails(function() player:DropCollectibleByHistoryIndex(1, {}) end)
fails(function() player:InitTwin() end)
fails(function() player:InitTwin(1, 2) end)
fails(function() player:PlayDelayedSFX() end)
fails(function() player:PlayDelayedSFX("bad") end)
fails(function() player:PlayDelayedSFX(1, 0, 0, 1, 2) end)
fails(function() player:RerollAllCollectibles(nil, false, true) end)
fails(function() player:RerollAllCollectibles(nil, 1) end)
fails(function() player:SetFootprintColor() end)
fails(function() player:SetFootprintColor(1) end)
fails(function() player:SetFootprintColor(color, 1) end)
fails(function() player:SyncConsumableCounts() end)
fails(function() player:SyncConsumableCounts(pickup, 1) end)
fails(function() player:SyncConsumableCounts(other_player) end)
fails(function() player:Teleport() end)
fails(function() player:Teleport({}) end)
fails(function() player:Teleport(direction, 1) end)
fails(function() player:TryAddToBagOfCrafting() end)
fails(function() player:TryAddToBagOfCrafting(player) end)
fails(function() player:ShuffleCostumes(1.5) end)
fails(function() player_hud:GetPlayer(1) end)
fails(function() player_hud:GetHUD(1) end)
fails(function() player_hud:GetHeartByIndex(24) end)
fails(function() player_hud:GetHeartByIndex() end)
fails(function() player_hud:GetFlashRedHearts(1) end)
fails(function() player_hud:SetFlashRedHearts(1, 2) end)
)lua";

    if (luaL_dostring(state, script) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        return 1;
    }

    assert(g_calls[static_cast<std::size_t>(Batch::GetGlitchBabySubType)] == 1);
    assert(g_calls[static_cast<std::size_t>(Batch::GetGreedsGulletHearts)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::CanAddCollectibleToInventory)] == 501);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::CanOverrideActiveItem)] == 3);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::HasGoldenTrinket)] == 502);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::VoidHasCollectible)] == 503);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::TryRemoveSmeltedTrinket)] == 504);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::GetTotalActiveCharge)] == 2);
    assert(g_calls[static_cast<std::size_t>(Batch::GetEnterPosition)] == 1);
    assert(g_calls[static_cast<std::size_t>(Batch::GetFocusEntity)] == 1);
    assert(g_calls[static_cast<std::size_t>(Batch::AddUrnSouls)] == 2);
    assert(g_lastInteger[static_cast<std::size_t>(Batch::AddUrnSouls)] == 5);
    assert(g_lastInteger[static_cast<std::size_t>(Batch::CanUsePill)] == 11);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::IncrementPlayerFormCounter)] == 3);
    assert(g_lastInteger2[static_cast<std::size_t>(
               Batch::IncrementPlayerFormCounter)] == -2);
    assert(g_calls[static_cast<std::size_t>(Batch::IsPacifist)] == 1);
    assert(g_calls[static_cast<std::size_t>(Batch::MorphToCoopGhost)] == 1);
    assert(g_lastString == "HoldItem");
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::RemoveCollectibleByHistoryIndex)] == 8);
    assert(g_lastBoolean[static_cast<std::size_t>(
               Batch::RemoveCollectibleByHistoryIndex)]);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::RemovePocketItem)] == 2);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::SetActiveVarData)] == 300);
    assert(g_lastInteger2[static_cast<std::size_t>(
               Batch::SetActiveVarData)] == 3);
    assert(g_calls[static_cast<std::size_t>(Batch::SetControllerIndex)] == 2);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::SetControllerIndex)] == 3);
    assert(g_lastBoolean[static_cast<std::size_t>(
               Batch::SetControllerIndex)]);
    assert(g_lastInteger[static_cast<std::size_t>(Batch::SetItemState)] == 502);
    assert(g_calls[static_cast<std::size_t>(Batch::SpawnSaturnusTears)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::TryDecreaseGlowingHourglassUses)] == 2);
    assert(g_lastBoolean[static_cast<std::size_t>(
               Batch::TryDecreaseGlowingHourglassUses)]);
    assert(g_calls[static_cast<std::size_t>(Batch::TryFakeDeath)] == 1);
    assert(g_lastVector.x == 1.5F);
    assert(g_lastVector.y == -2.5F);
    assert(g_calls[static_cast<std::size_t>(Batch::TryPreventDeath)] == 1);
    assert(g_calls[static_cast<std::size_t>(Batch::AddBoneOrbital)] == 1);
    assert(g_lastVector.x == 1.5F && g_lastVector.y == -2.5F);
    assert(g_calls[static_cast<std::size_t>(Batch::DropCollectible)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::DropCollectible)] == 510);
    assert(g_lastPointer[static_cast<std::size_t>(
               Batch::DropCollectible)] ==
           reinterpret_cast<void*>(g_pickup));
    assert(g_lastBoolean[static_cast<std::size_t>(
               Batch::DropCollectible)]);
    assert(g_calls[static_cast<std::size_t>(
               Batch::DropCollectibleByHistoryIndex)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::DropCollectibleByHistoryIndex)] == 9);
    assert(g_lastPointer[static_cast<std::size_t>(
               Batch::DropCollectibleByHistoryIndex)] ==
           reinterpret_cast<void*>(g_pickup));
    assert(g_calls[static_cast<std::size_t>(Batch::InitTwin)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::InitTwin)] == 9);
    assert(g_calls[static_cast<std::size_t>(Batch::PlayDelayedSFX)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::PlayDelayedSFX)] == 123);
    assert(g_lastFloat[static_cast<std::size_t>(
               Batch::PlayDelayedSFX)] == 1.75F);
    assert(g_lastInteger2[static_cast<std::size_t>(
               Batch::PlayDelayedSFX)] == 7);
    assert(g_lastInteger3[static_cast<std::size_t>(
               Batch::PlayDelayedSFX)] == 3);
    assert(g_calls[static_cast<std::size_t>(
               Batch::RerollAllCollectibles)] == 2);
    assert(g_lastBoolean[static_cast<std::size_t>(
               Batch::RerollAllCollectibles)]);
    assert(g_lastPointer[static_cast<std::size_t>(
               Batch::RerollAllCollectibles)] != nullptr);
    assert(g_calls[static_cast<std::size_t>(
               Batch::SetFootprintColor)] == 1);
    assert(g_lastPointer[static_cast<std::size_t>(
               Batch::SetFootprintColor)] != nullptr);
    assert(g_lastBoolean[static_cast<std::size_t>(
               Batch::SetFootprintColor)]);
    assert(g_calls[static_cast<std::size_t>(
               Batch::SyncConsumableCounts)] == 1);
    assert(g_lastInteger[static_cast<std::size_t>(
               Batch::SyncConsumableCounts)] == 0x55);
    assert(g_lastPointer[static_cast<std::size_t>(
               Batch::SyncConsumableCounts)] ==
           reinterpret_cast<void*>(g_otherPlayer));
    assert(g_calls[static_cast<std::size_t>(Batch::Teleport)] == 2);
    assert(!g_lastBoolean[static_cast<std::size_t>(Batch::Teleport)]);
    assert(g_lastBoolean2[static_cast<std::size_t>(Batch::Teleport)]);
    assert(g_lastVector.x == 1.5F && g_lastVector.y == -2.5F);
    assert(g_calls[static_cast<std::size_t>(
               Batch::TryAddToBagOfCrafting)] == 1);
    assert(g_shuffleCalls == 4);
    assert(g_shuffleSeeds[0] == 0x12345678U);
    assert(g_shuffleSeeds[1] == 1U);
    assert(g_shuffleSeeds[2] == 0xFFFFFFFFU);
    assert(g_shuffleSeeds[3] == 0x01020304U);
    assert(g_randomSeedCalls == 5);

    lua_close(state);
    isaac::runtime::SetRepentogonPlayerBatchNativeTestBindings({});
    return 0;
}
'''


class RepentogonBatchPlayerTests(unittest.TestCase):
    def test_batch_entries_and_host_semantics(self):
        with tempfile.TemporaryDirectory(prefix="repentogon-player-batch-") as temporary:
            workdir = test_support.prepare_harness_directory(Path(temporary))
            driver = workdir / "driver.cpp"
            driver.write_text(DRIVER, encoding="utf-8")
            binary = workdir / "player_batch"
            lua_root = SOURCE / test_support.LUA_SOURCE_RELATIVE
            result = subprocess.run(
                [
                    "c++",
                    *test_support.HARNESS_COMPILE_FLAGS,
                    "-I" + str(workdir / "compatibility"),
                    "-I" + str(SOURCE),
                    "-I" + str(SOURCE.parent / "src"),
                    "-I" + str(lua_root),
                    str(driver),
                    str(BATCH_CPP),
                    str(NATIVE_CPP),
                    *(str(obj) for obj in test_support.lua_harness_objects(SOURCE, workdir)),
                    "-lm",
                    "-o",
                    str(binary),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
