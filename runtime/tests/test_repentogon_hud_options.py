"""HUD return buffers, active-item options and direct menu input dispatch."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_support
from .test_repentogon_callbacks import RUNTIME_DRIVER, SOURCE

DRIVER = ('#include "raw_engine_input.hpp"\n' + RUNTIME_DRIVER).replace('if(mode=="off"||mode=="none"){', r'''
if(mode=="hud_options") {
 script+=R"lua(
m:AddCallback(1119,function(_,player,slot,pos,alpha,scale,bar)
 assert(player and slot==1 and pos.X==1 and pos.Y==2)
 assert(alpha==0.5 and scale==0.25 and bar.X==9 and bar.Y==8)
 calls=calls+1
 return {HideItem=true,HideOutline=false,HideChargeBar=true,CropOffset=Vector(3,4)}
end,123)
m:AddCallback(1119,function()error('wrong item filter')end,124)
m:AddCallback(1118,function(_,offset,sprite,pos,scale,player)
 assert(offset.X==0 and offset.Y==0 and _spriteAlive(sprite))
 assert(pos.X==1 and pos.Y==2 and scale==1 and player)
 offset.X=17;offset.Y=19;savedSprite=sprite;calls=calls+1
end)
m:AddCallback(1118,function(_,offset)
 assert(offset.X==17 and offset.Y==19);offset.X=18;offset.Y=20
end)
m:AddCallback(1091,function(_,offset,sprite)
 assert(offset.X==37 and offset.Y==41 and _spriteAlive(sprite))
 assert(not _spriteAlive(savedSprite))
 offset.X=43;offset.Y=47;calls=calls+1
end)
m:AddCallback(1464,function(_,entity,hook,action)
 assert(entity==nil and action==21);calls=calls+1
 if hook==2 then return 0.625 end
 return true
end)
)lua";
}else if(mode=="off"||mode=="none"){
''', 1).replace('if(mode=="catalog"){\n            assert', r'''
if(mode=="hud_options") {
 Vector position{1,2},charge{9,8};Event hud{};
 hud.id=1119;hud.kind=EventKind::PlayerHudActive;hud.object=Address(entity);
 hud.first=1;hud.second=123;hud.offset=&position;hud.chargeBar=&charge;
 hud.number=0.5F;hud.scale=0.25F;
 const auto result=Dispatch(hud);Check();
 assert(Number("calls")==1 && result.hasTable);
 assert(result.firstFlag && !result.secondFlag && result.thirdFlag);
 assert(result.hasOffset && result.offset.x==3 && result.offset.y==4);
 Vector output{};Event hearts{};
 hearts.id=1118;hearts.kind=EventKind::PlayerHudHearts;
 hearts.object=Address(entity);hearts.collider=Address(collider);
 hearts.offset=&position;hearts.chargeBar=&output;hearts.outputVector=&output;
 hearts.scale=1;
 static_cast<void>(Dispatch(hearts));Check();
 assert(output.x==18 && output.y==20);
 output={37,41};hearts.id=1091;
 static_cast<void>(Dispatch(hearts));Check();
 assert(output.x==43 && output.y==47);
 for(int hook=0;hook<3;++hook) {
  const auto input=LuaRuntime::DispatchMenuInputAction(18,0,hook);Check();
  assert(input.overridden && (hook==2 ? input.value==0.625F : input.boolean));
 }
 const auto before=Number("calls");
 {
  const LuaRuntime::ForwardedInputQueryScope scope;
  assert(!LuaRuntime::DispatchMenuInputAction(18,0,1).overridden);
 }
 {
  const LuaRuntime::RawEngineInputQueryScope scope;
  assert(!LuaRuntime::DispatchMenuInputAction(18,0,1).overridden);
 }
 assert(Number("calls")==before);
 }else if(mode=="catalog"){
            assert''', 1)


class HudOptionsTests(unittest.TestCase):
    def test_table_fields_and_item_filter(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            result = subprocess.run([str(binary), 'hud_options'],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
