"""Lua callbacks receive the PC phase arguments and return domains."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class BombControlCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="bomb_control"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_PLAYER_USE_BOMB==1220 and ModCallbacks.MC_POST_PLAYER_USE_BOMB==1221)
 m:AddCallback(1220,function(_,p)assert(p and p.Type==1);calls=calls+1;return false end,7)
 m:AddCallback(1221,function(_,p,b)assert(p and p.Type==1 and b and b.Type==4);calls=calls+1 end,7)
 m:AddCallback(1220,function()error('wrong player variant')end,1)
 m:AddCallback(1221,function()error('wrong player variant')end,1)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="bomb_control"){
 const unsigned playerType=1;std::memcpy(entity+kEntityTypeOffset,&playerType,4);entity[kEntityExistsOffset]=1;
 const auto vtable=Address(module.data())+kEntityPlayerVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 const unsigned bombType=4;std::memcpy(collider+kEntityTypeOffset,&bombType,4);collider[kEntityExistsOffset]=1;
 const auto bombVtable=Address(module.data())+kEntityBombVtableOffset;std::memcpy(collider,&bombVtable,sizeof(bombVtable));
 NativeCallbackArguments args;args.AddEntity(Address(entity));args.filterByFirst=true;
 Event event{1220,EventKind::NativeBatch2};event.first=7;event.nativeArguments=&args;
 auto r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean&&Number("calls")==1);
 args.AddEntity(Address(collider));event.id=1221;Dispatch(event);Check();assert(Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'bomb_control'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
