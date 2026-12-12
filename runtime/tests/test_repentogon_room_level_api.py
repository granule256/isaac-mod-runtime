"""REPENTOGON Room/Level methods use the pinned Switch entries."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
LUA_SOURCE = ROOT / "runtime" / "src" / "interfaces" / "lua"
API_SOURCE = LUA_SOURCE / "repentogon_room_level_api.cpp"
NATIVE_SOURCE = LUA_SOURCE / "api100_native.cpp"
ENVIRONMENT_SOURCE = LUA_SOURCE / "repentogon_environment.cpp"
OWNER_BINDING_SOURCE = LUA_SOURCE / "owner_binding.cpp"
API_CATALOG_SOURCE = LUA_SOURCE / "api_catalog.cpp"


HARNESS = r'''
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_room_level_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"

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
std::uintptr_t g_Room{};
std::uintptr_t g_Level{};
std::uintptr_t g_ModuleBase{};
bool g_OnGameThread = true;
std::size_t g_TriggerOutputCalls{};
std::size_t g_ShopPriceCalls{};
std::size_t g_RestockCalls{};
std::size_t g_SaveStateCalls{};
std::size_t g_StageCalls{};
std::size_t g_DoorCalls{};
std::uint32_t g_Output{};
std::uint32_t g_PriceVariant{};
std::uint32_t g_PriceSubtype{};
int g_PriceID{};
int g_RestockGrid{};
int g_RestockShop{};
int g_Stage{};
int g_StageType{};
int g_DoorRoom{};
std::uint32_t g_DoorSlot{};

void TriggerOutput(void*, std::uint32_t output) {
    ++g_TriggerOutputCalls;
    g_Output = output;
}

int GetShopItemPrice(void*, std::uint32_t variant, std::uint32_t subtype,
                     int shopItemID) {
    ++g_ShopPriceCalls;
    g_PriceVariant = variant;
    g_PriceSubtype = subtype;
    g_PriceID = shopItemID;
    return 321;
}

void TriggerRestock(void*, int gridIndex, int shopIndex) {
    ++g_RestockCalls;
    g_RestockGrid = gridIndex;
    g_RestockShop = shopIndex;
}

void SaveState(void*) { ++g_SaveStateCalls; }

bool IsStageAvailable(void*, int stage, int stageType) {
    ++g_StageCalls;
    g_Stage = stage;
    g_StageType = stageType;
    return stage == 4 && stageType == 2;
}

bool CanSpawnDoorOutline(void*, int roomIndex, std::uint32_t doorSlot) {
    ++g_DoorCalls;
    g_DoorRoom = roomIndex;
    g_DoorSlot = doorSlot;
    return roomIndex == 7 && doorSlot == 3;
}

int MethodsIndex(lua_State* state) {
    if (!lua_getmetatable(state, 1)) {
        lua_pushnil(state);
        return 1;
    }
    lua_getfield(state, -1, "__methods");
    lua_pushvalue(state, 2);
    lua_rawget(state, -2);
    return 1;
}

int LuaError(lua_State* state) {
    std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
    return 1;
}

bool Runs(lua_State* state, const char* script) {
    return luaL_loadstring(state, script) == LUA_OK &&
           lua_pcall(state, 0, 0, 0) == LUA_OK;
}
} // namespace

namespace LuaRuntime {
std::uintptr_t EngineModuleBase() noexcept { return g_ModuleBase; }
bool IsOnGameThread() noexcept { return g_OnGameThread; }
int ReportAndRecordLuaError(lua_State* state, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    lua_pushvfstring(state, format, arguments);
    va_end(arguments);
    return lua_error(state);
}
} // namespace LuaRuntime

namespace isaac::runtime {
extern const RepentogonBatch kPlayerBatch{"test-player"};
extern const RepentogonBatch kRepentogonStaticWorldBatch{"test-static-world"};
extern const RepentogonBatch kRepentogonColorBatch{"test-color"};
extern const RepentogonBatch kRepentogonRenderValueBatch{"test-render-value"};
extern const RepentogonBatch kRepentogonScoreSheetBatch{"test-score-sheet"};
extern const RepentogonBatch kRepentogonHistoryBatch{"test-history"};
extern const RepentogonBatch kRepentogonHistoryHudBatch{"test-history-hud"};
extern const RepentogonBatch kRepentogonGameStateApiBatch{"test-game-state"};
extern const RepentogonBatch kRepentogonWeaponMethodsBatch{"test-weapon-methods"};
extern const RepentogonBatch kRepentogonEntityBombBatch{"test-entity-bomb"};
extern const RepentogonBatch kRepentogonGridEntityBatch{"test-grid-entity"};
extern const RepentogonBatch kRepentogonEntityConfigBatch{"test-entity-config"};

int FieldApiHandler(lua_State*) { return 0; }
int EngineMethodHandler(lua_State*) { return 0; }
int RegisterCapsuleApi(lua_State*) { return 0; }

std::uintptr_t ResolveEngineReceiver(lua_State* state, FieldReceipt receipt,
                                     int index) {
    if (receipt == FieldReceipt::Room) {
        return luaL_testudata(state, index, LuaRuntime::kRoomMetatable)
                   ? g_Room
                   : 0;
    }
    if (receipt == FieldReceipt::Level) {
        return luaL_testudata(state, index, LuaRuntime::kLevelMetatable)
                   ? g_Level
                   : 0;
    }
    return 0;
}
} // namespace isaac::runtime

namespace isaac::runtime::repentogon {
extern const RepentogonBatch kCallbackBatch{"test-callbacks"};
bool HasNativePortAvailable() noexcept { return true; }
} // namespace isaac::runtime::repentogon

struct ExpectedApi {
    std::uint32_t id;
    const char* owner;
    const char* name;
};

static constexpr std::array<ExpectedApi, 6> kExpectedApis{{
    {0x0E036000, "Room", "TriggerOutput"},
    {0x0E036001, "Room", "GetShopItemPrice"},
    {0x0E036002, "Room", "TriggerRestock"},
    {0x0E036003, "Room", "SaveState"},
    {0x0E036004, "Level", "IsStageAvailable"},
    {0x0E036005, "Level", "CanSpawnDoorOutline"},
}};

int main() {
    std::vector<unsigned char> module(0x486E48 + 16);
    constexpr unsigned char kTriggerOutputGuard[] = {
        0xfd,0x7b,0xbc,0xa9,0xf7,0x0b,0x00,0xf9,
        0xfd,0x03,0x00,0x91,0xf6,0x57,0x02,0xa9};
    constexpr unsigned char kShopGuard[] = {
        0xff,0xc3,0x01,0xd1,0xfd,0x7b,0x02,0xa9,
        0xfd,0x83,0x00,0x91,0xfa,0x67,0x03,0xa9};
    constexpr unsigned char kRestockGuard[] = {
        0xfd,0x7b,0xbd,0xa9,0xf5,0x0b,0x00,0xf9,
        0xfd,0x03,0x00,0x91,0xf4,0x4f,0x02,0xa9};
    constexpr unsigned char kSaveGuard[] = {
        0xff,0xc3,0x05,0xd1,0xfd,0x7b,0x11,0xa9,
        0xfd,0x43,0x04,0x91,0xfc,0x6f,0x12,0xa9};
    constexpr unsigned char kStageGuard[] = {
        0xfd,0x7b,0xbc,0xa9,0xf8,0x5f,0x01,0xa9,
        0xfd,0x03,0x00,0x91,0xf6,0x57,0x02,0xa9};
    constexpr unsigned char kDoorGuard[] = {
        0xff,0x43,0x02,0xd1,0xfd,0x7b,0x06,0xa9,
        0xfd,0x83,0x01,0x91,0xf6,0x57,0x07,0xa9};
    std::memcpy(module.data() + 0x46cd18, kTriggerOutputGuard, 16);
    std::memcpy(module.data() + 0x4865b0, kShopGuard, 16);
    std::memcpy(module.data() + 0x486e48, kRestockGuard, 16);
    std::memcpy(module.data() + 0x456370, kSaveGuard, 16);
    std::memcpy(module.data() + 0x3e7b60, kStageGuard, 16);
    std::memcpy(module.data() + 0x3e8d78, kDoorGuard, 16);

    g_Room = 0x1000;
    g_Level = 0x2000;
    g_ModuleBase = reinterpret_cast<std::uintptr_t>(module.data());
    const RepentogonRoomLevelNativeTestBindings bindings{
        TriggerOutput, GetShopItemPrice, TriggerRestock, SaveState,
        IsStageAvailable, CanSpawnDoorOutline};
    SetRepentogonRoomLevelNativeTestBindings(bindings);

    for (std::size_t index = 0; index < kExpectedApis.size(); ++index) {
        const auto& descriptor = kRepentogonRoomLevelBatch.apis[index].descriptor;
        const auto& expected = kExpectedApis[index];
        if (descriptor.id != expected.id ||
            descriptor.domain != ApiDomain::Isaac ||
            descriptor.DomainByte() != (descriptor.id >> 24) ||
            std::strcmp(descriptor.owner, expected.owner) != 0 ||
            std::strcmp(descriptor.name, expected.name) != 0 ||
            kRepentogonRoomLevelBatch.apis[index].handler == nullptr) {
            return 91;
        }
    }
    if (kRepentogonRoomLevelBatch.apiCount != kExpectedApis.size() ||
        kRepentogonRoomLevelBatch.apis == nullptr ||
        kRepentogonRoomLevelBatch.initialize != nullptr ||
        std::strcmp(kRepentogonRoomLevelBatch.name, "room-level") != 0) {
        return 92;
    }

    auto* state = luaL_newstate();
    if (state == nullptr) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);

    for (const char* metatable :
         {LuaRuntime::kRoomMetatable, LuaRuntime::kLevelMetatable}) {
        luaL_newmetatable(state, metatable);
        lua_newtable(state);
        lua_setfield(state, -2, "__methods");
        lua_pushcfunction(state, MethodsIndex);
        lua_setfield(state, -2, "__index");
        lua_pop(state, 1);
    }

    const auto& catalog = DefaultRepentogonCatalog();
    bool foundRoomLevel = false;
    for (std::size_t index = 0; index < catalog.count; ++index) {
        if (&catalog.At(index) == &kRepentogonRoomLevelBatch) {
            foundRoomLevel = true;
            break;
        }
    }
    if (!foundRoomLevel) return 95;
    BeginRepentogonEnvironment(state, true, catalog);
    luaL_getmetatable(state, LuaRuntime::kRoomMetatable);
    lua_getfield(state, -1, "__methods");
    static_cast<void>(AttachRepentogonOwnerMethods(state, "Room"));
    lua_pop(state, 2);
    luaL_getmetatable(state, LuaRuntime::kLevelMetatable);
    lua_getfield(state, -1, "__methods");
    static_cast<void>(AttachRepentogonOwnerMethods(state, "Level"));
    lua_pop(state, 2);
    CompleteRepentogonEnvironment(state);

    lua_newuserdata(state, 1);
    luaL_getmetatable(state, LuaRuntime::kRoomMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "room");
    lua_newuserdata(state, 1);
    luaL_getmetatable(state, LuaRuntime::kLevelMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "level");

    const char* script = R"lua(
local triggerOutput = getmetatable(room).__methods.TriggerOutput
local stageAvailable = getmetatable(level).__methods.IsStageAvailable
assert(not pcall(function() triggerOutput(level, 0) end))
assert(not pcall(function() stageAvailable(room, 4, 2) end))
room:TriggerOutput(0)
room:TriggerOutput(9)
assert(not pcall(function() room:TriggerOutput(10) end))
assert(not pcall(function() room:TriggerOutput(-1) end))
assert(room:GetShopItemPrice(10, 20, -30) == 321)
assert(not pcall(function() room:GetShopItemPrice('x', 20, 30) end))
room:TriggerRestock(5, 2)
room:SaveState()
assert(level:IsStageAvailable(4, 2) == true)
assert(level:IsStageAvailable(5, 2) == false)
assert(level:CanSpawnDoorOutline(7, 3) == true)
assert(level:CanSpawnDoorOutline(8, 2) == false)
assert(not pcall(function() level:CanSpawnDoorOutline(7, 8) end))
assert(not pcall(function() level:CanSpawnDoorOutline(7, -1) end))
)lua";
    if (!Runs(state, script)) return LuaError(state);
    if (g_TriggerOutputCalls != 2 || g_Output != 9 ||
        g_ShopPriceCalls != 1 || g_PriceVariant != 10 ||
        g_PriceSubtype != 20 || g_PriceID != -30 ||
        g_RestockCalls != 1 || g_RestockGrid != 5 || g_RestockShop != 2 ||
        g_SaveStateCalls != 1 || g_StageCalls != 2 ||
        g_Stage != 5 || g_StageType != 2 ||
        g_DoorCalls != 2 || g_DoorRoom != 8 || g_DoorSlot != 2) {
        return 93;
    }

    g_OnGameThread = false;
    if (!Runs(state,
              "assert(not pcall(function() room:TriggerOutput(0) end));"
              "assert(not pcall(function() level:IsStageAvailable(1, 0) end))")) {
        return LuaError(state);
    }
    g_OnGameThread = true;

    struct GuardCase {
        std::size_t offset;
        const char* call;
    };
    constexpr GuardCase guards[] = {
        {0x46cd18, "room:TriggerOutput(0)"},
        {0x4865b0, "room:GetShopItemPrice(1, 2, 3)"},
        {0x486e48, "room:TriggerRestock(1, 2)"},
        {0x456370, "room:SaveState()"},
        {0x3e7b60, "level:IsStageAvailable(1, 0)"},
        {0x3e8d78, "level:CanSpawnDoorOutline(1, 0)"},
    };
    const auto outputCalls = g_TriggerOutputCalls;
    const auto shopCalls = g_ShopPriceCalls;
    const auto restockCalls = g_RestockCalls;
    const auto saveCalls = g_SaveStateCalls;
    const auto stageCalls = g_StageCalls;
    const auto doorCalls = g_DoorCalls;
    for (const auto& guard : guards) {
        module[guard.offset] ^= 1;
        SetRepentogonRoomLevelNativeTestBindings(bindings);
        std::array<char, 256> script{};
        std::snprintf(
            script.data(), script.size(),
            "local ok,e=pcall(function()%s end);"
            "assert(not ok and tostring(e):find('guard'))",
            guard.call);
        if (!Runs(state, script.data())) return LuaError(state);
        module[guard.offset] ^= 1;
        SetRepentogonRoomLevelNativeTestBindings(bindings);
    }
    if (g_TriggerOutputCalls != outputCalls ||
        g_ShopPriceCalls != shopCalls ||
        g_RestockCalls != restockCalls ||
        g_SaveStateCalls != saveCalls ||
        g_StageCalls != stageCalls ||
        g_DoorCalls != doorCalls) {
        return 94;
    }

    SuspendRepentogonEnvironment(state);
    lua_close(state);
    EndRepentogonEnvironment(state);
    g_ModuleBase = 0;
    return 0;
}
'''


class RepentogonRoomLevelApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(
            prefix="repentogon-room-level-")
        workdir = test_support.prepare_harness_directory(
            Path(cls.temporary.name))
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
            for source in (
                harness,
                API_SOURCE,
                NATIVE_SOURCE,
                ENVIRONMENT_SOURCE,
                OWNER_BINDING_SOURCE,
                API_CATALOG_SOURCE,
            )
        ]
        objects += test_support.lua_harness_objects(SOURCE, workdir)
        cls.binary = workdir / "harness"
        build = subprocess.run(
            ["c++", *flags, *(str(path) for path in objects), "-lm",
             "-o", str(cls.binary)],
            text=True,
            capture_output=True,
        )
        if build.returncode != 0:
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def test_room_level_family(self):
        result = subprocess.run(
            [str(self.binary)], text=True, capture_output=True)
        self.assertEqual(
            result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
