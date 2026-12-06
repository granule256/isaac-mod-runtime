"""REPENTOGON's pure Lua Color additions."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_support import build_lua_harness


SOURCE = Path(__file__).resolve().parents[1] / "source"


HARNESS = r'''
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/repentogon_color_modifier_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "lua_object_handles.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

int main() {
    auto* state = luaL_newstate();
    assert(state != nullptr);
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(state, 1);

    const isaac::runtime::RepentogonBatch batch{"color-values"};
    const isaac::runtime::RepentogonCatalog catalog{&batch, 1};
    isaac::runtime::BeginRepentogonEnvironment(state, true, catalog);

    luaL_newmetatable(state, LuaRuntime::kColorMetatable);
    lua_pushcfunction(state, isaac::runtime::ColorIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, isaac::runtime::ColorNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pushcfunction(state, isaac::runtime::ColorMultiply);
    lua_setfield(state, -2, "__mul");
    lua_newtable(state);
    static_cast<void>(isaac::runtime::AttachColorMethods(state));
    lua_setfield(state, -2, "__methods");
    lua_pop(state, 1);

    lua_newtable(state);
    lua_newtable(state);
    lua_pushcfunction(state, isaac::runtime::CreateColorHandle);
    lua_setfield(state, -2, "__call");
    lua_pushcfunction(state, isaac::runtime::KColorClassIndex);
    lua_setfield(state, -2, "__index");
    lua_setmetatable(state, -2);
    lua_pushvalue(state, -1);
    lua_setglobal(state, "KColor");
    lua_setglobal(state, "Color");

    assert(isaac::runtime::RegisterRepentogonColorApi(state) == 0);
    isaac::runtime::CompleteRepentogonEnvironment(state);

    const char* script = R"lua(
local function near(actual, expected, label)
  if math.abs(actual - expected) > 0.000001 then
    error(label .. ': expected ' .. expected .. ', got ' .. actual)
  end
end

local color = Color(0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.1)
local tint_text = '[Color: Tint 0.1 0.2 0.3 0.4 | Colorize 0.8 0.9 1 1.1 | Offset 0.5 0.6 0.7]'
assert(tostring(color) == tint_text, tostring(color))
assert(color:__tostring() == tint_text)
assert(type(color.Print) == 'function')

local printed
print = function(value) printed = value end
assert(select('#', color:Print()) == 0)
assert(printed ==
  'Color: 0.1 0.2 0.3 0.4\nColorize: 0.8 0.9 1 1.1\nOffset: 0.5 0.6 0.7',
  tostring(printed))
assert(not pcall(function() Color.Print({}) end))

-- Values are copied from REPENTOGON 03e04726 main_ex.lua. ClusterLight's
-- executable source uses tint 4, despite its generated documentation saying 1.
local presets = {
  EmberFade = {0,0,0,1.1,1,.514,.004,0,0,0,0},
  LaserAlmond = {1,1,1,1,0,0,0,5.6,5.2,3.8,1},
  LaserChocolate = {1,1,1,1,0,0,0,3,1.7,1.7,1},
  LaserCoal = {3,3,3,1,-.5,-.5,-.5,1.3,1.2,1.2,1},
  LaserFireMind = {1,1,1,1,0,0,0,5,3,1,1},
  LaserHoming = {1,1,1,1,0,0,0,3,1,3.5,1},
  LaserIpecac = {1,1,1,1,0,0,0,1.8,3,1,1},
  LaserMother = {1,1,1,1,0,0,0,2,2.2,1,1},
  LaserNumberOne = {1,1,1,1,0,0,0,5,4.9,1,1},
  LaserSoy = {1,1,1,1,0,0,0,5.6,5,4.2,1},
  LaserPoison = {1,1,1,1,0,0,0,1.8,4,1,1},
  ProjectileCageBlue = {1,1,1,1,0,0,0,.8,1,.85,1},
  ProjectileCorpseClusterDark = {1,1,1,1,0,0,0,.63,.85,.32,1},
  ProjectileCorpseClusterLight = {4,4,4,1,0,0,0,.63,.85,.32,1},
  ProjectileCorpseGreen = {1,1,1,1,0,0,0,1.5,2,1,1},
  ProjectileCorpsePink = {1,1,1,1,0,0,0,4,3.5,3.2,1},
  ProjectileCorpseWhite = {1,1,1,1,0,0,0,2.7,3,2,1},
  ProjectileCorpseYellow = {1,1,1,1,0,0,0,3.5,2.5,1,1},
  ProjectileFireWave = {1,1,1,1,1,.3,0,0,0,0,0},
  ProjectileHoming = {1,1,1,1,.26,.05,.4,.8,.15,1,1},
  ProjectileHushBlue = {1,1,1,1,0,.2,.4,0,0,0,0},
  ProjectileHushGreen = {1,1,1,1,.2,.2,0,0,0,0,0},
  ProjectileHushYellow = {1,1,1,1,.4,.2,0,0,0,0,0},
  ProjectileIpecac = {1,1,1,1,0,0,0,.4,2,.5,1},
  ProjectileMegaSatanBlack = {1,1,1,1,0,0,0,.6,.6,.6,1},
  ProjectileMegaSatanWhite = {1,1,1,1,0,0,0,2,2,2,1},
  ProjectileSoy = {1,1,1,1,.8,.7,.5,1,1,1,1},
  ProjectileTar = {1,1,1,1,0,0,0,.5,.5,.5,1},
  TearAlmond = {1.8,1.7,1},
  TearChocolate = {.33,.18,.18,1,66/255,40/255,40/255},
  TearCoal = {.2,.09,.065},
  TearCommonCold = {.4,.97,.5},
  TearHoming = {.4,.15,.38,1,71/255,0,116/255},
  TearIpecac = {.5,.9,.4},
  TearNumberOne = {1,1,0,1,45/255,15/255,0},
  TearScorpio = {50/255,1,50/255},
  TearSerpentsKiss = {.5,.97,.5},
  TearSoy = {1.5,2,2},
  TearTar = {.95,.8,.6,1,-150/255,-150/255,-150/255},
}

local fields = {'R', 'G', 'B', 'A', 'RO', 'GO', 'BO'}
for name, expected in pairs(presets) do
  local preset = Color[name]
  assert(type(preset) == 'userdata', name)
  for index, field in ipairs(fields) do
    near(preset[field], expected[index] or (index <= 4 and 1 or 0), name .. '.' .. field)
  end
  local colorize = preset:GetColorize()
  near(colorize.R, expected[8] or 0, name .. ':GetColorize().R')
  near(colorize.G, expected[9] or 0, name .. ':GetColorize().G')
  near(colorize.B, expected[10] or 0, name .. ':GetColorize().B')
  near(colorize.A, expected[11] or 0, name .. ':GetColorize().A')
  assert(rawequal(preset, Color[name]), name .. ' must be a stable preset')
end
)lua";

    if (luaL_dostring(state, script) != LUA_OK) {
        std::printf("%s\n", lua_tostring(state, -1));
        lua_close(state);
        isaac::runtime::EndRepentogonEnvironment(state);
        return 1;
    }
    lua_close(state);
    isaac::runtime::EndRepentogonEnvironment(state);
    return 0;
}
'''

DISABLED_HARNESS = r'''
#include "lua_runtime.hpp"

#include <cstdio>
#include <cstring>

int main() {
    const char* script = R"lua(
local color = Color(1, 1, 1, 1)
assert(color.Print == nil)
assert(color.__tostring == nil)
assert(not tostring(color):match('^%[Color:'))
assert(Color.EmberFade == nil)
assert(KColor.EmberFade == nil)
assert(type(Color.Lerp) == 'function')
)lua";

    const auto result = LuaRuntime::InitializeFromBuffer(script, std::strlen(script),
                                                        "@color-disabled.lua");
    if (result != LuaRuntime::LuaInitResult::Success) {
        char error[512]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::printf("result=%u error=%s\n", static_cast<unsigned>(result), error);
        return 1;
    }
    return 0;
}
'''


class RepentogonColorValueApiTests(unittest.TestCase):
    def test_print_tostring_and_all_color_presets(self):
        with tempfile.TemporaryDirectory(prefix="repentogon-color-values-") as work:
            binary = build_lua_harness(
                source_root=SOURCE,
                workdir=Path(work),
                harness_source=HARNESS,
            )
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_extensions_are_absent_when_repentogon_is_disabled(self):
        with tempfile.TemporaryDirectory(prefix="repentogon-color-disabled-") as work:
            binary = build_lua_harness(
                source_root=SOURCE,
                workdir=Path(work),
                harness_source=DISABLED_HARNESS,
            )
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
