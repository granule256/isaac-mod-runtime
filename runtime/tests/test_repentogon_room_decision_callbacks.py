"""Room callbacks use production Lua dispatch, filters and native return parsing."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class RoomLuaDecisionTests(unittest.TestCase):
 def test_real_lua_decisions(self):
  source=('#include "interfaces/lua/api600_player.hpp"\n#include "interfaces/lua/repentogon_spritesheet_callback.hpp"\n'+fixture.RUNTIME_DRIVER).replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="room_decisions"){
 script+=R"lua(
 m:AddCallback(1128,function(_,p,new,old,def)assert(p.Type==20 and new==1 and old==3 and def==3);calls=calls+1;return false end,7)
 m:AddCallback(1128,function()calls=calls+1 end,7)
 m:AddCallback(1092,function(_,count,p,item,trueOnly)assert(count==0 and p.Type==20 and item==9 and trueOnly);return 2 end)
 m:AddCallback(1092,function(_,count)assert(count==2);return false end)
 m:AddCallback(1092,function(_,count)assert(count==false);return 5 end)
 m:AddCallback(1483,function()return false end)
 m:AddCallback(1116,function(_,layer,png)assert(layer==2 and png=='old.png');return {4,'new.png'}end,'test.anm2')
 m:AddCallback(1490,function(_,p,params,weapon,scale,displacement,source)assert(p.Type==20 and params.TearDamage==2 and weapon==3 and scale==0.5 and displacement==1 and source==nil);params.TearDamage=6;return false end,7)
 m:AddCallback(1490,function(_,p,params)assert(params==false);calls=calls+1 end,7)
 m:AddCallback(1289,function(_,p,params,weapon)assert(p.Type==20 and params:GetNumTears()==2 and weapon==3);params:SetNumTears(3) end,7)
 m:AddCallback(1289,function(_,p,params,weapon)assert(params:GetNumTears()==3);params:SetNumTears(4);return params end,7)
 m:AddCallback(1289,function()return Vector(1,2) end,7)
 m:AddCallback(1289,function(_,p,params)assert(params:GetNumTears()==4);calls=calls+1 end,7)
 m:AddCallback(1289,function()error('wrong player type filter')end,8)
 m:AddCallback(1049,function(_,id)assert(id==4);return 9 end,4)
 m:AddCallback(1052,function(_,id)assert(id==9);calls=calls+1 end,9)
 m:AddCallback(1472,function(_,id)assert(id==6);calls=calls+1 end,6)
 m:AddCallback(1249,function(_,laser,entity)assert(laser.Variant==11 and entity.Type==20);calls=calls+1 end,11)
 m:AddCallback(1076,function(_,id,delay,p) assert(id==4 and delay==12 and p);return 8 end,4)
 m:AddCallback(1076,function() error('wrong overlay filter') end,5)
 m:AddCallback(1134,function(_,id,delay,p) assert(id==8 and delay==12 and p);calls=calls+1 end,8)
 m:AddCallback(1263,function(_,t,v) assert(t==5 and v==7);return false end)
 m:AddCallback(1485,function(_,e) assert(e.Type==20);return e end,20)
 m:AddCallback(1485,function()error('wrong entity type filter')end,7)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="room_decisions"){
 const auto vt=Address(module.data())+kEntityVtableRangeBeginOffset;std::memcpy(entity,&vt,8);
 auto send=[&](unsigned id,int first,NativeCallbackArguments& a){Event e{id,EventKind::NativeBatch2};e.first=first;e.nativeArguments=&a;auto r=Dispatch(e);Check();return r;};
 NativeCallbackArguments overlay;overlay.filterByFirst=true;overlay.AddInteger(4);overlay.AddInteger(12);overlay.AddEntity(Address(entity));
 auto r=send(1076,4,overlay);assert(r.hasInteger&&r.integer==8);
 overlay.items[0].integer=8;send(1134,8,overlay);assert(Number("calls")==1);
 NativeCallbackArguments completion;completion.filterByFirst=true;completion.AddInteger(4);
 r=send(1049,4,completion);assert(r.hasInteger&&r.integer==9);
 completion.items[0].integer=9;send(1052,9,completion);
 completion.items[0].integer=6;send(1472,6,completion);
 const auto laserVt=Address(module.data())+kEntityLaserVtableOffset;
 const unsigned laserType=7,laserVariant=11;std::memcpy(collider,&laserVt,8);std::memcpy(collider+kEntityTypeOffset,&laserType,4);std::memcpy(collider+kEntityVariantOffset,&laserVariant,4);
 NativeCallbackArguments collision;collision.filterByFirst=true;collision.AddEntity(Address(collider));collision.AddEntity(Address(entity));send(1249,11,collision);assert(Number("calls")==4);
 Api600MultiShotParams params{};const std::int16_t tears=2;std::memcpy(params.bytes,&tears,2);
 Event multi{1289,EventKind::LegacyMultiShot,Address(entity)};multi.first=7;multi.second=3;multi.multiShot=&params;
 r=Dispatch(multi);Check();assert(r.hasObject&&params.bytes[0]==4&&Number("calls")==5);
 Api600TearParams hit{};const float damage=2;std::memcpy(hit.bytes+0x48,&damage,4);
 Event evaluate{1490,EventKind::TearHitParams,Address(entity)};evaluate.first=7;evaluate.second=3;evaluate.third=1;evaluate.number=0.5f;evaluate.tearParams=&hit;
 r=Dispatch(evaluate);Check();float changed{};std::memcpy(&changed,hit.bytes+0x48,4);assert(r.hasObject&&changed==6&&Number("calls")==6);
 NativeCallbackArguments health;health.filterByFirst=true;health.AddEntity(Address(entity));health.AddInteger(1);health.AddInteger(3);health.AddInteger(3);send(1128,7,health);assert(Number("calls")==8);
 NativeCallbackArguments innate;innate.AddInteger(0);innate.AddEntity(Address(entity));innate.AddInteger(9);innate.AddBoolean(true);auto count=send(1092,0,innate);assert(count.hasInteger&&count.integer==5);
 NativeCallbackArguments empty;auto fortune=send(1483,0,empty);assert(fortune.hasBoolean&&!fortune.boolean);
 alignas(8) unsigned char anm[24]{},png[24]{};anm[0]=18;png[0]=14;std::memcpy(anm+1,"test.anm2",9);std::memcpy(png+1,"old.png",7);
 SpriteSheetCallbackChange change;NativeCallbackArguments sheet;sheet.AddInteger(2);sheet.AddEngineString(Address(png));sheet.hasTextFilter=true;sheet.textFilterObject=Address(anm);
 Event replace{1116,EventKind::NativeBatch2};replace.nativeArguments=&sheet;replace.sheetChange=&change;r=Dispatch(replace);Check();assert(!r.failed&&change.changed&&change.layer==4&&change.filename=="new.png");
 NativeCallbackArguments persistent;persistent.AddInteger(5);persistent.AddInteger(7);r=send(1263,0,persistent);assert(r.hasBoolean&&!r.boolean);
 NativeCallbackArguments target;target.filterByFirst=true;target.AddEntity(Address(entity));r=send(1485,20,target);assert(r.hasObject&&r.object==Address(entity));
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'room_decisions'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
