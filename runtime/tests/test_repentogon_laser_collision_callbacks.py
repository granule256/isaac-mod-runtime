"""Laser collision cancellation filters by laser variant and exposes both entities."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class LaserCollisionCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="laser_collision"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_LASER_COLLISION==1248)
 m:AddCallback(1248,function(_,laser,other)assert(laser.Type==7 and other.Type==5);calls=calls+1;return true end,7)
 m:AddCallback(1248,function()error('wrong laser variant')end,2)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="laser_collision"){
 entity[kEntityExistsOffset]=1;collider[kEntityExistsOffset]=1;
 const auto laserVtable=Address(module.data())+kEntityLaserVtableOffset,pickupVtable=Address(module.data())+kEntityPickupVtableOffset;
 std::memcpy(entity,&laserVtable,sizeof(laserVtable));std::memcpy(collider,&pickupVtable,sizeof(pickupVtable));
 const unsigned laserType=7,pickupType=5,variant=7;
 std::memcpy(entity+kEntityTypeOffset,&laserType,4);std::memcpy(entity+kEntityVariantOffset,&variant,4);std::memcpy(collider+kEntityTypeOffset,&pickupType,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddEntity(Address(collider));
 Event event{1248,EventKind::NativeBatch2};event.first=7;event.nativeArguments=&args;
 const auto r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean&&Number("calls")==1);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'laser_collision'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
