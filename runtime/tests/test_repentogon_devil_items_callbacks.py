"""Initial devil chance overrides use the pinned tonumber return semantics."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_callbacks as fixture
from . import test_support


class DevilItemsCallbackTests(unittest.TestCase):
    def test_number_string_nil_and_boolean_results(self):
        source=fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="devil_items"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_DEVIL_APPLY_ITEMS==1130)
 m:AddCallback(1130,function(_,chance)
  assert(math.abs(chance-.01)<1e-7);calls=calls+1
  if calls==1 then return .35 elseif calls==2 then return '0.5'
  elseif calls==3 then return nil else return false end
 end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
        source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="devil_items"){
 Event event{1130,EventKind::Number};event.number=.01f;
 const float values[]={.35f,.5f,0,0};
 for(const auto value:values){const auto r=Dispatch(event);Check();assert(r.hasNumber&&r.number==value);}
 assert(Number("calls")==4);
 }else if(mode=="catalog"){
            assert(''',1)
        with tempfile.TemporaryDirectory() as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=source)
            r=subprocess.run([str(binary),'devil_items'],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
