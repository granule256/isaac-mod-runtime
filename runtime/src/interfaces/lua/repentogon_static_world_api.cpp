#include "interfaces/lua/repentogon_static_world_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

constexpr char kCameraMetatable[] = "IsaacRuntime.Camera";
constexpr char kGenericPromptMetatable[] = "IsaacRuntime.GenericPrompt";
constexpr char kStaticWorldBatchName[] = "static-world";

struct CameraHandle {
    std::uintptr_t game;
    std::uintptr_t room;
    std::uintptr_t camera;
    std::uintptr_t module;
};

struct GenericPromptHandle {
    std::uintptr_t game;
    std::uintptr_t prompt;
    std::uintptr_t module;
};

static_assert(sizeof(CameraHandle) == 4 * sizeof(std::uintptr_t));
static_assert(sizeof(GenericPromptHandle) == 3 * sizeof(std::uintptr_t));

using Native = RepentogonStaticWorldNative;

api100_native::Cache g_NativeCache[static_cast<std::size_t>(Native::Count)]{};

#if !defined(__SWITCH__)
RepentogonStaticWorldNativeTestBindings g_TestBindings{};
#endif

void RequireGameThread(lua_State* state, const char* family) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "%s access requires the game thread", family);
    }
}

std::uintptr_t CurrentGame(lua_State* state) {
    RequireGameThread(state, "Static world API");
    std::uintptr_t owner{};
    std::uintptr_t game{};
    if (!engine_memory::ReadAt(LuaRuntime::GameOwnerSlot(), &owner,
                               engine_memory::EngineMemoryReadable) ||
        !owner ||
        !engine_memory::ReadAt(owner, &game,
                               engine_memory::EngineMemoryReadable) ||
        !game) {
        luaL_error(state, "Game is unavailable");
    }
    return game;
}

std::uintptr_t CurrentRoom(lua_State* state, std::uintptr_t game) {
    std::uintptr_t room{};
    if (!engine_memory::ReadField(game, kGameRoomPointerOffset, &room,
                                  engine_memory::EngineMemoryReadable) ||
        !room) {
        luaL_error(state, "Room is unavailable");
    }
    return room;
}

std::uintptr_t CameraAt(lua_State* state, std::uintptr_t room) {
    std::uintptr_t camera{};
    if (!engine_memory::ReadField(room, kRepentogonRoomCameraOffset, &camera,
                                  engine_memory::EngineMemoryReadable) ||
        !camera ||
        !engine_memory::EngineMemoryReadable(
            camera, kRepentogonCameraObjectSize)) {
        luaL_error(state, "Camera is unavailable");
    }
    return camera;
}

std::uintptr_t RequireCamera(lua_State* state) {
    const auto* handle = static_cast<const CameraHandle*>(
        luaL_checkudata(state, 1, kCameraMetatable));
    if (lua_rawlen(state, 1) < sizeof(CameraHandle)) {
        luaL_error(state, "Camera reference is no longer available");
    }
    const auto game = CurrentGame(state);
    const auto room = CurrentRoom(state, game);
    const auto camera = CameraAt(state, room);
    if (handle->module != LuaRuntime::EngineModuleBase() ||
        handle->game != game || handle->room != room ||
        handle->camera != camera) {
        luaL_error(state, "Camera reference is no longer available");
    }
    return camera;
}

std::uintptr_t RequireGenericPrompt(lua_State* state) {
    const auto* handle = static_cast<const GenericPromptHandle*>(
        luaL_checkudata(state, 1, kGenericPromptMetatable));
    if (lua_rawlen(state, 1) < sizeof(GenericPromptHandle)) {
        luaL_error(state, "GenericPrompt reference is no longer available");
    }
    const auto game = CurrentGame(state);
    if (game > UINTPTR_MAX - kRepentogonGameGenericPromptOffset) {
        luaL_error(state, "GenericPrompt is unavailable");
    }
    const auto prompt = game + kRepentogonGameGenericPromptOffset;
    if (!engine_memory::EngineMemoryReadable(
            prompt, kRepentogonGenericPromptObjectReadSize) ||
        handle->module != LuaRuntime::EngineModuleBase() ||
        handle->game != game || handle->prompt != prompt) {
        luaL_error(state, "GenericPrompt reference is no longer available");
    }
    return prompt;
}

RepentogonStaticWorldVector RequireVector(lua_State* state, int index) {
    const auto* vector = RequireVectorArgument(state, index);
    return {vector->x, vector->y};
}

void RequireNoArguments(lua_State* state, const char* name) {
    if (lua_gettop(state) != 1) {
        luaL_error(state, "%s accepts no arguments", name);
    }
}

std::uintptr_t NativeAddress(lua_State* state, Native method) {
    const auto index = static_cast<std::size_t>(method);
    if (index >= kRepentogonStaticWorldNativeEntries.size()) {
        luaL_error(state, "invalid static world native");
    }
    std::uintptr_t host = 0;
#if !defined(__SWITCH__)
    switch (method) {
        case Native::CameraSetFocusPosition:
            host = engine_call::AddressOfFunction(
                g_TestBindings.cameraSetFocusPosition);
            break;
        case Native::CameraSnapToPosition:
            host = engine_call::AddressOfFunction(
                g_TestBindings.cameraSnapToPosition);
            break;
        case Native::CameraIsPosVisible:
            host = engine_call::AddressOfFunction(
                g_TestBindings.cameraIsPosVisible);
            break;
        case Native::CameraDoUpdate:
            host = engine_call::AddressOfFunction(
                g_TestBindings.cameraDoUpdate);
            break;
        case Native::GenericPromptInitialize:
            host = engine_call::AddressOfFunction(
                g_TestBindings.genericPromptInitialize);
            break;
        case Native::GenericPromptShow:
            host = engine_call::AddressOfFunction(
                g_TestBindings.genericPromptShow);
            break;
        case Native::GenericPromptIsActive:
            host = engine_call::AddressOfFunction(
                g_TestBindings.genericPromptIsActive);
            break;
        case Native::GenericPromptUpdate:
            host = engine_call::AddressOfFunction(
                g_TestBindings.genericPromptUpdate);
            break;
        case Native::GenericPromptRender:
            host = engine_call::AddressOfFunction(
                g_TestBindings.genericPromptRender);
            break;
        case Native::GenericPromptSetText:
            host = engine_call::AddressOfFunction(
                g_TestBindings.genericPromptSetText);
            break;
        case Native::Count:
            break;
    }
    if (!host) {
        luaL_error(state, "static world native test binding is unavailable");
    }
#endif
    const auto& entry = kRepentogonStaticWorldNativeEntries[index];
    return api100_native::Resolve(
        state, {entry.offset, entry.guard.data()}, g_NativeCache[index], host);
}

template<class Function>
Function NativeFunction(lua_State* state, Native method) {
    return engine_call::AsFunction<Function>(NativeAddress(state, method));
}

void PushCamera(lua_State* state, std::uintptr_t game, std::uintptr_t room,
                std::uintptr_t camera) {
    auto* handle = static_cast<CameraHandle*>(
        lua_newuserdata(state, sizeof(CameraHandle)));
    *handle = {game, room, camera, LuaRuntime::EngineModuleBase()};
    luaL_setmetatable(state, kCameraMetatable);
}

void PushGenericPrompt(lua_State* state, std::uintptr_t game,
                       std::uintptr_t prompt) {
    auto* handle = static_cast<GenericPromptHandle*>(
        lua_newuserdata(state, sizeof(GenericPromptHandle)));
    *handle = {game, prompt, LuaRuntime::EngineModuleBase()};
    luaL_setmetatable(state, kGenericPromptMetatable);
}

void RegisterClass(lua_State* state, const char* metatable) {
    const bool created = luaL_newmetatable(state, metatable) != 0;
    lua_getfield(state, -1, "__methods");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, -3, "__methods");
    }
    if (created) {
        lua_pushcfunction(state, NativeClassMethodIndex);
        lua_setfield(state, -3, "__index");
    }
    lua_pop(state, 2);
}

void PushOwnerMethodTable(lua_State* state, const char* metatable,
                          const char* owner) {
    luaL_getmetatable(state, metatable);
    if (!lua_istable(state, -1)) {
        luaL_error(state, "%s metatable is unavailable", owner);
    }
    lua_getfield(state, -1, "__index");
    if (lua_istable(state, -1)) {
        lua_remove(state, -2);
        return;
    }
    if (lua_iscfunction(state, -1)) {
        if (lua_getupvalue(state, -1, 1) != nullptr) {
            if (lua_istable(state, -1)) {
                lua_remove(state, -2);
                lua_remove(state, -2);
                return;
            }
            lua_pop(state, 1);
        }
    }
    lua_pop(state, 1);
    lua_getfield(state, -1, "__methods");
    if (!lua_istable(state, -1)) {
        luaL_error(state, "%s method table is unavailable", owner);
    }
    lua_remove(state, -2);
}

void VerifyOwnerHandlers(lua_State* state, const char* owner) {
    std::size_t expected = 0;
    for (const auto& row : kRepentogonStaticWorldHandlers) {
        if (std::strcmp(row.owner, owner) != 0) {
            continue;
        }
        ++expected;
        lua_getfield(state, -1, row.name);
        const bool present = lua_iscfunction(state, -1);
        lua_pop(state, 1);
        if (!present) {
            luaL_error(state, "%s.%s was not attached", owner, row.name);
        }
    }
    if (expected == 0) {
        luaL_error(state, "%s has no static world handlers", owner);
    }
}

void AttachOwner(lua_State* state, const char* metatable, const char* owner,
                 const char* requiredMethod) {
    PushOwnerMethodTable(state, metatable, owner);
    static_cast<void>(AttachOwnerMethods(state, owner, nullptr, 0));
    VerifyOwnerHandlers(state, owner);
    lua_getfield(state, -1, requiredMethod);
    const bool requiredPresent = lua_iscfunction(state, -1);
    lua_pop(state, 1);
    if (!requiredPresent) {
        luaL_error(state, "%s.%s was not attached", owner, requiredMethod);
    }
    lua_pop(state, 1);
}

int Initialize(lua_State* state) {
    RegisterClass(state, kCameraMetatable);
    RegisterClass(state, kGenericPromptMetatable);

    PushOwnerMethodTable(state, kCameraMetatable, "Camera");
    static_cast<void>(AttachOwnerMethods(state, "Camera", nullptr, 0));
    VerifyOwnerHandlers(state, "Camera");
    lua_pop(state, 1);

    PushOwnerMethodTable(state, kGenericPromptMetatable, "GenericPrompt");
    static_cast<void>(AttachOwnerMethods(state, "GenericPrompt", nullptr, 0));
    VerifyOwnerHandlers(state, "GenericPrompt");
    lua_pop(state, 1);

    AttachOwner(state, LuaRuntime::kRoomMetatable, "Room", "GetCamera");
    AttachOwner(state, LuaRuntime::kGameMetatable, "Game", "GetGenericPrompt");

    PublishNativeClass(state, "Camera", kCameraMetatable);
    PublishNativeClass(state, "GenericPrompt", kGenericPromptMetatable);
    return 0;
}

constexpr RepentogonApiBinding kApis[] = {
    {{0x0404F001, ApiDomain::Room, "Room", "GetCamera",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonRoomGetCamera},
    {{0x0404F002, ApiDomain::Room, "Camera", "SetFocusPosition",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonCameraSetFocusPosition},
    {{0x0404F003, ApiDomain::Room, "Camera", "SnapToPosition",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonCameraSnapToPosition},
    {{0x0404F004, ApiDomain::Room, "Camera", "IsPosVisible",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonCameraIsPosVisible},
    {{0x0404F005, ApiDomain::Room, "Camera", "Update",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonCameraUpdate},
    {{0x0204F101, ApiDomain::Game, "Game", "GetGenericPrompt",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGameGetGenericPrompt},
    {{0x0204F102, ApiDomain::Game, "GenericPrompt", "Initialize",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptInitialize},
    {{0x0204F103, ApiDomain::Game, "GenericPrompt", "Show",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptShow},
    {{0x0204F104, ApiDomain::Game, "GenericPrompt", "IsActive",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptIsActive},
    {{0x0204F105, ApiDomain::Game, "GenericPrompt", "Update",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptUpdate},
    {{0x0204F106, ApiDomain::Game, "GenericPrompt", "Render",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptRender},
    {{0x0204F107, ApiDomain::Game, "GenericPrompt", "SetText",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptSetText},
    {{0x0204F108, ApiDomain::Game, "GenericPrompt", "GetCurrentSelection",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptGetCurrentSelection},
    {{0x0204F109, ApiDomain::Game, "GenericPrompt", "GetSubmittedSelection",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonGenericPromptGetSubmittedSelection},
};

static_assert(std::size(kApis) == kRepentogonStaticWorldHandlers.size());

enum class ErasedEnemyEntry { Clear, AddIds, AddEntity, Remove };
constexpr std::uint8_t kErasedEnemyGuards[][16] = {
    {0x08,0xe0,0x8b,0x52,0x88,0x06,0xa0,0x72,0x08,0x00,0x08,0x8b,0x09,0x01,0x40,0xf9},
    {0xfd,0x7b,0xbd,0xa9,0xf6,0x57,0x01,0xa9,0xfd,0x03,0x00,0x91,0xf4,0x4f,0x02,0xa9},
    {0x28,0x08,0x47,0x29,0x23,0x40,0x40,0xb9,0xe1,0x03,0x08,0x2a,0xcc,0x73,0x0c,0x14},
    {0xfd,0x7b,0xbb,0xa9,0xf9,0x0b,0x00,0xf9,0xfd,0x03,0x00,0x91,0xf8,0x5f,0x02,0xa9},
};
constexpr api100_native::Entry kErasedEnemyEntries[] = {
    {0x35d668, kErasedEnemyGuards[0]}, {0x35d680, kErasedEnemyGuards[1]},
    {0x35db34, kErasedEnemyGuards[2]}, {0x35d810, kErasedEnemyGuards[3]},
};
api100_native::Cache g_ErasedEnemyCache[std::size(kErasedEnemyEntries)]{};

template<class NativeFn>
NativeFn ErasedEnemyNative(lua_State* state, ErasedEnemyEntry entry) {
    const auto index = static_cast<std::size_t>(entry);
    return engine_call::AsFunction<NativeFn>(api100_native::Resolve(
        state, kErasedEnemyEntries[index], g_ErasedEnemyCache[index], 0));
}

void* GameReceiver(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    return engine_memory::AsObject(CurrentGame(state));
}

int ClearErasedEnemies(lua_State* state) {
    auto* game = GameReceiver(state);
    ErasedEnemyNative<void(*)(void*)>(state, ErasedEnemyEntry::Clear)(game);
    return 0;
}

int AddErasedEnemy(lua_State* state) {
    auto* game = GameReceiver(state);
    if (lua_type(state, 2) == LUA_TUSERDATA) {
        const auto entity = ResolveEngineReceiver(state, FieldReceipt::Entity, 2);
        luaL_argcheck(state, entity != 0, 2, "live Entity expected");
        ErasedEnemyNative<void(*)(void*, void*)>(state, ErasedEnemyEntry::AddEntity)(
            game, engine_memory::AsObject(entity));
    } else {
        const auto type = static_cast<std::int32_t>(luaL_checkinteger(state, 2));
        const auto variant = static_cast<std::int32_t>(luaL_checkinteger(state, 3));
        ErasedEnemyNative<void(*)(void*, std::int32_t, std::int32_t, std::int32_t)>(
            state, ErasedEnemyEntry::AddIds)(game, type, variant, 0);
    }
    return 0;
}

int RemoveErasedEnemy(lua_State* state) {
    auto* game = GameReceiver(state);
    const auto type = static_cast<std::int32_t>(luaL_checkinteger(state, 2));
    const auto variant = static_cast<std::int32_t>(luaL_optinteger(state, 3, -1));
    ErasedEnemyNative<void(*)(void*, std::int32_t, std::int32_t, std::int32_t)>(
        state, ErasedEnemyEntry::Remove)(game, type, variant, 0);
    return 0;
}

int GetShopVisits(lua_State* state) {
    const auto game = engine_memory::AddressOf(GameReceiver(state));
    // Game::AddShopVisits @ 0x35af48 increments this signed counter.
    std::int32_t count{};
    if (!engine_memory::ReadField(game, 0x26fa7c, &count, engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "Game shop visits are unavailable");
    }
    lua_pushinteger(state, count);
    return 1;
}

constexpr RepentogonApiBinding kGameStateApis[] = {
    {{0x0204F201, ApiDomain::Game, "Game", "AddErasedEnemy", {}, 0,
        ThreadAffinity::ManagedCallback, ApiMaturity::Experimental}, AddErasedEnemy},
    {{0x0204F202, ApiDomain::Game, "Game", "ClearErasedEnemies", {}, 0,
        ThreadAffinity::ManagedCallback, ApiMaturity::Experimental}, ClearErasedEnemies},
    {{0x0204F203, ApiDomain::Game, "Game", "RemoveErasedEnemy", {}, 0,
        ThreadAffinity::ManagedCallback, ApiMaturity::Experimental}, RemoveErasedEnemy},
    {{0x0204F204, ApiDomain::Game, "Game", "GetShopVisits", {}, 0,
        ThreadAffinity::ManagedCallback, ApiMaturity::Experimental}, GetShopVisits},
};

}  // namespace

int RepentogonRoomGetCamera(lua_State* state) {
    static_cast<void>(luaL_checkudata(state, 1, LuaRuntime::kRoomMetatable));
    RequireNoArguments(state, "Room:GetCamera");
    const auto game = CurrentGame(state);
    const auto room = CurrentRoom(state, game);
    const auto camera = CameraAt(state, room);
    PushCamera(state, game, room, camera);
    return 1;
}

int RepentogonCameraSetFocusPosition(lua_State* state) {
    const auto camera = RequireCamera(state);
    const auto position = RequireVector(state, 2);
    NativeFunction<void (*)(void*, const RepentogonStaticWorldVector&)>(
        state, Native::CameraSetFocusPosition)(
        engine_memory::AsObject(camera), position);
    return 0;
}

int RepentogonCameraSnapToPosition(lua_State* state) {
    const auto camera = RequireCamera(state);
    const auto position = RequireVector(state, 2);
    NativeFunction<void (*)(void*, const RepentogonStaticWorldVector&)>(
        state, Native::CameraSnapToPosition)(
        engine_memory::AsObject(camera), position);
    if (!engine_memory::WriteField(
            camera, kRepentogonCameraOverrideOffset, std::uint8_t{1},
            engine_memory::EngineMemoryWritable)) {
        return luaL_error(state, "Camera override flag is unavailable");
    }
    return 0;
}

int RepentogonCameraIsPosVisible(lua_State* state) {
    const auto camera = RequireCamera(state);
    const auto position = RequireVector(state, 2);
    const bool visible =
        NativeFunction<bool (*)(void*, const RepentogonStaticWorldVector&)>(
            state, Native::CameraIsPosVisible)(
            engine_memory::AsObject(camera), position);
    lua_pushboolean(state, visible);
    return 1;
}

int RepentogonCameraUpdate(lua_State* state) {
    const auto camera = RequireCamera(state);
    const bool flag = lua_toboolean(state, 2) != 0;
    NativeFunction<void (*)(void*, bool)>(state, Native::CameraDoUpdate)(
        engine_memory::AsObject(camera), flag);
    return 0;
}

int RepentogonGameGetGenericPrompt(lua_State* state) {
    static_cast<void>(luaL_checkudata(state, 1, LuaRuntime::kGameMetatable));
    RequireNoArguments(state, "Game:GetGenericPrompt");
    const auto game = CurrentGame(state);
    if (game > UINTPTR_MAX - kRepentogonGameGenericPromptOffset) {
        return luaL_error(state, "GenericPrompt is unavailable");
    }
    const auto prompt = game + kRepentogonGameGenericPromptOffset;
    if (!engine_memory::EngineMemoryReadable(
            prompt, kRepentogonGenericPromptObjectReadSize)) {
        return luaL_error(state, "GenericPrompt is unavailable");
    }
    PushGenericPrompt(state, game, prompt);
    return 1;
}

int RepentogonGenericPromptInitialize(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    const bool smallPrompt = lua_toboolean(state, 2) != 0;
    NativeFunction<void (*)(void*, bool)>(
        state, Native::GenericPromptInitialize)(
        engine_memory::AsObject(prompt), smallPrompt);
    return 0;
}

int RepentogonGenericPromptShow(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    NativeFunction<void (*)(void*)>(state, Native::GenericPromptShow)(
        engine_memory::AsObject(prompt));
    return 0;
}

int RepentogonGenericPromptIsActive(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    const bool active =
        NativeFunction<bool (*)(const void*)>(
            state, Native::GenericPromptIsActive)(
            engine_memory::AsObject(prompt));
    lua_pushboolean(state, active);
    return 1;
}

int RepentogonGenericPromptUpdate(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    const bool processInput = lua_toboolean(state, 2) != 0;
    NativeFunction<void (*)(void*, bool)>(
        state, Native::GenericPromptUpdate)(
        engine_memory::AsObject(prompt), processInput);
    return 0;
}

int RepentogonGenericPromptRender(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    NativeFunction<void (*)(void*)>(state, Native::GenericPromptRender)(
        engine_memory::AsObject(prompt));
    return 0;
}

int RepentogonGenericPromptSetText(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    const char* text1 = luaL_optstring(state, 2, "");
    const char* text2 = luaL_optstring(state, 3, "");
    const char* text3 = luaL_optstring(state, 4, "");
    const char* text4 = luaL_optstring(state, 5, "");
    const char* text5 = luaL_optstring(state, 6, "");
    NativeFunction<void (*)(void*, const char*, const char*, const char*,
                            const char*, const char*)>(
        state, Native::GenericPromptSetText)(
        engine_memory::AsObject(prompt), text1, text2, text3, text4, text5);
    return 0;
}

int RepentogonGenericPromptGetCurrentSelection(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    std::int32_t selection{};
    if (!engine_memory::ReadField(
            prompt, kRepentogonGenericPromptCurrentSelectionOffset, &selection,
            engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "GenericPrompt current selection is unavailable");
    }
    lua_pushinteger(state, selection);
    return 1;
}

int RepentogonGenericPromptGetSubmittedSelection(lua_State* state) {
    const auto prompt = RequireGenericPrompt(state);
    std::int32_t selection{};
    if (!engine_memory::ReadField(
            prompt, kRepentogonGenericPromptSubmittedSelectionOffset,
            &selection, engine_memory::EngineMemoryReadable)) {
        return luaL_error(
            state, "GenericPrompt submitted selection is unavailable");
    }
    lua_pushinteger(state, selection);
    return 1;
}

int RegisterRepentogonStaticWorldApi(lua_State* state) {
    return Initialize(state);
}

constinit const RepentogonBatch kRepentogonStaticWorldBatch{
    kStaticWorldBatchName,
    kApis,
    std::size(kApis),
    nullptr,
    0,
    nullptr,
    0,
    &Initialize,
    nullptr,
    nullptr,
};

constinit const RepentogonBatch kRepentogonGameStateApiBatch{
    .name = "game-state-apis",
    .apis = kGameStateApis,
    .apiCount = std::size(kGameStateApis),
};

const RepentogonBatch& StaticWorldBatch() noexcept {
    return kRepentogonStaticWorldBatch;
}

#if !defined(__SWITCH__)
void SetRepentogonStaticWorldNativeTestBindings(
    RepentogonStaticWorldNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    for (auto& cache : g_NativeCache) {
        cache = {};
    }
}
#endif

}  // namespace isaac::runtime
