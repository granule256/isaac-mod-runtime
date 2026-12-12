"""Grid spawn descriptor arguments expire after dispatch while their real native writes survive."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class GridSpawnCallbackTests(unittest.TestCase):
 def test_parameter_overrides_native_descriptors_and_borrow_lifetime(self):
  source='#include "interfaces/lua/native_grid_desc.hpp"\n#include "interfaces/lua/api500_world.guards.hpp"\n'+fixture.RUNTIME_DRIVER
  source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="grid_spawn"){
 script+=R"lua(
 local descCalls,roomCalls=0,0
 m:AddCallback(1192,function(_,typ,variant,data,idx,seed,...)
  assert(typ==1 and variant==3 and data==7 and idx==5 and seed==4294967295 and select("#",...)==0);roomCalls=roomCalls+1
  if roomCalls==1 then return {"23",8,11,4294967295} end
  if roomCalls==2 then return false end
  return {}
 end,1)
 m:AddCallback(1100,function(_,typ,variant,data,idx,seed,desc)
  assert(typ==1 and variant==3 and data==7 and idx==5 and seed==4294967295)
  calls=calls+1
  if not desc then return {2,4,8,123} end
  assert(desc.Type==1 and desc.Variant==3 and desc.VarData==7 and desc.SpawnSeed==4294967295)
  HELD=desc;desc.State=9;descCalls=descCalls+1
  if descCalls==1 then return desc end
  desc.Type=5;desc.VarData=99;desc.SpawnSeed=123;table_reads=0
  return setmetatable({},{__index=function(_,key)table_reads=table_reads+1;if key==2 then return 8 end end})
 end,1)
 m:AddCallback(1100,function()error('wrong grid type')end,2)
 m:AddCallback(1227,function()assert(not pcall(function()return HELD.Type end));calls=calls+1 end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="grid_spawn"){
 for(const auto& layout:api500_world::kLayouts)std::memcpy(module.data()+layout.offset,layout.bytes.data(),16);
 NativeGridDesc desc{};desc.type=1;desc.variant=3;desc.varData=7;desc.seed=0xffffffffU;
 for(unsigned n=0;n<3;++n){
  const auto pointer=n?Address(&desc):0;
  NativeCallbackArguments args;args.filterByFirst=true;args.AddInteger(1);args.AddInteger(3);args.AddInteger(7);args.AddInteger(5);args.AddInteger(4294967295LL);args.AddGridDesc(pointer);
  Event event{1100,EventKind::NativeBatch2};event.first=1;event.second=3;event.third=7;event.fourth=-1;event.otherDescriptor=pointer;event.nativeArguments=&args;
  const auto r=Dispatch(event);Check();
  if(n==0)assert(r.hasTable&&r.first==2&&r.second==4&&r.third==8&&r.fourth==123);
  if(n==1)assert(r.hasObject&&r.object==Address(&desc)&&desc.state==9);
  if(n==2)assert(r.hasTable&&r.first==5&&r.second==8&&r.third==99&&r.fourth==123&&Number("table_reads")==5);
 }
 Dispatch({1227,EventKind::Global});Check();assert(Number("calls")==4);
 for(unsigned n=0;n<3;++n){
  NativeCallbackArguments args;args.filterByFirst=true;for(const auto value:{1LL,3LL,7LL,5LL,4294967295LL})args.AddInteger(value);
  Event event{1192,EventKind::NativeBatch2};event.first=1;event.second=3;event.third=7;event.fourth=-1;event.nativeArguments=&args;
  const auto r=Dispatch(event);
  if(n==0){Check();assert(r.hasTable&&r.first==23&&r.second==8&&r.third==11&&r.fourth==-1);}
  if(n==1){Check();assert(r.hasBoolean&&!r.boolean);}
  if(n==2)assert(r.failed&&LuaRuntime::TakeCallbackError());
 }

 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'grid_spawn'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
