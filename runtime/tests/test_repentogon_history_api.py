"""REPENTOGON History and HistoryItem use the pinned Switch layout."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
LUA_SOURCE = ROOT / "runtime" / "src" / "interfaces" / "lua"
API_SOURCE = LUA_SOURCE / "repentogon_history_api.cpp"
NATIVE_SOURCE = LUA_SOURCE / "api100_native.cpp"
ENVIRONMENT_SOURCE = LUA_SOURCE / "repentogon_environment.cpp"
OWNER_BINDING_SOURCE = LUA_SOURCE / "owner_binding.cpp"
API_CATALOG_SOURCE = LUA_SOURCE / "api_catalog.cpp"


HARNESS = r'''
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_history_api.hpp"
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
std::uintptr_t g_Player{};
std::uintptr_t g_ModuleBase{};
bool g_OnGameThread = true;
LuaRuntime::EntityLifetimeToken* g_Token{};
std::size_t g_RemoveCalls{};
std::uintptr_t g_RemoveSelf{};
int g_RemoveIndex = -1;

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

void WriteItem(std::vector<unsigned char>& history, std::size_t index,
               std::int32_t time, bool trinket, std::int32_t itemID,
               std::int32_t levelStage, std::int32_t stageType,
               std::int32_t roomType, std::int32_t itemPoolType) {
    const auto offset = index * 0x1c;
    Write<std::int32_t>(history, offset + 0x00, time);
    Write<std::uint8_t>(history, offset + 0x04, trinket ? 1 : 0);
    Write<std::int32_t>(history, offset + 0x08, itemID);
    Write<std::int32_t>(history, offset + 0x0c, levelStage);
    Write<std::int32_t>(history, offset + 0x10, stageType);
    Write<std::int32_t>(history, offset + 0x14, roomType);
    Write<std::int32_t>(history, offset + 0x18, itemPoolType);
}

bool RemoveHistoryItemByIndex(void* object, int index) {
    ++g_RemoveCalls;
    g_RemoveSelf = reinterpret_cast<std::uintptr_t>(object);
    g_RemoveIndex = index;
    auto* header = static_cast<std::uintptr_t*>(object);
    const auto begin = header[0];
    const auto end = header[1];
    const auto count = static_cast<std::size_t>((end - begin) / 0x1c);
    if (index < 0 || static_cast<std::size_t>(index) >= count) return false;
    const auto source = begin + static_cast<std::size_t>(index + 1) * 0x1c;
    const auto destination = begin + static_cast<std::size_t>(index) * 0x1c;
    const auto amount = static_cast<std::size_t>(count - index - 1) * 0x1c;
    if (amount != 0) std::memmove(
        reinterpret_cast<void*>(destination),
        reinterpret_cast<const void*>(source), amount);
    header[1] = end - 0x1c;
    return true;
}

int PlayerIndex(lua_State* state) {
    if (!lua_getmetatable(state, 1)) {
        lua_pushnil(state);
        return 1;
    }
    lua_getfield(state, -1, "__methods");
    lua_pushvalue(state, 2);
    lua_rawget(state, -2);
    return 1;
}

int GetUservalue(lua_State* state) {
    lua_getuservalue(state, 1);
    return 1;
}

int SetUservalue(lua_State* state) {
    lua_pushvalue(state, 2);
    lua_setuservalue(state, 1);
    return 0;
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
extern const RepentogonBatch kRepentogonGameStateApiBatch{"test-game-state"};
extern const RepentogonBatch kRepentogonWeaponMethodsBatch{"test-weapon-methods"};
extern const RepentogonBatch kRepentogonEntityBombBatch{"test-entity-bomb"};
extern const RepentogonBatch kRepentogonGridEntityBatch{"test-grid-entity"};
extern const RepentogonBatch kRepentogonEntityConfigBatch{"test-entity-config"};

int FieldApiHandler(lua_State*) { return 0; }
int EngineMethodHandler(lua_State*) { return 0; }
int RegisterCapsuleApi(lua_State*) { return 0; }

LuaRuntime::EntityLifetimeToken* PushEntityLifetimeToken(
    lua_State* state, std::uintptr_t entity) {
    auto* token = static_cast<LuaRuntime::EntityLifetimeToken*>(
        lua_newuserdata(state, sizeof(LuaRuntime::EntityLifetimeToken)));
    *token = {};
    token->entity = entity;
    token->alive = true;
    g_Token = token;
    return token;
}

bool EntityLifetimeAlive(
    const LuaRuntime::EntityLifetimeToken* token) noexcept {
    return token != nullptr && token->alive;
}

std::uintptr_t ResolveEngineReceiver(lua_State* state, FieldReceipt receipt,
                                     int index) {
    if (receipt != FieldReceipt::EntityPlayer ||
        luaL_testudata(state, index, LuaRuntime::kEntityPlayerMetatable) ==
            nullptr) {
        return 0;
    }
    return g_Player;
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

static constexpr std::array<ExpectedApi, 12> kExpectedApis{{
    {0x0E035000, "EntityPlayer", "GetHistory"},
    {0x0E035001, "History", "RemoveHistoryItemByIndex"},
    {0x0E035002, "History", "GetCollectiblesHistory"},
    {0x0E035003, "History", "SearchCollectibles"},
    {0x0E035004, "History", "SearchTrinkets"},
    {0x0E035005, "HistoryItem", "GetTime"},
    {0x0E035006, "HistoryItem", "GetItemID"},
    {0x0E035007, "HistoryItem", "GetLevelStage"},
    {0x0E035008, "HistoryItem", "GetStageType"},
    {0x0E035009, "HistoryItem", "GetRoomType"},
    {0x0E03500A, "HistoryItem", "GetItemPoolType"},
    {0x0E03500B, "HistoryItem", "IsTrinket"},
}};

int main() {
    constexpr std::size_t kHistoryOffset = 0x24d0;
    constexpr std::size_t kItemSize = 0x1c;
    std::vector<unsigned char> module(0x399740 + 16);
    std::vector<unsigned char> player(kHistoryOffset + 0x20);
    std::vector<unsigned char> history(5 * kItemSize);
    constexpr unsigned char kRemoveGuard[] = {
        0xfd,0x7b,0xbd,0xa9,0xf6,0x57,0x01,0xa9,
        0xfd,0x03,0x00,0x91,0xf4,0x4f,0x02,0xa9};
    std::memcpy(module.data() + 0x399740, kRemoveGuard,
                sizeof(kRemoveGuard));

    WriteItem(history, 0, -5, false, 10, 1, 2, 3, 4);
    WriteItem(history, 1, 20, false, 20, 2, 3, 4, 5);
    WriteItem(history, 2, 35, true, 0x8005, 3, 4, 5, 6);
    WriteItem(history, 3, 40, true, 0x8007, 4, 5, 6, 7);
    WriteItem(history, 4, 55, false, 30, 5, 6, 7, 8);

    const auto historyAddress =
        reinterpret_cast<std::uintptr_t>(player.data()) + kHistoryOffset;
    Write<std::uintptr_t>(player, kHistoryOffset + 0x00,
                          reinterpret_cast<std::uintptr_t>(history.data()));
    Write<std::uintptr_t>(player, kHistoryOffset + 0x08,
                          reinterpret_cast<std::uintptr_t>(history.data()) +
                              history.size());
    Write<std::uintptr_t>(player, kHistoryOffset + 0x10,
                          reinterpret_cast<std::uintptr_t>(history.data()) +
                              history.size() + 2 * kItemSize);
    Write<std::uint8_t>(player, kHistoryOffset + 0x18, 0);

    g_Player = reinterpret_cast<std::uintptr_t>(player.data());
    g_ModuleBase = reinterpret_cast<std::uintptr_t>(module.data());
    SetRepentogonHistoryNativeTestBindings({RemoveHistoryItemByIndex});

    for (std::size_t index = 0; index < kExpectedApis.size(); ++index) {
        const auto& descriptor = kRepentogonHistoryBatch.apis[index].descriptor;
        const auto& expected = kExpectedApis[index];
        if (descriptor.id != expected.id ||
            descriptor.domain != ApiDomain::Isaac ||
            descriptor.DomainByte() != (descriptor.id >> 24) ||
            std::strcmp(descriptor.owner, expected.owner) != 0 ||
            std::strcmp(descriptor.name, expected.name) != 0 ||
            kRepentogonHistoryBatch.apis[index].handler == nullptr) {
            return 91;
        }
    }
    if (kRepentogonHistoryBatch.apiCount != kExpectedApis.size() ||
        kRepentogonHistoryBatch.apis == nullptr ||
        kRepentogonHistoryBatch.initialize == nullptr ||
        std::strcmp(kRepentogonHistoryBatch.name, "history") != 0) {
        return 92;
    }

    auto* state = luaL_newstate();
    if (state == nullptr) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);
    lua_pushcfunction(state, GetUservalue);
    lua_setglobal(state, "getUservalue");
    lua_pushcfunction(state, SetUservalue);
    lua_setglobal(state, "setUservalue");

    luaL_newmetatable(state, LuaRuntime::kEntityPlayerMetatable);
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, PlayerIndex);
    lua_setfield(state, -2, "__index");
    lua_pop(state, 1);

    const auto& catalog = DefaultRepentogonCatalog();
    bool foundHistory = false;
    for (std::size_t index = 0; index < catalog.count; ++index) {
        if (&catalog.At(index) == &kRepentogonHistoryBatch) {
            foundHistory = true;
            break;
        }
    }
    if (!foundHistory) return 93;

    BeginRepentogonEnvironment(state, true, catalog);
    luaL_getmetatable(state, LuaRuntime::kEntityPlayerMetatable);
    lua_getfield(state, -1, "__methods");
    static_cast<void>(AttachRepentogonOwnerMethods(state, "EntityPlayer"));
    lua_pop(state, 2);
    CompleteRepentogonEnvironment(state);

    auto* entity = static_cast<LuaRuntime::EntityHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::EntityHandle)));
    *entity = {};
    entity->entity = player.data();
    luaL_getmetatable(state, LuaRuntime::kEntityPlayerMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "player");
    luaL_newmetatable(state, "EntityNPC");
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pop(state, 1);
    lua_newuserdata(state, sizeof(LuaRuntime::EntityHandle));
    luaL_getmetatable(state, "EntityNPC");
    lua_setmetatable(state, -2);
    lua_setglobal(state, "npc");

    const char* script = R"lua(
assert(type(History) == 'table' and type(HistoryItem) == 'table')
assert(type(getmetatable(History).__class) == 'table')
local getHistory = getmetatable(player).__methods.GetHistory
assert(type(getHistory) == 'function')
assert(not pcall(function() getHistory(npc) end))
h = player:GetHistory()
assert(type(h) == 'userdata' and getmetatable(h).__type == 'History')
all = h:GetCollectiblesHistory()
assert(#all == 5)
assert(getmetatable(all[1]).__type == 'HistoryItem')
assert(all[1]:GetTime() == -5)
assert(all[1]:GetItemID() == 10)
assert(all[1]:GetLevelStage() == 1)
assert(all[1]:GetStageType() == 2)
assert(all[1]:GetRoomType() == 3)
assert(all[1]:GetItemPoolType() == 4)
assert(all[1]:IsTrinket() == false)
assert(all[3]:GetItemID() == 0x8005)
assert(all[3]:IsTrinket() == true)

assert(#h:SearchCollectibles() == 3)
assert(#h:SearchCollectibles(10) == 1)
assert(#h:SearchCollectibles(10.0) == 1)
assert(#h:SearchCollectibles({10, 30, 'skip', 10.0}) == 2)
assert(#h:SearchCollectibles({10.0}) == 3)
assert(#h:SearchCollectibles({}) == 3)
assert(#h:SearchCollectibles(nil) == 3)
assert(#h:SearchCollectibles(0x8000 | 10) == 0)
assert(#h:SearchCollectibles({0x8000 | 10}) == 0)
assert(#h:SearchCollectibles({[10] = true, 20, 30}) == 2)

assert(#h:SearchTrinkets() == 2)
assert(#h:SearchTrinkets(5) == 1)
assert(#h:SearchTrinkets(0x8000 | 5) == 1)
assert(#h:SearchTrinkets({0x8000 | 5}) == 1)
assert(#h:SearchTrinkets({0x8005, 0x8007, 9999}) == 2)
assert(#h:SearchTrinkets({}) == 2)
assert(not pcall(function() h:SearchCollectibles(function() end) end))
assert(#h:SearchCollectibles(10) == 1)

assert(h:RemoveHistoryItemByIndex(-1) == false)
assert(h:RemoveHistoryItemByIndex(-2147483648) == false)
assert(h:RemoveHistoryItemByIndex(0) == true)
assert(all[1]:GetItemID() == 10)
local after = h:GetCollectiblesHistory()
assert(#after == 4 and after[1]:GetItemID() == 20)
assert(h:RemoveHistoryItemByIndex(99) == false)
hToken = getUservalue(h)
assert(type(hToken) == 'userdata')
setUservalue(h, nil)
assert(not pcall(function() h:GetCollectiblesHistory() end))
setUservalue(h, player)
assert(not pcall(function() h:GetCollectiblesHistory() end))
setUservalue(h, hToken)
assert(#h:GetCollectiblesHistory() == 4)
)lua";
    if (!Runs(state, script)) return LuaError(state);
    if (g_RemoveCalls != 2 || g_RemoveSelf != historyAddress ||
        g_RemoveIndex != 99) {
        return 94;
    }

    if (g_Token == nullptr) return 95;
    g_Token->alive = false;
    if (!Runs(state,
              "local ok=pcall(function() h:GetCollectiblesHistory() end);"
              "assert(not ok);"
              "assert(all[1]:GetItemID() == 10)")) {
        return LuaError(state);
    }
    g_Token->alive = true;

    g_OnGameThread = false;
    if (!Runs(state,
              "local ok=pcall(function() h:SearchCollectibles() end);"
              "assert(not ok);"
              "assert(all[1]:GetTime() == -5)")) {
        return LuaError(state);
    }
    g_OnGameThread = true;

    const auto end = Read<std::uintptr_t>(player, kHistoryOffset + 0x08);
    Write<std::uintptr_t>(player, kHistoryOffset + 0x08,
                          Read<std::uintptr_t>(player,
                                               kHistoryOffset + 0x00) + 27);
    if (!Runs(state,
              "local ok,e=pcall(function() h:GetCollectiblesHistory() end);"
              "assert(not ok and tostring(e):find('History'))")) {
        return LuaError(state);
    }
    Write<std::uintptr_t>(player, kHistoryOffset + 0x08, end);

    const auto begin = Read<std::uintptr_t>(player, kHistoryOffset + 0x00);
    const auto capacity =
        Read<std::uintptr_t>(player, kHistoryOffset + 0x10);
    Write<std::uintptr_t>(player, kHistoryOffset + 0x00, 0);
    Write<std::uintptr_t>(player, kHistoryOffset + 0x08, 0);
    Write<std::uintptr_t>(player, kHistoryOffset + 0x10, 0);
    if (!Runs(state, "assert(#h:GetCollectiblesHistory() == 0)")) {
        return LuaError(state);
    }
    Write<std::uintptr_t>(player, kHistoryOffset + 0x00, begin);
    Write<std::uintptr_t>(player, kHistoryOffset + 0x08, end);
    Write<std::uintptr_t>(player, kHistoryOffset + 0x10, capacity);

    module[0x399740] ^= 1;
    SetRepentogonHistoryNativeTestBindings({RemoveHistoryItemByIndex});
    if (!Runs(state,
              "local ok,e=pcall(function() "
              "h:RemoveHistoryItemByIndex(0) end);"
              "assert(not ok and tostring(e):find('guard'))")) {
        return LuaError(state);
    }
    if (g_RemoveCalls != 2) return 96;

    SuspendRepentogonEnvironment(state);
    lua_close(state);
    EndRepentogonEnvironment(state);
    g_ModuleBase = 0;
    return 0;
}
'''


class RepentogonHistoryApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(
            prefix="repentogon-history-")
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

    def test_history_family(self):
        result = subprocess.run(
            [str(self.binary)], text=True, capture_output=True)
        self.assertEqual(
            result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
