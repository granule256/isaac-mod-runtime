"""REPENTOGON 2.0.0 Capsule value type and collision behavior."""

import subprocess
import tempfile
import unittest
from pathlib import Path

try:
    from .test_support import build_lua_harness
except ImportError:
    from test_support import build_lua_harness


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"

HARNESS = r'''
#include "interfaces/lua/capsule_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

#include <cstdio>

using namespace isaac::runtime;

static void RegisterTestVectorApi(lua_State* state) {
    RegisterVectorReferenceMetatable(state);
    luaL_newmetatable(state, LuaRuntime::kVectorMetatable);
    for (const auto& row : {
             std::pair<const char*, lua_CFunction>{"__index", VectorIndex},
             {"__newindex", VectorNewIndex},
             {"__add", VectorAdd},
             {"__mul", VectorMul},
             {"__eq", VectorEqual},
         }) {
        lua_pushcfunction(state, row.second);
        lua_setfield(state, -2, row.first);
    }
    lua_newtable(state);
    static_cast<void>(AttachVectorMethods(state));
    lua_setfield(state, -2, "__methods");
    lua_pop(state, 1);
    lua_pushcfunction(state, CreateVectorHandle);
    lua_setglobal(state, "Vector");
}

int main() {
    lua_State* state = luaL_newstate();
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(state, 1);
    RegisterTestVectorApi(state);
    static_cast<void>(RegisterCapsuleApi(state));

    const char* script = R"lua(
local function near(actual, expected, label)
  if math.abs(actual - expected) > 0.0001 then
    error(label .. ': expected ' .. expected .. ', got ' .. actual)
  end
end

assert(type(Capsule) == 'function')
assert(getmetatable(Capsule) == nil)

local directional = Capsule(Vector(10, 20), Vector(2, 1), 90, 3)
assert(type(directional) == 'userdata')
assert(getmetatable(directional).__type == 'Capsule')
assert(getmetatable(directional).__class == 'Capsule')
assert(getmetatable(directional).__index == getmetatable(directional))
for _, name in ipairs({
  'GetPosition', 'GetStartPoint', 'GetEndPoint', 'GetDirection',
  'GetSize', 'GetSizeDifference', 'Collide',
  'GetVec2', 'GetVec3', 'GetF1', 'GetF2',
}) do
  assert(type(directional[name]) == 'function', name)
end

local position = directional:GetPosition()
local start = directional:GetStartPoint()
local finish = directional:GetEndPoint()
local direction = directional:GetDirection()
near(position.X, 10, 'directional position.X')
near(position.Y, 20, 'directional position.Y')
near(start.X, 10, 'directional start.X')
near(start.Y, 17, 'directional start.Y')
near(finish.X, 10, 'directional end.X')
near(finish.Y, 23, 'directional end.Y')
near(direction.X, 0, 'directional direction.X')
near(direction.Y, 1, 'directional direction.Y')
near(directional:GetSize(), 3, 'directional size')
near(directional:GetSizeDifference(), 3, 'directional size difference')

local alternate = Capsule(Vector(10, 20), Vector(1, 2), 90, 3)
start, finish = alternate:GetStartPoint(), alternate:GetEndPoint()
direction = alternate:GetDirection()
near(start.X, 7, 'alternate start.X')
near(start.Y, 20, 'alternate start.Y')
near(finish.X, 13, 'alternate end.X')
near(finish.Y, 20, 'alternate end.Y')
near(direction.X, 1, 'alternate direction.X')
near(direction.Y, 0, 'alternate direction.Y')

local between = Capsule(Vector(0, 0), Vector(6, 8), 2.5)
position = between:GetPosition()
start = between:GetStartPoint()
finish = between:GetEndPoint()
direction = between:GetDirection()
near(position.X, 3, 'between position.X')
near(position.Y, 4, 'between position.Y')
near(start.X, 0, 'between start.X')
near(start.Y, 0, 'between start.Y')
near(finish.X, 6, 'between end.X')
near(finish.Y, 8, 'between end.Y')
near(direction.X, 0.6, 'between direction.X')
near(direction.Y, 0.8, 'between direction.Y')
near(between:GetSize(), 2.5, 'between size')
near(between:GetSizeDifference(), 5, 'between half length')

local zeroLength = Capsule(Vector(4, 5), Vector(4, 5), 1)
near(zeroLength:GetDirection().X, 0, 'zero direction.X')
near(zeroLength:GetDirection().Y, 0, 'zero direction.Y')
near(zeroLength:GetPosition().X, 4, 'zero position.X')
near(zeroLength:GetPosition().Y, 5, 'zero position.Y')

-- Extra arguments are ignored by the upstream C bindings. A fourth argument
-- that is not a Lua number selects the two-point constructor.
local stringFourth = Capsule(Vector(0, 0), Vector(6, 8), 2.5, 'ignored', true)
near(stringFourth:GetEndPoint().X, 6, 'string fourth end.X')
near(stringFourth:GetSizeDifference(), 5, 'string fourth length')

assert(directional.GetVec2 == directional.GetStartPoint)
assert(directional.GetVec3 == directional.GetEndPoint)
assert(directional.GetF1 == directional.GetSize)
assert(directional.GetF2 == directional.GetSizeDifference)
assert(directional:GetVec2().Y == 17)
assert(directional:GetVec3().Y == 23)
assert(directional:GetF1() == 3)
assert(directional:GetF2() == 3)

-- Returned vectors are values, not aliases into the Capsule.
position = between:GetPosition()
position.X = 100
near(between:GetPosition().X, 3, 'position copy')

-- The executable uses the size field as the cap radius. A zero-length
-- Capsule therefore behaves as a circle whose diameter is twice GetSize().
local left = Capsule(Vector(0, 0), Vector(1, 1), 0, 2)
local overlapping = Capsule(Vector(3, 0), Vector(1, 1), 0, 2)
local hit = Vector(123, 456)
assert(left:Collide(overlapping, hit) == true)
near(hit.X, 1, 'overlap hit.X')
near(hit.Y, 0, 'overlap hit.Y')

local separated = Capsule(Vector(5, 0), Vector(1, 1), 0, 2)
hit = Vector(123, 456)
assert(left:Collide(separated, hit) == false)
near(hit.X, 5, 'separated hit.X')
near(hit.Y, 0, 'separated hit.Y')

local touching = Capsule(Vector(4, 0), Vector(1, 1), 0, 2)
hit = Vector(123, 456)
assert(left:Collide(touching, hit) == false)
near(hit.X, 4, 'touching hit.X')
near(hit.Y, 0, 'touching hit.Y')

local coincident = Capsule(Vector(0, 0), Vector(1, 1), 0, 2)
hit = Vector(123, 456)
assert(left:Collide(coincident, hit) == true)
near(hit.X, 0, 'coincident hit.X')
near(hit.Y, 0, 'coincident hit.Y')

assert(not pcall(function() Capsule() end))
assert(not pcall(function() Capsule(Vector(0, 0), Vector(1, 1)) end))
assert(not pcall(function() Capsule({}, Vector(1, 1), 1) end))
assert(not pcall(function() Capsule(Vector(0, 0), {}, 1) end))
assert(not pcall(function() Capsule(Vector(0, 0), Vector(1, 1), {}) end))
assert(not pcall(function() return left:Collide(overlapping) end))
assert(not pcall(function() return left:Collide({}, Vector(1, 2)) end))
assert(not pcall(function() return left:Collide(overlapping, {}) end))
assert(not pcall(function() return directional.GetPosition({}) end))
)lua";

    if (luaL_loadstring(state, script) != LUA_OK || lua_pcall(state, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        lua_close(state);
        return 1;
    }
    lua_close(state);
    return 0;
}
'''


class CapsuleApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="isaac-capsule-")
        cls.binary = build_lua_harness(
            source_root=SOURCE,
            workdir=Path(cls.temporary.name),
            harness_source=HARNESS,
        )

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def test_pc_constructors_getters_and_collision(self):
        result = subprocess.run([str(self.binary)], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
