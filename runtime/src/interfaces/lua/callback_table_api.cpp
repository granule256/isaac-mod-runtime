#include "interfaces/lua/repentogon_entity_api.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/callback_table_api.hpp"
#include "application/callback/callback_registry.hpp"
#include "application/callback/extended_callback_runtime.hpp"
#include "interfaces/lua/mod_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "lua_runtime_state.hpp"
#include "program/callback_bootstrap.hpp"
#include <array>
#include <cstring>
#include <limits>
extern "C" {
#include <lauxlib.h>
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"
#include "ltm.h"
#include "lvm.h"
}
namespace isaac::runtime {
std::uint32_t g_CallbackDiagnosticViewIncomplete{0};
std::uint32_t g_CallbackDiagnosticViewOverflow{0};
namespace {
constexpr char kStateKey[]="IsaacRuntime.CallbackTableState";
struct TableState {int runRef;int tableRef;int ownerRunRef;int unloadRef;
    int functionSlots[CallbackRegistry::kCapacity];int modSlots[CallbackRegistry::kCapacity];};
std::array<std::uint32_t,3> g_BuiltinCallbackStates{};
TableState* State(lua_State* state) {
    lua_getfield(state,LUA_REGISTRYINDEX,kStateKey);
    auto* result=static_cast<TableState*>(lua_touserdata(state,-1));lua_pop(state,1);return result;
}
void RawField(lua_State* state,int index,const char* name) {
    index=lua_absindex(state,index);lua_pushstring(state,name);lua_rawget(state,index);
}
std::uint32_t Owner(lua_State* state,int index) {
    return ModObjectOwner(state,index);
}
int RefreshDiagnostics(lua_State* state) {
    g_CallbackDiagnosticViewIncomplete=1;
    const auto* stored=State(state);if(!stored)return 0;
    if (lua_type(state, 1) == LUA_TNUMBER && lua_toboolean(state, 2)) {
        int integral = 0;
        const auto id = lua_tointegerx(state, 1, &integral);
        if (integral && id >= 0 && static_cast<std::uint64_t>(id) <= UINT32_MAX &&
            (id <= kCallbackMaximumId || FindExtendedCallback(static_cast<CallbackId>(id)))) {
            RecordCallbackTableRegistration(static_cast<std::uint32_t>(id));
        }
    }
    auto& registry=LuaRuntime::ManagedCallbackRegistry();
    // 初始化已预留所有诊断引用槽；刷新只替换值，不新分配luaL_ref。
    for(std::size_t i=0;i<CallbackRegistry::kCapacity;++i) {
        lua_pushboolean(state,0);lua_rawseti(state,LUA_REGISTRYINDEX,stored->functionSlots[i]);
        lua_pushboolean(state,0);lua_rawseti(state,LUA_REGISTRYINDEX,stored->modSlots[i]);
    }
    registry.Reset();g_CallbackDiagnosticViewOverflow=0;
    lua_rawgeti(state,LUA_REGISTRYINDEX,stored->tableRef);const int all=lua_gettop(state);
    const std::size_t builtinCount=static_cast<std::size_t>(kCallbackMaximumId)+1;
    for(std::size_t index=0;index<builtinCount+ExtendedCallbackCount();++index) {
        const auto id=index<builtinCount?static_cast<CallbackId>(index):ExtendedCallbackAt(index-builtinCount);
        lua_rawgeti(state,all,id);const int list=lua_gettop(state);
        if(!lua_istable(state,list)){lua_pop(state,1);continue;}
        for(lua_Integer i=1;;++i) {
            lua_rawgeti(state,list,i);if(lua_isnil(state,-1)){lua_pop(state,1);break;}
            const int entry=lua_gettop(state);
            if(!lua_istable(state,entry)){lua_pop(state,1);continue;}
            if(registry.Count()>=CallbackRegistry::kCapacity){++g_CallbackDiagnosticViewOverflow;lua_pop(state,1);continue;}
            RawField(state,entry,"Mod");const auto owner=Owner(state,-1);
            if(!owner){lua_pop(state,2);continue;}
            const auto slot=registry.Count();
            const int modRef=stored->modSlots[slot];lua_rawseti(state,LUA_REGISTRYINDEX,modRef);
            RawField(state,entry,"Function");
            if(!lua_isfunction(state,-1)){lua_pop(state,1);lua_pushboolean(state,0);lua_rawseti(state,LUA_REGISTRYINDEX,modRef);lua_pop(state,1);continue;}
            const int functionRef=stored->functionSlots[slot];lua_rawseti(state,LUA_REGISTRYINDEX,functionRef);
            RawField(state,entry,"Priority");
            const CallbackPriorityValue priority=lua_isinteger(state,-1)
                ? CallbackPriorityValue{static_cast<std::int64_t>(lua_tointeger(state,-1))}
                : CallbackPriorityValue{static_cast<double>(lua_tonumber(state,-1))};lua_pop(state,1);
            RawField(state,entry,"Param");
            const auto filter=lua_isinteger(state,-1)?static_cast<std::int64_t>(lua_tointeger(state,-1)):CallbackRegistry::kNoCallbackFilter;lua_pop(state,1);
            CallbackDescriptor d{};d.id=id;d.owner=LuaRuntime::UnpackModOwner(owner);
            d.affinity=ThreadAffinity::Any;d.luaReference=functionRef;d.modReference=modRef;
            if(!registry.Register(d,filter,priority).ok()) {
                lua_pushboolean(state,0);lua_rawseti(state,LUA_REGISTRYINDEX,functionRef);
                lua_pushboolean(state,0);lua_rawseti(state,LUA_REGISTRYINDEX,modRef);
                ++g_CallbackDiagnosticViewOverflow;
            }
            lua_pop(state,1);
        }
        lua_pop(state,1);
    }
    // 共享表可随时直接改；快照和整数Param视图永不冒称执行权威或完整统计。
    g_CallbackDiagnosticViewIncomplete=1;
    return 0;
}
int MatchOwner(lua_State* state) {
    lua_pushboolean(state,Owner(state,1)==static_cast<std::uint32_t>(luaL_checkinteger(state,2)));return 1;
}
int ExtendedPolicy(lua_State* state) {
    const auto id=static_cast<CallbackId>(lua_tointeger(state,1));
    lua_pushboolean(state,g_ExtendedCallbackDelivery&&repentogon::FindCallbackState(id));return 1;
}
// Native dispatch already has a non-yieldable protected C boundary. Keep the
// live array/Param reads and Lua equality here; manual runners stay in Lua so
// their indexing and equality metamethods retain their existing yield behavior.
int NextMatchingCallbackGeneric(lua_State* state) {
    lua_Integer index = luaL_checkinteger(state, 2);
    lua_pushinteger(state, -1); // constant comparison operand at stack index 4
    const bool wildcard = !lua_toboolean(state, 3) || lua_compare(state, 3, 4, LUA_OPEQ);
    for (;;) {
        index = static_cast<lua_Integer>(static_cast<lua_Unsigned>(index) + 1);
        lua_geti(state, 1, index);
        if (lua_isnil(state, -1)) return 0;
        // Read even when param is a wildcard: entry indexing can have effects
        // or fail, and PC performs it before evaluating the matcher.
        lua_getfield(state, -1, "Param");
        const bool matched = wildcard || !lua_toboolean(state, 6) ||
            lua_compare(state, 6, 4, LUA_OPEQ) ||
            lua_compare(state, 3, 6, LUA_OPEQ);
        if (matched) {
            lua_pop(state, 1);
            lua_pushinteger(state, index);
            lua_pushvalue(state, 5);
            return 2;
        }
        lua_pop(state, 2);
    }
}
struct EffectMatchCache {
    // Long removal lists are sparse. Store only matches, not every inspected row.
    static constexpr std::size_t kMaxMatches = 256;
    static constexpr std::size_t kMaxScanned = 512;
    const Table* table{};
    unsigned long long epoch{};
    lua_Integer filter{};
    std::array<std::uint16_t, kMaxMatches> matches{};
    std::size_t count{};
    lua_Integer firstHole{};
};
constexpr std::size_t kEffectCacheWays = 16;
using EffectMatchCaches = std::array<EffectMatchCache, 3 * kEffectCacheWays>;
EffectMatchCaches g_EffectMatches;
using InputActionMatchCache = EffectMatchCache;
using InputActionMatchCaches = std::array<InputActionMatchCache, 3>;
InputActionMatchCaches g_InputMatches;
constexpr std::size_t kCombatCacheWays = 4;
std::array<EffectMatchCache, 9 * kCombatCacheWays> g_CombatMatches;
const global_State* g_EffectMatchVm{};
static_assert((1u << TM_EQ) < LUA_TABLE_WATCHED);

void WatchCallbackTable(lua_State* state, Table* table) {
    if ((table->flags & LUA_TABLE_WATCHED) == 0) {
        table->flags |= LUA_TABLE_WATCHED;
        // A newly marked table may reuse a collected table's address.
        auto& epoch = G(state)->isaacTableEpoch;
        if (epoch != std::numeric_limits<unsigned long long>::max()) ++epoch;
    }
}

bool BuildMatchCache(lua_State* state, Table* list, lua_Integer filter,
                     TString* parameterKey, EffectMatchCache& cache) {
    auto* meta = list->metatable;
    if (meta && (meta->metatable ||
                 !ttisnil(luaH_getstr(meta, G(state)->tmname[TM_INDEX])) ||
                 !ttisnil(luaH_getstr(meta, G(state)->tmname[TM_MODE])))) return false;

    cache.table = nullptr;
    cache.count = 0;
    for (std::size_t i = 1; i <= EffectMatchCache::kMaxScanned + 1; ++i) {
        const auto* entry = luaH_getint(list, static_cast<lua_Integer>(i));
        if (ttisnil(entry)) {
            WatchCallbackTable(state, list);
            if (meta) WatchCallbackTable(state, meta);
            cache.table = list;
            cache.filter = filter;
            cache.epoch = G(state)->isaacTableEpoch;
            cache.firstHole = static_cast<lua_Integer>(i);
            return cache.epoch != std::numeric_limits<unsigned long long>::max();
        }
        if (i > EffectMatchCache::kMaxScanned || !ttistable(entry) ||
            hvalue(entry)->metatable) return false;
        auto* entryTable = hvalue(entry);
        const auto* parameter = luaH_getstr(entryTable, parameterKey);
        lua_Integer integer{};
        const bool hasInteger = ttisinteger(parameter)
            ? (integer = ivalue(parameter), true)
            : ttisfloat(parameter) && luaV_tointeger(parameter, &integer, 0);
        if (l_isfalse(parameter) || (hasInteger && (integer == -1 || integer == filter))) {
            if (cache.count == cache.matches.size()) return false;
            cache.matches[cache.count++] = static_cast<std::uint16_t>(i);
        }
        WatchCallbackTable(state, entryTable);
    }
    return false;
}

int NextMatchingCallback(lua_State* state) {
    if (lua_gettop(state) == 4) {
        const auto event = lua_tointeger(state, 4);
        lua_pop(state, 1);
        if (g_EffectMatchVm == G(state) && event >= 54 && event <= 56 && lua_isinteger(state, 3) &&
            lua_isinteger(state, 2) && lua_istable(state, 1)) {
            auto* list = hvalue(state->ci->func + 1);
            const auto filter = lua_tointeger(state, 3);
            const auto previous = lua_tointeger(state, 2);
            const auto epoch = G(state)->isaacTableEpoch;
            lua_pushvalue(state, lua_upvalueindex(1));
            if (filter != -1 && previous >= 0 && ttisshrstring(state->top - 1) &&
                std::strcmp(getstr(tsvalue(state->top - 1)), "Param") == 0 &&
                epoch != std::numeric_limits<unsigned long long>::max()) {
                const auto index = (event - 54) * kEffectCacheWays +
                    (static_cast<lua_Unsigned>(filter) & (kEffectCacheWays - 1));
                auto& cache = g_EffectMatches[index];
                const bool current = (list->flags & LUA_TABLE_WATCHED) != 0 &&
                    cache.table == list && cache.filter == filter && cache.epoch == epoch;
                if ((current || BuildMatchCache(state, list, filter,
                                                tsvalue(state->top - 1), cache)) &&
                    // A listener can delete a passed position without ending the live scan.
                    previous < cache.firstHole) {
                    // Read the live entry only after selecting its original list position.
                    for (std::size_t i = 0; i < cache.count; ++i) {
                        if (cache.matches[i] <= previous) continue;
                        lua_pushinteger(state, cache.matches[i]);
                        lua_rawgeti(state, 1, cache.matches[i]);
                        return 2;
                    }
                    return 0;
                }
            }
            lua_pop(state, 1);
        }
    }
    // Only integer params and plain entries bypass the public indexing path.
    // The key is rooted at registration, so this push adds no new GC point.
    if (lua_gettop(state) != 3 || !lua_isinteger(state, 3) || !lua_istable(state, 1) ||
        lua_type(state, lua_upvalueindex(1)) != LUA_TSTRING ||
        std::strcmp(lua_tostring(state, lua_upvalueindex(1)), "Param") != 0)
        return NextMatchingCallbackGeneric(state);
    lua_Integer index = luaL_checkinteger(state, 2);
    lua_pushvalue(state, lua_upvalueindex(1)); // stack 4 roots the Param TString
    TValue param{}, minusOne{};
    setivalue(&param, lua_tointeger(state, 3));
    setivalue(&minusOne, -1);
    for (;;) {
        const lua_Integer previous = index;
        index = static_cast<lua_Integer>(static_cast<lua_Unsigned>(index) + 1);
        bool resolved = false, matched = false;
        {
            // Reacquire every slot after Lua could mutate/reallocate the tables.
            // No TValue pointer survives this block or crosses a Lua API call.
            const auto* entry = luaH_getint(hvalue(state->ci->func + 1), index);
            if (ttistable(entry) && hvalue(entry)->metatable == nullptr) {
                const auto* p = luaH_getstr(hvalue(entry), tsvalue(state->ci->func + 4));
                if (!ttisnil(p)) {
                    resolved = true;
                    matched = ivalue(&param) == -1 || l_isfalse(p) ||
                        luaV_rawequalobj(p, &minusOne) || luaV_rawequalobj(&param, p);
                }
            }
        }
        if (!resolved) {
            // No indexing/getter has run for this entry yet. Resume the original
            // C API path at it, including nil/proxy/error/equality behavior.
            lua_settop(state, 3);
            lua_pushinteger(state, previous);lua_replace(state, 2);
            return NextMatchingCallbackGeneric(state);
        }
        if (!matched) continue;
        // This raw non-nil entry cannot invoke __index; do not read Param twice.
        lua_geti(state, 1, index);
        lua_pushinteger(state, index);lua_pushvalue(state, 5);
        return 2;
    }
}

// Called by the protected native runner after it has verified the live
// matcher and ipairs result. Keep entry/Param access and short-circuit
// behavior identical to the Lua loop, even when a listener mutates the list.
bool InvokeNativeDefaultEntry(lua_State* state, int count, const TValue* entry) {
    // Copy the live entry directly into the call frame. No stack or table
    // slot pointer survives lua_call, which can resize either one.
    const auto* frame = state->ci->func;
    auto* dest = state->top;
    setobj2s(state, dest, &clCvalue(frame)->upvalue[0]);
    setobj2s(state, dest + 1, frame + 2);
    setobj2s(state, dest + 2, entry);
    for (int argument = 4; argument <= count; ++argument)
        setobj2s(state, dest + argument - 1, frame + argument);
    state->top += count;
    lua_call(state, count - 1, 1);
    if (!ttisnil(state->top - 1)) return true;
    --state->top;
    return false;
}

int RunNativeDefaultCallbacksFrom(lua_State* state, int count, int minusOne,
                                  int parameterKey, int entry,
                                  lua_Unsigned firstIndex, bool wildcard,
                                  bool integerFilter) {
    for (lua_Unsigned index = firstIndex;; ++index) {
        bool plainEntry = false;
        bool matches = false;
        if ((wildcard || integerFilter) && ttistable(state->ci->func + 1) &&
            ttisstring(state->ci->func + parameterKey)) {
            // No Lua calls while these pointers are live. Re-read the list
            // after each listener, since it may rearrange or replace entries.
            const auto* slot = luaH_getint(hvalue(state->ci->func + 1),
                                          static_cast<lua_Integer>(index));
            if (ttistable(slot) && hvalue(slot)->metatable == nullptr) {
                const auto* parameter = luaH_getstr(hvalue(slot),
                                                    tsvalue(state->ci->func + parameterKey));
                plainEntry = true;
                matches = wildcard || l_isfalse(parameter) ||
                    luaV_rawequalobj(parameter, state->ci->func + minusOne) ||
                    luaV_rawequalobj(parameter, state->ci->func + 3);
                if (!matches) continue;
                setobj2s(state, state->top, slot);
                ++state->top;
            }
        }
        if (!plainEntry) {
            lua_geti(state, 1, static_cast<lua_Integer>(index));
            if (lua_isnil(state, -1)) return 0;
            lua_pushvalue(state, parameterKey);
            lua_gettable(state, entry);
            matches = wildcard || !lua_toboolean(state, -1) ||
                lua_compare(state, -1, minusOne, LUA_OPEQ) ||
                lua_compare(state, 3, -1, LUA_OPEQ);
            lua_pop(state, 1);
        }
        if (matches) {
            if (InvokeNativeDefaultEntry(state, count, state->ci->func + entry)) return 1;
        }
        lua_pop(state, 1);
    }
}

EffectMatchCache* NativeMatchSlot(lua_Integer event, lua_Integer filter) {
    if (event == 13)
        return filter >= 0 && filter <= 2 ? &g_InputMatches[static_cast<std::size_t>(filter)] : nullptr;
    if (event == 55 || event == 56) {
        // Share the live effect list and invalidation epoch with NextMatchingCallback.
        const auto way = static_cast<lua_Unsigned>(filter) & (kEffectCacheWays - 1);
        return &g_EffectMatches[(event - 54) * kEffectCacheWays + way];
    }
    const auto way = static_cast<lua_Unsigned>(filter) & (kCombatCacheWays - 1);
    switch (event) {
    case 0: return &g_CombatMatches[way]; // MC_NPC_UPDATE
    case 30: return &g_CombatMatches[kCombatCacheWays + way]; // MC_PRE_NPC_COLLISION
    case 44: return &g_CombatMatches[2 * kCombatCacheWays + way]; // MC_POST_PROJECTILE_UPDATE
    case 6: return &g_CombatMatches[3 * kCombatCacheWays + way]; // MC_FAMILIAR_UPDATE
    case 31: return &g_CombatMatches[4 * kCombatCacheWays + way]; // MC_POST_PLAYER_UPDATE
    case 32: return &g_CombatMatches[5 * kCombatCacheWays + way]; // MC_POST_PLAYER_RENDER
    case 40: return &g_CombatMatches[6 * kCombatCacheWays + way]; // MC_POST_TEAR_UPDATE
    case 41: return &g_CombatMatches[7 * kCombatCacheWays + way]; // MC_POST_TEAR_RENDER
    case 67: return &g_CombatMatches[8 * kCombatCacheWays + way]; // MC_POST_ENTITY_REMOVE
    default: return nullptr;
    }
}

EffectMatchCache* NativeMatchCacheFor(lua_State* state, lua_Integer event,
                                     lua_Integer filter, int parameterKey) {
    if (g_EffectMatchVm != G(state) || filter == -1 ||
        !ttistable(state->ci->func + 1) ||
        !ttisstring(state->ci->func + parameterKey))
        return nullptr;
    auto* slot = NativeMatchSlot(event, filter);
    if (!slot) return nullptr;
    auto* list = hvalue(state->ci->func + 1);
    auto& cache = *slot;
    const auto epoch = G(state)->isaacTableEpoch;
    const bool current = (list->flags & LUA_TABLE_WATCHED) != 0 &&
        cache.table == list && cache.filter == filter && cache.epoch == epoch;
    if (!current && !BuildMatchCache(state, list, filter,
                                     tsvalue(state->ci->func + parameterKey), cache))
        return nullptr;
    return &cache;
}

int RunNativeDefaultCallbacks(lua_State* state) {
    const int count = lua_gettop(state);
    if (count > LUA_MINSTACK - 3 && !lua_checkstack(state, count + 3))
        return luaL_error(state, "not enough memory preparing callback arguments");
    lua_pushinteger(state, -1);
    const int minusOne = count + 1;
    lua_pushvalue(state, lua_upvalueindex(2));
    const int parameterKey = count + 2;
    const bool integerFilter = lua_isinteger(state, 3);
    const auto filter = integerFilter ? lua_tointeger(state, 3) : 0;
    const bool wildcard = integerFilter ? filter == -1 :
        !lua_toboolean(state, 3) || lua_compare(state, 3, minusOne, LUA_OPEQ);
    const int entry = count + 3;

    if (lua_isinteger(state, 2) && integerFilter) {
        if (auto* cache = NativeMatchCacheFor(state, lua_tointeger(state, 2), filter, parameterKey)) {
            const auto epoch = cache->epoch;
            auto* list = hvalue(state->ci->func + 1);
            for (std::size_t position = 0; position < cache->count; ++position) {
                const auto index = cache->matches[position];
                const auto* slot = luaH_getint(list, static_cast<lua_Integer>(index));
                if (ttisnil(slot)) return 0;
                if (InvokeNativeDefaultEntry(state, count, slot)) return 1;
                // A nested dispatch can replace this cache slot even when the
                // callback table has not changed.
                if (G(state)->isaacTableEpoch != epoch || cache->table != list ||
                    cache->filter != filter || (list->flags & LUA_TABLE_WATCHED) == 0) {
                    return RunNativeDefaultCallbacksFrom(
                        state, count, minusOne, parameterKey, entry,
                        static_cast<lua_Unsigned>(index) + 1,
                        wildcard, integerFilter);
                }
            }
            return 0;
        }
    }

    return RunNativeDefaultCallbacksFrom(
        state, count, minusOne, parameterKey, entry, 1, wildcard, integerFilter);
}
}
bool BuiltinCallbackEnabled(std::uint32_t id) noexcept {
    return id<=kCallbackMaximumId
        ? (g_BuiltinCallbackStates[id>>5]&(std::uint32_t{1}<<(id&31)))!=0
        : ExtendedCallbackEnabled(id);
}
void ResetCallbackRuntimeState() noexcept {
    g_BuiltinCallbackStates={};
    ResetExtendedCallbackState();
    g_CallbackDiagnosticViewIncomplete=0;
    g_CallbackDiagnosticViewOverflow=0;
}
int GetBuiltInCallbackState(lua_State* state) {
    const auto id=static_cast<std::uint32_t>(luaL_checkinteger(state,1));
    lua_pushboolean(state,BuiltinCallbackEnabled(id));return 1;
}
int SetBuiltInCallbackState(lua_State* state) {
    const bool enabled=lua_toboolean(state,2)!=0;
    const auto id=static_cast<std::uint32_t>(luaL_checkinteger(state,1));
    if(id<=kCallbackMaximumId) {
        const auto bit=std::uint32_t{1}<<(id&31);
        if(enabled)g_BuiltinCallbackStates[id>>5]|=bit;else g_BuiltinCallbackStates[id>>5]&=~bit;
    } else if(auto* callback=FindExtendedCallback(id)) {
        if(callback->enabled!=enabled) {
            if(enabled)++g_ExtendedCallbackEnabledCount;else --g_ExtendedCallbackEnabledCount;
            callback->enabled=enabled;
        }
    }
    return 0;
}
static int NormalizeItemConfigCallbackFilter(lua_State* state) {
    if (lua_isinteger(state, 1) && lua_type(state, 2) == LUA_TUSERDATA &&
        repentogon::UsesItemConfigCallbackFilter(static_cast<std::uint32_t>(lua_tointeger(state, 1)))) {
        const auto pointer = ItemConfigPointerArgument(state, 2);
        if (pointer) {
            lua_pushinteger(state, static_cast<lua_Integer>(pointer));
            return 1;
        }
    }
    lua_pushvalue(state, 2);
    return 1;
}

void RegisterCallbackBootstrap(lua_State* state,lua_CFunction invoke,lua_CFunction nativeInvoke) {
    ResetCallbackRuntimeState();
    auto* stored=static_cast<TableState*>(lua_newuserdata(state,sizeof(TableState)));
    *stored={};stored->runRef=LUA_NOREF;stored->tableRef=LUA_NOREF;stored->ownerRunRef=LUA_NOREF;
    lua_setfield(state,LUA_REGISTRYINDEX,kStateKey);
    for(std::size_t i=0;i<CallbackRegistry::kCapacity;++i) {
        lua_pushboolean(state,0);stored->functionSlots[i]=luaL_ref(state,LUA_REGISTRYINDEX);
        lua_pushboolean(state,0);stored->modSlots[i]=luaL_ref(state,LUA_REGISTRYINDEX);
    }
    lua_getglobal(state,"Isaac");
    lua_pushcfunction(state,GetBuiltInCallbackState);lua_setfield(state,-2,"GetBuiltInCallbackState");
    lua_pushcfunction(state,SetBuiltInCallbackState);lua_setfield(state,-2,"SetBuiltInCallbackState");lua_pop(state,1);
    if(luaL_loadbuffer(state,kPcCallbackBootstrap,sizeof(kPcCallbackBootstrap)-1,"@pc/callbacks.lua")!=LUA_OK)lua_error(state);
    lua_pushcfunction(state,invoke);lua_pushcfunction(state,RefreshDiagnostics);lua_pushcfunction(state,MatchOwner);
    lua_pushcfunction(state,nativeInvoke?nativeInvoke:invoke);
    g_EffectMatchVm = G(state);
    for (auto& cache : g_EffectMatches) cache.table = nullptr;
    for (auto& cache : g_InputMatches) cache.table = nullptr;
    for (auto& cache : g_CombatMatches) cache.table = nullptr;
    lua_pushliteral(state,"Param");lua_pushcclosure(state,NextMatchingCallback,1);
    if(g_ExtendedCallbackCount)lua_pushcfunction(state,ExtendedPolicy);else lua_pushnil(state);
    lua_pushcfunction(state,nativeInvoke?nativeInvoke:invoke);
    lua_pushliteral(state,"Param");
    lua_pushcclosure(state,RunNativeDefaultCallbacks,2);
    if(g_ExtendedCallbackCount)lua_pushcfunction(state,NormalizeItemConfigCallbackFilter);else lua_pushnil(state);
    lua_pushcfunction(state,status_effect::CombineReturn);
    lua_call(state,9,5);
    lua_pushvalue(state,-1);stored->runRef=luaL_ref(state,LUA_REGISTRYINDEX);
    lua_pushvalue(state,-4);stored->tableRef=luaL_ref(state,LUA_REGISTRYINDEX);
    lua_pushvalue(state,-3);stored->unloadRef=luaL_ref(state,LUA_REGISTRYINDEX);
    lua_pushvalue(state,-2);stored->ownerRunRef=luaL_ref(state,LUA_REGISTRYINDEX);
    lua_pop(state,5);lua_pushnil(state);lua_setglobal(state,"_RunCallback");lua_pushnil(state);lua_setglobal(state,"_UnloadMod");
}
void PushCallbackRunner(lua_State* state, bool ownerOnly) {
    const auto* stored=State(state);if(stored)lua_rawgeti(state,LUA_REGISTRYINDEX,ownerOnly?stored->ownerRunRef:stored->runRef);else lua_pushnil(state);
}
void PushModUnloader(lua_State* state) {
    const auto* stored=State(state);
    if(stored)lua_rawgeti(state,LUA_REGISTRYINDEX,stored->unloadRef);else lua_pushnil(state);
}
void RefreshCallbackDiagnostics(lua_State* state) {
    static_cast<void>(RefreshDiagnostics(state));
}
int CallCallbackTableApi(lua_State* state,const char* name) {
    if(!State(state))return luaL_error(state,"PC callback table is not initialized");
    const int count=lua_gettop(state);lua_getglobal(state,"Isaac");lua_getfield(state,-1,name);lua_remove(state,-2);
    lua_insert(state,1);lua_call(state,count,LUA_MULTRET);return lua_gettop(state);
}
std::uint32_t CountLuaCallbacks(lua_State* state,std::uint32_t id) noexcept {
    if(!state||!lua_checkstack(state,3))return 0;
    const int top=lua_gettop(state);const auto* stored=State(state);
    if(!stored){lua_settop(state,top);return 0;}
    lua_rawgeti(state,LUA_REGISTRYINDEX,stored->tableRef);lua_rawgeti(state,-1,id);
    const auto count=lua_istable(state,-1)?static_cast<std::uint32_t>(lua_rawlen(state,-1)):0;
    lua_settop(state,top);return count;
}
}
