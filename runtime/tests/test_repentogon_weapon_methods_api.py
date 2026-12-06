"""REPENTOGON Weapon methods use the pinned Switch layout and entries."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
LUA_SOURCE = ROOT / "runtime" / "src" / "interfaces" / "lua"
API_SOURCE = LUA_SOURCE / "repentogon_weapon_methods_api.cpp"
NATIVE_SOURCE = LUA_SOURCE / "api100_native.cpp"


HARNESS = r'''
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_weapon_methods_api.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/vector_api.hpp"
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
#include <string>
#include <vector>

using namespace isaac::runtime;

namespace {
std::uintptr_t g_ModuleBase{};
std::uintptr_t g_Owner{};
std::uintptr_t g_MainEntity{};
bool g_LifetimeAlive = true;
std::size_t g_PlayCalls{};
std::size_t g_ClearCalls{};
std::size_t g_HeadCalls{};
std::uint32_t g_PlayItem{};
int g_PlayAnim{};
LuaRuntime::VectorHandle g_PlayDirection{};
float g_PlayCharge{};
std::uint32_t g_ClearItem{};
int g_HeadTime{};

template <typename T>
void Write(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

float GetMaxCharge(void*) { return 5.5F; }
void* GetMainEntity(void*) {
    return reinterpret_cast<void*>(g_MainEntity);
}

bool IsAxisAligned(void*) { return true; }

void PlayItemAnim(void*, std::uint32_t item, int anim,
                  const LuaRuntime::VectorHandle& direction, float charge) {
    ++g_PlayCalls;
    g_PlayItem = item;
    g_PlayAnim = anim;
    g_PlayDirection = direction;
    g_PlayCharge = charge;
}

bool IsItemAnimFinished(void*, std::uint32_t item) { return item == 73; }

void ClearItemAnim(void*, std::uint32_t item) {
    ++g_ClearCalls;
    g_ClearItem = item;
}

void SetHeadLockTime(void*, int time) {
    ++g_HeadCalls;
    g_HeadTime = time;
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

LuaRuntime::VectorHandle* RequireVectorArgument(lua_State* state, int index) {
    void* value = luaL_testudata(state, index, LuaRuntime::kVectorMetatable);
    if (value == nullptr || lua_rawlen(state, index) !=
            sizeof(LuaRuntime::VectorHandle)) {
        luaL_argerror(state, index, "Vector expected");
    }
    return static_cast<LuaRuntime::VectorHandle*>(value);
}

void PushLuaVector(lua_State* state, float x, float y) {
    auto* value = static_cast<LuaRuntime::VectorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::VectorHandle)));
    *value = {x, y};
    luaL_getmetatable(state, LuaRuntime::kVectorMetatable);
    lua_setmetatable(state, -2);
}

bool IsLiveEntityPointer(std::uintptr_t candidate) noexcept {
    return candidate == g_Owner || candidate == g_MainEntity;
}

void PushEntityCallbackArgument(lua_State* state, std::uintptr_t entity) noexcept {
    lua_pushinteger(state, entity);
}

bool EntityLifetimeAlive(const LuaRuntime::EntityLifetimeToken* token) noexcept {
    return g_LifetimeAlive && token != nullptr;
}
} // namespace isaac::runtime

struct ExpectedApi {
    std::uint32_t id;
    const char* name;
};

static constexpr std::array<ExpectedApi, 17> kExpectedApis{{
    {0x0E033000, "ClearItemAnim"},
    {0x0E033001, "GetCharge"},
    {0x0E033002, "GetDirection"},
    {0x0E033003, "GetFireDelay"},
    {0x0E033004, "GetMainEntity"},
    {0x0E033005, "GetMaxCharge"},
    {0x0E033006, "GetMaxFireDelay"},
    {0x0E033007, "GetModifiers"},
    {0x0E033008, "GetNumFired"},
    {0x0E033009, "GetOwner"},
    {0x0E03300A, "IsAxisAligned"},
    {0x0E03300B, "IsItemAnimFinished"},
    {0x0E03300C, "PlayItemAnim"},
    {0x0E03300D, "SetCharge"},
    {0x0E03300E, "SetFireDelay"},
    {0x0E03300F, "SetHeadLockTime"},
    {0x0E033010, "SetModifiers"},
}};

struct WeaponRef {
    LuaRuntime::EntityLifetimeToken* lifetime;
    std::uintptr_t player;
    std::uintptr_t pointer;
    std::uintptr_t base;
    unsigned slot;
};

static int WeaponIndex(lua_State* state) {
    if (!lua_getmetatable(state, 1)) {
        lua_pushnil(state);
        return 1;
    }
    lua_getfield(state, -1, "__methods");
    lua_pushvalue(state, 2);
    lua_rawget(state, -2);
    return 1;
}

static int WeaponNewIndex(lua_State* state) {
    return luaL_error(state, "Weapon has no public writable fields");
}

static int TestVectorIndex(lua_State* state) {
    auto* value = static_cast<LuaRuntime::VectorHandle*>(
        luaL_checkudata(state, 1, LuaRuntime::kVectorMetatable));
    const char* key = lua_tostring(state, 2);
    if (key != nullptr && std::strcmp(key, "X") == 0) {
        lua_pushnumber(state, value->x);
    } else if (key != nullptr && std::strcmp(key, "Y") == 0) {
        lua_pushnumber(state, value->y);
    } else {
        lua_pushnil(state);
    }
    return 1;
}

static int TestCreateVector(lua_State* state) {
    auto* value = static_cast<LuaRuntime::VectorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::VectorHandle)));
    *value = {static_cast<float>(luaL_optnumber(state, 1, 0.0)),
              static_cast<float>(luaL_optnumber(state, 2, 0.0))};
    luaL_getmetatable(state, LuaRuntime::kVectorMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

static void OpenWeapon(lua_State* state) {
    luaL_newmetatable(state, LuaRuntime::kVectorMetatable);
    lua_pushcfunction(state, TestVectorIndex);
    lua_setfield(state, -2, "__index");
    lua_pop(state, 1);
    lua_pushcfunction(state, TestCreateVector);
    lua_setglobal(state, "Vector");

    luaL_newmetatable(state, "IsaacRuntime.Weapon");
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, WeaponIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, WeaponNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pop(state, 1);

    lua_newtable(state);
    lua_newtable(state);
    luaL_getmetatable(state, "IsaacRuntime.Weapon");
    lua_setfield(state, -2, "__class");
    lua_setmetatable(state, -2);
    lua_setglobal(state, "Weapon");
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
    constexpr std::uintptr_t kWeaponSlot = 0x1758;
    std::vector<unsigned char> module(0x4ac6c0);
    std::vector<unsigned char> player(kWeaponSlot + 8);
    std::vector<unsigned char> weapon(0x50);
    std::vector<unsigned char> vtable(0x60);
    const auto playerAddress = reinterpret_cast<std::uintptr_t>(player.data());
    const auto weaponAddress = reinterpret_cast<std::uintptr_t>(weapon.data());
    const auto vtableAddress = reinterpret_cast<std::uintptr_t>(vtable.data());

    constexpr unsigned char kAxisGuard[] = {
        0xfd,0x7b,0xbe,0xa9,0xf3,0x0b,0x00,0xf9,
        0xfd,0x03,0x00,0x91,0x13,0x04,0x40,0xf9};
    constexpr unsigned char kPlayGuard[] = {
        0xff,0x43,0x03,0xd1,0xe8,0x4b,0x00,0xfd,
        0xfd,0x7b,0x0a,0xa9,0xfd,0x83,0x02,0x91};
    constexpr unsigned char kClearGuard[] = {
        0xfd,0x7b,0xbe,0xa9,0xf3,0x0b,0x00,0xf9,
        0xfd,0x03,0x00,0x91,0x13,0x04,0x40,0xf9};
    constexpr unsigned char kFinishedGuard[] = {
        0xff,0x03,0x01,0xd1,0xfd,0x7b,0x02,0xa9,
        0xfd,0x83,0x00,0x91,0xf3,0x1b,0x00,0xf9};
    constexpr unsigned char kHeadGuard[] = {
        0x08,0x04,0x40,0xf9,0x08,0x02,0x00,0xb4,
        0x0a,0x39,0x40,0xb9,0x5f,0x0d,0x00,0x71};
    std::memcpy(module.data() + 0x4a771c, kAxisGuard, 16);
    std::memcpy(module.data() + 0x4a8b18, kPlayGuard, 16);
    std::memcpy(module.data() + 0x4a9554, kClearGuard, 16);
    std::memcpy(module.data() + 0x4a95c8, kFinishedGuard, 16);
    std::memcpy(module.data() + 0x4a99dc, kHeadGuard, 16);

    Write<std::uintptr_t>(weapon, 0x00, vtableAddress);
    Write<std::uintptr_t>(weapon, 0x08, 0x1000);
    Write<float>(weapon, 0x18, 0.75F);
    Write<float>(weapon, 0x1c, 2.5F);
    Write<float>(weapon, 0x20, 3.25F);
    Write<float>(weapon, 0x28, 5.0F);
    Write<float>(weapon, 0x2c, -6.0F);
    Write<std::int32_t>(weapon, 0x38, 4);
    Write<std::uint32_t>(weapon, 0x3c, 0x10);
    Write<std::int32_t>(weapon, 0x40, 9);
    Write<std::uintptr_t>(vtable, 0x38,
        reinterpret_cast<std::uintptr_t>(&GetMaxCharge));
    Write<std::uintptr_t>(vtable, 0x58,
        reinterpret_cast<std::uintptr_t>(&GetMainEntity));
    Write<std::uintptr_t>(player, kWeaponSlot, weaponAddress);

    g_ModuleBase = reinterpret_cast<std::uintptr_t>(module.data());
    g_Owner = 0x1000;
    g_MainEntity = 0x2000;
    SetRepentogonWeaponMethodsNativeTestBindings(
        {IsAxisAligned, PlayItemAnim, ClearItemAnim, IsItemAnimFinished,
         SetHeadLockTime});

    auto* state = luaL_newstate();
    if (state == nullptr) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);
    OpenWeapon(state);

    if (kRepentogonWeaponMethodsBatch.apiCount != kExpectedApis.size() ||
        kRepentogonWeaponMethodsBatch.apis == nullptr ||
        std::strcmp(kRepentogonWeaponMethodsBatch.name, "weapon-methods") != 0) {
        return 91;
    }
    for (std::size_t index = 0; index < kExpectedApis.size(); ++index) {
        const auto& descriptor = kRepentogonWeaponMethodsBatch.apis[index].descriptor;
        const auto& expected = kExpectedApis[index];
        if (descriptor.id != expected.id ||
            descriptor.domain != ApiDomain::Isaac ||
            descriptor.DomainByte() != (descriptor.id >> 24) ||
            std::strcmp(descriptor.owner, "Weapon") != 0 ||
            std::strcmp(descriptor.name, expected.name) != 0 ||
            std::strcmp(descriptor.name, "GetWeaponType") == 0 ||
            kRepentogonWeaponMethodsBatch.apis[index].handler == nullptr) {
            return 92;
        }
    }
    if (RegisterRepentogonWeaponMethodsApi(state) != 0) return 93;

    lua_newuserdata(state, sizeof(WeaponRef));
    auto* ref = static_cast<WeaponRef*>(lua_touserdata(state, -1));
    static int lifetimeToken;
    *ref = {reinterpret_cast<LuaRuntime::EntityLifetimeToken*>(&lifetimeToken),
            playerAddress, weaponAddress, g_ModuleBase, 0};
    luaL_getmetatable(state, "IsaacRuntime.Weapon");
    lua_setmetatable(state, -2);
    lua_setglobal(state, "testWeapon");

    const char* script = R"lua(
local w = testWeapon
assert(w:GetOwner() == 0x1000)
assert(w:GetFireDelay() == 0.75)
w:SetFireDelay(1.5)
assert(w:GetFireDelay() == 1.5)
assert(w:GetMaxFireDelay() == 2.5)
assert(w:GetCharge() == 3.25)
w:SetCharge(4.5)
assert(w:GetCharge() == 4.5)
local d = w:GetDirection()
assert(d.X == 5 and d.Y == -6)
assert(w:GetModifiers() == 0x10)
w:SetModifiers(0x20)
assert(w:GetModifiers() == 0x30)
assert(w:GetNumFired() == 9)
assert(w:GetMaxCharge() == 5.5)
assert(w:GetMainEntity() == 0x2000)
assert(w:IsAxisAligned())
w:PlayItemAnim(33, 4, Vector(7, -8), 0.9)
assert(w:IsItemAnimFinished(73))
assert(not w:IsItemAnimFinished(74))
w:ClearItemAnim(73)
w:SetHeadLockTime(123)
assert(not pcall(function() w:SetCharge({}) end))
assert(not pcall(function() w:PlayItemAnim(1, 2, {}, 3) end))
)lua";
    if (!Runs(state, script)) return LuaError(state);

    if (g_PlayCalls != 1 || g_PlayItem != 33 || g_PlayAnim != 4 ||
        g_PlayDirection.x != 7 || g_PlayDirection.y != -8 ||
        g_PlayCharge < 0.899F || g_PlayCharge > 0.901F ||
        g_ClearCalls != 1 || g_ClearItem != 73 ||
        g_HeadCalls != 1 || g_HeadTime != 123) {
        return 94;
    }

    Write<std::uintptr_t>(weapon, 0x08, 0);
    if (!Runs(state, "assert(testWeapon:GetOwner() == nil)")) return 95;
    Write<std::uintptr_t>(weapon, 0x08, 0x1000);
    g_MainEntity = 0;
    if (!Runs(state, "assert(testWeapon:GetMainEntity() == nil)")) return 96;
    g_MainEntity = 0x2000;

    struct GuardCase { std::uintptr_t offset; const char* call; };
    constexpr GuardCase guards[] = {
        {0x4a771c, "testWeapon:IsAxisAligned()"},
        {0x4a8b18, "testWeapon:PlayItemAnim(1,2,Vector(0,0),1)"},
        {0x4a9554, "testWeapon:ClearItemAnim(1)"},
        {0x4a95c8, "testWeapon:IsItemAnimFinished(1)"},
        {0x4a99dc, "testWeapon:SetHeadLockTime(1)"},
    };
    for (const auto& guard : guards) {
        module[guard.offset] ^= 1;
        SetRepentogonWeaponMethodsNativeTestBindings(
            {IsAxisAligned, PlayItemAnim, ClearItemAnim, IsItemAnimFinished,
             SetHeadLockTime});
        std::string check = "assert(not pcall(function() ";
        check += guard.call;
        check += " end))";
        if (!Runs(state, check.c_str())) return 97;
        module[guard.offset] ^= 1;
    }
    if (g_PlayCalls != 1 || g_ClearCalls != 1 || g_HeadCalls != 1) return 98;

    Write<std::uintptr_t>(player, kWeaponSlot, 0);
    if (!Runs(state,
              "local ok=pcall(function() return testWeapon:GetCharge() end);"
              "assert(not ok)")) return 99;
    Write<std::uintptr_t>(player, kWeaponSlot, weaponAddress);
    g_LifetimeAlive = false;
    if (!Runs(state,
              "local ok=pcall(function() return testWeapon:GetNumFired() end);"
              "assert(not ok)")) return 100;

    lua_close(state);
    g_ModuleBase = 0;
    return 0;
}
'''


class RepentogonWeaponMethodsApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="repentogon-weapon-methods-")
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

    def test_weapon_method_family(self):
        result = subprocess.run([str(self.binary)], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
