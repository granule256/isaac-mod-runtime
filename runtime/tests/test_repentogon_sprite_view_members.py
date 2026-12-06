"""Read-only REPENTOGON sprite view members use pinned Switch layouts."""
import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support

RUNTIME = Path(__file__).resolve().parents[1]
SOURCE = RUNTIME / "source"
SPRITE_API = RUNTIME / "src/interfaces/lua/repentogon_sprite_api.cpp"

DRIVER = r'''
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/engine_color_mod.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_sprite_api.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <thread>

using namespace isaac::runtime;
using namespace isaac::runtime::repentogon;

static bool ready = true;
static bool installed = true;
static bool alive = true;
static bool Ready() noexcept { return ready; }
static bool Install() noexcept { return installed; }

alignas(16) static std::array<unsigned char, 0x400> anm2{};
alignas(16) static std::array<unsigned char, 0x150 * 2> animationSlots{};
static unsigned char* const mainData = animationSlots.data();
static unsigned char* const overlayData = animationSlots.data() + 0x150;
alignas(16) static std::array<unsigned char, 0x30> mainLayers{};
alignas(16) static std::array<unsigned char, 0x30> overlayLayers{};
alignas(16) static std::array<unsigned char, 0xd8> mainFrames{};
alignas(16) static std::array<unsigned char, 0xd8> overlayFrames{};
alignas(16) static std::array<unsigned char, 0x30> mainNullLayers{};
alignas(16) static std::array<unsigned char, 0x54> nullFrame{};
alignas(16) static std::array<unsigned char, 0x160> layerStates{};
alignas(16) static std::array<unsigned char, 0x40> layerData0{};
alignas(16) static std::array<unsigned char, 0x40> layerData1{};
alignas(16) static std::array<std::int32_t, 2> overlayLayerFrames{0, 0};

static constexpr std::size_t kLayerStride = 0x18;
static constexpr std::size_t kFrameStride = 0x6c;
static constexpr std::size_t kLayerStateStride = 0xb0;

static bool SpriteAlive(std::uintptr_t address) noexcept {
    return alive && address == reinterpret_cast<std::uintptr_t>(anm2.data());
}

template<class T, std::size_t N>
static void Put(std::array<unsigned char, N>& bytes, std::size_t offset, T value) {
    assert(offset + sizeof(value) <= bytes.size());
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

template<class T>
static void Put(unsigned char* bytes, std::size_t offset, T value) {
    std::memcpy(bytes + offset, &value, sizeof(value));
}

static void PutString(unsigned char* bytes, const char* value) {
    std::memset(bytes, 0, 24);
    const auto size = std::strlen(value);
    assert(size <= 22);
    bytes[0] = static_cast<unsigned char>(size << 1);
    std::memcpy(bytes + 1, value, size);
}

static void PutColor(unsigned char* bytes, std::size_t offset) {
    for (std::size_t index = 0; index < 4; ++index) {
        Put(bytes, offset + index * sizeof(float),
            static_cast<float>(index + 1) * 0.25F);
    }
    for (std::size_t index = 0; index < 4; ++index) {
        Put(bytes, offset + 0x10 + index * sizeof(float),
            static_cast<float>(index + 5) * 0.125F);
    }
    for (std::size_t index = 0; index < 3; ++index) {
        Put(bytes, offset + 0x20 + index * sizeof(float),
            static_cast<float>(index + 1));
    }
}

static void InitData(unsigned char* data, unsigned char* layers,
                     std::array<unsigned char, 0xd8>& frames,
                     const char* name, std::int32_t firstId,
                     float widthBase, float heightBase) {
    PutString(data, name);
    Put(data, 0x18, reinterpret_cast<std::uintptr_t>(layers));
    Put(data, 0x20, std::int32_t{2});
    Put(data, 0x44, std::int32_t{40});
    for (std::size_t index = 0; index < 64; ++index) {
        Put(data, 0x4c + index * sizeof(std::int32_t), std::int32_t{-1});
    }
    Put(data, 0x4c + static_cast<std::size_t>(firstId) * sizeof(std::int32_t),
        std::int32_t{0});
    Put(data, 0x4c + static_cast<std::size_t>(firstId + 1) * sizeof(std::int32_t),
        std::int32_t{1});

    for (std::size_t layer = 0; layer < 2; ++layer) {
        const auto base = layer * kLayerStride;
        Put(layers, base, static_cast<std::int32_t>(firstId + layer));
        Put(layers, base + 0x08,
            reinterpret_cast<std::uintptr_t>(frames.data()));
        Put(layers, base + 0x10, std::int32_t{2});
        Put(layers, base + 0x14, static_cast<std::uint8_t>(layer == 0));
    }

    for (std::size_t frame = 0; frame < 2; ++frame) {
        const auto base = frame * kFrameStride;
        Put(frames, base + 0x00, 1.5F + static_cast<float>(frame));
        Put(frames, base + 0x04, 2.25F + static_cast<float>(frame));
        Put(frames, base + 0x08,
            widthBase + static_cast<float>(frame));
        Put(frames, base + 0x0c,
            heightBase + static_cast<float>(frame));
        Put(frames, base + 0x18, 2.0F + static_cast<float>(frame));
        Put(frames, base + 0x1c, 3.0F + static_cast<float>(frame));
        Put(frames, base + 0x28, std::int32_t{1 + static_cast<int>(frame)});
        Put(frames, base + 0x2c, std::uint8_t{1});
        PutColor(frames.data(), base + 0x30);
        Put(frames, base + 0x5c, 0.75F + static_cast<float>(frame));
        Put(frames, base + 0x60, static_cast<std::uint8_t>(frame == 0));
        Put(frames, base + 0x64, static_cast<std::int32_t>(frame * 2));
        Put(frames, base + 0x68, static_cast<std::int32_t>(frame * 2 + 2));
    }
}

static void InitLayerState(std::array<unsigned char, 0x40>& data,
                           const char* name) {
    PutString(data.data() + 0x08, name);
}

static void InitFixture() {
    InitData(mainData, mainLayers.data(), mainFrames, "MainAnim", 2, 21.0F, 11.0F);
    InitData(overlayData, overlayLayers.data(), overlayFrames, "OverlayAnim", 9, 71.0F, 81.0F);
    InitLayerState(layerData0, "LayerA");
    InitLayerState(layerData1, "LayerB");

    Put(mainData, 0x28, reinterpret_cast<std::uintptr_t>(mainNullLayers.data()));
    Put(mainData, 0x30, std::int32_t{1});
    Put(mainNullLayers, 0x08, reinterpret_cast<std::uintptr_t>(nullFrame.data()));
    Put(mainNullLayers, 0x10, std::int32_t{1});
    Put(nullFrame, 0x00, 7.5F);
    Put(nullFrame, 0x04, -3.5F);
    Put(nullFrame, 0x08, std::int32_t{1});
    Put(nullFrame, 0x0c, std::uint8_t{1});
    Put(nullFrame, 0x10, 2.5F);
    Put(nullFrame, 0x14, 3.5F);
    PutColor(nullFrame.data(), 0x18);
    Put(nullFrame, 0x44, 1.75F);
    Put(nullFrame, 0x48, std::uint8_t{0});

    Put(anm2, 0x30 + 0x08, reinterpret_cast<std::uintptr_t>(mainData));
    Put(anm2, 0x60 + 0x08, reinterpret_cast<std::uintptr_t>(overlayData));
    Put(anm2, 0x60 + 0x10,
        reinterpret_cast<std::uintptr_t>(overlayLayerFrames.data()));
    Put(anm2, 0x98, reinterpret_cast<std::uintptr_t>(animationSlots.data()));
    Put(anm2, 0xa0, std::int32_t{2});
    Put(anm2, 0xa8, reinterpret_cast<std::uintptr_t>(layerStates.data()));
    Put(anm2, 0xb0, std::int32_t{2});

    for (std::size_t index = 0; index < 2; ++index) {
        const auto base = index * kLayerStateStride;
        Put(layerStates, base,
            reinterpret_cast<std::uintptr_t>(
                index == 0 ? layerData0.data() : layerData1.data()));
        Put(layerStates, base + 0x3a, static_cast<std::uint8_t>(index == 0));
        Put(layerStates, base + 0x3b, static_cast<std::uint8_t>(index == 1));
        Put(layerStates, base + 0x44,
            index == 0 ? 0.5F : 1.5F);
        Put(layerStates, base + 0x48, index == 0 ? 4.0F : 5.0F);
        Put(layerStates, base + 0x4c, index == 0 ? -6.0F : -7.0F);
        PutColor(layerStates.data(), base + 0x50);
        Put(layerStates, base + 0x7c, static_cast<std::uint8_t>(index == 0));
        Put(layerStates, base + 0x94, index == 0 ? 8.0F : 9.0F);
        Put(layerStates, base + 0x98, index == 0 ? 10.0F : 11.0F);
    }
}

static constexpr RepentogonApiBinding Api(std::uint32_t sequence, const char* owner,
                                          const char* name, lua_CFunction handler) {
    return {{0x0E026000U + sequence, ApiDomain::Isaac, owner, name, {}, 0,
             ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
            handler};
}

static constexpr RepentogonApiBinding kSpriteApis[] = {
    Api(0x001, "Sprite", "GetAllAnimationData", RepentogonSpriteGetAllAnimationData),
    Api(0x002, "Sprite", "GetOverlayAnimationData", RepentogonSpriteGetOverlayAnimationData),
    Api(0x003, "Sprite", "GetOverlayLayerFrameData", RepentogonSpriteGetOverlayLayerFrameData),
    Api(0x004, "Sprite", "GetAllLayers", RepentogonSpriteGetAllLayers),
    Api(0x005, "Sprite", "GetNullFrame", RepentogonSpriteGetNullFrame),
    Api(0x006, "Sprite", "GetLayer", RepentogonSpriteGetLayer),
    Api(0x007, "AnimationData", "GetAllLayers", RepentogonAnimationDataGetAllLayers),
    Api(0x008, "AnimationData", "GetName", RepentogonAnimationDataGetName),
    Api(0x009, "AnimationData", "IsLoopingAnimation", RepentogonAnimationDataIsLoopingAnimation),
    Api(0x00A, "AnimationData", "GetLayer", RepentogonAnimationDataGetLayer),
    Api(0x00B, "AnimationLayer", "GetFrame", RepentogonAnimationLayerGetFrame),
    Api(0x00C, "AnimationLayer", "GetLayerID", RepentogonAnimationLayerGetLayerID),
    Api(0x00D, "AnimationLayer", "IsVisible", RepentogonAnimationLayerIsVisible),
    Api(0x00E, "AnimationFrame", "GetCrop", RepentogonAnimationFrameGetCrop),
    Api(0x00F, "AnimationFrame", "GetHeight", RepentogonAnimationFrameGetHeight),
    Api(0x010, "AnimationFrame", "GetScale", RepentogonAnimationFrameGetScale),
    Api(0x011, "AnimationFrame", "GetRotation", RepentogonAnimationFrameGetRotation),
    Api(0x012, "AnimationFrame", "IsInterpolated", RepentogonAnimationFrameIsInterpolated),
    Api(0x013, "AnimationFrame", "GetEndFrame", RepentogonAnimationFrameGetEndFrame),
    Api(0x014, "NullFrame", "GetColor", RepentogonNullFrameGetColor),
    Api(0x015, "NullFrame", "GetRotation", RepentogonNullFrameGetRotation),
    Api(0x016, "NullFrame", "IsVisible", RepentogonNullFrameIsVisible),
    Api(0x017, "LayerState", "GetColor", RepentogonLayerStateGetColor),
    Api(0x018, "LayerState", "GetCropOffset", RepentogonLayerStateGetCropOffset),
    Api(0x019, "LayerState", "GetFlipX", RepentogonLayerStateGetFlipX),
    Api(0x01A, "LayerState", "GetFlipY", RepentogonLayerStateGetFlipY),
    Api(0x01B, "LayerState", "GetPos", RepentogonLayerStateGetPos),
    Api(0x01C, "LayerState", "GetRotation", RepentogonLayerStateGetRotation),
    Api(0x01D, "LayerState", "IsVisible", RepentogonLayerStateIsVisible),
};

static constexpr RepentogonBatch kSpriteBatch{
    "sprite-view-members", kSpriteApis, std::size(kSpriteApis), nullptr, 0, nullptr, 0,
    RegisterRepentogonSpriteViews, nullptr, Ready,
};
static constexpr RepentogonCatalog kSpriteCatalog{&kSpriteBatch, 1, nullptr};

static int TestVectorIndex(lua_State* state) {
    auto* value = TryVectorArgument(state, 1);
    if (!value) return luaL_error(state, "Vector expected");
    const char* field = luaL_checkstring(state, 2);
    if (std::strcmp(field, "X") == 0) {
        lua_pushnumber(state, value->x);
        return 1;
    }
    if (std::strcmp(field, "Y") == 0) {
        lua_pushnumber(state, value->y);
        return 1;
    }
    lua_pushnil(state);
    return 1;
}

static int ColorComponent(lua_State* state) {
    auto* value = static_cast<LuaRuntime::ColorHandle*>(
        luaL_checkudata(state, 1, LuaRuntime::kColorMetatable));
    const auto index = static_cast<int>(luaL_checkinteger(state, 2));
    const float components[] = {
        value->red, value->green, value->blue, value->alpha,
        value->offsetRed, value->offsetGreen, value->offsetBlue,
        value->colorizeRed, value->colorizeGreen, value->colorizeBlue,
        value->colorizeAmount,
    };
    if (index < 0 || index >= static_cast<int>(std::size(components))) {
        return luaL_error(state, "Color component out of range");
    }
    lua_pushnumber(state, components[index]);
    return 1;
}

static const void* FakeGetAnimationData(const void*, const char*) noexcept {
    return nullptr;
}

static void* FakeGetLayerInt(void*, int id) noexcept {
    if (id < 0 || id >= 2) return nullptr;
    return layerStates.data() + static_cast<std::size_t>(id) * kLayerStateStride;
}

static void* FakeGetLayerName(void*, const char*) noexcept {
    return nullptr;
}

static const void* FakeGetNullFrame(const void*, const char* name) noexcept {
    return name && std::strcmp(name, "Stage") == 0 ? nullFrame.data() : nullptr;
}

static int MakeSprite(lua_State* state) {
    PushCallbackSpriteHandle(state, reinterpret_cast<std::uintptr_t>(anm2.data()), LUA_NOREF);
    return 1;
}

static int Native(lua_State* state) {
    const auto op = static_cast<int>(luaL_checkinteger(state, 1));
    if (op == 1) Put(anm2, 0x68, std::uintptr_t{0});
    if (op == 2) Put(anm2, 0x68, reinterpret_cast<std::uintptr_t>(overlayData));
    if (op == 3 || op == 4) {
        const std::int32_t count = op == 3 ? 0x10001 : 2;
        Put(anm2, 0xa0, count);
        Put(anm2, 0xb0, count);
        Put(mainData, 0x20, count);
    }
    return 0;
}

static void OpenLibraries(lua_State* state) {
    const struct {
        const char* name;
        lua_CFunction open;
    } libraries[] = {
        {"_G", luaopen_base},
        {LUA_TABLIBNAME, luaopen_table},
        {LUA_STRLIBNAME, luaopen_string},
    };
    for (const auto& library : libraries) {
        luaL_requiref(state, library.name, library.open, 1);
        lua_pop(state, 1);
    }
}

static void InstallSupportTypes(lua_State* state) {
    luaL_newmetatable(state, LuaRuntime::kSpriteMetatable);
    lua_newtable(state);
    lua_setfield(state, -2, "__methods");
    lua_pushcfunction(state, NativeClassMethodIndex);
    lua_setfield(state, -2, "__index");
    lua_pop(state, 1);

    luaL_newmetatable(state, LuaRuntime::kVectorMetatable);
    lua_pushcfunction(state, TestVectorIndex);
    lua_setfield(state, -2, "__index");
    lua_pop(state, 1);
    RegisterVectorReferenceMetatable(state);

    luaL_newmetatable(state, LuaRuntime::kColorMetatable);
    lua_pop(state, 1);
}

int main() {
    InitFixture();
    SetRepentogonSpriteNativeTestBindings({
        &FakeGetAnimationData, &FakeGetLayerInt, &FakeGetLayerName, &FakeGetNullFrame});
    LuaRuntime::ObserveGameThread();
    const NativePort port{Ready, Install, SpriteAlive};
    SetNativePort(&port);

    auto* state = luaL_newstate();
    assert(state);
    OpenLibraries(state);
    InstallSupportTypes(state);
    BeginRepentogonEnvironment(state, true, kSpriteCatalog);
    CompleteRepentogonEnvironment(state);
    assert(RepentogonEnvironmentActive());

    lua_pushcfunction(state, MakeSprite);
    lua_setglobal(state, "_newSprite");
    lua_pushcfunction(state, Native);
    lua_setglobal(state, "_native");
    lua_pushcfunction(state, ColorComponent);
    lua_setglobal(state, "_color");

    const char* script = R"lua(
local sprite = _newSprite()

local animations = sprite:GetAllAnimationData()
assert(#animations == 2)
assert(animations[1]:GetName() == 'MainAnim')
assert(animations[2]:GetName() == 'OverlayAnim')
assert(animations[1]:IsLoopingAnimation() == false)
assert(animations[2]:IsLoopingAnimation() == false)

local layers = animations[1]:GetAllLayers()
assert(#layers == 2)
assert(layers[1]:GetLayerID() == 2)
assert(layers[1]:IsVisible() == true)
assert(layers[2]:GetLayerID() == 3)
assert(layers[2]:IsVisible() == false)

local frame = layers[1]:GetFrame(1)
local crop = frame:GetCrop()
assert(crop.X == 1.5 and crop.Y == 2.25)
assert(frame:GetHeight() == 11.0)
local scale = frame:GetScale()
assert(scale.X == 2.0 and scale.Y == 3.0)
assert(frame:GetRotation() == 0.75)
assert(frame:IsInterpolated() == true)
assert(frame:GetEndFrame() == 2)

local null = sprite:GetNullFrame('Stage')
local nullColor = null:GetColor()
assert(_color(nullColor, 0) == 0.25 and _color(nullColor, 3) == 1.0)
assert(_color(nullColor, 4) == 1.0 and _color(nullColor, 6) == 3.0)
assert(null:GetRotation() == 1.75)
assert(null:IsVisible() == true)

local stateLayer = sprite:GetLayer(0)
local layerColor = stateLayer:GetColor()
assert(_color(layerColor, 0) == 0.25 and _color(layerColor, 3) == 1.0)
local cropOffset = stateLayer:GetCropOffset()
assert(cropOffset.X == 8.0 and cropOffset.Y == 10.0)
assert(stateLayer:GetFlipX() == true)
assert(stateLayer:GetFlipY() == false)
local pos = stateLayer:GetPos()
assert(pos.X == 4.0 and pos.Y == -6.0)
assert(stateLayer:GetRotation() == 0.5)
assert(stateLayer:IsVisible() == true)

local spriteLayers = sprite:GetAllLayers()
assert(#spriteLayers == 2)
assert(spriteLayers[1]:GetFlipX() == true)
assert(spriteLayers[2]:GetFlipY() == true)

_native(3)
for _, query in ipairs({function() return sprite:GetAllAnimationData() end,
                        function() return sprite:GetAllLayers() end,
                        function() return animations[1]:GetAllLayers() end}) do
    local ok = pcall(query)
    assert(not ok)
end
_native(4)
assert(#sprite:GetAllAnimationData() == 2 and #sprite:GetAllLayers() == 2)

local overlay = sprite:GetOverlayAnimationData()
assert(overlay:GetName() == 'OverlayAnim')
local overlayFrame = sprite:GetOverlayLayerFrameData(9)
assert(overlayFrame:GetHeight() == 81.0)
assert(overlayFrame:GetEndFrame() == 2)
assert(sprite:GetOverlayLayerFrameData(2) == nil)

_native(1)
assert(sprite:GetOverlayAnimationData() == nil)
assert(sprite:GetOverlayLayerFrameData(9) == nil)
_native(2)

local handlers = {
    sprite.GetAllAnimationData, sprite.GetOverlayAnimationData,
    sprite.GetOverlayLayerFrameData, sprite.GetAllLayers,
    animations[1].GetAllLayers, animations[1].GetName,
    animations[1].IsLoopingAnimation, layers[1].GetLayerID,
    layers[1].IsVisible, frame.GetCrop, frame.GetHeight, frame.GetScale,
    frame.GetRotation, frame.IsInterpolated, frame.GetEndFrame,
    null.GetColor, null.GetRotation, null.IsVisible,
    stateLayer.GetColor, stateLayer.GetCropOffset, stateLayer.GetFlipX,
    stateLayer.GetFlipY, stateLayer.GetPos, stateLayer.GetRotation,
    stateLayer.IsVisible,
}
for _, handler in ipairs(handlers) do
    assert(type(handler) == 'function')
end
)lua";

    if (luaL_loadbuffer(state, script, std::strlen(script),
                        "@repentogon-sprite-view-members.lua") != LUA_OK ||
        lua_pcall(state, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        return 1;
    }

    std::thread worker([] {
        auto* state = luaL_newstate();
        const lua_CFunction handlers[] = {
            RepentogonSpriteGetAllAnimationData,
            RepentogonSpriteGetOverlayAnimationData,
            RepentogonSpriteGetOverlayLayerFrameData,
            RepentogonSpriteGetAllLayers,
            RepentogonAnimationDataGetAllLayers,
            RepentogonAnimationDataGetName,
            RepentogonAnimationDataIsLoopingAnimation,
            RepentogonAnimationLayerGetLayerID,
            RepentogonAnimationLayerIsVisible,
            RepentogonAnimationFrameGetCrop,
            RepentogonAnimationFrameGetHeight,
            RepentogonAnimationFrameGetScale,
            RepentogonAnimationFrameGetRotation,
            RepentogonAnimationFrameIsInterpolated,
            RepentogonAnimationFrameGetEndFrame,
            RepentogonNullFrameGetColor,
            RepentogonNullFrameGetRotation,
            RepentogonNullFrameIsVisible,
            RepentogonLayerStateGetColor,
            RepentogonLayerStateGetCropOffset,
            RepentogonLayerStateGetFlipX,
            RepentogonLayerStateGetFlipY,
            RepentogonLayerStateGetPos,
            RepentogonLayerStateGetRotation,
            RepentogonLayerStateIsVisible,
        };
        for (const auto handler : handlers) {
            lua_pushcfunction(state, handler);
            lua_pushnil(state);
            const auto result = lua_pcall(state, 1, 0, 0);
            const char* message = lua_tostring(state, -1);
            assert(result != LUA_OK && message && std::strstr(message, "game thread"));
            lua_pop(state, 1);
        }
        lua_close(state);
    });
    worker.join();

    EndRepentogonEnvironment(state);
    lua_close(state);
    SetNativePort(nullptr);
    SetRepentogonSpriteNativeTestBindings({});
}
'''


class RepentogonSpriteViewMemberTests(unittest.TestCase):
    def test_read_members_and_overlay_mode(self):
        with tempfile.TemporaryDirectory(prefix="repentogon-sprite-view-members-") as folder:
            extra_sources = (
                () if SPRITE_API in test_support.layered_lua_runtime_sources(SOURCE)
                else (SPRITE_API,)
            )
            binary = test_support.build_lua_harness(
                source_root=SOURCE,
                workdir=Path(folder),
                harness_source=DRIVER,
                extra_sources=extra_sources,
            )
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
