"""Lua callbacks receive the PC phase arguments and return domains."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class MMorphCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="m_morph"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_M_MORPH_ACTIVE==1190)
 m:AddCallback(1190,function(_,p,id)
 assert(p and p.Type==1);calls=calls+1
 if id==42 then return false elseif id==43 then return true elseif id==44 then return -99 elseif id==45 then return 1.5 elseif id==46 then return '88' end
 end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="m_morph"){
 const unsigned playerType=1;std::memcpy(entity+kEntityTypeOffset,&playerType,4);entity[kEntityExistsOffset]=1;
 const auto vtable=Address(module.data())+kEntityPlayerVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 NativeCallbackArguments args;args.AddEntity(Address(entity));args.AddInteger(42);Event event{1190,EventKind::NativeBatch2};event.nativeArguments=&args;
 auto r=Dispatch(event);Check();assert(r.hasBoolean&&!r.boolean);
 args.items[1].integer=43;r=Dispatch(event);Check();assert(r.hasBoolean&&r.boolean);
 args.items[1].integer=44;r=Dispatch(event);Check();assert(r.hasInteger&&r.integer==-99);
 for(int id=45;id<=46;++id){args.items[1].integer=id;r=Dispatch(event);Check();assert(!r.hasInteger&&!r.hasBoolean);}
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'m_morph'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
