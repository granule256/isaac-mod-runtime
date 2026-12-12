"""Trinket render callbacks receive native slot/position/scale/player/crop values."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_repentogon_callbacks as fixture
from . import test_support


class TrinketRenderCallbackTests(unittest.TestCase):
    def test_native_arguments_replacement_and_boolean_cancellation(self):
        driver = fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=', r'''if(mode=="trinket_render"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_PLAYERHUD_TRINKET_RENDER==1264)
 local order=0
 m:AddCallback(1264,function(_,slot,pos,scale,player,crop,...)
  assert(slot==1 and pos.X==10 and pos.Y==20 and scale==0.5)
  assert(player.Type==1 and crop.X==64 and crop.Y==0 and select('#',...)==0)
  calls=calls+1
  if calls==1 then return {Position=Vector(30,40),Scale='0.75',CropOffset=Vector(4,8)} end
  if calls==2 then return true elseif calls==3 then return false end
  if calls==5 then return {Position=player} end
  return setmetatable({},{__index=function()error('table must use raw iteration')end})
 end,1)
 m:AddCallback(1264,function()error('wrong slot')end,0)
 m:AddCallback(1264,function()order=order+1 end,1)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''', 1)
        driver = driver.replace('if(mode=="catalog"){\n            assert(', r'''if(mode=="trinket_render"){
 const auto vtable=Address(module.data())+kEntityPlayerVtableOffset;
 std::memcpy(entity,&vtable,8);entity[kEntityExistsOffset]=1;
 const unsigned type=1;std::memcpy(entity+kEntityTypeOffset,&type,4);
 Vector pos{10,20},crop{64,0};NativeCallbackArguments args;args.filterByFirst=true;
 args.AddInteger(1);args.AddVector(&pos);args.AddFloat(0.5F);args.AddEntity(Address(entity));args.AddVector(&crop);
 Event event{1264,EventKind::NativeBatch2};event.first=1;event.nativeArguments=&args;event.outputVector=&crop;
 auto r=Dispatch(event);Check();assert(r.hasOffset&&r.offset.x==30&&r.offset.y==40&&r.hasNumber&&r.number==0.75F&&crop.x==4&&crop.y==8);
 crop={64,0};r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean);
 r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean);
 r=Dispatch(event);Check();assert(!r.hasOffset&&!r.hasNumber&&!r.hasBoolean&&Number("calls")==4);
 r=Dispatch(event);assert(r.failed&&LuaRuntime::TakeCallbackError()&&Number("calls")==5);
 }else if(mode=="catalog"){
            assert(''', 1)
        with tempfile.TemporaryDirectory() as folder:
            binary = test_support.build_lua_harness(
                source_root=fixture.SOURCE, workdir=Path(folder), harness_source=driver)
            result = subprocess.run([str(binary), 'trinket_render'], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
