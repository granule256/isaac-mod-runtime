#include "interfaces/lua/repentogon_entity_api.hpp"
#include "interfaces/lua/entity_lifetime.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/pickup_flip_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/engine_color_mod.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace status_effect {
int CombineReturn(lua_State* state) {
    const auto status = luaL_checkinteger(state, 1);
    if (status < 0 || status >= 16) return luaL_error(state, "unknown status effect");
    lua_settop(state, 7);
    const auto type = lua_type(state, 2);
    if (type == LUA_TNUMBER && !lua_isinteger(state, 2))
        return luaL_error(state, "status effect duration must be an integer");
    if (type != LUA_TNUMBER && type != LUA_TBOOLEAN && type != LUA_TTABLE && type != LUA_TNIL)
        return luaL_error(state, "invalid status effect callback return type");
    if (type == LUA_TTABLE) {
        if (!HasReturnTable(static_cast<std::int32_t>(status)))
            return luaL_error(state, "table not expected for status effect");
        const unsigned fields = status == 14 ? 4 : (status == 3 || status == 9 || status == 12) ? 3 : 2;
        unsigned count = 0;
        lua_pushnil(state);
        while (lua_next(state, 2)) {
            ++count;
            const auto field = lua_isinteger(state, -2) ? lua_tointeger(state, -2) : 0;
            bool valid = true;
            if (field == 1) valid = lua_isinteger(state, -1);
            else if (field == fields) valid = lua_isboolean(state, -1);
            else if (field == 2 && status == 9) valid = TryVectorArgument(state, -1) != nullptr;
            else if (field == 3 && status == 14) valid = TryColorArgument(state, -1) != nullptr;
            else if (field > 1 && field < fields) valid = lua_type(state, -1) == LUA_TNUMBER;
            if (!valid || count > 4) return luaL_error(state, "invalid status effect callback table");
            lua_pop(state, 1);
        }
        // The upstream runner creates a new merged table; it never fills in or
        // mutates the author's returned table.
        for (unsigned field = 1; field <= 4; ++field) {
            lua_geti(state, 2, field);
            if (lua_isnil(state, -1)) lua_pop(state, 1);
            else lua_replace(state, 2 + field);
        }
        lua_createtable(state, 4, 0);
        for (unsigned field = 1; field <= 4; ++field) {
            lua_pushvalue(state, 2 + field);
            lua_rawseti(state, -2, field);
        }
        lua_replace(state, 7);
    } else if (type == LUA_TNUMBER) {
        lua_pushvalue(state, 2); lua_replace(state, 3);
        if (lua_istable(state, 7)) { lua_pushvalue(state, 2); lua_rawseti(state, 7, 1); }
        else { lua_pushvalue(state, 2); lua_replace(state, 7); }
    } else if (type == LUA_TBOOLEAN && !lua_toboolean(state, 2)) {
        lua_pushboolean(state, false); lua_replace(state, 7);
    }
    for (int index = 3; index <= 7; ++index) lua_pushvalue(state, index);
    return 5;
}
bool DecodeReturn(lua_State* state, int index, Parameters& value) noexcept {
    index = lua_absindex(state, index);
    if (lua_isboolean(state, index)) return lua_toboolean(state, index) != 0;
    const auto integer = [&](int at, std::int32_t& output) {
        if (!lua_isinteger(state, at)) return false;
        // The PC producer casts Lua's integer to a native signed 32-bit int.
        const auto bits = static_cast<std::uint32_t>(lua_tointeger(state, at));
        std::memcpy(&output, &bits, sizeof(output));
        return true;
    };
    if (lua_isinteger(state, index)) {
        static_cast<void>(integer(index, value.duration));
        return true;
    }
    if (!lua_istable(state, index) || !HasReturnTable(value.status)) return true;
    const unsigned fields = value.status == 14 ? 4 :
        (value.status == 3 || value.status == 9 || value.status == 12) ? 3 : 2;
    if (lua_rawlen(state, index) > 4) return true;
    auto updated = value;
    for (unsigned field = 1; field <= fields; ++field) {
        lua_rawgeti(state, index, field);
        bool valid = true;
        if (!lua_isnil(state, -1)) {
            if (field == 1) valid = integer(-1, updated.duration);
            else if (field == fields) {
                valid = lua_isboolean(state, -1);
                if (valid) updated.flag = lua_toboolean(state, -1) != 0;
            } else if (field == 2 && value.status == 9) {
                const auto* vector = TryVectorArgument(state, -1);
                valid = vector != nullptr;
                if (valid) updated.direction = {vector->x, vector->y};
            } else if (field == 3 && value.status == 14) {
                const auto* color = TryColorArgument(state, -1);
                valid = color != nullptr;
                if (valid) updated.color = EngineColorModFromHandle(*color);
            } else {
                valid = lua_type(state, -1) == LUA_TNUMBER;
                if (valid) updated.amount = static_cast<float>(lua_tonumber(state, -1));
            }
        }
        lua_pop(state, 1);
        if (!valid) return true;
    }
    value = updated;
    return true;
}
} // namespace status_effect
namespace {
#if defined(__SWITCH__)
constexpr std::uint8_t kGiveMinecartGuard[]={0xff,0x03,0x01,0xd1,0xfd,0x7b,0x01,0xa9,0xfd,0x43,0x00,0x91,0xf6,0x57,0x02,0xa9};
#endif
constexpr std::uintptr_t kEntityMinecartHandleOffset=0x3c8;
// AddFreeze sets this timer to 240 for bosses; Entity::Update decrements the same s32.
constexpr std::uintptr_t kEntityBossStatusEffectCooldownOffset=0x2a0;
constexpr std::uintptr_t kEntitySlotPrizeCollectibleOffset=0x570;
// Slot::Init sets +0x400 to Idle; handle_collision increments +0x40c on payment.
constexpr std::uintptr_t kEntitySlotStateOffset=0x400;
constexpr std::uintptr_t kEntitySlotDonationValueOffset=0x40c;
constexpr std::uintptr_t kEntityPickupCycleCountOffset=0x604;
constexpr std::uintptr_t kEntityPickupCycleListOffset=0x5e4;
constexpr std::uintptr_t kEntityPickupFlipStateOffset=0x610;
constexpr std::uintptr_t kEntityPickupFlipSubtype=0x8;
// handle_collision +0x5e0 -> QueueItem arg4; DropCollectible restores it from the active slot.
constexpr std::uintptr_t kEntityPickupVarDataOffset=0x5e0;
// This countdown pauses during Appear/AppearFast. Wait and Timeout are independent.
constexpr std::uintptr_t kPickupDropDelayOffset=0x57c;
// UpdatePickupGhosts loads and updates this EntityEffect pointer.
constexpr std::uintptr_t kEntityPickupGhostOffset=0x5c8;
constexpr std::uint32_t kEntityTypeSlot=6;
constexpr std::uint32_t kEntityPickupVariantCollectible=100;

std::uintptr_t Entity(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread())luaL_error(state,"Entity native access requires the game thread");
    const auto entity=EntityPointerArgument(state,1);
    if (!entity)luaL_argerror(state,1,"live Entity expected");
    return entity;
}

std::uintptr_t TypedEntity(lua_State* state,std::uintptr_t vtableOffset,std::uint32_t type,
                           const char* name) {
    const auto entity=Entity(state);
    const auto base=LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable{};
    std::uint32_t actualType{};
    if (!base||base>UINTPTR_MAX-vtableOffset||
        !engine_memory::ReadField(entity,0,&vtable,engine_memory::EngineMemoryReadable)||
        vtable!=base+vtableOffset||
        !engine_memory::ReadField(entity,kEntityTypeOffset,&actualType,engine_memory::EngineMemoryReadable)||
        actualType!=type)luaL_error(state,"%s receiver is no longer available",name);
    return entity;
}

std::uintptr_t Pickup(lua_State* state) {
    return TypedEntity(state,kEntityPickupVtableOffset,kEntityTypePickup,"EntityPickup");
}

std::uintptr_t Slot(lua_State* state) {
    return TypedEntity(state,kEntitySlotVtableOffset,kEntityTypeSlot,"EntitySlot");
}

#if defined(__SWITCH__)
void Guard(lua_State* state,std::uintptr_t offset,const std::uint8_t* expected,const char* name) {
    const auto base=LuaRuntime::EngineModuleBase();
    if(!base||base>UINTPTR_MAX-offset-16||
       !engine_memory::EngineMemoryReadable(base+offset,16)||
       std::memcmp(engine_memory::AsObject(base+offset),expected,16)!=0)
        luaL_error(state,"%s native binding is unavailable",name);
}
#endif

template<class T>T Read(lua_State* state,std::uintptr_t object,std::uintptr_t offset,const char* name) {
    T value{};
    if(!engine_memory::ReadField(object,offset,&value,engine_memory::EngineMemoryReadable))
        luaL_error(state,"%s is not readable",name);
    return value;
}

int SetSlotInteger(lua_State* state,std::uintptr_t offset) {
    const auto slot=Slot(state);
    const auto value=luaL_checkinteger(state,2);
    if(value<std::numeric_limits<std::int32_t>::min()||value>std::numeric_limits<std::int32_t>::max())
        return luaL_argerror(state,2,"slot value is outside the signed 32-bit range");
    if(!engine_memory::WriteField(slot,offset,static_cast<std::int32_t>(value),
                                  engine_memory::EngineMemoryWritable))
        return luaL_error(state,"EntitySlot field is not writable");
    return 0;
}

void PushEntity(lua_State* state,std::uintptr_t entity) {
    if(!entity||!IsLiveEntityPointer(entity)){lua_pushnil(state);return;}
    PushEntityCallbackArgument(state,entity);
    if(lua_isnil(state,-1))luaL_error(state,"returned Entity is no longer available");
}

#if !defined(__SWITCH__)
RepentogonEntityNativeTestBindings g_Tests{};
#endif
}

int RepentogonEntitySetInvincible(lua_State* state) {
    const auto entity=Entity(state);
    if (!lua_isboolean(state,2)) return luaL_argerror(state,2,"boolean expected");
    const auto value=static_cast<std::uint8_t>(lua_toboolean(state,2)!=0);
    if (!engine_memory::WriteField(entity,kEntityIsInvincibleOffset,value,
                                   engine_memory::EngineMemoryWritable))
        return luaL_error(state,"Entity invincibility flag is not writable");
    return 0;
}

int RepentogonEntityGetBossStatusEffectCooldown(lua_State* state) {
    lua_pushinteger(state, Read<std::int32_t>(state, Entity(state),
        kEntityBossStatusEffectCooldownOffset, "Entity boss status effect cooldown"));
    return 1;
}

int RepentogonEntitySetBossStatusEffectCooldown(lua_State* state) {
    const auto entity = Entity(state);
    const auto value = static_cast<std::int32_t>(luaL_checkinteger(state, 2));
    if (!engine_memory::WriteField(entity, kEntityBossStatusEffectCooldownOffset, value,
            engine_memory::EngineMemoryWritable))
        return luaL_error(state, "Entity boss status effect cooldown is not writable");
    return 0;
}

namespace {
enum class StatusKind : std::uint8_t { Integer, Clamp, Float, Vector };
struct StatusField { std::uintptr_t offset; StatusKind kind; };
// Native AddFreeze through AddKnockback identify the countdown, damage, and
// direction slots. DamageCountdown also participates in the existing damage hook.
constexpr StatusField kStatusFields[] = {
    {0x27c, StatusKind::Clamp}, // DamageCountdown
    {0x280, StatusKind::Integer}, // FreezeCountdown
    {0x284, StatusKind::Integer}, // PoisonCountdown
    {0x288, StatusKind::Integer}, // SlowingCountdown
    {0x28c, StatusKind::Integer}, // CharmedCountdown
    {0x290, StatusKind::Integer}, // ConfusionCountdown
    {0x294, StatusKind::Integer}, // MidasFreezeCountdown
    {0x298, StatusKind::Integer}, // FearCountdown
    {0x29c, StatusKind::Integer}, // BurnCountdown
    {0x2a4, StatusKind::Integer}, // ShrinkCountdown
    {0x2a8, StatusKind::Integer}, // PoisonDamageTimer
    {0x2ac, StatusKind::Integer}, // BurnDamageTimer
    {0x2b0, StatusKind::Integer}, // BleedingCountdown
    {0x2b8, StatusKind::Integer}, // MagnetizedCountdown
    {0x2bc, StatusKind::Integer}, // BaitedCountdown
    {0x2c0, StatusKind::Integer}, // KnockbackCountdown
    {0x2c4, StatusKind::Integer}, // WeaknessCountdown
    {0x2c8, StatusKind::Integer}, // IceCountdown
    {0x2cc, StatusKind::Integer}, // BrimstoneMarkCountdown
    {0x2d0, StatusKind::Vector}, // KnockbackDirection
    {0x2ec, StatusKind::Float}, // PoisonDamage
    {0x2f0, StatusKind::Float}, // BurnDamage
 };
} // namespace

template <EntityStatusField Field>
int RepentogonEntityGetStatusField(lua_State* state) {
    constexpr auto field = kStatusFields[static_cast<std::size_t>(Field)];
    const auto entity = Entity(state);
    if constexpr (field.kind == StatusKind::Vector) {
        const auto value = Read<RepentogonEntityVector>(state, entity, field.offset, "Entity status vector");
        PushLuaVector(state, value.x, value.y);
    } else if constexpr (field.kind == StatusKind::Float) {
        lua_pushnumber(state, Read<float>(state, entity, field.offset, "Entity status value"));
    } else {
        lua_pushinteger(state, Read<std::int32_t>(state, entity, field.offset, "Entity status timer"));
    }
    return 1;
}

template <EntityStatusField Field>
int RepentogonEntitySetStatusField(lua_State* state) {
    constexpr auto field = kStatusFields[static_cast<std::size_t>(Field)];
    const auto entity = Entity(state);
    const auto write = [&](const auto& value) {
        return engine_memory::WriteField(entity, field.offset, value, engine_memory::EngineMemoryWritable);
    };
    bool written;
    if constexpr (field.kind == StatusKind::Vector) {
        const auto* value = RequireVectorArgument(state, 2);
        written = write(RepentogonEntityVector{value->x, value->y});
    } else if constexpr (field.kind == StatusKind::Float) {
        written = write(static_cast<float>(luaL_checknumber(state, 2)));
    } else {
        auto value = static_cast<std::int32_t>(luaL_checkinteger(state, 2));
        if constexpr (field.kind == StatusKind::Clamp) {
            if (value < 0) value = 0;
        }
        written = write(value);
    }
    if (!written) return luaL_error(state, "Entity status field is not writable");
    return 0;
}

int RepentogonEntityGetType(lua_State* state) {
    lua_pushinteger(state, Read<std::uint32_t>(state, Entity(state), kEntityTypeOffset, "Entity type"));
    return 1;
}

template int RepentogonEntityGetStatusField<EntityStatusField::DamageCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::DamageCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::FreezeCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::FreezeCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::PoisonCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::PoisonCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::SlowingCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::SlowingCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::CharmedCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::CharmedCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::ConfusionCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::ConfusionCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::MidasFreezeCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::MidasFreezeCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::FearCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::FearCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::BurnCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::BurnCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::ShrinkCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::ShrinkCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::PoisonDamageTimer>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::PoisonDamageTimer>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::BurnDamageTimer>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::BurnDamageTimer>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::BleedingCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::BleedingCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::MagnetizedCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::MagnetizedCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::BaitedCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::BaitedCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::KnockbackCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::KnockbackCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::WeaknessCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::WeaknessCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::IceCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::IceCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::BrimstoneMarkCountdown>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::BrimstoneMarkCountdown>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::KnockbackDirection>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::KnockbackDirection>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::PoisonDamage>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::PoisonDamage>(lua_State*);
template int RepentogonEntityGetStatusField<EntityStatusField::BurnDamage>(lua_State*);
template int RepentogonEntitySetStatusField<EntityStatusField::BurnDamage>(lua_State*);

int RepentogonEntityGiveMinecart(lua_State* state) {
    const auto entity=Entity(state);
    if(lua_gettop(state)!=3)return luaL_error(state,"Entity:GiveMinecart expects position and velocity");
    const auto position=*RequireVectorArgument(state,2);
    const auto velocity=*RequireVectorArgument(state,3);
    void* result{};
#if defined(__SWITCH__)
    Guard(state,0x6745c,kGiveMinecartGuard,"Entity:GiveMinecart");
    using Fn=void*(*)(void*,const LuaRuntime::VectorHandle&,const LuaRuntime::VectorHandle&);
    result=engine_call::AsFunction<Fn>(LuaRuntime::EngineModuleBase()+0x6745c)(
        engine_memory::AsObject(entity),position,velocity);
#else
    if(!g_Tests.giveMinecart)return luaL_error(state,"Entity:GiveMinecart host binding is unavailable");
    const RepentogonEntityVector p{position.x,position.y};
    const RepentogonEntityVector v{velocity.x,velocity.y};
    result=g_Tests.giveMinecart(engine_memory::AsObject(entity),p,v);
#endif
    PushEntity(state,engine_memory::AddressOf(result));return 1;
}

int RepentogonEntityGetMinecart(lua_State* state) {
    const auto entity=Entity(state);
    const auto value=Read<std::uintptr_t>(state,entity,kEntityMinecartHandleOffset,"Entity minecart handle");
    PushEntity(state,value);return 1;
}

int RepentogonEntityToSlot(lua_State* state) {
    const auto entity=Entity(state);
    const auto base=LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable{};
    std::uint32_t type{};
    if(!base||!engine_memory::ReadField(entity,0,&vtable,engine_memory::EngineMemoryReadable)||
       !engine_memory::ReadField(entity,kEntityTypeOffset,&type,engine_memory::EngineMemoryReadable)||
       type!=kEntityTypeSlot||vtable!=base+kEntitySlotVtableOffset){lua_pushnil(state);return 1;}
    PushEntityCallbackArgument(state,entity);return 1;
}

int RepentogonEntitySlotGetPrizeCollectible(lua_State* state) {
    const auto slot=Slot(state);
    if(lua_gettop(state)!=1)return luaL_error(state,"EntitySlot:GetPrizeCollectible accepts no arguments");
    lua_pushinteger(state,Read<std::int32_t>(state,slot,kEntitySlotPrizeCollectibleOffset,"EntitySlot prize collectible"));
    return 1;
}

int RepentogonEntitySlotGetState(lua_State* state) {
    lua_pushinteger(state,Read<std::int32_t>(state,Slot(state),kEntitySlotStateOffset,"EntitySlot state"));
    return 1;
}

int RepentogonEntitySlotSetState(lua_State* state) {
    return SetSlotInteger(state,kEntitySlotStateOffset);
}

int RepentogonEntitySlotGetDonationValue(lua_State* state) {
    lua_pushinteger(state,Read<std::int32_t>(state,Slot(state),kEntitySlotDonationValueOffset,"EntitySlot donation value"));
    return 1;
}

int RepentogonEntitySlotSetDonationValue(lua_State* state) {
    return SetSlotInteger(state,kEntitySlotDonationValueOffset);
}

int RepentogonEntityPickupGetPickupGhost(lua_State* state) {
    const auto ghost=Read<std::uintptr_t>(state,Pickup(state),kEntityPickupGhostOffset,"pickup ghost");
    const auto base=LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable{};
    std::uint32_t type{};
    if (!ghost || base>UINTPTR_MAX-kEntityEffectVtableOffset ||
        !engine_memory::ReadField(ghost,0,&vtable,engine_memory::EngineMemoryReadable) ||
        vtable!=base+kEntityEffectVtableOffset ||
        !engine_memory::ReadField(ghost,kEntityTypeOffset,&type,engine_memory::EngineMemoryReadable) ||
        type!=kEntityTypeEffect) {
        lua_pushnil(state);
        return 1;
    }
    PushEntity(state,ghost);
    return 1;
}

int RepentogonEntityPickupGetCollectibleCycle(lua_State* state) {
    const auto pickup=Pickup(state);
    if(lua_gettop(state)!=1)return luaL_error(state,"EntityPickup:GetCollectibleCycle accepts no arguments");
    const auto count=Read<std::uint32_t>(state,pickup,kEntityPickupCycleCountOffset,"EntityPickup cycle count");
    if(count>8)return luaL_error(state,"EntityPickup cycle count is invalid");
    std::int32_t values[8]{};
    if(!engine_memory::ReadField(pickup,kEntityPickupCycleListOffset,&values,
                                  engine_memory::EngineMemoryReadable))
        return luaL_error(state,"EntityPickup cycle list is not readable");
    lua_createtable(state,static_cast<int>(count),0);
    for(std::uint32_t i=0;i<count;++i){lua_pushinteger(state,values[i]);lua_rawseti(state,-2,static_cast<lua_Integer>(i+1));}
    return 1;
}

static std::uintptr_t DropDelayPickup(lua_State* state) {
    const auto pickup=Pickup(state);
#if defined(__SWITCH__)
    static constexpr std::uint8_t countdown[]={0x68,0x7e,0x45,0xb9,0x08,0x05,0x00,0x51,0x68,0x7e,0x05,0xb9,0x48,0x03,0x40,0xb9};
    Guard(state,0x26f23c,countdown,"EntityPickup DropDelay");
#endif
    return pickup;
}

int RepentogonEntityPickupGetDropDelay(lua_State* state) {
    const auto pickup=DropDelayPickup(state);
    lua_pushinteger(state,Read<std::int32_t>(state,pickup,kPickupDropDelayOffset,"EntityPickup DropDelay"));
    return 1;
}

int RepentogonEntityPickupSetDropDelay(lua_State* state) {
    const auto pickup=DropDelayPickup(state);
    const auto value=static_cast<std::int32_t>(luaL_checkinteger(state,2));
    if(!engine_memory::WriteField(pickup,kPickupDropDelayOffset,value,engine_memory::EngineMemoryWritable))
        return luaL_error(state,"EntityPickup DropDelay is not writable");
    return 0;
}

int RepentogonEntityPickupGetVarData(lua_State* state) {
    const auto pickup=Pickup(state);
    lua_pushinteger(state,Read<std::int32_t>(state,pickup,kEntityPickupVarDataOffset,
                                           "EntityPickup VarData"));
    return 1;
}

int RepentogonEntityPickupSetVarData(lua_State* state) {
    const auto pickup=Pickup(state);
    const auto value=static_cast<std::int32_t>(luaL_checkinteger(state,2));
    if(!engine_memory::WriteField(pickup,kEntityPickupVarDataOffset,value,
                                  engine_memory::EngineMemoryWritable))
        return luaL_error(state,"EntityPickup VarData is not writable");
    return 0;
}

int RepentogonEntityPickupAddCollectibleCycle(lua_State* state) {
    const auto pickup=Pickup(state);
    const auto id=static_cast<std::int32_t>(luaL_checkinteger(state,2));
    if(!CollectibleConfigExistsForApi(id))
        return luaL_argerror(state,2,lua_pushfstring(state,"Invalid collectible ID %d",static_cast<int>(id)));
    const auto count=Read<std::uint32_t>(state,pickup,kEntityPickupCycleCountOffset,
                                       "EntityPickup cycle count");
    if(count>=8){lua_pushboolean(state,0);return 1;}
    const auto offset=kEntityPickupCycleListOffset+count*sizeof(std::int32_t);
    // Check both writes before changing either field; publish count after the entry.
    if(!engine_memory::EngineMemoryWritable(pickup+offset,sizeof(id))||
       !engine_memory::EngineMemoryWritable(pickup+kEntityPickupCycleCountOffset,sizeof(count))||
       !engine_memory::WriteField(pickup,offset,id,engine_memory::EngineMemoryWritable)||
       !engine_memory::WriteField(pickup,kEntityPickupCycleCountOffset,count+1,
                                  engine_memory::EngineMemoryWritable))
        return luaL_error(state,"EntityPickup cycle list is not writable");
    lua_pushboolean(state,1);return 1;
}

int RepentogonEntityPickupRemoveCollectibleCycle(lua_State* state) {
    const auto pickup=Pickup(state);
    if(lua_gettop(state)!=1)return luaL_error(state,"EntityPickup:RemoveCollectibleCycle accepts no arguments");
    const std::array<std::int32_t,7> zero{};
    if(!engine_memory::WriteField(pickup,kEntityPickupCycleListOffset,zero,
                                  engine_memory::EngineMemoryWritable)||
       !engine_memory::WriteField(pickup,kEntityPickupCycleCountOffset,std::uint32_t{},
                                  engine_memory::EngineMemoryWritable))
        return luaL_error(state,"EntityPickup cycle list is not writable");
    return 0;
}

int RepentogonEntityPickupGetFlipCollectible(lua_State* state) {
    const auto pickup=Pickup(state);
    std::uint32_t variant{};
    const auto save=Read<std::uintptr_t>(state,pickup,kEntityPickupFlipStateOffset,"EntityPickup flip state");
    if(!engine_memory::ReadField(pickup,kEntityVariantOffset,&variant,engine_memory::EngineMemoryReadable)||
       variant!=kEntityPickupVariantCollectible||!save){lua_pushnil(state);return 1;}
    lua_pushinteger(state,Read<std::int32_t>(state,save,kEntityPickupFlipSubtype,"EntityPickup flip subtype"));
    return 1;
}

int RepentogonEntityPickupGetCanRerollOverride(lua_State* state) {
    const auto pickup=Pickup(state);
    bool value{};
    if (TryPickupRerollOverride(pickup,&value)) lua_pushboolean(state,value);
    else lua_pushnil(state);
    return 1;
}

int RepentogonEntityPickupSetCanRerollOverride(lua_State* state) {
    const auto pickup=Pickup(state);
    if (lua_isnil(state,2)) return luaL_argerror(state,2,"non-nil value expected");
    SetPickupRerollOverride(state,pickup,lua_toboolean(state,2)?2:1);
    return 0;
}

int RepentogonEntityPickupClearCanRerollOverride(lua_State* state) {
    SetPickupRerollOverride(state,Pickup(state),0);
    return 0;
}

int RepentogonEntityPickupInitFlipState(lua_State* state) {
    const auto pickup=Pickup(state);
    const auto arguments=lua_gettop(state);
    if(arguments>3)return luaL_error(state,"EntityPickup:InitFlipState accepts up to two arguments");
    const auto collectible=arguments>=2&&!lua_isnil(state,2)
        ?static_cast<std::int32_t>(luaL_checkinteger(state,2)):0;
    const bool setupGraphics=arguments<3||lua_isnil(state,3)||lua_toboolean(state,3)!=0;
    switch(pickup_flip::InitializeFlipState(engine_memory::AsObject(pickup),collectible,setupGraphics)) {
        case pickup_flip::InitResult::Success:
        case pickup_flip::InitResult::Ineligible:
            return 0;
        case pickup_flip::InitResult::RoomUnavailable:
            return luaL_error(state,"EntityPickup:InitFlipState requires a current Room");
        case pickup_flip::InitResult::AllocationFailed:
            return luaL_error(state,"EntityPickup:InitFlipState could not allocate save state");
        case pickup_flip::InitResult::BindingUnavailable:
            return luaL_error(state,"EntityPickup:InitFlipState native binding is unavailable");
    }
    return 0;
}

#if !defined(__SWITCH__)
void SetRepentogonEntityNativeTestBindings(RepentogonEntityNativeTestBindings value) noexcept {g_Tests=value;}
#endif
}
