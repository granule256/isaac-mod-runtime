"""REPENTOGON EntityBomb fields use the pinned Switch class layout."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
LUA_SOURCE = ROOT / "runtime" / "src" / "interfaces" / "lua"
API_SOURCE = LUA_SOURCE / "repentogon_entity_bomb_api.cpp"


HARNESS = r'''
#include "interfaces/lua/entity_lifetime.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_entity_bomb_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "lua_object_handles.hpp"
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
#include <string>
#include <vector>

using namespace isaac::runtime;

namespace {
std::uintptr_t g_ModuleBase{};
std::uintptr_t g_Bomb{};
bool g_EntityAlive = true;
std::size_t g_SpriteCalls{};
std::array<std::uintptr_t, 5> g_Sprites{};
std::size_t g_WarningCount{};
std::array<std::string, 4> g_Warnings{};

template <typename T>
void Write(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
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
} // namespace LuaRuntime

namespace isaac::runtime {
std::size_t AttachRepentogonOwnerMethods(lua_State*, const char*) { return 0; }

std::uintptr_t EntityPointerArgument(lua_State*, int) noexcept {
    return g_EntityAlive ? g_Bomb : 0;
}

int PushEngineConfigSpriteHandle(lua_State* state, void* sprite) {
    const auto address = engine_memory::AddressOf(sprite);
    if (g_SpriteCalls < g_Sprites.size()) g_Sprites[g_SpriteCalls] = address;
    ++g_SpriteCalls;
    auto* handle = static_cast<LuaRuntime::SpriteHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::SpriteHandle)));
    *handle = {};
    handle->sprite = sprite;
    handle->source = LuaRuntime::kSpriteSourceEngineConfig;
    luaL_getmetatable(state, LuaRuntime::kSpriteMetatable);
    lua_setmetatable(state, -2);
    return 1;
}
} // namespace isaac::runtime

static int EntityBombIndex(lua_State* state) {
    if (!lua_getmetatable(state, 1)) {
        lua_pushnil(state);
        return 1;
    }
    lua_getfield(state, -1, "__methods");
    lua_pushvalue(state, 2);
    lua_rawget(state, -2);
    return 1;
}

static int EntityBombNewIndex(lua_State* state) {
    return luaL_error(state, "EntityBomb has no writable fields");
}

static void CaptureWarning(const char* text, std::size_t length) {
    if (g_WarningCount < g_Warnings.size()) {
        g_Warnings[g_WarningCount].assign(text, length);
    }
    ++g_WarningCount;
}

static int LuaError(lua_State* state) {
    std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
    return 1;
}

static bool Runs(lua_State* state, const char* script) {
    return luaL_loadstring(state, script) == LUA_OK &&
           lua_pcall(state, 0, 0, 0) == LUA_OK;
}

int main() {
    constexpr std::uintptr_t kSpriteOffset = 0x458;
    constexpr std::size_t kSpriteStride = 0x158;
    constexpr std::uintptr_t kHitListOffset = 0xb10;
    std::vector<unsigned char> module(0x7f000);
    std::vector<unsigned char> bomb(kHitListOffset + 3 * sizeof(std::uintptr_t));
    std::vector<std::uint32_t> hitList{11, 0x80000000U, 37};

    constexpr unsigned char kInitGuard[] = {
        0xfd,0x7b,0xbe,0xa9,0xf3,0x0b,0x00,0xf9,
        0xfd,0x03,0x00,0x91,0xf3,0x03,0x00,0xaa};
    constexpr unsigned char kInstalledHook[] = {
        0x50,0x00,0x00,0x58,0x00,0x02,0x1f,0xd6,
        0,0,0,0,0,0,0,0};
    constexpr unsigned char kLoadCostumesGuard[] = {
        0xe8,0x0f,0x19,0xfc,0xfd,0x7b,0x01,0xa9,
        0xfd,0x43,0x00,0x91,0xfc,0x6f,0x02,0xa9};
    constexpr unsigned char kSetScaleGuard[] = {
        0x28,0x00,0x80,0x52,0x00,0x24,0x04,0xbd,
        0x08,0x5c,0x11,0x39,0xc0,0x03,0x5f,0xd6};
    std::memcpy(module.data() + 0x7ae98, kInitGuard, 16);
    std::memcpy(module.data() + 0x7b21c, kInstalledHook, 16);
    std::memcpy(module.data() + 0x7dd8c, kLoadCostumesGuard, 16);
    std::memcpy(module.data() + 0x7eacc, kSetScaleGuard, 16);
    std::memcpy(module.data() + 0x7eadc, kInstalledHook, 16);

    g_ModuleBase = reinterpret_cast<std::uintptr_t>(module.data());
    g_Bomb = reinterpret_cast<std::uintptr_t>(bomb.data());
    Write<std::uintptr_t>(bomb, 0, g_ModuleBase + kEntityBombVtableOffset);
    Write<std::uint32_t>(bomb, kEntityTypeOffset, kEntityTypeBomb);
    Write<std::int32_t>(bomb, 0x400, 1234567);
    Write<float>(bomb, 0x40c, -3.5F);
    Write<float>(bomb, 0x410, 0.125F);
    Write<float>(bomb, 0x418, 42.25F);
    Write<float>(bomb, 0x41c, 2.75F);
    Write<float>(bomb, 0x424, 0.625F);
    Write<std::uint8_t>(bomb, 0x454, 1);
    Write<std::uint8_t>(bomb, 0x457, 0);
    Write<std::uintptr_t>(bomb, kHitListOffset,
                          reinterpret_cast<std::uintptr_t>(hitList.data()));
    Write<std::uintptr_t>(bomb, kHitListOffset + 8,
                          reinterpret_cast<std::uintptr_t>(hitList.data() + hitList.size()));
    Write<std::uintptr_t>(bomb, kHitListOffset + 16,
                          reinterpret_cast<std::uintptr_t>(hitList.data() + hitList.size()));

    auto* state = luaL_newstate();
    if (state == nullptr) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);

    luaL_newmetatable(state, LuaRuntime::kSpriteMetatable);
    lua_pop(state, 1);
    luaL_newmetatable(state, LuaRuntime::kEntityBombMetatable);
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, EntityBombIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, EntityBombNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pop(state, 1);

    SetRepentogonEntityBombApiNativeTestBindings({CaptureWarning});

    static constexpr std::array<const char*, 21> kExpectedNames{{
        "GetCostumeLayerSprite", "GetExplosionCountdown", "GetFallAcceleration",
        "GetFallingSpeed", "GetFallSpeed", "GetHeight", "GetHitList",
        "GetRocketAngle", "GetRocketSpeed", "GetScale", "IsLoadingCostumes",
        "IsPrismTouched", "SetFallAcceleration", "SetFallingSpeed",
        "SetFallSpeed", "SetHeight", "SetLoadCostumes", "SetPrismTouched",
        "SetRocketAngle", "SetRocketSpeed", "SetScale",
    }};
    if (kRepentogonEntityBombBatch.apiCount != kExpectedNames.size() ||
        kRepentogonEntityBombBatch.apis == nullptr ||
        std::strcmp(kRepentogonEntityBombBatch.name, "entity-bomb") != 0) {
        return 91;
    }
    for (std::size_t index = 0; index < kExpectedNames.size(); ++index) {
        const auto& descriptor = kRepentogonEntityBombBatch.apis[index].descriptor;
        if (descriptor.id != 0x0E034000U + index ||
            descriptor.domain != ApiDomain::Isaac ||
            descriptor.DomainByte() != (descriptor.id >> 24) ||
            std::strcmp(descriptor.owner, "EntityBomb") != 0 ||
            std::strcmp(descriptor.name, kExpectedNames[index]) != 0 ||
            kRepentogonEntityBombBatch.apis[index].handler == nullptr) {
            return 92;
        }
    }
    if (RegisterRepentogonEntityBombApi(state) != 0) return 93;

    lua_newuserdata(state, sizeof(LuaRuntime::EntityHandle));
    auto* handle = static_cast<LuaRuntime::EntityHandle*>(lua_touserdata(state, -1));
    *handle = {};
    handle->entity = bomb.data();
    luaL_getmetatable(state, LuaRuntime::kEntityBombMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "bomb");

    const char* script = R"lua(
local b=bomb
assert(type(b.GetCostumeLayerSprite)=='function')
assert(b:GetExplosionCountdown()==1234567)
assert(b:GetFallSpeed()==-3.5)
assert(b:GetHeight()==-3.5)
assert(b:GetFallAcceleration()==0.125)
assert(b:GetFallingSpeed()==0.125)
assert(b:GetRocketAngle()==42.25)
assert(b:GetRocketSpeed()==2.75)
assert(b:GetScale()==0.625)
assert(b:IsPrismTouched())
assert(not b:IsLoadingCostumes())

b:SetFallSpeed(4.5)
assert(b:GetFallSpeed()==4.5)
b:SetHeight(5.5)
assert(b:GetHeight()==5.5 and b:GetFallSpeed()==5.5)
b:SetFallAcceleration(0.25)
assert(b:GetFallAcceleration()==0.25)
b:SetFallingSpeed(0.5)
assert(b:GetFallingSpeed()==0.5 and b:GetFallAcceleration()==0.5)
b:SetRocketAngle(90)
assert(b:GetRocketAngle()==90)
b:SetRocketSpeed(7)
assert(b:GetRocketSpeed()==7)
b:SetScale(1.25)
assert(b:GetScale()==1.25)
b:SetPrismTouched(false)
assert(not b:IsPrismTouched())
b:SetLoadCostumes()
assert(b:IsLoadingCostumes())
b:SetLoadCostumes(false)
assert(not b:IsLoadingCostumes())

local hits=b:GetHitList()
assert(#hits==3 and hits[1]==11 and hits[2]==-2147483648 and hits[3]==37)
assert(not pcall(function() b:GetCostumeLayerSprite(-1) end))
assert(not pcall(function() b:GetCostumeLayerSprite(5) end))
assert(not pcall(function() b:SetPrismTouched(1) end))
assert(not pcall(function() b:SetLoadCostumes(1) end))
)lua";
    if (!Runs(state, script)) return LuaError(state);

    if (g_WarningCount != 2 ||
        g_Warnings[0].find("Get/SetHeight is deprecated") == std::string::npos ||
        g_Warnings[1].find("Get/SetFallingSpeed is deprecated") == std::string::npos) {
        return 94;
    }

    Write<std::uintptr_t>(bomb, kHitListOffset,
                          reinterpret_cast<std::uintptr_t>(hitList.data()));
    Write<std::uintptr_t>(bomb, kHitListOffset + 8,
                          reinterpret_cast<std::uintptr_t>(hitList.data()));
    Write<std::uintptr_t>(bomb, kHitListOffset + 16,
                          reinterpret_cast<std::uintptr_t>(hitList.data()));
    if (!Runs(state, "local hits=bomb:GetHitList(); assert(#hits==0)")) {
        return 100;
    }
    Write<std::uintptr_t>(bomb, kHitListOffset + 8,
                          reinterpret_cast<std::uintptr_t>(hitList.data() + hitList.size()));


    const char* costume = R"lua(
for i=0,4 do assert(bomb:GetCostumeLayerSprite(i)~=nil) end
)lua";
    if (!Runs(state, costume)) return LuaError(state);
    if (g_SpriteCalls != 5) return 95;
    for (std::size_t index = 0; index < g_Sprites.size(); ++index) {
        if (g_Sprites[index] != g_Bomb + kSpriteOffset + index * kSpriteStride) {
            return 96;
        }
    }

    module[0x7ae98] ^= 1;
    SetRepentogonEntityBombApiNativeTestBindings({CaptureWarning});
    if (!Runs(state,
              "local ok=pcall(function() return bomb:GetScale() end);"
              "assert(not ok)")) return 97;
    module[0x7ae98] ^= 1;
    SetRepentogonEntityBombApiNativeTestBindings({CaptureWarning});

    Write<std::uint32_t>(bomb, kEntityTypeOffset, 5);
    if (!Runs(state,
              "local ok=pcall(function() return bomb:GetScale() end);"
              "assert(not ok)")) return 98;
    Write<std::uint32_t>(bomb, kEntityTypeOffset, kEntityTypeBomb);

    g_EntityAlive = false;
    if (!Runs(state,
              "local ok=pcall(function() return bomb:GetHitList() end);"
              "assert(not ok)")) return 99;

    lua_close(state);
    g_ModuleBase = 0;
    return 0;
}
'''


class RepentogonEntityBombApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="repentogon-entity-bomb-")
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
            for source in (harness, API_SOURCE)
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

    def test_entity_bomb_field_family(self):
        result = subprocess.run([str(self.binary)], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
