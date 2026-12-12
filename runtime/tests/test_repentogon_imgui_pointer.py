"""The overlay reads its live pointer while game input is captured."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
PREFIX=BASE[:BASE.index('int main()')].replace('static ImGuiInputFrame Press','[[maybe_unused]] static ImGuiInputFrame Press').replace('static void Draw()','[[maybe_unused]] static void Draw()').replace('static void LuaNumber','[[maybe_unused]] static void LuaNumber')
DRIVER=PREFIX+r'''
#include "lua_object_handles.hpp"
static ImGuiPointerSample sample;
static ImGuiPointerSample Pointer()noexcept{return sample;}
static void Check(lua_State* state,float x,float y){
 lua_getglobal(state,"ImGui");lua_getfield(state,-1,"GetMousePosition");lua_remove(state,-2);
 assert(lua_pcall(state,0,1,0)==LUA_OK);
 assert(lua_isuserdata(state,-1));auto* p=static_cast<LuaRuntime::VectorHandle*>(lua_touserdata(state,-1));
 assert(p->x==x&&p->y==y);lua_pop(state,1);
}
int main(){
 auto* state=luaL_newstate();luaL_requiref(state,"_G",luaopen_base,1);lua_pop(state,1);RegisterRepentogonImGuiApi(state);
 SetRepentogonImGuiPointerReader(Pointer);
 sample={300,150,false,false};Check(state,300,150);
 SetRepentogonImGuiVisible(true);Check(state,-1,-1);
 sample={320,180,true,true};Check(state,320,180);
 SetRepentogonImGuiVisible(false);sample={400,200,true,false};Check(state,400,200);
 SetRepentogonImGuiPointerReader(nullptr);ResetRepentogonImGui(state);lua_close(state);
}
'''
class ImGuiPointerTests(unittest.TestCase):
 def test_visible_invalid_and_hidden_live_pointer(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
