"""Lua callbacks receive the PC phase arguments and return domains."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class PlanetariumCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="planetarium"){
 script+=R"lua(
 m:AddCallback(1110,function(_)return false end)
 m:AddCallback(1111,function(_)return true end)
 m:AddCallback(1112,function(_,visited)assert(visited==7);return -3 end)
 m:AddCallback(1113,function(_,chance)assert(chance==1.25);return 1.5 end)
 m:AddCallback(1115,function(_,chance)assert(chance==5);return -.5 end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="planetarium"){
 auto r=Dispatch({1110});Check();assert(r.hasBoolean&&!r.boolean);
 r=Dispatch({1111});Check();assert(r.hasBoolean&&r.boolean);
 NativeCallbackArguments args;args.AddInteger(7);Event treasure{1112,EventKind::NativeBatch2};treasure.nativeArguments=&args;
 r=Dispatch(treasure);Check();assert(r.hasInteger&&r.integer==-3);
 Event item{1113,EventKind::Number};item.number=1.25F;r=Dispatch(item);Check();assert(r.hasNumber&&r.number==1.5F);
 Event final{1115,EventKind::Number};final.number=5;r=Dispatch(final);Check();assert(r.hasNumber&&r.number==-.5F);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'planetarium'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
