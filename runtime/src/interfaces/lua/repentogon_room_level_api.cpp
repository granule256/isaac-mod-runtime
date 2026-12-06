#include "interfaces/lua/repentogon_room_level_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/api_descriptor.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"

extern "C" {
#include <lauxlib.h>
}

#include <array>
#include <cstddef>
#include <cstdint>

namespace isaac::runtime {
namespace {

constexpr char kRoomOwner[] = "Room";
constexpr char kLevelOwner[] = "Level";
constexpr ApiVersion kVersion{1, 0};

constexpr std::array<std::uint8_t, 16> kTriggerOutputGuard = {
    0xFD, 0x7B, 0xBC, 0xA9, 0xF7, 0x0B, 0x00, 0xF9,
    0xFD, 0x03, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9,
};
constexpr std::array<std::uint8_t, 16> kGetShopItemPriceGuard = {
    0xFF, 0xC3, 0x01, 0xD1, 0xFD, 0x7B, 0x02, 0xA9,
    0xFD, 0x83, 0x00, 0x91, 0xFA, 0x67, 0x03, 0xA9,
};
constexpr std::array<std::uint8_t, 16> kTriggerRestockGuard = {
    0xFD, 0x7B, 0xBD, 0xA9, 0xF5, 0x0B, 0x00, 0xF9,
    0xFD, 0x03, 0x00, 0x91, 0xF4, 0x4F, 0x02, 0xA9,
};
constexpr std::array<std::uint8_t, 16> kSaveStateGuard = {
    0xFF, 0xC3, 0x05, 0xD1, 0xFD, 0x7B, 0x11, 0xA9,
    0xFD, 0x43, 0x04, 0x91, 0xFC, 0x6F, 0x12, 0xA9,
};
constexpr std::array<std::uint8_t, 16> kIsStageAvailableGuard = {
    0xFD, 0x7B, 0xBC, 0xA9, 0xF8, 0x5F, 0x01, 0xA9,
    0xFD, 0x03, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9,
};
constexpr std::array<std::uint8_t, 16> kCanSpawnDoorOutlineGuard = {
    0xFF, 0x43, 0x02, 0xD1, 0xFD, 0x7B, 0x06, 0xA9,
    0xFD, 0x83, 0x01, 0x91, 0xF6, 0x57, 0x07, 0xA9,
};

constexpr api100_native::Entry kTriggerOutputEntry{
    0x46CD18, kTriggerOutputGuard.data()};
constexpr api100_native::Entry kGetShopItemPriceEntry{
    0x4865B0, kGetShopItemPriceGuard.data()};
constexpr api100_native::Entry kTriggerRestockEntry{
    0x486E48, kTriggerRestockGuard.data()};
constexpr api100_native::Entry kSaveStateEntry{
    0x456370, kSaveStateGuard.data()};
constexpr api100_native::Entry kIsStageAvailableEntry{
    0x3E7B60, kIsStageAvailableGuard.data()};
constexpr api100_native::Entry kCanSpawnDoorOutlineEntry{
    0x3E8D78, kCanSpawnDoorOutlineGuard.data()};

api100_native::Cache g_TriggerOutputCache{};
api100_native::Cache g_GetShopItemPriceCache{};
api100_native::Cache g_TriggerRestockCache{};
api100_native::Cache g_SaveStateCache{};
api100_native::Cache g_IsStageAvailableCache{};
api100_native::Cache g_CanSpawnDoorOutlineCache{};

using TriggerOutput = void (*)(void*, std::uint32_t);
using GetShopItemPrice = int (*)(void*, std::uint32_t, std::uint32_t, int);
using TriggerRestock = void (*)(void*, int, int);
using SaveState = void (*)(void*);
using IsStageAvailable = bool (*)(void*, int, int);
using CanSpawnDoorOutline = bool (*)(void*, int, std::uint32_t);

#if !defined(__SWITCH__)
RepentogonRoomLevelNativeTestBindings g_TestBindings{};
#endif

void RequireGameThread(lua_State* state, const char* api) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "%s requires the game thread", api);
    }
}

std::uintptr_t RoomReceiver(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kRoomMetatable);
    const auto room = ResolveEngineReceiver(state, FieldReceipt::Room, 1);
    if (room == 0) {
        luaL_error(state, "Room reference is no longer available");
    }
    return room;
}

std::uintptr_t LevelReceiver(lua_State* state) {
    const auto level = ResolveEngineReceiver(state, FieldReceipt::Level, 1);
    if (level == 0) {
        luaL_error(state, "Level reference is no longer available");
    }
    return level;
}

std::uintptr_t ResolveRoomEntry(lua_State* state,
                                const api100_native::Entry& entry,
                                api100_native::Cache& cache,
                                std::uintptr_t host) {
    return api100_native::Resolve(state, entry, cache, host);
}

int RoomTriggerOutput(lua_State* state) {
    RequireGameThread(state, "Room.TriggerOutput");
    const auto room = RoomReceiver(state);
    const auto output =
        static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
    if (output > 9) return luaL_argerror(state, 2, "Invalid output index");

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.triggerOutput == nullptr) {
        return luaL_error(state, "Room TriggerOutput binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.triggerOutput);
#endif
    const auto method = ResolveRoomEntry(
        state, kTriggerOutputEntry, g_TriggerOutputCache, host);
    engine_call::AsFunction<TriggerOutput>(method)(
        engine_memory::AsObject(room), output);
    return 0;
}

int RoomGetShopItemPrice(lua_State* state) {
    RequireGameThread(state, "Room.GetShopItemPrice");
    const auto room = RoomReceiver(state);
    const auto variant =
        static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
    const auto subtype =
        static_cast<std::uint32_t>(luaL_checkinteger(state, 3));
    const int shopItemID = static_cast<int>(luaL_checkinteger(state, 4));

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.getShopItemPrice == nullptr) {
        return luaL_error(state,
                          "Room GetShopItemPrice binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.getShopItemPrice);
#endif
    const auto method = ResolveRoomEntry(
        state, kGetShopItemPriceEntry, g_GetShopItemPriceCache, host);
    lua_pushinteger(
        state, engine_call::AsFunction<GetShopItemPrice>(method)(
                   engine_memory::AsObject(room), variant, subtype,
                   shopItemID));
    return 1;
}

int RoomTriggerRestock(lua_State* state) {
    RequireGameThread(state, "Room.TriggerRestock");
    const auto room = RoomReceiver(state);
    const int gridIndex = static_cast<int>(luaL_checkinteger(state, 2));
    const int shopIndex = static_cast<int>(luaL_checkinteger(state, 3));

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.triggerRestock == nullptr) {
        return luaL_error(state, "Room TriggerRestock binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.triggerRestock);
#endif
    const auto method = ResolveRoomEntry(
        state, kTriggerRestockEntry, g_TriggerRestockCache, host);
    engine_call::AsFunction<TriggerRestock>(method)(
        engine_memory::AsObject(room), gridIndex, shopIndex);
    return 0;
}

int RoomSaveState(lua_State* state) {
    RequireGameThread(state, "Room.SaveState");
    const auto room = RoomReceiver(state);

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.saveState == nullptr) {
        return luaL_error(state, "Room SaveState binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.saveState);
#endif
    const auto method =
        ResolveRoomEntry(state, kSaveStateEntry, g_SaveStateCache, host);
    engine_call::AsFunction<SaveState>(method)(
        engine_memory::AsObject(room));
    return 0;
}

int LevelIsStageAvailable(lua_State* state) {
    RequireGameThread(state, "Level.IsStageAvailable");
    const auto level = LevelReceiver(state);
    const int stage = static_cast<int>(luaL_checkinteger(state, 2));
    const int stageType = static_cast<int>(luaL_checkinteger(state, 3));

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.isStageAvailable == nullptr) {
        return luaL_error(state,
                          "Level IsStageAvailable binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.isStageAvailable);
#endif
    const auto method = ResolveRoomEntry(
        state, kIsStageAvailableEntry, g_IsStageAvailableCache, host);
    // The upstream page incorrectly says void; its registered Lua body pushes
    // the native boolean.
    lua_pushboolean(
        state, engine_call::AsFunction<IsStageAvailable>(method)(
                   engine_memory::AsObject(level), stage, stageType));
    return 1;
}

int LevelCanSpawnDoorOutline(lua_State* state) {
    RequireGameThread(state, "Level.CanSpawnDoorOutline");
    const auto level = LevelReceiver(state);
    const int roomIndex = static_cast<int>(luaL_checkinteger(state, 2));
    const auto doorSlot =
        static_cast<std::uint32_t>(luaL_checkinteger(state, 3));
    // DoorSlot has eight valid values. Rejecting invalid enum input before
    // native avoids the unsigned shift/index path on Switch.
    if (doorSlot > 7) return luaL_argerror(state, 3, "Invalid DoorSlot");

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.canSpawnDoorOutline == nullptr) {
        return luaL_error(
            state, "Level CanSpawnDoorOutline binding is unavailable");
    }
    host = engine_call::AddressOfFunction(
        g_TestBindings.canSpawnDoorOutline);
#endif
    const auto method = ResolveRoomEntry(
        state, kCanSpawnDoorOutlineEntry, g_CanSpawnDoorOutlineCache, host);
    lua_pushboolean(
        state, engine_call::AsFunction<CanSpawnDoorOutline>(method)(
                   engine_memory::AsObject(level), roomIndex, doorSlot));
    return 1;
}

constexpr RepentogonApiBinding MakeApi(std::uint32_t id, const char* owner,
                                       const char* name,
                                       lua_CFunction handler) {
    return {{id, ApiDomain::Isaac, owner, name, kVersion, 0,
             ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
            handler, nullptr, nullptr, false};
}

constexpr RepentogonApiBinding kApis[] = {
    MakeApi(0x0E036000, kRoomOwner, "TriggerOutput", RoomTriggerOutput),
    MakeApi(0x0E036001, kRoomOwner, "GetShopItemPrice",
            RoomGetShopItemPrice),
    MakeApi(0x0E036002, kRoomOwner, "TriggerRestock", RoomTriggerRestock),
    MakeApi(0x0E036003, kRoomOwner, "SaveState", RoomSaveState),
    MakeApi(0x0E036004, kLevelOwner, "IsStageAvailable",
            LevelIsStageAvailable),
    MakeApi(0x0E036005, kLevelOwner, "CanSpawnDoorOutline",
            LevelCanSpawnDoorOutline),
};
static_assert(std::size(kApis) == 6);

} // namespace

constinit const RepentogonBatch kRepentogonRoomLevelBatch{
    .name = "room-level",
    .apis = kApis,
    .apiCount = std::size(kApis),
};

#if !defined(__SWITCH__)
void SetRepentogonRoomLevelNativeTestBindings(
    RepentogonRoomLevelNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    g_TriggerOutputCache = {};
    g_GetShopItemPriceCache = {};
    g_TriggerRestockCache = {};
    g_SaveStateCache = {};
    g_IsStageAvailableCache = {};
    g_CanSpawnDoorOutlineCache = {};
}
#endif

} // namespace isaac::runtime
