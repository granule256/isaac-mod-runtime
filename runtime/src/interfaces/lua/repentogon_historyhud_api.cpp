#include "interfaces/lua/repentogon_historyhud_api.hpp"
#include "interfaces/lua/repentogon_history_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr char kHud[]="IsaacRuntime.HistoryHUD";
constexpr char kItem[]="IsaacRuntime.HistoryHUDItem";
// HUD::Render 0x3ac95c/64 forms HUD+0xc5c68 before native HistoryHUD::Render.
constexpr std::uintptr_t kHudOffset=0xc5c68;
constexpr std::uintptr_t kPlayerStride=0x28,kItemStride=0x38,kHistoryOffset=0x18;
constexpr std::uintptr_t kMinimapOffset=0x24ee70;
constexpr std::uintptr_t kHudModeOffset=0x36510;
constexpr int kIdMask=0x7fff;

struct Guard {std::uintptr_t offset;std::size_t size;const char* bytes;};
// Body guards survive entry hooks. They prove the inline HUD offset, options,
// row/column calculations, native player stride, and cached HistoryItem copy.
constexpr Guard kLayoutGuards[]={
 {0x3ac95c,12,"\x08\x8d\x8b\x52\x88\x01\xa0\x72\x93\x02\x08\x8b"},
 {0x3ac8ec,20,"\x09\xa2\x8c\x52\x69\x00\xa0\x72\x08\x01\x09\x8b\x15\x01\x40\xb9\xbf\x06\x00\x71"},
 {0x3aec60,64,"\x89\xa2\x8c\x52\x69\x00\xa0\x72\x00\x69\x69\xbc\xe8\x37\x00\xd0\x08\x2d\x43\xf9\x01\x10\x2e\x1e\x20\x38\x20\x1e\x01\x01\x40\xbd\x08\x50\xb8\x52\x02\x01\x27\x1e\x08\x40\xa8\x52\x21\x28\x22\x1e\x02\x90\x25\x1e\x00\x08\x22\x1e\x02\x10\x26\x1e\x20\x28\x20\x1e"},
 {0x3aecb4,28,"\x5f\x00\x00\x72\x4c\x1c\x21\x1e\x00\x18\x2c\x1e\x00\xc0\x24\x1e\x81\x09\x20\x1e\x0d\x29\x21\x1e\x3a\x11\x88\x1a"},
 {0x3aece4,20,"\x08\x14\x40\xf9\xe8\x06\x00\xb4\xa9\x22\x41\xa9\x5a\x7f\x01\x53\xac\xae\x43\xa9"},
 {0x3b0834,16,"\x08\x05\x80\x52\x28\x7c\xa8\x9b\xf9\x03\x00\xaa\x17\x68\x68\xf8"},
 {0x3b13bc,32,"\x88\xa6\x41\xa9\x8a\x16\x40\xf9\x8b\x32\x40\xb9\xe8\x0e\x00\xf9\xe8\xe2\x00\x91\xeb\x32\x00\xb9\xe9\x2a\x02\xa9\x68\x06\x00\xf9"},
};
std::uintptr_t g_LayoutBase{};
bool g_LayoutValid{};
// Same native ABI and entry guard as the existing Minimap.GetDisplayedSize API.
constexpr std::uint8_t kSizeGuard[]={0xff,0xc3,0x00,0xd1,0xe8,0x0b,0x00,0xfd,
    0xf3,0x17,0x00,0xf9,0xfd,0xfb,0x01,0xa9};
api100_native::Cache g_SizeCache{};
#if !defined(__SWITCH__)
RepentogonMinimapVector (*g_SizeHost)(void*){};
#endif

struct ItemValue {int playerSlot,index;RepentogonHistoryItemValue history;};
struct Current {std::uintptr_t game,hud;};
struct Geometry {float x,y,icon;int columns,visible;bool twin;};
struct Span {std::uintptr_t begin;std::size_t count;};

template<class T>T Read(lua_State* L,std::uintptr_t object,std::uintptr_t offset=0) {
    T value{};
    if(!engine_memory::ReadField(object,offset,&value,engine_memory::EngineMemoryReadable))
        luaL_error(L,"HistoryHUD native state is unavailable");
    return value;
}
void VerifyLayout(lua_State* L) {
    const auto base=LuaRuntime::EngineModuleBase();
    if(base!=g_LayoutBase||!g_LayoutValid) {
        g_LayoutBase=base;g_LayoutValid=base!=0;
        for(const auto& guard:kLayoutGuards) {
            if(!base||base>UINTPTR_MAX-guard.offset-guard.size||
               !engine_memory::EngineMemoryReadable(base+guard.offset,guard.size)||
               std::memcmp(engine_memory::AsObject(base+guard.offset),guard.bytes,guard.size)) {
                g_LayoutValid=false;break;
            }
        }
    }
    if(!g_LayoutValid)luaL_error(L,"HistoryHUD native layout guard mismatch");
}
Current CurrentHud(lua_State* L) {
    if(!LuaRuntime::IsOnGameThread())luaL_error(L,"HistoryHUD requires the game thread");
    VerifyLayout(L);
    const auto slot=Read<std::uintptr_t>(L,LuaRuntime::GameOwnerSlot());
    const auto game=slot?Read<std::uintptr_t>(L,slot):0;
    constexpr auto offset=kGameHudObjectOffset+kHudOffset;
    if(!game||game>UINTPTR_MAX-offset-0x50||
       !engine_memory::EngineMemoryReadable(game+offset,0x50))
        luaL_error(L,"HistoryHUD game is unavailable");
    return {game,game+offset};
}
Current RequireHud(lua_State* L) {
    const auto* h=static_cast<const std::uintptr_t*>(luaL_checkudata(L,1,kHud));
    if(lua_rawlen(L,1)!=sizeof(std::uintptr_t))luaL_error(L,"HistoryHUD receiver is invalid");
    const auto current=CurrentHud(L);
    if(*h!=current.hud)luaL_error(L,"HistoryHUD receiver is no longer available");
    return current;
}
ItemValue& RequireItem(lua_State* L) {
    auto* item=static_cast<ItemValue*>(luaL_checkudata(L,1,kItem));
    if(lua_rawlen(L,1)!=sizeof(ItemValue))luaL_error(L,"HistoryHUDItem receiver is invalid");
    return *item;
}
int PlayerIndex(lua_State* L) {
    const auto idx=luaL_checkinteger(L,2);
    if(idx<0||idx>1)luaL_error(L,"Invalid HistoryHUDPlayer index, must be 0 or 1");
    return static_cast<int>(idx);
}
bool OptionalBoolean(lua_State* L,int at) {
    // Pinned lua::luaL_optboolean uses Lua truthiness, including numbers/tables.
    return !lua_isnone(L,at)&&lua_toboolean(L,at)!=0;
}
Geometry Measure(lua_State* L,const Current& current) {
    const auto base=LuaRuntime::EngineModuleBase();
    const auto managerSlot=Read<std::uintptr_t>(L,base,kGameManagerGlobalSlotOffset);
    const auto manager=managerSlot?Read<std::uintptr_t>(L,managerSlot):0;
    if(!manager)luaL_error(L,"HistoryHUD manager is unavailable");
    const auto offset=1.0f-Read<float>(L,manager,kManagerHudOffsetOffset);
    const bool mini=Read<int>(L,manager,kHudModeOffset)==2;
    const auto widthPtr=Read<std::uintptr_t>(L,base,kIsaacScreenWidthSlotOffset);
    const auto heightPtr=Read<std::uintptr_t>(L,base,kIsaacScreenHeightSlotOffset);
    if(!widthPtr||!heightPtr)luaL_error(L,"HistoryHUD screen size is unavailable");
    const auto width=Read<float>(L,widthPtr),height=Read<float>(L,heightPtr);
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if(!g_SizeHost)luaL_error(L,"HistoryHUD minimap native binding is unavailable");
    host=engine_call::AddressOfFunction(g_SizeHost);
#endif
    const auto entry=api100_native::Resolve(L,{0x41a9cc,kSizeGuard},g_SizeCache,host);
    if(current.game>UINTPTR_MAX-kMinimapOffset)luaL_error(L,"HistoryHUD minimap is unavailable");
    const auto size=engine_call::AsFunction<RepentogonMinimapVector(*)(void*)>(entry)(
        engine_memory::AsObject(current.game+kMinimapOffset));
    Geometry out{width-87.0f+offset*24.0f,offset*-14.0f+size.y+32.0f,mini?16.0f:32.0f,0,0,false};
    out.twin=Read<std::uintptr_t>(L,current.hud,kPlayerStride)!=0;
    out.columns=(out.twin?1:2)*(mini?2:1);
    const auto rows=std::ceil((offset*14.0f+(height-64.0f)-out.y)/out.icon);
    const double visible=static_cast<double>(rows)*out.columns;
    if(!std::isfinite(out.x)||!std::isfinite(out.y)||!std::isfinite(visible)||
       visible<std::numeric_limits<int>::min()||visible>std::numeric_limits<int>::max())
        luaL_error(L,"HistoryHUD geometry is invalid");
    out.visible=static_cast<int>(visible);return out;
}
void PushOffset(lua_State* L,const Geometry& geometry,int player,int index) {
    float x=static_cast<float>(index%geometry.columns)*geometry.icon;
    const float y=static_cast<float>(index/geometry.columns)*geometry.icon;
    if(geometry.twin)x+=-2.0f+33.0f*player;
    PushLuaVector(L,x,y);
}
Span ReadItems(lua_State* L,std::uintptr_t hud,int player) {
    const auto address=hud+player*kPlayerStride;
    if(!Read<std::uintptr_t>(L,address))return {};
    const auto header=Read<std::array<std::uintptr_t,3>>(L,address,0x10);
    const auto begin=header[0],end=header[1],capacity=header[2];
    if(!begin&&!end&&!capacity)return {};
    if(!begin||end<begin||capacity<end||(begin&7)||
       (end-begin)%kItemStride||(capacity-begin)%kItemStride||
       (end-begin)/kItemStride>static_cast<std::size_t>(std::numeric_limits<int>::max())||
       (end!=begin&&!engine_memory::EngineMemoryReadable(begin,end-begin)))
        luaL_error(L,"HistoryHUD item vector is invalid");
    return {begin,(end-begin)/kItemStride};
}
bool BuildFilter(lua_State* L,int filter,bool trinkets) {
    bool nonempty=false;
    const auto add=[&](int id){
        lua_pushinteger(L,trinkets?id&kIdMask:id);lua_pushboolean(L,1);
        lua_rawset(L,filter);nonempty=true;
    };
    if(lua_istable(L,3)) {
        lua_pushnil(L);
        while(lua_next(L,3)) {if(lua_isinteger(L,-1))add(static_cast<int>(lua_tointeger(L,-1)));lua_pop(L,1);}
    } else if(!lua_isnoneornil(L,3))add(static_cast<int>(luaL_checkinteger(L,3)));
    return nonempty;
}
int Items(lua_State* L,bool filtered,bool trinkets,bool offsetsOnly) {
    const auto hud=RequireHud(L);const int player=PlayerIndex(L);
    const bool includeNotVisible=OptionalBoolean(L,filtered?4:3);
    luaL_checkstack(L,8,"HistoryHUD items");
    lua_newtable(L);const int filter=lua_gettop(L);
    const bool hasFilter=filtered&&BuildFilter(L,filter,trinkets);
    const auto geometry=Measure(L,hud);
    const auto span=ReadItems(L,hud.hud,player);
    lua_newtable(L);const int result=lua_gettop(L);
    lua_Integer count=0;
    for(std::size_t index=0;index<span.count;++index) {
        if(!includeNotVisible&&static_cast<int>(index)>=geometry.visible)break;
        const auto value=Read<RepentogonHistoryItemValue>(L,span.begin,index*kItemStride+kHistoryOffset);
        if(filtered&&(value.isTrinket!=0)!=trinkets)continue;
        if(hasFilter) {
            const int id=value.isTrinket?value.itemID&kIdMask:value.itemID;
            lua_pushinteger(L,id);lua_rawget(L,filter);
            const bool matched=!lua_isnil(L,-1);lua_pop(L,1);if(!matched)continue;
        }
        if(offsetsOnly)PushOffset(L,geometry,player,static_cast<int>(index));
        else {
            auto* item=static_cast<ItemValue*>(lua_newuserdata(L,sizeof(ItemValue)));
            *item={player,static_cast<int>(index),value};luaL_setmetatable(L,kItem);
        }
        lua_rawseti(L,result,++count);
    }
    lua_remove(L,filter);return 1;
}
int HudGet(lua_State* L) {
    luaL_checkudata(L,1,LuaRuntime::kHudMetatable);
    PushRepentogonHistoryHud(L,CurrentHud(L).hud);return 1;
}
int GetPlayer(lua_State* L) {
    const auto hud=RequireHud(L);const int index=PlayerIndex(L);
    const auto player=Read<std::uintptr_t>(L,hud.hud,index*kPlayerStride);
    if(!player)lua_pushnil(L);
    else {if(!IsLiveEntityPointer(player))return luaL_error(L,"HistoryHUD player is no longer available");PushEntityCallbackArgument(L,player);}
    return 1;
}
int GetPosition(lua_State* L){const auto g=Measure(L,RequireHud(L));PushLuaVector(L,g.x,g.y);return 1;}
int GetItems(lua_State* L){return Items(L,false,false,false);}
int GetCollectibles(lua_State* L){return Items(L,true,false,false);}
int GetTrinkets(lua_State* L){return Items(L,true,true,false);}
int GetCollectibleOffsets(lua_State* L){return Items(L,true,false,true);}
int GetTrinketOffsets(lua_State* L){return Items(L,true,true,true);}
int ItemId(lua_State* L){lua_pushinteger(L,RequireItem(L).history.itemID);return 1;}
int ItemTime(lua_State* L){lua_pushinteger(L,RequireItem(L).history.time);return 1;}
int ItemTrinket(lua_State* L){lua_pushboolean(L,RequireItem(L).history.isTrinket!=0);return 1;}
int ItemHistory(lua_State* L){PushRepentogonHistoryItem(L,RequireItem(L).history);return 1;}
int ItemOffset(lua_State* L){const auto& i=RequireItem(L);PushOffset(L,Measure(L,CurrentHud(L)),i.playerSlot,i.index);return 1;}
int ItemVisible(lua_State* L){const auto& i=RequireItem(L);lua_pushboolean(L,i.index<Measure(L,CurrentHud(L)).visible);return 1;}
int ReadOnly(lua_State* L){return luaL_error(L,"HistoryHUD values have no writable fields");}

constexpr RepentogonApiBinding Api(unsigned id,const char* owner,const char* name,lua_CFunction handler) {
    return {{id,ApiDomain::Isaac,owner,name,{1,0},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},handler,nullptr,nullptr,false};
}
constexpr RepentogonApiBinding kApis[]={
 Api(0x0e035100,"HUD","GetHistoryHUD",HudGet),
 Api(0x0e035101,"HistoryHUD","GetPlayer",GetPlayer),
 Api(0x0e035102,"HistoryHUD","GetPosition",GetPosition),
 Api(0x0e035103,"HistoryHUD","GetItems",GetItems),
 Api(0x0e035104,"HistoryHUD","GetCollectibles",GetCollectibles),
 Api(0x0e035105,"HistoryHUD","GetCollectibleOffsets",GetCollectibleOffsets),
 Api(0x0e035106,"HistoryHUD","GetTrinkets",GetTrinkets),
 Api(0x0e035107,"HistoryHUD","GetTrinketOffsets",GetTrinketOffsets),
 Api(0x0e035108,"HistoryHUDItem","GetItemID",ItemId),
 Api(0x0e035109,"HistoryHUDItem","IsTrinket",ItemTrinket),
 Api(0x0e03510a,"HistoryHUDItem","GetTime",ItemTime),
 Api(0x0e03510b,"HistoryHUDItem","GetHistoryItem",ItemHistory),
 Api(0x0e03510c,"HistoryHUDItem","GetRenderOffset",ItemOffset),
 Api(0x0e03510d,"HistoryHUDItem","IsVisible",ItemVisible),
};
static_assert(std::size(kApis)==14);
void RegisterClass(lua_State* L,const char* name,const char* mt) {
    luaL_newmetatable(L,mt);lua_pushstring(L,name);lua_setfield(L,-2,"__name");
    lua_pushcfunction(L,NativeClassMethodIndex);lua_setfield(L,-2,"__index");
    lua_pushcfunction(L,ReadOnly);lua_setfield(L,-2,"__newindex");
    lua_getfield(L,-1,"__methods");
    if(!lua_istable(L,-1)){lua_pop(L,1);lua_newtable(L);lua_pushvalue(L,-1);lua_setfield(L,-3,"__methods");}
    static_cast<void>(AttachRepentogonOwnerMethods(L,name));lua_pop(L,1);
    PublishNativeClass(L,name,mt);lua_pop(L,1);
}
} // namespace

void PushRepentogonHistoryHud(lua_State* L,std::uintptr_t hud) {
    if(!hud){lua_pushnil(L);return;}
    if(CurrentHud(L).hud!=hud)luaL_error(L,"HistoryHUD pointer is not the current HUD");
    auto* value=static_cast<std::uintptr_t*>(lua_newuserdata(L,sizeof(std::uintptr_t)));*value=hud;
    luaL_getmetatable(L,kHud);
    if(!lua_istable(L,-1))luaL_error(L,"HistoryHUD class is unavailable");
    lua_setmetatable(L,-2);
}
int RegisterRepentogonHistoryHudApi(lua_State* L) {
    if(!L)return 0;
    luaL_getmetatable(L,LuaRuntime::kHudMetatable);lua_getfield(L,-1,"__methods");
    if(!lua_istable(L,-1))return luaL_error(L,"HUD methods are unavailable");
    static_cast<void>(AttachRepentogonOwnerMethods(L,"HUD"));lua_pop(L,2);
    RegisterClass(L,"HistoryHUD",kHud);RegisterClass(L,"HistoryHUDItem",kItem);return 0;
}
constinit const RepentogonBatch kRepentogonHistoryHudBatch{
    .name="history-hud",.apis=kApis,.apiCount=std::size(kApis),.initialize=RegisterRepentogonHistoryHudApi};
#if !defined(__SWITCH__)
void SetRepentogonHistoryHudNativeTestBinding(RepentogonMinimapVector(*displayedSize)(void*)) noexcept {
    g_SizeHost=displayedSize;g_SizeCache={};g_LayoutBase=0;g_LayoutValid=false;
}
#endif
} // namespace isaac::runtime
