"""Room save-state vectors use the pinned descriptor and element layouts."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support
from .test_repentogon_in_game import PREFIX

SOURCE = Path(__file__).resolve().parents[1] / "source"
DRIVER = PREFIX + r'''
#include "interfaces/lua/repentogon_save_state_api.hpp"
#include "lua_object_handles.hpp"
#include "runtime_constants.hpp"

#include <cstdint>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace isaac::runtime;

static std::vector<unsigned char> module;
static std::vector<unsigned char> descriptor;
static std::vector<unsigned char> game;
static std::vector<unsigned char> gridElements;
static std::vector<unsigned char> entityElements;
static std::vector<unsigned char> decoElements;
static std::uintptr_t entityBeginAddress;
static unsigned clearCalls;

static std::uintptr_t Address(const std::vector<unsigned char>& bytes) {
    return reinterpret_cast<std::uintptr_t>(bytes.data());
}

static int CorruptAssignGuard(lua_State*) {
    module[0x360fdc] ^= 1;
    return 0;
}

static int RestoreAssignGuard(lua_State*) {
    module[0x360fdc] ^= 1;
    return 0;
}

template <class T>
static void Put(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    assert(offset + sizeof(value) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

static int SetGridVector(lua_State* state) {
    const auto mode = luaL_checkinteger(state, 1);
    const auto begin = mode == 0 || mode == 2 ? 0 : Address(gridElements);
    const auto end = mode == 2 ? 0x20 : mode == 3 ? begin + 1 : begin;
    Put(descriptor, 0x78, static_cast<std::uintptr_t>(begin));
    Put(descriptor, 0x80, static_cast<std::uintptr_t>(end));
    return 0;
}

static int SetEntityI3(lua_State* state) {
    const auto index = static_cast<std::size_t>(luaL_checkinteger(state, 1));
    const auto value = static_cast<std::int32_t>(luaL_checkinteger(state, 2));
    assert(index < 2);
    Put(entityElements, index * 0x78 + 0x14, value);
    return 0;
}

static int SetEntityI1Bits(lua_State* state) {
    const auto index = static_cast<std::size_t>(luaL_checkinteger(state, 1));
    const auto value = static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
    assert(index < 2);
    Put(entityElements, index * 0x78 + 0x0c, value);
    return 0;
}

static void Extensions(lua_State* state) noexcept {
    RegisterRepentogonSaveStateViews(state);
    auto* handle = static_cast<LuaRuntime::RoomDescriptorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::RoomDescriptorHandle)));
    *handle = {descriptor.data(), game.data(), LuaRuntime::EngineModuleBase()};
    luaL_getmetatable(state, LuaRuntime::kRoomDescriptorMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "desc");
    lua_pushcfunction(state, CorruptAssignGuard);
    lua_setglobal(state, "_corruptAssignGuard");
    lua_pushcfunction(state, RestoreAssignGuard);
    lua_setglobal(state, "_restoreAssignGuard");
    lua_pushcfunction(state, SetGridVector);
    lua_setglobal(state, "_setGridVector");
    lua_pushcfunction(state, SetEntityI3);
    lua_setglobal(state, "_setEntityI3");
    lua_pushcfunction(state, SetEntityI1Bits);
    lua_setglobal(state, "_setEntityI1Bits");
}

static void HostAssign(void* vector, const void* first, const void* last) {
    assert(vector != nullptr);
    assert(first == last);
    if (clearCalls == 0) {
        assert(first == reinterpret_cast<const void*>(entityBeginAddress));
    } else {
        assert(first == nullptr);
    }
    std::memset(vector, 0, 0x18);
    ++clearCalls;
}

int main() {
    module.assign(0x361000, 0);
    descriptor.assign(0x100, 0);
    game.assign(0x100, 0);
    gridElements.assign(2 * 0x20, 0);
    entityElements.assign(2 * 0x78, 0);
    decoElements.assign(0x78, 0);

    const auto gridBegin = Address(gridElements);
    Put(descriptor, 0x78, gridBegin);
    Put(descriptor, 0x80, gridBegin + gridElements.size());
    Put(descriptor, 0x88, gridBegin + gridElements.size());
    Put(gridElements, 0x00, std::int32_t{4});
    Put(gridElements, 0x04, std::int32_t{7});
    Put(gridElements, 0x0c, std::int32_t{9});
    Put(gridElements, 0x10, std::int32_t{2});
    Put(gridElements, 0x14, std::int32_t{11});
    gridElements[0x18] = 1;
    Put(gridElements, 0x20, std::int32_t{4});
    Put(gridElements, 0x24, std::int32_t{8});
    Put(gridElements, 0x34, std::int32_t{12});

    const auto entityBegin = Address(entityElements);
    entityBeginAddress = entityBegin;
    Put(descriptor, 0x90, entityBegin);
    Put(descriptor, 0x98, entityBegin + entityElements.size());
    Put(descriptor, 0xa0, entityBegin + entityElements.size());
    Put(entityElements, 0x00, std::uint32_t{20});
    Put(entityElements, 0x04, std::uint32_t{3});
    Put(entityElements, 0x08, std::uint32_t{8});
    Put(entityElements, 0x0c, std::uint32_t{0x92345678});
    Put(entityElements, 0x10, std::uint32_t{0xfffffffe});
    Put(entityElements, 0x14, std::int32_t{42});
    Put(entityElements, 0x18, std::int32_t{-123456789});
    Put(entityElements, 0x1c, std::int32_t{-987654});
    entityElements[0x22] = 1;
    entityElements[0x23] = 0;
    Put(entityElements, 0x24, std::uint32_t{0xfedcba98});
    Put(entityElements, 0x78, std::uint32_t{20});
    Put(entityElements, 0x7c, std::uint32_t{4});
    Put(entityElements, 0x80, std::uint32_t{8});
    Put(entityElements, 0x8c, std::int32_t{49});

    const auto decoBegin = Address(decoElements);
    Put(descriptor, 0xc0, decoBegin);
    Put(descriptor, 0xc8, decoBegin + decoElements.size());
    Put(descriptor, 0xd0, decoBegin + decoElements.size());
    Put(decoElements, 0x00, std::uint32_t{100});
    Put(entityElements, 0x20, std::int16_t{-1});
    Put(entityElements, 0x28, 1.5F);
    Put(entityElements, 0x2c, -2.5F);
    Put(entityElements, 0x30, std::uint32_t{0x8badf00d});
    Put(entityElements, 0x34, std::uint32_t{0xfedcba98});
    Put(entityElements, 0x38, std::uint32_t{0x89abcdef});
    Put(entityElements, 0x3c, std::uint32_t{33});
    Put(entityElements, 0x40, std::uint32_t{567});
    Put(entityElements, 0x44, 1.25F);
    Put(entityElements, 0x48, -3.5F);
    Put(entityElements, 0x4c, std::uint32_t{0x89abcdef});
    entityElements[0x50] = 0xfe;

    LuaRuntime::SetEngineModuleBase(Address(module));
    LuaRuntime::ObserveGameThread();
    const unsigned char assignGuard[] = {
        0xfd, 0x7b, 0xba, 0xa9, 0xfc, 0x6f, 0x01, 0xa9,
        0xfd, 0x03, 0x00, 0x91, 0xfa, 0x67, 0x02, 0xa9,
    };
    std::memcpy(module.data() + 0x360fdc, assignGuard, sizeof(assignGuard));
    SetRepentogonSaveStateNativeTestBindings({HostAssign});
    Files files(true);
    SetSessionSaveFilePort(&files);
    const repentogon::NativePort port{Ready, Ready};
    repentogon::SetNativePort(&port);
    LuaRuntime::SetRuntimeExtensionInstaller(Extensions);

    const char* script = R"lua(
local entities = desc:GetEntitiesSaveState()
assert(#entities == 2)
assert(type(entities.GetByType) == 'function')
local filteredEntities = entities:GetByType(20, -1, 8)
assert(#filteredEntities == 2)
assert(filteredEntities[1]:GetI3() == 42)
assert(filteredEntities[2]:GetI3() == 49)
assert(not rawequal(filteredEntities, entities:GetByType(20, -1, 8)))
assert(#entities:GetByType(20, 3, 8) == 1)
assert(#entities:GetByType(20) == 0)
assert(#entities:GetByType(20, 3) == 0)
assert(#entities:GetByType(21, -1, -1) == 0)
_setEntityI3(1, 77)
assert(filteredEntities[2]:GetI3() == 77)
local entity = entities:Get(0)
local deco = desc:GetDecoSaveState()
_corruptAssignGuard()
local guardOk, guardErr = pcall(function() deco:Clear() end)
assert(not guardOk and string.find(guardErr, 'guard'))
_restoreAssignGuard()
assert(#deco == 1 and deco:Get(0):GetType() == 100)
assert(entity:GetType() == 20)
assert(type(entity.SetI1) == 'function')
assert(select('#',entity:SetI1(0xfffffffb)) == 0 and entity:GetI1() == 0xfffffffb)
assert(not pcall(entity.SetI1,entity,2.5))
for _, t in ipairs({4,33,292}) do
    entity:SetType(t)
    assert(select('#',entity:SetI1(1.5)) == 0 and entity:GetI1() == 1.5)
    entity:SetType(20)
    assert(entity:GetI1() == 0x3fc00000, 'float writes belong to the state field, not an address stored in it')
end
entity:SetI1(0x92345678)
assert(not pcall(entity.SetI1,entity,{}))
assert(entity:GetVariant() == 3)
assert(entity:GetSubType() == 8)
assert(entity:GetI3() == 42)
assert(type(entity.GetI1) == 'function' and type(entity.SetI2) == 'function')
assert(entity:GetI1() == 0x92345678)
assert(entity:GetI2() == 0xfffffffe)
assert(entity:GetI4() == -123456789)
assert(entity:GetI5() == -987654)
assert(entity:GetB1() == true and entity:GetB2() == false)
assert(entity:GetI6() == 0xfedcba98)
assert(entity:GetI7() == 0x8badf00d)
assert(select('#', entity:SetI7(-1)) == 0 and entity:GetI7() == 0xffffffff)
assert(select('#', entity:SetI7(0x100000005)) == 0 and entity:GetI7() == 5)
assert(not pcall(entity.SetI7, entity, {}))
assert(not pcall(entity.SetI7, entity, 1.5))
assert(entity:GetI7() == 5)
assert(math.abs(entity:GetF1() - 1.25) < 0.000001)
assert(math.abs(entity:GetF2() + 3.5) < 0.000001)
assert(entity:GetI8() == 0x89abcdef)
assert(entity:GetU1() == -2)
assert(select('#', entity:SetI2(0xfffffffd)) == 0)
assert(select('#', entity:SetI4(-2147483000)) == 0)
assert(select('#', entity:SetI5(-123456)) == 0)
assert(select('#', entity:SetB1(false)) == 0)
assert(select('#', entity:SetB2(true)) == 0)
assert(select('#', entity:SetI6(0x80000002)) == 0)
assert(select('#', entity:SetF1(-4.25)) == 0)
assert(select('#', entity:SetF2(6.5)) == 0)
assert(select('#', entity:SetI8(0xfffffffc)) == 0)
assert(select('#', entity:SetU1(-3)) == 0)
assert(entity:GetI2() == 0xfffffffd and entity:GetI4() == -2147483000)
assert(entity:GetI5() == -123456 and not entity:GetB1() and entity:GetB2())
assert(entity:GetI6() == 0x80000002 and entity:GetI8() == 0xfffffffc)
assert(math.abs(entity:GetF1() + 4.25) < 0.000001)
assert(math.abs(entity:GetF2() - 6.5) < 0.000001)
assert(entity:GetU1() == -3)
assert(not pcall(entity.SetB1, entity, nil))
assert(not pcall(entity.SetB2, entity, nil))
assert(not pcall(entity.SetU1, entity, nil))
assert(select('#', entity:SetType(4)) == 0)
_setEntityI1Bits(0, 0x3fc00000)
assert(math.abs(entity:GetI1() - 1.5) < 0.000001)
assert(select('#', entity:SetType(5)) == 0)
assert(entity:GetU1() == true)
assert(select('#', entity:SetU1(false)) == 0)
assert(entity:GetU1() == false)
assert(select('#', entity:SetType(20)) == 0)
assert(entity:GetGridSpawnIdx() == -1)
assert(entity:GetInitSeed() == 0xfedcba98 and entity:GetDropSeed() == 0x89abcdef)
assert(entity:GetSpawnerType() == 33 and entity:GetSpawnerVariant() == 567)
local pos = entity:GetPos()
assert(pos.X == 1.5 and pos.Y == -2.5)
pos.X = 25
assert(entity:GetPos().X == 1.5 and entity:GetI7() == 5)
assert(select('#', entity:SetPos(Vector(-3.5, 4.5))) == 0)
assert(entities:Get(0):GetPos().X == -3.5 and entity:GetPos().Y == 4.5)
assert(select('#', entity:SetType(40)) == 0)
assert(select('#', entity:SetVariant(12)) == 0)
assert(select('#', entity:SetSubType(17)) == 0)
assert(select('#', entity:SetI3(-95)) == 0)
assert(#entities:GetByType(40, 12, 17) == 1)
assert(filteredEntities[1]:GetI3() == -95)
assert(not pcall(entity.SetPos, entity, {}))
assert(not pcall(entity.SetVariant, entity, 2.5))
assert(entity:GetVariant() == 12 and entity:GetDropSeed() == 0x89abcdef)
assert(select('#', entities:Clear()) == 0)
assert(#entities == 0)
local stale, staleErr = pcall(function() return entity:GetType() end)
assert(not stale and string.find(staleErr, 'no longer available'))
local staleByType, staleByTypeErr = pcall(function()
    return filteredEntities[1]:GetI3()
end)
assert(not staleByType and string.find(staleByTypeErr, 'no longer available'))
assert(not pcall(entity.SetPos, entity, Vector(0,0)))
assert(not pcall(entity.SetI3, entity, 100))
assert(not pcall(entity.SetI1, entity, 100))
assert(not pcall(entity.GetF1, entity))
assert(not pcall(entity.SetB1, entity, true))
assert(#entities:GetByType(20, -1, -1) == 0)
assert(not pcall(function() entity:GetI7() end))
assert(not pcall(function() entity:SetI7(1) end))
assert(not pcall(function() entities:Get(0) end))
assert(select('#', entities:Clear()) == 0 and #entities == 0)
local grid = desc:GetGridEntitiesSaveState()
assert(#grid == 2)
assert(type(grid.Clear) == 'function')
assert(type(grid.GetByType) == 'function')
local gridDesc = grid:Get(0)
local filteredGrid = grid:GetByType(4)
assert(#filteredGrid == 2)
assert(filteredGrid[1].VarData == 11 and filteredGrid[2].VarData == 12)
filteredGrid[2].VarData = 99
assert(grid:Get(1).VarData == 99)
assert(#grid:GetByType(7) == 0)
assert(gridDesc.Initialized and gridDesc.SpawnCount == 9 and gridDesc.State == 2)
assert(gridDesc.Type == 4 and gridDesc.Variant == 7 and gridDesc.VarData == 11)
assert(select('#', grid:Clear()) == 0)
assert(#grid == 2)
assert(filteredGrid[1].Type == 0 and filteredGrid[2].Type == 0)
assert(gridDesc.Initialized and gridDesc.SpawnCount == 9 and gridDesc.State == 2)
assert(gridDesc.Type == 0 and gridDesc.Variant == 7 and gridDesc.VarData == 11)
gridDesc.Initialized = false
gridDesc.SpawnCount = 0
gridDesc.State = 0
gridDesc.Type = 0
gridDesc.Variant = 0
gridDesc.VarData = 0
assert(not gridDesc.Initialized and gridDesc.SpawnCount == 0 and gridDesc.State == 0)
assert(gridDesc.Type == 0 and gridDesc.Variant == 0 and gridDesc.VarData == 0)
assert(not pcall(function() entities:Get(2) end))
assert(not pcall(function() grid:Get(2) end))
for _, mode in ipairs({0, 1}) do
    _setGridVector(mode)
    assert(#grid == 0, 'a valid empty vector has length zero')
    assert(#grid:GetByType(4) == 0)
    assert(select('#', grid:Clear()) == 0)
    assert(not pcall(function() grid:Get(0) end))
end
for _, mode in ipairs({2, 3}) do
    _setGridVector(mode)
    assert(not pcall(function() return #grid end))
    assert(not pcall(function() return grid:GetByType(4) end))
end
)lua";
    if (LuaRuntime::InitializeFromBuffer(script, std::strlen(script),
                                         "@save-state-api.lua") !=
        LuaRuntime::LuaInitResult::Success) {
        char error[2048]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
    assert(LuaRuntime::ShutdownForModReload());
    assert(clearCalls == 2);
    LuaRuntime::SetRuntimeExtensionInstaller(nullptr);
    repentogon::SetNativePort(nullptr);
    SetSessionSaveFilePort(nullptr);
}
'''


class RepentogonSaveStateApiTests(unittest.TestCase):
    def test_descriptor_vectors_and_element_fields(self):
        with tempfile.TemporaryDirectory(prefix="repentogon-save-state-") as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
