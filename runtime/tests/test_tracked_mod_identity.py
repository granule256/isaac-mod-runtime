"""Storage groups use registration roots and reject successfully unloaded references."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class TrackedModIdentityTests(unittest.TestCase):
 def test_root_aliases_name_changes_invalid_objects_and_unload(self):
  source='#include "interfaces/lua/mod_lifecycle_api.hpp"\n'+fixture.RUNTIME_DRIVER
  source=source.replace('static void Extensions(lua_State* state) noexcept {',r'''static int Identity(lua_State* state){if(!PushTrackedModIdentity(state,1))lua_pushnil(state);return 1;}
static void Extensions(lua_State* state) noexcept {
 lua_pushcfunction(state,Identity);lua_setglobal(state,"_identity");
 lua_pushcfunction(state,UnloadTrackedModRoot);lua_setglobal(state,"_unloadRoot");''',1)
  source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="mod_identity"){
 script+=R"lua(
 local make=assert(load("return RegisterMod('Same',1),RegisterMod('Alias',1)","@rom:/isaac_mods/mods/Alpha/main.lua"))
 local a,alias=make()
 local b=assert(load("return RegisterMod('Same',1)","@rom:/isaac_mods/mods/Beta/main.lua"))()
 assert(_identity(a)=='rom:/isaac_mods/mods/Alpha' and _identity(alias)==_identity(a))
 assert(_identity(b)=='rom:/isaac_mods/mods/Beta' and _identity({Name='Same'})==nil)
 a.Name='Changed';assert(_identity(a)==_identity(alias) and _identity(m)=='')
 local ok,err=_unloadRoot('rom:/isaac_mods/mods/Alpha');assert(ok,tostring(err))
 assert(_identity(a)==nil and _identity(alias)==nil and _identity(b)~=nil)
 local failed=function()error('expected unload failure')end
 b:AddCallback(ModCallbacks.MC_PRE_MOD_UNLOAD,failed)
 local removed=_unloadRoot('rom:/isaac_mods/mods/Beta')
 assert(not removed and _identity(b)=='rom:/isaac_mods/mods/Beta')
 b:RemoveCallback(ModCallbacks.MC_PRE_MOD_UNLOAD,failed)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'mod_identity'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
