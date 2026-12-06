"""REPENTOGON GridEntity subtype downcasts backed by type + exact vtable."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from .test_support import build_lua_harness


SOURCE = Path(__file__).resolve().parents[1] / "source"
GRID_ENTITY_API = (
    SOURCE.parent / "src" / "interfaces" / "lua" / "repentogon_grid_entity_api.cpp"
)


HARNESS = r'''
#include "interfaces/lua/api500_world.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_grid_entity_api.hpp"

#include "lua_object_handles.hpp"
#include "lua_runtime_state.hpp"
#include "runtime_constants.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

namespace {

std::vector<unsigned char> g_ModuleBytes(0x100, 0);

template <typename T>
void WriteAt(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

struct FakeGrid {
    std::vector<unsigned char> bytes = std::vector<unsigned char>(0x60);
    const char* global;
    const char* alias;
    std::uint32_t type;
    std::uintptr_t vtableOffset;
};

void PublishGrid(FakeGrid& grid, std::uintptr_t base) {
    WriteAt<std::uintptr_t>(grid.bytes, 0, base + grid.vtableOffset);
    WriteAt<std::uint32_t>(grid.bytes, kGridEntityTypeOffset, grid.type);
    WriteAt<std::uint32_t>(grid.bytes, kGridEntityGridIndexOffset,
                           static_cast<std::uint32_t>(7 + grid.type));
}

void PushNamedGrid(lua_State* state, FakeGrid& grid) {
    const auto address = reinterpret_cast<std::uintptr_t>(grid.bytes.data());
    isaac::runtime::PushGridEntityHandle(state, address);
    lua_setglobal(state, grid.global);
    isaac::runtime::PushGridEntityHandle(state, address);
    lua_setglobal(state, grid.alias);
}

}  // namespace

int main() {
    auto* state = luaL_newstate();
    if (!state) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(state, 1);

    const auto base = reinterpret_cast<std::uintptr_t>(g_ModuleBytes.data());
    LuaRuntime::SetEngineModuleBase(base);

    const isaac::runtime::RepentogonCatalog catalog{
        &isaac::runtime::kRepentogonGridEntityBatch, 1};
    isaac::runtime::BeginRepentogonEnvironment(state, true, catalog);

    luaL_newmetatable(state, LuaRuntime::kGridEntityMetatable);
    lua_pushcfunction(state, isaac::runtime::GridEntityIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, isaac::runtime::Api500GridNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_newtable(state);
    static_cast<void>(isaac::runtime::AttachGridEntityMethods(state));
    lua_setfield(state, -2, "__methods");
    lua_pushvalue(state, -1);
    lua_setglobal(state, "GridEntityBaseMeta");
    lua_pop(state, 1);

    isaac::runtime::CompleteRepentogonEnvironment(state);
    static_cast<void>(isaac::runtime::RegisterIsaacApi(state));

    std::vector<FakeGrid> grids{
        {.global = "gDecoration", .alias = "aDecoration",
         .type = 1, .vtableOffset = kGridEntity_DecorationVtableOffset},
        {.global = "gFire", .alias = "aFire",
         .type = 13, .vtableOffset = kGridEntity_FireVtableOffset},
        {.global = "gGravity", .alias = "aGravity",
         .type = 19, .vtableOffset = kGridEntity_GravityVtableOffset},
        {.global = "gLock", .alias = "aLock",
         .type = 11, .vtableOffset = kGridEntity_LockVtableOffset},
        {.global = "gStairs", .alias = "aStairs",
         .type = 18, .vtableOffset = kGridEntity_StairsVtableOffset},
        {.global = "gStatue", .alias = "aStatue",
         .type = 21, .vtableOffset = kGridEntity_StatueVtableOffset},
        {.global = "gTeleporter", .alias = "aTeleporter",
         .type = 23, .vtableOffset = kGridEntity_TeleporterVtableOffset},
        {.global = "gWall", .alias = "aWall",
         .type = 15, .vtableOffset = kGridEntity_WallVtableOffset},
        {.global = "gWeb", .alias = "aWeb",
         .type = 10, .vtableOffset = kGridEntity_WebVtableOffset},
    };
    for (auto& grid : grids) PublishGrid(grid, base);

    FakeGrid baseGrid{.global = "gBase", .alias = "aBase",
                      .type = 2, .vtableOffset = kGridEntity_RockVtableOffset};
    FakeGrid mismatch{.global = "gMismatch", .alias = "aMismatch",
                      .type = 1, .vtableOffset = kGridEntityVtableOffset};
    PublishGrid(baseGrid, base);
    PublishGrid(mismatch, base);
    for (auto& grid : grids) PushNamedGrid(state, grid);
    PushNamedGrid(state, baseGrid);
    PushNamedGrid(state, mismatch);

    const char* script = R"lua(
local specs = {
  {g=gDecoration, a=aDecoration, to='ToDecoration', class='GridEntityDecoration', type=1},
  {g=gFire, a=aFire, to='ToFire', class='GridEntityFire', type=13},
  {g=gGravity, a=aGravity, to='ToGravity', class='GridEntityGravity', type=19},
  {g=gLock, a=aLock, to='ToLock', class='GridEntityLock', type=11},
  {g=gStairs, a=aStairs, to='ToStairs', class='GridEntityStairs', type=18},
  {g=gStatue, a=aStatue, to='ToStatue', class='GridEntityStatue', type=21},
  {g=gTeleporter, a=aTeleporter, to='ToTeleporter', class='GridEntityTeleporter', type=23},
  {g=gWall, a=aWall, to='ToWall', class='GridEntityWall', type=15},
  {g=gWeb, a=aWeb, to='ToWeb', class='GridEntityWeb', type=10},
}
local baseMeta = getmetatable(gBase)
for _, spec in ipairs(specs) do
  assert(type(spec.g[spec.to]) == 'function', spec.to)
  assert(GetPtrHash(spec.g) == GetPtrHash(spec.a), spec.to .. ' identity')
  local before = GetPtrHash(spec.g)
  local result = spec.g[spec.to](spec.g)
  assert(rawequal(result, spec.g), spec.to .. ' must return the same userdata')
  assert(GetPtrHash(spec.g) == before, spec.to .. ' must preserve identity')
  assert(getmetatable(spec.g).__type == spec.class)
  assert(getmetatable(spec.g).__class == spec.class)
  assert(getmetatable(spec.g).__parent == baseMeta)
  assert(spec.g:GetType() == spec.type)
end

assert(gMismatch:ToDecoration() == nil, 'matching type with a base vtable is unsafe')
assert(gBase:ToDecoration() == nil)
assert(gDecoration:ToFire() == nil)
assert(not pcall(function() gBase:ToDecoration(1) end))
assert(not pcall(function() gBase.ToDecoration({}) end))
)lua";

    if (luaL_dostring(state, script) != LUA_OK) {
        std::printf("%s\n", lua_tostring(state, -1));
        lua_close(state);
        isaac::runtime::EndRepentogonEnvironment(state);
        return 1;
    }

    // A stale/reused object must fail the live-family vtable check before reading
    // the type field, and the cast must return nil rather than dereference it.
    WriteAt<std::uintptr_t>(grids[0].bytes, 0, 0);
    if (luaL_dostring(state, "assert(gDecoration:ToDecoration() == nil)") != LUA_OK) {
        std::printf("%s\n", lua_tostring(state, -1));
        lua_close(state);
        isaac::runtime::EndRepentogonEnvironment(state);
        return 2;
    }

    lua_close(state);
    isaac::runtime::EndRepentogonEnvironment(state);
    std::printf("REPENTOGON_GRID_DOWNCASTS_OK\n");
    return 0;
}
'''


class RepentogonGridEntityDowncastTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="repentogon-grid-casts-")
        cls.binary = build_lua_harness(
            source_root=SOURCE,
            workdir=Path(cls.temporary.name),
            harness_source=HARNESS,
        )

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def test_all_nine_downcasts_use_type_vtable_and_preserve_identity(self):
        result = subprocess.run([str(self.binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("REPENTOGON_GRID_DOWNCASTS_OK", result.stdout)


if __name__ == "__main__":
    unittest.main()
