#include "interfaces/lua/repentogon_batch_challenge.hpp"

#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <cstdint>
#include <cstring>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

namespace abi = repentogon_batch_challenge;

constexpr std::size_t kMaximumCollectionSize = 65536;
constexpr std::size_t kMaximumNameSize = 4096;

struct ChallengeParamHandle {
    std::uintptr_t params{};
    std::uintptr_t moduleBase{};
};

static_assert(abi::kChallengeParamSize == 0x00F0);
static_assert(abi::kChallengeParamCollectibleTwinList + sizeof(abi::NativeVector) <=
              abi::kChallengeParamSize);
static_assert(abi::kGameChallenge == kGameChallengeOffset);
static_assert(abi::kManagerChallengeParamStride == abi::kChallengeParamSize);

void RequireGameThread(lua_State* state, const char* api) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "%s requires the game thread", api);
    }
}

void RequireNoArguments(lua_State* state, const char* api) {
    if (lua_gettop(state) != 1) {
        luaL_error(state, "%s accepts no arguments", api);
    }
}

std::uintptr_t CurrentGame() noexcept {
    std::uintptr_t ownerSlot{};
    std::uintptr_t game{};
    const auto slot = LuaRuntime::GameOwnerSlot();
    if (!slot ||
        !engine_memory::ReadAt(slot, &ownerSlot,
                               engine_memory::EngineMemoryReadable) ||
        !ownerSlot ||
        !engine_memory::ReadAt(ownerSlot, &game,
                               engine_memory::EngineMemoryReadable)) {
        return 0;
    }
    return game;
}

std::uintptr_t CurrentManager() noexcept {
    const auto base = LuaRuntime::EngineModuleBase();
    if (!base || base > UINTPTR_MAX - kGameManagerGlobalSlotOffset) {
        return 0;
    }
    std::uintptr_t ownerSlot{};
    std::uintptr_t manager{};
    if (!engine_memory::ReadAt(base + kGameManagerGlobalSlotOffset, &ownerSlot,
                               engine_memory::EngineMemoryReadable) ||
        !ownerSlot ||
        !engine_memory::ReadAt(ownerSlot, &manager,
                               engine_memory::EngineMemoryReadable)) {
        return 0;
    }
    return manager;
}

template <class T>
T Read(lua_State* state, std::uintptr_t object, std::size_t offset,
       const char* field) {
    T value{};
    if (!engine_memory::ReadField(object, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "%s is unavailable", field);
    }
    return value;
}

abi::NativeVector ReadVector(lua_State* state, std::uintptr_t object,
                             std::size_t offset, const char* field) {
    const auto vector =
        Read<abi::NativeVector>(state, object, offset, field);
    const auto begin = engine_memory::AddressOf(vector.begin);
    const auto end = engine_memory::AddressOf(vector.end);
    const auto capacity = engine_memory::AddressOf(vector.capacity);
    if ((begin == 0) != (end == 0) || end < begin || capacity < end ||
        (end - begin) % sizeof(std::int32_t) != 0 ||
        (end - begin) / sizeof(std::int32_t) > kMaximumCollectionSize ||
        (end != begin &&
         !engine_memory::EngineMemoryReadable(begin, end - begin))) {
        luaL_error(state, "%s is invalid", field);
    }
    return vector;
}

bool RangeContains(std::uintptr_t params, std::uintptr_t manager) noexcept {
    if (!manager ||
        manager > UINTPTR_MAX - abi::kManagerChallengeParams) {
        return false;
    }
    abi::NativeVector vector{};
    if (!engine_memory::ReadField(
            manager, abi::kManagerChallengeParams, &vector,
            engine_memory::EngineMemoryReadable)) {
        return false;
    }
    const auto begin = engine_memory::AddressOf(vector.begin);
    const auto end = engine_memory::AddressOf(vector.end);
    const auto capacity = engine_memory::AddressOf(vector.capacity);
    if (!begin || !end || end < begin || capacity < end ||
        (end - begin) % abi::kManagerChallengeParamStride != 0) {
        return false;
    }
    const auto count =
        (end - begin) / abi::kManagerChallengeParamStride;
    if (count > kMaximumCollectionSize) {
        return false;
    }
    return params >= begin && params < end &&
           (params - begin) % abi::kManagerChallengeParamStride == 0;
}

bool IsDailyParams(std::uintptr_t params, std::uintptr_t manager) noexcept {
    if (!manager) {
        return false;
    }
    const auto daily = manager + abi::kManagerDailyChallenge +
                       abi::kDailyChallengeParams;
    const bool noOverflow =
        manager <= UINTPTR_MAX - abi::kManagerDailyChallenge -
                        abi::kDailyChallengeParams;
    return noOverflow && params == daily;
}

bool IsEmbeddedParams(std::uintptr_t params, std::uintptr_t game) noexcept {
    if (!game ||
        game > UINTPTR_MAX - abi::kGameEmbeddedChallengeParamsFlag ||
        game > UINTPTR_MAX - abi::kGameEmbeddedChallengeParams) {
        return false;
    }
    std::uint32_t present{};
    return engine_memory::ReadField(
               game, abi::kGameEmbeddedChallengeParamsFlag, &present,
               engine_memory::EngineMemoryReadable) &&
           present != 0 &&
           params == game + abi::kGameEmbeddedChallengeParams;
}

ChallengeParamHandle* CheckHandle(lua_State* state) {
    auto* handle = static_cast<ChallengeParamHandle*>(
        luaL_checkudata(state, 1, kRepentogonChallengeParamMetatable));
    if (lua_rawlen(state, 1) != sizeof(*handle)) {
        luaL_error(state, "invalid ChallengeParam reference");
    }
    const auto base = LuaRuntime::EngineModuleBase();
    const auto game = CurrentGame();
    const auto manager = CurrentManager();
    if (!base || handle->moduleBase != base || !handle->params ||
        handle->params & (alignof(std::uintptr_t) - 1) ||
        !engine_memory::EngineMemoryReadable(
            handle->params, abi::kChallengeParamSize) ||
        (!RangeContains(handle->params, manager) &&
         !IsDailyParams(handle->params, manager) &&
         !IsEmbeddedParams(handle->params, game))) {
        luaL_error(state, "ChallengeParam owner is no longer available");
    }
    return handle;
}

int PushHandle(lua_State* state, std::uintptr_t params) {
    if (!params ||
        !engine_memory::EngineMemoryReadable(params, abi::kChallengeParamSize)) {
        return luaL_error(state, "ChallengeParam is unavailable");
    }
    auto* handle = static_cast<ChallengeParamHandle*>(
        lua_newuserdata(state, sizeof(ChallengeParamHandle)));
    *handle = {params, LuaRuntime::EngineModuleBase()};
    luaL_getmetatable(state, kRepentogonChallengeParamMetatable);
    if (!lua_istable(state, -1)) {
        luaL_error(state, "ChallengeParam metatable is unavailable");
    }
    lua_setmetatable(state, -2);
    return 1;
}

void PushValues(lua_State* state, const abi::NativeVector& vector,
                const char* field) {
    const auto begin = engine_memory::AddressOf(vector.begin);
    const auto end = engine_memory::AddressOf(vector.end);
    if ((begin == 0) != (end == 0) || end < begin ||
        (end - begin) % sizeof(std::int32_t) != 0) {
        luaL_error(state, "%s is invalid", field);
    }
    const auto count = (end - begin) / sizeof(std::int32_t);
    lua_createtable(state, static_cast<int>(count), 0);
    for (std::size_t index = 0; index < count; ++index) {
        std::int32_t value{};
        if (!engine_memory::ReadField(
                begin + index * sizeof(std::int32_t), 0, &value,
                engine_memory::EngineMemoryReadable)) {
            luaL_error(state, "%s is unavailable", field);
        }
        lua_pushinteger(state, value);
        lua_rawseti(state, -2, static_cast<lua_Integer>(index + 1));
    }
}

void PushList(lua_State* state, const ChallengeParamHandle& handle,
              std::size_t offset, const char* field) {
    const auto vector =
        ReadVector(state, handle.params, offset, field);
    PushValues(state, vector, field);
}

void PushName(lua_State* state, const ChallengeParamHandle& handle) {
    const auto string = Read<abi::NativeString>(
        state, handle.params, abi::kChallengeParamName,
        "ChallengeParam name");
    const bool isLong = (string.words[0] & 1U) != 0;
    if (!isLong) {
        const auto length = (string.words[0] & 0xFFU) >> 1U;
        if (length >= sizeof(string)) {
            luaL_error(state, "ChallengeParam name is invalid");
        }
        std::array<char, sizeof(string)> bytes{};
        if (length &&
            !engine_memory::ReadField(
                handle.params, abi::kChallengeParamName, bytes.data(),
                engine_memory::EngineMemoryReadable)) {
            luaL_error(state, "ChallengeParam name is unavailable");
        }
        lua_pushlstring(state, bytes.data() + 1, length);
        return;
    }
    const auto capacity = string.words[0] >> 1U;
    const auto length = string.words[1];
    const auto data = string.words[2];
    if (capacity < length || length > kMaximumNameSize || !data ||
        !engine_memory::EngineMemoryReadable(
            data, static_cast<std::size_t>(length))) {
        luaL_error(state, "ChallengeParam name is invalid");
    }
    lua_pushlstring(state, reinterpret_cast<const char*>(data),
                    static_cast<std::size_t>(length));
}

void PushRoomFilter(lua_State* state, const ChallengeParamHandle& handle) {
    const auto tree = Read<abi::NativeTree>(
        state, handle.params, abi::kChallengeParamRoomFilter,
        "ChallengeParam room filter");
    if (tree.size > kMaximumCollectionSize) {
        luaL_error(state, "ChallengeParam room filter is too large");
    }
    lua_createtable(state, static_cast<int>(tree.size), 0);
    if (tree.size == 0) {
        return;
    }
    const auto endNode =
        handle.params + abi::kChallengeParamRoomFilter + 8;
    auto node = engine_memory::AddressOf(tree.beginNode);
    if (!node || !tree.endNodeLeft) {
        luaL_error(state, "ChallengeParam room filter is invalid");
    }
    std::size_t hops{};
    for (std::size_t index = 0; index < tree.size; ++index) {
        if (!node || node == endNode) {
            luaL_error(state, "ChallengeParam room filter is invalid");
        }
        const auto entry = Read<abi::NativeTreeNode>(
            state, node, 0, "ChallengeParam room filter node");
        lua_pushinteger(state, entry.value);
        lua_rawseti(state, -2, static_cast<lua_Integer>(index + 1));

        auto next = engine_memory::AddressOf(entry.right);
        if (next) {
            auto child = next;
            while (child) {
                const auto childEntry = Read<abi::NativeTreeNode>(
                    state, child, 0,
                    "ChallengeParam room filter child");
                const auto left = engine_memory::AddressOf(childEntry.left);
                if (!left) {
                    next = child;
                    break;
                }
                child = left;
                if (++hops > tree.size * 3 + 3) {
                    luaL_error(state,
                               "ChallengeParam room filter contains a cycle");
                }
            }
        } else {
            auto cursor = node;
            next = engine_memory::AddressOf(entry.parent);
            while (next && next != endNode) {
                const auto parent = Read<abi::NativeTreeNode>(
                    state, next, 0,
                    "ChallengeParam room filter parent");
                if (engine_memory::AddressOf(parent.right) != cursor) {
                    break;
                }
                cursor = next;
                next = engine_memory::AddressOf(parent.parent);
                if (++hops > tree.size * 3 + 3) {
                    luaL_error(state,
                               "ChallengeParam room filter contains a cycle");
                }
            }
        }
        if (index + 1 < tree.size) {
            if (!next || next == endNode) {
                luaL_error(state,
                           "ChallengeParam room filter ended early");
            }
            node = next;
        } else if (next && next != endNode) {
            luaL_error(state,
                       "ChallengeParam room filter contains extra nodes");
        }
    }
}

template <std::size_t Offset, class T>
int IntegerField(lua_State* state, const char* api) {
    RequireGameThread(state, api);
    auto* handle = CheckHandle(state);
    RequireNoArguments(state, api);
    lua_pushinteger(
        state, static_cast<lua_Integer>(
                   Read<T>(state, handle->params, Offset, api)));
    return 1;
}

template <std::size_t Offset>
int FloatField(lua_State* state, const char* api) {
    RequireGameThread(state, api);
    auto* handle = CheckHandle(state);
    RequireNoArguments(state, api);
    lua_pushnumber(
        state, Read<float>(state, handle->params, Offset, api));
    return 1;
}

template <std::size_t Offset>
int BooleanField(lua_State* state, const char* api, bool equalsOne = false) {
    RequireGameThread(state, api);
    auto* handle = CheckHandle(state);
    RequireNoArguments(state, api);
    const auto value =
        Read<std::uint8_t>(state, handle->params, Offset, api);
    lua_pushboolean(state, equalsOne ? value == 1 : value != 0);
    return 1;
}

template <std::size_t Offset>
int ListField(lua_State* state, const char* api) {
    RequireGameThread(state, api);
    auto* handle = CheckHandle(state);
    RequireNoArguments(state, api);
    PushList(state, *handle, Offset, api);
    return 1;
}

void AttachGameMethod(lua_State* state) {
    luaL_getmetatable(state, LuaRuntime::kGameMetatable);
    if (!lua_istable(state, -1)) {
        luaL_error(state, "Game metatable is unavailable");
    }
    lua_getfield(state, -1, "__index");
    if (!lua_iscfunction(state, -1)) {
        luaL_error(state, "Game method index is unavailable");
    }
    if (!lua_getupvalue(state, -1, 1) || !lua_istable(state, -1)) {
        luaL_error(state, "Game method table is unavailable");
    }
    lua_pushcfunction(state, RepentogonGameGetChallengeParams);
    lua_setfield(state, -2, "GetChallengeParams");
    lua_pop(state, 3);
}

void PublishChallengeParamClass(lua_State* state) {
    const bool created =
        luaL_newmetatable(state, kRepentogonChallengeParamMetatable) != 0;
    const int metatable = lua_gettop(state);
    if (created) {
        lua_newtable(state);
        lua_setfield(state, metatable, "__methods");
        lua_pushcfunction(state, NativeClassMethodIndex);
        lua_setfield(state, metatable, "__index");
    }
    lua_getfield(state, metatable, "__methods");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, metatable, "__methods");
    }
    for (const auto& registration : kRepentogonChallengeRegistrations) {
        if (std::strcmp(registration.owner, "ChallengeParam") == 0) {
            lua_pushcfunction(state, registration.handler);
            lua_setfield(state, -2, registration.name);
        }
    }
    lua_pop(state, 1);
    PublishNativeClass(state, "ChallengeParam",
                       kRepentogonChallengeParamMetatable);
    lua_pop(state, 1);
}

void PublishDailyChallenge(lua_State* state) {
    lua_getglobal(state, kRepentogonDailyChallengeOwner);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
    }
    lua_pushcfunction(state, RepentogonDailyChallengeGetChallengeParams);
    lua_setfield(state, -2, "GetChallengeParams");
    lua_setglobal(state, kRepentogonDailyChallengeOwner);
}

}  // namespace

int RepentogonGameGetChallengeParams(lua_State* state) {
    RequireGameThread(state, "Game:GetChallengeParams");
    if (lua_gettop(state) != 1) {
        return luaL_error(state,
                          "Game:GetChallengeParams accepts no arguments");
    }
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    const auto game =
        ResolveEngineReceiver(state, FieldReceipt::Level, 1);
    if (!game) {
        return luaL_error(state, "Game reference is no longer available");
    }
    const auto present = Read<std::uint32_t>(
        state, game, abi::kGameEmbeddedChallengeParamsFlag,
        "Game embedded ChallengeParam");
    if (present != 0) {
        return PushHandle(state, game + abi::kGameEmbeddedChallengeParams);
    }
    const auto challenge =
        Read<std::int32_t>(state, game, abi::kGameChallenge,
                           "Game challenge");
    if (challenge < 0) {
        return luaL_error(state, "Game challenge is invalid");
    }
    const auto manager = CurrentManager();
    if (!manager) {
        return luaL_error(state, "Manager is unavailable");
    }
    const auto vector = ReadVector(
        state, manager, abi::kManagerChallengeParams,
        "Manager ChallengeParam vector");
    const auto begin = engine_memory::AddressOf(vector.begin);
    const auto end = engine_memory::AddressOf(vector.end);
    const auto index = static_cast<std::uintptr_t>(challenge);
    if (!begin || index >= (end - begin) /
                              abi::kManagerChallengeParamStride) {
        return luaL_error(state, "ChallengeParam is unavailable");
    }
    return PushHandle(state, begin + index *
                                   abi::kManagerChallengeParamStride);
}

int RepentogonDailyChallengeGetChallengeParams(lua_State* state) {
    RequireGameThread(state, "DailyChallenge.GetChallengeParams");
    if (lua_gettop(state) != 0) {
        return luaL_error(
            state, "DailyChallenge.GetChallengeParams accepts no arguments");
    }
    const auto manager = CurrentManager();
    if (!manager) {
        return luaL_error(state, "Manager is unavailable");
    }
    return PushHandle(state,
                      manager + abi::kManagerDailyChallenge +
                          abi::kDailyChallengeParams);
}

int RepentogonChallengeParamGetName(lua_State* state) {
    RequireGameThread(state, "ChallengeParam:GetName");
    auto* handle = CheckHandle(state);
    RequireNoArguments(state, "ChallengeParam:GetName");
    PushName(state, *handle);
    return 1;
}

int RepentogonChallengeParamGetRoomFilter(lua_State* state) {
    RequireGameThread(state, "ChallengeParam:GetRoomFilter");
    auto* handle = CheckHandle(state);
    RequireNoArguments(state, "ChallengeParam:GetRoomFilter");
    PushRoomFilter(state, *handle);
    return 1;
}

int RepentogonChallengeParamGetCollectibleList(lua_State* state) {
    return ListField<abi::kChallengeParamCollectibleList>(
        state, "ChallengeParam:GetCollectibleList");
}

int RepentogonChallengeParamGetTrinketList(lua_State* state) {
    return ListField<abi::kChallengeParamTrinketList>(
        state, "ChallengeParam:GetTrinketList");
}

int RepentogonChallengeParamGetStartingPill(lua_State* state) {
    return IntegerField<abi::kChallengeParamStartingPill, std::int32_t>(
        state, "ChallengeParam:GetStartingPill");
}

int RepentogonChallengeParamGetStartingCard(lua_State* state) {
    return IntegerField<abi::kChallengeParamStartingCard, std::int32_t>(
        state, "ChallengeParam:GetStartingCard");
}

int RepentogonChallengeParamGetEndStage(lua_State* state) {
    return IntegerField<abi::kChallengeParamEndStage, std::int32_t>(
        state, "ChallengeParam:GetEndStage");
}

int RepentogonChallengeParamGetPlayerType(lua_State* state) {
    return IntegerField<abi::kChallengeParamPlayerType, std::int32_t>(
        state, "ChallengeParam:GetPlayerType");
}

int RepentogonChallengeParamGetAchievementList(lua_State* state) {
    return ListField<abi::kChallengeParamAchievementList>(
        state, "ChallengeParam:GetAchievementList");
}

int RepentogonChallengeParamGetSoulHearts(lua_State* state) {
    return IntegerField<abi::kChallengeParamSoulHearts, std::int32_t>(
        state, "ChallengeParam:GetSoulHearts");
}

int RepentogonChallengeParamGetBlackHearts(lua_State* state) {
    return IntegerField<abi::kChallengeParamBlackHearts, std::int32_t>(
        state, "ChallengeParam:GetBlackHearts");
}

int RepentogonChallengeParamGetHearts(lua_State* state) {
    return IntegerField<abi::kChallengeParamHearts, std::int32_t>(
        state, "ChallengeParam:GetHearts");
}

int RepentogonChallengeParamGetMaxHearts(lua_State* state) {
    return IntegerField<abi::kChallengeParamMaxHearts, std::int32_t>(
        state, "ChallengeParam:GetMaxHearts");
}

int RepentogonChallengeParamGetCoins(lua_State* state) {
    return IntegerField<abi::kChallengeParamCoins, std::int32_t>(
        state, "ChallengeParam:GetCoins");
}

int RepentogonChallengeParamGetAddDamage(lua_State* state) {
    return FloatField<abi::kChallengeParamAddDamage>(
        state, "ChallengeParam:GetAddDamage");
}

int RepentogonChallengeParamCanShoot(lua_State* state) {
    return BooleanField<abi::kChallengeParamCanShoot>(
        state, "ChallengeParam:CanShoot");
}

int RepentogonChallengeParamIsAltPath(lua_State* state) {
    return BooleanField<abi::kChallengeParamAltPath>(
        state, "ChallengeParam:IsAltPath", true);
}

int RepentogonChallengeParamGetDifficulty(lua_State* state) {
    return IntegerField<abi::kChallengeParamDifficulty, std::int32_t>(
        state, "ChallengeParam:GetDifficulty");
}

int RepentogonChallengeParamIsMegaSatanRun(lua_State* state) {
    return BooleanField<abi::kChallengeParamMegaSatan>(
        state, "ChallengeParam:IsMegaSatanRun");
}

int RepentogonChallengeParamGetMinFireRate(lua_State* state) {
    return FloatField<abi::kChallengeParamMinFireRate>(
        state, "ChallengeParam:GetMinFireRate");
}

int RepentogonChallengeParamIsMaxDamageEnabled(lua_State* state) {
    return BooleanField<abi::kChallengeParamMaxDamage>(
        state, "ChallengeParam:IsMaxDamageEnabled");
}

int RepentogonChallengeParamIsMinShotSpeedEnabled(lua_State* state) {
    return BooleanField<abi::kChallengeParamMinShotSpeed>(
        state, "ChallengeParam:IsMinShotSpeedEnabled");
}

int RepentogonChallengeParamIsBigRangeEnabled(lua_State* state) {
    return BooleanField<abi::kChallengeParamBigRange>(
        state, "ChallengeParam:IsBigRangeEnabled");
}

int RepentogonChallengeParamGetCurse(lua_State* state) {
    return IntegerField<abi::kChallengeParamGetCurse, std::int32_t>(
        state, "ChallengeParam:GetCurse");
}

int RepentogonChallengeParamGetCurseFilter(lua_State* state) {
    return IntegerField<abi::kChallengeParamCurseFilter, std::int32_t>(
        state, "ChallengeParam:GetCurseFilter");
}

int RepentogonChallengeParamIsSecretPath(lua_State* state) {
    return BooleanField<abi::kChallengeParamSecretPath>(
        state, "ChallengeParam:IsSecretPath");
}

int RepentogonChallengeParamGetCollectibleTwinList(lua_State* state) {
    return ListField<abi::kChallengeParamCollectibleTwinList>(
        state, "ChallengeParam:GetCollectibleTwinList");
}

int RegisterRepentogonBatchChallenge(lua_State* state) noexcept {
    if (!state) {
        return 0;
    }
    const int top = lua_gettop(state);
    PublishChallengeParamClass(state);
    AttachGameMethod(state);
    PublishDailyChallenge(state);
    lua_settop(state, top);
    return 0;
}

}  // namespace isaac::runtime
