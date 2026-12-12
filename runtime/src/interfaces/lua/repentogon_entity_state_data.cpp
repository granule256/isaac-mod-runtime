#include "interfaces/lua/repentogon_entity_state_data.hpp"
#include "interfaces/lua/entity_save_state_data_module.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/mod_api.hpp"
#include "interfaces/lua/mod_lifecycle_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_save_state_api.hpp"
#include "lua_runtime.hpp"
#include <cstdio>
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr char kRegistry[] = "IsaacRuntime.EntityStateData";
lua_State* g_State{};
const RepentogonEntityStateDataPort* g_Port{};

int OwnerKey(lua_State* state) {
    std::uint64_t value{};
    if (!ModObjectPersistenceNamespace(state, 1, &value))
        return luaL_argerror(state, 1, "ModReference expected");
    if (!PushTrackedModIdentity(state, 1))
        return luaL_argerror(state, 1, "Registered ModReference expected");
    if (lua_rawlen(state, -1) != 0) {
        lua_pushliteral(state, "mod:");
        lua_insert(state, -2);
        lua_concat(state, 2);
        return 1;
    }
    lua_pop(state, 1);
    // Embedded buffers have no author directory. Keep their immutable
    // registered namespace separate from real source roots.
    char key[17]{};
    std::snprintf(key, sizeof(key), "%016llx", static_cast<unsigned long long>(value));
    lua_pushfstring(state, "embedded:%s", key);
    return 1;
}
int EntityKey(lua_State* state) {
    const auto entity = ResolveEngineReceiver(state, FieldReceipt::Entity, 1);
    if (!entity) return luaL_argerror(state, 1, "Entity no longer exists");
    static_cast<void>(PushEntityLifetimeToken(state, entity));
    return 1;
}
int StateKey(lua_State* state) {
    const auto saved = ResolveRepentogonEntitySaveState(state, 1);
    std::uint32_t id{};
    if (!g_Port || !g_Port->stateId || !g_Port->stateId(saved, &id))
        return luaL_argerror(state, 1, "Provided EntitiesSaveState is not supported by EntitySaveStateManager");
    lua_pushinteger(state, static_cast<lua_Integer>(id) + 1);
    return 1;
}
int Call(lua_State* state, const char* operation, int results) {
    if (!LuaRuntime::IsOnGameThread())
        return luaL_error(state, "EntitySaveStateManager requires the game thread");
    lua_settop(state, 2);
    lua_getfield(state, LUA_REGISTRYINDEX, kRegistry);
    lua_getfield(state, -1, operation);
    lua_remove(state, -2);
    lua_insert(state, 1);
    lua_call(state, 2, results);
    return results;
}
struct Mutation {
    const char* operation{};
    std::uintptr_t entity{};
    std::uint32_t id{};
    std::span<const std::uint32_t> sources{}, targets{};
    std::string_view input{};
    std::string* output{};
    std::uint32_t checksum{};
    bool* accepted{};
};
void PushIds(lua_State* state, std::span<const std::uint32_t> ids) {
    lua_createtable(state, static_cast<int>(ids.size()), 0);
    for (std::size_t i = 0; i < ids.size(); ++i) {
        lua_pushinteger(state, static_cast<lua_Integer>(ids[i]) + 1);
        lua_rawseti(state, -2, static_cast<lua_Integer>(i) + 1);
    }
}
int MutateProtected(lua_State* state) {
    const auto& mutation = *static_cast<const Mutation*>(lua_touserdata(state, 1));
    lua_getfield(state, LUA_REGISTRYINDEX, kRegistry);
    lua_getfield(state, -1, mutation.operation);
    if (mutation.output) {
        PushIds(state, mutation.sources);
        lua_pushinteger(state, mutation.checksum);
        lua_call(state, 2, 1);
        std::size_t size{};
        const auto* bytes = luaL_checklstring(state, -1, &size);
        mutation.output->assign(bytes, size);
    } else if (mutation.accepted) {
        PushIds(state, mutation.sources);
        PushIds(state, mutation.targets);
        lua_pushlstring(state, mutation.input.data(), mutation.input.size());
        lua_pushinteger(state, mutation.checksum);
        lua_call(state, 4, 1);
        *mutation.accepted = lua_toboolean(state, -1) != 0;
    } else if (mutation.entity) {
        PushEntityCallbackArgument(state, mutation.entity);
        lua_pushinteger(state, static_cast<lua_Integer>(mutation.id) + 1);
        lua_call(state, 2, 0);
    } else {
        PushIds(state, mutation.sources);
        if (mutation.operation[0] == 'c' && mutation.operation[1] == 'o') {
            PushIds(state, mutation.targets);
            lua_call(state, 2, 0);
        } else lua_call(state, 1, 0);
    }
    return 0;
}
bool Mutate(const Mutation& mutation) noexcept {
    auto* state = g_State;
    if (!state || !LuaRuntime::IsOnGameThread()) return false;
    const auto top = lua_gettop(state);
    if (!lua_checkstack(state, 8)) {LuaRuntime::ReportCallbackError(nullptr); return false;}
    lua_pushcfunction(state, MutateProtected);
    lua_pushlightuserdata(state, const_cast<Mutation*>(&mutation));
    const bool ok = lua_pcall(state, 1, 0, 0) == LUA_OK;
    if (!ok) LuaRuntime::ReportCallbackError(state);
    lua_settop(state, top);
    return ok;
}
}
void SetRepentogonEntityStateDataPort(const RepentogonEntityStateDataPort* port) noexcept {g_Port = port;}
RepentogonEntityStateLookup RepentogonEntityStateOriginal(
    std::uintptr_t saved, save_state_ids::Words* words) noexcept {
    return g_Port && g_Port->original ? g_Port->original(saved, words)
                                      : RepentogonEntityStateLookup::Untracked;
}
bool RepentogonUpdateEntityStateOriginal(std::uintptr_t saved,
                                         const save_state_ids::Words& words) noexcept {
    return g_Port && g_Port->updateOriginal && g_Port->updateOriginal(saved, words);
}
void PrepareRepentogonEntityStateData(lua_State* state) {
    if (g_State == state) return;
    lua_pushcfunction(state, OwnerKey);
    lua_pushcfunction(state, EntityKey);
    lua_pushcfunction(state, StateKey);
    PushEntitySaveStateDataModule(state);
    lua_setfield(state, LUA_REGISTRYINDEX, kRegistry);
    g_State = state;
}
void RegisterRepentogonEntityStateData(lua_State* state) {
    PrepareRepentogonEntityStateData(state);
    lua_newtable(state);
    static_cast<void>(AttachOwnerMethods(state, "EntitySaveStateManager", nullptr, 0));
    lua_setglobal(state, "EntitySaveStateManager");
}
void ResetRepentogonEntityStateData() noexcept {g_State = nullptr;}
bool RepentogonEntityStateDataReady() noexcept {
    // Suspending callbacks does not destroy the VM or its saved-state tables.
    // Native copy/clear and disk IO must retain bookkeeping until actual close.
    return g_State && LuaRuntime::IsOnGameThread();
}
bool RepentogonStoreEntityStateData(std::uintptr_t entity, std::uint32_t id) noexcept {
    if (!g_State || !LuaRuntime::IsOnGameThread()) return false;
    repentogon::Event event{};
    event.id = 1314; event.kind = repentogon::EventKind::Entity; event.object = entity;
    if (repentogon::Dispatch(event).failed) return false;
    return Mutate({"store", entity, id});
}
bool RepentogonRestoreEntityStateData(std::uintptr_t entity, std::uint32_t id) noexcept {
    if (!Mutate({"restore", entity, id})) return false;
    repentogon::Event event{};
    event.id = 1315; event.kind = repentogon::EventKind::Entity; event.object = entity;
    return !repentogon::Dispatch(event).failed;
}
bool RepentogonClearEntityStateData(std::span<const std::uint32_t> ids) noexcept {
    return Mutate({"clear", 0, 0, ids});
}
bool RepentogonCopyEntityStateData(std::span<const std::uint32_t> sources,
                                   std::span<const std::uint32_t> targets) noexcept {
    if (sources.size() != targets.size()) return false;
    return Mutate({"copy", 0, 0, sources, targets});
}
bool RepentogonExportEntityStateData(std::span<const std::uint32_t> ids,
                                     std::uint32_t checksum, std::string* output) noexcept {
    if (!output) return false;
    std::string pending;
    Mutation mutation{"exportText", 0, 0, ids};
    mutation.output = &pending; mutation.checksum = checksum;
    if (!Mutate(mutation)) return false;
    output->swap(pending);
    return true;
}
bool RepentogonImportEntityStateData(std::span<const std::uint32_t> sources,
                                     std::span<const std::uint32_t> targets,
                                     std::string_view text, std::uint32_t checksum) noexcept {
    if (sources.size() != targets.size()) return false;
    bool accepted{};
    Mutation mutation{"importText", 0, 0, sources, targets};
    mutation.input = text; mutation.checksum = checksum; mutation.accepted = &accepted;
    return Mutate(mutation) && accepted;
}
int RepentogonEntityStateGetEntityData(lua_State* state) {return Call(state, "getEntity", 2);}
int RepentogonEntityStateTryGetEntityData(lua_State* state) {return Call(state, "tryEntity", 1);}
int RepentogonEntityStateGetSavedData(lua_State* state) {return Call(state, "getState", 2);}
int RepentogonEntityStateTryGetSavedData(lua_State* state) {return Call(state, "tryState", 1);}
}
