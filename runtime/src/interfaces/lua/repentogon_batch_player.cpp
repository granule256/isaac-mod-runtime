#include "interfaces/lua/repentogon_batch_player.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/rng_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

using Native = RepentogonPlayerBatchNative;

constexpr char kPlayerHudOwner[] = "PlayerHUD";
constexpr char kPlayerHudMetatable[] = "IsaacRuntime.PlayerHUD";
constexpr char kPlayerHudHeartMetatable[] = "IsaacRuntime.PlayerHUDHeart";
constexpr std::size_t kPlayerHudCount = 8;
constexpr std::uintptr_t kPlayerHudStride = 0x908;

// PlayerHUD::GetPlayer is `ldr x0,[x0]`; HUD::CreatePlayerHUD stores HUD*
// at PlayerHUD+8. HUD::Flash{Red,Soul,Golden}Hearts selects one of the eight
// inline PlayerHUD objects and writes one byte at +0x14/+0x15/+0x16.
constexpr std::uintptr_t kPlayerHudPlayerOffset = 0x00;
constexpr std::uintptr_t kPlayerHudHudOffset = 0x08;
constexpr std::uintptr_t kPlayerHudRedFlashOffset = 0x14;
constexpr std::uintptr_t kPlayerHudSoulFlashOffset = 0x15;
constexpr std::uintptr_t kPlayerHudGoldFlashOffset = 0x16;
// PlayerHUD::Reset and UpdateHearts identify the inline 24-slot heart array.
constexpr std::uintptr_t kPlayerHudHeartsOffset = 0x18;
constexpr std::size_t kPlayerHudHeartCount = 24;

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
    std::array<std::byte, 3> unused;
    std::uintptr_t animation;
    std::uintptr_t overlayAnimation;
};

static_assert(sizeof(PlayerHudHandle) == 2 * sizeof(std::uintptr_t));
static_assert(offsetof(Heart, animation) == 0x08);
static_assert(offsetof(Heart, overlayAnimation) == 0x10);
static_assert(sizeof(Heart) == 0x18);

api100_native::Cache g_NativeCache[
    static_cast<std::size_t>(Native::Count)]{};

#if !defined(__SWITCH__)
RepentogonPlayerBatchNativeTestBindings g_TestBindings{};
#endif

void RequireGameThread(lua_State* state, const char* family) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "%s access requires the game thread", family);
    }
}

std::uintptr_t Player(lua_State* state) {
    RequireGameThread(state, "EntityPlayer");
    const auto player =
        ResolveEngineReceiver(state, FieldReceipt::EntityPlayer, 1);
    if (!player) {
        luaL_error(state, "EntityPlayer reference is no longer available");
    }
    return player;
}

std::uintptr_t PlayerAt(lua_State* state, int index) {
    RequireGameThread(state, "EntityPlayer");
    luaL_checkudata(state, index, LuaRuntime::kEntityPlayerMetatable);
    const auto player =
        ResolveEngineReceiver(state, FieldReceipt::EntityPlayer, index);
    if (!player) {
        luaL_error(state, "EntityPlayer reference is no longer available");
    }
    return player;
}

std::uintptr_t PickupAt(lua_State* state, int index) {
    RequireGameThread(state, "EntityPickup");
    luaL_checkudata(state, index, LuaRuntime::kEntityPickupMetatable);
    const auto pickup = ResolveEngineReceiver(state, FieldReceipt::Entity, index);
    if (!pickup) {
        luaL_error(state, "EntityPickup reference is no longer available");
    }
    return pickup;
}

std::uintptr_t OptionalPickup(lua_State* state, int index) {
    if (lua_isnoneornil(state, index)) {
        return 0;
    }
    return PickupAt(state, index);
}

int PushEntityResult(lua_State* state, std::uintptr_t entity,
                     const char* metatable) noexcept {
    if (!entity) {
        lua_pushnil(state);
    } else {
        PushEntityCallbackArgument(state, entity, metatable);
    }
    return 1;
}

std::uintptr_t NativeAddress(lua_State* state, Native method) {
    const auto index = static_cast<std::size_t>(method);
    if (index >= kRepentogonPlayerBatchNativeEntries.size()) {
        luaL_error(state, "invalid EntityPlayer batch native");
    }
    std::uintptr_t host = 0;
#if !defined(__SWITCH__)
    host = g_TestBindings.methods[index];
#endif
    const auto& entry = kRepentogonPlayerBatchNativeEntries[index];
    return api100_native::Resolve(
        state, {entry.offset, entry.guard.data()}, g_NativeCache[index], host);
}

template <class Function>
Function NativeFunction(lua_State* state, Native method) {
    return engine_call::AsFunction<Function>(NativeAddress(state, method));
}

void RequireNoArgs(lua_State* state, const char* name) {
    if (lua_gettop(state) != 1) {
        luaL_error(state, "%s accepts no arguments", name);
    }
}

std::int32_t RequireInteger(lua_State* state, int index, const char* name) {
    const auto value = luaL_checkinteger(state, index);
    if (value < std::numeric_limits<std::int32_t>::min() ||
        value > std::numeric_limits<std::int32_t>::max()) {
        luaL_argerror(state, index, "integer is outside the 32-bit range");
    }
    static_cast<void>(name);
    return static_cast<std::int32_t>(value);
}

std::int32_t OptionalInteger(lua_State* state, int index, const char* name,
                             lua_Integer fallback) {
    const auto value = luaL_optinteger(state, index, fallback);
    if (value < std::numeric_limits<std::int32_t>::min() ||
        value > std::numeric_limits<std::int32_t>::max()) {
        luaL_argerror(state, index, "integer is outside the 32-bit range");
    }
    static_cast<void>(name);
    return static_cast<std::int32_t>(value);
}

std::int32_t OptionalNumberAsInteger(lua_State* state, int index,
                                     const char* name,
                                     lua_Number fallback) {
    const auto value = luaL_optnumber(state, index, fallback);
    if (!(value >= std::numeric_limits<std::int32_t>::min() &&
          value <= std::numeric_limits<std::int32_t>::max())) {
        luaL_argerror(state, index, "number is outside the 32-bit range");
    }
    static_cast<void>(name);
    return static_cast<std::int32_t>(value);
}

std::int32_t ActiveSlot(lua_State* state, int index) {
    const auto slot = luaL_optinteger(state, index, 0);
    if (slot < 0 || slot > 3) {
        luaL_error(state, "Invalid ActiveSlot %I", slot);
    }
    return static_cast<std::int32_t>(slot);
}

std::uint32_t PocketSlot(lua_State* state, int index) {
    const auto slot = luaL_checkinteger(state, index);
    if (slot < 0 || slot > 3) {
        luaL_error(state, "Invalid PillCardSlot %I", slot);
    }
    return static_cast<std::uint32_t>(slot);
}

bool RequireBoolean(lua_State* state, int index, const char* name) {
    luaL_checktype(state, index, LUA_TBOOLEAN);
    static_cast<void>(name);
    return lua_toboolean(state, index) != 0;
}

bool OptionalBoolean(lua_State* state, int index, const char* name,
                     bool fallback) {
    if (lua_isnoneornil(state, index)) {
        return fallback;
    }
    return RequireBoolean(state, index, name);
}

std::uintptr_t CurrentHud(lua_State* state) {
    RequireGameThread(state, "PlayerHUD");
    std::uintptr_t owner{};
    std::uintptr_t game{};
    if (!engine_memory::ReadAt(
            LuaRuntime::GameOwnerSlot(), &owner,
            engine_memory::EngineMemoryReadable) ||
        !engine_memory::ReadAt(
            owner, &game, engine_memory::EngineMemoryReadable) ||
        !game ||
        game > UINTPTR_MAX - kGameHudObjectOffset -
                   kPlayerHudCount * kPlayerHudStride ||
        !engine_memory::EngineMemoryReadable(
            game + kGameHudObjectOffset,
            kPlayerHudCount * kPlayerHudStride)) {
        luaL_error(state, "HUD is unavailable");
    }
    return game + kGameHudObjectOffset;
}

std::uintptr_t PlayerHud(lua_State* state) {
    const auto* handle = static_cast<const PlayerHudHandle*>(
        luaL_checkudata(state, 1, kPlayerHudMetatable));
    const auto hud = CurrentHud(state);
    if (handle->hud != hud || handle->index >= kPlayerHudCount ||
        !engine_memory::EngineMemoryReadable(
            hud + handle->index * kPlayerHudStride, kPlayerHudStride)) {
        luaL_error(state, "PlayerHUD is no longer available");
    }
    return hud + handle->index * kPlayerHudStride;
}

template <class T>
T Read(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
       const char* name) {
    T value{};
    if (!engine_memory::ReadField(
            object, offset, &value, engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "%s is not readable", name);
    }
    return value;
}

void WriteFlash(lua_State* state, std::uintptr_t offset, const char* name) {
    if (lua_gettop(state) > 2) {
        luaL_error(state, "%s accepts at most one duration", name);
    }
    const auto duration = std::clamp<lua_Integer>(
        luaL_optinteger(state, 2, 4), 0, 127);
    const auto value = static_cast<std::int8_t>(duration);
    if (!engine_memory::WriteField(
            PlayerHud(state), offset, value,
            engine_memory::EngineMemoryWritable)) {
        luaL_error(state, "%s is not writable", name);
    }
}

int GetFlash(lua_State* state, std::uintptr_t offset, const char* name) {
    RequireNoArgs(state, name);
    lua_pushinteger(
        state, Read<std::int8_t>(state, PlayerHud(state), offset, name));
    return 1;
}

int EntityGetGlitchBabySubType(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:GetGlitchBabySubType");
    const auto player = Player(state);
    using Fn = std::int32_t (*)(void*);
    lua_pushinteger(
        state, NativeFunction<Fn>(state, Native::GetGlitchBabySubType)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityGetGreedsGulletHearts(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:GetGreedsGulletHearts");
    const auto player = Player(state);
    using Fn = std::int32_t (*)(void*);
    lua_pushinteger(
        state, NativeFunction<Fn>(state, Native::GetGreedsGulletHearts)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityHasInstantDeathCurse(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:HasInstantDeathCurse");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::HasInstantDeathCurse)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityHasPoisonImmunity(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:HasPoisonImmunity");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::HasPoisonImmunity)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityIsHologram(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:IsHologram");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::IsHologram)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityCanCrushRocks(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:CanCrushRocks");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::CanCrushRocks)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityCanAddCollectibleToInventory(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state,
            "EntityPlayer:CanAddCollectibleToInventory expects one item id");
    }
    const auto player = Player(state);
    const auto item = RequireInteger(
        state, 2, "EntityPlayer:CanAddCollectibleToInventory");
    using Fn = bool (*)(void*, std::int32_t);
    lua_pushboolean(
        state,
        NativeFunction<Fn>(
            state, Native::CanAddCollectibleToInventory)(
            engine_memory::AsObject(player), item));
    return 1;
}

int EntityCanOverrideActiveItem(lua_State* state) {
    if (lua_gettop(state) > 2) {
        luaL_error(
            state,
            "EntityPlayer:CanOverrideActiveItem accepts at most one slot");
    }
    const auto player = Player(state);
    const auto slot = ActiveSlot(state, 2);
    using Fn = bool (*)(void*, std::int32_t);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::CanOverrideActiveItem)(
                   engine_memory::AsObject(player), slot));
    return 1;
}

int EntityHasGoldenTrinket(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state, "EntityPlayer:HasGoldenTrinket expects one trinket id");
    }
    const auto player = Player(state);
    const auto trinket =
        RequireInteger(state, 2, "EntityPlayer:HasGoldenTrinket");
    using Fn = bool (*)(void*, std::int32_t);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::HasGoldenTrinket)(
                   engine_memory::AsObject(player), trinket));
    return 1;
}

int EntityVoidHasCollectible(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state,
            "EntityPlayer:VoidHasCollectible expects one collectible id");
    }
    const auto player = Player(state);
    const auto item =
        RequireInteger(state, 2, "EntityPlayer:VoidHasCollectible");
    using Fn = bool (*)(void*, std::int32_t);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::VoidHasCollectible)(
                   engine_memory::AsObject(player), item));
    return 1;
}

int EntityAddLeprosy(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:AddLeprosy");
    const auto player = Player(state);
    using Fn = void (*)(void*);
    NativeFunction<Fn>(state, Native::AddLeprosy)(
        engine_memory::AsObject(player));
    return 0;
}

int EntityTryRemoveSmeltedTrinket(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state,
            "EntityPlayer:TryRemoveSmeltedTrinket expects one trinket id");
    }
    const auto player = Player(state);
    const auto trinket =
        RequireInteger(state, 2, "EntityPlayer:TryRemoveSmeltedTrinket");
    using Fn = void (*)(void*, std::int32_t);
    NativeFunction<Fn>(state, Native::TryRemoveSmeltedTrinket)(
        engine_memory::AsObject(player), trinket);
    return 0;
}

int EntityGetTotalActiveCharge(lua_State* state) {
    if (lua_gettop(state) > 2) {
        luaL_error(
            state,
            "EntityPlayer:GetTotalActiveCharge accepts at most one slot");
    }
    const auto player = Player(state);
    const auto slot = ActiveSlot(state, 2);
    using Fn = std::int32_t (*)(void*, std::int32_t);
    lua_pushinteger(
        state, NativeFunction<Fn>(state, Native::GetTotalActiveCharge)(
                   engine_memory::AsObject(player), slot));
    return 1;
}

int EntityIsHeadless(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:IsHeadless");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::IsHeadless)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityGetEnterPosition(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:GetEnterPosition");
    const auto player = Player(state);
    using Fn = LuaRuntime::VectorHandle (*)(void*);
    const auto value =
        NativeFunction<Fn>(state, Native::GetEnterPosition)(
            engine_memory::AsObject(player));
    PushLuaVector(state, value.x, value.y);
    return 1;
}

int EntityGetFocusEntity(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:GetFocusEntity");
    const auto player = Player(state);
    using Fn = std::uintptr_t (*)(void*);
    const auto target =
        NativeFunction<Fn>(state, Native::GetFocusEntity)(
            engine_memory::AsObject(player));
    if (!target) {
        lua_pushnil(state);
        return 1;
    }
    PushEntityCallbackArgument(state, target);
    if (lua_isnil(state, -1)) {
        luaL_error(state, "EntityPlayer focus entity is no longer available");
    }
    return 1;
}

int EntityAddUrnSouls(lua_State* state) {
    if (lua_gettop(state) > 2) {
        luaL_error(state, "EntityPlayer:AddUrnSouls accepts at most one count");
    }
    const auto player = Player(state);
    const auto count = OptionalInteger(
        state, 2, "EntityPlayer:AddUrnSouls", 0);
    // The PC contract defaults the optional count to zero.
    using Fn = void (*)(void*, std::int32_t);
    NativeFunction<Fn>(state, Native::AddUrnSouls)(
        engine_memory::AsObject(player), count);
    return 0;
}

int EntityCanUsePill(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(state, "EntityPlayer:CanUsePill expects one pill effect");
    }
    const auto player = Player(state);
    const auto effect =
        RequireInteger(state, 2, "EntityPlayer:CanUsePill");
    using Fn = bool (*)(void*, std::int32_t);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::CanUsePill)(
                   engine_memory::AsObject(player), effect));
    return 1;
}

int EntityIncrementPlayerFormCounter(lua_State* state) {
    if (lua_gettop(state) != 3) {
        luaL_error(
            state,
            "EntityPlayer:IncrementPlayerFormCounter expects a form and amount");
    }
    const auto player = Player(state);
    const auto form = RequireInteger(
        state, 2, "EntityPlayer:IncrementPlayerFormCounter");
    if (form < 0 || form > 14) {
        return luaL_argerror(state, 2, "player form must be between 0 and 14");
    }
    const auto amount = RequireInteger(
        state, 3, "EntityPlayer:IncrementPlayerFormCounter");
    using Fn = void (*)(void*, std::int32_t, std::int32_t);
    NativeFunction<Fn>(state, Native::IncrementPlayerFormCounter)(
        engine_memory::AsObject(player), form, amount);
    return 0;
}

int EntityIsPacifist(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:IsPacifist");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::IsPacifist)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityMorphToCoopGhost(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:MorphToCoopGhost");
    const auto player = Player(state);
    using Fn = void (*)(void*);
    NativeFunction<Fn>(state, Native::MorphToCoopGhost)(
        engine_memory::AsObject(player));
    return 0;
}

int EntityPlayItemNullAnimation(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state,
            "EntityPlayer:PlayItemNullAnimation expects one animation name");
    }
    const auto player = Player(state);
    luaL_checktype(state, 2, LUA_TSTRING);
    const char* animation = luaL_checkstring(state, 2);
    using Fn = bool (*)(void*, const char*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::PlayItemNullAnimation)(
                   engine_memory::AsObject(player), animation));
    return 1;
}

int EntityRemoveCollectibleByHistoryIndex(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state,
            "EntityPlayer:RemoveCollectibleByHistoryIndex expects one index");
    }
    const auto player = Player(state);
    const auto index = RequireInteger(
        state, 2, "EntityPlayer:RemoveCollectibleByHistoryIndex");
    if (index < 0) {
        return luaL_argerror(state, 2, "history index must be non-negative");
    }
    // REPENTOGON's Lua wrapper always passes true for RemoveFromForm.
    using Fn = void (*)(void*, std::int32_t, bool);
    NativeFunction<Fn>(state, Native::RemoveCollectibleByHistoryIndex)(
        engine_memory::AsObject(player), index, true);
    return 0;
}

int EntityRemovePocketItem(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state, "EntityPlayer:RemovePocketItem expects one pocket slot");
    }
    const auto player = Player(state);
    const auto slot = PocketSlot(state, 2);
    using Fn = void (*)(void*, std::uint32_t);
    NativeFunction<Fn>(state, Native::RemovePocketItem)(
        engine_memory::AsObject(player), slot);
    return 0;
}

int EntitySetActiveVarData(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 3) {
        luaL_error(
            state,
            "EntityPlayer:SetActiveVarData expects var data and an optional slot");
    }
    const auto player = Player(state);
    const auto varData = RequireInteger(
        state, 2, "EntityPlayer:SetActiveVarData");
    const auto slot = ActiveSlot(state, 3);
    using Fn = void (*)(void*, std::int32_t, std::int32_t);
    NativeFunction<Fn>(state, Native::SetActiveVarData)(
        engine_memory::AsObject(player), varData, slot);
    return 0;
}

int EntitySetControllerIndex(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 3) {
        luaL_error(
            state,
            "EntityPlayer:SetControllerIndex expects an index and optional owned flag");
    }
    const auto player = Player(state);
    const auto index = RequireInteger(
        state, 2, "EntityPlayer:SetControllerIndex");
    if (index < 0) {
        return luaL_argerror(state, 2, "controller index must be non-negative");
    }
    // The public contract defaults IncludePlayerOwned to false.
    const auto includeOwned = OptionalBoolean(
        state, 3, "EntityPlayer:SetControllerIndex", false);
    using Fn = void (*)(void*, std::uint32_t, bool);
    NativeFunction<Fn>(state, Native::SetControllerIndex)(
        engine_memory::AsObject(player), static_cast<std::uint32_t>(index),
        includeOwned);
    return 0;
}

int EntitySetItemState(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state, "EntityPlayer:SetItemState expects one collectible id");
    }
    const auto player = Player(state);
    const auto item =
        RequireInteger(state, 2, "EntityPlayer:SetItemState");
    using Fn = void (*)(void*, std::int32_t);
    NativeFunction<Fn>(state, Native::SetItemState)(
        engine_memory::AsObject(player), item);
    return 0;
}

int EntitySpawnSaturnusTears(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:SpawnSaturnusTears");
    const auto player = Player(state);
    using Fn = std::int32_t (*)(void*);
    lua_pushinteger(
        state, NativeFunction<Fn>(state, Native::SpawnSaturnusTears)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityTryDecreaseGlowingHourglassUses(lua_State* state) {
    if (lua_gettop(state) != 3) {
        luaL_error(
            state,
            "EntityPlayer:TryDecreaseGlowingHourglassUses expects uses and force");
    }
    const auto player = Player(state);
    const auto uses = RequireInteger(
        state, 2, "EntityPlayer:TryDecreaseGlowingHourglassUses");
    const auto force = RequireBoolean(
        state, 3, "EntityPlayer:TryDecreaseGlowingHourglassUses");
    using Fn = void (*)(void*, std::int32_t, bool);
    NativeFunction<Fn>(
        state, Native::TryDecreaseGlowingHourglassUses)(
        engine_memory::AsObject(player), uses, force);
    return 0;
}

int EntityTryFakeDeath(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:TryFakeDeath");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::TryFakeDeath)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityTryForgottenThrow(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state, "EntityPlayer:TryForgottenThrow expects one direction");
    }
    const auto player = Player(state);
    const auto* direction = RequireVectorArgument(state, 2);
    using Fn = bool (*)(void*, const LuaRuntime::VectorHandle&);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::TryForgottenThrow)(
                   engine_memory::AsObject(player), *direction));
    return 1;
}

int EntityTryPreventDeath(lua_State* state) {
    RequireNoArgs(state, "EntityPlayer:TryPreventDeath");
    const auto player = Player(state);
    using Fn = bool (*)(void*);
    lua_pushboolean(
        state, NativeFunction<Fn>(state, Native::TryPreventDeath)(
                   engine_memory::AsObject(player)));
    return 1;
}

int EntityAddBoneOrbital(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(state, "EntityPlayer:AddBoneOrbital expects one position");
    }
    const auto player = Player(state);
    const auto* position = RequireVectorArgument(state, 2);
    using Fn = std::uintptr_t (*)(void*,
                                  const LuaRuntime::VectorHandle&);
    const auto result =
        NativeFunction<Fn>(state, Native::AddBoneOrbital)(
            engine_memory::AsObject(player), *position);
    return PushEntityResult(
        state, result, LuaRuntime::kEntityFamiliarMetatable);
}

int EntityDropCollectible(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 4) {
        luaL_error(
            state,
            "EntityPlayer:DropCollectible expects an item, optional pedestal, and optional form flag");
    }
    const auto player = Player(state);
    const auto item =
        RequireInteger(state, 2, "EntityPlayer:DropCollectible");
    const auto existing = OptionalPickup(state, 3);
    const auto removeFromForm = OptionalBoolean(
        state, 4, "EntityPlayer:DropCollectible", false);
    using Fn = std::uintptr_t (*)(void*, std::int32_t, void*, bool);
    auto result =
        NativeFunction<Fn>(state, Native::DropCollectible)(
            engine_memory::AsObject(player), item,
            engine_memory::AsObject(existing), removeFromForm);
    if (!result) {
        result = existing;
    }
    return PushEntityResult(
        state, result, LuaRuntime::kEntityPickupMetatable);
}

int EntityDropCollectibleByHistoryIndex(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 3) {
        luaL_error(
            state,
            "EntityPlayer:DropCollectibleByHistoryIndex expects an index and optional pedestal");
    }
    const auto player = Player(state);
    const auto index = RequireInteger(
        state, 2, "EntityPlayer:DropCollectibleByHistoryIndex");
    const auto pickup = OptionalPickup(state, 3);
    using Fn = void (*)(void*, std::int32_t, void*, bool);
    NativeFunction<Fn>(state, Native::DropCollectibleByHistoryIndex)(
        engine_memory::AsObject(player), index,
        engine_memory::AsObject(pickup), false);
    return PushEntityResult(
        state, pickup, LuaRuntime::kEntityPickupMetatable);
}

int EntityInitTwin(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(state, "EntityPlayer:InitTwin expects one player type");
    }
    const auto player = Player(state);
    const auto playerType =
        RequireInteger(state, 2, "EntityPlayer:InitTwin");
    using Fn = std::uintptr_t (*)(void*, std::int32_t);
    return PushEntityResult(
        state,
        NativeFunction<Fn>(state, Native::InitTwin)(
            engine_memory::AsObject(player), playerType),
        LuaRuntime::kEntityPlayerMetatable);
}

int EntityPlayDelayedSFX(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 5) {
        luaL_error(
            state,
            "EntityPlayer:PlayDelayedSFX expects an id and optional delays and volume");
    }
    const auto player = Player(state);
    const auto soundEffect =
        RequireInteger(state, 2, "EntityPlayer:PlayDelayedSFX");
    const auto soundDelay =
        OptionalInteger(
            state, 3, "EntityPlayer:PlayDelayedSFX", 0);
    const auto frameDelay =
        OptionalInteger(
            state, 4, "EntityPlayer:PlayDelayedSFX", 2);
    const auto volume = OptionalNumberAsInteger(
        state, 5, "EntityPlayer:PlayDelayedSFX", 1.0);
    // The pinned NRO ABI is (SoundEffect, float, int, int).
    using Fn = void (*)(void*, std::uint32_t, float, std::int32_t,
                        std::int32_t);
    NativeFunction<Fn>(state, Native::PlayDelayedSFX)(
        engine_memory::AsObject(player),
        static_cast<std::uint32_t>(soundEffect),
        static_cast<float>(soundDelay), frameDelay, volume);
    return 0;
}

int EntityRerollAllCollectibles(lua_State* state) {
    if (lua_gettop(state) > 3) {
        luaL_error(
            state,
            "EntityPlayer:RerollAllCollectibles accepts an optional RNG and include-actives flag");
    }
    const auto player = Player(state);
    void* rng = engine_memory::AsObject(player + kEntityDropSeedOffset);
    if (luaL_testudata(state, 2, LuaRuntime::kRngMetatable)) {
        rng = TryResolveRngObject(
            static_cast<LuaRuntime::RngHandle*>(
                luaL_checkudata(state, 2, LuaRuntime::kRngMetatable)),
            true);
        if (!rng) {
            luaL_error(state, "RNG reference is no longer available");
        }
    }
    const auto includeActives = OptionalBoolean(
        state, 3, "EntityPlayer:RerollAllCollectibles", false);
    using Fn = void (*)(void*, void*, bool);
    NativeFunction<Fn>(state, Native::RerollAllCollectibles)(
        engine_memory::AsObject(player), rng, includeActives);
    return 0;
}

int EntitySetFootprintColor(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 3) {
        luaL_error(
            state,
            "EntityPlayer:SetFootprintColor expects a Color and optional flag");
    }
    const auto player = Player(state);
    const auto* color = RequireColorArgument(state, 2);
    const auto flag = OptionalBoolean(
        state, 3, "EntityPlayer:SetFootprintColor", false);
    using Fn = void (*)(void*, const LuaRuntime::ColorHandle*, bool);
    NativeFunction<Fn>(state, Native::SetFootprintColor)(
        engine_memory::AsObject(player), color, flag);
    return 0;
}

int EntitySyncConsumableCounts(lua_State* state) {
    if (lua_gettop(state) != 3) {
        luaL_error(
            state,
            "EntityPlayer:SyncConsumableCounts expects a player and flags");
    }
    const auto player = Player(state);
    const auto other = PlayerAt(state, 2);
    const auto flags =
        RequireInteger(state, 3, "EntityPlayer:SyncConsumableCounts");
    using Fn = void (*)(void*, void*, std::uint32_t);
    NativeFunction<Fn>(state, Native::SyncConsumableCounts)(
        engine_memory::AsObject(player), engine_memory::AsObject(other),
        static_cast<std::uint32_t>(flags));
    return 0;
}

int EntityTeleport(lua_State* state) {
    if (lua_gettop(state) < 2 || lua_gettop(state) > 4) {
        luaL_error(
            state,
            "EntityPlayer:Teleport expects a position and optional effect/twin flags");
    }
    const auto player = Player(state);
    const auto* position = RequireVectorArgument(state, 2);
    const auto doEffects =
        OptionalBoolean(state, 3, "EntityPlayer:Teleport", true);
    const auto teleportTwinPlayers =
        OptionalBoolean(state, 4, "EntityPlayer:Teleport", false);
    using Fn = void (*)(void*, const LuaRuntime::VectorHandle&, bool, bool);
    NativeFunction<Fn>(state, Native::Teleport)(
        engine_memory::AsObject(player), *position, doEffects,
        teleportTwinPlayers);
    return 0;
}

int EntityTryAddToBagOfCrafting(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(
            state, "EntityPlayer:TryAddToBagOfCrafting expects one pickup");
    }
    const auto player = Player(state);
    const auto pickup = PickupAt(state, 2);
    using Fn = bool (*)(void*, void*);
    lua_pushboolean(
        state,
        NativeFunction<Fn>(state, Native::TryAddToBagOfCrafting)(
            engine_memory::AsObject(player),
            engine_memory::AsObject(pickup)));
    return 1;
}

int EntityShuffleCostumes(lua_State* state) {
    const auto player = Player(state);

    std::uint32_t randomSeed = 0;
    if (!TryEngineRandomU32(&randomSeed)) {
        luaL_error(
            state,
            "EntityPlayer:ShuffleCostumes random seed is unavailable");
    }
    const auto defaultSeed = std::max<std::uint32_t>(randomSeed, 1U);
    const auto seed = static_cast<std::uint32_t>(
        luaL_optinteger(
            state, 2, static_cast<lua_Integer>(defaultSeed)));

    using Fn = void (*)(void*, std::uint32_t);
    NativeFunction<Fn>(state, Native::ShuffleCostumes)(
        engine_memory::AsObject(player), seed);
    return 0;
}

int PlayerHudGetPlayer(lua_State* state) {
    RequireNoArgs(state, "PlayerHUD:GetPlayer");
    const auto player =
        Read<std::uintptr_t>(
            state, PlayerHud(state), kPlayerHudPlayerOffset,
            "PlayerHUD player");
    if (!player) {
        lua_pushnil(state);
        return 1;
    }
    PushEntityCallbackArgument(state, player);
    if (lua_isnil(state, -1)) {
        luaL_error(state, "PlayerHUD player is no longer available");
    }
    return 1;
}

int PlayerHudGetHud(lua_State* state) {
    RequireNoArgs(state, "PlayerHUD:GetHUD");
    const auto address = PlayerHud(state);
    const auto expected = CurrentHud(state);
    const auto hud =
        Read<std::uintptr_t>(
            state, address, kPlayerHudHudOffset, "PlayerHUD HUD");
    if (hud != expected) {
        luaL_error(state, "PlayerHUD HUD is no longer available");
    }
    auto* handle =
        static_cast<LuaRuntime::HudHandle*>(
            lua_newuserdata(state, sizeof(LuaRuntime::HudHandle)));
    handle->reserved = 0;
    luaL_setmetatable(state, LuaRuntime::kHudMetatable);
    return 1;
}

int PlayerHudGetHeartByIndex(lua_State* state) {
    if (lua_gettop(state) != 2) {
        luaL_error(state, "PlayerHUD:GetHeartByIndex expects one index");
    }
    const auto address = PlayerHud(state);
    const auto index = luaL_checkinteger(state, 2);
    if (index < 0 ||
        static_cast<std::size_t>(index) >= kPlayerHudHeartCount) {
        luaL_argerror(state, 2, "heart index must be between 0 and 23");
    }
    const auto heart = Read<Heart>(
        state, address,
        kPlayerHudHeartsOffset +
            static_cast<std::uintptr_t>(index) * sizeof(Heart),
        "PlayerHUD heart");
    auto* result =
        static_cast<Heart*>(lua_newuserdata(state, sizeof(Heart)));
    *result = heart;
    luaL_setmetatable(state, kPlayerHudHeartMetatable);
    return 1;
}

int PlayerHudGetFlashRedHearts(lua_State* state) {
    return GetFlash(state, kPlayerHudRedFlashOffset,
                    "PlayerHUD:GetFlashRedHearts");
}

int PlayerHudSetFlashRedHearts(lua_State* state) {
    WriteFlash(state, kPlayerHudRedFlashOffset,
               "PlayerHUD:SetFlashRedHearts");
    return 0;
}

int PlayerHudGetFlashSoulHearts(lua_State* state) {
    return GetFlash(state, kPlayerHudSoulFlashOffset,
                    "PlayerHUD:GetFlashSoulHearts");
}

int PlayerHudSetFlashSoulHearts(lua_State* state) {
    WriteFlash(state, kPlayerHudSoulFlashOffset,
               "PlayerHUD:SetFlashSoulHearts");
    return 0;
}

int PlayerHudGetFlashGoldHearts(lua_State* state) {
    return GetFlash(state, kPlayerHudGoldFlashOffset,
                    "PlayerHUD:GetFlashGoldHearts");
}

int PlayerHudSetFlashGoldHearts(lua_State* state) {
    WriteFlash(state, kPlayerHudGoldFlashOffset,
               "PlayerHUD:SetFlashGoldHearts");
    return 0;
}

constexpr RepentogonApiBinding kApis[] = {
    {{0x0E02F001, ApiDomain::Isaac, "EntityPlayer", "GetGlitchBabySubType",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityGetGlitchBabySubType},
    {{0x0E02F002, ApiDomain::Isaac, "EntityPlayer", "GetGreedsGulletHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityGetGreedsGulletHearts},
    {{0x0E02F003, ApiDomain::Isaac, "EntityPlayer", "HasInstantDeathCurse",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityHasInstantDeathCurse},
    {{0x0E02F004, ApiDomain::Isaac, "EntityPlayer", "HasPoisonImmunity",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityHasPoisonImmunity},
    {{0x0E02F005, ApiDomain::Isaac, "EntityPlayer", "IsHologram",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityIsHologram},
    {{0x0E02F006, ApiDomain::Isaac, "EntityPlayer", "CanCrushRocks",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityCanCrushRocks},
    {{0x0E02F007, ApiDomain::Isaac, "EntityPlayer",
      "CanAddCollectibleToInventory",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityCanAddCollectibleToInventory},
    {{0x0E02F008, ApiDomain::Isaac, "EntityPlayer", "CanOverrideActiveItem",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityCanOverrideActiveItem},
    {{0x0E02F009, ApiDomain::Isaac, "EntityPlayer", "HasGoldenTrinket",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityHasGoldenTrinket},
    {{0x0E02F00A, ApiDomain::Isaac, "EntityPlayer", "VoidHasCollectible",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityVoidHasCollectible},
    {{0x0E02F00B, ApiDomain::Isaac, "EntityPlayer", "AddLeprosy",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityAddLeprosy},
    {{0x0E02F00C, ApiDomain::Isaac, "EntityPlayer",
      "TryRemoveSmeltedTrinket",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTryRemoveSmeltedTrinket},
    {{0x0E02F00D, ApiDomain::Isaac, "EntityPlayer", "GetTotalActiveCharge",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityGetTotalActiveCharge},
    {{0x0E02F00F, ApiDomain::Isaac, "EntityPlayer", "IsHeadless",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityIsHeadless},
    {{0x0E02F010, ApiDomain::Isaac, "EntityPlayer", "GetEnterPosition",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityGetEnterPosition},
    {{0x0E02F011, ApiDomain::Isaac, "EntityPlayer", "GetFocusEntity",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityGetFocusEntity},
    {{0x0E02F020, ApiDomain::Isaac, "EntityPlayer", "AddUrnSouls",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityAddUrnSouls},
    {{0x0E02F021, ApiDomain::Isaac, "EntityPlayer", "CanUsePill",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityCanUsePill},
    {{0x0E02F022, ApiDomain::Isaac, "EntityPlayer",
      "IncrementPlayerFormCounter",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityIncrementPlayerFormCounter},
    {{0x0E02F023, ApiDomain::Isaac, "EntityPlayer", "IsPacifist",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityIsPacifist},
    {{0x0E02F024, ApiDomain::Isaac, "EntityPlayer", "MorphToCoopGhost",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityMorphToCoopGhost},
    {{0x0E02F025, ApiDomain::Isaac, "EntityPlayer",
      "PlayItemNullAnimation",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityPlayItemNullAnimation},
    {{0x0E02F026, ApiDomain::Isaac, "EntityPlayer",
      "RemoveCollectibleByHistoryIndex",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityRemoveCollectibleByHistoryIndex},
    {{0x0E02F027, ApiDomain::Isaac, "EntityPlayer", "RemovePocketItem",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityRemovePocketItem},
    {{0x0E02F028, ApiDomain::Isaac, "EntityPlayer", "SetActiveVarData",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntitySetActiveVarData},
    {{0x0E02F029, ApiDomain::Isaac, "EntityPlayer", "SetControllerIndex",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntitySetControllerIndex},
    {{0x0E02F02A, ApiDomain::Isaac, "EntityPlayer", "SetItemState",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntitySetItemState},
    {{0x0E02F02B, ApiDomain::Isaac, "EntityPlayer",
      "SpawnSaturnusTears",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntitySpawnSaturnusTears},
    {{0x0E02F02C, ApiDomain::Isaac, "EntityPlayer",
      "TryDecreaseGlowingHourglassUses",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTryDecreaseGlowingHourglassUses},
    {{0x0E02F02D, ApiDomain::Isaac, "EntityPlayer", "TryFakeDeath",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTryFakeDeath},
    {{0x0E02F02E, ApiDomain::Isaac, "EntityPlayer",
      "TryForgottenThrow",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTryForgottenThrow},
    {{0x0E02F02F, ApiDomain::Isaac, "EntityPlayer", "TryPreventDeath",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTryPreventDeath},
    {{0x0E02F040, ApiDomain::Isaac, "EntityPlayer", "AddBoneOrbital",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityAddBoneOrbital},
    {{0x0E02F041, ApiDomain::Isaac, "EntityPlayer", "DropCollectible",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityDropCollectible},
    {{0x0E02F042, ApiDomain::Isaac, "EntityPlayer",
      "DropCollectibleByHistoryIndex",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityDropCollectibleByHistoryIndex},
    {{0x0E02F043, ApiDomain::Isaac, "EntityPlayer", "InitTwin",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityInitTwin},
    {{0x0E02F044, ApiDomain::Isaac, "EntityPlayer", "PlayDelayedSFX",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityPlayDelayedSFX},
    {{0x0E02F045, ApiDomain::Isaac, "EntityPlayer", "RerollAllCollectibles",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityRerollAllCollectibles},
    {{0x0E02F046, ApiDomain::Isaac, "EntityPlayer", "SetFootprintColor",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntitySetFootprintColor},
    {{0x0E02F047, ApiDomain::Isaac, "EntityPlayer", "SyncConsumableCounts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntitySyncConsumableCounts},
    {{0x0E02F048, ApiDomain::Isaac, "EntityPlayer", "Teleport",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTeleport},
    {{0x0E02F049, ApiDomain::Isaac, "EntityPlayer", "TryAddToBagOfCrafting",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityTryAddToBagOfCrafting},
    {{0x0E02F04A, ApiDomain::Isaac, "EntityPlayer", "ShuffleCostumes",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     EntityShuffleCostumes},
    {{0x1102F001, ApiDomain::Hud, "PlayerHUD", "GetPlayer",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudGetPlayer},
    {{0x1102F002, ApiDomain::Hud, "PlayerHUD", "GetHUD",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudGetHud},
    {{0x1102F003, ApiDomain::Hud, "PlayerHUD", "GetHeartByIndex",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudGetHeartByIndex},
    {{0x1102F004, ApiDomain::Hud, "PlayerHUD", "GetFlashRedHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudGetFlashRedHearts},
    {{0x1102F005, ApiDomain::Hud, "PlayerHUD", "SetFlashRedHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudSetFlashRedHearts},
    {{0x1102F006, ApiDomain::Hud, "PlayerHUD", "GetFlashSoulHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudGetFlashSoulHearts},
    {{0x1102F007, ApiDomain::Hud, "PlayerHUD", "SetFlashSoulHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudSetFlashSoulHearts},
    {{0x1102F008, ApiDomain::Hud, "PlayerHUD", "GetFlashGoldHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudGetFlashGoldHearts},
    {{0x1102F009, ApiDomain::Hud, "PlayerHUD", "SetFlashGoldHearts",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     PlayerHudSetFlashGoldHearts},
};

constexpr auto kApiCount = sizeof(kApis) / sizeof(kApis[0]);
static_assert(kApiCount == 52);

int Initialize(lua_State* state) {
    luaL_getmetatable(state, kPlayerHudMetatable);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        return luaL_error(
            state,
            "PlayerHUD prerequisites unavailable: register the callback batch first");
    }
    const auto attached =
        AttachOwnerMethods(state, kPlayerHudOwner, nullptr, 0);
    lua_pop(state, 1);
    if (attached != 9) {
        return luaL_error(
            state, "PlayerHUD batch API owner was not fully registered");
    }
    return 0;
}

}  // namespace

constinit const RepentogonBatch kPlayerBatch{
    "player",
    kApis,
    kApiCount,
    nullptr,
    0,
    nullptr,
    0,
    Initialize,
    nullptr,
    nullptr,
};

const RepentogonBatch& PlayerBatch() noexcept { return kPlayerBatch; }

#if !defined(__SWITCH__)
void SetRepentogonPlayerBatchNativeTestBindings(
    RepentogonPlayerBatchNativeTestBindings value) noexcept {
    g_TestBindings = value;
}
#endif

}  // namespace isaac::runtime
