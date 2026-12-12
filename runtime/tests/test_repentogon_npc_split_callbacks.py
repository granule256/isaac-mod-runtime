"""Lua callbacks receive the PC phase arguments and return domains."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class NpcSplitCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="npc_split"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_NPC_SPLIT==1191)
 m:AddCallback(1191,function(_,npc,blacklisted)assert(npc and npc.Type==20);calls=calls+1;return not blacklisted end,20)
 m:AddCallback(1191,function()error('wrong NPC type')end,7)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="npc_split"){
 entity[kEntityExistsOffset]=1;const auto vtable=Address(module.data())+kEntityNpcVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 NativeCallbackArguments args;args.AddEntity(Address(entity));args.AddBoolean(true);args.filterByFirst=true;
 Event event{1191,EventKind::NativeBatch2};event.first=20;event.nativeArguments=&args;
 auto r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean&&Number("calls")==1);
 args.items[1].integer=0;r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean&&Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'npc_split'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
