"""ChallengeParam registrations use the pinned Switch layout and live owners."""

from __future__ import annotations

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
IMPLEMENTATION = (
    ROOT / "runtime" / "src" / "interfaces" / "lua"
    / "repentogon_batch_challenge.cpp"
)
HEADER = IMPLEMENTATION.with_suffix(".hpp")

DRIVER = r'''
#include "interfaces/lua/repentogon_batch_challenge.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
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
#include <vector>

using namespace isaac::runtime;
namespace abi = isaac::runtime::repentogon_batch_challenge;
static constexpr char kExpectedName[] = "ChallengeFixture";

static_assert(abi::kChallengeParamSize == 0x00F0);
static_assert(abi::kChallengeParamName == 0x0000);
static_assert(abi::kChallengeParamRoomFilter == 0x0018);
static_assert(abi::kChallengeParamCollectibleList == 0x0030);
static_assert(abi::kChallengeParamTrinketList == 0x0048);
static_assert(abi::kChallengeParamStartingPill == 0x0060);
static_assert(abi::kChallengeParamStartingCard == 0x0064);
static_assert(abi::kChallengeParamEndStage == 0x0068);
static_assert(abi::kChallengeParamPlayerType == 0x006C);
static_assert(abi::kChallengeParamAchievementList == 0x0070);
static_assert(abi::kChallengeParamSoulHearts == 0x0088);
static_assert(abi::kChallengeParamBlackHearts == 0x008C);
static_assert(abi::kChallengeParamHearts == 0x0090);
static_assert(abi::kChallengeParamMaxHearts == 0x0094);
static_assert(abi::kChallengeParamCoins == 0x0098);
static_assert(abi::kChallengeParamAddDamage == 0x009C);
static_assert(abi::kChallengeParamCanShoot == 0x00A0);
static_assert(abi::kChallengeParamMaxDamage == 0x00A1);
static_assert(abi::kChallengeParamDifficulty == 0x00A4);
static_assert(abi::kChallengeParamAltPath == 0x00A8);
static_assert(abi::kChallengeParamMinFireRate == 0x00AC);
static_assert(abi::kChallengeParamMegaSatan == 0x00B0);
static_assert(abi::kChallengeParamMinShotSpeed == 0x00B1);
static_assert(abi::kChallengeParamBigRange == 0x00B2);
static_assert(abi::kChallengeParamGetCurse == 0x00B4);
static_assert(abi::kChallengeParamCurseFilter == 0x00B8);
static_assert(abi::kChallengeParamSecretPath == 0x00BC);
static_assert(abi::kChallengeParamCollectibleTwinList == 0x00C0);
static_assert(sizeof(abi::NativeString) == 0x18);
static_assert(sizeof(abi::NativeVector) == 0x18);
static_assert(sizeof(abi::NativeTree) == 0x18);
static_assert(offsetof(abi::NativeTreeNode, value) == 0x1C);

static std::vector<unsigned char> moduleBytes;
static std::vector<unsigned char> gameOwnerSlot;
static std::vector<unsigned char> managerOwnerSlot;
static std::vector<unsigned char> game;
static std::vector<unsigned char> manager;
static std::vector<unsigned char> challengeParams;
static std::vector<unsigned char> embeddedParams;
static std::vector<unsigned char> dailyParams;
static std::vector<unsigned char> roomFilterNodes;
static std::vector<std::int32_t> collectibles;
static std::vector<std::int32_t> trinkets;
static std::vector<std::int32_t> achievements;
static std::vector<std::int32_t> twins;
static std::array<char, 64> nameBytes{};

namespace LuaRuntime {
static std::uintptr_t testModuleBase{};
static std::uintptr_t testGameOwnerSlot{};

bool IsOnGameThread() noexcept {
    return true;
}

std::uintptr_t GameOwnerSlot() noexcept {
    return testGameOwnerSlot;
}

std::uintptr_t EngineModuleBase() noexcept {
    return testModuleBase;
}

int ReportAndRecordLuaError(lua_State* state, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    lua_pushvfstring(state, format, arguments);
    va_end(arguments);
    return lua_error(state);
}
}  // namespace LuaRuntime

template <class T>
static void Put(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    assert(offset + sizeof(value) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

static std::uintptr_t Address(std::vector<unsigned char>& bytes) {
    return reinterpret_cast<std::uintptr_t>(bytes.data());
}

namespace isaac::runtime {
std::uintptr_t ResolveEngineReceiver(lua_State* state, FieldReceipt receipt,
                                     int index) {
    assert(receipt == FieldReceipt::Level);
    luaL_checkudata(state, index, LuaRuntime::kGameMetatable);
    return Address(game);
}
}  // namespace isaac::runtime

static std::uintptr_t ChallengeAt(std::vector<unsigned char>& bytes,
                                  std::size_t index) {
    return Address(bytes) + index * abi::kChallengeParamSize;
}

static void SetLongName(std::size_t challenge) {
    abi::NativeString string{};
    string.words[0] = (32U << 1U) | 1U;
    string.words[1] = sizeof(kExpectedName) - 1;
    string.words[2] = reinterpret_cast<std::uintptr_t>(nameBytes.data());
    Put(challengeParams, challenge + abi::kChallengeParamName, string);
}

static void SetVector(std::size_t challenge, std::size_t field,
                      const std::vector<std::int32_t>& values) {
    abi::NativeVector vector{};
    vector.begin = reinterpret_cast<void*>(
        const_cast<std::int32_t*>(values.data()));
    vector.end = vector.begin;
    if (!values.empty()) {
        vector.end = reinterpret_cast<void*>(
            const_cast<std::int32_t*>(values.data()) + values.size());
    }
    vector.capacity = vector.end;
    Put(challengeParams, challenge + field, vector);
}

static void SetRoomFilter(std::size_t challenge) {
    auto* nodes = reinterpret_cast<abi::NativeTreeNode*>(roomFilterNodes.data());
    auto* endNode = reinterpret_cast<abi::NativeTreeNode*>(
        Address(challengeParams) + challenge +
        abi::kChallengeParamRoomFilter + 8);
    nodes[0].value = 1;
    nodes[1].value = 2;
    nodes[2].value = 3;
    nodes[0].left = nullptr;
    nodes[0].right = nullptr;
    nodes[0].parent = &nodes[1];
    nodes[1].left = &nodes[0];
    nodes[1].right = &nodes[2];
    nodes[1].parent = endNode;
    nodes[2].left = nullptr;
    nodes[2].right = nullptr;
    nodes[2].parent = &nodes[1];
    abi::NativeTree tree{};
    tree.beginNode = &nodes[0];
    tree.endNodeLeft = &nodes[1];
    tree.size = 3;
    Put(challengeParams, challenge + abi::kChallengeParamRoomFilter, tree);
}

static void SetScalars(std::size_t challenge, int base) {
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamStartingPill, base + 1);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamStartingCard, base + 2);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamEndStage, base + 3);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamPlayerType, base + 4);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamSoulHearts, base + 5);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamBlackHearts, base + 6);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamHearts, base + 7);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamMaxHearts, base + 8);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamCoins, base + 9);
    Put<float>(challengeParams, challenge + abi::kChallengeParamAddDamage, 2.5F);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamCanShoot, 1);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamMaxDamage, 1);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamDifficulty, base + 10);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamAltPath, 1);
    Put<float>(challengeParams, challenge + abi::kChallengeParamMinFireRate, 0.75F);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamMegaSatan, 1);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamMinShotSpeed, 1);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamBigRange, 1);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamGetCurse, base + 11);
    Put<std::int32_t>(challengeParams, challenge + abi::kChallengeParamCurseFilter, base + 12);
    Put<std::uint8_t>(challengeParams, challenge + abi::kChallengeParamSecretPath, 1);
}

static int InvalidateVector(lua_State*) {
    std::memset(manager.data() + abi::kManagerChallengeParams, 0,
                sizeof(abi::NativeVector));
    return 0;
}

static int SetEmbedded(lua_State* state) {
    std::uint32_t previous{};
    std::memcpy(&previous,
                game.data() + abi::kGameEmbeddedChallengeParamsFlag,
                sizeof(previous));
    Put<std::uint32_t>(game, abi::kGameEmbeddedChallengeParamsFlag,
                       static_cast<std::uint32_t>(luaL_checkinteger(state, 1)));
    lua_pushinteger(state, previous);
    return 1;
}

static int EmbeddedFlag(lua_State* state) {
    std::uint32_t value{};
    std::memcpy(&value, game.data() + abi::kGameEmbeddedChallengeParamsFlag,
                sizeof(value));
    lua_pushinteger(state, value);
    return 1;
}

static void Extensions(lua_State* state) noexcept {
    RegisterRepentogonBatchChallenge(state);
    lua_pushcfunction(state, SetEmbedded);
    lua_setglobal(state, "_setEmbedded");
    lua_pushcfunction(state, EmbeddedFlag);
    lua_setglobal(state, "_embeddedFlag");
    lua_pushcfunction(state, InvalidateVector);
    lua_setglobal(state, "_invalidateChallengeVector");
}

static int GameIndex(lua_State* state) {
    lua_pushvalue(state, 2);
    lua_gettable(state, lua_upvalueindex(1));
    return 1;
}

static int NewGame(lua_State* state) {
    lua_newuserdata(state, 8);
    luaL_getmetatable(state, LuaRuntime::kGameMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

static void OpenLibraries(lua_State* state) {
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(state, 1);
}

int main() {
    const auto moduleSlots = std::max(kGameManagerGlobalSlotOffset,
                                      kGameOwnerGlobalSlotOffset);
    moduleBytes.assign(moduleSlots + sizeof(std::uintptr_t), 0);
    gameOwnerSlot.assign(sizeof(std::uintptr_t), 0);
    managerOwnerSlot.assign(sizeof(std::uintptr_t), 0);
    game.assign(abi::kGameEmbeddedChallengeParams + abi::kChallengeParamSize, 0);
    manager.assign(abi::kManagerDailyChallenge + 0x100, 0);
    challengeParams.assign(3 * abi::kChallengeParamSize, 0);
    embeddedParams.assign(abi::kChallengeParamSize, 0);
    dailyParams.assign(abi::kChallengeParamSize, 0);
    roomFilterNodes.assign(3 * sizeof(abi::NativeTreeNode), 0);
    collectibles = {10, 11};
    trinkets = {20, 21};
    achievements = {30, 31};
    twins = {40, 41};
    std::memcpy(nameBytes.data(), kExpectedName, sizeof(kExpectedName) - 1);

    Put<std::uintptr_t>(gameOwnerSlot, 0, Address(game));
    Put<std::uintptr_t>(managerOwnerSlot, 0, Address(manager));
    Put<std::uintptr_t>(moduleBytes, kGameOwnerGlobalSlotOffset,
                        Address(gameOwnerSlot));
    Put<std::uintptr_t>(moduleBytes, kGameManagerGlobalSlotOffset,
                        Address(managerOwnerSlot));

    const auto vectorBase = ChallengeAt(challengeParams, 0);
    abi::NativeVector vector{reinterpret_cast<void*>(vectorBase),
                             reinterpret_cast<void*>(Address(challengeParams) +
                                                     3 * abi::kChallengeParamSize),
                             reinterpret_cast<void*>(Address(challengeParams) +
                                                     3 * abi::kChallengeParamSize)};
    Put(manager, abi::kManagerChallengeParams, vector);
    Put<std::int32_t>(game, abi::kGameChallenge, 2);

    for (std::size_t index = 0; index < 3; ++index) {
        const auto record = index * abi::kChallengeParamSize;
        SetLongName(record);
        SetVector(record, abi::kChallengeParamCollectibleList, collectibles);
        SetVector(record, abi::kChallengeParamTrinketList, trinkets);
        SetVector(record, abi::kChallengeParamAchievementList, achievements);
        SetVector(record, abi::kChallengeParamCollectibleTwinList, twins);
        SetRoomFilter(record);
        SetScalars(record, static_cast<int>(index * 100));
    }

    const auto daily = Address(manager) + abi::kManagerDailyChallenge +
                       abi::kDailyChallengeParams;
    std::memcpy(dailyParams.data(), challengeParams.data(), dailyParams.size());
    const std::int32_t dailyPill = 701;
    std::memcpy(dailyParams.data() + abi::kChallengeParamStartingPill, &dailyPill,
                sizeof(dailyPill));
    std::memcpy(reinterpret_cast<void*>(daily), dailyParams.data(), dailyParams.size());

    const auto embedded = Address(game) + abi::kGameEmbeddedChallengeParams;
    std::memcpy(embeddedParams.data(), challengeParams.data() + 2 * abi::kChallengeParamSize,
                embeddedParams.size());
    const std::int32_t embeddedPill = 301;
    const std::int32_t embeddedCoins = 309;
    std::memcpy(embeddedParams.data() + abi::kChallengeParamStartingPill,
                &embeddedPill, sizeof(embeddedPill));
    std::memcpy(embeddedParams.data() + abi::kChallengeParamCoins,
                &embeddedCoins, sizeof(embeddedCoins));
    std::memcpy(reinterpret_cast<void*>(embedded), embeddedParams.data(), embeddedParams.size());

    LuaRuntime::testModuleBase = Address(moduleBytes);
    LuaRuntime::testGameOwnerSlot =
        Address(moduleBytes) + kGameOwnerGlobalSlotOffset;

    auto* state = luaL_newstate();
    assert(state);
    OpenLibraries(state);
    luaL_newmetatable(state, LuaRuntime::kGameMetatable);
    lua_newtable(state);
    lua_pushvalue(state, -1);
    lua_pushcclosure(state, GameIndex, 1);
    lua_setfield(state, -3, "__index");
    lua_pop(state, 2);
    lua_pushcfunction(state, NewGame);
    lua_setglobal(state, "Game");
    Extensions(state);

    const char* script = R"lua(
local function expect(value, expected, label)
    assert(value == expected, label .. ': expected ' .. tostring(expected) ..
           ', got ' .. tostring(value))
end
local function list(params, method, expected)
    local values = params[method](params)
    assert(#values == #expected)
    for i, value in ipairs(expected) do expect(values[i], value, method .. '[' .. i .. ']') end
end

local params = Game():GetChallengeParams()
expect(params:GetName(), 'ChallengeFixture', 'GetName')
list(params, 'GetRoomFilter', {1,2,3})
list(params, 'GetCollectibleList', {10,11})
list(params, 'GetTrinketList', {20,21})
list(params, 'GetAchievementList', {30,31})
list(params, 'GetCollectibleTwinList', {40,41})
expect(params:GetStartingPill(), 201, 'GetStartingPill')
expect(params:GetStartingCard(), 202, 'GetStartingCard')
expect(params:GetEndStage(), 203, 'GetEndStage')
expect(params:GetPlayerType(), 204, 'GetPlayerType')
expect(params:GetSoulHearts(), 205, 'GetSoulHearts')
expect(params:GetBlackHearts(), 206, 'GetBlackHearts')
expect(params:GetHearts(), 207, 'GetHearts')
expect(params:GetMaxHearts(), 208, 'GetMaxHearts')
expect(params:GetCoins(), 209, 'GetCoins')
expect(params:GetAddDamage(), 2.5, 'GetAddDamage')
assert(params:CanShoot())
assert(params:IsMaxDamageEnabled())
expect(params:GetDifficulty(), 210, 'GetDifficulty')
assert(params:IsAltPath())
expect(params:GetMinFireRate(), 0.75, 'GetMinFireRate')
assert(params:IsMegaSatanRun())
assert(params:IsMinShotSpeedEnabled())
assert(params:IsBigRangeEnabled())
expect(params:GetCurse(), 211, 'GetCurse')
expect(params:GetCurseFilter(), 212, 'GetCurseFilter')
assert(params:IsSecretPath())

local daily = DailyChallenge.GetChallengeParams()
expect(daily:GetName(), 'ChallengeFixture', 'DailyChallenge.GetName')
expect(daily:GetStartingPill(), 701, 'DailyChallenge.GetStartingPill')

expect(_setEmbedded(1), 0, 'embedded old flag')
expect(_embeddedFlag(), 1, 'embedded flag')
local embedded = Game():GetChallengeParams()
expect(embedded:GetStartingPill(), 301, 'embedded GetStartingPill')
expect(embedded:GetCoins(), 309, 'embedded GetCoins')

_setEmbedded(0)
_invalidateChallengeVector()
assert(not pcall(function() return params:GetName() end))
assert(not pcall(function() return Game():GetChallengeParams() end))
expect(DailyChallenge.GetChallengeParams():GetStartingPill(), 701,
       'daily remains independent of the vector')
assert(not pcall(function() return params.GetName({}) end))
)lua";

    if (luaL_loadbuffer(state, script, std::strlen(script),
                        "@challenge-api.lua") != LUA_OK ||
        lua_pcall(state, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        return 1;
    }
    lua_close(state);
}
'''


class RepentogonBatchChallengeTests(unittest.TestCase):
    def test_pinned_layout_and_live_owner_chain(self):
        self.assertTrue(HEADER.is_file(), "challenge batch header is missing")
        self.assertTrue(IMPLEMENTATION.is_file(), "challenge batch implementation is missing")
        text = HEADER.read_text(encoding="utf-8")
        self.assertIn("RepentogonGameGetChallengeParams", text)
        self.assertIn("RepentogonDailyChallengeGetChallengeParams", text)
        self.assertIn("RepentogonChallengeParamGetName", text)
        self.assertIn("kRepentogonChallengeParameterCount == 27", text)
        self.assertNotIn("RepentogonChallengeParamIsBeastPath", text)

        with tempfile.TemporaryDirectory(prefix="repentogon-batch-challenge-") as folder:
            workdir = test_support.prepare_harness_directory(Path(folder))
            lua_root = SOURCE / test_support.LUA_SOURCE_RELATIVE
            includes = (
                str(workdir / "compatibility"),
                str(SOURCE),
                str(SOURCE.parent / "src"),
                str(lua_root),
            )
            flags = test_support.HARNESS_COMPILE_FLAGS
            fingerprint = test_support.runtime_header_fingerprint(SOURCE)
            harness = workdir / "harness.cpp"
            harness.write_text(DRIVER.lstrip(), encoding="utf-8")
            objects = [
                test_support.cached_compile(
                    path,
                    tool="c++",
                    flags=flags,
                    includes=includes,
                    header_fingerprint=fingerprint,
                )
                for path in (harness, IMPLEMENTATION)
            ]
            objects += test_support.lua_harness_objects(SOURCE, workdir)
            binary = workdir / "harness"
            build = subprocess.run(
                ["c++", *flags, *(str(path) for path in objects), "-lm",
                 "-o", str(binary)],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
