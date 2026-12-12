"""Real Lua geometry autosaves at first dirty + 5 seconds, with bounded retries."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui_settings import DRIVER as SETTINGS,SOURCE
PREFIX=SETTINGS[:SETTINGS.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
DRIVER=PREFIX+r'''
static void Tick(unsigned ms){ImGuiInputFrame frame{};frame.elapsedMilliseconds=ms;static_cast<void>(UpdateRepentogonImGui(frame));}
static std::uint64_t clockMs=1000;
static std::uint64_t Clock()noexcept{return clockMs;}
int main(){const ImGuiGraphicsPort port{Quad,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);
 MemoryFiles files;SetSessionSaveFilePort(&files);auto* state=Open();Setup(state);Check(60,60,300,100);assert(FlushRepentogonImGuiSettings());const auto original=files.bytes;const auto writes=files.writes,reads=files.reads;
 for(unsigned i=0;i<600;++i){Run(state,"ImGui.UpdateText('w','caption###stable')");Tick(16);Check(60,60,300,100);}assert(files.writes==writes&&files.reads==reads&&files.bytes==original);
 // Real title-bar drag; continuous changes must not postpone the first deadline.
 settingsPointer={100,70,true,true};Draw();settingsPointer={150,90,true,true};Draw();Tick(4000);settingsPointer={170,100,true,true};Draw();assert(files.writes==writes);
 Tick(999);assert(files.writes==writes);Tick(1);assert(files.writes==writes+1&&files.bytes.find("Pos=130,90")!=std::string::npos);settingsPointer={};Draw();
 Tick(12000);assert(files.writes==writes+1); // clean deadline does no I/O
 Run(state,"ImGui.SetWindowFlags('w',256);ImGui.SetWindowPosition('w',400,300)");Check(400,300,300,100);Tick(10000);assert(files.writes==writes+1);
 Run(state,"ImGui.SetWindowFlags('w',0);ImGui.SetWindowPosition('w',500,300)");Check(500,300,300,100);files.failWrite=true;Tick(5000);assert(files.writes==writes+2);
 for(unsigned i=0;i<400;++i)Tick(1);assert(files.writes==writes+2);files.failWrite=false;Tick(4599);assert(files.writes==writes+2);Tick(1);assert(files.writes==writes+3&&files.bytes.find("Pos=500,300")!=std::string::npos);
 // A failed explicit hide keeps a pending timer, even with no visible UI.
 Run(state,"ImGui.SetWindowPosition('w',550,320)");Check(550,320,300,100);files.failWrite=true;Run(state,"ImGui.Hide()");const auto failed=files.writes;assert(RepentogonImGuiNeedsRender());files.failWrite=false;
 Tick(4999);assert(files.writes==failed);Tick(1);assert(files.writes==failed+1&&files.bytes.find("Pos=550,320")!=std::string::npos);
 Close(state);
 // Production also advances from Draw itself, even without a console Update.
 MemoryFiles rendered;SetSessionSaveFilePort(&rendered);SetRepentogonImGuiClockReader(Clock);state=Open();Setup(state);Check(60,60,300,100);assert(FlushRepentogonImGuiSettings());
 Run(state,"ImGui.SetWindowPosition('w',123,145)");Check(123,145,300,100);const auto baseline=rendered.writes;
 clockMs=5999;Draw();assert(rendered.writes==baseline);clockMs=6000;Draw();assert(rendered.writes==baseline+1&&rendered.bytes.find("Pos=123,145")!=std::string::npos);
 Run(state,"ImGui.SetWindowPosition('w',200,250)");Check(200,250,300,100);rendered.failWrite=true;Run(state,"ImGui.Hide()");const auto hidden=rendered.writes;rendered.failWrite=false;
 clockMs=11000;static_cast<void>(DrawRepentogonImGui({0,0,1280,720,1}));assert(rendered.writes==hidden+1&&rendered.bytes.find("Pos=200,250")!=std::string::npos);
 Close(state);SetRepentogonImGuiClockReader(nullptr);SetSessionSaveFilePort(nullptr);SetRepentogonImGuiPointerReader(nullptr);SetRepentogonImGuiGraphicsPort(nullptr);
}
'''
class ImGuiSettingsTimerTests(unittest.TestCase):
 def test_first_dirty_deadline_no_saved_and_hidden_retry(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
