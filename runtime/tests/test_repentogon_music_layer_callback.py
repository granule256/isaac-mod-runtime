"""The production Lua dispatcher filters and decodes layer-toggle returns."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_repentogon_callbacks as fixture
from . import test_support

class MusicLayerCallbackTests(unittest.TestCase):
 def test_production_lua_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace(
   'if(mode=="off"||mode=="none"){\n        script+=',
   r'''if(mode=="music_layer"){
    script+=R"lua(
assert(ModCallbacks.MC_PRE_MUSIC_LAYER_TOGGLE==1035)
m:AddPriorityCallback(1035,-10,function() error('wrong layer filter') end,9)
m:AddCallback(1035,function(_,id,enabled)
 assert(id==3 and type(enabled)=='boolean')
 calls=calls+1
 if calls==1 then return 5 end
 if calls==2 then return false end
 if calls==3 then return true end
 if calls==4 then return 4.5 end
end,3)
)lua";
   }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="music_layer"){
   NativeCallbackArguments args;args.filterByFirst=true;
   args.AddInteger(3);args.AddBoolean(true);
   Event e{1035,EventKind::NativeBatch2};e.first=3;e.nativeArguments=&args;
   auto r=Dispatch(e);Check();assert(r.hasInteger&&r.integer==5);
   r=Dispatch(e);Check();assert(r.hasBoolean&&!r.boolean);
   args.items[1].integer=0;
   r=Dispatch(e);Check();assert(r.hasBoolean&&r.boolean);
   r=Dispatch(e);Check();assert(!r.hasInteger&&!r.hasBoolean);
   assert(Number("calls")==4);
  }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory(prefix="rgon-music-lua-") as tmp:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(tmp),harness_source=source)
   r=subprocess.run([str(binary),"music_layer"],capture_output=True,text=True)
   self.assertEqual(r.returncode,0,r.stdout+r.stderr)
