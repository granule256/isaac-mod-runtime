"""Devil chance listeners pass the latest numeric chance through the entire chain."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_callbacks as fixture
from . import test_support


class DevilItemsCallbackTests(unittest.TestCase):
    def test_chance_callbacks_chain_numbers_and_ignore_other_results(self):
        source=fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="devil_items"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_DEVIL_APPLY_ITEMS==1130)
 for _,id in ipairs({1130,1132,1133}) do
  m:AddCallback(id,function(_,chance)
   calls=calls+1
   if chance==.25 then return .5 end
   if chance==.75 then return 0 end
   if chance==1 then return false end
   if chance==1.25 then return '0.5' end
  end)
  m:AddCallback(id,function(_,chance)
   calls=calls+1
   if chance==.5 then return chance+.125 end
  end)
  m:AddCallback(id,function()calls=calls+1 end)
 end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
        source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="devil_items"){
 for(unsigned id:{1130u,1132u,1133u}){
  Event event{id,EventKind::Number};
  const float inputs[]={.25f,.75f,1.f,1.25f,1.35f};
  const float expected[]={.625f,0.f,1.f,1.25f,1.35f};
  for(int i=0;i<5;++i){
   event.number=inputs[i];
   const auto result=Dispatch(event);Check();
   assert(result.hasNumber&&result.number==expected[i]);
  }
 }
 assert(Number("calls")==45);
 }else if(mode=="catalog"){
            assert(''',1)
        with tempfile.TemporaryDirectory() as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=source)
            r=subprocess.run([str(binary),'devil_items'],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
