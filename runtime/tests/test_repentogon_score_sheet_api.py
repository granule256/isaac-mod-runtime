"""REPENTOGON ScoreSheet reads and calls the established Switch layout."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
LUA_SOURCE = ROOT / "runtime" / "src" / "interfaces" / "lua"
API_SOURCE = LUA_SOURCE / "repentogon_score_sheet_api.cpp"
NATIVE_SOURCE = LUA_SOURCE / "api100_native.cpp"


HARNESS = r'''
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_score_sheet_api.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace isaac::runtime;

namespace {
std::uintptr_t g_ModuleBase{};
std::size_t g_CalculateCalls{};
std::size_t g_AddStageCalls{};
void* g_CalculateReceiver{};
void* g_AddStageReceiver{};
int g_AddStage{ -1 };
int g_AddStageType{ -1 };
std::uint32_t g_AddStageTime{};

template <typename T>
void Write(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

template <typename T>
T Read(const std::vector<unsigned char>& bytes, std::size_t offset) {
    T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

void Calculate(void* scoreSheet) {
    ++g_CalculateCalls;
    g_CalculateReceiver = scoreSheet;
    const std::int32_t value = 0x12345678;
    std::memcpy(static_cast<unsigned char*>(scoreSheet) + 0x28, &value,
                sizeof(value));
}

void AddFinishedStage(void* scoreSheet, int stage, int stageType,
                      std::uint32_t time) {
    ++g_AddStageCalls;
    g_AddStageReceiver = scoreSheet;
    g_AddStage = stage;
    g_AddStageType = stageType;
    g_AddStageTime = time;
}
} // namespace

namespace LuaRuntime {
std::uintptr_t EngineModuleBase() noexcept { return g_ModuleBase; }
int ReportAndRecordLuaError(lua_State* state, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    lua_pushvfstring(state, format, arguments);
    va_end(arguments);
    return lua_error(state);
}
}

namespace isaac::runtime {
std::size_t AttachRepentogonOwnerMethods(lua_State*, const char*) { return 0; }
}

struct ExpectedApi {
    std::uint32_t id;
    const char* name;
};

static constexpr std::array<ExpectedApi, 18> kExpectedApis{{
    {0x0E032000, "AddFinishedStage"},
    {0x0E032001, "Calculate"},
    {0x0E032002, "GetBlueBabyBonus"},
    {0x0E032003, "GetDamagePenalty"},
    {0x0E032004, "GetExplorationBonus"},
    {0x0E032005, "GetItemPenalty"},
    {0x0E032006, "GetLambBonus"},
    {0x0E032007, "GetMegaSatanBonus"},
    {0x0E032008, "GetRunEnding"},
    {0x0E032009, "GetRunTime"},
    {0x0E03200A, "GetRunTimeLevel"},
    {0x0E03200B, "GetRunTimeLevelType"},
    {0x0E03200C, "GetRushBonus"},
    {0x0E03200D, "GetSchwagBonus"},
    {0x0E03200E, "GetStageBonus"},
    {0x0E03200F, "GetTimePenalty"},
    {0x0E032010, "GetTotalScore"},
    {0x0E032011, "SetRunEnding"},
}};

static constexpr unsigned char kCalculateGuard[] = {
    0xff, 0x43, 0x02, 0xd1, 0xe9, 0x23, 0x02, 0x6d,
    0xfd, 0x7b, 0x03, 0xa9, 0xfd, 0xc3, 0x00, 0x91,
};
static constexpr unsigned char kAddStageGuard[] = {
    0x08, 0x2c, 0x40, 0xb9, 0x1f, 0x01, 0x01, 0x6b,
    0xca, 0x01, 0x00, 0x54, 0x88, 0x30, 0x00, 0xb0,
};
static constexpr std::size_t kScoreSheetOffset = 0x26fc10;

static int LuaError(lua_State* state) {
    std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
    return 1;
}

static bool Runs(lua_State* state, const char* script) {
    return luaL_loadstring(state, script) == LUA_OK &&
           lua_pcall(state, 0, 0, 0) == LUA_OK;
}

int main() {
    std::vector<unsigned char> module(0xAAC698 + sizeof(std::uintptr_t));
    std::vector<unsigned char> game(kScoreSheetOffset + 0x140);
    const std::uintptr_t gameAddress = reinterpret_cast<std::uintptr_t>(game.data());
    std::uintptr_t ownerSlot = gameAddress;
    const std::uintptr_t ownerSlotAddress =
        reinterpret_cast<std::uintptr_t>(&ownerSlot);
    const std::uintptr_t scoreSheet = gameAddress + kScoreSheetOffset;

    std::memcpy(module.data() + 0x49bc5c, kCalculateGuard,
                sizeof(kCalculateGuard));
    std::memcpy(module.data() + 0x49b8a4, kAddStageGuard,
                sizeof(kAddStageGuard));
    Write<std::uintptr_t>(module, kGameOwnerGlobalSlotOffset, ownerSlotAddress);
    if (Read<std::uintptr_t>(module, kGameOwnerGlobalSlotOffset) !=
            ownerSlotAddress ||
        *reinterpret_cast<std::uintptr_t*>(ownerSlotAddress) != gameAddress) {
        return 70;
    }

    Write<std::int32_t>(game, kScoreSheetOffset + 0x00, -11);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x04, 22);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x08, 33);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x0c, 44);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x10, 55);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x14, 66);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x18, 77);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x1c, -88);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x20, -99);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x24, -123);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x28, 4567);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x2c, 12);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x30, 3);
    Write<std::uint32_t>(game, kScoreSheetOffset + 0x34, 4000000000U);
    Write<std::int32_t>(game, kScoreSheetOffset + 0x40, 13);

    g_ModuleBase = reinterpret_cast<std::uintptr_t>(module.data());
    SetRepentogonScoreSheetNativeTestBindings({Calculate, AddFinishedStage});

    auto* state = luaL_newstate();
    if (state == nullptr) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);

    if (kRepentogonScoreSheetBatch.apiCount != kExpectedApis.size() ||
        kRepentogonScoreSheetBatch.apis == nullptr ||
        kRepentogonScoreSheetBatch.initialize == nullptr ||
        std::strcmp(kRepentogonScoreSheetBatch.name, "score-sheet") != 0) {
        return 91;
    }
    for (std::size_t index = 0; index < kExpectedApis.size(); ++index) {
        const auto& descriptor = kRepentogonScoreSheetBatch.apis[index].descriptor;
        const auto& expected = kExpectedApis[index];
        if (descriptor.id != expected.id ||
            descriptor.domain != ApiDomain::Isaac ||
            descriptor.DomainByte() != (descriptor.id >> 24) ||
            std::strcmp(descriptor.owner, "ScoreSheet") != 0 ||
            std::strcmp(descriptor.name, expected.name) != 0 ||
            kRepentogonScoreSheetBatch.apis[index].handler == nullptr) {
            return 92;
        }
    }

    if (kRepentogonScoreSheetBatch.initialize(state) != 0 ||
        RegisterRepentogonScoreSheetApi(state) != 0) {
        return 93;
    }

    const char* script = R"lua(
assert(type(ScoreSheet) == 'table')
assert(ScoreSheet.GetStageBonus() == -11)
assert(ScoreSheet.GetSchwagBonus() == 22)
assert(ScoreSheet.GetLambBonus() == 33)
assert(ScoreSheet.GetBlueBabyBonus() == 44)
assert(ScoreSheet.GetMegaSatanBonus() == 55)
assert(ScoreSheet.GetRushBonus() == 66)
assert(ScoreSheet.GetExplorationBonus() == 77)
assert(ScoreSheet.GetDamagePenalty() == -88)
assert(ScoreSheet.GetTimePenalty() == -99)
assert(ScoreSheet.GetItemPenalty() == -123)
assert(ScoreSheet.GetTotalScore() == 4567)
assert(ScoreSheet.GetRunTimeLevel() == 12)
assert(ScoreSheet.GetRunTimeLevelType() == 3)
assert(ScoreSheet.GetRunTime() == 4000000000)
assert(ScoreSheet.GetRunEnding() == 13)
assert(ScoreSheet.GetStageBonus(999) == -11)

ScoreSheet.SetRunEnding(14.0)
assert(ScoreSheet.GetRunEnding() == 14)
assert(not pcall(function() ScoreSheet.SetRunEnding({}) end))

ScoreSheet.Calculate(999)
assert(ScoreSheet.GetTotalScore() == 0x12345678)
ScoreSheet.AddFinishedStage(7.0, 2, 1234, 'ignored')
assert(not pcall(function() ScoreSheet.AddFinishedStage({}, 2, 3) end))
)lua";

    if (!Runs(state, script)) return LuaError(state);
    if (g_CalculateCalls != 1 || g_CalculateReceiver !=
            reinterpret_cast<void*>(scoreSheet)) {
        return 94;
    }
    if (g_AddStageCalls != 1 || g_AddStageReceiver !=
            reinterpret_cast<void*>(scoreSheet) ||
        g_AddStage != 7 || g_AddStageType != 2 || g_AddStageTime != 1234) {
        return 95;
    }

    module[0x49bc5c] ^= 0x01;
    SetRepentogonScoreSheetNativeTestBindings({Calculate, AddFinishedStage});
    if (!Runs(state,
              "local ok=pcall(function() ScoreSheet.Calculate() end);"
              "assert(not ok)")) return 96;
    if (g_CalculateCalls != 1) return 97;

    module[0x49bc5c] ^= 0x01;
    module[0x49b8a4] ^= 0x01;
    SetRepentogonScoreSheetNativeTestBindings({Calculate, AddFinishedStage});
    if (!Runs(state,
              "local ok=pcall(function() ScoreSheet.AddFinishedStage(1,2,3) end);"
              "assert(not ok)")) return 98;
    if (g_AddStageCalls != 1) return 99;

    module[0x49b8a4] ^= 0x01;
    Write<std::uintptr_t>(module, kGameOwnerGlobalSlotOffset, 0);
    SetRepentogonScoreSheetNativeTestBindings({Calculate, AddFinishedStage});
    if (!Runs(state,
              "local ok,e=pcall(function() return ScoreSheet.GetTotalScore() end);"
              "assert(not ok and string.find(e, 'Game is unavailable'))")) {
        return 100;
    }

    Write<std::uintptr_t>(module, kGameOwnerGlobalSlotOffset, ownerSlotAddress);
    SetRepentogonScoreSheetNativeTestBindings({});
    if (!Runs(state,
              "local ok,e=pcall(function() ScoreSheet.Calculate() end);"
              "assert(not ok and string.find(e, 'native binding is unavailable'))")) {
        return 101;
    }
    if (g_CalculateCalls != 1) return 102;

    lua_close(state);
    g_ModuleBase = 0;
    return 0;
}
'''


class RepentogonScoreSheetApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="repentogon-score-sheet-")
        workdir = test_support.prepare_harness_directory(Path(cls.temporary.name))
        harness = workdir / "harness.cpp"
        harness.write_text(HARNESS.lstrip(), encoding="utf-8")
        lua_root = SOURCE / test_support.LUA_SOURCE_RELATIVE
        includes = (
            str(workdir / "compatibility"),
            str(SOURCE),
            str(SOURCE.parent / "src"),
            str(lua_root),
        )
        flags = test_support.HARNESS_COMPILE_FLAGS
        fingerprint = test_support.runtime_header_fingerprint(SOURCE)
        objects = [
            test_support.cached_compile(
                source,
                tool="c++",
                flags=flags,
                includes=includes,
                header_fingerprint=fingerprint,
            )
            for source in (harness, API_SOURCE, NATIVE_SOURCE)
        ]
        objects += test_support.lua_harness_objects(SOURCE, workdir)
        cls.binary = workdir / "harness"
        build = subprocess.run(
            ["c++", *flags, *(str(path) for path in objects), "-lm", "-o", str(cls.binary)],
            text=True,
            capture_output=True,
        )
        if build.returncode != 0:
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def test_global_score_sheet_family(self):
        result = subprocess.run([str(self.binary)], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
