"""Removal/drop callbacks use item filters and real player/pickup userdata."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_repentogon_callbacks as fixture
from . import test_support


class PocketRemovalCallbackTests(unittest.TestCase):
    def test_native_shapes_filters_and_pc_listener_termination(self):
        driver = fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=', r'''if(mode=="pocket_removal"){
 script+=R"lua(
 assert(ModCallbacks.MC_POST_PLAYER_REMOVE_CARD==1354 and ModCallbacks.MC_POST_PLAYER_REMOVE_PILL==1355)
 assert(ModCallbacks.MC_POST_PLAYER_DROP_CARD==1360 and ModCallbacks.MC_POST_PLAYER_DROP_PILL==1361)
 m:AddCallback(1354,function(_,player,id,slot,...)
  assert(player.Type==1 and id==17 and slot==2 and select('#',...)==0);calls=calls+1;return false
 end,17)
 m:AddCallback(1354,function()error('first nonnil must stop this listener chain')end,17)
 m:AddCallback(1355,function(_,player,id,slot)
  assert(player.Type==1 and id==23 and slot==0);calls=calls+1
 end,23)
 m:AddCallback(1355,function()calls=calls+1 end,23)
 m:AddCallback(1360,function(_,player,pickup,slot,...)
  assert(player.Type==1 and pickup.Type==5 and pickup.Variant==300 and pickup.SubType==61 and slot==2 and select('#',...)==0)
  calls=calls+1
 end,61)
 m:AddCallback(1361,function(_,player,pickup,slot)
  assert(player.Type==1 and pickup.Type==5 and pickup.Variant==70 and pickup.SubType==99 and slot==0);calls=calls+1
 end,99)
 for _,id in ipairs({1354,1355,1360,1361}) do m:AddCallback(id,function()error('wrong item filter')end,1000) end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''', 1)
        driver = driver.replace('if(mode=="catalog"){\n            assert(', r'''if(mode=="pocket_removal"){
 const auto pv=Address(module.data())+kEntityPlayerVtableOffset,iv=Address(module.data())+kEntityPickupVtableOffset;
 std::memcpy(entity,&pv,8);std::memcpy(collider,&iv,8);entity[kEntityExistsOffset]=collider[kEntityExistsOffset]=1;
 const unsigned playerType=1,pickupType=5;unsigned variant=300,subtype=61;
 std::memcpy(entity+kEntityTypeOffset,&playerType,4);std::memcpy(collider+kEntityTypeOffset,&pickupType,4);
 auto dispatch=[&](unsigned id,int filter,bool pickup,int slot){
  NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));
  if(pickup){std::memcpy(collider+kEntityVariantOffset,&variant,4);std::memcpy(collider+kEntitySubTypeOffset,&subtype,4);args.AddEntity(Address(collider));}
  else args.AddInteger(filter);
  args.AddInteger(slot);Event event{id,EventKind::NativeBatch2,Address(entity)};event.first=filter;event.nativeArguments=&args;
  const auto r=Dispatch(event);Check();return r;
 };
 const auto removed=dispatch(1354,17,false,2);assert(!removed.failed&&Number("calls")==1);
 dispatch(1360,61,true,2);assert(Number("calls")==2);
 dispatch(1355,23,false,0);assert(Number("calls")==4);
 variant=70;subtype=99;dispatch(1361,99,true,0);assert(Number("calls")==5);
 }else if(mode=="catalog"){
            assert(''', 1)
        with tempfile.TemporaryDirectory() as folder:
            binary = test_support.build_lua_harness(
                source_root=fixture.SOURCE, workdir=Path(folder), harness_source=driver)
            result = subprocess.run([str(binary), 'pocket_removal'], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
