"""Actual dock nodes persist through the same cold INI port, without invented bindings."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui_docking import DRIVER as DOCK,SOURCE
PREFIX=DOCK[:DOCK.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
DRIVER=PREFIX+r'''
int main(){
 const ImGuiGraphicsPort port{QuadDock,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);
 MemoryFiles center;SetSessionSaveFilePort(&center);auto* state=Open();SetupDock(state);Drag(500,170);Release(500,170);
 const auto reads=center.reads,writes=center.writes;for(int i=0;i<120;++i)Render();assert(center.reads==reads&&center.writes==writes);
 assert(FlushRepentogonImGuiSettings());assert(center.bytes.find("[Docking][Data]")!=std::string::npos);
 // Native custom writer: node topology/selection persists; Window DockId does not.
 assert(center.bytes.find("ID=0x00000001 Pos=350,20 Size=300,300 Selected=0x9AD984F4")!=std::string::npos);
 assert(center.bytes.find("DockId=")==std::string::npos);assert(center.bytes.find("[Window][A]")==std::string::npos);
 const auto saved=center.bytes;const auto cleanWrites=center.writes;assert(FlushRepentogonImGuiSettings()&&center.bytes==saved&&center.writes==cleanWrites);Close(state);
 state=Open();Run(state,"ImGui.CreateWindow('a','A');ImGui.SetVisible('a',true);ImGui.SetColor('a',2,0.111,0,0,1);ImGui.AddText('a','body-a');ImGui.CreateWindow('b','B');ImGui.SetVisible('b',true);ImGui.SetColor('b',2,0.222,0,0,1);ImGui.AddText('b','body-b');ImGui.Show()");Render();
 // No serialized window DockId means no startup membership association, as PC.
 assert(Find(0.111F)&&Find(0.222F));assert(captured.find("body-a")!=std::string::npos&&captured.find("body-b")!=std::string::npos);Close(state);
 MemoryFiles split;SetSessionSaveFilePort(&split);state=Open();SetupDock(state);Drag(455,170);Release(455,170);assert(FlushRepentogonImGuiSettings());
 assert(split.bytes.find("ID=0x00000001 Pos=350,20 Size=300,300 Split=X")!=std::string::npos);
 assert(split.bytes.find("ID=0x00000002 Parent=0x00000001 SizeRef=147,300 Selected=0x9AD984F4")!=std::string::npos);
 assert(split.bytes.find("ID=0x00000003 Parent=0x00000001 SizeRef=151,300 Selected=0xD2EA3400")!=std::string::npos);
 assert(split.bytes.find("DockId=")==std::string::npos);Close(state);
 MemoryFiles disabled;SetSessionSaveFilePort(&disabled);state=Open();SetupDock(state,256,256);Drag(500,170);Release(500,170);
 ImGuiInputFrame elapsed{};elapsed.elapsedMilliseconds=4999;static_cast<void>(UpdateRepentogonImGui(elapsed));assert(disabled.writes==0);elapsed.elapsedMilliseconds=1;static_cast<void>(UpdateRepentogonImGui(elapsed));assert(disabled.writes==1);assert(FlushRepentogonImGuiSettings()&&disabled.writes==1);
 assert(disabled.bytes.find("DockNode ID=")!=std::string::npos&&disabled.bytes.find("[Window]")==std::string::npos);Close(state);
 // With no serialized window DockId associations, pinned startup pruning
 // retires these orphan node settings even when no Lua window is shown.
 const auto beforePrune=disabled.writes;state=Open();assert(RepentogonImGuiNeedsRender());ImGuiInputFrame tick{};tick.elapsedMilliseconds=5000;static_cast<void>(UpdateRepentogonImGui(tick));
 assert(disabled.writes==beforePrune+1&&disabled.bytes.find("DockNode ID=")==std::string::npos);Close(state);
 SetSessionSaveFilePort(nullptr);SetRepentogonImGuiPointerReader(nullptr);SetRepentogonImGuiGraphicsPort(nullptr);
}
'''
class ImGuiDockSettingsTests(unittest.TestCase):
 def test_actual_cold_dock_ini_and_pinned_missing_window_binding(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
