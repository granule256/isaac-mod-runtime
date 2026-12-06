#include "interfaces/lua/repentogon_history_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/api_descriptor.hpp"
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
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
#include <limits>

namespace isaac::runtime {
namespace {

constexpr char kHistoryMetatable[] = "IsaacRuntime.History";
constexpr char kHistoryItemMetatable[] = "IsaacRuntime.HistoryItem";
constexpr char kHistoryOwner[] = "History";
constexpr char kHistoryItemOwner[] = "HistoryItem";
constexpr char kPlayerOwner[] = "EntityPlayer";
constexpr ApiVersion kVersion{1, 0};

// Entity_Player::RemoveCollectibleByHistoryIndex @ 0x2dc9e8 forms
// Entity_Player + 0x24d0 before forwarding the embedded History.
constexpr std::uintptr_t kEntityPlayerHistoryOffset = 0x24d0;
constexpr std::size_t kHistoryWritableSize = 0x19;

// History::HistoryItem @ 0x399b80/0x399bbc and the 28-byte stride used by
// History::HasCollectible, HasTrinket, and RemoveHistoryItemByIndex.
struct HistoryItemValue {
    std::int32_t time;
    std::uint8_t isTrinket;
    std::uint8_t padding[3];
    std::int32_t itemID;
    std::int32_t levelStage;
    std::int32_t stageType;
    std::int32_t roomType;
    std::int32_t itemPoolType;
};
static_assert(sizeof(HistoryItemValue) == 0x1c);
static_assert(offsetof(HistoryItemValue, time) == 0x00);
static_assert(offsetof(HistoryItemValue, isTrinket) == 0x04);
static_assert(offsetof(HistoryItemValue, itemID) == 0x08);
static_assert(offsetof(HistoryItemValue, levelStage) == 0x0c);
static_assert(offsetof(HistoryItemValue, stageType) == 0x10);
static_assert(offsetof(HistoryItemValue, roomType) == 0x14);
static_assert(offsetof(HistoryItemValue, itemPoolType) == 0x18);

constexpr int kTrinketIdMask = 0x7fff;

constexpr std::array<std::uint8_t, 16> kRemoveGuard = {
    0xFD, 0x7B, 0xBD, 0xA9, 0xF6, 0x57, 0x01, 0xA9,
    0xFD, 0x03, 0x00, 0x91, 0xF4, 0x4F, 0x02, 0xA9,
};
constexpr api100_native::Entry kRemoveEntry{0x399740, kRemoveGuard.data()};
api100_native::Cache g_RemoveCache{};

struct HistoryHandle {
    std::uintptr_t player;
    std::uintptr_t history;
    std::uintptr_t module;
    LuaRuntime::EntityLifetimeToken* lifetime;
};

struct HistorySpan {
    std::uintptr_t begin{};
    std::size_t count{};
    std::size_t bytes{};
};

using RemoveHistoryItemByIndex = bool (*)(void*, int);

#if !defined(__SWITCH__)
RepentogonHistoryNativeTestBindings g_TestBindings{};
#endif

void RequireGameThread(lua_State* state, const char* api) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "%s requires the game thread", api);
    }
}

int ReadOnlyValue(lua_State* state) {
    return luaL_error(state, "History values have no writable fields");
}

void RegisterClass(lua_State* state, const char* name, const char* metatable,
                   const char* owner) {
    luaL_newmetatable(state, metatable);
    const int meta = lua_gettop(state);
    lua_pushstring(state, name);
    lua_setfield(state, meta, "__name");
    lua_pushcfunction(state, NativeClassMethodIndex);
    lua_setfield(state, meta, "__index");
    lua_pushcfunction(state, ReadOnlyValue);
    lua_setfield(state, meta, "__newindex");
    lua_getfield(state, meta, "__methods");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, meta, "__methods");
    }
    static_cast<void>(AttachRepentogonOwnerMethods(state, owner));
    lua_pop(state, 1);
    PublishNativeClass(state, name, metatable);
    lua_pop(state, 1);
}

HistoryHandle* RequireHistory(lua_State* state) {
    auto* handle = static_cast<HistoryHandle*>(
        luaL_checkudata(state, 1, kHistoryMetatable));
    if (lua_rawlen(state, 1) != sizeof(HistoryHandle)) {
        luaL_error(state, "History receiver is unavailable");
        return nullptr;
    }
    lua_getuservalue(state, 1);
    const bool tokenHeld =
        lua_type(state, -1) == LUA_TUSERDATA &&
        lua_touserdata(state, -1) == handle->lifetime &&
        lua_rawlen(state, -1) == sizeof(LuaRuntime::EntityLifetimeToken);
    lua_pop(state, 1);
    if (handle->lifetime == nullptr || !tokenHeld) {
        luaL_error(state, "History owner token is unavailable");
        return nullptr;
    }
    if (!EntityLifetimeAlive(handle->lifetime)) {
        luaL_error(state, "History owner is no longer available");
        return nullptr;
    }
    const auto module = LuaRuntime::EngineModuleBase();
    if (module == 0 || handle->module != module) {
        luaL_error(state, "History belongs to a different engine module");
        return nullptr;
    }
    if (handle->player == 0 ||
        handle->player > UINTPTR_MAX - kEntityPlayerHistoryOffset ||
        handle->history != handle->player + kEntityPlayerHistoryOffset) {
        luaL_error(state, "History reference is unavailable");
        return nullptr;
    }
    return handle;
}

HistorySpan ReadHistorySpan(lua_State* state, const HistoryHandle& handle) {
    std::array<std::uintptr_t, 3> header{};
    if (!engine_memory::ReadAt(handle.history, &header,
                               engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "History vector header is unavailable");
        return {};
    }
    const auto begin = header[0];
    const auto end = header[1];
    const auto capacity = header[2];
    if (begin == 0) {
        if (end == 0 && capacity == 0) return {};
        luaL_error(state, "History vector span is invalid");
        return {};
    }
    if (end < begin || capacity < end ||
        (begin & (alignof(HistoryItemValue) - 1)) != 0 ||
        (end & (alignof(HistoryItemValue) - 1)) != 0 ||
        (capacity & (alignof(HistoryItemValue) - 1)) != 0 ||
        (end - begin) % sizeof(HistoryItemValue) != 0 ||
        (capacity - begin) % sizeof(HistoryItemValue) != 0) {
        luaL_error(state, "History vector span is invalid");
        return {};
    }
    const auto byteSpan = end - begin;
    if (byteSpan > std::numeric_limits<std::size_t>::max()) {
        luaL_error(state, "History vector span is too large");
        return {};
    }
    const auto bytes = static_cast<std::size_t>(byteSpan);
    const auto count = bytes / sizeof(HistoryItemValue);
    if (count >= static_cast<std::size_t>(
                     std::numeric_limits<lua_Integer>::max())) {
        luaL_error(state, "History vector contains too many items");
        return {};
    }
    if (bytes != 0 &&
        !engine_memory::EngineMemoryReadable(begin, bytes)) {
        luaL_error(state, "History vector is not readable");
        return {};
    }
    return {begin, count, bytes};
}

HistoryItemValue ReadHistoryItem(lua_State* state, const HistorySpan& span,
                                 std::size_t index) {
    HistoryItemValue value{};
    const auto address =
        span.begin + index * sizeof(HistoryItemValue);
    if (!engine_memory::ReadAt(address, &value,
                               engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "HistoryItem value is unavailable");
    }
    return value;
}

void PushHistoryItem(lua_State* state, const HistoryItemValue& value) {
    auto* item = static_cast<HistoryItemValue*>(
        lua_newuserdata(state, sizeof(HistoryItemValue)));
    *item = value;
    luaL_getmetatable(state, kHistoryItemMetatable);
    lua_setmetatable(state, -2);
}

HistoryItemValue* RequireHistoryItem(lua_State* state) {
    auto* item = static_cast<HistoryItemValue*>(
        luaL_checkudata(state, 1, kHistoryItemMetatable));
    if (lua_rawlen(state, 1) != sizeof(HistoryItemValue)) {
        luaL_error(state, "HistoryItem receiver is unavailable");
        return nullptr;
    }
    return item;
}

bool AddFilterId(lua_State* state, int filter, int id) {
    lua_pushinteger(state, id);
    lua_rawget(state, filter);
    const bool exists = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (exists) return false;
    lua_pushinteger(state, id);
    lua_pushboolean(state, 1);
    lua_rawset(state, filter);
    return true;
}

std::size_t BuildFilter(lua_State* state, int filter, bool trinkets) {
    std::size_t count = 0;
    if (lua_istable(state, 2)) {
        lua_pushnil(state);
        while (lua_next(state, 2) != 0) {
            if (lua_isinteger(state, -1)) {
                const int raw =
                    static_cast<int>(lua_tointeger(state, -1));
                if (AddFilterId(state, filter, raw)) ++count;
                if (trinkets &&
                    AddFilterId(state, filter, raw & kTrinketIdMask)) {
                    ++count;
                }
            }
            lua_pop(state, 1);
        }
    } else if (!lua_isnoneornil(state, 2)) {
        int id = static_cast<int>(luaL_checkinteger(state, 2));
        if (trinkets) id &= kTrinketIdMask;
        if (AddFilterId(state, filter, id)) ++count;
    }
    return count;
}

bool FilterContains(lua_State* state, int filter, int id) {
    lua_pushinteger(state, id);
    lua_rawget(state, filter);
    const bool found = !lua_isnil(state, -1);
    lua_pop(state, 1);
    return found;
}

int SearchHistory(lua_State* state, bool trinkets) {
    RequireGameThread(state, trinkets ? "History.SearchTrinkets"
                                      : "History.SearchCollectibles");
    const auto* handle = RequireHistory(state);
    if (handle == nullptr) return 0;
    const auto span = ReadHistorySpan(state, *handle);
    luaL_checkstack(state, 8, "History search");

    const int filter = lua_gettop(state) + 1;
    lua_newtable(state);
    const auto filterCount = BuildFilter(state, filter, trinkets);

    const int results = lua_gettop(state) + 1;
    lua_newtable(state);
    std::size_t resultCount = 0;
    for (std::size_t index = 0; index < span.count; ++index) {
        const auto item = ReadHistoryItem(state, span, index);
        int id = item.itemID;
        if (item.isTrinket != 0) id &= kTrinketIdMask;
        if ((item.isTrinket != 0) == trinkets &&
            (filterCount == 0 ||
             FilterContains(state, filter, id))) {
            PushHistoryItem(state, item);
            ++resultCount;
            lua_rawseti(state, results,
                        static_cast<lua_Integer>(resultCount));
        }
    }
    lua_remove(state, filter);
    return 1;
}

int PlayerGetHistory(lua_State* state) {
    RequireGameThread(state, "EntityPlayer.GetHistory");
    const auto player =
        ResolveEngineReceiver(state, FieldReceipt::EntityPlayer, 1);
    if (player == 0 ||
        player > UINTPTR_MAX - kEntityPlayerHistoryOffset) {
        return luaL_error(state, "EntityPlayer reference is no longer available");
    }
    const auto history = player + kEntityPlayerHistoryOffset;
    if (!engine_memory::EngineMemoryReadable(history, kHistoryWritableSize)) {
        return luaL_error(state, "History is unavailable");
    }
    luaL_checkstack(state, 4, "EntityPlayer.GetHistory");

    auto* lifetime = PushEntityLifetimeToken(state, player);
    const int token = lua_gettop(state);
    auto* handle = static_cast<HistoryHandle*>(
        lua_newuserdata(state, sizeof(HistoryHandle)));
    *handle = {player, history, LuaRuntime::EngineModuleBase(), lifetime};
    luaL_getmetatable(state, kHistoryMetatable);
    lua_setmetatable(state, -2);
    lua_pushvalue(state, token);
    lua_setuservalue(state, -2);
    lua_remove(state, token);
    return 1;
}

int HistoryRemoveHistoryItemByIndex(lua_State* state) {
    RequireGameThread(state, "History.RemoveHistoryItemByIndex");
    const auto* handle = RequireHistory(state);
    if (handle == nullptr) return 0;
    const int index = static_cast<int>(luaL_checkinteger(state, 2));

    // The Switch entry checks only count > index. A negative index underflows
    // before the vector begin, so reject it here as the PC method effectively
    // never reaches that case.
    if (index < 0) {
        lua_pushboolean(state, 0);
        return 1;
    }

    const auto span = ReadHistorySpan(state, *handle);
    if (!engine_memory::EngineMemoryWritable(handle->history,
                                             kHistoryWritableSize) ||
        (span.bytes != 0 &&
         !engine_memory::EngineMemoryWritable(span.begin, span.bytes))) {
        return luaL_error(state, "History vector is not writable");
    }

    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.removeHistoryItemByIndex == nullptr) {
        return luaL_error(state,
                          "History RemoveHistoryItemByIndex binding is unavailable");
    }
    host = engine_call::AddressOfFunction(
        g_TestBindings.removeHistoryItemByIndex);
#endif
    const auto method =
        api100_native::Resolve(state, kRemoveEntry, g_RemoveCache, host);
    lua_pushboolean(
        state, engine_call::AsFunction<RemoveHistoryItemByIndex>(method)(
                   engine_memory::AsObject(handle->history), index));
    return 1;
}

int HistoryGetCollectiblesHistory(lua_State* state) {
    RequireGameThread(state, "History.GetCollectiblesHistory");
    const auto* handle = RequireHistory(state);
    if (handle == nullptr) return 0;
    const auto span = ReadHistorySpan(state, *handle);
    luaL_checkstack(state, 4, "History.GetCollectiblesHistory");
    lua_newtable(state);
    const int results = lua_gettop(state);
    std::size_t resultCount = 0;
    for (std::size_t index = 0; index < span.count; ++index) {
        PushHistoryItem(state, ReadHistoryItem(state, span, index));
        ++resultCount;
        lua_rawseti(state, results, static_cast<lua_Integer>(resultCount));
    }
    return 1;
}

int HistorySearchCollectibles(lua_State* state) {
    return SearchHistory(state, false);
}

int HistorySearchTrinkets(lua_State* state) {
    return SearchHistory(state, true);
}

int HistoryItemGetTime(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushinteger(state, item->time);
    return 1;
}

int HistoryItemGetItemID(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushinteger(state, item->itemID);
    return 1;
}

int HistoryItemGetLevelStage(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushinteger(state, item->levelStage);
    return 1;
}

int HistoryItemGetStageType(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushinteger(state, item->stageType);
    return 1;
}

int HistoryItemGetRoomType(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushinteger(state, item->roomType);
    return 1;
}

int HistoryItemGetItemPoolType(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushinteger(state, item->itemPoolType);
    return 1;
}

int HistoryItemIsTrinket(lua_State* state) {
    const auto* item = RequireHistoryItem(state);
    if (item == nullptr) return 0;
    lua_pushboolean(state, item->isTrinket != 0);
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
    MakeApi(0x0E035000, kPlayerOwner, "GetHistory", PlayerGetHistory),
    MakeApi(0x0E035001, kHistoryOwner, "RemoveHistoryItemByIndex",
            HistoryRemoveHistoryItemByIndex),
    MakeApi(0x0E035002, kHistoryOwner, "GetCollectiblesHistory",
            HistoryGetCollectiblesHistory),
    MakeApi(0x0E035003, kHistoryOwner, "SearchCollectibles",
            HistorySearchCollectibles),
    MakeApi(0x0E035004, kHistoryOwner, "SearchTrinkets",
            HistorySearchTrinkets),
    MakeApi(0x0E035005, kHistoryItemOwner, "GetTime", HistoryItemGetTime),
    MakeApi(0x0E035006, kHistoryItemOwner, "GetItemID",
            HistoryItemGetItemID),
    MakeApi(0x0E035007, kHistoryItemOwner, "GetLevelStage",
            HistoryItemGetLevelStage),
    MakeApi(0x0E035008, kHistoryItemOwner, "GetStageType",
            HistoryItemGetStageType),
    MakeApi(0x0E035009, kHistoryItemOwner, "GetRoomType",
            HistoryItemGetRoomType),
    MakeApi(0x0E03500A, kHistoryItemOwner, "GetItemPoolType",
            HistoryItemGetItemPoolType),
    MakeApi(0x0E03500B, kHistoryItemOwner, "IsTrinket",
            HistoryItemIsTrinket),
};
static_assert(std::size(kApis) == 12);

void RegisterPlayerMethod(lua_State* state) {
    luaL_getmetatable(state, LuaRuntime::kEntityPlayerMetatable);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        luaL_error(state, "EntityPlayer metatable is unavailable");
        return;
    }
    const int meta = lua_gettop(state);
    lua_getfield(state, meta, "__methods");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 2);
        luaL_error(state, "EntityPlayer methods are unavailable");
        return;
    }
    static_cast<void>(AttachRepentogonOwnerMethods(state, kPlayerOwner));
    lua_pop(state, 2);
}

} // namespace

int RegisterRepentogonHistoryApi(lua_State* state) {
    if (state == nullptr) return 0;
    RegisterPlayerMethod(state);
    RegisterClass(state, "History", kHistoryMetatable, kHistoryOwner);
    RegisterClass(state, "HistoryItem", kHistoryItemMetatable,
                  kHistoryItemOwner);
    return 0;
}

constinit const RepentogonBatch kRepentogonHistoryBatch{
    .name = "history",
    .apis = kApis,
    .apiCount = std::size(kApis),
    .initialize = RegisterRepentogonHistoryApi,
};

#if !defined(__SWITCH__)
void SetRepentogonHistoryNativeTestBindings(
    RepentogonHistoryNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    g_RemoveCache = {};
}
#endif

} // namespace isaac::runtime
