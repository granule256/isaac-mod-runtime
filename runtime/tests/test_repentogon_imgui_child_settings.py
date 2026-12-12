"""Reached child INI keys match the pinned Win32/MSVC + native ImGui oracle."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui_settings import DRIVER as SETTINGS,SOURCE
PREFIX=SETTINGS[:SETTINGS.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
DRIVER=PREFIX+r'''
#include "interfaces/lua/repentogon_imgui_settings.hpp"
struct ChildBox {float marker;std::array<float,8> xy;};
static std::vector<ChildBox> children;
static bool ChildQuad(const float* xy,const float* rgba) noexcept {
 if(rgba[0]>=0.221F&&rgba[0]<=0.224F){ChildBox b{rgba[0],{}};std::copy(xy,xy+8,b.xy.begin());children.push_back(b);}return true;
}
static const ChildBox& Box(float marker){for(const auto& b:children)if(b.marker==marker)return b;std::abort();}
static void Render(){children.clear();Draw();}
static void Build(lua_State* state,bool tabs=false){
 Run(state,"ImGui.CreateWindow('w','Root###stable');ImGui.SetVisible('w',true);ImGui.Show();ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',650,650)");
 if(tabs){Run(state,"ImGui.AddTabBar('w','bar');ImGui.AddTab('bar','tab','Tab');ImGui.AddElement('tab','tc',0,'TabChild');ImGui.SetWindowChildFlags('tc',5);ImGui.SetSize('tc',140,80);ImGui.SetColor('tc',3,0.224,0,0,1)");return;}
 Run(state,R"lua(
 ImGui.AddElement('w','a',0,'Child');ImGui.SetWindowChildFlags('a',13);ImGui.SetSize('a',240,180);ImGui.SetColor('a',3,0.221,0,0,1)
 ImGui.AddElement('a','inner',0,'Inner');ImGui.SetWindowChildFlags('inner',9);ImGui.SetSize('inner',100,70);ImGui.SetColor('inner',3,0.222,0,0,1)
 ImGui.AddElement('w','b',0,'Child');ImGui.SetWindowChildFlags('b',9);ImGui.SetSize('b',240,100);ImGui.SetColor('b',3,0.223,0,0,1)
 ImGui.AddElement('w','default',0,'Default');ImGui.SetSize('default',180,60)
 ImGui.AddElement('w','unreached',0,'BelowClip');ImGui.SetSize('unreached',180,60)
 ImGui.AddElement('w','no-save',0,'NoSave');ImGui.SetWindowChildFlags('no-save',13);ImGui.SetWindowFlags('no-save',256);ImGui.SetSize('no-save',180,60)
 )lua");
}
static void CheckEntry(const imgui_settings::Store& store,std::uint32_t key,float marker){
 const auto* g=store.Find(key);assert(g);const auto& b=Box(marker).xy;
 assert(g->x==static_cast<int>(b[0])&&g->y==static_cast<int>(b[1])&&g->width==static_cast<int>(b[2]-b[0])&&g->height==static_cast<int>(b[5]-b[1]));
}
int main(){
 const ImGuiGraphicsPort port{ChildQuad,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);
 MemoryFiles files;SetSessionSaveFilePort(&files);auto* state=Open();Build(state);Render();Render();
 assert(Box(0.221F).xy[2]-Box(0.221F).xy[0]==240);assert(Box(0.222F).xy[5]-Box(0.222F).xy[1]==70);
 for(int i=0;i<120;++i)Render();assert(files.reads==1&&files.writes==0);
 // Real resize of the child's right edge changes both draw geometry and SizeFull.
 const auto b=Box(0.221F).xy;settingsPointer={b[2]-2,b[1]+50,true,true};Render();settingsPointer.x+=30;Render();settingsPointer={};Render();
 assert(Box(0.221F).xy[2]-Box(0.221F).xy[0]==270);
 // Pending Lua flags have not reached BeginChild yet. The native writer sees
 // the last consumed window flags, so this reached resized child still saves.
 Run(state,"ImGui.SetWindowFlags('a',256)");
 assert(FlushRepentogonImGuiSettings());assert(files.writes==1);
 imgui_settings::Store disk;assert(disk.Load(&files).ok());
 // Golden final IDs emitted by the pinned native ImGui oracle using official
 // MSVC 32-bit byte-FNV hashes, not calculated by the helper under test.
 CheckEntry(disk,0x0e0f7b4eU,0.221F);CheckEntry(disk,0x0d7fe248U,0.222F);CheckEntry(disk,0x6094be5aU,0.223F);
 std::size_t records{},at{};while((at=files.bytes.find("[Window]",at))!=std::string::npos){++records;at+=8;}assert(records==4); // root + 3 resizable children only
 Run(state,"ImGui.SetWindowFlags('a',0)");Render();
 assert(files.bytes.find("Child")==std::string::npos&&files.bytes.find("Root")==std::string::npos);
 const auto before=files.bytes;Run(state,"ImGui.UpdateText('w','New caption###stable')");Render();assert(FlushRepentogonImGuiSettings());assert(files.bytes==before&&files.writes==1);
 // NoSavedSettings excludes a changed child while preserving its prior entry.
 Run(state,"ImGui.SetWindowFlags('a',256);ImGui.SetSize('a',300,180)");Render();assert(FlushRepentogonImGuiSettings());
 imgui_settings::Store excluded;assert(excluded.Load(&files).ok());assert(excluded.Find(0x0e0f7b4eU)->width==270);
 Close(state);
 // Pinned custom handler replaces native settings storage; BeginChild never
 // calls root WindowBeginEx. Startup child sizes do not restore from those INI
 // records: retain this actual PC quirk instead of adding invented behavior.
 state=Open();Build(state);Render();assert(Box(0.221F).xy[2]-Box(0.221F).xy[0]==240);Close(state);
 MemoryFiles tabFiles;SetSessionSaveFilePort(&tabFiles);state=Open();Build(state,true);Render();Render();assert(FlushRepentogonImGuiSettings());
 imgui_settings::Store tabDisk;assert(tabDisk.Load(&tabFiles).ok());CheckEntry(tabDisk,0x70b53056U,0.224F);Close(state);
 MemoryFiles clipped;SetSessionSaveFilePort(&clipped);state=Open();
 Run(state,"ImGui.CreateWindow('w','Root###stable');ImGui.SetVisible('w',true);ImGui.Show();ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',650,650);ImGui.AddElement('w','filler',0,'Filler');ImGui.SetSize('filler',500,800);ImGui.AddElement('w','a',0,'Child');ImGui.SetWindowChildFlags('a',13);ImGui.SetSize('a',240,180)");
 Render();assert(FlushRepentogonImGuiSettings());imgui_settings::Store unseen;assert(unseen.Load(&clipped).ok()&&!unseen.Find(0x0e0f7b4eU));Close(state);
 MemoryFiles autoFiles;SetSessionSaveFilePort(&autoFiles);state=Open();
 Run(state,"ImGui.CreateWindow('w','Root###stable');ImGui.SetVisible('w',true);ImGui.Show();ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',650,650);ImGui.AddElement('w','a',0,'Child');ImGui.SetWindowChildFlags('a',21);ImGui.SetSize('a',240,180);ImGui.SetColor('a',3,0.221,0,0,1)");
 Render();assert(!children.empty());assert(FlushRepentogonImGuiSettings());imgui_settings::Store automatic;assert(automatic.Load(&autoFiles).ok()&&!automatic.Find(0x0e0f7b4eU));Close(state);
 SetSessionSaveFilePort(nullptr);SetRepentogonImGuiPointerReader(nullptr);SetRepentogonImGuiGraphicsPort(nullptr);
}
'''
class ImGuiChildSettingsTests(unittest.TestCase):
 def test_native_child_ids_reached_geometry_and_no_saved_settings(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
