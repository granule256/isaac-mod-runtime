"""Ingredient tables chain through listeners and decode under the Lua error boundary."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_callbacks as fixture
from . import test_support


class BagCraftingCallbackTests(unittest.TestCase):
    def test_chained_tables_limit_mutation_and_cancel(self):
        script=r'''
local mod={};local player,pickup={},{};local count=0
Isaac.AddPriorityCallback(mod,1015,0,function(_,p,k,values)
 assert(p==player and k==pickup and #values==2 and values[1]==1);count=count+1
 return {8,9,10,11,12,13,14,15,16}
end,100)
Isaac.AddPriorityCallback(mod,1015,1,function(_,p,k,values)
 assert(#values==8 and values[8]==15);count=count+1;return {29,0,7}
end,100)
Isaac.AddPriorityCallback(mod,1015,2,function(_,p,k,values)
 assert(#values==1 and values[1]==29);count=count+1
end,100)
local values=Isaac.RunCallbackWithParam(1015,100,player,pickup,{1,2})
assert(#values==1 and values[1]==29 and count==3)
Isaac.AddPriorityCallback(mod,1015,0,function()return false end,101)
Isaac.AddPriorityCallback(mod,1015,1,function()error('cancel must stop')end,101)
assert(Isaac.RunCallbackWithParam(1015,101,player,pickup,{})==false)
Isaac.AddPriorityCallback(mod,1015,0,function(_,p,k,values)values[1]=5 end,102)
values=Isaac.RunCallbackWithParam(1015,102,player,pickup,{})
assert(values[1]==5)
'''
        fixture.RepentogonCallbackTests()._run_policy_driver(
            fixture.POLICY_DRIVER.replace('local outer=Isaac.RunCallbackWithParam',
                script+'\nlocal outer=Isaac.RunCallbackWithParam',1))

    def test_production_list_argument_and_strict_integer_decode(self):
        source=fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="bag_crafting"){
 script+=R"lua(
 assert(ModCallbacks.MC_TRY_ADD_TO_BAG_OF_CRAFTING==1015)
 m:AddCallback(1015,function(_,player,pickup,values)
  assert(player.Type==1 and pickup.Type==5 and pickup.Variant==100)
  assert(#values==2 and values[1]==1 and values[2]==2);calls=calls+1
  if calls==1 then return {29,15,1,2,3,4,5,6,7}
  elseif calls==2 then return false elseif calls==3 then return {} else return {1.5} end
 end,100)
 m:AddCallback(1015,function()error('wrong variant')end,101)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
        source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="bag_crafting"){
 const auto pvt=Address(module.data())+kEntityPlayerVtableOffset,ivt=Address(module.data())+kEntityPickupVtableOffset;
 std::memcpy(entity,&pvt,8);std::memcpy(collider,&ivt,8);
 entity[kEntityExistsOffset]=1;collider[kEntityExistsOffset]=1;
 const unsigned playerType=1,pickupType=5,variant=100;
 std::memcpy(entity+kEntityTypeOffset,&playerType,4);std::memcpy(collider+kEntityTypeOffset,&pickupType,4);std::memcpy(collider+kEntityVariantOffset,&variant,4);
 std::array<std::int8_t,8> values{1,2};
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddEntity(Address(collider));args.AddIntegerList(Address(values.data()),2);
 Event event{1015,EventKind::NativeBatch2,Address(entity)};event.first=100;event.nativeArguments=&args;
 auto result=Dispatch(event);Check();assert(result.hasTable&&result.craftingPickups[0]==29&&result.craftingPickups[7]==6);
 result=Dispatch(event);Check();assert(result.hasBoolean&&!result.boolean);
 result=Dispatch(event);Check();assert(result.hasTable&&result.craftingPickups[0]==0);
 result=Dispatch(event);assert(result.failed&&LuaRuntime::TakeCallbackError()&&Number("calls")==4);
 }else if(mode=="catalog"){
            assert(''',1)
        with tempfile.TemporaryDirectory() as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=source)
            r=subprocess.run([str(binary),'bag_crafting'],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
