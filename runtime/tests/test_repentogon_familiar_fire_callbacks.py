"""Familiar fire callbacks receive the fired entity, filtered by familiar variant."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_repentogon_callbacks as fixture
from . import test_support
class FamiliarFireCallbackTests(unittest.TestCase):
 def test_production_dispatch_and_null_lasers(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="familiar_fire"){
   script+=R"lua(
assert(ModCallbacks.MC_POST_FAMILIAR_FIRE_PROJECTILE==1252)
assert(ModCallbacks.MC_POST_FAMILIAR_FIRE_BRIMSTONE==1261)
assert(ModCallbacks.MC_POST_FAMILIAR_FIRE_TECH_LASER==1262)
nilCalls=0
m:AddCallback(1252,function(_,tear)
 assert(tear.Variant==77,'tear variant: '..tostring(tear.Variant));assert(getmetatable(tear).__type=='EntityTear','tear type: '..tostring(getmetatable(tear).__type));calls=calls+1
end,7)
for _,id in ipairs({1261,1262}) do
 m:AddCallback(id,function(_,laser)
  if laser then assert(laser.Variant==99,'laser variant: '..tostring(laser.Variant));assert(getmetatable(laser).__type=='EntityLaser','laser type: '..tostring(getmetatable(laser).__type))
  else nilCalls=nilCalls+1 end
  calls=calls+1
 end,7)
end
for _,id in ipairs({1252,1261,1262}) do
 m:AddPriorityCallback(id,-10,function() error('filter used projectile instead of familiar variant') end,77)
end
)lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="familiar_fire"){
   const auto tearVt=Address(module.data())+kEntityTearVtableOffset;
   const std::uint32_t tearType=2,tearVariant=77;
   std::memcpy(entity,&tearVt,8);std::memcpy(entity+kEntityTypeOffset,&tearType,4);
   std::memcpy(entity+kEntityVariantOffset,&tearVariant,4);
   const auto laserVt=Address(module.data())+kEntityLaserVtableOffset;
   const std::uint32_t laserType=7,laserVariant=99;
   std::memcpy(collider,&laserVt,8);std::memcpy(collider+kEntityTypeOffset,&laserType,4);
   std::memcpy(collider+kEntityVariantOffset,&laserVariant,4);
   auto fire=[&](std::uint32_t id,std::uintptr_t object){
    NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(object);
    Event e{id,EventKind::NativeBatch2};e.first=7;e.nativeArguments=&args;Dispatch(e);Check();
   };
   fire(1252,Address(entity));
   for(auto id:{1261U,1262U}){fire(id,Address(collider));fire(id,0);}
   assert(Number("calls")==5);
   assert(Number("nilCalls")==2);
  }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory(prefix='rgon-familiar-fire-lua-') as tmp:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(tmp),harness_source=source)
   r=subprocess.run([str(binary),'familiar_fire'],capture_output=True,text=True)
   self.assertEqual(r.returncode,0,r.stdout+r.stderr)
