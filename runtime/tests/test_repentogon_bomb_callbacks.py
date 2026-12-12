"""Bomb callbacks preserve full flags, filtering, edits and cancellation."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class BombCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=('#include "interfaces/lua/repentogon_bomb_callbacks.hpp"\n'+fixture.RUNTIME_DRIVER).replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="bomb"){
 script+=R"lua(
 m:AddCallback(1291,function(_,pos,damage,radius,line,source,flags,df,ds)
 assert(pos.X==1 and pos.Y==2 and damage==3 and radius==4 and line and source.Type==20 and df==8 and ds)
 flags.h=16
 return {Position=Vector(5,6),Damage=7,Radius=-1,TearFlags=BitSet128(32,64),DamageFlags=128}
 end,20)
 m:AddCallback(1291,function(_,pos,damage,radius,line,source,flags,df)
 assert(pos.X==5 and damage==7 and radius==-1 and flags.h==64 and df==128);return {Damage=9}
 end,20)
 m:AddCallback(1291,function()error('wrong source filter')end,19)
 m:AddCallback(1275,function(_,pos,damage,radius,line,source,flags,df,ds)
 assert(pos.X==5 and pos.Y==6 and damage==9 and radius==0 and flags.l==32 and flags.h==64 and df==128 and line and ds)
 calls=calls+1;return true
 end,20)
 m:AddCallback(1275,function()calls=calls+1 end,20)
 m:AddCallback(1292,function(_,pos,radius,flags,source,mult)
 assert(source==nil and radius==4 and mult==2);flags.h=512;return {RadiusMult=-1,Position=Vector(9,10)}
 end)
 m:AddCallback(1276,function(_,pos,radius,flags,source,mult)
 assert(pos.X==9 and pos.Y==10 and flags.h==512 and radius==4 and mult==0 and source==nil);calls=calls+1
 end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="bomb"){
 const auto vt=Address(module.data())+kEntityVtableRangeBeginOffset;std::memcpy(entity,&vt,8);
 BombCallbackParams params{};params.position={1,2};params.damage=3;params.radius=4;params.lineCheck=true;params.source=Address(entity);params.damageFlags=8;params.damageSource=true;
 Event pre{1291,EventKind::BombDamage};pre.bomb=&params;pre.first=20;auto r=Dispatch(pre);Check();
 assert(!r.failed&&params.position.x==5&&params.position.y==6&&params.damage==9&&params.radius==0&&params.tearFlags.low==32&&params.tearFlags.high==64&&params.damageFlags==128);
 pre.id=1275;Dispatch(pre);Check();assert(Number("calls")==2);
 params={};params.position={1,2};params.radius=4;params.radiusMult=2;
 Event effects{1292,EventKind::BombTearflagEffects};effects.bomb=&params;r=Dispatch(effects);Check();assert(!r.failed&&params.radiusMult==0&&params.tearFlags.high==512);
 effects.id=1276;Dispatch(effects);Check();assert(Number("calls")==3);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'bomb'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
