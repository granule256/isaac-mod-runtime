"""Pickup consumption decisions return booleans and filter by Variant."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class PickupConsumptionCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="pickup_consumption"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_PICKUP_VOIDED_ABYSS==1266 and ModCallbacks.MC_PRE_PICKUP_COMPOSTED==1267)
 for _,id in ipairs({1266,1267}) do
 m:AddCallback(id,function(_,pickup)assert(pickup.Type==5);calls=calls+1;return calls==1 end,20)
 m:AddCallback(id,function()error('wrong pickup variant')end,7) end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="pickup_consumption"){
 entity[kEntityExistsOffset]=1;const auto vtable=Address(module.data())+kEntityPickupVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 const std::uint32_t type=5,variant=20;std::memcpy(entity+kEntityTypeOffset,&type,4);std::memcpy(entity+kEntityVariantOffset,&variant,4);
 Event event{1266,EventKind::Entity,Address(entity)};
 auto r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean&&Number("calls")==1);
 event.id=1267;r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean&&Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'pickup_consumption'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
