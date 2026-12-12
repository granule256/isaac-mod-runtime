"""1227 exposes no parameters, ignores returns and tracks real Remove before Lua."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class RoomCollisionPassCallbackTests(unittest.TestCase):
 def test_production_dispatch_and_remove_observer(self):
  source='#include "entity_remove_hook.hpp"\n'+fixture.RUNTIME_DRIVER
  source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="room_pass"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_ROOM_COLLISION_PASS==1227)
 m:AddCallback(1227,function(...)assert(select('#',...)==1);calls=calls+1;return false end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="room_pass"){
 const auto result=Dispatch({1227,EventKind::Global});Check();assert(!result.hasBoolean&&Number("calls")==1);
 static unsigned removed{};static unsigned char* removedEntity{};removedEntity=entity;
 static NativePort port{Ready,Install};port.entityRemoved=+[]()noexcept{assert(removedEntity[kEntityExistsOffset]==0);++removed;};SetNativePort(&port);
 entity[kEntityExistsOffset]=1;EntityRemoveNativeBindings native{};
 native.remove=+[](void* object){static_cast<unsigned char*>(object)[kEntityExistsOffset]=0;};
 RunEntityRemoveIntercept(&native,entity);assert(removed==1);port.entityRemoved=nullptr;
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source,extra_sources=(fixture.SOURCE/'entity_remove_hook.cpp',))
   r=subprocess.run([str(binary),'room_pass'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
