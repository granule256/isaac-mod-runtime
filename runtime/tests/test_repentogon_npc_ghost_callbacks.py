"""NPC preview callbacks return booleans and filter by Type."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class NpcGhostCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="npc_ghost"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_NPC_UPDATE_GHOST_PICKUPS==1338)
 m:AddCallback(1338,function(_,npc)assert(npc.Type==20);calls=calls+1;return calls==1 end,20)
 m:AddCallback(1338,function()error('wrong NPC type')end,7)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="npc_ghost"){
 entity[kEntityExistsOffset]=1;const auto vtable=Address(module.data())+kEntityNpcVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 Event event{1338,EventKind::Entity,Address(entity)};
 auto r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean&&Number("calls")==1);
 r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean&&Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'npc_ghost'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
