"""Tear-flag callbacks pass mutable flags but copy positions, with chained edits."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class TearflagCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=('#include "interfaces/lua/repentogon_bomb_callbacks.hpp"\n'+fixture.RUNTIME_DRIVER).replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="tearflags"){
 script+=R"lua(
 m:AddCallback(1277,function(_,npc,pos,flags,source,damage)
 assert(type(npc.Morph)=="function" and npc.Type==20 and pos.X==1 and damage==3 and source.Type==20)
 pos.X=999; flags.h=16
 return {Position=Vector(5,6),Damage=-7,TearFlags=BitSet128(32,64)}
 end)
 m:AddCallback(1277,function(_,npc,pos,flags,source,damage)
 assert(pos.X==5 and damage==-7 and flags.l==32 and flags.h==64)
 return {Damage=9}
 end)
 m:AddCallback(1277,function()error('wrong source filter')end,19)
 m:AddCallback(1278,function(_,npc,pos,flags,source,damage)
 assert(npc.Type==20 and pos.X==5 and pos.Y==6 and damage==9 and flags.l==32 and flags.h==64 and source.Type==20)
 calls=calls+1;return false
 end)
 m:AddCallback(1278,function()calls=calls+1 end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="tearflags"){
 const auto vt=Address(module.data())+kEntityNpcVtableOffset;std::memcpy(entity,&vt,8);
 BombCallbackParams params{};params.position={1,2};params.damage=3;params.source=Address(entity);
 Event pre{1277,EventKind::TearflagEffects};pre.object=Address(entity);pre.bomb=&params;pre.first=20;auto r=Dispatch(pre);Check();
 assert(!r.failed&&params.position.x==5&&params.position.y==6&&params.damage==9&&params.tearFlags.low==32&&params.tearFlags.high==64);
 pre.id=1278;Dispatch(pre);Check();assert(Number("calls")==2);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'tearflags'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
