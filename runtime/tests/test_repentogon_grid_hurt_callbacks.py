"""Grid hurt listeners chain damage and preserve PC cancellation and post semantics."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from . import test_repentogon_callbacks as fixture
from . import test_support


class GridHurtCallbackTests(unittest.TestCase):
    def test_retained_source_does_not_follow_recycled_actor_address(self):
        driver = '#include "interfaces/lua/entity_lifetime.hpp"\n#include "interfaces/lua/entity_ref_api.hpp"\n#include "interfaces/lua/isaac_api.hpp"\n' + fixture.RUNTIME_DRIVER
        driver = driver.replace('static void Extensions(lua_State* state) noexcept {', r'''
static int RecycleGridSource(lua_State* state) {
 RetireEntityLifetime(Address(entity));
 const unsigned variant=99;std::memcpy(entity+kEntityVariantOffset,&variant,4);
 PushEntityCallbackArgument(state,Address(entity));lua_setglobal(state,"replacement");return 0;
}
static int GridNativeActorCleared(lua_State* state) {
 const auto* ref=static_cast<const unsigned char*>(EntityRefBufferAt(state,1));assert(ref);
 std::uintptr_t actor{};std::memcpy(&actor,ref+0x28,8);
 lua_pushboolean(state,actor==0);return 1;
}
static void Extensions(lua_State* state) noexcept {
 lua_pushcfunction(state,RecycleGridSource);lua_setglobal(state,"_recycleGridSource");
 lua_pushcfunction(state,GridNativeActorCleared);lua_setglobal(state,"_gridNativeActorCleared");
''', 1)
        driver = driver.replace('if(mode=="off"||mode=="none"){\n        script+=', r'''if(mode=="grid_source_lifetime"){
 script+=R"lua(
 m:AddCallback(1017,function(_,g,damage,source)
  assert(source.Type==2 and source.Variant==7 and source.Entity~=nil)
  retained=source;constructed=EntityRef(source.Entity)
  originalConstructorType=constructed.Type
 end,14)
 m:AddCallback(1018,function(_,g,damage,source)
  _recycleGridSource();collectgarbage('collect')
  assert(replacement.Variant==99)
  -- Validate native conversion before any getter can clear this second ref.
  assert(_gridNativeActorCleared(source),'native converter retained a retired actor')
  -- These distinct refs have not passed through native conversion.
  assert(retained.Entity==nil,'retained source retargeted a recycled actor')
  assert(constructed.Entity==nil,'constructed ref retargeted a recycled actor')
  assert(retained.Type==2 and retained.Variant==7 and retained.Position.X==12)
  assert(constructed.Type==originalConstructorType)
  local fresh=EntityRef(replacement);assert(fresh.Entity~=nil and fresh.Variant==99)
  assert(EntityRef().Entity==nil and EntityRef(nil).Entity==nil)
  calls=calls+1
 end,14)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''', 1)
        driver = driver.replace('if(mode=="catalog"){\n            assert(', r'''if(mode=="grid_source_lifetime"){
 const unsigned type=14;std::memcpy(grid+kGridEntityTypeOffset,&type,4);
 const auto vtable=Address(module.data())+kEntityNpcVtableOffset;std::memcpy(entity,&vtable,8);
 alignas(16) unsigned char ref[0x30]{};
 const unsigned fields[]={2,7,1,3};std::memcpy(ref,fields,sizeof(fields));
 const float position[]={12,34};std::memcpy(ref+0x10,position,8);
 const auto ptr=Address(entity);std::memcpy(ref+0x28,&ptr,8);
 Event event{1017,EventKind::Grid,Address(grid)};event.second=4;event.collider=Address(ref);
 Dispatch(event);Check();event.id=1018;Dispatch(event);Check();assert(Number("calls")==1);
 std::uintptr_t originalActor{};std::memcpy(&originalActor,ref+0x28,8);assert(originalActor==ptr);
 }else if(mode=="catalog"){
            assert(''', 1)
        with tempfile.TemporaryDirectory() as folder:
            binary = test_support.build_lua_harness(
                source_root=fixture.SOURCE, workdir=Path(folder), harness_source=driver)
            result = subprocess.run([str(binary), 'grid_source_lifetime'], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_damage_chain_filter_cancellation_and_post_traversal(self):
        script = r'''
local mod,grid,source={},{},{}
local calls=0
Isaac.AddPriorityCallback(mod,1017,0,function(_,g,damage,s)
 assert(g==grid and damage==4 and s==source);calls=calls+1;return 7
end,14)
Isaac.AddPriorityCallback(mod,1017,1,function(_,g,damage,s)
 assert(g==grid and damage==7 and s==source);calls=calls+1;return -2
end,14)
Isaac.AddPriorityCallback(mod,1017,2,function(_,g,damage,s)
 assert(g==grid and damage==-2 and s==source);calls=calls+1;return true
end,14)
Isaac.AddPriorityCallback(mod,1017,3,function(_,g,damage,s)
 assert(damage==-2);calls=calls+1
end,14)
Isaac.AddPriorityCallback(mod,1017,4,function()error('wrong grid type')end,12)
assert(Isaac.RunCallbackWithParam(1017,14,grid,4,source)==-2 and calls==4)
Isaac.AddPriorityCallback(mod,1017,5,function(_,g,damage) return damage+5 end,14)
assert(Isaac.RunCallbackWithParam(1017,14,grid,4,source)==3 and calls==8)
Isaac.AddPriorityCallback(mod,1017,6,function()return false end,14)
Isaac.AddPriorityCallback(mod,1017,7,function()error('cancel must stop')end,14)
assert(Isaac.RunCallbackWithParam(1017,14,grid,4,source)==false and calls==12)
Isaac.AddPriorityCallback(mod,1018,0,function()calls=calls+1;return false end,14)
Isaac.AddPriorityCallback(mod,1018,1,function()calls=calls+1;return 99 end,14)
assert(Isaac.RunCallbackWithParam(1018,14,grid,4,source)==nil and calls==14)
-- Authored array iterators take the same chaining path.
local callbacks=Isaac.GetCallbacks(1017)
local mt=getmetatable(callbacks)
local previous=mt.__ipairs
mt.__ipairs=function(t)
 return function(t,i)i=i+1;if t[i] then return i,t[i] end end,t,0
end
assert(Isaac.RunCallbackWithParam(1017,14,grid,4,source)==false and calls==18)
mt.__ipairs=previous
'''
        driver = fixture.POLICY_DRIVER.replace(
            'local outer=Isaac.RunCallbackWithParam',
            script + '\nlocal outer=Isaac.RunCallbackWithParam', 1)
        fixture.RepentogonCallbackTests()._run_policy_driver(driver)

    def test_native_nonempty_source_reaches_actual_dispatch(self):
        driver = fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=', r'''if(mode=="grid_source"){
 script+=R"lua(
 m:AddCallback(1017,function(_,g,damage,source)
  assert(g:GetType()==14 and damage==4)
  assert(source~=nil, 'native grid source was dropped')
  assert(source.Type==2 and source.Variant==7 and source.SpawnerType==1)
  assert(source.SpawnerVariant==3 and source.Position.X==12 and source.Position.Y==34)
  assert(source.IsFriendly and source.IsCharmed and source.Entity~=nil)
  calls=calls+1;return 8
 end,14)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''', 1)
        driver = driver.replace('if(mode=="catalog"){\n            assert(', r'''if(mode=="grid_source"){
 const unsigned type=14;std::memcpy(grid+kGridEntityTypeOffset,&type,4);
 alignas(16) unsigned char ref[0x30]{};
 const unsigned fields[]={2,7,1,3};std::memcpy(ref,fields,sizeof(fields));
 const float position[]={12,34};std::memcpy(ref+0x10,position,8);
 const unsigned flags=3;std::memcpy(ref+0x20,&flags,4);
 const auto ptr=Address(entity);std::memcpy(ref+0x28,&ptr,8);
 Event event{1017,EventKind::Grid,Address(grid)};event.second=4;event.collider=Address(ref);
 const auto result=Dispatch(event);Check();assert(Number("calls")==1);
 assert(result.hasInteger&&result.integer==8);
 }else if(mode=="catalog"){
            assert(''', 1)
        with tempfile.TemporaryDirectory() as folder:
            # Shared integration belongs to the main agent. Compile the exact
            # proposed dispatch hunk in an isolated TU until it is integrated.
            runtime = fixture.SOURCE / 'lua_runtime.cpp'
            source = runtime.read_text()
            old = """                // Switch Hurt(int) has no EntityRef argument. The pinned PC
                // LuaCaller maps a null source pointer to nil, not EntityRef().
                invoker.arguments.AddNil();"""
            if old in source:
                source = source.replace(old, '                AddGridHurtSourceArgument(invoker.arguments,event.collider);', 1)
                source = '#include "interfaces/lua/grid_hurt_source_argument.hpp"\n' + source
            else:
                self.assertIn('AddGridHurtSourceArgument(invoker.arguments,event.collider);', source)
            unit = Path(folder) / 'grid-dispatch.cpp'
            unit.write_text(source)
            inputs = test_support.layered_lua_runtime_sources(fixture.SOURCE)
            inputs = [unit if path == runtime else path for path in inputs]
            with patch.object(test_support, 'layered_lua_runtime_sources', return_value=inputs):
                binary = test_support.build_lua_harness(
                    source_root=fixture.SOURCE, workdir=Path(folder), harness_source=driver)
            result = subprocess.run([str(binary), 'grid_source'], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_real_grid_arguments_strict_returns_and_listener_errors(self):
        driver = fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=', r'''if(mode=="grid_hurt"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_GRID_HURT==1017 and ModCallbacks.MC_POST_GRID_HURT==1018)
 local count=0
 m:AddCallback(1017,function(_,g,damage,source,...)
  assert(g:GetType()==14 and damage==4 and source==nil and select('#',...)==0)
  count=count+1
  if count==1 then return 7 elseif count==2 then return -2 elseif count==3 then return false
  elseif count==4 then return 1.0 elseif count==5 then return '8'
  elseif count==6 then error('isolated grid hurt listener') else return true end
 end,14)
 m:AddCallback(1017,function(_,g,damage,source)
  calls=calls+1
  if count==1 then assert(damage==7) elseif count==2 then assert(damage==-2)
  else assert(damage==4) end
 end,14)
 m:AddCallback(1017,function()error('wrong grid filter')end,12)
 m:AddCallback(1018,function(_,g,damage,source)
  assert(g:GetType()==14 and damage==9 and source==nil);calls=calls+1;return false
 end,14)
 m:AddCallback(1018,function()calls=calls+1;error('isolated post grid listener')end,14)
 m:AddCallback(1018,function()calls=calls+1 end,14)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''', 1)
        driver = driver.replace('if(mode=="catalog"){\n            assert(', r'''if(mode=="grid_hurt"){
 const unsigned hurtGridType=14;std::memcpy(grid+kGridEntityTypeOffset,&hurtGridType,4);
 Event event{1017,EventKind::Grid,Address(grid)};event.second=4;
 for(unsigned i=0;i<7;++i){
  const auto result=Dispatch(event);
  if(i==0){Check();assert(result.hasInteger&&result.integer==7);}
  else if(i==2){Check();assert(result.hasBoolean&&!result.boolean);}
  else {if(i>=3&&i<=5)assert(LuaRuntime::TakeCallbackError());else Check();
   assert(!result.failed&&result.hasInteger&&result.integer==(i==1?-2:4));}
 }
 assert(Number("calls")==6);
 event.id=1018;event.second=9;Dispatch(event);
 assert(LuaRuntime::TakeCallbackError()&&Number("calls")==9);
 }else if(mode=="catalog"){
            assert(''', 1)
        with tempfile.TemporaryDirectory() as folder:
            binary = test_support.build_lua_harness(
                source_root=fixture.SOURCE, workdir=Path(folder), harness_source=driver)
            result = subprocess.run([str(binary), 'grid_hurt'], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
