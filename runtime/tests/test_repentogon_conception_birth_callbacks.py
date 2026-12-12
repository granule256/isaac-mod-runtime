"""Conception decisions filter by the selected native familiar flag."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class ConceptionBirthCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="conception_birth"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_PLAYER_GIVE_BIRTH_CAMBION==1474 and ModCallbacks.MC_PRE_PLAYER_GIVE_BIRTH_IMMACULATE==1475)
 for _,id in ipairs({1474,1475}) do
 m:AddCallback(id,function(_,player,flag)assert(player.Type==1 and flag==1024);calls=calls+1;return calls==1 end,1024)
 m:AddCallback(id,function()error('wrong familiar flag')end,7) end
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="conception_birth"){
 entity[kEntityExistsOffset]=1;const auto vtable=Address(module.data())+kEntityPlayerVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 const std::uint32_t type=1,variant=0;std::memcpy(entity+kEntityTypeOffset,&type,4);std::memcpy(entity+kEntityVariantOffset,&variant,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddInteger(1024);
 Event event{1474,EventKind::NativeBatch2,Address(entity)};event.first=1024;event.nativeArguments=&args;
 auto r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean&&Number("calls")==1);
 event.id=1475;r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean&&Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'conception_birth'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
