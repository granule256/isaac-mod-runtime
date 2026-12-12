"""Pre-add trinket listeners chain PC parameter overrides and keep the original filter."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_callbacks as fixture
from . import test_support


class PreAddTrinketCallbackTests(unittest.TestCase):
    def test_chained_arguments_table_merge_and_cancellation(self):
        script=r'''
local mod={};local player={};local count=0
Isaac.AddPriorityCallback(mod,1014,0,function(_,p,id,first,extra)
 assert(p==player and id==7 and first and extra=='keep');count=count+1;return {9,false}
end,7)
Isaac.AddPriorityCallback(mod,1014,1,function(_,p,id,first)
 assert(p==player and id==9 and not first);count=count+1;return 11
end,7)
Isaac.AddPriorityCallback(mod,1014,2,function(_,p,id,first)
 assert(p==player and id==11 and not first);count=count+1
end,7)
Isaac.AddPriorityCallback(mod,1014,3,function()error('filter must stay original')end,9)
local result=Isaac.RunCallbackWithParam(1014,7,player,7,true,'keep')
-- The pinned PC runner updates Type (rather than [1]) for a later numeric return.
assert(count==3 and result[1]==9 and result[2]==false and result.Type==11)
Isaac.AddPriorityCallback(mod,1014,0,function()count=count+1;return true end,8)
Isaac.AddPriorityCallback(mod,1014,1,function()count=count+1;return false end,8)
Isaac.AddPriorityCallback(mod,1014,2,function()error('cancel must stop iteration')end,8)
assert(Isaac.RunCallbackWithParam(1014,8,player,8,true)==false and count==5)
'''
        source=fixture.POLICY_DRIVER.replace('local outer=Isaac.RunCallbackWithParam',
            script+'\nlocal outer=Isaac.RunCallbackWithParam',1)
        fixture.RepentogonCallbackTests()._run_policy_driver(source)

    def test_real_player_arguments_and_strict_native_result_shapes(self):
        source=fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="pre_add_trinket"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_ADD_TRINKET==1014)
 m:AddCallback(1014,function(_,player,id,first)
  assert(player.Type==1 and id==7 and first);calls=calls+1
  if calls==1 then return {9,false} elseif calls==2 then return 10
  elseif calls==3 then return false elseif calls==4 then return true else return 9.0 end
 end,7)
 m:AddCallback(1014,function()error('wrong trinket filter')end,8)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
        source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="pre_add_trinket"){
 const auto vtable=Address(module.data())+kEntityPlayerVtableOffset;
 std::memcpy(entity,&vtable,8);entity[kEntityExistsOffset]=1;
 const unsigned type=1;std::memcpy(entity+kEntityTypeOffset,&type,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddInteger(7);args.AddBoolean(true);
 Event event{1014,EventKind::NativeBatch2,Address(entity)};event.first=7;event.nativeArguments=&args;
 auto r=Dispatch(event);Check();assert(r.hasTable&&r.hasInteger&&r.integer==9&&r.hasBoolean&&!r.boolean);
 r=Dispatch(event);Check();assert(!r.hasTable&&r.hasInteger&&r.integer==10);
 r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean);
 r=Dispatch(event);Check();assert(!r.hasBoolean&&!r.hasInteger);
 r=Dispatch(event);Check();assert(!r.hasInteger&&Number("calls")==5);
 }else if(mode=="catalog"){
            assert(''',1)
        with tempfile.TemporaryDirectory() as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=source)
            r=subprocess.run([str(binary),'pre_add_trinket'],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
