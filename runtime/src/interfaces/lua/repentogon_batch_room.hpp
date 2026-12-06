#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

inline constexpr char kRoomConfigStageMetatable[] =
    "IsaacRuntime.RoomConfigStage";
inline constexpr char kRoomConfigSetMetatable[] =
    "IsaacRuntime.RoomConfigSet";

// Game::Game @ 0x34B358 adds 0x24D78 and calls BossPool::BossPool().
inline constexpr std::uintptr_t kGameBossPoolOffset = 0x24D78;

struct RepentogonBatchRoomHandler {
    const char* owner;
    const char* name;
    lua_CFunction handler;
};

inline constexpr std::size_t kRepentogonBatchRoomMemberCount = 26;

[[nodiscard]] const RepentogonBatchRoomHandler*
RepentogonBatchRoomHandlers() noexcept;
[[nodiscard]] std::size_t RepentogonBatchRoomHandlerCount() noexcept;

// Integration point for REPENTOGON initialization. Prefer this over copying
// any handler into a shared registrar.
int RegisterRepentogonBatchRoomApi(lua_State* state);

int RepentogonRoomConfigGetStage(lua_State* state);
int RepentogonRoomConfigStageGetBackdrop(lua_State* state);
int RepentogonRoomConfigStageSetBackdrop(lua_State* state);
int RepentogonRoomConfigStageGetMusic(lua_State* state);
int RepentogonRoomConfigStageSetMusic(lua_State* state);
int RepentogonRoomConfigStageGetRoomSet(lua_State* state);
int RepentogonRoomConfigStageGetID(lua_State* state);
int RepentogonRoomConfigStageGetDisplayName(lua_State* state);
int RepentogonRoomConfigStageSetDisplayName(lua_State* state);
int RepentogonRoomConfigStageGetPlayerSpot(lua_State* state);
int RepentogonRoomConfigStageSetPlayerSpot(lua_State* state);
int RepentogonRoomConfigStageGetBossSpot(lua_State* state);
int RepentogonRoomConfigStageSetBossSpot(lua_State* state);
int RepentogonRoomConfigStageGetSuffix(lua_State* state);
int RepentogonRoomConfigStageSetSuffix(lua_State* state);
int RepentogonRoomConfigStageGetXMLName(lua_State* state);
int RepentogonRoomConfigStageSetXMLName(lua_State* state);
int RepentogonRoomConfigStageIsLoaded(lua_State* state);
int RepentogonRoomConfigSetGet(lua_State* state);
int RepentogonRoomConfigSetGetSize(lua_State* state);
int RepentogonRoomConfigSetLen(lua_State* state);
int RepentogonBossPoolManagerGetPool(lua_State* state);
int RepentogonBossPoolManagerGetRemovedBosses(lua_State* state);
int RepentogonBossPoolManagerGetLevelBlacklist(lua_State* state);
int RepentogonBossPoolManagerGetRemovedSpecialBosses(lua_State* state);
int RepentogonRoomDescriptorBossDeathSeed(lua_State* state);

}  // namespace isaac::runtime
