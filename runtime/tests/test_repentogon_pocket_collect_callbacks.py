"""Card and pill collection callbacks filter by pickup ID and expose both entities."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class PocketCollectCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="pocket_collect"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_PLAYER_COLLECT_CARD==1356 and ModCallbacks.MC_POST_PLAYER_COLLECT_PILL==1359)
 for id=1356,1359 do
  m:AddCallback(id,function(_,player,pickup)assert(player.Type==1 and pickup.Type==5 and pickup.SubType==21);calls=calls+1;return false end,21)
  m:AddCallback(id,function()error('wrong pickup ID')end,7)
 end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="pocket_collect"){
 entity[kEntityExistsOffset]=1;collider[kEntityExistsOffset]=1;
 const auto playerVtable=Address(module.data())+kEntityPlayerVtableOffset,pickupVtable=Address(module.data())+kEntityPickupVtableOffset;
 std::memcpy(entity,&playerVtable,sizeof(playerVtable));std::memcpy(collider,&pickupVtable,sizeof(pickupVtable));
 const std::uint32_t playerType=1,pickupType=5,subtype=21;
 std::memcpy(entity+kEntityTypeOffset,&playerType,4);std::memcpy(collider+kEntityTypeOffset,&pickupType,4);std::memcpy(collider+kEntitySubTypeOffset,&subtype,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddEntity(Address(collider));
 for(std::uint32_t id=1356;id<=1359;++id){
  const std::uint32_t variant=id<=1357?300:70;std::memcpy(collider+kEntityVariantOffset,&variant,4);
  Event event{id,EventKind::NativeBatch2,Address(entity)};event.first=21;event.nativeArguments=&args;
  const auto r=Dispatch(event);Check();
  if(id==1356||id==1358)assert(r.hasBoolean&&!r.boolean);else assert(!r.hasBoolean);
 }
 assert(Number("calls")==4);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'pocket_collect'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
