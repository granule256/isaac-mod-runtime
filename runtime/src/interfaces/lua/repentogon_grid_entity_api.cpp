#include "interfaces/lua/repentogon_grid_entity_api.hpp"

#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/object_identity_registry.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"

#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime_state.hpp"
#include "runtime_constants.hpp"

#include <cstdint>
#include <cstring>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

struct GridEntityDowncastSpec {
    const char* metatable;
    const char* className;
    std::uint32_t type;
    std::uintptr_t vtableOffset;
};

constexpr GridEntityDowncastSpec kDowncasts[] = {
    {LuaRuntime::kGridEntityDecorationMetatable, "GridEntityDecoration",
     1, kGridEntity_DecorationVtableOffset},
    {LuaRuntime::kGridEntityFireMetatable, "GridEntityFire",
     13, kGridEntity_FireVtableOffset},
    {LuaRuntime::kGridEntityGravityMetatable, "GridEntityGravity",
     19, kGridEntity_GravityVtableOffset},
    {LuaRuntime::kGridEntityLockMetatable, "GridEntityLock",
     11, kGridEntity_LockVtableOffset},
    {LuaRuntime::kGridEntityStairsMetatable, "GridEntityStairs",
     18, kGridEntity_StairsVtableOffset},
    {LuaRuntime::kGridEntityStatueMetatable, "GridEntityStatue",
     21, kGridEntity_StatueVtableOffset},
    {LuaRuntime::kGridEntityTeleporterMetatable, "GridEntityTeleporter",
     23, kGridEntity_TeleporterVtableOffset},
    {LuaRuntime::kGridEntityWallMetatable, "GridEntityWall",
     15, kGridEntity_WallVtableOffset},
    {LuaRuntime::kGridEntityWebMetatable, "GridEntityWeb",
     10, kGridEntity_WebVtableOffset},
};

static_assert(sizeof(kDowncasts) / sizeof(kDowncasts[0]) ==
              sizeof(LuaRuntime::kGridEntitySubtypeMetatables) /
                  sizeof(LuaRuntime::kGridEntitySubtypeMetatables[0]));

std::uintptr_t GridEntitySubtypeIdentity(lua_State* state, int index) noexcept {
    if (state == nullptr || lua_type(state, index) != LUA_TUSERDATA ||
        lua_rawlen(state, index) < sizeof(LuaRuntime::GridEntityHandle)) {
        return 0;
    }
    const std::uintptr_t entity =
        engine_memory::AddressOf(GridEntityHandleArgument(state, index));
    return entity != 0 && IsLiveGridEntityPointer(entity) ? entity : 0;
}

void RegisterSubtypeMetatable(lua_State* state, const GridEntityDowncastSpec& spec) {
    luaL_newmetatable(state, spec.metatable);
    const int metatable = lua_gettop(state);

    lua_pushcfunction(state, GridEntityIndex);
    lua_setfield(state, metatable, "__index");

    luaL_getmetatable(state, LuaRuntime::kGridEntityMetatable);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 2);
        luaL_error(state, "GridEntity base metatable is unavailable");
    }
    lua_getfield(state, -1, "__newindex");
    lua_setfield(state, metatable, "__newindex");
    lua_pushvalue(state, -1);
    lua_setfield(state, metatable, "__parent");
    lua_pop(state, 1);

    lua_pushstring(state, spec.className);
    lua_setfield(state, metatable, "__type");
    lua_pushstring(state, spec.className);
    lua_setfield(state, metatable, "__class");
    if (!RegisterNativeObjectIdentity(state, metatable, &GridEntitySubtypeIdentity)) {
        lua_pop(state, 1);
        luaL_error(state, "GridEntity subtype identity resolver conflicts");
    }
    lua_pop(state, 1);
}

int PushDowncast(lua_State* state, const GridEntityDowncastSpec& spec, const char* api) {
    if (lua_gettop(state) != 1) {
        return luaL_error(state, "%s accepts no arguments", api);
    }
    const std::uintptr_t entity =
        engine_memory::AddressOf(GridEntityHandleArgument(state, 1));
    if (entity == 0) {
        return luaL_error(state, "%s expects a grid entity", api);
    }

    const std::uintptr_t base = LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable = 0;
    std::uint32_t type = 0;
    if (!IsLiveGridEntityPointer(entity) || base == 0 ||
        base > UINTPTR_MAX - spec.vtableOffset ||
        !engine_memory::ReadAt(entity, &vtable, &engine_memory::EngineMemoryReadable) ||
        !engine_memory::ReadAt(entity + kGridEntityTypeOffset, &type,
                               &engine_memory::EngineMemoryReadable) ||
        vtable != base + spec.vtableOffset || type != spec.type) {
        lua_pushnil(state);
        return 1;
    }

    luaL_getmetatable(state, spec.metatable);
    if (!lua_istable(state, -1)) {
        return luaL_error(state, "%s metatable is unavailable", api);
    }
    // REPENTOGON changes the metatable on the existing userdata. Doing the same
    // keeps rawequal(), GetPtrHash(), and all previous aliases on one identity.
    lua_setmetatable(state, 1);
    lua_settop(state, 1);
    return 1;
}

int ToDecoration(lua_State* state) {
    return PushDowncast(state, kDowncasts[0], "GridEntity:ToDecoration");
}
int ToFire(lua_State* state) {
    return PushDowncast(state, kDowncasts[1], "GridEntity:ToFire");
}
int ToGravity(lua_State* state) {
    return PushDowncast(state, kDowncasts[2], "GridEntity:ToGravity");
}
int ToLock(lua_State* state) {
    return PushDowncast(state, kDowncasts[3], "GridEntity:ToLock");
}
int ToStairs(lua_State* state) {
    return PushDowncast(state, kDowncasts[4], "GridEntity:ToStairs");
}
int ToStatue(lua_State* state) {
    return PushDowncast(state, kDowncasts[5], "GridEntity:ToStatue");
}
int ToTeleporter(lua_State* state) {
    return PushDowncast(state, kDowncasts[6], "GridEntity:ToTeleporter");
}
int ToWall(lua_State* state) {
    return PushDowncast(state, kDowncasts[7], "GridEntity:ToWall");
}
int ToWeb(lua_State* state) {
    return PushDowncast(state, kDowncasts[8], "GridEntity:ToWeb");
}

int Initialize(lua_State* state) {
    for (const auto& spec : kDowncasts) RegisterSubtypeMetatable(state, spec);
    return 0;
}

constexpr RepentogonApiBinding kApis[] = {
    {{0x0E02F200, ApiDomain::Isaac, "GridEntity", "ToDecoration",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToDecoration},
    {{0x0E02F201, ApiDomain::Isaac, "GridEntity", "ToFire",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToFire},
    {{0x0E02F202, ApiDomain::Isaac, "GridEntity", "ToGravity",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToGravity},
    {{0x0E02F203, ApiDomain::Isaac, "GridEntity", "ToLock",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToLock},
    {{0x0E02F204, ApiDomain::Isaac, "GridEntity", "ToStairs",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToStairs},
    {{0x0E02F205, ApiDomain::Isaac, "GridEntity", "ToStatue",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToStatue},
    {{0x0E02F206, ApiDomain::Isaac, "GridEntity", "ToTeleporter",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToTeleporter},
    {{0x0E02F207, ApiDomain::Isaac, "GridEntity", "ToWall",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToWall},
    {{0x0E02F208, ApiDomain::Isaac, "GridEntity", "ToWeb",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ToWeb},
};

constexpr RepentogonBatch kBatch{
    .name = "grid-entity-downcasts",
    .apis = kApis,
    .apiCount = sizeof(kApis) / sizeof(kApis[0]),
    .initialize = &Initialize,
};

}  // namespace

const RepentogonBatch kRepentogonGridEntityBatch = kBatch;

const RepentogonBatch& GridEntityBatch() noexcept {
    return kRepentogonGridEntityBatch;
}

}  // namespace isaac::runtime
