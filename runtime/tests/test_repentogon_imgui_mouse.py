"""A physical mouse snapshot drives Lua coordinates and wheel scrolling once."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
PREFIX=BASE[:BASE.index('int main()')].replace('static ImGuiInputFrame Press','[[maybe_unused]] static ImGuiInputFrame Press')
DRIVER=PREFIX+r'''
#include "lua_object_handles.hpp"
static ImGuiMouseSample sample{100,100,0,0,true,false};
static ImGuiMouseSample Mouse()noexcept{return sample;}
static void MousePosition(lua_State* state) {
 lua_getglobal(state,"ImGui");lua_getfield(state,-1,"GetMousePosition");lua_remove(state,-2);
 assert(lua_pcall(state,0,1,0)==LUA_OK);auto* p=static_cast<LuaRuntime::VectorHandle*>(lua_touserdata(state,-1));
 assert(p&&p->x==100&&p->y==100);lua_pop(state,1);
}
int main(){
 auto* state=luaL_newstate();luaL_requiref(state,"_G",luaopen_base,1);lua_pop(state,1);RegisterRepentogonImGuiApi(state);
 SetRepentogonImGuiMouseReader(Mouse);
 if(luaL_dostring(state,R"lua(
ImGui.CreateWindow('w','Wheel');ImGui.SetVisible('w',true);ImGui.Show();ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',300,160)
for i=1,30 do ImGui.AddText('w','row '..i,false,'row'..i)end
)lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
 MousePosition(state);Draw();assert(captured.find("row 1\n")!=std::string::npos);
 sample.wheelY=-2;MousePosition(state);MousePosition(state); // Lua reads do not steal pending wheel events
 Draw();assert(captured.find("row 1\n")==std::string::npos);const auto once=captured;
 Draw();assert(captured==once); // repeated native samples are not replayed
 LuaNumber(state,"ImGui.SetWindowFlags('w',16)==nil");sample.wheelY=-4;Draw();assert(captured==once);
 LuaNumber(state,"ImGui.SetWindowFlags('w',0)==nil");Draw();assert(captured==once); // discarded movement cannot appear after re-enabling
 sample.wheelY=-5;Draw();assert(captured!=once);
 SetRepentogonImGuiMouseReader(nullptr);ResetRepentogonImGui(state);lua_close(state);
}
'''
class ImGuiMouseTests(unittest.TestCase):
 def test_mouse_coordinates_and_wheel_draw_consumption(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
