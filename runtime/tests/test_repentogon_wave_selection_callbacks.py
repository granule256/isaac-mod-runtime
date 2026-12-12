"""Wave selection chains valid RoomConfig replacements and ignores invalid return types."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class WaveSelectionCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="wave_selection"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_SELECT_AMBUSH_WAVE==1058 and ModCallbacks.MC_PRE_SELECT_GREED_WAVE==1059)
 for _,id in ipairs({1058,1059})do
  m:AddPriorityCallback(id,0,function(_,cfg,seed)assert(type(cfg)=='userdata' and seed==4294967295);calls=calls+1;return cfg end)
  m:AddPriorityCallback(id,1,function(_,cfg,seed)assert(type(cfg)=='userdata' and seed==4294967295);calls=calls+1;return false end)
  m:AddPriorityCallback(id,2,function(_,cfg,seed)assert(type(cfg)=='userdata' and seed==4294967295);calls=calls+1;return cfg end)
 end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="wave_selection"){
 for(const auto id:{1058U,1059U}){
  NativeCallbackArguments args;args.AddRoomConfig(Address(collider));args.AddInteger(4294967295LL);
  Event event{id,EventKind::NativeBatch2};event.nativeArguments=&args;
  const auto r=Dispatch(event);Check();assert(r.hasObject&&r.object==Address(collider));
 }
 assert(Number("calls")==6);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'wave_selection'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
