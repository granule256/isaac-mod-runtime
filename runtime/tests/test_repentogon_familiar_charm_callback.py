"""A familiar charm veto is filtered by variant and cannot force native success."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_repentogon_callbacks as fixture
from . import test_support

class FamiliarCharmCallbackTests(unittest.TestCase):
 def test_production_lua_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace(
   'if(mode=="off"||mode=="none"){\n        script+=',
   r'''if(mode=="familiar_charm"){
    script+=R"lua(
assert(ModCallbacks.MC_PRE_FAMILIAR_CAN_CHARM==1473)
assert(ModCallbacks.MC_PRE_GET_RANDOM_ROOM_INDEX==1290)
assert(ModCallbacks.MC_PRE_USE_PILL==1065)
assert(ModCallbacks.MC_POST_ADD_TO_BAG_OF_CRAFTING==1016)
m:AddCallback(1016,function(_,player,pickup)
 assert(type(player)=='userdata' and type(pickup)=='userdata')
 bagCalls=(bagCalls or 0)+1
end,7)
m:AddCallback(1016,function() error('wrong pickup variant') end,9)
m:AddPriorityCallback(1065,-10,function() return 'invalid return' end,2)
m:AddPriorityCallback(1065,-5,function() error('wrong effect filter') end,3)
m:AddCallback(1065,function(_,effect,color,player,flags)
 assert(effect==2 and color==0x801 and player:GetPlayerType()==0 and flags==0x80000004)
 return true
end,2)
m:AddCallback(1290,function(_,selected,errorRoom,seed)
 assert(selected==17 and errorRoom==true and seed==0xfedcba98)
 return -2
end)
m:AddPriorityCallback(1473,-10,function() error('wrong familiar filter') end,9)
m:AddCallback(1473,function(_,familiar)
 assert(type(familiar)=='userdata')
 calls=calls+1
 return calls==1
end,7)
)lua";
   }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="familiar_charm"){
   const auto vt=Address(module.data())+kEntityFamiliarVtableOffset;
   std::memcpy(entity,&vt,sizeof(vt));
   const std::uint32_t type=3;
   std::memcpy(entity+kEntityTypeOffset,&type,4);
   Event e{1473,EventKind::Entity,Address(entity)};
   auto r=Dispatch(e);Check();assert(r.hasBoolean&&r.boolean);
   r=Dispatch(e);Check();assert(r.hasBoolean&&!r.boolean);
   assert(Number("calls")==2);
   NativeCallbackArguments args;args.AddInteger(17);args.AddBoolean(true);args.AddInteger(0xfedcba98U);
   Event room{1290,EventKind::NativeBatch2};room.nativeArguments=&args;
   r=Dispatch(room);Check();assert(r.hasInteger&&r.integer==-2);
   const auto playerVt=Address(module.data())+kEntityPlayerVtableOffset;
   const std::uint32_t playerType=1;
   std::memcpy(entity,&playerVt,sizeof(playerVt));
   std::memcpy(entity+kEntityTypeOffset,&playerType,4);
   NativeCallbackArguments pillArgs;pillArgs.filterByFirst=true;
   pillArgs.AddInteger(2);pillArgs.AddInteger(0x801);pillArgs.AddEntity(Address(entity));pillArgs.AddInteger(0x80000004U);
   Event pill{1065,EventKind::NativeBatch2};pill.first=2;pill.nativeArguments=&pillArgs;
   r=Dispatch(pill);Check();assert(r.hasBoolean&&r.boolean);
   NativeCallbackArguments bagArgs;bagArgs.filterByFirst=true;
   bagArgs.AddEntity(Address(entity));bagArgs.AddEntity(Address(entity));
   Event bag{1016,EventKind::NativeBatch2};bag.first=7;bag.nativeArguments=&bagArgs;
   Dispatch(bag);Check();assert(Number("bagCalls")==1);
  }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory(prefix="rgon-charm-lua-") as tmp:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(tmp),harness_source=source)
   r=subprocess.run([str(binary),"familiar_charm"],capture_output=True,text=True)
   self.assertEqual(r.returncode,0,r.stdout+r.stderr)
