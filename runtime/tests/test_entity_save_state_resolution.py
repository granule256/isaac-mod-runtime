"""The native resolver validates live EntitiesSaveState views at any Lua index."""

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

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static std::vector<unsigned char> module;
static std::vector<unsigned char> descriptor;
static std::vector<unsigned char> entityElements;
static std::vector<unsigned char> replacementElements;
static std::uintptr_t entityBeginAddress;

static std::uintptr_t Address(const std::vector<unsigned char>& bytes) {
    return reinterpret_cast<std::uintptr_t>(bytes.data());
}

template <class T>
static void Put(std::vector<unsigned char>& bytes, std::size_t offset, T value) {
    assert(offset + sizeof(value) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

static void SetEntityVector(const std::vector<unsigned char>& bytes) {
    const auto begin = Address(bytes);
    Put(descriptor, 0x90, begin);
    Put(descriptor, 0x98, begin + bytes.size());
    Put(descriptor, 0xa0, begin + bytes.size());
}

static int ReallocateEntityVector(lua_State*) {
    SetEntityVector(replacementElements);
    return 0;
}

static int ClearEntityVector(lua_State*) {
    Put(descriptor, 0x90, std::uintptr_t{0});
    Put(descriptor, 0x98, std::uintptr_t{0});
    Put(descriptor, 0xa0, std::uintptr_t{0});
    return 0;
}

static int ExpectEntityElement(lua_State* state) {
    const auto index = static_cast<std::size_t>(luaL_checkinteger(state, 1));
    const auto actual = ResolveRepentogonEntitySaveState(state, 2);
    const auto expected = entityBeginAddress + index * 0x78;
    lua_pushboolean(state, actual == expected);
    return 1;
}

static int ResolveSecondArgument(lua_State* state) {
    static_cast<void>(ResolveRepentogonEntitySaveState(state, 2));
    lua_pushboolean(state, 1);
    return 1;
}

static void Extensions(lua_State* state) noexcept {
    RegisterRepentogonSaveStateViews(state);
    auto* handle = static_cast<LuaRuntime::RoomDescriptorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::RoomDescriptorHandle)));
    *handle = {descriptor.data(), nullptr, LuaRuntime::EngineModuleBase()};
    luaL_getmetatable(state, LuaRuntime::kRoomDescriptorMetatable);
    lua_setmetatable(state, -2);
    lua_setglobal(state, "desc");

    lua_pushcfunction(state, ReallocateEntityVector);
    lua_setglobal(state, "_reallocateEntityVector");
    lua_pushcfunction(state, ClearEntityVector);
    lua_setglobal(state, "_clearEntityVector");
    lua_pushcfunction(state, ExpectEntityElement);
    lua_setglobal(state, "_expectEntityElement");
    lua_pushcfunction(state, ResolveSecondArgument);
    lua_setglobal(state, "_resolveSecondArgument");

    auto* wrong = lua_newuserdata(state, sizeof(std::uintptr_t));
    std::memset(wrong, 0, sizeof(std::uintptr_t));
    lua_setglobal(state, "_wrongUserdata");
}

int main() {
    module.assign(0x100, 0);
    descriptor.assign(0x100, 0);
    entityElements.assign(2 * 0x78, 0);
    replacementElements.assign(2 * 0x78, 0);
    entityBeginAddress = Address(entityElements);
    Put(entityElements, 0, std::uint32_t{20});
    Put(entityElements, 0x78, std::uint32_t{21});
    SetEntityVector(entityElements);

    LuaRuntime::SetEngineModuleBase(Address(module));
    LuaRuntime::ObserveGameThread();
    Files files(true);
    SetSessionSaveFilePort(&files);
    const repentogon::NativePort port{Ready, Ready};
    repentogon::SetNativePort(&port);
    LuaRuntime::SetRuntimeExtensionInstaller(Extensions);

    const char* script = R"lua(
local entities = desc:GetEntitiesSaveState()
assert(#entities == 2)
local first = entities:Get(0)
local second = entities:Get(1)
assert(first:GetType() == 20)
assert(second:GetType() == 21)
assert(_expectEntityElement(0, first))
assert(_expectEntityElement(1, second))
assert(_resolveSecondArgument(false, first))

_reallocateEntityVector()
local stale, staleErr = pcall(_resolveSecondArgument, false, first)
assert(not stale and string.find(staleErr, "no longer available"))

_clearEntityVector()
local cleared, clearedErr = pcall(_resolveSecondArgument, false, second)
assert(not cleared and string.find(clearedErr, "no longer available"))

local wrong, wrongErr = pcall(_resolveSecondArgument, false, _wrongUserdata)
assert(not wrong and string.find(wrongErr, "EntitiesSaveState"))
)lua";

    if (LuaRuntime::InitializeFromBuffer(script, std::strlen(script),
                                         "@entity-save-state-resolution.lua") !=
        LuaRuntime::LuaInitResult::Success) {
        char error[2048]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
    assert(LuaRuntime::ShutdownForModReload());
    LuaRuntime::SetRuntimeExtensionInstaller(nullptr);
    repentogon::SetNativePort(nullptr);
    SetSessionSaveFilePort(nullptr);
}
'''


class EntitySaveStateResolutionTests(unittest.TestCase):
    def test_resolution_requires_a_current_view_at_the_requested_index(self):
        with tempfile.TemporaryDirectory(prefix="entity-save-state-resolution-") as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
