#include "interfaces/lua/repentogon_entity_config_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/api500_config.hpp"
#include "interfaces/lua/api100_strings.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include <climits>
#include <iterator>
#include <algorithm>
#include <array>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include "program/xml_data_store.hpp"
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr char kEntityMt[]="IsaacRuntime.EntityConfigEntity";
constexpr char kPlayerMt[]="IsaacRuntime.EntityConfigPlayer";
constexpr char kBabyMt[]="IsaacRuntime.EntityConfigBaby";
constexpr std::uint8_t kEntityGuard[]={0x0a,0x8c,0x40,0xf8,0x29,0x2c,0x0c,0x53,0xca,0x02,0x00,0xb4,0x28,0x21,0x02,0x2a};
constexpr std::uint8_t kPlayerGuard[]={0x81,0x01,0xf8,0x37,0x08,0xa4,0x41,0xa9,0x29,0x01,0x08,0xcb,0x29,0xfd,0x43,0xd3};
// LoadPlayers leaves the libc++ strings at +0x08/+0x20; the actual entity
// record in the live tree places anm2Path at +0x90.  Player records use the
// five ANM2 pointers following _renderCustomBackground.
constexpr std::uintptr_t kEntityAnm2PathOffset=0x90;
// EntityConfig::Load writes the native XML tag mask at temporary record +0x118.
constexpr std::uintptr_t kEntityTagsOffset=0x118;
constexpr std::uintptr_t kEntityDevolveBeginOffset=0xd8;
constexpr std::uintptr_t kEntityDevolveEndOffset=0xe0;
constexpr std::size_t kEntityDevolveStride=0x0c;
constexpr std::uintptr_t kEntityConfigBabyBeginOffset=0x30;
constexpr std::uintptr_t kEntityConfigBabyEndOffset=0x38;
constexpr std::size_t kEntityConfigBabyStride=0x40;
constexpr std::uintptr_t kPlayerSkinPathOffset=0x20;
constexpr std::uintptr_t kPlayerCostumeSuffixOffset=0x98;
constexpr std::uintptr_t kPlayerCollectibleBeginOffset=0xd8;
constexpr std::uintptr_t kPlayerCollectibleEndOffset=0xe0;
constexpr std::uintptr_t kPlayerBirthrightDescriptionOffset=0x108;
constexpr std::uintptr_t kBabyNameOffset=0x08;
constexpr std::uintptr_t kBabySpritesheetPathOffset=0x20;
constexpr std::uintptr_t kBabyAchievementOffset=0x38;
constexpr std::uintptr_t kPlayerModdedMenuBackgroundOffset=0x150;
constexpr std::uintptr_t kPlayerModdedMenuPortraitOffset=0x158;
constexpr std::uintptr_t kPlayerModdedGameOverOffset=0x160;
constexpr std::uintptr_t kPlayerModdedCoopMenuOffset=0x168;
constexpr std::uintptr_t kPlayerModdedControlsOffset=0x170;
struct View {
    std::uintptr_t config{},record{},base{};
    std::int32_t type{};
    std::uint32_t variant{},subtype{};
};
struct CustomTagCache {
    std::string source;
    bool legacyIgnoreBffs{};
    std::vector<std::string> tags;
};
std::map<std::array<std::int32_t,3>,CustomTagCache> g_CustomTags;
struct CounterpartCache {std::uintptr_t begin{},end{};std::string parent;std::int32_t result{-1};};
std::map<std::int32_t,CounterpartCache> g_Counterparts;

struct BabyView {
    std::uintptr_t config{},record{},base{};
    std::int32_t id{};
};
#if !defined(__SWITCH__)
RepentogonEntityConfigNativeTestBindings g_Host{};
#endif
void Thread(lua_State* L) {
    if(!LuaRuntime::IsOnGameThread())luaL_error(L,"EntityConfig native access requires the game thread");
}
std::uintptr_t Config(lua_State* L) {
    Thread(L);
    const auto config=ResolveContentConfigRoot(true);
    if(!config)luaL_error(L,"EntityConfig is no longer available");
    return config;
}
std::uintptr_t Lookup(lua_State* L,std::uintptr_t config,std::int32_t type,
                       std::uint32_t variant,std::uint32_t subtype,bool player) {
    const auto base=LuaRuntime::EngineModuleBase();
    const auto offset=player?0x700ccU:0x68684U;
    if(!base||base>UINTPTR_MAX-offset-16||
       !engine_call::VerifyEntryBytes(base+offset,player?kPlayerGuard:kEntityGuard,16,
                                      engine_memory::EngineMemoryReadable))
        luaL_error(L,"EntityConfig native lookup guard mismatch");
    using EntityFn=void*(*)(void*,std::int32_t,std::uint32_t,std::uint32_t);
    using PlayerFn=void*(*)(void*,std::int32_t);
    auto entityFn=engine_call::AsFunction<EntityFn>(base+offset);
    auto playerFn=engine_call::AsFunction<PlayerFn>(base+offset);
#if !defined(__SWITCH__)
    entityFn=g_Host.getEntity;playerFn=g_Host.getPlayer;
    if((player&&!playerFn)||(!player&&!entityFn))luaL_error(L,"EntityConfig host lookup is unavailable");
#endif
    auto* self=engine_memory::AsObject(config);
    return engine_memory::AddressOf(player?playerFn(self,type):entityFn(self,type,variant,subtype));
}
std::uintptr_t Record(lua_State* L,bool player) {
    const auto config=Config(L);
    auto* view=static_cast<View*>(luaL_checkudata(L,1,player?kPlayerMt:kEntityMt));
    if(lua_rawlen(L,1)!=sizeof(View)||view->config!=config||view->base!=LuaRuntime::EngineModuleBase()||
       !view->record||Lookup(L,config,view->type,view->variant,view->subtype,player)!=view->record)
        luaL_error(L,"EntityConfig record is no longer available");
    return view->record;
}
int Push(lua_State* L,std::uintptr_t config,std::int32_t type,std::uint32_t variant,
         std::uint32_t subtype,bool player) {
    const auto record=Lookup(L,config,type,variant,subtype,player);
    if(!record){lua_pushnil(L);return 1;}
    if(!engine_memory::PointerUsable(record,engine_memory::EngineMemoryReadable))
        return luaL_error(L,"EntityConfig returned an unreadable record");
    auto* view=static_cast<View*>(lua_newuserdata(L,sizeof(View)));
    *view={config,record,LuaRuntime::EngineModuleBase(),type,variant,subtype};
    luaL_getmetatable(L,player?kPlayerMt:kEntityMt);lua_setmetatable(L,-2);return 1;
}
template<class T>T Read(lua_State* L,std::uintptr_t record,std::uintptr_t offset) {
    T value{};
    if(!engine_memory::ReadField(record,offset,&value,engine_memory::EngineMemoryReadable))
        luaL_error(L,"EntityConfig record field is unreadable");
    return value;
}
int Path(lua_State* L,std::uintptr_t offset) {
    const auto record=Record(L,true);
    if(record>UINTPTR_MAX-offset)return luaL_error(L,"EntityConfig path address is invalid");
    return Api500PushConfigString(L,record+offset);
}
int EntityInt(lua_State* L,std::uintptr_t offset) {
    lua_pushinteger(L,Read<std::int32_t>(L,Record(L,false),offset));return 1;
}
int EntityBool(lua_State* L,std::uintptr_t offset) {
    lua_pushboolean(L,Read<std::uint8_t>(L,Record(L,false),offset)!=0);return 1;
}
int EntityFloat(lua_State* L,std::uintptr_t offset) {
    lua_pushnumber(L,Read<float>(L,Record(L,false),offset));return 1;
}
int EntityString(lua_State* L,std::uintptr_t offset) {
    const auto record=Record(L,false);
    if(record>UINTPTR_MAX-offset)return luaL_error(L,"EntityConfig string address is invalid");
    return Api500PushConfigString(L,record+offset);
}
int EntityVector(lua_State* L,std::uintptr_t offset) {
    const auto record=Record(L,false);
    if(record>UINTPTR_MAX-offset-sizeof(float))
        return luaL_error(L,"EntityConfig vector address is invalid");
    PushLuaVector(L,Read<float>(L,record,offset),Read<float>(L,record,offset+sizeof(float)));
    return 1;
}
std::span<const std::string> EntityCustomTags(lua_State* L) {
    const auto record=Record(L,false);
    // Resolve the actual native record, rather than the requested fallback key.
    const std::array<std::int32_t,3> key{Read<std::int32_t>(L,record,0),
        Read<std::int32_t>(L,record,4),Read<std::int32_t>(L,record,8)};
    const auto* xml=xml_data::FindEntityByTypeVarSub(key[0],key[1],key[2],true);
    // No function-local vector: its first-use guard aborts on the game thread.
    if(!xml)return {};
    const auto* attribute=xml->FindAttribute("customtags");
    const auto* legacy=xml->FindAttribute("familiarignorebffs");
    const std::string_view source=attribute?attribute->value:std::string_view{};
    const bool ignore=legacy&&legacy->value=="true";
    auto& cached=g_CustomTags[key];
    if(cached.source==source&&cached.legacyIgnoreBffs==ignore)return cached.tags;
    cached.source=source;cached.legacyIgnoreBffs=ignore;cached.tags.clear();
    // PC ParseTagsString splits on literal spaces, folds ASCII case and uses a set.
    for(std::size_t begin=0;begin<source.size();){
        const auto end=source.find(' ',begin);
        const auto length=(end==std::string_view::npos?source.size():end)-begin;
        if(length){
            std::string tag(source.substr(begin,length));
            for(auto& c:tag)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
            cached.tags.push_back(std::move(tag));
        }
        if(end==std::string_view::npos)break;
        begin=end+1;
    }
    if(ignore)cached.tags.emplace_back("familiarignorebffs");
    std::sort(cached.tags.begin(),cached.tags.end());
    cached.tags.erase(std::unique(cached.tags.begin(),cached.tags.end()),cached.tags.end());
    return cached.tags;
}
int PlayerInt(lua_State* L,std::uintptr_t offset) {
    lua_pushinteger(L,Read<std::int32_t>(L,Record(L,true),offset));return 1;
}
int PlayerBool(lua_State* L,std::uintptr_t offset) {
    lua_pushboolean(L,Read<std::uint8_t>(L,Record(L,true),offset)!=0);return 1;
}
struct BabyRange {
    std::uintptr_t begin{},end{};
    std::size_t count{};
};
BabyRange BabyRecords(lua_State* L,std::uintptr_t config) {
    const auto begin=Read<std::uintptr_t>(L,config,kEntityConfigBabyBeginOffset);
    const auto end=Read<std::uintptr_t>(L,config,kEntityConfigBabyEndOffset);
    if(end<begin||(end-begin)%kEntityConfigBabyStride||
       (end-begin)/kEntityConfigBabyStride>INT_MAX)
        luaL_error(L,"EntityConfig baby vector is invalid");
    const auto count=(end-begin)/kEntityConfigBabyStride;
    if(count&&(!begin||!engine_memory::EngineMemoryReadable(
                         begin,static_cast<std::size_t>(end-begin))))
        luaL_error(L,"EntityConfig baby vector is unreadable");
    return {begin,end,count};
}
std::uintptr_t BabyRecord(lua_State* L) {
    const auto config=Config(L);
    auto* view=static_cast<BabyView*>(luaL_checkudata(L,1,kBabyMt));
    const auto records=BabyRecords(L,config);
    if(lua_rawlen(L,1)!=sizeof(BabyView)||view->config!=config||
       view->base!=LuaRuntime::EngineModuleBase()||!view->record||
       view->record<records.begin||view->record>=records.end||
       (view->record-records.begin)%kEntityConfigBabyStride||
       Read<std::int32_t>(L,view->record,0)!=view->id)
        luaL_error(L,"EntityConfig baby record is no longer available");
    return view->record;
}
std::uintptr_t FindBaby(lua_State* L,std::uintptr_t config,
                        std::int32_t id) {
    const auto records=BabyRecords(L,config);
    for(std::size_t index=0;index<records.count;++index) {
        const auto record=records.begin+index*kEntityConfigBabyStride;
        if(Read<std::int32_t>(L,record,0)==id)return record;
    }
    return 0;
}
int PushBaby(lua_State* L,std::uintptr_t config,std::uintptr_t record,
             std::int32_t id) {
    if(!record){lua_pushnil(L);return 1;}
    if(!engine_memory::EngineMemoryReadable(record,kEntityConfigBabyStride))
        return luaL_error(L,"EntityConfig returned an unreadable baby record");
    auto* view=static_cast<BabyView*>(lua_newuserdata(L,sizeof(BabyView)));
    *view={config,record,LuaRuntime::EngineModuleBase(),id};
    luaL_getmetatable(L,kBabyMt);lua_setmetatable(L,-2);return 1;
}
int BabyString(lua_State* L,std::uintptr_t offset) {
    const auto record=BabyRecord(L);
    if(record>UINTPTR_MAX-offset)
        return luaL_error(L,"EntityConfig baby string address is invalid");
    return Api500PushConfigString(L,record+offset);
}
int PlayerCollectibles(lua_State* L) {
    const auto record=Record(L,true);
    const auto begin=Read<std::uintptr_t>(L,record,kPlayerCollectibleBeginOffset);
    const auto end=Read<std::uintptr_t>(L,record,kPlayerCollectibleEndOffset);
    if(end<begin||(end-begin)%4U||(end-begin)/4U>INT_MAX||
       (end!=begin&&(!begin||!engine_memory::EngineMemoryReadable(
                                 begin,static_cast<std::size_t>(end-begin)))))
        return luaL_error(L,"EntityConfig collectible vector is invalid");
    const auto count=(end-begin)/4U;
    lua_createtable(L,static_cast<int>(count),0);
    for(std::size_t index=0;index<count;++index) {
        lua_pushinteger(L,static_cast<lua_Integer>(index+1));
        lua_pushinteger(L,Read<std::int32_t>(
            L,begin+index*sizeof(std::int32_t),0));
        lua_settable(L,-3);
    }
    return 1;
}
void Metatable(lua_State* L,const char* name,const char* owner) {
    luaL_newmetatable(L,name);
    lua_pushstring(L,owner);lua_setfield(L,-2,"__type");
    lua_pushvalue(L,-1);lua_setfield(L,-2,"__class");
    lua_pushvalue(L,-1);lua_setfield(L,-2,"__index");
    static_cast<void>(AttachOwnerMethods(L,owner,nullptr,0));lua_pop(L,1);
}
}
void RegisterRepentogonEntityConfigViews(lua_State* L) {
    g_CustomTags.clear();g_Counterparts.clear();
    lua_getglobal(L,"EntityConfig");
    if(lua_isnil(L,-1)){lua_pop(L,1);lua_newtable(L);}
    if(!lua_istable(L,-1))luaL_error(L,"EntityConfig owner is not a table");
    static_cast<void>(AttachOwnerMethods(L,"EntityConfig",nullptr,0));lua_setglobal(L,"EntityConfig");
    Metatable(L,kEntityMt,"EntityConfigEntity");Metatable(L,kPlayerMt,"EntityConfigPlayer");
    Metatable(L,kBabyMt,"EntityConfigBaby");
}
int RepentogonEntityConfigGetEntity(lua_State* L) {
    const auto config=Config(L);
    const auto type=static_cast<std::int32_t>(luaL_checkinteger(L,1));
    const auto variant=static_cast<std::uint32_t>(luaL_optinteger(L,2,-1));
    const auto subtype=static_cast<std::uint32_t>(luaL_optinteger(L,3,-1));
    return Push(L,config,type,variant,subtype,false);
}
int RepentogonEntityConfigGetPlayer(lua_State* L) {
    const auto config=Config(L);
    return Push(L,config,static_cast<std::int32_t>(luaL_checkinteger(L,1)),0,0,true);
}
int RepentogonEntityConfigGetBaby(lua_State* L) {
    const auto config=Config(L);
    const auto id=static_cast<std::int32_t>(luaL_checkinteger(L,1));
    return PushBaby(L,config,FindBaby(L,config,id),id);
}
int RepentogonEntityConfigEntityGetEntityTags(lua_State* L) {
    const auto tags=Read<std::uint64_t>(L,Record(L,false),kEntityTagsOffset);
    lua_pushinteger(L,static_cast<lua_Integer>(tags));
    return 1;
}
int RepentogonEntityConfigEntityHasEntityTags(lua_State* L) {
    const auto tags=Read<std::uint64_t>(L,Record(L,false),kEntityTagsOffset);
    const auto mask=static_cast<std::int32_t>(luaL_checkinteger(L,2));
    const auto bits=static_cast<std::uint32_t>(mask);
    lua_pushboolean(L,mask>0&&(tags&bits)==bits);
    return 1;
}
int RepentogonEntityConfigGetMaxPlayerType(lua_State* L) {
    const auto config=Config(L);
    const auto base=LuaRuntime::EngineModuleBase();
    if(!base||base>UINTPTR_MAX-0x700ccU-16||
       !engine_call::VerifyEntryBytes(base+0x700ccU,kPlayerGuard,16,
                                     engine_memory::EngineMemoryReadable))
        return luaL_error(L,"EntityConfig native lookup guard mismatch");
    // GetPlayer uses this vector directly, with a 0x178-byte Player stride.
    const auto begin=Read<std::uintptr_t>(L,config,0x18);
    const auto end=Read<std::uintptr_t>(L,config,0x20);
    if(end<begin||(end-begin)%0x178U||(end-begin)/0x178U>INT_MAX||
       (end!=begin&&(!begin||!engine_memory::EngineMemoryReadable(begin,1)||
                                  !engine_memory::EngineMemoryReadable(end-1,1))))
        return luaL_error(L,"EntityConfig player vector is invalid");
    lua_pushinteger(L,static_cast<lua_Integer>((end-begin)/0x178U)-1);
    return 1;
}
int RepentogonEntityConfigGetMaxBabyID(lua_State* L) {
    const auto config=Config(L);
    const auto begin=Read<std::uintptr_t>(L,config,kEntityConfigBabyBeginOffset);
    const auto end=Read<std::uintptr_t>(L,config,kEntityConfigBabyEndOffset);
    if(end<begin||(end-begin)%kEntityConfigBabyStride||
       (end-begin)/kEntityConfigBabyStride>INT_MAX||
       (end!=begin&&(!begin||!engine_memory::EngineMemoryReadable(begin,1)||
                                  !engine_memory::EngineMemoryReadable(end-1,1))))
        return luaL_error(L,"EntityConfig baby vector is invalid");
    lua_pushinteger(L,static_cast<lua_Integer>((end-begin)/kEntityConfigBabyStride)-1);
    return 1;
}
int RepentogonEntityConfigPlayerIsHidden(lua_State* L) {
    const auto record=Record(L,true);
    const auto id=Read<std::int32_t>(L,record,0);
    const bool hidden=Read<std::uint8_t>(L,record,0x13c)!=0||
        id==11||id==12||id==17||id==20||id==38||id==39||id==40;
    lua_pushboolean(L,hidden);return 1;
}
int RepentogonEntityConfigPlayerGetTaintedCounterpart(lua_State* L) {
    const auto record=Record(L,true),config=Config(L);
    static constexpr std::uint8_t layout[]={0x88,0x06,0x00,0x51,0x6a,0x0e,0x40,0xf9,0x29,0x29,0x15,0x9b,0x28,0x39,0x01,0xb9};
    const auto base=LuaRuntime::EngineModuleBase();
    if(base>UINTPTR_MAX-0x71b48||!engine_call::VerifyEntryBytes(base+0x71b38,layout,16,engine_memory::EngineMemoryReadable))
        return luaL_error(L,"EntityConfig counterpart layout guard mismatch");
    const auto begin=Read<std::uintptr_t>(L,config,0x18),end=Read<std::uintptr_t>(L,config,0x20);
    if(end<begin||(end-begin)%0x178U||(end-begin)/0x178U>INT_MAX)
        return luaL_error(L,"EntityConfig player vector is invalid");
    const auto count=(end-begin)/0x178U;
    const auto id=Read<std::int32_t>(L,record,0);
    static constexpr std::int32_t vanilla[]={21,22,23,24,25,26,27,28,29,30,31,38,24,32,33,34,35,40,36,37,37,0,1,2,3,4,5,6,7,8,9,10,13,14,15,16,18,19,11,19,17};
    auto text=[&](std::uintptr_t object,std::uintptr_t offset){
        EngineStringView view{};
        if(object>UINTPTR_MAX-offset||!ResolveEngineStringView(object+offset,&view))
            luaL_error(L,"EntityConfig counterpart name is unreadable");
        return std::string_view(reinterpret_cast<const char*>(view.data),view.size);
    };
    std::int32_t counterpart=-1;
    if(id>=0&&id<41)counterpart=vanilla[id];
    else {
        const auto parent=text(record,0x120);
        if(!parent.empty()){
            auto& cache=g_Counterparts[id];
            if(cache.begin!=begin||cache.end!=end||cache.parent!=parent){
                cache={begin,end,std::string(parent),-1};
                for(std::size_t i=41;i<count;++i){
                    const auto other=Lookup(L,config,static_cast<std::int32_t>(i),0,0,true);
                    if(other&&Read<std::int32_t>(L,other,0)!=id&&text(other,8)==parent&&text(other,0x120).empty()){
                        cache.result=Read<std::int32_t>(L,other,0);break;
                    }
                }
            }
            counterpart=cache.result;
        } else {
            const auto tainted=Read<std::int32_t>(L,record,0x138);
            if(tainted>40&&tainted!=id)counterpart=tainted;
        }
    }
    if(counterpart<0||static_cast<std::size_t>(counterpart)>=count){lua_pushnil(L);return 1;}
    return Push(L,config,counterpart,0,0,true);
}
int RepentogonEntityConfigPlayerIsTainted(lua_State* L) {
    const auto record=Record(L,true);
    const auto id=Read<std::int32_t>(L,record,0);
    // LoadPlayers assigns bSkinParent to Player+0x120 (libc++ string).
    const auto tag=Read<std::uint8_t>(L,record,0x120);
    const auto size=(tag&1U)?Read<std::uint64_t>(L,record,0x128):tag>>1U;
    lua_pushboolean(L,(id>=21&&id<=40)||size!=0);return 1;
}
bool RepentogonEntityConfigPlayerTaintedByType(
    std::int32_t type, bool* tainted) noexcept {
    if (tainted == nullptr || type < 0) return false;
    const auto base = LuaRuntime::EngineModuleBase();
    const auto config = ResolveContentConfigRoot(true);
    if (base == 0 || config == 0 || base > UINTPTR_MAX - 0x700ccU - 16 ||
        !engine_call::VerifyEntryBytes(
            base + 0x700ccU, kPlayerGuard, 16,
            engine_memory::EngineMemoryReadable))
        return false;
    using PlayerFn = void* (*)(void*, std::int32_t);
    auto playerFn = engine_call::AsFunction<PlayerFn>(base + 0x700ccU);
#if !defined(__SWITCH__)
    if (g_Host.getPlayer == nullptr) return false;
    playerFn = g_Host.getPlayer;
#endif
    const auto record = engine_memory::AddressOf(
        playerFn(engine_memory::AsObject(config), type));
    if (!engine_memory::PointerUsable(
            record, engine_memory::EngineMemoryReadable))
        return false;
    std::int32_t id{};
    std::uint8_t tag{};
    if (!engine_memory::ReadField(record, 0, &id,
                                  engine_memory::EngineMemoryReadable) ||
        !engine_memory::ReadField(record, 0x120, &tag,
                                  engine_memory::EngineMemoryReadable))
        return false;
    std::uint64_t size = tag >> 1U;
    if ((tag & 1U) != 0 &&
        !engine_memory::ReadField(record, 0x128, &size,
                                  engine_memory::EngineMemoryReadable))
        return false;
    *tainted = (id >= 21 && id <= 40) || size != 0;
    return true;
}
// Load parses an Entity at sp+0x110 then assigns it unchanged to the config map.
int RepentogonEntityConfigEntityGetModName(lua_State* L) {
    const auto record=Record(L,false),base=LuaRuntime::EngineModuleBase();
    // Load stores its ModEntry argument at temporary Entity+0x1a0; the
    // native Entity assignment at 0x6cbf8 preserves that owning pointer.
    static constexpr std::uint8_t layout[]={0x88,0xd2,0x40,0xf9,0x89,0xa2,0x46,0x39,0x69,0xa2,0x06,0x39,0x68,0xd2,0x00,0xf9};
    if(base>UINTPTR_MAX-0x6cc08||!engine_call::VerifyEntryBytes(base+0x6cbf8,layout,16,engine_memory::EngineMemoryReadable))
        return luaL_error(L,"EntityConfig ModEntry layout guard mismatch");
    const auto mod=Read<std::uintptr_t>(L,record,0x1a0);
    if(!mod){lua_pushnil(L);return 1;}
    if(mod>UINTPTR_MAX-kModEntryDisplayNameOffset)return luaL_error(L,"EntityConfig ModEntry is invalid");
    return Api500PushConfigString(L,mod+kModEntryDisplayNameOffset);
}
int RepentogonEntityConfigEntityGetCustomTags(lua_State* L) {
    const auto& tags=EntityCustomTags(L);lua_createtable(L,static_cast<int>(tags.size()),0);
    for(std::size_t i=0;i<tags.size();++i){lua_pushlstring(L,tags[i].data(),tags[i].size());lua_rawseti(L,-2,static_cast<lua_Integer>(i+1));}
    return 1;
}
int RepentogonEntityConfigEntityHasCustomTag(lua_State* L) {
    const auto& tags=EntityCustomTags(L);std::size_t size{};const auto* value=luaL_checklstring(L,2,&size);
    const std::string_view tag(value,size);
    lua_pushboolean(L,std::any_of(tags.begin(),tags.end(),[&](const auto& candidate){return candidate==tag;}));return 1;
}
int RepentogonEntityConfigEntityGetType(lua_State* L) {return EntityInt(L,0x00);}
int RepentogonEntityConfigEntityGetVariant(lua_State* L) {return EntityInt(L,0x04);}
int RepentogonEntityConfigEntityGetSubType(lua_State* L) {return EntityInt(L,0x08);}
int RepentogonEntityConfigEntityGetName(lua_State* L) {return EntityString(L,0x10);}
int RepentogonEntityConfigEntityGetShadowSize(lua_State* L) {return EntityFloat(L,0x28);}
int RepentogonEntityConfigEntityGetCollisionDamage(lua_State* L) {return EntityFloat(L,0x2c);}
int RepentogonEntityConfigEntityIsBoss(lua_State* L) {return EntityBool(L,0x30);}
int RepentogonEntityConfigEntityGetBossID(lua_State* L) {return EntityInt(L,0x34);}
int RepentogonEntityConfigEntityGetCollisionRadiusMultiplier(lua_State* L) {return EntityVector(L,0x40);}
int RepentogonEntityConfigEntityGetMass(lua_State* L) {return EntityFloat(L,0x48);}
int RepentogonEntityConfigEntityGetGridCollisionPoints(lua_State* L) {return EntityInt(L,0x4c);}
int RepentogonEntityConfigEntityGetFriction(lua_State* L) {return EntityFloat(L,0x50);}
int RepentogonEntityConfigEntityGetBaseHP(lua_State* L) {return EntityFloat(L,0x54);}
int RepentogonEntityConfigEntityGetDevolvedEntity(lua_State* L) {
    const auto config=Config(L);
    const auto record=Record(L,false);
    const auto begin=Read<std::uintptr_t>(L,record,kEntityDevolveBeginOffset);
    const auto end=Read<std::uintptr_t>(L,record,kEntityDevolveEndOffset);
    if(end<begin||(end-begin)%kEntityDevolveStride)
        return luaL_error(L,"EntityConfig devolve vector is invalid");
    if(end==begin){lua_pushnil(L);return 1;}
    if(!begin||!engine_memory::EngineMemoryReadable(begin,kEntityDevolveStride))
        return luaL_error(L,"EntityConfig devolve vector is unreadable");
    return Push(L,config,
                Read<std::int32_t>(L,begin,0x00),
                Read<std::uint16_t>(L,begin,0x04),
                Read<std::uint16_t>(L,begin,0x06),
                false);
}
int RepentogonEntityConfigEntityCanBeChampion(lua_State* L) {lua_pushboolean(L,Read<std::uint8_t>(L,Record(L,false),0x38)!=0);return 1;}
int RepentogonEntityConfigEntityGetStageHP(lua_State* L) {lua_pushnumber(L,Read<float>(L,Record(L,false),0x58));return 1;}
int RepentogonEntityConfigEntityGetCollisionRadius(lua_State* L) {lua_pushnumber(L,Read<float>(L,Record(L,false),0x3c));return 1;}
int RepentogonEntityConfigEntityGetAnm2Path(lua_State* L) {
    const auto record=Record(L,false);
    if(record>UINTPTR_MAX-kEntityAnm2PathOffset)
        return luaL_error(L,"EntityConfig anm2 path address is invalid");
    return Api500PushConfigString(L,record+kEntityAnm2PathOffset);
}
int RepentogonEntityConfigEntityCanShutDoors(lua_State* L) {return EntityBool(L,0x5c);}
int RepentogonEntityConfigEntityGetGibsAmount(lua_State* L) {return EntityInt(L,0x60);}
int RepentogonEntityConfigEntityGetGibFlags(lua_State* L) {
    lua_pushinteger(L,static_cast<lua_Integer>(
        Read<std::uint64_t>(L,Record(L,false),0x68)));return 1;
}
int RepentogonEntityConfigEntityHasGibFlags(lua_State* L) {
    const auto flags=static_cast<std::int32_t>(luaL_checkinteger(L,2));
    const auto bits=static_cast<std::uint64_t>(flags);
    const auto value=Read<std::uint64_t>(L,Record(L,false),0x68);
    lua_pushboolean(L,flags>0&&(value&bits)==bits);return 1;
}
int RepentogonEntityConfigEntityGetPortraitID(lua_State* L) {return EntityInt(L,0x70);}
int RepentogonEntityConfigEntityCanBeRerolledInto(lua_State* L) {return EntityBool(L,0x110);}
int RepentogonEntityConfigEntityHasFloorAlts(lua_State* L) {return EntityBool(L,0x111);}
int RepentogonEntityConfigEntityGetCollisionInterval(lua_State* L) {return EntityInt(L,0x114);}
int RepentogonEntityConfigEntityGetShieldStrength(lua_State* L) {return EntityFloat(L,0x120);}
int RepentogonEntityConfigEntityGetBestiaryOffset(lua_State* L) {return EntityVector(L,0x12c);}
int RepentogonEntityConfigEntityGetBestiaryScale(lua_State* L) {return EntityFloat(L,0x134);}
int RepentogonEntityConfigEntityGetBestiaryAnm2Path(lua_State* L) {return EntityString(L,0x138);}
int RepentogonEntityConfigEntityGetBestiaryAnimation(lua_State* L) {return EntityString(L,0x150);}
int RepentogonEntityConfigEntityGetBestiaryOverlay(lua_State* L) {return EntityString(L,0x168);}
int RepentogonEntityConfigEntityGetBestiaryFloorAlt(lua_State* L) {return EntityString(L,0x180);}
// LoadPlayers' player record: name+0x08, skin+0x20, nameimage+0x38,
// portrait+0x50, extraportrait+0x80.
int RepentogonEntityConfigPlayerGetName(lua_State* L) {return Path(L,kEntityConfigPlayerNameOffset);}
int RepentogonEntityConfigPlayerGetPortraitPath(lua_State* L) {return Path(L,0x50);}
int RepentogonEntityConfigPlayerGetExtraPortraitPath(lua_State* L) {return Path(L,0x80);}
int RepentogonEntityConfigPlayerGetNameImagePath(lua_State* L) {return Path(L,0x38);}
int RepentogonEntityConfigPlayerGetPlayerType(lua_State* L) {return PlayerInt(L,0x00);}
int RepentogonEntityConfigPlayerGetSkinPath(lua_State* L) {return Path(L,kPlayerSkinPathOffset);}
int RepentogonEntityConfigPlayerGetCostumeSuffix(lua_State* L) {return Path(L,kPlayerCostumeSuffixOffset);}
int RepentogonEntityConfigPlayerGetCostumeID(lua_State* L) {return PlayerInt(L,0xb0);}
int RepentogonEntityConfigPlayerGetSkinColor(lua_State* L) {return PlayerInt(L,0xf4);}
int RepentogonEntityConfigPlayerGetRedHearts(lua_State* L) {return PlayerInt(L,0xb4);}
int RepentogonEntityConfigPlayerGetSoulHearts(lua_State* L) {return PlayerInt(L,0xb8);}
int RepentogonEntityConfigPlayerGetBlackHearts(lua_State* L) {return PlayerInt(L,0xbc);}
int RepentogonEntityConfigPlayerGetBrokenHearts(lua_State* L) {return PlayerInt(L,0xfc);}
int RepentogonEntityConfigPlayerGetCoins(lua_State* L) {return PlayerInt(L,0xc0);}
int RepentogonEntityConfigPlayerGetBombs(lua_State* L) {return PlayerInt(L,0xc4);}
int RepentogonEntityConfigPlayerGetKeys(lua_State* L) {return PlayerInt(L,0xc8);}
int RepentogonEntityConfigPlayerGetCard(lua_State* L) {return PlayerInt(L,0xcc);}
int RepentogonEntityConfigPlayerGetPill(lua_State* L) {return PlayerInt(L,0xd0);}
int RepentogonEntityConfigPlayerGetTrinket(lua_State* L) {return PlayerInt(L,0xf0);}
int RepentogonEntityConfigPlayerGetCollectibles(lua_State* L) {return PlayerCollectibles(L);}
int RepentogonEntityConfigPlayerGetPocketActive(lua_State* L) {return PlayerInt(L,0x100);}
int RepentogonEntityConfigPlayerCanShoot(lua_State* L) {return PlayerBool(L,0xd4);}
int RepentogonEntityConfigPlayerGetAchievementID(lua_State* L) {return PlayerInt(L,0xf8);}
int RepentogonEntityConfigPlayerGetBirthrightDescription(lua_State* L) {
    return Path(L,kPlayerBirthrightDescriptionOffset);
}
int RepentogonEntityConfigBabyGetID(lua_State* L) {
    lua_pushinteger(L,Read<std::int32_t>(L,BabyRecord(L),0));return 1;
}
int RepentogonEntityConfigBabyGetName(lua_State* L) {
    return BabyString(L,kBabyNameOffset);
}
int RepentogonEntityConfigBabyGetSpritesheetPath(lua_State* L) {
    return BabyString(L,kBabySpritesheetPathOffset);
}
int RepentogonEntityConfigBabyGetAchievementID(lua_State* L) {
    lua_pushinteger(L,Read<std::int32_t>(
        L,BabyRecord(L),kBabyAchievementOffset));return 1;
}
int PushPlayerSprite(lua_State* L,std::uintptr_t offset) {
    const auto record=Record(L,true);
    const auto sprite=Read<std::uintptr_t>(L,record,offset);
    if(!sprite){lua_pushnil(L);return 1;}
    if(!engine_memory::EngineMemoryReadable(
           sprite,kSpriteObjectSize))
        return luaL_error(L,"EntityConfig player sprite is unreadable");
    // These ANM2 objects are owned by the player config and are not part of
    // the callback-sprite lifetime set.
    return PushEngineConfigSpriteHandle(L,engine_memory::AsObject(sprite));
}
int RepentogonEntityConfigPlayerGetModdedMenuBackgroundSprite(lua_State* L) {
    return PushPlayerSprite(L,kPlayerModdedMenuBackgroundOffset);
}
int RepentogonEntityConfigPlayerGetModdedMenuPortraitSprite(lua_State* L) {
    return PushPlayerSprite(L,kPlayerModdedMenuPortraitOffset);
}
int RepentogonEntityConfigPlayerGetModdedGameOverSprite(lua_State* L) {
    return PushPlayerSprite(L,kPlayerModdedGameOverOffset);
}
int RepentogonEntityConfigPlayerGetModdedCoopMenuSprite(lua_State* L) {
    return PushPlayerSprite(L,kPlayerModdedCoopMenuOffset);
}
int RepentogonEntityConfigPlayerGetModdedControlsSprite(lua_State* L) {
    return PushPlayerSprite(L,kPlayerModdedControlsOffset);
}
namespace {
constexpr ApiVersion kEntityConfigApiVersion{1,0};
constexpr RepentogonApiBinding MakeApi(std::uint32_t id,const char* owner,
                                        const char* name,lua_CFunction handler) {
    return {{id,ApiDomain::Isaac,owner,name,kEntityConfigApiVersion,0,
             ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},
            handler,nullptr,nullptr,false};
}
constexpr RepentogonApiBinding kEntityConfigApis[]={
    MakeApi(0x0E023020,"EntityConfigEntity","GetType",RepentogonEntityConfigEntityGetType),
    MakeApi(0x0E023021,"EntityConfigEntity","GetVariant",RepentogonEntityConfigEntityGetVariant),
    MakeApi(0x0E023022,"EntityConfigEntity","GetSubType",RepentogonEntityConfigEntityGetSubType),
    MakeApi(0x0E023023,"EntityConfigEntity","GetName",RepentogonEntityConfigEntityGetName),
    MakeApi(0x0E023024,"EntityConfigEntity","GetShadowSize",RepentogonEntityConfigEntityGetShadowSize),
    MakeApi(0x0E023025,"EntityConfigEntity","GetCollisionDamage",RepentogonEntityConfigEntityGetCollisionDamage),
    MakeApi(0x0E023026,"EntityConfigEntity","IsBoss",RepentogonEntityConfigEntityIsBoss),
    MakeApi(0x0E023027,"EntityConfigEntity","GetBossID",RepentogonEntityConfigEntityGetBossID),
    MakeApi(0x0E023028,"EntityConfigEntity","GetCollisionRadiusMultiplier",RepentogonEntityConfigEntityGetCollisionRadiusMultiplier),
    MakeApi(0x0E023029,"EntityConfigEntity","GetMass",RepentogonEntityConfigEntityGetMass),
    MakeApi(0x0E02302A,"EntityConfigEntity","GetGridCollisionPoints",RepentogonEntityConfigEntityGetGridCollisionPoints),
    MakeApi(0x0E02302B,"EntityConfigEntity","GetFriction",RepentogonEntityConfigEntityGetFriction),
    MakeApi(0x0E02302C,"EntityConfigEntity","GetBaseHP",RepentogonEntityConfigEntityGetBaseHP),
    MakeApi(0x0E02302D,"EntityConfigEntity","GetDevolvedEntity",RepentogonEntityConfigEntityGetDevolvedEntity),
    MakeApi(0x0E02302E,"EntityConfigEntity","CanShutDoors",RepentogonEntityConfigEntityCanShutDoors),
    MakeApi(0x0E02302F,"EntityConfigEntity","GetGibsAmount",RepentogonEntityConfigEntityGetGibsAmount),
    MakeApi(0x0E023030,"EntityConfigEntity","GetGibFlags",RepentogonEntityConfigEntityGetGibFlags),
    MakeApi(0x0E023031,"EntityConfigEntity","HasGibFlags",RepentogonEntityConfigEntityHasGibFlags),
    MakeApi(0x0E023032,"EntityConfigEntity","GetPortraitID",RepentogonEntityConfigEntityGetPortraitID),
    MakeApi(0x0E023033,"EntityConfigEntity","CanBeRerolledInto",RepentogonEntityConfigEntityCanBeRerolledInto),
    MakeApi(0x0E023034,"EntityConfigEntity","HasFloorAlts",RepentogonEntityConfigEntityHasFloorAlts),
    MakeApi(0x0E023035,"EntityConfigEntity","GetCollisionInterval",RepentogonEntityConfigEntityGetCollisionInterval),
    MakeApi(0x0E023036,"EntityConfigEntity","GetShieldStrength",RepentogonEntityConfigEntityGetShieldStrength),
    MakeApi(0x0E023037,"EntityConfigEntity","GetBestiaryOffset",RepentogonEntityConfigEntityGetBestiaryOffset),
    MakeApi(0x0E023038,"EntityConfigEntity","GetBestiaryScale",RepentogonEntityConfigEntityGetBestiaryScale),
    MakeApi(0x0E023039,"EntityConfigEntity","GetBestiaryAnm2Path",RepentogonEntityConfigEntityGetBestiaryAnm2Path),
    MakeApi(0x0E02303A,"EntityConfigEntity","GetBestiaryAnimation",RepentogonEntityConfigEntityGetBestiaryAnimation),
    MakeApi(0x0E02303B,"EntityConfigEntity","GetBestiaryOverlay",RepentogonEntityConfigEntityGetBestiaryOverlay),
    MakeApi(0x0E02303C,"EntityConfigEntity","GetBestiaryFloorAlt",RepentogonEntityConfigEntityGetBestiaryFloorAlt),
    MakeApi(0x0E02303D,"EntityConfig","GetMaxBabyID",RepentogonEntityConfigGetMaxBabyID),
    MakeApi(0x0E02303E,"EntityConfigPlayer","GetPlayerType",RepentogonEntityConfigPlayerGetPlayerType),
    MakeApi(0x0E02303F,"EntityConfigPlayer","GetSkinPath",RepentogonEntityConfigPlayerGetSkinPath),
    MakeApi(0x0E023040,"EntityConfigPlayer","GetCostumeSuffix",RepentogonEntityConfigPlayerGetCostumeSuffix),
    MakeApi(0x0E023041,"EntityConfigPlayer","GetCostumeID",RepentogonEntityConfigPlayerGetCostumeID),
    MakeApi(0x0E023042,"EntityConfigPlayer","GetSkinColor",RepentogonEntityConfigPlayerGetSkinColor),
    MakeApi(0x0E023043,"EntityConfigPlayer","GetRedHearts",RepentogonEntityConfigPlayerGetRedHearts),
    MakeApi(0x0E023044,"EntityConfigPlayer","GetSoulHearts",RepentogonEntityConfigPlayerGetSoulHearts),
    MakeApi(0x0E023045,"EntityConfigPlayer","GetBlackHearts",RepentogonEntityConfigPlayerGetBlackHearts),
    MakeApi(0x0E023046,"EntityConfigPlayer","GetBrokenHearts",RepentogonEntityConfigPlayerGetBrokenHearts),
    MakeApi(0x0E023047,"EntityConfigPlayer","GetCoins",RepentogonEntityConfigPlayerGetCoins),
    MakeApi(0x0E023048,"EntityConfigPlayer","GetBombs",RepentogonEntityConfigPlayerGetBombs),
    MakeApi(0x0E023049,"EntityConfigPlayer","GetKeys",RepentogonEntityConfigPlayerGetKeys),
    MakeApi(0x0E02304A,"EntityConfigPlayer","GetCard",RepentogonEntityConfigPlayerGetCard),
    MakeApi(0x0E02304B,"EntityConfigPlayer","GetPill",RepentogonEntityConfigPlayerGetPill),
    MakeApi(0x0E02304C,"EntityConfigPlayer","GetTrinket",RepentogonEntityConfigPlayerGetTrinket),
    MakeApi(0x0E02304D,"EntityConfigPlayer","GetCollectibles",RepentogonEntityConfigPlayerGetCollectibles),
    MakeApi(0x0E02304E,"EntityConfigPlayer","GetPocketActive",RepentogonEntityConfigPlayerGetPocketActive),
    MakeApi(0x0E02304F,"EntityConfigPlayer","CanShoot",RepentogonEntityConfigPlayerCanShoot),
    MakeApi(0x0E023050,"EntityConfigPlayer","GetAchievementID",RepentogonEntityConfigPlayerGetAchievementID),
    MakeApi(0x0E023051,"EntityConfigPlayer","GetBirthrightDescription",RepentogonEntityConfigPlayerGetBirthrightDescription),
    MakeApi(0x0E023052,"EntityConfig","GetBaby",RepentogonEntityConfigGetBaby),
    MakeApi(0x0E023053,"EntityConfigBaby","GetID",RepentogonEntityConfigBabyGetID),
    MakeApi(0x0E023054,"EntityConfigBaby","GetName",RepentogonEntityConfigBabyGetName),
    MakeApi(0x0E023055,"EntityConfigBaby","GetSpritesheetPath",RepentogonEntityConfigBabyGetSpritesheetPath),
    MakeApi(0x0E023056,"EntityConfigBaby","GetAchievementID",RepentogonEntityConfigBabyGetAchievementID),
    MakeApi(0x0E023057,"EntityConfigEntity","GetCustomTags",RepentogonEntityConfigEntityGetCustomTags),
    MakeApi(0x0E023058,"EntityConfigEntity","HasCustomTag",RepentogonEntityConfigEntityHasCustomTag),
    MakeApi(0x0E023059,"EntityConfigPlayer","GetTaintedCounterpart",RepentogonEntityConfigPlayerGetTaintedCounterpart),
    MakeApi(0x0E02305A,"EntityConfigEntity","GetModName",RepentogonEntityConfigEntityGetModName),
};
static_assert(std::size(kEntityConfigApis)==59);
}
constinit const RepentogonBatch kRepentogonEntityConfigBatch{
    .name="entity-config-fields",
    .apis=kEntityConfigApis,
    .apiCount=std::size(kEntityConfigApis),
    .initialize=nullptr,
};
#if !defined(__SWITCH__)
void SetRepentogonEntityConfigNativeTestBindings(RepentogonEntityConfigNativeTestBindings value) noexcept {g_Host=value;}
#endif
}
