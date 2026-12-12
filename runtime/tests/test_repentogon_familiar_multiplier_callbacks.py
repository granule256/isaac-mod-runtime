"""Multiplier Lua arguments preserve real familiar/owner views and variant filters."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_callbacks as fixture
from . import test_support


class FamiliarMultiplierCallbackTests(unittest.TestCase):
    def test_owner_filter_and_numeric_return(self):
        source=fixture.RUNTIME_DRIVER.replace(
            'if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="familiar_multiplier"){
 script+=R"lua(
 assert(ModCallbacks.MC_EVALUATE_FAMILIAR_MULTIPLIER==1225)
 m:AddCallback(1225,function(_,familiar,base,player)
  assert(familiar.Type==3 and familiar.Variant==17 and base==2 and player.Type==1)
  calls=calls+1
  if calls==1 then return '2.5' elseif calls==2 then return 0
  elseif calls==3 then return -1 else return false end
 end,17)
 m:AddCallback(1225,function()error('wrong familiar variant')end,18)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
        source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="familiar_multiplier"){
 const auto famVtable=Address(module.data())+kEntityFamiliarVtableOffset;
 const auto playerVtable=Address(module.data())+kEntityPlayerVtableOffset;
 std::memcpy(entity,&famVtable,8);std::memcpy(collider,&playerVtable,8);
 entity[kEntityExistsOffset]=1;collider[kEntityExistsOffset]=1;
 const unsigned famType=3,playerType=1,variant=17;
 std::memcpy(entity+kEntityTypeOffset,&famType,4);std::memcpy(collider+kEntityTypeOffset,&playerType,4);
 std::memcpy(entity+kEntityVariantOffset,&variant,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));args.AddFloat(2);args.AddEntity(Address(collider));
 Event event{1225,EventKind::NativeBatch2,Address(entity)};event.first=17;event.nativeArguments=&args;
 const float values[]={2.5f,0,-1};
 for(const auto value:values){const auto r=Dispatch(event);Check();assert(r.hasNumber&&r.number==value);}
 assert(!Dispatch(event).hasNumber);Check();assert(Number("calls")==4);
 }else if(mode=="catalog"){
            assert(''',1)
        with tempfile.TemporaryDirectory() as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=source)
            r=subprocess.run([str(binary),'familiar_multiplier'],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
