"""All six entity grid callback pairs expose PC filters and pre return domains."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class EntityGridCallbackTests(unittest.TestCase):
 def test_all_pairs_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="entity_grid"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_TEAR_GRID_COLLISION==1173 and ModCallbacks.MC_NPC_GRID_COLLISION==1184)
 local types={2,3,4,5,9,20}
 for id=1173,1184 do
  local typ=types[math.floor((id-1173)/2)+1];local filter=id>=1183 and 20 or 7
  m:AddCallback(id,function(_,entity,index,grid)assert(entity.Type==typ and index==32 and grid==nil);calls=calls+1;return true end,filter)
  m:AddCallback(id,function()error('wrong grid collision filter')end,99)
 end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="entity_grid"){
 const std::uint32_t types[]={2,3,4,5,9,20};
 const std::uintptr_t vtables[]={kEntityTearVtableOffset,kEntityFamiliarVtableOffset,kEntityBombVtableOffset,kEntityPickupVtableOffset,kEntityProjectileVtableOffset,kEntityNpcVtableOffset};
 for(unsigned i=0;i<6;++i){
  entity[kEntityExistsOffset]=1;const auto vtable=Address(module.data())+vtables[i];std::memcpy(entity,&vtable,sizeof(vtable));
  const auto type=types[i];const std::uint32_t variant=7;std::memcpy(entity+kEntityTypeOffset,&type,4);std::memcpy(entity+kEntityVariantOffset,&variant,4);
  Event event{1173+i*2,EventKind::PlayerGridCollision,Address(entity)};event.first=i==5?20:7;event.second=32;
  auto r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean);
  ++event.id;r=Dispatch(event);Check();assert(!r.hasBoolean&&Number("calls")==2*(i+1));
 }
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'entity_grid'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
