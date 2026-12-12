"""Real Lua window geometry persists only on explicit cold paths."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
PREFIX=BASE[:BASE.index('int main()')].replace('static ImGuiInputFrame Press','[[maybe_unused]] static ImGuiInputFrame Press').replace('static void LuaNumber','[[maybe_unused]] static void LuaNumber')
DRIVER=PREFIX+r'''
#include "ports/save_file_port.hpp"
#include "lua_runtime_state.hpp"
#include <array>
#include <vector>
struct MemoryFiles:ISaveFilePort {
 std::string bytes;unsigned reads{},writes{};bool exists{},failWrite{};
 Status Read(std::string_view name,char* out,std::size_t capacity,std::size_t* size) noexcept override {
  assert(name=="imgui.ini");++reads;*size=bytes.size();if(!exists)return Status{StatusCode::NotFound};
  if(bytes.size()>capacity)return Status{StatusCode::CapacityExceeded};std::memcpy(out,bytes.data(),bytes.size());return Status::Ok();
 }
 Status Write(std::string_view name,std::string_view data) noexcept override {
  assert(name=="imgui.ini");++writes;if(failWrite)return Status{StatusCode::IoFailure};bytes=data;exists=true;return Status::Ok();
 }
 Status Remove(std::string_view) noexcept override{return Status{StatusCode::Unsupported};}
 Status Exists(const char*,bool*) noexcept override{return Status{StatusCode::Unsupported};}
};
static std::vector<std::array<float,8>> boxes;
static ImGuiPointerSample settingsPointer;
static ImGuiPointerSample Pointer()noexcept{return settingsPointer;}
static bool Quad(const float* xy,const float* color) noexcept {if(color[0]==0.125F){std::array<float,8> b;std::copy(xy,xy+8,b.begin());boxes.push_back(b);}return true;}
static void Run(lua_State* state,const char* script){if(luaL_dostring(state,script)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));std::abort();}}
static lua_State* Open(){auto* state=luaL_newstate();luaL_requiref(state,"_G",luaopen_base,1);lua_pop(state,1);RegisterRepentogonImGuiApi(state);return state;}
static void Close(lua_State* state){ResetRepentogonImGui(state);lua_close(state);}
static void Setup(lua_State* state,const char* label="Title###stable") {
 lua_pushstring(state,label);lua_setglobal(state,"title");
 Run(state,"ImGui.CreateWindow('w',title);ImGui.SetVisible('w',true);ImGui.Show();ImGui.SetColor('w',2,0.125,0,0,1);ImGui.AddText('w','body',false,'body')");
}
static void Check(float x,float y,float width,float height){boxes.clear();Draw();assert(!boxes.empty());const auto& b=boxes.back();assert(b[0]==x&&b[1]==y&&b[2]-b[0]==width&&b[5]-b[1]==height);}
int main(){
 const ImGuiGraphicsPort port{Quad,nullptr};SetRepentogonImGuiGraphicsPort(&port);
 MemoryFiles files;SetSessionSaveFilePort(&files);auto* state=Open();assert(files.reads==1&&files.writes==0);
 Setup(state);Check(60,60,300,100);
 Run(state,"ImGui.SetWindowPosition('w',123.75,145.9);ImGui.SetWindowSize('w',330.8,220.2)");Check(123,145,330,220);
 for(int i=0;i<120;++i){static_cast<void>(UpdateRepentogonImGui({}));Check(123,145,330,220);}
 assert(files.reads==1&&files.writes==0);
 Run(state,"ImGui.UpdateText('w','Changed###other');ImGui.UpdateText('w','Title###stable')");assert(files.writes==0);Check(123,145,330,220);
 Run(state,"ImGui.RemoveElement('body');ImGui.CreateWindow('not-open','not-open');ImGui.SetVisible('not-open',false)");assert(files.writes==0);
 Run(state,"ImGui.Hide()");assert(files.writes==1);assert(files.bytes.find("Pos=123,145")!=std::string::npos&&files.bytes.find("Size=330,220")!=std::string::npos);
 assert(files.bytes.find("Title")==std::string::npos&&files.bytes.find("stable")==std::string::npos); // no author names/paths serialized
 const auto saved=files.bytes;Close(state);assert(files.writes==1);
 state=Open();assert(files.reads==2);Setup(state,"Renamed###stable");Check(123,145,330,220);
 Run(state,"ImGui.SetVisible('w',false)");assert(files.bytes==saved&&files.writes==1);Close(state);
 // Explicit values override stored first-use values, including after a Render callback.
 state=Open();Setup(state);Run(state,"ImGui.SetWindowPosition('w',10,20);ImGui.SetWindowSize('w',400,240)");Check(10,20,400,240);Close(state);assert(files.writes==2);
 // Fixed PC WindowBeginEx still reads an existing record with NoSavedSettings;
 // its WriteAll excludes subsequent changes without deleting the previous entry.
 state=Open();Setup(state);Run(state,"ImGui.SetWindowFlags('w',256)");Check(10,20,400,240);
 Run(state,"ImGui.SetWindowPosition('w',70,80);ImGui.SetWindowSize('w',200,180)");Check(70,80,200,180);Close(state);assert(files.writes==2);
 state=Open();Setup(state);Check(10,20,400,240);Close(state);assert(files.writes==2);
 // Not-yet-reached windows must not create settings entries.
 state=Open();Run(state,"ImGui.CreateWindow('unseen','unseen');ImGui.SetWindowPosition('unseen',900,900)");Close(state);assert(files.writes==2);
 // New NoSavedSettings geometry never enters the file.
 state=Open();Setup(state,"Never saved");Run(state,"ImGui.SetWindowFlags('w',256)");Check(60,60,300,100);Close(state);assert(files.writes==2);
 // Failure preserves dirty state and retries at the next explicit cold action only.
 state=Open();Setup(state);Run(state,"ImGui.SetWindowPosition('w',11,22)");Check(11,22,400,240);files.failWrite=true;
 Run(state,"ImGui.Hide()");assert(files.writes==3);char storageError[256]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(storageError,sizeof(storageError)));assert(std::strstr(storageError,"ImGui settings"));for(int i=0;i<60;++i)static_cast<void>(UpdateRepentogonImGui({}));assert(files.writes==3);
 files.failWrite=false;assert(FlushRepentogonImGuiSettings());assert(files.writes==4&&files.bytes.find("Pos=11,22")!=std::string::npos);Close(state);
 // Corrupt input must not get silently replaced by a default geometry file.
 files.bytes="[Window][ID=zzzzzzzz]\nPos=1,2\nSize=3,4\nCollapsed=0\n";const auto broken=files.bytes;
 state=Open();Setup(state);Check(60,60,300,100);Close(state);assert(files.bytes==broken&&files.writes==4);

 MemoryFiles explicitFiles;SetSessionSaveFilePort(&explicitFiles);state=Open();Setup(state,"Auto###explicit");
 Run(state,"ImGui.SetWindowFlags('w',64);ImGui.SetWindowSize('w',480,260)");Check(60,60,480,260);
 boxes.clear();Draw();assert(boxes.back()[2]-boxes.back()[0]<480);
 Run(state,"ImGui.AddCallback('w',ImGuiCallback.Render,function()ImGui.SetWindowSize('w',420,250)end)");Check(60,60,420,250);Check(60,60,420,250);Close(state);

 state=Open();Setup(state,"Collapse###window");Run(state,"ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',300,180)");Check(0,0,300,180);
 SetRepentogonImGuiPointerReader(Pointer);settingsPointer={40,25,true,true,0,0,true};Draw();assert(captured.find("body")==std::string::npos);settingsPointer={};
 Close(state);assert(explicitFiles.bytes.find("Collapsed=1")!=std::string::npos);
 state=Open();Setup(state,"New caption###window");Check(0,0,300,44);assert(captured.find("body")==std::string::npos);
 Run(state,"ImGui.SetWindowSize('w',400,220);ImGui.SetWindowPosition('w',70,80)");Check(0,0,300,44);
 settingsPointer={40,25,true,true,0,0,true};Draw();settingsPointer={};Check(70,80,400,220);
 settingsPointer={110,105,true,true,0,0,true};Draw();settingsPointer={};Close(state);
 state=Open();Setup(state,"Collapse###window");Check(70,80,400,44);
 Run(state,"ImGui.SetWindowFlags('w',32)");Check(70,80,400,220);
 Run(state,"ImGui.SetWindowFlags('w',0)");settingsPointer={110,105,true,true,0,0,true};Draw();settingsPointer={};
 Run(state,"ImGui.SetWindowFlags('w',64);ImGui.UpdateText('body','changed size while collapsed')");Check(70,80,400,44);
 // A genuinely new native window identity cannot inherit another window's collapse.
 Run(state,"ImGui.SetWindowFlags('w',0);ImGui.UpdateText('w','Fresh###identity')");Check(60,60,300,100);
 Run(state,"ImGui.UpdateText('w','Return###window')");Check(70,80,400,44);
 Close(state);SetRepentogonImGuiPointerReader(nullptr);

 // A failed explicit removal still leaves dirty settings to retry at teardown,
 // even after the retained graph becomes empty.
 MemoryFiles removedFiles;SetSessionSaveFilePort(&removedFiles);state=Open();Setup(state);Check(60,60,300,100);
 removedFiles.failWrite=true;Run(state,"ImGui.RemoveElement('w')");assert(removedFiles.writes==1);
 removedFiles.failWrite=false;Close(state);assert(removedFiles.writes==2&&removedFiles.exists);

 // NoSavedSettings disables disk updates, not a native window's same-session
 // identity/geometry when Lua temporarily changes its title to another ID.
 MemoryFiles unsavedFiles;SetSessionSaveFilePort(&unsavedFiles);state=Open();Setup(state,"Unsaved###first");
 Run(state,"ImGui.SetWindowFlags('w',256);ImGui.SetWindowPosition('w',23,34);ImGui.SetWindowSize('w',360,230)");Check(23,34,360,230);
 Run(state,"ImGui.UpdateText('w','Other###second')");Check(60,60,300,100);
 Run(state,"ImGui.UpdateText('w','Back###first')");Check(23,34,360,230);
 Close(state);assert(unsavedFiles.writes==0);
 SetSessionSaveFilePort(nullptr);SetRepentogonImGuiGraphicsPort(nullptr);
}
'''
class ImGuiSettingsTests(unittest.TestCase):
 def test_ini_cold_io_and_restored_geometry(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
