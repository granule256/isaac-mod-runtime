"""Coin value callbacks require integer returns and preserve unsigned subtype filters."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class CoinValueCallbackTests(unittest.TestCase):
 def test_integer_return_and_unsigned_filter(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="coin_value"){
 script+=R"lua(
 m:AddCallback(1250,function(_,pickup)
  assert(pickup.Type==5 and pickup.Variant==20 and pickup.SubType==8);calls=calls+1
  if calls==1 then return 42 elseif calls==2 then return 42.0 else return '-3' end
 end,8)
 m:AddCallback(1250,function(_,pickup)assert(pickup.SubType==4294967295);calls=calls+1;return -7 end,4294967295)
 m:AddCallback(1250,function()error('wrong subtype')end,9)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="coin_value"){
 const auto vtable=Address(module.data())+kEntityPickupVtableOffset;std::memcpy(entity,&vtable,8);entity[kEntityExistsOffset]=1;
 const unsigned type=5,variant=20;unsigned subtype=8;
 std::memcpy(entity+kEntityTypeOffset,&type,4);std::memcpy(entity+kEntityVariantOffset,&variant,4);std::memcpy(entity+kEntitySubTypeOffset,&subtype,4);
 NativeCallbackArguments args;args.filterByFirst=true;args.AddEntity(Address(entity));Event event{1250,EventKind::NativeBatch2};event.first=8;event.nativeArguments=&args;
 for(unsigned i=0;i<3;++i){const auto r=Dispatch(event);Check();if(i==0)assert(r.hasInteger&&r.integer==42);else assert(!r.hasInteger);}
 subtype=0xffffffffU;std::memcpy(entity+kEntitySubTypeOffset,&subtype,4);event.first=-1;
 const auto r=Dispatch(event);Check();assert(r.hasInteger&&r.integer==-7&&Number("calls")==4);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'coin_value'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
