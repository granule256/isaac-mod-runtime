#include "interfaces/lua/repentogon_score_sheet_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/api_descriptor.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

constexpr char kOwner[] = "ScoreSheet";
constexpr ApiVersion kVersion{1, 0};

// Game::StartStageTransition @ 0x35223c and Game::SaveState @ 0x350950 both
// form Game + 0x26fc10 before forwarding the embedded ScoreSheet. The same
// address is captured by Game::End @ 0x350ef4 for its +0x40 ending write and
// Calculate call.
constexpr std::uintptr_t kGameScoreSheetOffset = 0x26fc10;
constexpr std::size_t kScoreSheetSize = 0x140;

// ScoreSheet::Calculate @ 0x49bc5c branches on Ending 6/7/8 to seed +0x08,
// +0x0c and +0x10 (Lamb, Blue Baby, Mega Satan), derives Rush at +0x14,
// accumulates map/room data at +0x18, computes the three penalties at
// +0x1c/+0x20/+0x24, and sums every term into +0x28 at 0x49c6b4-0x49c6e8.
// AddFinishedStage writes +0x2c..+0x34, while Game::End writes the ending to
// +0x40 before calling Calculate. Reset zeroes 0x13c bytes and initializes the
// final seed word, establishing the complete 0x140-byte object size.
constexpr std::uintptr_t kStageBonusOffset = 0x00;
constexpr std::uintptr_t kSchwagBonusOffset = 0x04;
constexpr std::uintptr_t kLambBonusOffset = 0x08;
constexpr std::uintptr_t kBlueBabyBonusOffset = 0x0c;
constexpr std::uintptr_t kMegaSatanBonusOffset = 0x10;
constexpr std::uintptr_t kRushBonusOffset = 0x14;
constexpr std::uintptr_t kExplorationBonusOffset = 0x18;
constexpr std::uintptr_t kDamagePenaltyOffset = 0x1c;
constexpr std::uintptr_t kTimePenaltyOffset = 0x20;
constexpr std::uintptr_t kItemPenaltyOffset = 0x24;
constexpr std::uintptr_t kTotalScoreOffset = 0x28;
constexpr std::uintptr_t kRunTimeLevelOffset = 0x2c;
constexpr std::uintptr_t kRunTimeLevelTypeOffset = 0x30;
constexpr std::uintptr_t kRunTimeOffset = 0x34;
constexpr std::uintptr_t kRunEndingOffset = 0x40;
constexpr std::size_t kCalculatedFieldsSize =
    kTotalScoreOffset + sizeof(std::int32_t);
constexpr std::size_t kFinishedStageFieldsSize =
    kRunTimeOffset + sizeof(std::uint32_t);

constexpr std::uint8_t kCalculateGuard[] = {
    0xff, 0x43, 0x02, 0xd1, 0xe9, 0x23, 0x02, 0x6d,
    0xfd, 0x7b, 0x03, 0xa9, 0xfd, 0xc3, 0x00, 0x91,
};
constexpr api100_native::Entry kCalculate{0x49bc5c, kCalculateGuard};
api100_native::Cache g_CalculateCache{};

constexpr std::uint8_t kAddFinishedStageGuard[] = {
    0x08, 0x2c, 0x40, 0xb9, 0x1f, 0x01, 0x01, 0x6b,
    0xca, 0x01, 0x00, 0x54, 0x88, 0x30, 0x00, 0xb0,
};
constexpr api100_native::Entry kAddFinishedStage{0x49b8a4,
                                                 kAddFinishedStageGuard};
api100_native::Cache g_AddFinishedStageCache{};

using Calculate = void (*)(void*);
using AddFinishedStage = void (*)(void*, int, int, std::uint32_t);

#if !defined(__SWITCH__)
RepentogonScoreSheetNativeTestBindings g_TestBindings{};
#endif

struct FunctionRow {
    const char* name;
    lua_CFunction function;
};

void AddFunctionIfMissing(lua_State* state, int table, const char* name,
                          lua_CFunction function) {
    table = lua_absindex(state, table);
    lua_getfield(state, table, name);
    const bool exists = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (exists) return;
    lua_pushcfunction(state, function);
    lua_setfield(state, table, name);
}

std::uintptr_t CurrentScoreSheet(lua_State* state) {
    const std::uintptr_t module = LuaRuntime::EngineModuleBase();
    if (module == 0 || module > UINTPTR_MAX - kGameOwnerGlobalSlotOffset) {
        luaL_error(state, "Game is unavailable");
    }

    std::uintptr_t ownerSlot{};
    std::uintptr_t game{};
    if (!engine_memory::ReadField(module, kGameOwnerGlobalSlotOffset,
                                  &ownerSlot,
                                  engine_memory::EngineMemoryReadable) ||
        ownerSlot == 0 ||
        !engine_memory::ReadAt(ownerSlot, &game,
                               engine_memory::EngineMemoryReadable) ||
        game == 0 || game > UINTPTR_MAX - kGameScoreSheetOffset) {
        luaL_error(state, "Game is unavailable");
    }
    return game + kGameScoreSheetOffset;
}

std::int32_t SignedIntegerAfterCast(lua_State* state, int index) {
    const auto bits = static_cast<std::uint32_t>(luaL_checkinteger(state, index));
    std::int32_t value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::uint32_t UnsignedIntegerAfterCast(lua_State* state, int index) {
    return static_cast<std::uint32_t>(luaL_checkinteger(state, index));
}

int ReadScore(lua_State* state, std::uintptr_t offset) {
    const auto scoreSheet = CurrentScoreSheet(state);
    std::int32_t value{};
    if (!engine_memory::ReadField(scoreSheet, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "ScoreSheet value is unavailable");
    }
    lua_pushinteger(state, value);
    return 1;
}

int GetStageBonus(lua_State* state) {
    return ReadScore(state, kStageBonusOffset);
}

int GetSchwagBonus(lua_State* state) {
    return ReadScore(state, kSchwagBonusOffset);
}

int GetLambBonus(lua_State* state) {
    return ReadScore(state, kLambBonusOffset);
}

int GetBlueBabyBonus(lua_State* state) {
    return ReadScore(state, kBlueBabyBonusOffset);
}

int GetMegaSatanBonus(lua_State* state) {
    return ReadScore(state, kMegaSatanBonusOffset);
}

int GetRushBonus(lua_State* state) {
    return ReadScore(state, kRushBonusOffset);
}

int GetExplorationBonus(lua_State* state) {
    return ReadScore(state, kExplorationBonusOffset);
}

int GetDamagePenalty(lua_State* state) {
    return ReadScore(state, kDamagePenaltyOffset);
}

int GetTimePenalty(lua_State* state) {
    return ReadScore(state, kTimePenaltyOffset);
}

int GetItemPenalty(lua_State* state) {
    return ReadScore(state, kItemPenaltyOffset);
}

int GetTotalScore(lua_State* state) {
    return ReadScore(state, kTotalScoreOffset);
}

int GetRunTimeLevel(lua_State* state) {
    return ReadScore(state, kRunTimeLevelOffset);
}

int GetRunTimeLevelType(lua_State* state) {
    return ReadScore(state, kRunTimeLevelTypeOffset);
}

int GetRunEnding(lua_State* state) {
    return ReadScore(state, kRunEndingOffset);
}

int GetRunTime(lua_State* state) {
    const auto scoreSheet = CurrentScoreSheet(state);
    std::uint32_t value{};
    if (!engine_memory::ReadField(scoreSheet, kRunTimeOffset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "ScoreSheet value is unavailable");
    }
    lua_pushinteger(state, value);
    return 1;
}

int SetRunEnding(lua_State* state) {
    const auto scoreSheet = CurrentScoreSheet(state);
    const auto value = SignedIntegerAfterCast(state, 1);
    if (!engine_memory::WriteField(scoreSheet, kRunEndingOffset, value,
                                   engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "ScoreSheet value is unavailable");
    }
    return 0;
}

std::uintptr_t ResolveCalculate(lua_State* state) {
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.calculate == nullptr) {
        luaL_error(state, "ScoreSheet Calculate native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.calculate);
#endif
    return api100_native::Resolve(state, kCalculate, g_CalculateCache, host);
}

std::uintptr_t ResolveAddFinishedStage(lua_State* state) {
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.addFinishedStage == nullptr) {
        luaL_error(state,
                   "ScoreSheet AddFinishedStage native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.addFinishedStage);
#endif
    return api100_native::Resolve(state, kAddFinishedStage,
                                  g_AddFinishedStageCache, host);
}

int CalculateScoreSheet(lua_State* state) {
    const auto scoreSheet = CurrentScoreSheet(state);
    if (!engine_memory::EngineMemoryReadable(scoreSheet, kScoreSheetSize) ||
        !engine_memory::EngineMemoryWritable(scoreSheet,
                                             kCalculatedFieldsSize)) {
        return luaL_error(state, "ScoreSheet is unavailable");
    }
    const auto method = ResolveCalculate(state);
    engine_call::AsFunction<Calculate>(method)(
        engine_memory::AsObject(scoreSheet));
    return 0;
}

int AddFinishedStageToScoreSheet(lua_State* state) {
    const auto scoreSheet = CurrentScoreSheet(state);
    const int stage = SignedIntegerAfterCast(state, 1);
    const int stageType = SignedIntegerAfterCast(state, 2);
    const std::uint32_t time = UnsignedIntegerAfterCast(state, 3);
    if (!engine_memory::EngineMemoryWritable(scoreSheet,
                                             kFinishedStageFieldsSize)) {
        return luaL_error(state, "ScoreSheet is unavailable");
    }
    const auto method = ResolveAddFinishedStage(state);
    engine_call::AsFunction<AddFinishedStage>(method)(
        engine_memory::AsObject(scoreSheet), stage, stageType, time);
    return 0;
}

constexpr FunctionRow kFunctions[] = {
    {"AddFinishedStage", AddFinishedStageToScoreSheet},
    {"Calculate", CalculateScoreSheet},
    {"GetBlueBabyBonus", GetBlueBabyBonus},
    {"GetDamagePenalty", GetDamagePenalty},
    {"GetExplorationBonus", GetExplorationBonus},
    {"GetItemPenalty", GetItemPenalty},
    {"GetLambBonus", GetLambBonus},
    {"GetMegaSatanBonus", GetMegaSatanBonus},
    {"GetRunEnding", GetRunEnding},
    {"GetRunTime", GetRunTime},
    {"GetRunTimeLevel", GetRunTimeLevel},
    {"GetRunTimeLevelType", GetRunTimeLevelType},
    {"GetRushBonus", GetRushBonus},
    {"GetSchwagBonus", GetSchwagBonus},
    {"GetStageBonus", GetStageBonus},
    {"GetTimePenalty", GetTimePenalty},
    {"GetTotalScore", GetTotalScore},
    {"SetRunEnding", SetRunEnding},
};

constexpr RepentogonApiBinding MakeApi(std::uint32_t id, const char* name,
                                       lua_CFunction handler) {
    return {{id, ApiDomain::Isaac, kOwner, name, kVersion, 0,
             ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
            handler, nullptr, nullptr, false};
}

constexpr RepentogonApiBinding kApis[] = {
    MakeApi(0x0E032000, "AddFinishedStage", AddFinishedStageToScoreSheet),
    MakeApi(0x0E032001, "Calculate", CalculateScoreSheet),
    MakeApi(0x0E032002, "GetBlueBabyBonus", GetBlueBabyBonus),
    MakeApi(0x0E032003, "GetDamagePenalty", GetDamagePenalty),
    MakeApi(0x0E032004, "GetExplorationBonus", GetExplorationBonus),
    MakeApi(0x0E032005, "GetItemPenalty", GetItemPenalty),
    MakeApi(0x0E032006, "GetLambBonus", GetLambBonus),
    MakeApi(0x0E032007, "GetMegaSatanBonus", GetMegaSatanBonus),
    MakeApi(0x0E032008, "GetRunEnding", GetRunEnding),
    MakeApi(0x0E032009, "GetRunTime", GetRunTime),
    MakeApi(0x0E03200A, "GetRunTimeLevel", GetRunTimeLevel),
    MakeApi(0x0E03200B, "GetRunTimeLevelType", GetRunTimeLevelType),
    MakeApi(0x0E03200C, "GetRushBonus", GetRushBonus),
    MakeApi(0x0E03200D, "GetSchwagBonus", GetSchwagBonus),
    MakeApi(0x0E03200E, "GetStageBonus", GetStageBonus),
    MakeApi(0x0E03200F, "GetTimePenalty", GetTimePenalty),
    MakeApi(0x0E032010, "GetTotalScore", GetTotalScore),
    MakeApi(0x0E032011, "SetRunEnding", SetRunEnding),
};

static_assert(std::size(kApis) == std::size(kFunctions));

int Initialize(lua_State* state) {
    if (state == nullptr) return 0;
    lua_getglobal(state, kOwner);
    if (lua_isnil(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setglobal(state, kOwner);
    } else if (!lua_istable(state, -1)) {
        return luaL_error(state, "ScoreSheet global is not a table");
    }

    const int table = lua_absindex(state, -1);
    if (AttachRepentogonOwnerMethods(state, kOwner) == 0) {
        for (const auto& function : kFunctions) {
            AddFunctionIfMissing(state, table, function.name,
                                 function.function);
        }
    }
    lua_pop(state, 1);
    return 0;
}

} // namespace

int RegisterRepentogonScoreSheetApi(lua_State* state) {
    return Initialize(state);
}

constinit const RepentogonBatch kRepentogonScoreSheetBatch{
    .name = "score-sheet",
    .apis = kApis,
    .apiCount = std::size(kApis),
    .initialize = RegisterRepentogonScoreSheetApi,
};

#if !defined(__SWITCH__)
void SetRepentogonScoreSheetNativeTestBindings(
    RepentogonScoreSheetNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    g_CalculateCache = {};
    g_AddFinishedStageCache = {};
}
#endif

} // namespace isaac::runtime
