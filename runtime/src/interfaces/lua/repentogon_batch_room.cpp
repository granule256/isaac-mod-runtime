#include "interfaces/lua/repentogon_batch_room.hpp"

#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api500_config.hpp"
#include "interfaces/lua/api500_world.hpp"
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/engine_method_api.hpp"
#include "interfaces/lua/object_identity_registry.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/repentogon_generator_api.hpp"
#include "interfaces/lua/repentogon_room_config_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "mod_room_guards.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

constexpr std::uint32_t kStageCount = 37;
constexpr std::uint32_t kRoomModeCount = 2;
constexpr std::uintptr_t kRoomConfigStageStride = 0x100;
constexpr std::uintptr_t kRoomSetStride = 0x48;
constexpr std::uintptr_t kRoomSetArrayOffset = 0x68;
constexpr std::uintptr_t kRoomSetConfigsBeginOffset = 0x18;
constexpr std::uintptr_t kRoomSetConfigCountOffset = 0x20;
constexpr std::uintptr_t kRoomSetLoadedOffset = 0x40;
constexpr std::uintptr_t kRoomConfigRoomStride = 0x80;
constexpr std::uint32_t kMaximumRoomConfigRoomCount = 0x10000;

// Switch RoomConfig::Stage layout is fixed by RoomConfig::Stage::operator=
// @ 0x4929BC and the destructor @ 0x48F01C:
//   id +0x0, displayName +0x8, playerSpot +0x20, bossSpot +0x38,
//   suffix +0x50, RoomSet[2] +0x68/+0xB0, music/backdrop +0xF8/+0xFC.
// RoomConfig::Stage::GetRoomSet @ 0x48E6E4 independently proves the
// 0x48-byte RoomSet stride and the +0x68 base.
constexpr std::uintptr_t kStageIdOffset = 0x00;
constexpr std::uintptr_t kStageDisplayNameOffset = 0x08;
constexpr std::uintptr_t kStagePlayerSpotOffset = 0x20;
constexpr std::uintptr_t kStageBossSpotOffset = 0x38;
constexpr std::uintptr_t kStageSuffixOffset = 0x50;
constexpr std::uintptr_t kStageMusicOffset = 0xF8;
constexpr std::uintptr_t kStageBackdropOffset = 0xFC;

constexpr std::uintptr_t kRoomSetFilepathOffset = 0x00;

// BossPool::CommitLevelBlacklist @ 0x301CC and StoreGameState @ 0x30D4C
// address both libc++ vector<bool> instances at +0xA68 and +0xA80, with
// bit counts at +0xA70 and +0xA88.
constexpr std::uintptr_t kBossPoolRemovedBeginOffset = 0xA68;
constexpr std::uintptr_t kBossPoolRemovedSizeOffset = 0xA70;
constexpr std::uintptr_t kBossPoolBlacklistBeginOffset = 0xA80;
constexpr std::uintptr_t kBossPoolBlacklistSizeOffset = 0xA88;
constexpr std::uint32_t kMaximumBossBits = 0x10000;

// GameState::write_Room @ 0x368688 serializes descriptor +0x70.
// Room::TriggerBossDeath @ 0x46A808 reads it to seed an RNG and overwrites it
// with RNG::Next() @ 0x46A81C.
constexpr std::uintptr_t kRoomDescriptorBossDeathSeedOffset = 0x70;

struct StageHandle {
    std::uintptr_t stage;
    std::uintptr_t roomConfig;
    std::uint32_t index;
    std::uint32_t padding;
    std::uintptr_t moduleBase;
};

struct SetHandle {
    StageHandle stage;
    std::uint32_t mode;
    std::uint32_t padding;
};

static_assert(sizeof(StageHandle) == 32);
static_assert(sizeof(SetHandle) == 40);

constexpr RepentogonBatchRoomHandler kHandlers[] = {
    {"RoomConfig", "GetStage", &RepentogonRoomConfigGetStage},
    {"RoomConfigStage", "GetBackdrop",
     &RepentogonRoomConfigStageGetBackdrop},
    {"RoomConfigStage", "SetBackdrop",
     &RepentogonRoomConfigStageSetBackdrop},
    {"RoomConfigStage", "GetMusic", &RepentogonRoomConfigStageGetMusic},
    {"RoomConfigStage", "SetMusic", &RepentogonRoomConfigStageSetMusic},
    {"RoomConfigStage", "GetRoomSet", &RepentogonRoomConfigStageGetRoomSet},
    {"RoomConfigStage", "GetID", &RepentogonRoomConfigStageGetID},
    {"RoomConfigStage", "GetDisplayName",
     &RepentogonRoomConfigStageGetDisplayName},
    {"RoomConfigStage", "SetDisplayName",
     &RepentogonRoomConfigStageSetDisplayName},
    {"RoomConfigStage", "GetPlayerSpot",
     &RepentogonRoomConfigStageGetPlayerSpot},
    {"RoomConfigStage", "SetPlayerSpot",
     &RepentogonRoomConfigStageSetPlayerSpot},
    {"RoomConfigStage", "GetBossSpot",
     &RepentogonRoomConfigStageGetBossSpot},
    {"RoomConfigStage", "SetBossSpot",
     &RepentogonRoomConfigStageSetBossSpot},
    {"RoomConfigStage", "GetSuffix", &RepentogonRoomConfigStageGetSuffix},
    {"RoomConfigStage", "SetSuffix", &RepentogonRoomConfigStageSetSuffix},
    {"RoomConfigStage", "GetXMLName",
     &RepentogonRoomConfigStageGetXMLName},
    {"RoomConfigStage", "SetXMLName",
     &RepentogonRoomConfigStageSetXMLName},
    {"RoomConfigStage", "IsLoaded", &RepentogonRoomConfigStageIsLoaded},
    {"RoomConfigSet", "Get", &RepentogonRoomConfigSetGet},
    {"RoomConfigSet", "Size", &RepentogonRoomConfigSetGetSize},
    {"RoomConfigSet", "__len", &RepentogonRoomConfigSetLen},
    {"BossPoolManager", "GetPool", &RepentogonBossPoolManagerGetPool},
    {"BossPoolManager", "GetRemovedBosses",
     &RepentogonBossPoolManagerGetRemovedBosses},
    {"BossPoolManager", "GetLevelBlacklist",
     &RepentogonBossPoolManagerGetLevelBlacklist},
    {"BossPoolManager", "GetRemovedSpecialBosses",
     &RepentogonBossPoolManagerGetRemovedSpecialBosses},
    {"RoomDescriptor", "BossDeathSeed",
     &RepentogonRoomDescriptorBossDeathSeed},
};

static_assert(sizeof(kHandlers) / sizeof(kHandlers[0]) ==
              kRepentogonBatchRoomMemberCount);

std::uintptr_t TryCurrentGame() noexcept {
    if (!LuaRuntime::IsOnGameThread()) return 0;
    const auto slot = LuaRuntime::GameOwnerSlot();
    std::uintptr_t owner = 0;
    std::uintptr_t game = 0;
    if (slot == 0 ||
        !engine_memory::ReadAt(slot, &owner,
                               engine_memory::EngineMemoryReadable) ||
        owner == 0 ||
        !engine_memory::ReadAt(owner, &game,
                               engine_memory::EngineMemoryReadable)) {
        return 0;
    }
    return game;
}

std::uintptr_t TryCurrentRoomConfig() noexcept {
    const auto game = TryCurrentGame();
    if (game == 0 ||
        game > UINTPTR_MAX - mod_rooms::kGameRoomConfigOffset) {
        return 0;
    }
    const auto roomConfig = game + mod_rooms::kGameRoomConfigOffset;
    constexpr std::uintptr_t size =
        kStageCount * kRoomConfigStageStride;
    return engine_memory::EngineMemoryReadable(roomConfig, size)
               ? roomConfig
               : 0;
}

std::uintptr_t RequireCurrentRoomConfig(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "RoomConfig access requires the game thread");
    }
    const auto roomConfig = TryCurrentRoomConfig();
    if (roomConfig == 0) {
        luaL_error(state, "RoomConfig owner is unavailable");
    }
    return roomConfig;
}

std::uintptr_t TryStage(const StageHandle& handle) noexcept {
    if (handle.index >= kStageCount || handle.moduleBase == 0 ||
        handle.moduleBase != LuaRuntime::EngineModuleBase() ||
        handle.roomConfig == 0 || handle.roomConfig != TryCurrentRoomConfig() ||
        handle.roomConfig >
            UINTPTR_MAX - handle.index * kRoomConfigStageStride) {
        return 0;
    }
    const auto expected =
        handle.roomConfig +
        static_cast<std::uintptr_t>(handle.index) * kRoomConfigStageStride;
    if (handle.stage != expected ||
        !engine_memory::EngineMemoryReadable(handle.stage,
                                             kRoomConfigStageStride)) {
        return 0;
    }
    return handle.stage;
}

StageHandle* CheckStage(lua_State* state, int index) {
    auto* handle = static_cast<StageHandle*>(
        luaL_testudata(state, index, kRoomConfigStageMetatable));
    if (handle == nullptr || lua_rawlen(state, index) != sizeof(StageHandle) ||
        TryStage(*handle) == 0) {
        luaL_error(state, "RoomConfigStage owner or module is unavailable");
    }
    return handle;
}

std::uintptr_t StageIdentity(lua_State* state, int index) noexcept {
    if (index == 0 || lua_rawlen(state, index) != sizeof(StageHandle)) {
        return 0;
    }
    const auto* handle = static_cast<const StageHandle*>(
        luaL_testudata(state, index, kRoomConfigStageMetatable));
    return handle ? TryStage(*handle) : 0;
}

std::uintptr_t SetAddress(const SetHandle& handle) noexcept {
    const auto stage = TryStage(handle.stage);
    if (stage == 0 || handle.mode >= kRoomModeCount ||
        stage > UINTPTR_MAX - kRoomSetArrayOffset -
                    handle.mode * kRoomSetStride) {
        return 0;
    }
    const auto set =
        stage + kRoomSetArrayOffset +
        static_cast<std::uintptr_t>(handle.mode) * kRoomSetStride;
    return engine_memory::EngineMemoryReadable(set, kRoomSetStride) ? set : 0;
}

SetHandle* CheckSet(lua_State* state, int index) {
    auto* handle = static_cast<SetHandle*>(
        luaL_testudata(state, index, kRoomConfigSetMetatable));
    if (handle == nullptr || lua_rawlen(state, index) != sizeof(SetHandle) ||
        SetAddress(*handle) == 0) {
        luaL_error(state, "RoomConfigSet owner or module is unavailable");
    }
    return handle;
}

std::uintptr_t SetIdentity(lua_State* state, int index) noexcept {
    if (index == 0 || lua_rawlen(state, index) != sizeof(SetHandle)) {
        return 0;
    }
    const auto* handle = static_cast<const SetHandle*>(
        luaL_testudata(state, index, kRoomConfigSetMetatable));
    return handle ? SetAddress(*handle) : 0;
}

template <class T>
T Read(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
       const char* message) {
    T value{};
    if (object == 0 ||
        !engine_memory::ReadField(object, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "%s", message);
    }
    return value;
}

template <class T>
void Write(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
           T value, const char* message) {
    if (object == 0 ||
        !engine_memory::WriteField(object, offset, value,
                                   engine_memory::EngineMemoryWritable)) {
        luaL_error(state, "%s", message);
    }
}

void PushMethod(lua_State* state, const char* name, lua_CFunction handler) {
    lua_pushcfunction(state, handler);
    lua_setfield(state, -2, name);
}

void PushStage(lua_State* state, std::uintptr_t roomConfig,
               std::uint32_t index) {
    auto* handle =
        static_cast<StageHandle*>(lua_newuserdata(state, sizeof(StageHandle)));
    *handle = {roomConfig + static_cast<std::uintptr_t>(index) *
                               kRoomConfigStageStride,
               roomConfig, index, 0, LuaRuntime::EngineModuleBase()};
    if (luaL_getmetatable(state, kRoomConfigStageMetatable) != LUA_TTABLE) {
        luaL_error(state, "RoomConfigStage metatable is unavailable");
    }
    lua_setmetatable(state, -2);
}

void PushSet(lua_State* state, const StageHandle& stage, std::uint32_t mode) {
    auto* handle =
        static_cast<SetHandle*>(lua_newuserdata(state, sizeof(SetHandle)));
    *handle = {stage, mode, 0};
    if (luaL_getmetatable(state, kRoomConfigSetMetatable) != LUA_TTABLE) {
        luaL_error(state, "RoomConfigSet metatable is unavailable");
    }
    lua_setmetatable(state, -2);
}

void PushStageString(lua_State* state, std::uintptr_t stage,
                     std::uintptr_t offset) {
    static_cast<void>(Api500PushConfigString(state, stage + offset));
}

void AssignStringValue(lua_State* state, std::uintptr_t address,
                       const std::string& value) {
    lua_pushlstring(state, value.data(), value.size());
    Api500AssignConfigString(state, address);
    lua_pop(state, 1);
}

void AssignStringArgument(lua_State* state, std::uintptr_t address) {
    std::size_t length = 0;
    const char* text = luaL_checklstring(state, 2, &length);
    AssignStringValue(state, address, std::string(text, length));
}

std::uint32_t ReadSetCount(lua_State* state, std::uintptr_t set) {
    const auto count =
        Read<std::uint32_t>(state, set, kRoomSetConfigCountOffset,
                            "RoomConfigSet count is unavailable");
    if (count > kMaximumRoomConfigRoomCount) {
        luaL_error(state, "RoomConfigSet count is invalid");
    }
    return count;
}

std::uintptr_t ReadSetConfigs(lua_State* state, std::uintptr_t set,
                              std::uint32_t count) {
    if (count == 0) return 0;
    const auto begin =
        Read<std::uintptr_t>(state, set, kRoomSetConfigsBeginOffset,
                             "RoomConfigSet storage is unavailable");
    if (begin == 0 ||
        !engine_memory::EngineMemoryReadable(
            begin, static_cast<std::uintptr_t>(count) *
                       kRoomConfigRoomStride)) {
        luaL_error(state, "RoomConfigSet storage is invalid");
    }
    return begin;
}

int PushBossPoolBitVector(lua_State* state, std::uintptr_t pool,
                          std::uintptr_t beginOffset,
                          std::uintptr_t sizeOffset) {
    const auto size64 =
        Read<std::uint64_t>(state, pool, sizeOffset,
                            "BossPool bit vector size is unavailable");
    if (size64 > kMaximumBossBits) {
        luaL_error(state, "BossPool bit vector size is invalid");
    }
    const auto size = static_cast<std::uint32_t>(size64);
    const auto words = (static_cast<std::uint64_t>(size) + 63U) / 64U;
    const auto begin =
        words == 0
            ? std::uintptr_t{0}
            : Read<std::uintptr_t>(state, pool, beginOffset,
                                   "BossPool bit vector storage is unavailable");
    if (words != 0 &&
        !engine_memory::EngineMemoryReadable(
            begin, static_cast<std::uintptr_t>(words) * sizeof(std::uint64_t))) {
        luaL_error(state, "BossPool bit vector storage is invalid");
    }

    const auto count = size > 0 ? size - 1 : 0;
    lua_createtable(state, static_cast<int>(count), 0);
    for (std::uint32_t index = 1; index < size; ++index) {
        std::uint64_t word = 0;
        if (!engine_memory::ReadAt(
                begin + static_cast<std::uintptr_t>(index / 64U) *
                            sizeof(std::uint64_t),
                &word, engine_memory::EngineMemoryReadable)) {
            luaL_error(state, "BossPool bit vector word is unavailable");
        }
        lua_pushboolean(state, (word & (std::uint64_t{1} << (index % 64U))) != 0);
        lua_rawseti(state, -2, static_cast<lua_Integer>(index));
    }
    return 1;
}

int StageIndex(lua_State* state) {
    static_cast<void>(CheckStage(state, 1));
    return NativeClassMethodIndex(state);
}

int SetIndex(lua_State* state) {
    auto* handle = CheckSet(state, 1);
    const char* key = lua_tostring(state, 2);
    if (key != nullptr && std::strcmp(key, "Size") == 0) {
        const auto set = SetAddress(*handle);
        lua_pushinteger(state, ReadSetCount(state, set));
        return 1;
    }
    return NativeClassMethodIndex(state);
}

int RoomDescriptorIndexWithBatch(lua_State* state) {
    const char* key = lua_tostring(state, 2);
    if (key != nullptr && std::strcmp(key, "BossDeathSeed") == 0) {
        return RepentogonRoomDescriptorBossDeathSeed(state);
    }
    lua_pushvalue(state, lua_upvalueindex(1));
    lua_pushvalue(state, 1);
    lua_pushvalue(state, 2);
    lua_call(state, 2, 1);
    return 1;
}

void InstallRoomDescriptorProperty(lua_State* state) {
    if (luaL_getmetatable(state, LuaRuntime::kRoomDescriptorMetatable) !=
        LUA_TTABLE) {
        luaL_error(state, "RoomDescriptor metatable is unavailable");
    }
    if (lua_getfield(state, -1, "__index") != LUA_TFUNCTION) {
        luaL_error(state, "RoomDescriptor __index is unavailable");
    }
    if (!lua_iscfunction(state, -1) ||
        lua_tocfunction(state, -1) != &RoomDescriptorIndexWithBatch) {
        lua_pushcclosure(state, &RoomDescriptorIndexWithBatch, 1);
        lua_setfield(state, -2, "__index");
    } else {
        lua_pop(state, 1);
    }
    lua_pop(state, 1);
}

}  // namespace

const RepentogonBatchRoomHandler* RepentogonBatchRoomHandlers() noexcept {
    return kHandlers;
}

std::size_t RepentogonBatchRoomHandlerCount() noexcept {
    return sizeof(kHandlers) / sizeof(kHandlers[0]);
}

int RepentogonRoomConfigGetStage(lua_State* state) {
    const auto roomConfig = RequireCurrentRoomConfig(state);
    const auto stage = luaL_checkinteger(state, 1);
    if (stage < 0 || static_cast<std::uint64_t>(stage) >= kStageCount) {
        return luaL_error(
            state, "StageID must be between 0 and 36 (both inclusive), got %d",
            static_cast<int>(stage));
    }
    PushStage(state, roomConfig, static_cast<std::uint32_t>(stage));
    return 1;
}

int RepentogonRoomConfigStageGetBackdrop(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    lua_pushinteger(
        state,
        Read<std::int32_t>(state, handle->stage, kStageBackdropOffset,
                           "RoomConfigStage backdrop is unavailable"));
    return 1;
}

int RepentogonRoomConfigStageSetBackdrop(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    Write<std::int32_t>(
        state, handle->stage, kStageBackdropOffset,
        static_cast<std::int32_t>(luaL_checkinteger(state, 2)),
        "RoomConfigStage backdrop is not writable");
    return 0;
}

int RepentogonRoomConfigStageGetMusic(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    lua_pushinteger(
        state,
        Read<std::int32_t>(state, handle->stage, kStageMusicOffset,
                           "RoomConfigStage music is unavailable"));
    return 1;
}

int RepentogonRoomConfigStageSetMusic(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    const auto music = luaL_checkinteger(state, 2);
    if (CheckMusicId(music) == MusicIdVerdict::Invalid) {
        return luaL_error(state, "Invalid music ID %d", music);
    }
    Write<std::int32_t>(state, handle->stage, kStageMusicOffset,
                        static_cast<std::int32_t>(music),
                        "RoomConfigStage music is not writable");
    return 0;
}

int RepentogonRoomConfigStageGetRoomSet(lua_State* state) {
    auto* handle = CheckStage(state, 1);
    const auto mode = luaL_optinteger(state, 2, 0);
    if (mode < 0 || mode >= kRoomModeCount) {
        return luaL_error(state, "Invalid RoomSet mode %d",
                          static_cast<int>(mode));
    }
    PushSet(state, *handle, static_cast<std::uint32_t>(mode));
    return 1;
}

int RepentogonRoomConfigStageGetID(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    lua_pushinteger(
        state, Read<std::int32_t>(state, handle->stage, kStageIdOffset,
                                  "RoomConfigStage ID is unavailable"));
    return 1;
}

int RepentogonRoomConfigStageGetDisplayName(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    PushStageString(state, handle->stage, kStageDisplayNameOffset);
    return 1;
}

int RepentogonRoomConfigStageSetDisplayName(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    AssignStringArgument(state, handle->stage + kStageDisplayNameOffset);
    return 0;
}

int RepentogonRoomConfigStageGetPlayerSpot(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    PushStageString(state, handle->stage, kStagePlayerSpotOffset);
    return 1;
}

int RepentogonRoomConfigStageSetPlayerSpot(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    AssignStringArgument(state, handle->stage + kStagePlayerSpotOffset);
    return 0;
}

int RepentogonRoomConfigStageGetBossSpot(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    PushStageString(state, handle->stage, kStageBossSpotOffset);
    return 1;
}

int RepentogonRoomConfigStageSetBossSpot(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    AssignStringArgument(state, handle->stage + kStageBossSpotOffset);
    return 0;
}

int RepentogonRoomConfigStageGetSuffix(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    PushStageString(state, handle->stage, kStageSuffixOffset);
    return 1;
}

int RepentogonRoomConfigStageSetSuffix(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    AssignStringArgument(state, handle->stage + kStageSuffixOffset);
    return 0;
}

int RepentogonRoomConfigStageGetXMLName(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    PushStageString(state, handle->stage,
                    kRoomSetArrayOffset + kRoomSetFilepathOffset);
    std::size_t length = 0;
    const char* text = lua_tolstring(state, -1, &length);
    if (text == nullptr || length < 6) {
        return luaL_error(state, "RoomConfigStage XML name is unavailable");
    }
    lua_pushlstring(state, text + 6, length - 6);
    lua_remove(state, -2);
    return 1;
}

int RepentogonRoomConfigStageSetXMLName(lua_State* state) {
    const auto* handle = CheckStage(state, 1);
    std::size_t length = 0;
    const char* text = luaL_checklstring(state, 2, &length);
    const std::string name(text, length);
    AssignStringValue(
        state, handle->stage + kRoomSetArrayOffset + kRoomSetFilepathOffset,
        "rooms/" + name);
    AssignStringValue(state,
                      handle->stage + kRoomSetArrayOffset + kRoomSetStride +
                          kRoomSetFilepathOffset,
                      "rooms/greed/" + name);
    return 0;
}

int RepentogonRoomConfigStageIsLoaded(lua_State* state) {
    auto* handle = CheckStage(state, 1);
    const auto mode = luaL_optinteger(state, 2, 0);
    if (mode < 0 || mode >= kRoomModeCount) {
        return luaL_error(state, "Invalid RoomSet mode %d",
                          static_cast<int>(mode));
    }
    const auto loaded =
        Read<std::uint8_t>(state, handle->stage,
                           kRoomSetArrayOffset +
                               static_cast<std::uintptr_t>(mode) *
                                   kRoomSetStride +
                               kRoomSetLoadedOffset,
                           "RoomConfigStage loaded state is unavailable");
    lua_pushboolean(state, loaded != 0);
    return 1;
}

int RepentogonRoomConfigSetGet(lua_State* state) {
    auto* handle = CheckSet(state, 1);
    const auto requested = luaL_checkinteger(state, 2);
    const auto set = SetAddress(*handle);
    const auto count = ReadSetCount(state, set);
    if (requested < 0 ||
        static_cast<std::uint64_t>(requested) >= count) {
        lua_pushnil(state);
        return 1;
    }
    const auto configs = ReadSetConfigs(state, set, count);
    const auto config =
        configs + static_cast<std::uintptr_t>(requested) *
                      kRoomConfigRoomStride;
    PushApi500RoomConfig(state, config, 0);
    return 1;
}

int RepentogonRoomConfigSetGetSize(lua_State* state) {
    auto* handle = CheckSet(state, 1);
    lua_pushinteger(state, ReadSetCount(state, SetAddress(*handle)));
    return 1;
}

int RepentogonRoomConfigSetLen(lua_State* state) {
    return RepentogonRoomConfigSetGetSize(state);
}

int RepentogonBossPoolManagerGetPool(lua_State* state) {
    const auto game = TryCurrentGame();
    if (!LuaRuntime::IsOnGameThread()) {
        return luaL_error(state,
                          "BossPoolManager.GetPool requires the game thread");
    }
    if (game == 0 ||
        game > UINTPTR_MAX - kGameBossPoolOffset) {
        return luaL_error(state, "BossPool owner is unavailable");
    }
    const auto stage = luaL_checkinteger(state, 1);
    if (stage < 0 || static_cast<std::uint64_t>(stage) >= kStageCount) {
        return luaL_error(state, "[BossPoolManager.GetPool] : Invalid STB type!");
    }
    const auto pool =
        game + kGameBossPoolOffset + static_cast<std::uintptr_t>(stage) * 0x48;
    if (!engine_memory::EngineMemoryReadable(pool, 0x48)) {
        return luaL_error(state, "BossPool reference is unavailable");
    }
    PushRepentogonBossPoolPoolHandle(state, engine_memory::AsObject(pool));
    return 1;
}

int RepentogonBossPoolManagerGetRemovedBosses(lua_State* state) {
    const auto game = TryCurrentGame();
    if (game == 0 ||
        game > UINTPTR_MAX - kGameBossPoolOffset) {
        return luaL_error(state, "BossPool owner is unavailable");
    }
    return PushBossPoolBitVector(state, game + kGameBossPoolOffset,
                                 kBossPoolRemovedBeginOffset,
                                 kBossPoolRemovedSizeOffset);
}

int RepentogonBossPoolManagerGetLevelBlacklist(lua_State* state) {
    const auto game = TryCurrentGame();
    if (game == 0 ||
        game > UINTPTR_MAX - kGameBossPoolOffset) {
        return luaL_error(state, "BossPool owner is unavailable");
    }
    return PushBossPoolBitVector(state, game + kGameBossPoolOffset,
                                 kBossPoolBlacklistBeginOffset,
                                 kBossPoolBlacklistSizeOffset);
}

int RepentogonBossPoolManagerGetRemovedSpecialBosses(lua_State* state) {
    // Pinned upstream registers this name on the same handler as
    // GetLevelBlacklist; this is an upstream alias, not a fabricated API.
    return RepentogonBossPoolManagerGetLevelBlacklist(state);
}

int RepentogonRoomDescriptorBossDeathSeed(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) {
        return luaL_error(
            state, "RoomDescriptor.BossDeathSeed requires the game thread");
    }
    const auto descriptor = ResolveRoomDescriptorArgument(state, 1);
    if (descriptor == 0) {
        return luaL_error(
            state, "RoomDescriptor reference is no longer available");
    }
    lua_pushinteger(
        state,
        Read<std::int32_t>(state, descriptor,
                           kRoomDescriptorBossDeathSeedOffset,
                           "RoomDescriptor BossDeathSeed is unavailable"));
    return 1;
}

int RegisterRepentogonBatchRoomApi(lua_State* state) {
    if (state == nullptr) return 0;

    static_cast<void>(RegisterRepentogonRoomConfigApi(state));
    RegisterRepentogonGeneratorViews(state);

    lua_getglobal(state, "RoomConfig");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
    }
    PushMethod(state, "GetStage", &RepentogonRoomConfigGetStage);
    lua_setglobal(state, "RoomConfig");

    const bool stageCreated =
        luaL_newmetatable(state, kRoomConfigStageMetatable) != 0;
    lua_newtable(state);
    PushMethod(state, "GetBackdrop", &RepentogonRoomConfigStageGetBackdrop);
    PushMethod(state, "SetBackdrop", &RepentogonRoomConfigStageSetBackdrop);
    PushMethod(state, "GetMusic", &RepentogonRoomConfigStageGetMusic);
    PushMethod(state, "SetMusic", &RepentogonRoomConfigStageSetMusic);
    PushMethod(state, "GetRoomSet", &RepentogonRoomConfigStageGetRoomSet);
    PushMethod(state, "GetID", &RepentogonRoomConfigStageGetID);
    PushMethod(state, "GetDisplayName",
               &RepentogonRoomConfigStageGetDisplayName);
    PushMethod(state, "SetDisplayName",
               &RepentogonRoomConfigStageSetDisplayName);
    PushMethod(state, "GetPlayerSpot",
               &RepentogonRoomConfigStageGetPlayerSpot);
    PushMethod(state, "SetPlayerSpot",
               &RepentogonRoomConfigStageSetPlayerSpot);
    PushMethod(state, "GetBossSpot", &RepentogonRoomConfigStageGetBossSpot);
    PushMethod(state, "SetBossSpot", &RepentogonRoomConfigStageSetBossSpot);
    PushMethod(state, "GetSuffix", &RepentogonRoomConfigStageGetSuffix);
    PushMethod(state, "SetSuffix", &RepentogonRoomConfigStageSetSuffix);
    PushMethod(state, "GetXMLName", &RepentogonRoomConfigStageGetXMLName);
    PushMethod(state, "SetXMLName", &RepentogonRoomConfigStageSetXMLName);
    PushMethod(state, "IsLoaded", &RepentogonRoomConfigStageIsLoaded);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, &StageIndex);
    lua_setfield(state, -2, "__index");
    if (stageCreated &&
        !RegisterNativeObjectIdentity(state, -1, &StageIdentity)) {
        luaL_error(state, "RoomConfigStage identity resolver conflicts");
    }
    lua_pop(state, 1);
    PublishNativeClass(state, "RoomConfigStage", kRoomConfigStageMetatable);

    const bool setCreated =
        luaL_newmetatable(state, kRoomConfigSetMetatable) != 0;
    lua_newtable(state);
    PushMethod(state, "Get", &RepentogonRoomConfigSetGet);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, &SetIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, &RepentogonRoomConfigSetLen);
    lua_setfield(state, -2, "__len");
    if (setCreated &&
        !RegisterNativeObjectIdentity(state, -1, &SetIdentity)) {
        luaL_error(state, "RoomConfigSet identity resolver conflicts");
    }
    lua_pop(state, 1);
    PublishNativeClass(state, "RoomConfigSet", kRoomConfigSetMetatable);

    lua_newtable(state);
    PushMethod(state, "GetPool", &RepentogonBossPoolManagerGetPool);
    PushMethod(state, "GetRemovedBosses",
               &RepentogonBossPoolManagerGetRemovedBosses);
    PushMethod(state, "GetLevelBlacklist",
               &RepentogonBossPoolManagerGetLevelBlacklist);
    PushMethod(state, "GetRemovedSpecialBosses",
               &RepentogonBossPoolManagerGetRemovedSpecialBosses);
    lua_setglobal(state, "BossPoolManager");

    InstallRoomDescriptorProperty(state);
    return 0;
}

}  // namespace isaac::runtime
