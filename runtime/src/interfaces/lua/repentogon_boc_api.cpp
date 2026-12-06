#include "interfaces/lua/repentogon_boc_api.hpp"

#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/remaining_api.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include "game_observer.hpp"

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <new>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

struct CraftingRecipePools {
    std::uintptr_t config{};
    std::unordered_map<std::uint64_t, std::int32_t> entries;
};
CraftingRecipePools* g_RecipePools{};
bool g_RecipePoolAllocationFailed{};

constexpr std::uintptr_t kBagContentOffset = 0x2690;
constexpr std::uintptr_t kBagOutputOffset = 0x2698;
constexpr std::uintptr_t kActiveDescItem = 0x00;
constexpr std::uintptr_t kActiveDescCharge = 0x04;
constexpr std::uintptr_t kActiveDescSubCharge = 0x0c;
constexpr std::uintptr_t kActiveDescBatteryCharge = 0x08;
constexpr std::uintptr_t kActiveDescTimedCooldown = 0x10;
constexpr std::uintptr_t kActiveDescPartialCharge = 0x14;
constexpr std::uintptr_t kActiveDescVarData = 0x18;
#if defined(__SWITCH__)
constexpr std::array<std::uint8_t, 16> kCalculateGuard = {
    0xff, 0x03, 0x04, 0xd1, 0xe9, 0x23, 0x09, 0x6d,
    0xfd, 0x7b, 0x0a, 0xa9, 0xfd, 0x83, 0x02, 0x91,
};
constexpr std::uintptr_t kCalculateOffset = 0x2ff7c0;
constexpr std::array<std::uint8_t, 16> kRecipeHashGuard = {
    0xff, 0x83, 0x00, 0xd1, 0xff, 0x73, 0x01, 0xf8,
    0xea, 0x03, 0x00, 0x91, 0xe8, 0x03, 0x1f, 0xaa,
};
constexpr std::array<std::uint8_t, 16> kRecipeOutputGuard = {
    0x09, 0xfc, 0x40, 0xf9, 0xc9, 0x01, 0x00, 0xb4,
    0x0a, 0xe0, 0x07, 0x91, 0xe8, 0x03, 0x0a, 0xaa,
};
constexpr std::array<std::uint8_t, 16> kGetCollectibleGuard = {
    0x21, 0x01, 0xf8, 0x36, 0x68, 0x37, 0x00, 0x90,
    0x08, 0x4d, 0x43, 0xf9, 0x08, 0x01, 0x40, 0xf9,
};
constexpr std::array<std::uint8_t, 16> kAvailableGuard = {
    0xff, 0x43, 0x01, 0xd1, 0xfd, 0x7b, 0x01, 0xa9,
    0xfd, 0x43, 0x00, 0x91, 0xf7, 0x13, 0x00, 0xf9,
};
api100_native::Cache g_RecipeHashCache{};
api100_native::Cache g_RecipeOutputCache{};
api100_native::Cache g_GetCollectibleCache{};
api100_native::Cache g_AvailableCache{};
#endif
constexpr char kActiveItemDescMetatable[] = "IsaacRuntime.ActiveItemDesc";

struct ActiveItemDescHandle {
    void* player;
    LuaRuntime::EntityLifetimeToken* lifetime;
    std::uintptr_t moduleBase;
    std::uint32_t slot;
    std::uint32_t reserved;
};

#if !defined(__SWITCH__)
RepentogonBocNativeTestBindings g_TestBindings{};
#endif

bool IsFixedRecipe(lua_State* state, const void* pickups, std::int32_t output) {
#if defined(__SWITCH__)
    const auto config = ResolveContentConfigRoot(false);
    if (!config) return luaL_error(state, "crafting recipe config is unavailable");
    using HashFn = std::uint64_t (*)(const void*, const void*);
    using RecipeFn = std::int32_t (*)(const void*, std::uint64_t);
    using ItemFn = const void* (*)(const void*, std::int32_t);
    using AvailableFn = bool (*)(const void*, std::uint32_t);
    const auto hash = engine_call::AsFunction<HashFn>(api100_native::Resolve(
        state, {0x3bd9ec, kRecipeHashGuard.data()}, g_RecipeHashCache, 0));
    const auto recipe = engine_call::AsFunction<RecipeFn>(api100_native::Resolve(
        state, {0x3bdb1c, kRecipeOutputGuard.data()}, g_RecipeOutputCache, 0));
    const auto* configObject = engine_memory::AsObject(config);
    if (output == 0 || recipe(configObject, hash(configObject, pickups)) != output)
        return false;
    const auto item = engine_call::AsFunction<ItemFn>(api100_native::Resolve(
        state, {0x3c0c50, kGetCollectibleGuard.data()}, g_GetCollectibleCache, 0));
    const auto available = engine_call::AsFunction<AvailableFn>(api100_native::Resolve(
        state, {0x3c101c, kAvailableGuard.data()}, g_AvailableCache, 0));
    const auto* selected = item(configObject, output);
    return selected && available(selected, UINT32_MAX);
#else
    static_cast<void>(state);
    return g_TestBindings.isFixedRecipe &&
           g_TestBindings.isFixedRecipe(pickups, output);
#endif
}

std::int32_t OutputPool(lua_State* state, const void* pickups,
                        std::int32_t output) {
    // REP+ fixed recipes retain their XML pool field, whose default is zero.
    // The loader records this extra field only after native insertion succeeds.
    if (IsFixedRecipe(state, pickups, output)) {
        if (g_RecipePoolAllocationFailed)
            return luaL_error(state, "crafting recipe pool metadata is unavailable");
#if defined(__SWITCH__)
        const auto config = ResolveContentConfigRoot(false);
#else
        const auto config = g_TestBindings.itemConfig;
#endif
        if (g_RecipePools && config == g_RecipePools->config) {
            std::array<std::int8_t, 8> content{};
            std::memcpy(content.data(), pickups, content.size());
            const auto found = g_RecipePools->entries.find(RepentogonCraftingRecipeKey(content));
            if (found != g_RecipePools->entries.end()) return found->second;
        }
        return 0;
    }

    std::uintptr_t pool{};
#if defined(__SWITCH__)
    void* object{};
    if (ReadCurrentGameItemPool(LuaRuntime::GameOwnerSlot(), &object) !=
        GameItemPoolObservation::Success)
        return luaL_error(state, "crafting item pool is unavailable");
    pool = engine_memory::AddressOf(object);
#else
    pool = g_TestBindings.itemPool;
#endif
    if (!pool || !engine_memory::EngineMemoryReadable(pool, 31 * 0x48))
        return luaL_error(state, "crafting item pool is unavailable");

    // REP+ GetFirstItemPoolForCollectible scans pools 0..30 in order and
    // checks membership regardless of weight. Its empty-list result is zero.
    // NS GetPool @0x3c5580 returns root + 8 + index*0x48. Its caller at
    // 0x3001f8 loads that record's vector at +8, hence root-relative +16/+24.
    constexpr std::uintptr_t poolStride = 0x48;
    constexpr std::uintptr_t itemStride = 0x18;
    for (std::int32_t index = 0; index < 31; ++index) {
        const auto header = pool + static_cast<std::uintptr_t>(index) * poolStride;
        std::uintptr_t begin{}, end{};
        if (!engine_memory::ReadField(header, 16, &begin,
                                      engine_memory::EngineMemoryReadable) ||
            !engine_memory::ReadField(header, 24, &end,
                                      engine_memory::EngineMemoryReadable) ||
            end < begin || (end - begin) % itemStride != 0 ||
            (end - begin) / itemStride > 0x100000)
            return luaL_error(state, "crafting item pool list is invalid");
        if (begin == end) continue;
        if (!begin || !engine_memory::EngineMemoryReadable(begin, end - begin))
            return luaL_error(state, "crafting item pool list is unreadable");
        for (auto address = begin; address < end; address += itemStride) {
            std::int32_t collectible{};
            std::memcpy(&collectible, engine_memory::AsObject(address),
                        sizeof(collectible));
            if (collectible == output) return index;
        }
    }
    return FindCustomItemPoolForCollectible(engine_memory::AsObject(pool), output);
}

std::uintptr_t Player(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state,
                   "REPENTOGON bag-of-crafting access requires the game thread");
    }
    const auto player = ResolveEngineReceiver(state, FieldReceipt::EntityPlayer, 1);
    const auto base = LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable{};
    std::uint32_t type{};
    if (!player || !base || base > UINTPTR_MAX - kEntityPlayerVtableOffset ||
        !engine_memory::ReadField(player, 0, &vtable,
                                  engine_memory::EngineMemoryReadable) ||
        !engine_memory::ReadField(player, kEntityTypeOffset, &type,
                                  engine_memory::EngineMemoryReadable) ||
        vtable != base + kEntityPlayerVtableOffset ||
        type != kEntityTypePlayer) {
        luaL_error(state, "EntityPlayer reference is no longer available");
    }
    return player;
}

void NoArgs(lua_State* state, const char* name) {
    if (lua_gettop(state) != 1) {
        luaL_error(state, "%s accepts no arguments", name);
    }
}

template <class T>
T Read(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
       const char* name) {
    T value{};
    if (!engine_memory::ReadField(object, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "%s is not readable", name);
    }
    return value;
}

template <class T>
void Write(lua_State* state, std::uintptr_t object, std::uintptr_t offset,
           T value, const char* name) {
    if (!engine_memory::WriteField(object, offset, value,
                                   engine_memory::EngineMemoryWritable)) {
        luaL_error(state, "%s is not writable", name);
    }
}

std::uintptr_t ActiveSlot(lua_State* state) {
    const auto slot = luaL_optinteger(state, 2, 0);
    if (slot < 0 || slot >= 4) {
        luaL_argerror(state, 2, "invalid active slot");
    }
    return static_cast<std::uintptr_t>(slot);
}

ActiveItemDescHandle* ActiveDesc(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread())
        luaL_error(state,"ActiveItemDesc access requires the game thread");
    auto* handle=static_cast<ActiveItemDescHandle*>(
        luaL_checkudata(state,1,kActiveItemDescMetatable));
    if (lua_rawlen(state,1)!=sizeof(*handle))
        luaL_error(state,"invalid ActiveItemDesc reference");
    const auto base=LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable{};
    std::uint32_t type{};
    if (!handle->player || handle->slot>=4 || handle->moduleBase!=base ||
        !EntityLifetimeAlive(handle->lifetime) ||
        !engine_memory::ReadField(engine_memory::AddressOf(handle->player),0,&vtable,
                                  engine_memory::EngineMemoryReadable) ||
        vtable!=base+kEntityPlayerVtableOffset ||
        !engine_memory::ReadField(engine_memory::AddressOf(handle->player),
                                  kEntityTypeOffset,&type,engine_memory::EngineMemoryReadable) ||
        type!=kEntityTypePlayer)
        luaL_error(state,"ActiveItemDesc owner is no longer available");
    return handle;
}

int ActiveDescIndex(lua_State* state) {
    auto* handle = ActiveDesc(state);
    const auto base = engine_memory::AddressOf(handle->player) +
                      kEntityPlayerActiveItemOffset +
                      static_cast<std::uintptr_t>(handle->slot) *
                          kEntityPlayerActiveItemStride;
    const auto* key = luaL_checkstring(state, 2);
    if (!std::strcmp(key, "VarData")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, base, kActiveDescVarData,
                                   "ActiveItemDesc VarData"));
    } else if (!std::strcmp(key, "TimedRechargeCooldown")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, base, kActiveDescTimedCooldown,
                                   "ActiveItemDesc TimedRechargeCooldown"));
    } else if (!std::strcmp(key, "PartialCharge")) {
        lua_pushnumber(state, Read<float>(
                                  state, base, kActiveDescPartialCharge,
                                  "ActiveItemDesc PartialCharge"));
    } else if (!std::strcmp(key, "BatteryCharge")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, base, kActiveDescBatteryCharge,
                                   "ActiveItemDesc BatteryCharge"));
    } else if (!std::strcmp(key, "SubCharge")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, base, kActiveDescSubCharge,
                                   "ActiveItemDesc SubCharge"));
    } else if (!std::strcmp(key, "Charge")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, base, kActiveDescCharge,
                                   "ActiveItemDesc Charge"));
    } else if (!std::strcmp(key, "Item")) {
        lua_pushinteger(state, Read<std::int32_t>(
                                   state, base, kActiveDescItem,
                                   "ActiveItemDesc Item"));
    } else {
        lua_pushnil(state);
    }
    return 1;
}

int ActiveDescNewIndex(lua_State* state) {
    auto* handle = ActiveDesc(state);
    const auto base = engine_memory::AddressOf(handle->player) +
                      kEntityPlayerActiveItemOffset +
                      static_cast<std::uintptr_t>(handle->slot) *
                          kEntityPlayerActiveItemStride;
    const auto* key = luaL_checkstring(state, 2);
    if (!std::strcmp(key, "VarData")) {
        Write<std::int32_t>(state, base, kActiveDescVarData,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "ActiveItemDesc VarData");
    } else if (!std::strcmp(key, "TimedRechargeCooldown")) {
        Write<std::int32_t>(state, base, kActiveDescTimedCooldown,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "ActiveItemDesc TimedRechargeCooldown");
    } else if (!std::strcmp(key, "PartialCharge")) {
        Write<float>(state, base, kActiveDescPartialCharge,
                     static_cast<float>(luaL_checknumber(state, 3)),
                     "ActiveItemDesc PartialCharge");
    } else if (!std::strcmp(key, "BatteryCharge")) {
        Write<std::int32_t>(state, base, kActiveDescBatteryCharge,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "ActiveItemDesc BatteryCharge");
    } else if (!std::strcmp(key, "SubCharge")) {
        Write<std::int32_t>(state, base, kActiveDescSubCharge,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "ActiveItemDesc SubCharge");
    } else if (!std::strcmp(key, "Charge")) {
        Write<std::int32_t>(state, base, kActiveDescCharge,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "ActiveItemDesc Charge");
    } else if (!std::strcmp(key, "Item")) {
        Write<std::int32_t>(state, base, kActiveDescItem,
                            static_cast<std::int32_t>(luaL_checkinteger(state, 3)),
                            "ActiveItemDesc Item");
    } else {
        luaL_error(state, "unknown ActiveItemDesc field");
    }
    return 0;
}

}  // namespace

std::uint64_t RepentogonCraftingRecipeKey(
    std::array<std::int8_t, 8> pickups) noexcept {
    std::sort(pickups.begin(), pickups.end());
    std::uint64_t key{};
    for (std::size_t index = 0; index < pickups.size(); ++index)
        key |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(pickups[index]))
               << (index * 8);
    return key;
}

bool ReadRepentogonCraftingRecipe(std::uintptr_t base, std::uintptr_t config,
    std::uint64_t key, std::int32_t* output) noexcept {
#if defined(__SWITCH__)
    if (!output || !base || !config || base > UINTPTR_MAX - 0x3bdb1c ||
        !engine_call::VerifyEntryBytes(base + 0x3bdb1c, kRecipeOutputGuard.data(),
            kRecipeOutputGuard.size(), engine_memory::EngineMemoryReadable)) return false;
    using RecipeFn = std::int32_t (*)(const void*, std::uint64_t);
    *output = engine_call::AsFunction<RecipeFn>(base + 0x3bdb1c)(
        engine_memory::AsObject(config), key);
    return true;
#else
    static_cast<void>(base); static_cast<void>(config);
    static_cast<void>(key); static_cast<void>(output);
    return false;
#endif
}

bool RecordRepentogonCraftingRecipePool(std::uintptr_t config,
    std::uint64_t key, std::int32_t pool) {
    if (!config) return false;
    if (!g_RecipePools) g_RecipePools = new (std::nothrow) CraftingRecipePools;
    if (!g_RecipePools) {
        g_RecipePoolAllocationFailed = true;
        return false;
    }
    if (config != g_RecipePools->config) {
        g_RecipePools->entries.clear();
        g_RecipePools->config = config;
    }
    g_RecipePools->entries[key] = pool;
    g_RecipePoolAllocationFailed = false;
    return true;
}

void RegisterRepentogonBocViews(lua_State* state) {
    if (!state) return;
    luaL_newmetatable(state, kActiveItemDescMetatable);
    lua_pushcfunction(state, ActiveDescIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, ActiveDescNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pushliteral(state, "ActiveItemDesc");
    lua_setfield(state, -2, "__type");
    lua_pushliteral(state, "ActiveItemDesc");
    lua_setfield(state, -2, "__class");
    lua_pop(state, 1);

    lua_getglobal(state, "EntityPlayer");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
    }
    static_cast<void>(AttachOwnerMethods(state, "EntityPlayer", nullptr, 0));
    lua_setglobal(state, "EntityPlayer");
}

int RepentogonEntityPlayerGetBagOfCraftingContent(lua_State* state) {
    const auto player = Player(state);
    NoArgs(state, "EntityPlayer:GetBagOfCraftingContent");
    lua_createtable(state, 8, 0);
    for (int index = 0; index < 8; ++index) {
        lua_pushinteger(state, Read<std::int8_t>(
                                   state, player, kBagContentOffset + index,
                                   "EntityPlayer bag content"));
        lua_rawseti(state, -2, index + 1);
    }
    return 1;
}

int RepentogonEntityPlayerGetBagOfCraftingOutput(lua_State* state) {
    const auto player = Player(state);
    NoArgs(state, "EntityPlayer:GetBagOfCraftingOutput");
    lua_pushinteger(state, Read<std::int32_t>(
                               state, player, kBagOutputOffset,
                               "EntityPlayer bag output"));
    return 1;
}

int RepentogonEntityPlayerGetActiveItemDesc(lua_State* state) {
    const auto player = Player(state);
    const auto slot = ActiveSlot(state);
    auto* lifetime=PushEntityLifetimeToken(state,player);
    const auto tokenIndex=lua_gettop(state);
    auto* handle = static_cast<ActiveItemDescHandle*>(
        lua_newuserdata(state, sizeof(ActiveItemDescHandle)));
    *handle = {engine_memory::AsObject(player),lifetime,LuaRuntime::EngineModuleBase(),
               static_cast<std::uint32_t>(slot), 0};
    lua_pushvalue(state,tokenIndex);
    lua_setuservalue(state,-2);
    luaL_getmetatable(state, kActiveItemDescMetatable);
    lua_setmetatable(state, -2);
    lua_remove(state,tokenIndex);
    return 1;
}

int RepentogonEntityPlayerCalculateBagOfCraftingOutput(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread())
        return luaL_error(state,"CalculateBagOfCraftingOutput requires the game thread");
    if (!lua_istable(state, 1)) return luaL_argerror(state, 1, "expected a table");
    if (lua_rawlen(state, 1) != 8) {
        return luaL_error(state, "CalculateBagOfCraftingOutput expects exactly 8 pickups");
    }
    std::array<std::int8_t, 8> pickups{};
    for (int index = 0; index < 8; ++index) {
        lua_rawgeti(state, 1, index + 1);
        const auto pickup = static_cast<int>(luaL_checkinteger(state, -1));
        lua_pop(state, 1);
        if (pickup < 0 || pickup > 29) {
            return luaL_error(state, "invalid BagOfCraftingPickup %d", pickup);
        }
        pickups[index] = static_cast<std::int8_t>(pickup);
    }
    std::int32_t output{};
#if defined(__SWITCH__)
    const auto base = LuaRuntime::EngineModuleBase();
    if (!base || base > UINTPTR_MAX - kCalculateOffset ||
        !engine_call::VerifyEntryBytes(base + kCalculateOffset,
            kCalculateGuard.data(), kCalculateGuard.size(),
            engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "CalculateBagOfCraftingOutput native binding is unavailable");
    }
    using Fn = std::int32_t (*)(void*, const void*, bool);
    output = engine_call::AsFunction<Fn>(base + kCalculateOffset)(
        nullptr, pickups.data(), false);
#else
    if (!g_TestBindings.calculate) {
        return luaL_error(state, "CalculateBagOfCraftingOutput host binding is unavailable");
    }
    output = g_TestBindings.calculate(nullptr, pickups.data(), false);
#endif
    lua_pushinteger(state, output);
    lua_pushinteger(state, OutputPool(state, pickups.data(), output));
    return 2;
}

#if !defined(__SWITCH__)
void SetRepentogonBocNativeTestBindings(
    RepentogonBocNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
}
#endif

}
