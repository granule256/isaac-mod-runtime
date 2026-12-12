"""Bed callbacks use true-only cancellation and distinct filter/argument contracts."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class BedCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="bed_callbacks"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_TRIGGER_BED_SLEEP_EFFECT==1285 and ModCallbacks.MC_PRE_BED_SLEEP==1288)
 m:AddCallback(1285,function(_,player,...)assert(player.Type==1 and select('#',...)==0);calls=calls+1;return true end)
 m:AddCallback(1288,function(_,player,bed)assert(player.Type==1 and bed.Type==5 and bed.SubType==10);calls=calls+1;return true end,10)
 m:AddCallback(1288,function()error('wrong bed subtype')end,7)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="bed_callbacks"){
 entity[kEntityExistsOffset]=1;collider[kEntityExistsOffset]=1;
 const auto playerVtable=Address(module.data())+kEntityPlayerVtableOffset,pickupVtable=Address(module.data())+kEntityPickupVtableOffset;
 std::memcpy(entity,&playerVtable,sizeof(playerVtable));std::memcpy(collider,&pickupVtable,sizeof(pickupVtable));
 const std::uint32_t playerType=1,pickupType=5,subtype=10;
 std::memcpy(entity+kEntityTypeOffset,&playerType,4);std::memcpy(collider+kEntityTypeOffset,&pickupType,4);std::memcpy(collider+kEntitySubTypeOffset,&subtype,4);
 for(const auto id:{1285U,1288U}){
  NativeCallbackArguments args;args.AddEntity(Address(entity));if(id==1288){args.filterByFirst=true;args.AddEntity(Address(collider));}
  Event event{id,EventKind::NativeBatch2,Address(entity)};event.first=10;event.nativeArguments=&args;
  const auto r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean);
 }
 assert(Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'bed_callbacks'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
