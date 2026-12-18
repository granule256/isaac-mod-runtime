#include "interfaces/lua/repentogon_room_config_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/api500_world.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "lua_runtime.hpp"
#include "mod_room_guards.hpp"

#include <array>
#include <cstdint>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

// `_ZN15IsaacRepentance10RoomConfig7GetRoomENS0_6eStageENS_9eRoomTypeEjNS0_5eModeE`
// on build 91C73FDD575061318D68886316AFEAC72388B2AB.
constexpr std::uintptr_t kGetRoomOffset = 0x49340c;
constexpr std::array<std::uint8_t, 16> kGetRoomGuard = {
    0xfd, 0x7b, 0xbc, 0xa9, 0xf7, 0x0b, 0x00, 0xf9,
    0xfd, 0x03, 0x00, 0x91, 0xf6, 0x57, 0x02, 0xa9,
};
constexpr std::uint32_t kStageCount = 37;
api100_native::Cache g_GetRoomCache{};

#if !defined(__SWITCH__)
RepentogonRoomConfigNativeTestBindings g_Host{};
#endif

std::uintptr_t CurrentReceiver(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "RoomConfig native access requires the game thread");
    }

    const auto slot = LuaRuntime::GameOwnerSlot();
    std::uintptr_t ownerSlot{};
    std::uintptr_t game{};
    if (slot == 0 ||
        !engine_memory::ReadAt(slot, &ownerSlot,
                               engine_memory::EngineMemoryReadable) ||
        ownerSlot == 0 ||
        !engine_memory::ReadAt(ownerSlot, &game,
                               engine_memory::EngineMemoryReadable) ||
        game == 0) {
        luaL_error(state, "Game is unavailable");
    }
    if (game > UINTPTR_MAX - mod_rooms::kGameRoomConfigOffset) {
        luaL_error(state, "RoomConfig is unavailable");
    }
    const auto receiver = game + mod_rooms::kGameRoomConfigOffset;
    // The native RoomConfig object starts at Game+0x21b78. Check the prefix
    // before handing its address back to the engine.
    if (!engine_memory::EngineMemoryReadable(receiver, 0x68)) {
        luaL_error(state, "RoomConfig is unavailable");
    }
    return receiver;
}

}  // namespace

int RepentogonRoomConfigGetRoomByStageTypeAndVariant(lua_State* state) {
    const int argumentCount = lua_gettop(state);
    if (argumentCount < 3) {
        return luaL_error(state, "Expected three parameters, got %d",
                          argumentCount);
    }

    const auto receiver = CurrentReceiver(state);
    const auto stage = static_cast<std::int32_t>(luaL_checkinteger(state, 1));
    if (stage < 0 || static_cast<std::uint32_t>(stage) >= kStageCount) {
        return luaL_error(
            state,
            "StageID must be between 0 and 36 (both inclusive), got %d",
            stage);
    }
    const auto type = static_cast<std::int32_t>(luaL_checkinteger(state, 2));
    if (type < 1 || type > 29) {
        return luaL_error(
            state, "Type must be between 1 and 29 (both inclusive), got %d",
            type);
    }
    const auto variant =
        static_cast<std::int32_t>(luaL_checkinteger(state, 3));
    auto mode = static_cast<std::int32_t>(luaL_optinteger(state, 4, -1));
    if (mode < -2 || mode > 1) {
        mode = -1;
    }

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_Host.getRoom) {
        return luaL_error(state,
                          "RoomConfig native host binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_Host.getRoom);
#endif
    using GetRoom = void* (*)(void*, std::uint32_t, std::uint32_t,
                              std::uint32_t, std::int32_t);
    const auto getRoom = engine_call::AsFunction<GetRoom>(
        api100_native::Resolve(state, {kGetRoomOffset, kGetRoomGuard.data()},
                               g_GetRoomCache, host));
    auto* room = getRoom(engine_memory::AsObject(receiver),
                         static_cast<std::uint32_t>(stage),
                         static_cast<std::uint32_t>(type),
                         static_cast<std::uint32_t>(variant), mode);
    if (!room) {
        lua_pushnil(state);
        return 1;
    }
    PushApi500RoomConfig(state, engine_memory::AddressOf(room), 0);
    return 1;
}

int RepentogonRoomConfigGetRandomRoom(lua_State* state) {
    const auto receiver = CurrentReceiver(state);
    const auto seed = static_cast<std::uint32_t>(luaL_checkinteger(state, 1));
    luaL_checktype(state, 2, LUA_TBOOLEAN);
    const auto stage = luaL_checkinteger(state, 3), type = luaL_checkinteger(state, 4);
    const auto shape = luaL_optinteger(state, 5, 13);
    auto first = luaL_optinteger(state, 6, 0), last = luaL_optinteger(state, 7, -1);
    auto low = luaL_optinteger(state, 8, 0);
    const auto high = luaL_optinteger(state, 9, 10), mask = luaL_optinteger(state, 10, 0);
    const auto subtype = luaL_optinteger(state, 11, -1), mode = luaL_optinteger(state, 12, -1);
    if (first < 0) first = 0;
    if (last < 0) last = -1;
    if (low < 0) low = 0;
    if (stage < 0 || stage >= kStageCount || (stage >= 18 && stage <= 26) ||
        type < 1 || type > 29 || shape < 1 || shape > 13 || (last >= 0 && last < first) ||
        high < low || mask < 0 || subtype < -1 || mode < -1 || mode > 1)
        return luaL_error(state, "Invalid random room parameters");
    // The Switch ABI passes the 8-door bitset by const reference.
    const std::uint64_t doors = mask & 255;
    static constexpr std::uint8_t guard[] = {
        0xff,0x83,0x04,0xd1,0xeb,0x2b,0x0a,0x6d,0xe9,0x23,0x0b,0x6d,0xfd,0x7b,0x0c,0xa9};
    static api100_native::Cache cache{};
    using RandomRoom = void*(*)(void*, unsigned, bool, int, int, int, unsigned, unsigned,
                                int, int, const std::uint64_t*, unsigned, int);
    const auto get = engine_call::AsFunction<RandomRoom>(
        api100_native::Resolve(state, {0x493618,guard}, cache, 0));
    void* room = get(engine_memory::AsObject(receiver), seed, lua_toboolean(state,2),
                     stage,type,shape,first,last,low,high,&doors,subtype,mode);
    if (room) PushApi500RoomConfig(state, engine_memory::AddressOf(room), 0);
    else lua_pushnil(state);
    return 1;
}

int RegisterRepentogonRoomConfigApi(lua_State* state) {
    if (!state) {
        return 0;
    }
    lua_getglobal(state, "RoomConfig");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
    }
    static_cast<void>(AttachOwnerMethods(state, "RoomConfig", nullptr, 0));
    lua_pushvalue(state, -1);
    lua_setglobal(state, "RoomConfigHolder");
    lua_setglobal(state, "RoomConfig");
    return 0;
}

#if !defined(__SWITCH__)
void SetRepentogonRoomConfigNativeTestBindings(
    RepentogonRoomConfigNativeTestBindings bindings) noexcept {
    g_Host = bindings;
}
#endif

}  // namespace isaac::runtime
