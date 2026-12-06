"""Color value classes expose REPENTOGON contracts without opaque placeholders."""
import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support
from .test_repentogon_in_game import PREFIX

RUNTIME = Path(__file__).resolve().parents[1]
SOURCE = RUNTIME / "source"
COLOR_MODIFIER_API = (
    RUNTIME / "src/interfaces/lua/repentogon_color_modifier_api.cpp"
)

DRIVER = r'''
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/repentogon_color_modifier_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

#include <cassert>
#include <array>
#include <cstdio>
#include <cstring>

using namespace isaac::runtime;

static_assert(sizeof(RepentogonColorModifierValue) == 0x18);
static_assert(offsetof(RepentogonColorModifierValue, r) == 0x00);
static_assert(offsetof(RepentogonColorModifierValue, g) == 0x04);
static_assert(offsetof(RepentogonColorModifierValue, b) == 0x08);
static_assert(offsetof(RepentogonColorModifierValue, a) == 0x0c);
static_assert(offsetof(RepentogonColorModifierValue, brightness) == 0x10);
static_assert(offsetof(RepentogonColorModifierValue, contrast) == 0x14);

struct ExpectedApi {
    std::uint32_t id;
    const char* owner;
    const char* name;
};

static constexpr std::array<ExpectedApi, 20> kExpectedApis{{
    {0x0E02F050, "Color", "GetTint"},
    {0x0E02F051, "Color", "GetColorize"},
    {0x0E02F052, "Color", "GetOffset"},
    {0x0E02F060, "ColorModifier", "__eq"},
    {0x0E02F061, "ColorModifier", "__add"},
    {0x0E02F062, "ColorModifier", "__sub"},
    {0x0E02F063, "ColorModifier", "__mul"},
    {0x0E02F064, "ColorModifier", "__div"},
    {0x0E02F070, "ColorParams", "GetColor"},
    {0x0E02F071, "ColorParams", "SetColor"},
    {0x0E02F072, "ColorParams", "GetPriority"},
    {0x0E02F073, "ColorParams", "SetPriority"},
    {0x0E02F074, "ColorParams", "GetDuration"},
    {0x0E02F075, "ColorParams", "SetDuration"},
    {0x0E02F076, "ColorParams", "GetLifespan"},
    {0x0E02F077, "ColorParams", "SetLifespan"},
    {0x0E02F078, "ColorParams", "GetFadeout"},
    {0x0E02F079, "ColorParams", "SetFadeout"},
    {0x0E02F07A, "ColorParams", "GetShared"},
    {0x0E02F07B, "ColorParams", "SetShared"},
}};

static int Address(lua_State* state) {
    auto* value = RequireRepentogonColorModifierArgument(state, 1);
    lua_pushlightuserdata(state, value);
    return 1;
}

static void OpenLibraries(lua_State* state) {
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(state, 1);
}

static void OpenColorClass(lua_State* state) {
    luaL_newmetatable(state, LuaRuntime::kColorMetatable);
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, ColorIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, ColorNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pushcfunction(state, ColorMultiply);
    lua_setfield(state, -2, "__mul");
    lua_pop(state, 1);

    lua_newtable(state);
    lua_newtable(state);
    lua_pushcfunction(state, CreateColorHandle);
    lua_setfield(state, -2, "__call");
    lua_pushcfunction(state, KColorClassIndex);
    lua_setfield(state, -2, "__index");
    lua_setmetatable(state, -2);
    lua_pushvalue(state, -1);
    lua_setglobal(state, "KColor");
    lua_setglobal(state, "Color");
}

int main() {
    auto* state = luaL_newstate();
    assert(state);
    OpenLibraries(state);
    OpenColorClass(state);
    assert(RegisterRepentogonColorModifierApi(state) == 0);
    assert(RegisterRepentogonColorModifierApi(state) == 0);
    assert(ColorBatch().initialize != nullptr);
    assert(ColorBatch().initialize(state) == 0);
    assert(ColorBatch().initialize(state) == 0);
    assert(ColorBatch().apiCount == kExpectedApis.size());
    for (std::size_t index = 0; index < kExpectedApis.size(); ++index) {
        const auto& descriptor = ColorBatch().apis[index].descriptor;
        assert(descriptor.id == kExpectedApis[index].id);
        assert(std::strcmp(descriptor.owner, kExpectedApis[index].owner) == 0);
        assert(std::strcmp(descriptor.name, kExpectedApis[index].name) == 0);
        assert(ColorBatch().apis[index].handler != nullptr);
    }

    lua_pushcfunction(state, Address);
    lua_setglobal(state, "_address");

    const char* script = R"lua(
assert(type(ColorModifier) == 'table')
local value = ColorModifier(1, 0.25, -2, 0.5, 3, 4)
assert(value.R == 1 and value.G == 0.25 and value.B == -2 and value.A == 0.5)
assert(value.Brightness == 3 and value.Contrast == 4)
assert(_address(value) == _address(value))

value.R = 0.75
value.G = 0.5
value.B = 0.125
value.A = 0.625
value.Brightness = -1
value.Contrast = 2
assert(value.R == 0.75 and value.G == 0.5 and value.B == 0.125 and value.A == 0.625)
assert(value.Brightness == -1 and value.Contrast == 2)

local defaults = ColorModifier()
assert(defaults.R == 1 and defaults.G == 1 and defaults.B == 1 and defaults.A == 0)
assert(defaults.Brightness == 0 and defaults.Contrast == 1)
assert(not pcall(function() ColorModifier('bad') end))
assert(ColorModifier(1, 1, 1, 0)._address == nil)

local defaultColor = Color()
local tint = defaultColor:GetTint()
local colorize = defaultColor:GetColorize()
local offset = defaultColor:GetOffset()
assert(tint.R == 1 and tint.G == 1 and tint.B == 1 and tint.A == 1)
assert(colorize.R == 0 and colorize.G == 0 and colorize.B == 0 and colorize.A == 0)
assert(offset.R == 0 and offset.G == 0 and offset.B == 0)

local full = Color(0.1,0.2,0.3,0.4,0.5,0.6,0.7,0.8,0.9,1.0,1.1)
tint, colorize, offset = full:GetTint(), full:GetColorize(), full:GetOffset()
assert(math.abs(tint.R-.1) < 1e-6 and math.abs(tint.A-.4) < 1e-6)
assert(math.abs(colorize.R-.8) < 1e-6 and math.abs(colorize.A-1.1) < 1e-6)
assert(math.abs(offset.R-.5) < 1e-6 and math.abs(offset.B-.7) < 1e-6)
tint.R = -10
assert(math.abs(full:GetTint().R-.1) < 1e-6)

local left = ColorModifier(1,2,3,4,5,6)
local right = ColorModifier(.5,.25,.125,.0625,.03125,.015625)
assert(left == ColorModifier(1,2,3,4,5,6))
local sum = left + right
local difference = left - right
local doubled = left * 2
local halved = left / 2
assert(sum.R == 1.5 and sum.Contrast == 6.015625)
assert(difference.R == .5 and difference.Contrast == 5.984375)
assert(doubled.R == 2 and doubled.Contrast == 12)
assert(halved.R == .5 and halved.Contrast == 3)
assert(left.R == 1 and left.Contrast == 6)
assert(not pcall(function() return 2 * left end))
assert(not pcall(function() return 2 / left end))
assert(not pcall(function() return left * right end))
assert(not pcall(function() return left / 0 end))
assert(not pcall(function() return left + 1 end))

local original = Color(.1,.2,.3,.4,.5,.6,.7,.8,.9,1,1.1)
local params = ColorParams(original, 7, 30, 12, true, false)
local copied = params:GetColor()
assert(math.abs(copied.R-.1) < 1e-6 and math.abs(copied.A-.4) < 1e-6 and math.abs(copied.BO-.7) < 1e-6)
assert(math.abs(copied:GetColorize().A-1.1) < 1e-6)
original.R = 9
assert(math.abs(params:GetColor().R-.1) < 1e-6)
copied.R = 8
assert(math.abs(params:GetColor().R-.1) < 1e-6)
assert(params:GetPriority() == 7 and params:GetDuration() == 30 and params:GetLifespan() == 12)
assert(params:GetFadeout() == true and params:GetShared() == false)
params:SetColor(Color(2,3,4,5,6,7,8,9,10,11,12))
params:SetPriority(9)
params:SetDuration(44)
params:SetLifespan(13)
params:SetFadeout(false)
params:SetShared(true)
copied = params:GetColor()
assert(copied.R == 2 and copied.GO == 7 and copied:GetColorize().A == 12)
assert(params:GetPriority() == 9 and params:GetDuration() == 44 and params:GetLifespan() == 13)
assert(params:GetFadeout() == false and params:GetShared() == true)
local shortForm = ColorParams(Color(), 3, 9, false, true)
assert(shortForm:GetLifespan() == 9 and shortForm:GetFadeout() == false and shortForm:GetShared())
assert(not pcall(function() ColorParams({}, 1, 2, 3, false, false) end))
assert(not pcall(function() params:SetFadeout(1) end))
assert(not pcall(function() params:SetPriority(1.5) end))
)lua";

    if (luaL_loadbuffer(state, script, std::strlen(script),
                        "@color-modifier.lua") != LUA_OK ||
        lua_pcall(state, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        return 1;
    }

    lua_close(state);
}
'''

NATIVE_DRIVER = PREFIX + r'''
#include "game_observer.hpp"
#include "interfaces/lua/repentogon_color_modifier_api.hpp"
#include "runtime_constants.hpp"
#include <array>
#include <vector>

static std::vector<unsigned char> module, game, room;
static std::uintptr_t gamePointer;
static unsigned computes, sets;

GameRoomObservation ReadCurrentGameRoom(std::uintptr_t ownerSlot, void** current) {
    assert(ownerSlot == reinterpret_cast<std::uintptr_t>(module.data()) + kGameOwnerGlobalSlotOffset);
    *current = room.data();
    return GameRoomObservation::Success;
}

template<class T> static void Put(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    assert(offset + sizeof(T) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

static RepentogonColorModifierValue Compute(const void* object) {
    assert(object == room.data());
    ++computes;
    return {2, 3, 4, 5, 6, 7};
}

static void Set(void* object, const RepentogonColorModifierValue& color, bool lerp, float rate) {
    assert(object == game.data());
    assert(color.contrast == color.r + 5);
    if (sets == 0) assert(color.r == 1 && lerp && rate == 0.015f);
    if (sets == 1) assert(color.r == 2 && lerp && rate == 1.f);
    if (sets == 2) assert(color.r == 8 && !lerp && rate == 0.25f);
    if (sets == 3) assert(color.r == 2 && lerp && rate == 0.015f);
    ++sets;
}

int main() {
    module.resize(kGameOwnerGlobalSlotOffset + sizeof(std::uintptr_t));
    game.resize(0x350000);
    room.resize(0x4000);
    gamePointer = reinterpret_cast<std::uintptr_t>(game.data());
    const auto base = reinterpret_cast<std::uintptr_t>(module.data());
    Put(module, kGameOwnerGlobalSlotOffset, reinterpret_cast<std::uintptr_t>(&gamePointer));
    Put(room, 0x1f30, RepentogonColorModifierValue{8, 9, 10, 11, 12, 13});
    Put(game, 0x345e5c, RepentogonColorModifierValue{1, 2, 3, 4, 5, 6});
    Put(game, 0x345e74, RepentogonColorModifierValue{7, 8, 9, 10, 11, 12});
    Put(game, 0x345e8c, RepentogonColorModifierValue{13, 14, 15, 16, 17, 18});
    const std::array<unsigned char, 16> setGuard{
        0x2d,0x08,0x40,0xf9,0x89,0xd0,0x8b,0x52,0x89,0x06,0xa0,0x72,0x2b,0x30,0x40,0xa9};
    const std::array<unsigned char, 16> computeGuard{
        0xef,0x3b,0xb9,0x6d,0xed,0x33,0x01,0x6d,0xf5,0x2b,0x00,0xf9,0xeb,0x2b,0x02,0x6d};
    Put(module, 0x35ca3c, setGuard);
    Put(module, 0x48a5ec, computeGuard);
    LuaRuntime::SetEngineModuleBase(base);
    LuaRuntime::SetGameBindings(base + kGameOwnerGlobalSlotOffset, 0);
    LuaRuntime::ObserveGameThread();
    Files files(true);
    SetSessionSaveFilePort(&files);
    const repentogon::NativePort port{Ready, Ready};
    repentogon::SetNativePort(&port);
    SetRepentogonColorModifierNativeTestBindings({Set, Compute});

    const char* script = R"lua(
local game = Game()
local room = game:GetRoom()
local current = game:GetCurrentColorModifier()
assert(current.R == 1 and current.Contrast == 6)
assert(game:GetTargetColorModifier().R == 7 and game:GetTargetColorModifier().Contrast == 12)
assert(game:GetLerpColorModifier().R == 13 and game:GetLerpColorModifier().Contrast == 18)
current.R = 42
assert(game:GetCurrentColorModifier().R == 1)
assert(not pcall(game.GetCurrentColorModifier, {}))
game:SetColorModifier(ColorModifier(1,2,3,4,5,6))
room:UpdateColorModifier(true, true, 1)
room:UpdateColorModifier(false, false, 0.25)
room:UpdateColorModifier()
assert(not pcall(game.SetColorModifier, game, {}))
assert(not pcall(game.SetColorModifier, game, ColorModifier(), 'x'))
)lua";
    if (LuaRuntime::InitializeFromBuffer(script, std::strlen(script), "@color-native.lua") !=
        LuaRuntime::LuaInitResult::Success) {
        char error[1024]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
    assert(sets == 4 && computes == 2);
    assert(LuaRuntime::ShutdownForModReload());
    SetRepentogonColorModifierNativeTestBindings({});
    repentogon::SetNativePort(nullptr);
    SetSessionSaveFilePort(nullptr);
}
'''


class RepentogonColorModifierApiTests(unittest.TestCase):
    def test_constructor_properties_and_typed_native_accessor(self):
        with tempfile.TemporaryDirectory(prefix="color-modifier-") as folder:
            extra_sources = (
                ()
                if COLOR_MODIFIER_API
                in test_support.layered_lua_runtime_sources(SOURCE)
                else (COLOR_MODIFIER_API,)
            )
            binary = test_support.build_lua_harness(
                source_root=SOURCE,
                workdir=Path(folder),
                harness_source=DRIVER,
                extra_sources=extra_sources,
            )
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_game_and_room_submit_native_color_with_correct_abi_and_defaults(self):
        with tempfile.TemporaryDirectory(prefix="color-modifier-native-") as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=NATIVE_DRIVER)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
