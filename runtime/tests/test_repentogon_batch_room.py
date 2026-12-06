"""Fixed-build contracts for the isolated REPENTOGON room batch."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support
from .test_repentogon_world_api import BEHAVIOR, SOURCE


ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "src/interfaces/lua/repentogon_batch_room.hpp"
IMPLEMENTATION = ROOT / "src/interfaces/lua/repentogon_batch_room.cpp"


DRIVER_PREFIX = r'''
#include "interfaces/lua/api500_config.hpp"
#include "interfaces/lua/api500_config.guards.hpp"
#include "interfaces/lua/api500_world.guards.hpp"
#include "interfaces/lua/repentogon_batch_room.hpp"
#include "mod_room_guards.hpp"

#include <cassert>
#include <cstring>

static void* StringAssign(void* destination, const void* source) {
    auto* output = static_cast<unsigned char*>(destination);
    const auto* input = static_cast<const unsigned char*>(source);
    std::uint64_t length{};
    const char* data{};
    std::memcpy(&length, input + 8, sizeof(length));
    std::memcpy(&data, input + 16, sizeof(data));
    assert(length < 23);
    std::memset(output, 0, 24);
    output[0] = static_cast<unsigned char>(length << 1);
    std::memcpy(output + 1, data, length);
    return destination;
}
'''


FIXTURES = r'''
std::vector<unsigned char> g_BatchRoomConfigs;
std::vector<unsigned char> g_BatchDescriptor;
std::vector<unsigned char> g_BatchRemovedBosses;
std::vector<unsigned char> g_BatchLevelBlacklist;

void PutShortString(std::vector<unsigned char>& bytes, std::size_t offset,
                    const char* text) {
    const std::size_t length = std::strlen(text);
    assert(length < 23);
    bytes[offset] = static_cast<unsigned char>(length << 1);
    std::memcpy(bytes.data() + offset + 1, text, length);
}

void PublishBatchRoomFixtures() {
    const auto game = AddressOf(g_GameBytes);
    const auto roomConfig = game + isaac::runtime::mod_rooms::kGameRoomConfigOffset;
    const auto stage = roomConfig + 0x100;

    std::memcpy(
        g_ModuleBytes.data() + isaac::runtime::api500_config::kStringAssignOffset,
        isaac::runtime::api500_config::kStringAssignGuard.data(),
        isaac::runtime::api500_config::kStringAssignGuard.size());
    for (const auto& layout : isaac::runtime::api500_world::kLayouts) {
        std::memcpy(g_ModuleBytes.data() + layout.offset, layout.bytes.data(),
                    layout.bytes.size());
    }

    g_BatchRoomConfigs.assign(2 * 0x80, 0);
    g_BatchDescriptor.assign(0x100, 0);
    g_BatchRemovedBosses.assign(8, 0);
    g_BatchLevelBlacklist.assign(8, 0);

    WriteAt<std::uint32_t>(g_GameBytes, stage - game, 1);
    PutShortString(g_GameBytes, stage - game + 0x08, "Basement");
    PutShortString(g_GameBytes, stage - game + 0x20, "Players/Basement.png");
    PutShortString(g_GameBytes, stage - game + 0x38, "Boss/Basement.png");
    PutShortString(g_GameBytes, stage - game + 0x50, "basement");
    PutShortString(g_GameBytes, stage - game + 0x68, "rooms/basement.stb");
    PutShortString(g_GameBytes, stage - game + 0xb0, "rooms/greed/stb");
    WriteAt<std::int32_t>(g_GameBytes, stage - game + 0xf8, 34);
    WriteAt<std::int32_t>(g_GameBytes, stage - game + 0xfc, 12);

    WriteAt<std::uintptr_t>(g_GameBytes, stage - game + 0x80,
                            AddressOf(g_BatchRoomConfigs));
    WriteAt<std::uint32_t>(g_GameBytes, stage - game + 0x88, 2);
    WriteAt<std::uint8_t>(g_GameBytes, stage - game + 0xa8, 1);
    WriteAt<std::uint8_t>(g_GameBytes, stage - game + 0xf0, 0);

    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x00, 1);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x04, 0);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x08, 3);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x0c, 7);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x40, 0x0f);
    WriteAt<std::int32_t>(g_BatchRoomConfigs, 0x5c, 1);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x80, 1);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x84, 0);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x88, 4);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0x8c, 9);
    WriteAt<std::uint32_t>(g_BatchRoomConfigs, 0xc0, 0xff);
    WriteAt<std::int32_t>(g_BatchRoomConfigs, 0xdc, 5);

    const auto pool = game + isaac::runtime::kGameBossPoolOffset;
    PutShortString(g_GameBytes, pool - game, "Basement");
    WriteAt<std::uintptr_t>(g_GameBytes, pool - game + 0xa68,
                            AddressOf(g_BatchRemovedBosses));
    WriteAt<std::uint64_t>(g_GameBytes, pool - game + 0xa70, 4);
    WriteAt<std::uintptr_t>(g_GameBytes, pool - game + 0xa80,
                            AddressOf(g_BatchLevelBlacklist));
    WriteAt<std::uint64_t>(g_GameBytes, pool - game + 0xa88, 4);
    WriteAt<std::uint64_t>(g_BatchRemovedBosses, 0,
                           (std::uint64_t{1} << 0) |
                               (std::uint64_t{1} << 1) |
                               (std::uint64_t{1} << 2));
    WriteAt<std::uint64_t>(g_BatchLevelBlacklist, 0, std::uint64_t{1} << 2);

    WriteAt<std::int32_t>(g_BatchDescriptor, 0x70, 0x12345678);
}

static int ExpireBatchRoomOwner(lua_State*) {
    WriteAt<std::uintptr_t>(g_OwnerSlotBytes, 0, 0);
    return 0;
}

void InstallBatchRoom(lua_State* state) {
    isaac::runtime::SetApi500ConfigStringAssignmentForTesting(&StringAssign);
    if (isaac::runtime::RegisterRepentogonBatchRoomApi(state) != 0) {
        luaL_error(state, "batch room registration failed");
    }

    auto* descriptor = static_cast<LuaRuntime::RoomDescriptorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::RoomDescriptorHandle)));
    *descriptor = {g_BatchDescriptor.data(), g_GameBytes.data(),
                   LuaRuntime::EngineModuleBase()};
    luaL_getmetatable(state, LuaRuntime::kRoomDescriptorMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "batchDescriptor");

    lua_pushcfunction(state, ExpireBatchRoomOwner);
    lua_setglobal(state, "_expireBatchRoomOwner");
}
'''


SCRIPT = r'''
local stage = RoomConfig.GetStage(1)
assert(type(stage) == "userdata")
assert(stage:GetID() == 1)
assert(stage:GetDisplayName() == "Basement")
assert(stage:GetPlayerSpot() == "Players/Basement.png")
assert(stage:GetBossSpot() == "Boss/Basement.png")
assert(stage:GetSuffix() == "basement")
assert(stage:GetMusic() == 34)
assert(stage:GetBackdrop() == 12)
assert(stage:IsLoaded() == true)
assert(stage:IsLoaded(1) == false)
assert(stage:GetXMLName() == "basement.stb")

local set = stage:GetRoomSet(0)
assert(set.Size == 2 and #set == 2)
local room0 = set:Get(0)
local room1 = set:Get(1)
assert(room0.StageID == 1 and room0.Type == 3 and room0.Variant == 7)
assert(room1.StageID == 1 and room1.Type == 4 and room1.Variant == 9)
assert(set:Get(-1) == nil and set:Get(2) == nil)
assert(stage:GetRoomSet(1).Size == 0)

stage:SetDisplayName("Changed")
stage:SetPlayerSpot("Players/Changed.png")
stage:SetBossSpot("Boss/Changed.png")
stage:SetSuffix("changed")
stage:SetMusic(35)
stage:SetBackdrop(13)
stage:SetXMLName("custom.stb")
assert(stage:GetDisplayName() == "Changed")
assert(stage:GetPlayerSpot() == "Players/Changed.png")
assert(stage:GetBossSpot() == "Boss/Changed.png")
assert(stage:GetSuffix() == "changed")
assert(stage:GetMusic() == 35)
assert(stage:GetBackdrop() == 13)
assert(stage:GetXMLName() == "custom.stb")

local pool = BossPoolManager.GetPool(0)
assert(pool:GetName() == "Basement")
local removed = BossPoolManager.GetRemovedBosses()
assert(removed[1] == true and removed[2] == true and removed[3] == false)
local blacklist = BossPoolManager.GetLevelBlacklist()
assert(blacklist[1] == false and blacklist[2] == true and blacklist[3] == false)
local special = BossPoolManager.GetRemovedSpecialBosses()
assert(special[1] == false and special[2] == true and special[3] == false)

assert(batchDescriptor.BossDeathSeed == 0x12345678)

assert(not pcall(function() RoomConfig.GetStage(-1) end))
assert(not pcall(function() RoomConfig.GetStage(37) end))
assert(not pcall(function() stage:GetRoomSet(2) end))
assert(not pcall(function() stage:IsLoaded(-1) end))
assert(not pcall(function() BossPoolManager.GetPool(37) end))
assert(not pcall(function() set:Get(1.5) end))

_expireBatchRoomOwner()
local ok, err = pcall(function() return stage:GetID() end)
assert(not ok and string.find(err, "owner"))
local ok2, err2 = pcall(function() return set.Size end)
assert(not ok2 and string.find(err2, "owner"))
'''


class RepentogonBatchRoomTests(unittest.TestCase):
    def test_fixed_room_stage_boss_pool_and_descriptor_contracts(self):
        self.assertTrue(HEADER.is_file(), f"missing {HEADER}")
        self.assertTrue(IMPLEMENTATION.is_file(), f"missing {IMPLEMENTATION}")

        driver = DRIVER_PREFIX + BEHAVIOR
        driver = driver.replace(
            "void PublishNativeState() {",
            FIXTURES + "\nvoid PublishNativeState() {",
            1,
        )
        driver = driver.replace(
            "g_GameBytes.assign(kLevelCurrentRoomDimensionOffset + sizeof(std::uint32_t), 0);",
            "g_GameBytes.assign(0x26000, 0);",
            1,
        )
        driver = driver.replace(
            "    PublishNativeState();",
            "    PublishNativeState();\n    PublishBatchRoomFixtures();",
            1,
        )
        driver = driver.replace(
            '    lua_setglobal(state, "wrongType");\n'
            "}",
            '    lua_setglobal(state, "wrongType");\n'
            "    InstallBatchRoom(state);\n"
            "}",
            1,
        )
        driver = driver.replace(
            "local trap = trapdoor:ToTrapDoor()",
            SCRIPT + "\nlocal trap = trapdoor:ToTrapDoor()",
            1,
        )

        common_sources = test_support.layered_lua_runtime_sources(SOURCE)
        extra_sources = (
            ()
            if IMPLEMENTATION in common_sources
            else (IMPLEMENTATION,)
        )
        with tempfile.TemporaryDirectory(prefix="repentogon-batch-room-") as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE,
                workdir=Path(folder),
                harness_source=driver,
                extra_sources=extra_sources,
            )
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
