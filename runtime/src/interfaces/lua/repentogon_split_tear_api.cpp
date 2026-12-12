#include "interfaces/lua/repentogon_split_tear_api.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "interfaces/lua/engine_color_mod.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include <algorithm>
#include <cstring>
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
repentogon::Result DecodeBossThematicReturn(lua_State* state,int index) noexcept {
    repentogon::Result result{};
    index=lua_absindex(state,index);
    if(lua_isboolean(state,index)) {
        result.hasBoolean=true;result.boolean=lua_toboolean(state,index)!=0;
    } else if(lua_istable(state,index)) {
        result.hasTable=true;
        lua_pushnil(state);
        while(lua_next(state,index)) {
            if(lua_type(state,-2)==LUA_TSTRING && lua_isinteger(state,-1)) {
                const auto* key=lua_tostring(state,-2);
                const auto bits=static_cast<std::uint32_t>(lua_tointeger(state,-1));
                std::int32_t value{};std::memcpy(&value,&bits,4);
                if(std::strcmp(key,"Collectible")==0) {
                    result.firstFlag=true;result.first=value;result.thirdFlag=false;
                } else if(std::strcmp(key,"Trinket")==0) {
                    result.secondFlag=true;result.second=value;result.thirdFlag=true;
                }
            }
            lua_pop(state,1);
        }
    }
    return result;
}
namespace split_tear_api {
namespace {
api100_native::Cache caches[abi::Count]{};
#if !defined(__SWITCH__)
std::array<std::uintptr_t,abi::Count> hosts{};
#endif
template<class T>T Read(lua_State* state,std::uintptr_t object,std::uintptr_t at) {
    T value{};
    if(!engine_memory::ReadField(object,at,&value,engine_memory::EngineMemoryReadable))
        luaL_error(state,"FireSplitTear source is unavailable");
    return value;
}
template<class T>void Write(lua_State* state,std::uintptr_t object,std::uintptr_t at,const T& value) {
    if(!engine_memory::WriteField(object,at,value,engine_memory::EngineMemoryWritable))
        luaL_error(state,"FireSplitTear result is unavailable");
}
std::uintptr_t Virtual(lua_State* state,std::uintptr_t object,std::uintptr_t slot) {
    const auto table=Read<std::uintptr_t>(state,object,0);
    const auto function=Read<std::uintptr_t>(state,table,slot);
    if(!function)luaL_error(state,"FireSplitTear virtual method is unavailable");
    return function;
}
struct Vec {float x,y;};
// Native bitset128_t is passed in x1/x2, not by reference or SIMD register.
struct Flags {std::uint64_t low{},high{};};
struct NativeStringView {std::uint64_t capacity,length;const char* data;};
static_assert(sizeof(NativeStringView)==24);
}
#if !defined(__SWITCH__)
void SetNativeTestBindings(std::array<std::uintptr_t,abi::Count> entries) noexcept {
    hosts=entries;
    for(auto& cache:caches)cache={};
}
#endif
} // namespace split_tear_api

int RepentogonFireSplitTear(lua_State* state) {
    using namespace split_tear_api;
    if(!LuaRuntime::IsOnGameThread())return luaL_error(state,"FireSplitTear requires the game thread");
    const auto source=EntityPointerArgument(state,1);
    if(!source)return luaL_argerror(state,1,"live Entity expected");
    const auto* p=RequireVectorArgument(state,2);
    const auto* v=RequireVectorArgument(state,3);
    const Vec position{p->x,p->y},velocity{v->x,v->y};
    const float damageMult=static_cast<float>(luaL_optnumber(state,4,0.5));
    const float sizeMult=static_cast<float>(luaL_optnumber(state,5,0.6));
    const auto variant=static_cast<std::int32_t>(luaL_optinteger(state,6,0));
    std::int32_t split=0;
    const char* custom=nullptr;
    std::size_t customSize{};
    if(!lua_isnoneornil(state,7)) {
        if(lua_type(state,7)==LUA_TNUMBER)split=static_cast<std::int32_t>(luaL_checkinteger(state,7));
        else custom=luaL_checklstring(state,7,&customSize);
    }
    // Resolve all prerequisites before creating an entity. Cache once per module;
    // no allocation, scanning, or validation of unrelated methods per frame.
    std::uintptr_t functions[abi::Count]{};
    for(unsigned i=0;i<abi::Count;++i) {
        std::uintptr_t host{};
#if !defined(__SWITCH__)
        host=hosts[i];
#endif
        const auto& row=abi::kEntries[i];
        functions[i]=api100_native::Resolve(state,{row.offset,row.guard.data()},caches[i],host);
    }
    const auto base=LuaRuntime::EngineModuleBase();
    const auto gameSlot=Read<std::uintptr_t>(state,base,kGameOwnerGlobalSlotOffset);
    const auto game=Read<std::uintptr_t>(state,gameSlot,0);
    if(!game)return luaL_error(state,"FireSplitTear game is unavailable");
    const auto type=Read<std::uint32_t>(state,source,kEntityTypeOffset);
    float damage=3.5f,scale=1;
    Flags flags{};
    EngineColorMod color=DefaultEngineColorMod();
    if(type==2 || type==7 || type==8) {
        damage=Read<float>(state,source,kEntityCollisionDamageOffset);
        scale=Read<float>(state,source,type==2?kEntityTearScaleOffset:
                          type==7?abi::LaserScale:kEntitySpriteOffset+kSpriteScaleOffset+4);
        flags=Read<Flags>(state,source,type==8?kEntityKnifeTearFlagsOffset:kEntityTearFlagsOffset);
        if(type==7) {
            // calculate_tear_color() returns 44 bytes via AAPCS64's hidden x8.
            color=engine_call::AsFunction<EngineColorMod(*)(void*)>(functions[abi::LaserColor])(
                engine_memory::AsObject(source));
        } else color=Read<EngineColorMod>(state,source,kEntitySpriteOffset+kSpriteColorOffset);
    }
    damage=std::max(damage*damageMult,0.0f);
    scale*=sizeMult;
    flags.high&=~(std::uint64_t{1}<<63);
    if(variant!=50)flags.high&=~(std::uint64_t{1}<<50);
    const auto spawner=Read<std::uintptr_t>(state,source,kEntitySpawnerEntityOffset);
    auto seed=engine_call::AsFunction<std::uint32_t(*)()>(functions[abi::RandomU32])();
    if(!seed)seed=1;
    using Spawn=void*(*)(void*,std::uint32_t,std::uint32_t,const Vec&,const Vec&,void*,
                         std::uint32_t,std::uint32_t,std::uint32_t);
    const auto tear=engine_memory::AddressOf(engine_call::AsFunction<Spawn>(functions[abi::Spawn])(
        engine_memory::AsObject(game),2,static_cast<std::uint32_t>(variant),position,velocity,
        engine_memory::AsObject(spawner),0,seed,0));
    if(!tear){lua_pushnil(state);return 1;}
    if(Read<std::uint32_t>(state,tear,kEntityTypeOffset)!=2 ||
       Read<std::uintptr_t>(state,tear,0)!=base+kEntityTearVtableOffset)
        return luaL_error(state,"FireSplitTear did not spawn an EntityTear");
    std::uintptr_t player{};
    if(type==8)player=engine_memory::AddressOf(
        engine_call::AsFunction<void*(*)(void*)>(functions[abi::KnifePlayer])(engine_memory::AsObject(source)));
    else if(spawner && Read<std::uint32_t>(state,spawner,kEntityTypeOffset)==1)player=spawner;
    else {
        const auto parent=Read<std::uintptr_t>(state,source,kEntityParentOffset);
        if(parent && Read<std::uint32_t>(state,parent,kEntityTypeOffset)==1)player=parent;
    }
    std::uint32_t rng[4]{};
    engine_call::AsFunction<void(*)(void*,std::uint32_t,std::uint32_t)>(functions[abi::SeedRng])(
        rng,Read<std::uint32_t>(state,tear,kEntityInitSeedOffset),35);
    const float fallOffset=0.2f*engine_call::AsFunction<float(*)(void*)>(functions[abi::RandomFloat])(rng);
    float height=-11.875f,fallSpeed=fallOffset+0.185f;
    if(player) {
        height=Read<float>(state,player,kEntityPlayerTearHeightOffset)*0.5f;
        Write(state,tear,kEntityTearFallingAccelerationOffset,
              Read<float>(state,player,kEntityPlayerTearFallingAccelerationOffset));
        float stat=Read<float>(state,player,kEntityPlayerTearFallingSpeedOffset);
        if(stat>0)stat*=0.3f;
        fallSpeed=fallOffset-stat;
    }
    engine_call::AsFunction<void(*)(void*,float)>(functions[abi::SetHeight])(engine_memory::AsObject(tear),height);
    Write(state,tear,kEntityTearFallingSpeedOffset,fallSpeed);
    Write(state,tear,abi::BaseDamage,damage);
    Write(state,tear,kEntityCollisionDamageOffset,damage);
    engine_call::AsFunction<void(*)(void*,float)>(functions[abi::SetScale])(engine_memory::AsObject(tear),scale);
    engine_call::AsFunction<void(*)(void*,Flags)>(functions[abi::SetFlags])(engine_memory::AsObject(tear),flags);
    engine_call::AsFunction<void(*)(void*,const EngineColorMod&,int,int,bool,bool)>(Virtual(state,tear,0x78))(
        engine_memory::AsObject(tear),color,-1,255,true,false);
    if(player)engine_call::AsFunction<void(*)(void*,void*)>(functions[abi::SetParent])(
        engine_memory::AsObject(tear),engine_memory::AsObject(player));
    engine_call::AsFunction<void(*)(void*)>(Virtual(state,tear,0x20))(engine_memory::AsObject(tear));
    if((type==2||type==7||type==8) && repentogon::Listening(1025)) {
        repentogon::NativeCallbackArguments arguments;
        arguments.AddEntity(tear);arguments.AddEntity(source);
        repentogon::Event event{};event.id=1025;event.kind=repentogon::EventKind::NativeBatch2;
        // Borrow Lua's rooted argument for this synchronous dispatch. This is
        // a native string VIEW: it is never passed to an engine string mutator.
        NativeStringView text{1,customSize,custom};
        if(customSize) {
            event.title=custom;event.object=tear;event.collider=source;
            arguments.hasTextFilter=true;
            arguments.textFilterObject=engine_memory::AddressOf(&text);
            arguments.AddEngineString(arguments.textFilterObject);
        } else {
            arguments.filterByFirst=true;event.first=split;arguments.AddInteger(split);
        }
        event.nativeArguments=&arguments;
        static_cast<void>(repentogon::Dispatch(event));
    }
    PushEntityCallbackArgument(state,tear);
    return 1;
}
} // namespace isaac::runtime
