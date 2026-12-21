#include "interfaces/lua/repentogon_runtime_api.hpp"

#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/entity_ref_api.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "room_descriptor_layout.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
// HasWater reads the actual water amount; update_water_current uses this Vector2.
constexpr std::uint8_t kWaterAmountGuard[]={0x88,0x22,0x8f,0x52,0x00,0x68,0x68,0xbc,0x08,0x20,0x20,0x1e,0xe0,0xd7,0x9f,0x1a};
constexpr std::uint8_t kWaterCurrentGuard[]={0x08,0x8f,0x8f,0x52,0x14,0x00,0x08,0x8b,0xf3,0x03,0x00,0xaa,0xe0,0x03,0x14,0xaa};
constexpr api100_native::Entry kWaterLayouts[]={
    {0x487fa0,kWaterAmountGuard},{0x4714b4,kWaterCurrentGuard},
};
api100_native::Cache g_WaterLayouts[2]{};

std::uintptr_t WaterRoom(lua_State* state,unsigned layout) {
    if(!LuaRuntime::IsOnGameThread())luaL_error(state,"Room water access requires the game thread");
    luaL_checkudata(state,1,LuaRuntime::kRoomMetatable);
    const auto room=ResolveEngineReceiver(state,FieldReceipt::Room,1);
    if(!room)luaL_error(state,"Room reference is no longer available");
    static_cast<void>(api100_native::Resolve(state,kWaterLayouts[layout],g_WaterLayouts[layout]));
    return room;
}
}

int RepentogonIsaacIsInGame(lua_State* state) {
    if(!LuaRuntime::IsOnGameThread())return luaL_error(state,"Isaac.IsInGame requires the game thread");
    const auto base=LuaRuntime::EngineModuleBase();
    std::uintptr_t slot{},manager{};
    std::uint32_t scene{};
    // Manager::Render uses this same scene discriminator, including during menus.
    const bool readable=base&&
        engine_memory::ReadField(base,kGameManagerGlobalSlotOffset,&slot,engine_memory::EngineMemoryReadable)&&
        slot&&engine_memory::ReadAt(slot,&manager,engine_memory::EngineMemoryReadable)&&
        manager&&engine_memory::ReadField(manager,kManagerRenderSceneOffset,&scene,engine_memory::EngineMemoryReadable);
    lua_pushboolean(state,readable&&scene==kManagerGameplayScene);
    return 1;
}

int RepentogonRoomGetWaterAmount(lua_State* state) {
    float amount{};
    if(!engine_memory::ReadField(WaterRoom(state,0),0x7914,&amount,engine_memory::EngineMemoryReadable))
        return luaL_error(state,"Room water amount is not readable");
    lua_pushnumber(state,amount);
    return 1;
}

int RepentogonRoomSetWaterAmount(lua_State* state) {
    const auto room=WaterRoom(state,0);
    const auto amount=static_cast<float>(luaL_checknumber(state,2));
    // Pinned NS HasWater @0x487FA0 reads +0x7914, not the old +0x7894 annotation.
    if(!engine_memory::WriteField(room,0x7914,amount,engine_memory::EngineMemoryWritable))
        return luaL_error(state,"Room water amount is not writable");
    return 0;
}

int RepentogonRoomSetWaterCurrent(lua_State* state) {
    const auto room=WaterRoom(state,1);
    const auto vector=*RequireVectorArgument(state,2);
    if(!engine_memory::WriteField(room,kApi300RoomGetWaterCurrentFieldOffset,vector,
        engine_memory::EngineMemoryWritable))return luaL_error(state,"Room water current is not writable");
    return 0;
}
namespace {
std::uintptr_t QueryReceiver(lua_State* state, FieldReceipt receipt,
                             const char* metatable) {
    if (!LuaRuntime::IsOnGameThread())
        luaL_error(state, "REPENTOGON native access requires the game thread");
    if (metatable) luaL_checkudata(state, 1, metatable);
    const auto receiver = ResolveEngineReceiver(state, receipt, 1);
    if (!receiver) luaL_error(state, "REPENTOGON native receiver is unavailable");
    return receiver;
}

template<class Result>
int QueryWithoutArguments(lua_State* state, FieldReceipt receipt,
                          const char* metatable, const api100_native::Entry& entry,
                          api100_native::Cache& cache) {
    const auto receiver = QueryReceiver(state, receipt, metatable);
    const auto native = engine_call::AsFunction<Result (*)(void*)>(
        api100_native::Resolve(state, entry, cache));
    if constexpr (std::is_same_v<Result, bool>)
        lua_pushboolean(state, native(engine_memory::AsObject(receiver)));
    else
        lua_pushinteger(state, native(engine_memory::AsObject(receiver)));
    return 1;
}
}

int RepentogonRoomGetItemPool(lua_State* state) {
    const auto room=QueryReceiver(state,FieldReceipt::Room,LuaRuntime::kRoomMetatable);
    std::uint32_t seed{};
    if(lua_isnoneornil(state,2)){
        static constexpr std::uint8_t randomGuard[]={0xfd,0x7b,0xbf,0xa9,0xfd,0x03,0x00,0x91,0x66,0xee,0x18,0x94,0xfd,0x7b,0xc1,0xa8};
        static api100_native::Cache randomCache{};
        seed=engine_call::AsFunction<std::uint32_t(*)()>(
            api100_native::Resolve(state,{kRandomU32Offset,randomGuard},randomCache))();
    }else seed=static_cast<std::uint32_t>(luaL_checkinteger(state,2));
    // No custom Room:SetItemPool override exists on this runtime.
    if(lua_toboolean(state,3)){lua_pushinteger(state,-1);return 1;}
    const auto game=QueryReceiver(state,FieldReceipt::Level,nullptr);
    const auto pool=QueryReceiver(state,FieldReceipt::ItemPool,nullptr);
    auto read=[&]<class T>(std::uintptr_t base,std::uintptr_t offset){
        T value{};
        if(!base||!engine_memory::ReadField(base,offset,&value,engine_memory::EngineMemoryReadable))
            luaL_error(state,"Room item pool state is unavailable");
        return value;
    };
    auto integer=[&](std::uintptr_t base,std::uintptr_t offset){return read.operator()<int>(base,offset);};
    const auto descriptor=read.operator()<std::uintptr_t>(room,kRoomDescriptorPointerOffset);
    const auto data=read.operator()<std::uintptr_t>(descriptor,0x10);
    // Follow Room::GetSeededCollectible up to (but not including) the draw.
    // A pool query must not take an item off the pedestal's pool.
    int type=integer(room,0x10);
    if(integer(room,kRoomBossIdOffset)==23)type=14;
    else if(type==5&&(read.operator()<std::uint8_t>(game,0x215f2)&2))type=14;
    else if(type==11&&integer(data,0x10)==1)type=5;
    else if(type==4){
        static api100_native::Cache greedCache{};
        const auto greed=engine_call::AsFunction<bool(*)(const void*)>(api100_native::Resolve(
            state,{kGameIsGreedModeOffset,kGameIsGreedModeExpectedBytes.data()},greedCache));
        if(greed(engine_memory::AsObject(game))&&integer(descriptor,0)!=integer(game,0x215c4))type=5;
        else if(read.operator()<std::uint8_t>(descriptor,0x51)&8)type=14;
    }
    static constexpr std::uint8_t guard[]={0xff,0x03,0x01,0xd1,0xfd,0x7b,0x01,0xa9,0xfd,0x43,0x00,0x91,0xf5,0x13,0x00,0xf9};
    static api100_native::Cache cache{};
    const auto choose=engine_call::AsFunction<int(*)(const void*,int,unsigned)>(
        api100_native::Resolve(state,{kItemPoolGetPoolForRoomOffset,guard},cache));
    int result=choose(engine_memory::AsObject(pool),type,seed?seed:1);
    if(integer(data,8)==1&&integer(data,0)==35&&integer(data,0x10)==2)result=15;
    lua_pushinteger(state,result==-1?0:result);
    return 1;
}

int RepentogonGameAchievementUnlocksDisallowed(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf3, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0x08, 0xa8, 0x8b, 0x52};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::Level,
        LuaRuntime::kGameMetatable, {0x34eaa8, guard}, cache);
}

int RepentogonGameIsHardMode(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x08, 0x05, 0x80, 0x52, 0xe8, 0x05, 0xa0, 0x72, 0x08, 0x68, 0x68, 0xb8, 0x08, 0x79, 0x1e, 0x12};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::Level,
        LuaRuntime::kGameMetatable, {0x3501e4, guard}, cache);
}

int RepentogonLevelHasAbandonedMineshaft(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0xb4, 0x36, 0x00, 0xf0};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::Level,
        LuaRuntime::kLevelMetatable, {0x3d5d90, guard}, cache);
}

int RepentogonLevelHasMirrorDimension(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0xb4, 0x36, 0x00, 0xf0};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::Level,
        LuaRuntime::kLevelMetatable, {0x3d5808, guard}, cache);
}

int RepentogonLevelHasPhotoDoor(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0xb4, 0x36, 0x00, 0xf0};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::Level,
        LuaRuntime::kLevelMetatable, {0x3d5e44, guard}, cache);
}

int RepentogonEntityCanDevolve(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x08, 0x80, 0x41, 0xf9, 0xa8, 0x00, 0x00, 0xb4, 0x09, 0xa1, 0x4d, 0xa9, 0x3f, 0x01, 0x08, 0xeb};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::Entity,
        nullptr, {0x59144, guard}, cache);
}

int RepentogonEntityFamiliarCanCharm(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xe8, 0x03, 0x00, 0xaa, 0xe0, 0x03, 0x1f, 0x2a, 0x09, 0x3d, 0x40, 0xb9, 0x2a, 0x31, 0x00, 0x51};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::EntityFamiliar,
        LuaRuntime::kEntityFamiliarMetatable, {0xaac0c, guard}, cache);
}

int RepentogonEntityFamiliarCanBlockProjectiles(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0x08, 0x3c, 0x40, 0xb9};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<bool>(state, FieldReceipt::EntityFamiliar,
        LuaRuntime::kEntityFamiliarMetatable, {0xaa954, guard}, cache);
}

int RepentogonEntityPlayerIsFootstepFrame(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto player = QueryReceiver(state, FieldReceipt::EntityPlayer, LuaRuntime::kEntityPlayerMetatable);
    const auto foot = luaL_optinteger(state, 2, -1);
    if (foot < -1 || foot > 1) return luaL_argerror(state, 2, "foot must be in range -1..1");
    const auto native = engine_call::AsFunction<bool (*)(void*, std::int32_t)>(
        api100_native::Resolve(state, {0x2f9a44, guard}, cache));
    lua_pushboolean(state, native(engine_memory::AsObject(player), static_cast<std::int32_t>(foot)));
    return 1;
}

int RepentogonEntityPlayerGetWeaponModifiers(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    return QueryWithoutArguments<std::uint32_t>(state, FieldReceipt::EntityPlayer,
        LuaRuntime::kEntityPlayerMetatable, {0x2b135c, guard}, cache);
}

namespace {
std::int32_t CheckedInt(lua_State* state, int index, lua_Integer value) {
    if (value < std::numeric_limits<std::int32_t>::min() ||
        value > std::numeric_limits<std::int32_t>::max())
        luaL_argerror(state, index, "native integer out of range");
    return static_cast<std::int32_t>(value);
}
std::int32_t Int(lua_State* state, int index) {
    return CheckedInt(state, index, luaL_checkinteger(state, index));
}
std::int32_t Int(lua_State* state, int index, std::int32_t fallback) {
    return CheckedInt(state, index, luaL_optinteger(state, index, fallback));
}
bool RequiredBool(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TBOOLEAN);
    return lua_toboolean(state, index) != 0;
}
std::uintptr_t RoomReceiver(lua_State* state) {
    const auto room = QueryReceiver(state, FieldReceipt::Room, LuaRuntime::kRoomMetatable);
    // Some native room methods dereference the current room descriptor.
    std::uintptr_t descriptor{};
    if (!engine_memory::ReadField(room, kRoomDescriptorPointerOffset, &descriptor,
                                 engine_memory::EngineMemoryReadable) || !descriptor ||
        !engine_memory::EngineMemoryReadable(descriptor, sizeof(std::uintptr_t)))
        luaL_error(state, "REPENTOGON current room is not initialized");
    return room;
}
std::uintptr_t EntityReceiver(lua_State* state,
                              CallbackEntityClass kind = CallbackEntityClass::None,
                              const char* metatable = nullptr) {
    const auto entity = QueryReceiver(state, FieldReceipt::Entity, metatable);
    if (kind != CallbackEntityClass::None && ClassifyCallbackEntity(entity) != kind)
        luaL_error(state, "REPENTOGON entity has the wrong native family");
    return entity;
}
const void* LiveEntityRef(lua_State* state, int index = 2) {
    const void* ref = EntityRefBufferAt(state, index);
    if (!ref) luaL_argerror(state, index, "EntityRef expected");
    std::uintptr_t entity{};
    std::memcpy(&entity, static_cast<const unsigned char*>(ref) + kApi600EntityRefEntityOffset,
                sizeof(entity));
    if (entity && !IsLiveEntityPointer(entity))
        luaL_argerror(state, index, "EntityRef source is no longer available");
    return ref;
}
std::uintptr_t RequireEntityTarget(lua_State* state, int index) {
    const auto target = ResolveEngineReceiver(state, FieldReceipt::Entity, index);
    if (!target) luaL_argerror(state, index, "live Entity expected");
    return target;
}
std::uintptr_t GridFamilyReceiver(lua_State* state, std::uintptr_t offset) {
    const auto grid = QueryReceiver(state, FieldReceipt::GridEntity, nullptr);
    const auto base = LuaRuntime::EngineModuleBase();
    std::uintptr_t vptr{};
    if (!base || base > UINTPTR_MAX - offset ||
        !engine_memory::ReadField(grid, 0, &vptr, engine_memory::EngineMemoryReadable) ||
        vptr != base + offset)
        luaL_argerror(state, 1, "wrong native grid entity family");
    return grid;
}
std::uintptr_t SpriteReceiver(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread())
        luaL_error(state, "REPENTOGON native access requires the game thread");
    auto* sprite = TryResolveSpriteArgument(state, 1);
    if (!sprite) luaL_argerror(state, 1, "live Sprite expected");
    return engine_memory::AddressOf(sprite);
}

template<class Result, class... Args>
int RuntimeCall(lua_State* state, std::uintptr_t receiver,
                const api100_native::Entry& entry, api100_native::Cache& cache,
                Args... arguments) {
    const auto call = engine_call::AsFunction<Result (*)(void*, Args...)>(
        api100_native::Resolve(state, entry, cache));
    if constexpr (std::is_void_v<Result>) {
        call(engine_memory::AsObject(receiver), arguments...);
        return 0;
    } else {
        const auto result = call(engine_memory::AsObject(receiver), arguments...);
        if constexpr (std::is_same_v<Result, bool>) lua_pushboolean(state, result);
        else if constexpr (std::is_same_v<Result, LuaRuntime::VectorHandle>)
            PushLuaVector(state, result.x, result.y);
        else lua_pushinteger(state, result);
        return 1;
    }
}
}

int RepentogonRoomCanPickupGridEntity(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x3f, 0xfc, 0x06, 0x71, 0x08, 0x03, 0x00, 0x54, 0x08, 0x4c, 0x21, 0x8b, 0x08, 0x19, 0x40, 0xf9};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    return RuntimeCall<bool>(state, receiver, {0x48b27c, guard}, cache, Int(state, 2));
}

namespace {
#if !defined(__SWITCH__)
std::uintptr_t g_PickupGridTest{};
#endif
}

int RepentogonRoomPickupGridEntity(lua_State* state) {
    // This overload owns the temporary ANM2 and grid descriptor, and returns
    // the spawned effect. The four-argument overload instead fills outputs.
    static constexpr std::uint8_t guard[] = {0xff,0xc3,0x06,0xd1,0xfd,0x7b,0x18,0xa9,
                                             0xfd,0x03,0x06,0x91,0xfc,0xcb,0x00,0xf9};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    const auto index = Int(state, 2);
    const auto entry = api100_native::Resolve(state, {0x489868,guard}, cache
#if !defined(__SWITCH__)
        ,g_PickupGridTest
#endif
    );
    const auto pickup = engine_call::AsFunction<void* (*)(void*,int)>(entry);
    const auto effect = engine_memory::AddressOf(pickup(engine_memory::AsObject(receiver),index));
    if (effect && ClassifyCallbackEntity(effect)==CallbackEntityClass::Effect)
        PushEntityCallbackArgument(state,effect);
    else
        lua_pushnil(state);
    return 1;
}

#if !defined(__SWITCH__)
void SetRepentogonRoomPickupGridEntityTestBinding(void* (*pickup)(void*,int)) noexcept {
    g_PickupGridTest=engine_call::AddressOfFunction(pickup);
}
#endif

int RepentogonRoomCanSpawnObstacleAtPosition(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x02, 0xd1, 0xe8, 0x13, 0x00, 0xfd, 0xfd, 0x7b, 0x03, 0xa9, 0xfd, 0xc3, 0x00, 0x91};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    return RuntimeCall<bool>(state, receiver, {0x48994c, guard}, cache, Int(state, 2), lua_toboolean(state, 3) != 0);
}

int RepentogonRoomGetBossVictoryJingle(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0x14, 0x32, 0x00, 0xd0};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    return RuntimeCall<std::int32_t>(state, receiver, {0x46ab2c, guard}, cache);
}

int RepentogonRoomIsPersistentRoomEntity(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x28, 0x28, 0x03, 0x51, 0x20, 0x00, 0x80, 0x52, 0x1f, 0x89, 0x00, 0x71, 0x08, 0x01, 0x00, 0x54};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    return RuntimeCall<bool>(state, receiver, {0x453874, guard}, cache, Int(state, 2), Int(state, 3, 0), std::uint32_t{0});
}

int RepentogonRoomSetPauseTimer(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf6, 0x57, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x450e84, guard}, cache, Int(state, 2));
}

int RepentogonRoomGetGridIndexByTile(lua_State* state) {
    const auto room = QueryReceiver(state, FieldReceipt::Room, LuaRuntime::kRoomMetatable);
    int first = 2;
    if (lua_istable(state, 2)) {
        if (lua_rawlen(state, 2) != 2) return luaL_argerror(state, 2, "expected two tile coordinates");
        first = lua_gettop(state) + 1;
        lua_rawgeti(state, 2, 1);
        lua_rawgeti(state, 2, 2);
    }
    const auto x = Int(state, first);
    const auto y = Int(state, first + 1);
    std::int32_t width{};
    if (!engine_memory::ReadField(room, kRoomGridWidthOffset, &width, engine_memory::EngineMemoryReadable))
        return luaL_error(state, "Room grid width is not readable");
    lua_pushinteger(state, static_cast<lua_Integer>(y) * width + x);
    return 1;
}

int RepentogonRoomTryGetShopDiscount(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xba, 0xa9, 0xfc, 0x6f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0xfa, 0x67, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = RoomReceiver(state);
    return RuntimeCall<std::int32_t>(state, receiver, {0x486a40, guard}, cache, Int(state, 2), Int(state, 3));
}

int RepentogonEntityAddBaited(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0xc3, 0x01, 0xd1, 0xe8, 0x1b, 0x00, 0xfd, 0xf7, 0x27, 0x00, 0xf9, 0xfd, 0xfb, 0x03, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x66814, guard}, cache, LiveEntityRef(state), Int(state, 3));
}

int RepentogonEntityAddBleeding(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbc, 0xa9, 0xf7, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf6, 0x57, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x5fc70, guard}, cache, LiveEntityRef(state), Int(state, 3));
}

int RepentogonEntityAddBrimstoneMark(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x02, 0xd1, 0xe9, 0x23, 0x03, 0x6d, 0xf7, 0x2b, 0x00, 0xf9, 0xfd, 0x7b, 0x04, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x66d80, guard}, cache, LiveEntityRef(state), Int(state, 3));
}

int RepentogonEntityAddIce(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbc, 0xa9, 0xf7, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf6, 0x57, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x67014, guard}, cache, LiveEntityRef(state), Int(state, 3));
}

int RepentogonEntityAddMagnetized(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0xc3, 0x02, 0xd1, 0xe8, 0x3b, 0x00, 0xfd, 0xf7, 0x47, 0x00, 0xf9, 0xfd, 0xfb, 0x07, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x66494, guard}, cache, LiveEntityRef(state), Int(state, 3));
}

int RepentogonEntityAddWeakness(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0xc3, 0x01, 0xd1, 0xfd, 0x7b, 0x03, 0xa9, 0xfd, 0xc3, 0x00, 0x91, 0xf7, 0x23, 0x00, 0xf9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x66aec, guard}, cache, LiveEntityRef(state), Int(state, 3));
}

int RepentogonEntityGetHitListIndex(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x08, 0x38, 0x40, 0xb9, 0x09, 0x29, 0x00, 0x51, 0x3f, 0x75, 0x0f, 0x71, 0x48, 0x05, 0x00, 0x54};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<std::int32_t>(state, receiver, {0x65758, guard}, cache);
}

int RepentogonSpriteStopOverlay(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x08, 0x34, 0x40, 0xf9, 0x48, 0x00, 0x00, 0xb4, 0x1f, 0x10, 0x02, 0x39, 0xc0, 0x03, 0x5f, 0xd6};
    static api100_native::Cache cache{};
    const auto receiver = SpriteReceiver(state);
    return RuntimeCall<void>(state, receiver, {0xaba8, guard}, cache);
}

int RepentogonGridEntityIsBreakableRock(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x08, 0x08, 0x40, 0xb9, 0x29, 0x00, 0x80, 0x52, 0x1f, 0x6d, 0x00, 0x71, 0x28, 0x21, 0xc8, 0x1a};
    static api100_native::Cache cache{};
    const auto receiver = QueryReceiver(state, FieldReceipt::GridEntity, nullptr);
    return RuntimeCall<bool>(state, receiver, {0x37fc18, guard}, cache);
}

int RepentogonEntityPickupSetForceBlind(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0x0a, 0x3c, 0x40, 0xb9, 0x28, 0x00, 0x00, 0x12, 0x5f, 0x91, 0x01, 0x71, 0x09, 0x88, 0x55, 0x39};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<void>(state, receiver, {0x26c3b8, guard}, cache, RequiredBool(state, 2));
}

int RepentogonEntityPickupTryRemoveCollectible(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<bool>(state, receiver, {0x276520, guard}, cache);
}

int RepentogonEntityLaserResetSpriteScale(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x01, 0xd1, 0xfd, 0x7b, 0x03, 0xa9, 0xfd, 0xc3, 0x00, 0x91, 0xf6, 0x57, 0x04, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Laser, LuaRuntime::kEntityLaserMetatable);
    return RuntimeCall<void>(state, receiver, {0xf882c, guard}, cache);
}

int RepentogonEntityPickupGetAlternatePedestal(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x01, 0xd1, 0xfd, 0x7b, 0x02, 0xa9, 0xfd, 0x83, 0x00, 0x91, 0xf4, 0x4f, 0x03, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<std::int32_t>(state, receiver, {0x26c2e4, guard}, cache);
}

int RepentogonEntityPickupSetAlternatePedestal(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x02, 0xd1, 0xfd, 0x7b, 0x02, 0xa9, 0xfd, 0x83, 0x00, 0x91, 0xfc, 0x6f, 0x03, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<void>(state, receiver, {0x26ac2c, guard}, cache, Int(state, 2));
}

int RepentogonEntityPickupMakeShopItem(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<void>(state, receiver, {0x270fc4, guard}, cache, Int(state, 2));
}

int RepentogonEntityPickupReloadGraphics(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x01, 0xd1, 0xfd, 0x7b, 0x02, 0xa9, 0xfd, 0x83, 0x00, 0x91, 0xf6, 0x57, 0x03, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<void>(state, receiver, {0x26a97c, guard}, cache, RequiredBool(state, 2));
}

int RepentogonEntityPickupSetNewOptionsPickupIndex(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x01, 0xd1, 0xfd, 0x7b, 0x02, 0xa9, 0xfd, 0x83, 0x00, 0x91, 0xf4, 0x4f, 0x03, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<std::int32_t>(state, receiver, {0x277674, guard}, cache);
}

int RepentogonEntityPickupTriggerTheresOptionsPickup(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x02, 0xd1, 0xe9, 0x23, 0x04, 0x6d, 0xfd, 0x7b, 0x05, 0xa9, 0xfd, 0x43, 0x01, 0x91};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<void>(state, receiver, {0x270a0c, guard}, cache);
}

int RepentogonEntityPickupTryFlip(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x03, 0xd1, 0xfd, 0x7b, 0x08, 0xa9, 0xfd, 0x03, 0x02, 0x91, 0xf9, 0x4b, 0x00, 0xf9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<bool>(state, receiver, {0x26b924, guard}, cache, static_cast<void*>(nullptr), std::uint32_t{0});
}

int RepentogonEntityPickupTryInitOptionCycle(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x01, 0xd1, 0xfd, 0x7b, 0x01, 0xa9, 0xfd, 0x43, 0x00, 0x91, 0xf8, 0x5f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Pickup, LuaRuntime::kEntityPickupMetatable);
    return RuntimeCall<bool>(state, receiver, {0x26b0b4, guard}, cache, static_cast<std::uint32_t>(Int(state, 2)));
}

int RepentogonEntityAddKnockback(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x01, 0xd1, 0xfd, 0x7b, 0x01, 0xa9, 0xfd, 0x43, 0x00, 0x91, 0xf8, 0x5f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x67230, guard}, cache, LiveEntityRef(state), RequireVectorArgument(state, 3), Int(state, 4), RequiredBool(state, 5));
}

int RepentogonEntityComputeStatusEffectDuration(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0x08, 0x38, 0x40, 0xb9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<std::int32_t>(state, receiver, {0x5e274, guard}, cache, std::max(Int(state, 2), 0), LiveEntityRef(state, 3));
}

int RepentogonEntityTeleportToRandomPosition(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x02, 0xd1, 0xe8, 0x23, 0x00, 0xfd, 0xfb, 0x2f, 0x00, 0xf9, 0xfd, 0xfb, 0x04, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state);
    return RuntimeCall<void>(state, receiver, {0x650e0, guard}, cache, true);
}

int RepentogonEntityBombUpdateDirtColor(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x03, 0xd1, 0xea, 0x33, 0x00, 0xfd, 0xe9, 0x23, 0x07, 0x6d, 0xfd, 0x7b, 0x08, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Bomb, LuaRuntime::kEntityBombMetatable);
    return RuntimeCall<void>(state, receiver, {0x7b068, guard}, cache);
}

int RepentogonEntityFamiliarRemoveFromPlayer(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0xc3, 0x01, 0xd1, 0xfd, 0x7b, 0x01, 0xa9, 0xfd, 0x43, 0x00, 0x91, 0xfc, 0x6f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Familiar, LuaRuntime::kEntityFamiliarMetatable);
    return RuntimeCall<void>(state, receiver, {0xda514, guard}, cache, true);
}

int RepentogonEntityFamiliarUpdateDirtColor(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x03, 0xd1, 0xe8, 0x2b, 0x00, 0xfd, 0xfd, 0x7b, 0x06, 0xa9, 0xfd, 0x83, 0x01, 0x91};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Familiar, LuaRuntime::kEntityFamiliarMetatable);
    return RuntimeCall<void>(state, receiver, {0xdc1a0, guard}, cache, true);
}

int RepentogonEntityFamiliarTriggerRoomClear(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x02, 0xd1, 0xea, 0x13, 0x00, 0xfd, 0xe9, 0x23, 0x03, 0x6d, 0xfd, 0x7b, 0x04, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Familiar, LuaRuntime::kEntityFamiliarMetatable);
    return RuntimeCall<void>(state, receiver, {0xd640c, guard}, cache);
}

int RepentogonEntityLaserRotateToAngle(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xe8, 0x0f, 0x1e, 0xfc, 0xfd, 0xfb, 0x00, 0xa9, 0xfd, 0x23, 0x00, 0x91, 0xf3, 0x0f, 0x00, 0xf9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Laser, LuaRuntime::kEntityLaserMetatable);
    return RuntimeCall<void>(state, receiver, {0xf7570, guard}, cache, static_cast<float>(luaL_checknumber(state, 2)), static_cast<float>(luaL_optnumber(state, 3, 8.0)));
}

int RepentogonEntityNPCGetShieldStrength(lua_State* state) {
    const auto npc = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    // NPC initialization copies config+0x120 to the live shield field.
    static constexpr std::uint8_t guard[] = {0x09,0x21,0x41,0xb9,0x69,0xce,0x0c,0xb9,0x08,0x25,0x41,0xb9,0x68,0xd2,0x0c,0xb9};
    static api100_native::Cache cache{};
    static_cast<void>(api100_native::Resolve(state, {0x108a14, guard}, cache));
    float strength{};
    if (!engine_memory::ReadField(npc, 0xccc, &strength, engine_memory::EngineMemoryReadable))
        return luaL_error(state, "NPC shield strength is not readable");
    lua_pushnumber(state, strength);
    return 1;
}

static LuaRuntime::EntityLifetimeToken* NpcLifetime(lua_State* state) {
    const auto npc = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return PushEntityLifetimeToken(state, npc);
}
int RepentogonEntityNPCSetFlyingOverride(lua_State* state) {
    const bool flying = RequiredBool(state, 2);
    NpcLifetime(state)->flyingOverride = flying ? 1 : -1;
    return 0;
}
int RepentogonEntityNPCGetFlyingOverride(lua_State* state) {
    const auto flying = NpcLifetime(state)->flyingOverride;
    if (flying) lua_pushboolean(state, flying > 0);
    else lua_pushnil(state);
    return 1;
}
int RepentogonEntityNPCClearFlyingOverride(lua_State* state) {
    NpcLifetime(state)->flyingOverride = 0;
    return 0;
}
int RepentogonEntityNPCSpawnBloodSplash(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x02, 0xd1, 0xea, 0x1b, 0x00, 0xfd, 0xe9, 0x23, 0x04, 0x6d, 0xfd, 0x7b, 0x05, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return RuntimeCall<void>(state, receiver, {0x11adb8, guard}, cache);
}

int RepentogonEntityNPCTryForceTarget(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x01, 0xd1, 0xe8, 0x0b, 0x00, 0xfd, 0xf7, 0x17, 0x00, 0xf9, 0xfd, 0xfb, 0x01, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return RuntimeCall<bool>(state, receiver, {0x106fc4, guard}, cache, engine_memory::AsObject(RequireEntityTarget(state, 2)), Int(state, 3));
}

int RepentogonEntityNPCUpdateDirtColor(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x03, 0xd1, 0xe8, 0x2b, 0x00, 0xfd, 0xfd, 0x7b, 0x06, 0xa9, 0xfd, 0x83, 0x01, 0x91};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return RuntimeCall<void>(state, receiver, {0x1086e4, guard}, cache, RequiredBool(state, 2));
}

int RepentogonGridEntityDoorPlayAnimation(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x02, 0xd1, 0xfd, 0x7b, 0x02, 0xa9, 0xfd, 0x83, 0x00, 0x91, 0xfb, 0x1b, 0x00, 0xf9};
    static api100_native::Cache cache{};
    const auto receiver = GridFamilyReceiver(state, kGridEntity_DoorVtableOffset);
    return RuntimeCall<void>(state, receiver, {0x3840ac, guard}, cache);
}

int RepentogonGridEntityRockRenderTop(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x02, 0xd1, 0xfd, 0x7b, 0x06, 0xa9, 0xfd, 0x83, 0x01, 0x91, 0xf7, 0x3b, 0x00, 0xf9};
    static api100_native::Cache cache{};
    const auto receiver = GridFamilyReceiver(state, kGridEntity_RockVtableOffset);
    return RuntimeCall<void>(state, receiver, {0x392cc4, guard}, cache, RequireVectorArgument(state, 2));
}

int RepentogonGridEntityRockTrySpawnLadder(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = GridFamilyReceiver(state, kGridEntity_RockVtableOffset);
    return RuntimeCall<void>(state, receiver, {0x39274c, guard}, cache);
}

int RepentogonGridEntityRockTrySpawnWorms(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x02, 0xd1, 0xfd, 0x7b, 0x04, 0xa9, 0xfd, 0x03, 0x01, 0x91, 0xf8, 0x5f, 0x05, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = GridFamilyReceiver(state, kGridEntity_RockVtableOffset);
    return RuntimeCall<void>(state, receiver, {0x38fff4, guard}, cache);
}

int RepentogonGridEntityRockUpdateCollision(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf3, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0x08, 0x10, 0x40, 0xb9};
    static api100_native::Cache cache{};
    const auto receiver = GridFamilyReceiver(state, kGridEntity_RockVtableOffset);
    return RuntimeCall<void>(state, receiver, {0x38f378, guard}, cache);
}

int RepentogonGridEntityRockUpdateNeighbors(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0xc3, 0x01, 0xd1, 0xfd, 0x7b, 0x01, 0xa9, 0xfd, 0x43, 0x00, 0x91, 0xfc, 0x6f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = GridFamilyReceiver(state, kGridEntity_RockVtableOffset);
    return RuntimeCall<void>(state, receiver, {0x390224, guard}, cache);
}

int RepentogonGridEntityGetRenderPosition(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x00, 0xd1, 0xfd, 0x7b, 0x01, 0xa9, 0xfd, 0x43, 0x00, 0x91, 0x68, 0x39, 0x00, 0xd0};
    static api100_native::Cache cache{};
    const auto receiver = QueryReceiver(state, FieldReceipt::GridEntity, nullptr);
    return RuntimeCall<LuaRuntime::VectorHandle>(state, receiver, {0x37e528, guard}, cache);
}

int RepentogonEntityNPCTryThrow(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9, 0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return RuntimeCall<bool>(state, receiver, {0x123e1c, guard}, cache, LiveEntityRef(state), RequireVectorArgument(state, 3), static_cast<float>(luaL_checknumber(state, 4)));
}

int RepentogonEntityNPCTrySplit(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x04, 0xd1, 0xeb, 0x2b, 0x08, 0x6d, 0xe9, 0x23, 0x09, 0x6d, 0xfd, 0x7b, 0x0a, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return RuntimeCall<bool>(state, receiver, {0x1240ec, guard}, cache, static_cast<float>(luaL_checknumber(state, 2)), LiveEntityRef(state, 3), lua_isnoneornil(state, 4) || RequiredBool(state, 4));
}

int RepentogonEntityNPCUpdatePickupGhosts(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x43, 0x01, 0xd1, 0xfd, 0x7b, 0x03, 0xa9, 0xfd, 0xc3, 0x00, 0x91, 0xf4, 0x4f, 0x04, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Npc, LuaRuntime::kEntityNPCMetatable);
    return RuntimeCall<void>(state, receiver, {0x1115e4, guard}, cache);
}

int RepentogonGridEntityHurtDamage(lua_State* state) {
    static constexpr std::uint8_t guard[] = {
        0xff, 0x03, 0x04, 0xd1, 0xea, 0x43, 0x00, 0xfd,
        0xe9, 0x23, 0x09, 0x6d, 0xfd, 0x7b, 0x0a, 0xa9,
    };
    static api100_native::Cache cache{};
    const auto receiver = QueryReceiver(state, FieldReceipt::GridEntity, nullptr);
    auto entity = EntityPointerArgument(state, 2);
    if (!entity && EntityRefBufferAt(state, 2)) {
        const auto* ref = static_cast<const unsigned char*>(LiveEntityRef(state));
        std::memcpy(&entity, ref + kApi600EntityRefEntityOffset, sizeof(entity));
    }
    luaL_argcheck(state, entity != 0, 2, "live Entity expected");
    const auto playerDamage = Int(state, 3);
    const auto flags = static_cast<std::uint64_t>(luaL_checkinteger(state, 4));
    const auto enemyDamage = static_cast<float>(luaL_checknumber(state, 5));
    const auto ignoreGridCollision = RequiredBool(state, 6);
    return RuntimeCall<void>(state, receiver, {0x37e57c, guard}, cache,
        engine_memory::AsObject(entity), enemyDamage, playerDamage, flags, ignoreGridCollision);
}

int RepentogonGridEntityHurtSurroundings(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x83, 0x02, 0xd1, 0xeb, 0x2b, 0x02, 0x6d, 0xe9, 0x23, 0x03, 0x6d, 0xfd, 0x7b, 0x04, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = QueryReceiver(state, FieldReceipt::GridEntity, nullptr);
    return RuntimeCall<void>(state, receiver, {0x37f950, guard}, cache, static_cast<float>(luaL_checknumber(state, 2)),
        static_cast<float>(luaL_checknumber(state, 3)), static_cast<float>(luaL_checknumber(state, 4)),
        Int(state, 5), static_cast<std::uint64_t>(luaL_checkinteger(state, 6)), RequiredBool(state, 7));
}

int RepentogonGridEntityRockRegisterRockDestroyed(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xfd, 0x7b, 0xbe, 0xa9, 0xf4, 0x4f, 0x01, 0xa9, 0xfd, 0x03, 0x00, 0x91, 0x1f, 0x0c, 0x00, 0x71};
    static api100_native::Cache cache{};
    static_cast<void>(GridFamilyReceiver(state, kGridEntity_RockVtableOffset));
    // The Switch entry takes only the rock type; PC exposes it on a rock instance.
    const auto type = Int(state, 2);
    const auto native = engine_call::AsFunction<void (*)(std::int32_t)>(
        api100_native::Resolve(state, {0x38ff6c, guard}, cache));
    native(type);
    return 0;
}

int RepentogonEntityTearMakeMultidimensionalCopy(lua_State* state) {
    static constexpr std::uint8_t guard[] = {0xff, 0x03, 0x01, 0xd1, 0xfd, 0x7b, 0x01, 0xa9, 0xfd, 0x43, 0x00, 0x91, 0xf6, 0x57, 0x02, 0xa9};
    static api100_native::Cache cache{};
    const auto receiver = EntityReceiver(state, CallbackEntityClass::Tear, LuaRuntime::kEntityTearMetatable);
    const auto native = engine_call::AsFunction<void* (*)(void*, void*)>(
        api100_native::Resolve(state, {0x341fe0, guard}, cache));
    const auto copy = engine_memory::AddressOf(native(engine_memory::AsObject(receiver), nullptr));
    if (copy && ClassifyCallbackEntity(copy) == CallbackEntityClass::Tear)
        PushEntityCallbackArgument(state, copy, LuaRuntime::kEntityTearMetatable);
    else lua_pushnil(state);
    return 1;
}

}
