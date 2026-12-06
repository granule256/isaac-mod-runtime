"""Static-world REPENTOGON bindings are pinned to the original NRO image."""

import hashlib
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.nro_symbols import parse_dynamic_symbols

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
RUNTIME = Path(__file__).resolve().parents[1]
SOURCE = RUNTIME / "source"
HEADER = RUNTIME / "src/interfaces/lua/repentogon_static_world_api.hpp"
IMPLEMENTATION = (
    RUNTIME / "src/interfaces/lua/repentogon_static_world_api.cpp"
)
UPSTREAM_COMMIT = "03e04726f37aa0f5be4e438e5296fd70e7abbd4a"
BUILD_ID = "91C73FDD575061318D68886316AFEAC72388B2AB"
NRO_SHA256 = "cc363208c220f65547edda6d8268b3b6c0f7373b14c91ae6ffb378018de4b66a"


def find_input(relative: str) -> Path | None:
    for base in (ROOT, *ROOT.parents):
        direct = base / relative
        if direct.is_file():
            return direct
    return None


def find_nro() -> Path | None:
    relative = (
        "The Binding of Isaac_ Afterbirth+ 1.7.9b "
        "[010021C000B6A800][v524288][UPD]"
        "/Program #0/1/.nro/Repentance.nro"
    )
    direct = find_input(relative)
    if direct is not None:
        return direct
    for base in (ROOT, *ROOT.parents):
        matches = list(
            base.glob(
                "data/games/The Binding*/Program #0/1/.nro/Repentance.nro"
            )
        )
        if matches:
            return matches[0]
    return None


NRO = find_nro()
UPSTREAM = None
for base in (ROOT, *ROOT.parents):
    candidate = base / "data/analysis/mod-sources/REPENTOGON"
    if (candidate / "repentogon/LuaInterfaces/LuaCamera.cpp").is_file():
        UPSTREAM = candidate
        break


DRIVER = r'''
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_static_world_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

using namespace isaac::runtime;
using Vec = RepentogonStaticWorldVector;

static std::vector<unsigned char> moduleBytes;
static std::vector<unsigned char> game;
static std::vector<unsigned char> room;
static std::vector<unsigned char> camera;
static std::vector<unsigned char> entity;
static std::vector<unsigned char> manager;
static std::uintptr_t gamePointer{};
static std::uintptr_t managerPointer{};
static std::uintptr_t roomPointer{};
static std::uintptr_t cameraPointer{};
static unsigned setFocusCalls{};
static unsigned snapCalls{};
static unsigned visibleCalls{};
static unsigned cameraUpdateCalls{};
static unsigned initializeCalls{};
static unsigned showCalls{};
static unsigned activeCalls{};
static unsigned promptUpdateCalls{};
static unsigned renderCalls{};
static unsigned textCalls{};
static unsigned unlockCalls{};
static unsigned moveCalls{};
static unsigned devolveCalls{};
static unsigned craterCalls{};

static bool TryUnlock(void* object, std::int32_t id) {
    assert(object == manager.data() + kManagerPersistentGameDataObjectOffset);
    assert(id == 379);
    std::int32_t visits{};
    std::memcpy(&visits, game.data() + 0x26fa7c, sizeof(visits));
    assert(visits == (unlockCalls == 0 ? 7 : 8));
    ++unlockCalls;
    return false;
}

static void MoveToRandomRoom(void* object, bool errorRoom, std::uint32_t seed, void* player) {
    assert(object == game.data() && player == nullptr);
    assert(errorRoom == (moveCalls != 0));
    assert(seed == (moveCalls == 0 ? 7U : UINT32_MAX));
    ++moveCalls;
}

static bool DevolveEnemy(void* object, void* enemy) {
    assert(object == game.data() && enemy == entity.data());
    ++devolveCalls;
    return true;
}

static void* SpawnBombCrater(void* object, const Vec& position, float radius) {
    assert(object == game.data() && position.x == 5 && position.y == -9);
    assert(radius == (craterCalls == 0 ? 1.0F : 2.5F));
    ++craterCalls;
    return entity.data();
}

static bool ShouldEraseEnemy(const void* object, std::int32_t type,
                             std::int32_t variant, std::int32_t subtype) {
    assert(object == game.data());
    assert((type == 10 && variant == -1 && subtype == -1) ||
           (type == 11 && variant == 5 && subtype == 7) ||
           (type == 1000 && variant == 100 && subtype == 7));
    return type != 11;
}

template<class T>
static void Put(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    assert(offset + sizeof(T) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

static void CameraSetFocusPosition(void* object, const Vec& pos) {
    assert(object == camera.data());
    assert(pos.x == 1.5f && pos.y == -2.25f);
    ++setFocusCalls;
}

static void CameraSnapToPosition(void* object, const Vec& pos) {
    assert(object == camera.data());
    assert(pos.x == -4.5f && pos.y == 6.25f);
    ++snapCalls;
}

static bool CameraIsPosVisible(void* object, const Vec& pos) {
    assert(object == camera.data());
    assert(pos.x == 2.f && pos.y == 3.f);
    ++visibleCalls;
    return true;
}

static void CameraDoUpdate(void* object, bool flag) {
    assert(object == camera.data());
    assert(flag);
    ++cameraUpdateCalls;
}

static void PromptInitialize(void* object, bool small) {
    assert(object == game.data() + kRepentogonGameGenericPromptOffset);
    assert(small);
    ++initializeCalls;
}

static void PromptShow(void* object) {
    assert(object == game.data() + kRepentogonGameGenericPromptOffset);
    ++showCalls;
}

static bool PromptIsActive(const void* object) {
    assert(object == game.data() + kRepentogonGameGenericPromptOffset);
    ++activeCalls;
    return true;
}

static void PromptUpdate(void* object, bool processInput) {
    assert(object == game.data() + kRepentogonGameGenericPromptOffset);
    assert(processInput);
    ++promptUpdateCalls;
}

static void PromptRender(void* object) {
    assert(object == game.data() + kRepentogonGameGenericPromptOffset);
    ++renderCalls;
}

static void PromptSetText(void* object, const char* text1, const char* text2,
                          const char* text3, const char* text4,
                          const char* text5) {
    assert(object == game.data() + kRepentogonGameGenericPromptOffset);
    assert(std::strcmp(text1, "First") == 0);
    assert(std::strcmp(text2, "Second") == 0);
    assert(text3[0] == '\0' && text4[0] == '\0' && text5[0] == '\0');
    ++textCalls;
}

static int NewVector(lua_State* state) {
    PushLuaVector(state, static_cast<float>(luaL_checknumber(state, 1)),
                  static_cast<float>(luaL_checknumber(state, 2)));
    return 1;
}

static int OverrideFlag(lua_State* state) {
    lua_pushinteger(state, camera[kRepentogonCameraOverrideOffset]);
    return 1;
}

static int ClearGame(lua_State*) {
    gamePointer = 0;
    return 0;
}

static int SetDifficulty(lua_State* state) {
    Put(game, kGameDifficultyOffset, static_cast<std::int32_t>(luaL_checkinteger(state, 1)));
    return 0;
}

static void RegisterContainer(lua_State* state, const char* metatable) {
    luaL_newmetatable(state, metatable);
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, NativeClassMethodIndex);
    lua_setfield(state, -2, "__index");
    lua_pop(state, 1);
}

static void PushContainer(lua_State* state, const char* metatable,
                          const char* global) {
    auto* value = lua_newuserdata(state, 1);
    static_cast<void>(value);
    luaL_setmetatable(state, metatable);
    lua_setglobal(state, global);
}

int main() {
    moduleBytes.assign(kGameOwnerGlobalSlotOffset + sizeof(std::uintptr_t), 0);
    game.assign(std::max<std::size_t>(0x345ef8, kRepentogonGameGenericPromptOffset +
                    kRepentogonGenericPromptObjectReadSize),
                0);
    room.assign(kRepentogonRoomCameraOffset + sizeof(std::uintptr_t), 0);
    camera.assign(kRepentogonCameraObjectSize, 0);
    entity.assign(0x500, 0);
    manager.assign(0x500, 0);

    gamePointer = reinterpret_cast<std::uintptr_t>(game.data());
    roomPointer = reinterpret_cast<std::uintptr_t>(room.data());
    cameraPointer = reinterpret_cast<std::uintptr_t>(camera.data());
    const auto ownerSlot = reinterpret_cast<std::uintptr_t>(&gamePointer);
    managerPointer = reinterpret_cast<std::uintptr_t>(manager.data());
    Put(moduleBytes, kGameManagerGlobalSlotOffset, reinterpret_cast<std::uintptr_t>(&managerPointer));
    Put(moduleBytes, kGameOwnerGlobalSlotOffset, ownerSlot);
    Put(game, kGameRoomPointerOffset, roomPointer);
    Put(game, 0x26fa7c, std::int32_t{4});
    Put(game, 0x26fa64, std::int32_t{3});
    Put(game, 0x345eec, 0.5F);
    Put(game, 0x345ef0, -0.5F);
    Put(game, 0x345ef4, 91.0F);
    Put(room, kRepentogonRoomCameraOffset, cameraPointer);
    Put(game, kRepentogonGameGenericPromptOffset +
                  0x802c0,
        std::int32_t{1});
    Put(game, kRepentogonGameGenericPromptOffset +
                  0x802c4,
        std::int32_t{2});
    for (const auto& entry : kRepentogonStaticWorldNativeEntries) {
        assert(entry.offset + entry.guard.size() <= moduleBytes.size());
        std::memcpy(moduleBytes.data() + entry.offset, entry.guard.data(),
                    entry.guard.size());
    }

    const auto base = reinterpret_cast<std::uintptr_t>(moduleBytes.data());
    Put(entity, 0, base + kEntityVtableRangeBeginOffset);
    Put(entity, kEntityTypeOffset, std::uint32_t{1000});
    Put(entity, kEntityVariantOffset, std::uint32_t{100});
    Put(entity, kEntitySubTypeOffset, std::uint32_t{7});
    const unsigned char moveGuard[]{0xfd,0x7b,0xbd,0xa9,0xf5,0x0b,0x00,0xf9,
                                    0xfd,0x03,0x00,0x91,0xf4,0x4f,0x02,0xa9};
    const unsigned char evolveGuard[]{0xff,0x83,0x02,0xd1,0xe9,0x23,0x04,0x6d,
                                      0xfd,0x7b,0x05,0xa9,0xfd,0x43,0x01,0x91};
    const unsigned char craterGuard[]{0xff,0x03,0x03,0xd1,0xfd,0x7b,0x08,0xa9,
                                      0xfd,0x03,0x02,0x91,0xf7,0x4b,0x00,0xf9};
    const unsigned char eraseGuard[]{0x08,0xe0,0x8b,0x52,0x88,0x06,0xa0,0x72,
                                     0x09,0x00,0x08,0x8b,0x28,0x25,0x40,0xa9};
    std::memcpy(moduleBytes.data() + 0x4393d0, moveGuard, sizeof(moveGuard));
    std::memcpy(moduleBytes.data() + 0x35406c, moveGuard, sizeof(moveGuard));
    std::memcpy(moduleBytes.data() + 0x35b8e0, evolveGuard, sizeof(evolveGuard));
    std::memcpy(moduleBytes.data() + 0x3565a0, craterGuard, sizeof(craterGuard));
    std::memcpy(moduleBytes.data() + 0x35da30, eraseGuard, sizeof(eraseGuard));
    LuaRuntime::SetEngineModuleBase(base);
    LuaRuntime::SetGameBindings(base + kGameOwnerGlobalSlotOffset, 0);
    LuaRuntime::ObserveGameThread();
    SetRepentogonStaticWorldNativeTestBindings({
        &CameraSetFocusPosition,
        &CameraSnapToPosition,
        &CameraIsPosVisible,
        &CameraDoUpdate,
        &PromptInitialize,
        &PromptShow,
        &PromptIsActive,
        &PromptUpdate,
        &PromptRender,
        &PromptSetText,
        &TryUnlock,
        &MoveToRandomRoom,
        &DevolveEnemy,
        &SpawnBombCrater,
        &ShouldEraseEnemy,
    });

    auto* state = luaL_newstate();
    assert(state);
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);
    RegisterContainer(state, LuaRuntime::kGameMetatable);
    RegisterContainer(state, LuaRuntime::kRoomMetatable);
    RegisterContainer(state, LuaRuntime::kEntityMetatable);
    luaL_newmetatable(state, LuaRuntime::kVectorMetatable);
    lua_pushcfunction(state, VectorIndex);
    lua_setfield(state, -2, "__index");
    lua_pop(state, 1);
    PushContainer(state, LuaRuntime::kGameMetatable, "game");
    PushContainer(state, LuaRuntime::kRoomMetatable, "room");
    lua_pushcfunction(state, NewVector);
    lua_setglobal(state, "_vector");
    lua_pushcfunction(state, OverrideFlag);
    lua_setglobal(state, "_override");
    lua_pushcfunction(state, ClearGame);
    lua_setglobal(state, "_clear");
    lua_pushcfunction(state, SetDifficulty);
    lua_setglobal(state, "_difficulty");

    const RepentogonBatch* batches[]{&kRepentogonStaticWorldBatch, &kRepentogonGameStateApiBatch};
    const RepentogonCatalog catalog{nullptr, std::size(batches), nullptr, batches};
    assert(kRepentogonStaticWorldBatch.apiCount ==
           kRepentogonStaticWorldHandlers.size());
    for (std::size_t i = 0; i < kRepentogonStaticWorldBatch.apiCount; ++i) {
        const auto& row = kRepentogonStaticWorldBatch.apis[i];
        assert(row.handler == kRepentogonStaticWorldHandlers[i].handler);
        assert(std::strcmp(row.descriptor.owner,
                           kRepentogonStaticWorldHandlers[i].owner) == 0);
        assert(std::strcmp(row.descriptor.name,
                           kRepentogonStaticWorldHandlers[i].name) == 0);
        for (std::size_t j = i + 1;
             j < kRepentogonStaticWorldBatch.apiCount; ++j) {
            assert(row.descriptor.id !=
                   kRepentogonStaticWorldBatch.apis[j].descriptor.id);
        }
    }
    BeginRepentogonEnvironment(state, true, catalog);
    CompleteRepentogonEnvironment(state);

    const char* script = R"lua(
assert(type(Camera) == 'table' and type(GenericPrompt) == 'table')
assert(game:GetShopVisits() == 4)
assert(game:GetPlanetariumsVisited() == 3)
assert(game:GetDizzyAmount() == 0.5)
assert(select('#', game:SetDizzyAmount(2.5)) == 0)
assert(game:GetDizzyAmount() == 0.5)
assert(select('#', game:SetDizzyAmount(-1.25, 0.75)) == 0)
assert(game:GetDizzyAmount() == 0.75)
assert(not pcall(game.SetDizzyAmount, game, 5, {}))
assert(game:GetDizzyAmount() == 0.75)
assert(select('#', game:AddShopVisits(1)) == 0 and game:GetShopVisits() == 5)
assert(select('#', game:AddShopVisits(2)) == 0 and game:GetShopVisits() == 7)
_difficulty(3)
game:AddShopVisits(3)
assert(game:GetShopVisits() == 10)
_difficulty(0)
game:AddShopVisits(-2)
assert(game:GetShopVisits() == 8)
assert(not pcall(game.AddShopVisits, game, 0.5))
assert(not pcall(game.MoveToRandomRoom, game, false, 0))
assert(not pcall(game.MoveToRandomRoom, game, false, 4294967296))
assert(select('#', game:MoveToRandomRoom(false, 7)) == 0)
assert(select('#', game:MoveToRandomRoom(true, -1)) == 0)
local crater = game:SpawnBombCrater(_vector(5, -9))
assert(type(crater) == 'userdata')
assert(game:IsErased(10) and not game:IsErased(11, 5, 7))
assert(game:IsErased(crater))
assert(not pcall(game.IsErased, game, {}))
assert(type(game:SpawnBombCrater(_vector(5, -9), 2.5)) == 'userdata')
assert(not pcall(game.SpawnBombCrater, game, {}))
assert(select('#', game:DevolveEnemy(crater)) == 0)
assert(not pcall(game.DevolveEnemy, game, {}))
assert(select('#', game:SetDonationModGreed(-173)) == 0)
assert(select('#', game:SetDonationModAngel(257)) == 0)
assert(not pcall(game.SetDonationModGreed, game, 0.5))
assert(type(game.ClearErasedEnemies) == 'function')
assert(type(game.AddErasedEnemy) == 'function')
assert(type(game.RemoveErasedEnemy) == 'function')
local ok, message = pcall(game.ClearErasedEnemies, game)
assert(not ok and message:find('native entry guard mismatch'))
local camera = room:GetCamera()
camera:SetFocusPosition(_vector(1.5, -2.25))
camera:SnapToPosition(_vector(-4.5, 6.25))
assert(_override() == 1)
assert(camera:IsPosVisible(_vector(2, 3)))
camera:Update(true)

local prompt = game:GetGenericPrompt()
prompt:Initialize(true)
assert(prompt:IsActive())
prompt:Show()
prompt:Update(true)
prompt:Render()
prompt:SetText("First", "Second")
assert(prompt:GetCurrentSelection() == 1)
assert(prompt:GetSubmittedSelection() == 2)

assert(not pcall(function()
    camera:SetFocusPosition('not a vector')
end))
assert(not pcall(function()
    prompt:SetText({})
end))
_clear()
assert(not pcall(function() return camera:IsPosVisible(_vector(0, 0)) end))
assert(not pcall(function() return prompt:IsActive() end))
)lua";
    if (luaL_loadbuffer(state, script, std::strlen(script),
                        "@static-world.lua") != LUA_OK ||
        lua_pcall(state, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        return 1;
    }

    assert(setFocusCalls == 1);
    assert(snapCalls == 1);
    assert(visibleCalls == 1);
    assert(cameraUpdateCalls == 1);
    assert(initializeCalls == 1);
    assert(showCalls == 1);
    assert(activeCalls == 1);
    assert(promptUpdateCalls == 1);
    assert(renderCalls == 1);
    assert(textCalls == 1);
    std::int32_t greed{}, angel{};
    std::memcpy(&greed, game.data() + 0x26fa74, sizeof(greed));
    std::memcpy(&angel, game.data() + 0x26fa78, sizeof(angel));
    assert(greed == -173 && angel == 257);
    float target{}, timer{};
    std::memcpy(&target, game.data() + 0x345ef0, sizeof(target));
    std::memcpy(&timer, game.data() + 0x345ef4, sizeof(timer));
    assert(target == -1.25F && timer == 91.0F);
    assert(unlockCalls == 2 && moveCalls == 2 && craterCalls == 2 && devolveCalls == 1);

    EndRepentogonEnvironment(state);
    SetRepentogonStaticWorldNativeTestBindings({});
    lua_close(state);
}
'''


class StaticWorldContractTests(unittest.TestCase):
    def test_header_has_one_unique_row_per_handler(self):
        text = HEADER.read_text(encoding="utf-8")
        rows = re.findall(
            r'\{"([^"]+)",\s*"([^"]+)",\s*&([A-Za-z0-9_]+)\}',
            text,
        )
        self.assertEqual(
            rows,
            [
                ("Room", "GetCamera", "RepentogonRoomGetCamera"),
                ("Camera", "SetFocusPosition",
                 "RepentogonCameraSetFocusPosition"),
                ("Camera", "SnapToPosition",
                 "RepentogonCameraSnapToPosition"),
                ("Camera", "IsPosVisible",
                 "RepentogonCameraIsPosVisible"),
                ("Camera", "Update", "RepentogonCameraUpdate"),
                ("Game", "GetGenericPrompt",
                 "RepentogonGameGetGenericPrompt"),
                ("GenericPrompt", "Initialize",
                 "RepentogonGenericPromptInitialize"),
                ("GenericPrompt", "Show", "RepentogonGenericPromptShow"),
                ("GenericPrompt", "IsActive",
                 "RepentogonGenericPromptIsActive"),
                ("GenericPrompt", "Update",
                 "RepentogonGenericPromptUpdate"),
                ("GenericPrompt", "Render",
                 "RepentogonGenericPromptRender"),
                ("GenericPrompt", "SetText",
                 "RepentogonGenericPromptSetText"),
                ("GenericPrompt", "GetCurrentSelection",
                 "RepentogonGenericPromptGetCurrentSelection"),
                ("GenericPrompt", "GetSubmittedSelection",
                 "RepentogonGenericPromptGetSubmittedSelection"),
            ],
        )
        self.assertEqual(len(set((owner, name) for owner, name, _ in rows)), 14)

    def test_upstream_surface_is_the_exact_selected_tranche(self):
        if UPSTREAM is None:
            self.skipTest("REPENTOGON source snapshot is unavailable")
        commit = subprocess.run(
            ["git", "-C", str(UPSTREAM), "rev-parse", "HEAD"],
            text=True,
            capture_output=True,
        )
        self.assertEqual(commit.stdout.strip(), UPSTREAM_COMMIT)

        camera = (
            UPSTREAM / "repentogon/LuaInterfaces/LuaCamera.cpp"
        ).read_text(encoding="utf-8")
        prompt = (
            UPSTREAM / "repentogon/LuaInterfaces/LuaGenericPrompt.cpp"
        ).read_text(encoding="utf-8")
        game = (
            UPSTREAM / "repentogon/LuaInterfaces/LuaGame.cpp"
        ).read_text(encoding="utf-8")

        for name in (
            "SetFocusPosition",
            "SnapToPosition",
            "IsPosVisible",
            "Update",
        ):
            self.assertIn(f'"{name}"', camera)
        self.assertIn('"GetCamera"', camera)
        self.assertIn("Lua_GetGenericPrompt", game)
        for name in (
            "Initialize",
            "Show",
            "IsActive",
            "Update",
            "Render",
            "SetText",
            "GetCurrentSelection",
            "GetSubmittedSelection",
        ):
            self.assertIn(f'"{name}"', prompt)
        ours = HEADER.read_text(encoding="utf-8")
        self.assertNotIn("IsClampEnabled", ours)
        self.assertNotIn("SetClampEnabled", ours)
        self.assertNotIn("GetSprite", ours)
        self.assertNotIn("SetImageToVictoryRun", ours)

    def test_native_guards_match_the_pinned_image(self):
        if NRO is None:
            self.skipTest("pinned Repentance.nro is unavailable")
        data = NRO.read_bytes()
        self.assertEqual(hashlib.sha256(data).hexdigest(), NRO_SHA256)
        build_id, symbols = parse_dynamic_symbols(data)
        self.assertEqual(build_id, BUILD_ID)
        header = HEADER.read_text(encoding="utf-8")
        entries = re.findall(
            r"\{0x([0-9A-Fa-f]+),\s*\n\s*\{([^}]+)\}\}", header
        )
        self.assertEqual(len(entries), 10)
        expected_symbols = (
            "_ZN15IsaacRepentance6Camera16SetFocusPositionERKN4KAGE4Math7Vector2E",
            "_ZN15IsaacRepentance6Camera14SnapToPositionERKN4KAGE4Math7Vector2E",
            "_ZN15IsaacRepentance6Camera12IsPosVisibleERKN4KAGE4Math7Vector2E",
            "_ZN15IsaacRepentance6Camera8DoUpdateEb",
            "_ZN15IsaacRepentance13GenericPrompt10InitializeEb",
            "_ZN15IsaacRepentance13GenericPrompt4ShowEv",
            "_ZNK15IsaacRepentance13GenericPrompt8IsActiveEv",
            "_ZN15IsaacRepentance13GenericPrompt6UpdateEb",
            "_ZN15IsaacRepentance13GenericPrompt6RenderEv",
            "_ZN15IsaacRepentance13GenericPrompt7SetTextEPKcS2_S2_S2_S2_",
        )
        for (offset, body), symbol in zip(entries, expected_symbols):
            guard = bytes(
                int(value, 16)
                for value in re.findall(r"0x([0-9A-Fa-f]+)", body)
            )
            native = symbols[symbol].file_offset
            self.assertIsNotNone(native)
            self.assertEqual(int(offset, 16), native)
            self.assertEqual(data[native:native + 16], guard)

    def test_layout_proofs_are_literal_nro_instructions(self):
        if NRO is None:
            self.skipTest("pinned Repentance.nro is unavailable")
        data = NRO.read_bytes()
        self.assertEqual(struct.unpack_from("<I", data, 0x460F68)[0],
                         0x52801900)  # mov w0, #0xc8 (Camera allocation)
        self.assertEqual(struct.unpack_from("<I", data, 0x460F80)[0],
                         0xF90C9675)  # str x21, [x19, #0x1928]
        self.assertEqual(struct.unpack_from("<I", data, 0x345B4)[0],
                         0x39030268)  # strb w8, [x19, #0xc0]
        self.assertEqual(struct.unpack_from("<I", data, 0x37DEA8)[0],
                         0xF828681F)  # str xzr, [x0, #0x82c0]
        self.assertEqual(struct.unpack_from("<I", data, 0x37D9E0)[0],
                         0xB8686A62)  # ldr w2, [x19, #0x82c0]
        self.assertEqual(struct.unpack_from("<I", data, 0x37DAA8)[0],
                         0xB9000688)  # str w8, [x20, #0x4]
        self.assertEqual(
            struct.unpack_from("<I", data, 0x34D55C)[0],
            0x529FAB08,  # mov w8, #0xfd58
        )
        self.assertEqual(
            struct.unpack_from("<I", data, 0x34D560)[0],
            0x72A004C8,  # movk w8, #0x26, lsl #16
        )


class StaticWorldIntegratedTests(unittest.TestCase):
    def test_catalog_registration_and_typed_native_calls(self):
        common_sources = test_support.layered_lua_runtime_sources(SOURCE)
        extra_sources = (
            ()
            if IMPLEMENTATION in common_sources
            else (IMPLEMENTATION,)
        )
        with tempfile.TemporaryDirectory(prefix="repentogon-static-world-") as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE,
                workdir=Path(folder),
                harness_source=DRIVER,
                extra_sources=extra_sources,
            )
            result = subprocess.run(
                [str(binary)], capture_output=True, text=True
            )
            self.assertEqual(
                result.returncode, 0, result.stdout + result.stderr
            )


if __name__ == "__main__":
    unittest.main()
