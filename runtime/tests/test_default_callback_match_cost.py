"""Actual bootstrap must inline its default matcher and retain custom semantics."""
from pathlib import Path
import subprocess,tempfile,unittest
from .test_support import lua_harness_objects
ROOT=Path(__file__).resolve().parents[2]
DRIVER=r'''
#include "program/callback_bootstrap.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "lgc.h"
#include "lobject.h"
#include "lstate.h"
#include "ltable.h"
#include "lvm.h"
}
@NATIVE_RUNNER@
unsigned nativeDefaultCalls = 0;
int ObserveNativeDefault(lua_State* L) {
    ++nativeDefaultCalls;
    return RunNativeDefaultCallbacks(L);
}
int Watched(lua_State* L) {
    lua_pushboolean(L, ttistable(L->ci->func + 1) &&
        (hvalue(L->ci->func + 1)->flags & LUA_TABLE_WATCHED));
    return 1;
}
int matchref=0,iteratorref=0;unsigned calls=0,iteratorCalls=0;
void hook(lua_State*L,lua_Debug*ar){lua_getinfo(L,"f",ar);lua_rawgeti(L,LUA_REGISTRYINDEX,matchref);if(lua_rawequal(L,-1,-2))++calls;lua_pop(L,1);lua_rawgeti(L,LUA_REGISTRYINDEX,iteratorref);if(lua_rawequal(L,-1,-2))++iteratorCalls;lua_pop(L,2);}
int noop(lua_State*){return 0;}
int extension(lua_State*L){lua_pushboolean(L,lua_tointeger(L,1)==1087);return 1;}
int invoke(lua_State*L){int n=lua_gettop(L);lua_getfield(L,2,"Function");lua_getfield(L,2,"Mod");for(int i=3;i<=n;++i)lua_pushvalue(L,i);lua_call(L,n-1,1);return 1;}
int ownermatches(lua_State*L){lua_getfield(L,1,"id");lua_pushboolean(L,lua_tointeger(L,-1)==lua_tointeger(L,2));return 1;}
bool run(lua_State*L,const char*s){if(luaL_dostring(L,s)){std::fprintf(stderr,"%s",lua_tostring(L,-1));return false;}return true;}
int main(){
 auto*L=luaL_newstate();luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);luaL_requiref(L,"table",luaopen_table,1);lua_pop(L,1);
 if(!run(L,"Isaac={SetBuiltInCallbackState=function()end};CallbackPriority={DEFAULT=0};ModCallbacks={MC_PRE_MOD_UNLOAD=79};debug={getinfo=function()return{name='test'}end}"))return 1;
 if(!run(L,"defaultIterator=ipairs({})"))return 1;lua_getglobal(L,"defaultIterator");iteratorref=luaL_ref(L,LUA_REGISTRYINDEX);
 const auto&s=isaac::runtime::kPcCallbackBootstrap;if(luaL_loadbuffer(L,s,sizeof(s)-1,"@pc/callbacks.lua"))return 2;
 lua_pushcfunction(L,invoke);lua_pushcfunction(L,noop);lua_pushcfunction(L,ownermatches);
 lua_pushcfunction(L,invoke);lua_pushliteral(L,"Param");lua_pushcclosure(L,NextMatchingCallback,1);lua_pushcfunction(L,extension);
 lua_pushcfunction(L,invoke);lua_pushliteral(L,"Param");lua_pushcclosure(L,ObserveNativeDefault,2);
 if(lua_pcall(L,7,5,0))return 3;
 lua_setglobal(L,"native_run");lua_setglobal(L,"owner_run");lua_settop(L,0);
 if(!run(L,"m={id=2};for i=1,132 do Isaac.AddCallback(m,0,function()end,i<=11 and 160 or 200+i)end;expected=getmetatable(Isaac.GetCallbacks(0)).__matchParams"))return 4;
 lua_getglobal(L,"expected");matchref=luaL_ref(L,LUA_REGISTRYINDEX);lua_sethook(L,hook,LUA_MASKCALL,0);
 if(!run(L,"Isaac.RunCallbackWithParam(0,160)"))return 5;lua_sethook(L,nullptr,0,0);
 if(calls){std::fprintf(stderr,"default matcher called %u times",calls);return 6;}
 if(iteratorCalls){std::fprintf(stderr,"default iterator called %u times",iteratorCalls);return 8;}
 const char*checks=R"lua(
local values={{},{false},{true},{-1},{0},{1},{160},{'160'}}
for _,a in ipairs(values)do for _,b in ipairs(values)do
 local count=0;Isaac.GetCallbacks(3,true)[1]={Mod=m,Param=b[1],Function=function()count=count+1 end}
 Isaac.RunCallbackWithParam(3,a[1]);assert(count==(expected(a[1],b[1])and 1 or 0))
end end
local t=Isaac.GetCallbacks(4,true);local reads=0
t[1]=setmetatable({Mod=m,Function=function()return false end},{__index=function(_,k)if k=='Param'then reads=reads+1 end end})
assert(Isaac.RunCallbackWithParam(4,160)==false and reads==1)
local mt=getmetatable(t);mt.__matchParams=function()return false end
assert(Isaac.RunCallbackWithParam(4,160)==nil and reads==2);mt.__matchParams=expected
local err={};setmetatable(t[1],{__index=function(_,k)if k=='Param'then error(err)end end})
assert(owner_run(4,nil,1)==nil);local ok,e=pcall(owner_run,4,nil,2);assert(not ok and e==err)
local list=Isaac.GetCallbacks(5,true);local count=0
list[1]={Mod=m,Function=function()list[2].Param=160;list[2].Function=function()count=count+7 end end}
list[2]={Mod=m,Param=200,Function=function()count=count+1 end};Isaac.RunCallbackWithParam(5,160);assert(count==7)
local sequence='';local custom=Isaac.GetCallbacks(6,true)
for i=1,3 do local label=i;custom[i]={Mod=m,Function=function()sequence=sequence..label end}end
local originalIpairs=ipairs;local setups,steps=0,0
ipairs=function(t) setups=setups+1;return function(state,index)
 steps=steps+1;index=index+2;if state[index] then return index,state[index]end
end,t,-1 end
Isaac.RunCallback(6);assert(sequence=='13' and setups==1 and steps==3)
sequence='';ipairs=function(t)setups=setups+1;return originalIpairs(t)end
Isaac.RunCallback(6);assert(sequence=='123' and setups==2);ipairs=originalIpairs
custom[2]=nil;sequence='';Isaac.RunCallback(6);assert(sequence=='1')
setmetatable(custom,{__matchParams=expected,__index=function(_,key)
 if key==2 then return {Mod=m,Function=function()sequence=sequence..'X'end}end
end})
sequence='';Isaac.RunCallback(6);assert(sequence=='1X3')
sequence='';native_run(6,0);assert(sequence=='1X3' and not watched(custom))
setmetatable(custom,{__matchParams=expected})

local entries=Isaac.GetCallbacks(13,true)
local visits=''
entries[1]={Mod=m,Param=7,Function=function() error('wrong filter') end}
entries[2]={Mod=m,Param=1,Function=function(self,a,b,c)
 assert(self==m and a==42 and b==nil and c==false)
 visits=visits..'A';entries[3].Param=1
end}
entries[3]={Mod=m,Param=0,Function=function() visits=visits..'B';return false end}
entries[4]={Mod=m,Param=1,Function=function() error('did not stop') end}
assert(native_run(13,1,42,nil,false)==false and visits=='AB')
entries[1]=setmetatable({Mod=m,Function=function() return 23 end},{__index=function(_,key)
 assert(key=='Param');collectgarbage('collect');return 1
end})
assert(native_run(13,1)==23)
local post=Isaac.GetCallbacks(1,true)
post[1]={Mod=m,Param=999,Function=function(self, ...)
 assert(self==m and select('#',...)==0);return 29
end}
assert(native_run(1,nil)==29)
local nativeMeta=getmetatable(entries)
local defaultMatch=nativeMeta.__matchParams
nativeMeta.__matchParams=function()return false end
assert(native_run(13,1)==nil)
nativeMeta.__matchParams=defaultMatch
ipairs=function(t) return function() end,t,0 end
assert(native_run(13,1)==nil)
ipairs=originalIpairs
for _,id in ipairs({0,6,30,31,32,40,41,44,55,56,67}) do
 local list=Isaac.GetCallbacks(id,true)
 for i=#list,1,-1 do list[i]=nil end
 local order=''
 list[1]={Mod=m,Param=9,Function=function() error('wrong filter') end}
 list[2]={Mod=m,Param=0,Function=function(self,a,b,c)
  assert(self==m and a==42 and b==nil and c==false)
  order=order..'A';list[3].Param=0
 end}
 list[3]={Mod=m,Param=9,Function=function() order=order..'B';return false end}
 list[4]={Mod=m,Param=0,Function=function() error('did not stop') end}
 assert(native_run(id,0,42,nil,false)==false and order=='AB')
 assert(watched(list), 'combat callback list was not cached for '..id)
 list[1]=nil;list[2]=nil;list[3]=nil;list[4]=nil
 local actual, inside='',false
 list[1]={Mod=m,Param=-1,Function=function()
  if inside then actual=actual..'N';return end
  actual=actual..'O';inside=true
  assert(native_run(id,4)==nil)
  inside=false
 end}
 list[2]={Mod=m,Param=4,Function=function()actual=actual..'X'end}
 list[3]={Mod=m,Param=0,Function=function()actual=actual..'B'end}
 assert(native_run(id,0)==nil and actual=='ONXB',actual)
 local meta=getmetatable(list)
 meta.__matchParams=function()return false end
 assert(native_run(id,0)==nil)
 meta.__matchParams=defaultMatch
end
local removed=Isaac.GetCallbacks(67)
local hits=0
for i=1,390 do
 removed[i]={Mod=m,Param=i%13==0 and 1000 or 9,Function=function()hits=hits+1 end}
end
assert(native_run(67,1000)==nil and hits==30 and watched(removed[390]))
removed[390].Param=9
assert(native_run(67,1000)==nil and hits==59)
assert(native_run(67,9)==nil and hits==420) -- More matches than the cache holds.
local spawn=Isaac.GetCallbacks(24,true)
local replacement={9,0,0,123}
spawn[1]={Mod=m,Function=function(_,t,v,s,p,vel,owner,seed)
 assert(t==9 and v==1 and s==0 and p==42 and vel==43 and owner==nil and seed==123)
 return replacement
end}
assert(native_run(24,nil,9,1,0,42,43,nil,123)==replacement)
local render=Isaac.GetCallbacks(1087,true)
local initial=setmetatable({X=1,Y=2},{__add=function(a,b)return {X=a.X+b.X,Y=a.Y+b.Y}end})
local function stale()error('removed listener')end
local seen=''
render[1]={Mod=m,Param=9,Function=function()error('wrong variant')end}
render[2]={Mod=m,Param=12,Function=function(_,entity,offset)
 assert(entity==42 and offset==initial)
 Isaac.RemoveCallback(m,1087,stale)
 seen=seen..'A';return {X=3,Y=5}
end}
render[3]={Mod=m,Param=12,Function=stale}
render[4]={Mod=m,Function=function(_,entity,offset)
 assert(entity==42 and offset.X==4 and offset.Y==7)
 seen=seen..'B';return false
end}
render[5]={Mod=m,Function=function()error('ignored cancellation')end}
assert(native_run(1087,12,42,initial)==false and seen=='AB')
)lua";
 g_EffectMatchVm=G(L);
 lua_pushcfunction(L,Watched);lua_setglobal(L,"watched");
 const unsigned nativeBefore=nativeDefaultCalls;
 if(!run(L,checks))return 7;
 if(nativeDefaultCalls-nativeBefore!=41) {
  std::fprintf(stderr,"expected 41 native calls after setup, got %u",
               nativeDefaultCalls-nativeBefore);
  return 9;
 }
 lua_close(L);return 0;
}
'''
class DefaultCallbackMatchTests(unittest.TestCase):
 def test_default_match_cost_and_shared_custom_match_behavior(self):
  with tempfile.TemporaryDirectory(prefix='callback-matcher-')as tmp:
   p=Path(tmp)
   cpp=p/'matcher.cpp'
   source=(ROOT/'runtime/src/interfaces/lua/callback_table_api.cpp').read_text()
   start=source.index('int NextMatchingCallbackGeneric(')
   end=source.index('}\nbool BuiltinCallbackEnabled',start)
   cpp.write_text(DRIVER.replace('@NATIVE_RUNNER@',source[start:end]))
   objects=lua_harness_objects(ROOT/'runtime/source',p)
   r=subprocess.run(['c++','-std=c++17','-I'+str(ROOT/'runtime/source'),'-I'+str(ROOT/'runtime/source/third_party/lua-5.3.3/src'),str(cpp),*[str(x)for x in objects],'-o',str(p/'matcher')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'matcher')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
