"""Grid hurt listeners chain damage and preserve PC cancellation and post semantics."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_repentogon_callbacks as fixture
from . import test_support


class GridHurtCallbackTests(unittest.TestCase):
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
