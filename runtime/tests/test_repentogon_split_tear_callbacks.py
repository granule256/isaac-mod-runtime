"""Split tears preserve source userdata, split filters and PC listener traversal."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
DRIVER=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="split"){
 script+=R"lua(
 assert(ModCallbacks.MC_POST_FIRE_SPLIT_TEAR==1025)
 m:AddCallback(1025,function(_,tear,source,kind,...)
  assert(tear.Type==2 and source.Type==7 and kind==1 and select('#',...)==0)
  calls=calls+1;return false
 end,1)
 m:AddCallback(1025,function()error('first nonnil terminates the listeners')end,1)
 m:AddCallback(1025,function()error('wrong split type')end,2)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
DRIVER=DRIVER.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="split"){
 const auto tv=Address(module.data())+kEntityTearVtableOffset,sv=Address(module.data())+kEntityLaserVtableOffset;
 const unsigned tearType=2,sourceType=7;
 std::memcpy(entity,&tv,8);std::memcpy(collider,&sv,8);
 entity[kEntityExistsOffset]=collider[kEntityExistsOffset]=1;
 std::memcpy(entity+kEntityTypeOffset,&tearType,4);std::memcpy(collider+kEntityTypeOffset,&sourceType,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddEntity(Address(collider));args.AddInteger(1);
 Event event{1025,EventKind::NativeBatch2};event.first=1;event.nativeArguments=&args;
 const auto result=Dispatch(event);Check();assert(!result.failed&&Number("calls")==1);
 }else if(mode=="catalog"){
            assert(''',1)
class SplitTearCallbackTests(unittest.TestCase):
 def test_real_lua_source_and_filter(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary),'split'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
