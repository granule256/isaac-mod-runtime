"""HistoryHUD userdata uses native cached items and the pinned PC geometry."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_support

ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/'runtime/source'
LUA=ROOT/'runtime/src/interfaces/lua'

DRIVER=r'''
#include "interfaces/lua/repentogon_historyhud_api.hpp"
#include "interfaces/lua/repentogon_history_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/class_metadata.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "lua_runtime.hpp"
#include "lua_object_handles.hpp"
#include "runtime_constants.hpp"
extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}
#include <cassert>
#include <cstdarg>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

using namespace isaac::runtime;
static std::uintptr_t moduleBase,gameObject,gameSlot;
static bool onThread=true;
static std::vector<unsigned char> game,manager;
static std::uintptr_t player0=0x12345678;
static unsigned mapCalls;
static float mapY=40;
template<class T>static void Put(std::vector<unsigned char>& b,std::size_t at,T value){
 assert(at+sizeof(T)<=b.size());std::memcpy(b.data()+at,&value,sizeof(value));
}
static RepentogonMinimapVector MapSize(void* map){
 assert(map==game.data()+0x24ee70);++mapCalls;return {50,mapY};
}
namespace LuaRuntime {
std::uintptr_t EngineModuleBase()noexcept{return moduleBase;}
std::uintptr_t GameOwnerSlot()noexcept{return reinterpret_cast<std::uintptr_t>(&gameSlot);}
bool IsOnGameThread()noexcept{return onThread;}
int ReportAndRecordLuaError(lua_State* L,const char* format,...){
 va_list args;va_start(args,format);lua_pushvfstring(L,format,args);va_end(args);return lua_error(L);
}
}
namespace isaac::runtime {
std::size_t AttachRepentogonOwnerMethods(lua_State* L,const char* owner){
 std::size_t count=0;
 for(auto* batch:{&kRepentogonHistoryBatch,&kRepentogonHistoryHudBatch})
  for(std::size_t i=0;i<batch->apiCount;++i){const auto& a=batch->apis[i];
   if(!std::strcmp(a.descriptor.owner,owner)){
    lua_pushcfunction(L,a.handler);lua_setfield(L,-2,a.descriptor.name);++count;
   }
  }
 return count;
}
LuaRuntime::EntityLifetimeToken* PushEntityLifetimeToken(lua_State* L,std::uintptr_t entity){
 auto* t=static_cast<LuaRuntime::EntityLifetimeToken*>(lua_newuserdata(L,sizeof(LuaRuntime::EntityLifetimeToken)));
 *t={};t->entity=entity;t->alive=true;return t;
}
bool EntityLifetimeAlive(const LuaRuntime::EntityLifetimeToken* t)noexcept{return t&&t->alive;}
std::uintptr_t ResolveEngineReceiver(lua_State*,FieldReceipt,int){return player0;}
bool IsLiveEntityPointer(std::uintptr_t p)noexcept{return p==player0;}
void PushEntityCallbackArgument(lua_State* L,std::uintptr_t p)noexcept{lua_pushlightuserdata(L,reinterpret_cast<void*>(p));}
void PushLuaVector(lua_State* L,float x,float y){
 auto* v=static_cast<float*>(lua_newuserdata(L,2*sizeof(float)));v[0]=x;v[1]=y;
 luaL_setmetatable(L,"TestVector");
}
}
static void Run(lua_State* L,const char* text){
 if(luaL_dostring(L,text)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(L,-1));std::abort();}
 assert(lua_gettop(L)==0);
}
static int VectorIndex(lua_State* L){
 const auto* v=static_cast<float*>(luaL_checkudata(L,1,"TestVector"));
 const auto* key=luaL_checkstring(L,2);lua_pushnumber(L,!std::strcmp(key,"X")?v[0]:v[1]);return 1;
}
static void EmptyClass(lua_State* L,const char* name){
 luaL_newmetatable(L,name);lua_newtable(L);lua_setfield(L,-2,"__methods");
 lua_pushcfunction(L,NativeClassMethodIndex);lua_setfield(L,-2,"__index");lua_pop(L,1);
}
int main(int argc,char**argv){
 assert(argc==2);std::ifstream file(argv[1],std::ios::binary);
 std::vector<unsigned char> module((std::istreambuf_iterator<char>(file)),{});
 assert(module.size()>0xaac658+8);
 game.resize(0x24ee70+0xb40);manager.resize(0x36520);
 moduleBase=reinterpret_cast<std::uintptr_t>(module.data());
 gameObject=reinterpret_cast<std::uintptr_t>(game.data());gameSlot=reinterpret_cast<std::uintptr_t>(&gameObject);
 std::uintptr_t managerObject=reinterpret_cast<std::uintptr_t>(manager.data());
 float width=480,height=270;
 Put(module,kGameManagerGlobalSlotOffset,reinterpret_cast<std::uintptr_t>(&managerObject));
 Put(module,kIsaacScreenWidthSlotOffset,reinterpret_cast<std::uintptr_t>(&width));
 Put(module,kIsaacScreenHeightSlotOffset,reinterpret_cast<std::uintptr_t>(&height));
 Put(manager,0x36510,1);Put(manager,0x36514,0.5f);
 const auto relative=kGameHudObjectOffset+0xc5c68;
 const auto hud=gameObject+relative;
 std::vector<unsigned char> items(14*0x38);
 for(int i=0;i<14;++i){
  RepentogonHistoryItemValue value{i?i*10:-5,static_cast<std::uint8_t>(i==2||i==3||i==12),{},
      i==2||i==3?0x8003:i==12?0x8004:100+i,1,2,3,4};
  Put(items,i*0x38+0x18,value);
 }
 Put(game,relative,player0);
 const auto begin=reinterpret_cast<std::uintptr_t>(items.data());
 Put(game,relative+0x10,begin);Put(game,relative+0x18,begin+items.size());Put(game,relative+0x20,begin+items.size());
 SetRepentogonHistoryHudNativeTestBinding(MapSize);
 auto* L=luaL_newstate();luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);
 luaL_requiref(L,"string",luaopen_string,1);lua_pop(L,1);
 EmptyClass(L,LuaRuntime::kEntityPlayerMetatable);EmptyClass(L,LuaRuntime::kHudMetatable);
 luaL_newmetatable(L,"TestVector");lua_pushcfunction(L,VectorIndex);lua_setfield(L,-2,"__index");lua_pop(L,1);
 RegisterRepentogonHistoryApi(L);RegisterRepentogonHistoryHudApi(L);
 assert(kRepentogonHistoryHudBatch.apiCount==14);
 lua_newuserdata(L,sizeof(LuaRuntime::HudHandle));luaL_setmetatable(L,LuaRuntime::kHudMetatable);lua_setglobal(L,"hud");
 PushRepentogonHistoryHud(L,hud);lua_setglobal(L,"callbackHud");
 Run(L,R"lua(
 h=hud:GetHistoryHUD()
 assert(type(h)=='userdata' and getmetatable(h).__type=='HistoryHUD')
 assert(getmetatable(HistoryHUD).__class==getmetatable(h))
 assert(type(h.GetPlayer)=='function' and type(h.GetTrinketOffsets)=='function')
 assert(h:GetPlayer(0)~=nil and h:GetPlayer(1)==nil)
 assert(#h:GetItems(1,true)==0)
 assert(not pcall(function()h:GetItems(-1)end) and not pcall(function()h:GetPlayer(2)end))
 local p=h:GetPosition();assert(p.X==405 and p.Y==65)
 assert(callbackHud:GetPosition().X==p.X)
 all=h:GetItems(0,true);local visible=h:GetItems(0)
 assert(#all==14 and #visible==10)
 assert(getmetatable(all[1]).__type=='HistoryHUDItem')
 assert(all[1]:GetTime()==-5 and all[1]:GetItemID()==100 and not all[1]:IsTrinket())
 assert(all[3]:GetItemID()==0x8003 and all[3]:IsTrinket())
 local old=all[1]:GetHistoryItem()
 assert(getmetatable(old).__type=='HistoryItem' and old:GetItemID()==100 and old:GetTime()==-5)
 assert(old:GetLevelStage()==1 and old:GetStageType()==2 and old:GetRoomType()==3 and old:GetItemPoolType()==4)
 assert(#h:GetCollectibles(0)==8 and #h:GetTrinkets(0)==2 and #h:GetTrinkets(0,nil,true)==3)
 assert(#h:GetCollectibles(0,110)==0 and #h:GetCollectibles(0,110,true)==1)
 assert(#h:GetCollectibles(0,{100,101,'skip',100.0})==2)
 assert(#h:GetCollectibles(0,{100.0})==8)
 assert(#h:GetTrinkets(0,0x8003)==2 and #h:GetTrinkets(0,{0x8003})==2)
 assert(#h:GetTrinkets(0,{})==2)
 assert(#h:GetItems(0,1)==14 and #h:GetItems(0,0)==14)
 assert(#h:GetItems(0,{})==14)
 assert(#h:GetItems(0,nil)==10 and #h:GetItems(0,false)==10)
 local o=all[10]:GetRenderOffset();assert(o.X==32 and o.Y==128)
 assert(all[10]:IsVisible() and not all[11]:IsVisible())
 assert(not pcall(function() h.anything=1 end))
 )lua");
 const auto previousCalls=mapCalls;
 Run(L,"local o=h:GetCollectibleOffsets(0,{100,109});assert(#o==2 and o[2].X==32 and o[2].Y==128)");
 assert(mapCalls==previousCalls+1); // Geometry once per request, never per item.
 Put(game,relative+0x28,player0);
 Put(game,relative+0x38,begin);Put(game,relative+0x40,begin+items.size());Put(game,relative+0x48,begin+items.size());
 Run(L,"local o=all[10]:GetRenderOffset();assert(o.X==-2 and o.Y==288);assert(not all[10]:IsVisible())");
 Run(L,"local a=h:GetItems(1,true);assert(#a==14 and a[1]:GetRenderOffset().X==31)");
 Put(manager,0x36510,2);
 Run(L,"local o=all[10]:GetRenderOffset();assert(o.X==14 and o.Y==64);assert(all[14]:IsVisible())");
 mapY=80;Run(L,"assert(h:GetPosition().Y==105)");
 Put(items,0x18+8,777);Run(L,"assert(all[1]:GetItemID()==100 and h:GetItems(0,true)[1]:GetItemID()==777)");
 Put(game,relative+0x18,begin+1);
 Run(L,"assert(not pcall(function()h:GetItems(0,true)end))");Put(game,relative+0x18,begin+items.size());
 onThread=false;Run(L,"assert(not pcall(function()h:GetPlayer(0)end));assert(all[1]:GetItemID()==100)");onThread=true;
 gameObject=0;Run(L,"assert(not pcall(function()h:GetPosition()end));assert(all[1]:GetTime()==-5 and all[1]:GetHistoryItem():GetItemID()==100)");gameObject=reinterpret_cast<std::uintptr_t>(game.data());
 module[0x41a9cc]^=1;SetRepentogonHistoryHudNativeTestBinding(MapSize);
 Run(L,"local ok,e=pcall(function()h:GetPosition()end);assert(not ok and tostring(e):find('guard'))");module[0x41a9cc]^=1;
 module[0x3ac95c]^=1;SetRepentogonHistoryHudNativeTestBinding(MapSize);
 Run(L,"assert(not pcall(function()h:GetPlayer(0)end))");
 lua_close(L);
}
'''


class HistoryHudApiTests(unittest.TestCase):
    def test_native_userdata_family(self):
        self.assertTrue((LUA/'repentogon_historyhud_api.cpp').exists(),
                        'HistoryHUD production userdata is missing')
        nro = test_support.original_nro()
        with tempfile.TemporaryDirectory(prefix='historyhud-api-') as folder:
            work=test_support.prepare_harness_directory(Path(folder))
            driver=work/'driver.cpp';driver.write_text(DRIVER)
            lua=SOURCE/test_support.LUA_SOURCE_RELATIVE
            includes=(str(work/'compatibility'),str(SOURCE),str(ROOT/'runtime/src'),str(lua))
            flags=test_support.HARNESS_COMPILE_FLAGS
            objects=[test_support.cached_compile(p,tool='c++',flags=flags,includes=includes,
                     header_fingerprint=test_support.runtime_header_fingerprint(SOURCE)) for p in
                     (driver,LUA/'repentogon_historyhud_api.cpp',LUA/'repentogon_history_api.cpp',LUA/'api100_native.cpp')]
            objects+=test_support.lua_harness_objects(SOURCE,work)
            binary=work/'test'
            result=subprocess.run(['c++',*flags,*map(str,objects),'-lm','-o',str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            result=subprocess.run([str(binary),str(nro)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
