"""Real Lua drag docking, tabs, splits, undocking and flag/color consumption."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui_settings import DRIVER as SETTINGS,SOURCE
PREFIX=SETTINGS[:SETTINGS.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
DRIVER=PREFIX+r'''
struct DockQuad {std::array<float,8> xy;std::array<float,4> rgba;};
static std::vector<DockQuad> dockQuads;
static imgui_input::Snapshot dockKeys;
static imgui_input::Snapshot Keys()noexcept{return dockKeys;}
static bool QuadDock(const float* xy,const float* color)noexcept{DockQuad q;std::copy(xy,xy+8,q.xy.begin());std::copy(color,color+4,q.rgba.begin());dockQuads.push_back(q);return true;}
static const DockQuad* Find(float marker){for(const auto& q:dockQuads)if(q.rgba[0]==marker)return &q;return nullptr;}
static void Render(float x=0,float y=0,bool down=false){settingsPointer={x,y,true,down};dockQuads.clear();Draw();}
static void Rect(float marker,float x,float y,float w,float h){const auto* q=Find(marker);assert(q);if(q->xy[0]!=x||q->xy[1]!=y||q->xy[2]-q->xy[0]!=w||q->xy[5]-q->xy[1]!=h)std::fprintf(stderr,"marker %.3f actual %.0f,%.0f/%.0f,%.0f expected %.0f,%.0f/%.0f,%.0f\n",marker,q->xy[0],q->xy[1],q->xy[2]-q->xy[0],q->xy[5]-q->xy[1],x,y,w,h);assert(q->xy[0]==x&&q->xy[1]==y&&q->xy[2]-q->xy[0]==w&&q->xy[5]-q->xy[1]==h);}
static void SetupDock(lua_State* state,unsigned sourceFlags=0,unsigned targetFlags=0){
 RegisterRepentogonImGuiApi(state); // independent native-context scenario
 Run(state,R"lua(
 ImGui.Reset();ImGui.CreateWindow('a','A');ImGui.SetVisible('a',true);ImGui.SetWindowPosition('a',20,20);ImGui.SetSize('a',220,180);ImGui.SetColor('a',2,0.111,0,0,1);ImGui.AddText('a','body-a')
 ImGui.CreateWindow('b','B');ImGui.SetVisible('b',true);ImGui.SetWindowPosition('b',350,20);ImGui.SetSize('b',300,300);ImGui.SetColor('b',2,0.222,0,0,1);ImGui.AddText('b','body-b');ImGui.SetColor('b',42,0.421,0.2,0.3,1)
 ImGui.SetColor('a',36,0.362,0,0,1);ImGui.SetColor('a',37,0.372,0,0,1);ImGui.SetColor('a',39,0.362,0,0,1);ImGui.SetColor('a',40,0.372,0,0,1)
 ImGui.SetColor('b',36,0.361,0,0,1);ImGui.SetColor('b',37,0.371,0,0,1);ImGui.SetColor('b',39,0.361,0,0,1);ImGui.SetColor('b',40,0.371,0,0,1)
 ImGui.SetColor('a',35,0.352,0,0,1);ImGui.SetColor('b',35,0.351,0,0,1)
 ImGui.SetColor('a',43,0.431,0,0,1);ImGui.SetColor('b',43,0.431,0,0,1);ImGui.Show()
 )lua");lua_pushinteger(state,sourceFlags);lua_setglobal(state,"sourceFlags");lua_pushinteger(state,targetFlags);lua_setglobal(state,"targetFlags");Run(state,"ImGui.SetWindowFlags('a',sourceFlags);ImGui.SetWindowFlags('b',targetFlags)");for(int i=0;i<3;++i)Render();
}
static void Drag(float x,float y){Render(100,30);Render(100,30,true);Render(110,31,true);for(int i=0;i<5;++i)Render(x,y,true);}
static void Release(float x,float y){for(int i=0;i<3;++i)Render(x,y,false);}
int main(){
 const ImGuiGraphicsPort port{QuadDock,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);auto* state=Open();
 SetupDock(state);Drag(500,170);const auto* preview=Find(0.421F);assert(preview&&preview->rgba[3]>0&&preview->rgba[3]<=1);Release(500,170);
 Rect(0.111F,350,20,300,300);assert(!Find(0.222F));assert(captured.find("body-a")!=std::string::npos&&captured.find("body-b")==std::string::npos);assert(!Find(0.431F));
 const auto* tab=Find(0.361F);assert(tab);const float tx=(tab->xy[0]+tab->xy[2])*0.5F,ty=(tab->xy[1]+tab->xy[5])*0.5F;Render(tx,ty,true);Render(tx,ty);Rect(0.222F,350,20,300,300);assert(!Find(0.111F)&&captured.find("body-b")!=std::string::npos);
 assert(Find(0.351F));Render();tab=Find(0.371F);assert(tab);const float bx=(tab->xy[0]+tab->xy[2])*0.5F,by=(tab->xy[1]+tab->xy[5])*0.5F;Render(bx,by,true);for(int i=0;i<3;++i)Render(880,440,true);Release(880,440);assert(Find(0.111F)&&Find(0.222F));assert(Find(0.222F)->xy[0]!=350||Find(0.222F)->xy[1]!=20);assert(!Find(0.431F));
 // Native oracle: preview uses ItemInnerSpacing=4, queued ratio divides by
 // 300, then actual tree applies it to DockingSeparatorSize=2 -> 147 / 151.
 SetupDock(state);Drag(455,170);Release(455,170);Rect(0.111F,350,20,147,300);Rect(0.222F,499,20,151,300);
 // Both payload and target NoDocking block real merge/preview.
 SetupDock(state,1U<<19);Drag(500,170);assert(!Find(0.421F));Release(500,170);assert(Find(0.111F)&&Find(0.222F));
 SetupDock(state,0,1U<<19);Drag(500,170);assert(!Find(0.421F));Release(500,170);assert(Find(0.111F)&&Find(0.222F));
 // New NoDocking detaches an already docked tab; hidden/removed members do not
 // leave a phantom empty background or retain a dangling selected-tab handle.
 SetupDock(state);Drag(500,170);Release(500,170);Run(state,"ImGui.SetWindowFlags('a',524288)");Render();assert(Find(0.111F)&&Find(0.222F));
 SetupDock(state);Drag(500,170);Release(500,170);Run(state,"ImGui.SetVisible('a',false)");Render();assert(!Find(0.111F)&&Find(0.222F));Run(state,"ImGui.RemoveElement('a')");Render();assert(Find(0.222F)&&!Find(0.431F));
 SetupDock(state);Drag(455,170);Release(455,170);Render(498,120,true);Render(518,120,true);Release(518,120);Rect(0.111F,350,20,167,300);Rect(0.222F,519,20,131,300);
 // The floating node host, rather than one member, owns the resize grip.
 SetupDock(state);Drag(500,170);Release(500,170);Render(648,318,true);Render(748,418,true);Release(748,418);Rect(0.111F,350,20,400,400);
 // Drag the blank host title area, carrying the whole tab group into C.
 SetupDock(state);Drag(500,170);Release(500,170);Render(600,35,true);Render(650,85,true);Release(650,85);Rect(0.111F,400,70,300,300);
 Run(state,"ImGui.CreateWindow('c','C');ImGui.SetVisible('c',true);ImGui.SetWindowPosition('c',700,20);ImGui.SetSize('c',300,300);ImGui.SetColor('c',2,0.333,0,0,1);ImGui.SetColor('c',36,0.363,0,0,1);ImGui.SetColor('c',39,0.363,0,0,1)");Render();Render();
 Render(650,85,true);for(int i=0;i<4;++i)Render(850,170,true);Release(850,170);Rect(0.111F,700,20,300,300);assert(!Find(0.222F)&&!Find(0.333F)&&Find(0.361F)&&Find(0.363F));
 // Reordering inside the tab bar must not extract a non-edge tab.
 SetupDock(state);Drag(500,170);Release(500,170);const auto oldA=*Find(0.372F),oldB=*Find(0.361F);
 Render((oldA.xy[0]+oldA.xy[2])*0.5F,30,true);Render(oldB.xy[0]+4,30,true);Release(oldB.xy[0]+4,30);Render();assert(!Find(0.222F)&&Find(0.372F)->xy[0]<Find(0.361F)->xy[0]);
 // Default ConfigDockingWithShift=false: Shift suppresses drag/drop.
 SetupDock(state);SetRepentogonImGuiKeyReader(Keys);dockKeys.Set(528);static_cast<void>(UpdateRepentogonImGui({}));Drag(500,170);assert(!Find(0.421F));Release(500,170);assert(Find(0.111F)&&Find(0.222F));dockKeys={};static_cast<void>(UpdateRepentogonImGui({}));SetRepentogonImGuiKeyReader(nullptr);
 // Flags set by the root Render callback are consumed by that same Begin.
 SetupDock(state);Drag(500,170);Release(500,170);Run(state,"ImGui.AddCallback('a',ImGuiCallback.Render,function()ImGui.SetWindowFlags('a',524288)end)");Render();assert(Find(0.111F)&&Find(0.222F));
 Close(state);SetRepentogonImGuiPointerReader(nullptr);SetRepentogonImGuiGraphicsPort(nullptr);
}
'''
class ImGuiDockingTests(unittest.TestCase):
 def test_overlapping_hosts_and_floating_window_use_frontmost_hit(self):
  prefix=DRIVER[:DRIVER.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
  driver=prefix+r'''
int main(){const ImGuiGraphicsPort port{QuadDock,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);auto* state=Open();SetupDock(state);Drag(500,170);Release(500,170);
Run(state,"ImGui.CreateWindow('c','C');ImGui.SetVisible('c',true);ImGui.SetWindowPosition('c',700,20);ImGui.SetSize('c',220,180);ImGui.SetColor('c',2,0.333,0,0,1);ImGui.AddText('c','body-c');ImGui.CreateWindow('d','D');ImGui.SetVisible('d',true);ImGui.SetWindowPosition('d',960,20);ImGui.SetSize('d',220,180);ImGui.SetColor('d',2,0.444,0,0,1);ImGui.AddText('d','body-d')");Render();Render();
Render(750,30);Render(750,30,true);Render(760,31,true);for(int i=0;i<5;++i)Render(1070,110,true);Release(1070,110);assert(Find(0.333F)&&!Find(0.444F));
SetRepentogonImGuiKeyReader(Keys);dockKeys.Set(528);static_cast<void>(UpdateRepentogonImGui({}));Render(1130,30);Render(1130,30,true);for(int i=0;i<4;++i)Render(520,30,true);Release(520,30);dockKeys={};static_cast<void>(UpdateRepentogonImGui({}));Render();Rect(0.333F,350,20,220,180);
Render(398,42,true);Release(398,42);assert(captured.find("body-d")!=std::string::npos&&captured.find("body-c")==std::string::npos);assert(Find(0.111F)&&!Find(0.222F));
SetupDock(state);Drag(500,170);Release(500,170);Run(state,"ImGui.CreateWindow('c','C');ImGui.SetWindowFlags('c',4);ImGui.SetVisible('c',true);ImGui.SetWindowPosition('c',350,20);ImGui.SetSize('c',300,300);ImGui.SetColor('c',2,0.333,0,0,1)");Render();Render();
std::size_t tab{},front{};for(std::size_t i=0;i<dockQuads.size();++i){if(dockQuads[i].rgba[0]==0.361F)tab=i;if(dockQuads[i].rgba[0]==0.333F)front=i;}assert(front>tab);
Render(398,42,true);Release(398,42);assert(Find(0.111F)&&!Find(0.222F)&&Find(0.333F));Close(state);SetRepentogonImGuiKeyReader(nullptr);}
'''
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=driver)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
 def test_no_focus_root_is_painted_once(self):
  prefix=DRIVER[:DRIVER.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
  driver=prefix+r'''
int main(){const ImGuiGraphicsPort port{QuadDock,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);auto* state=Open();
Run(state,"ImGui.CreateWindow('a','A');ImGui.SetWindowFlags('a',4096);ImGui.SetVisible('a',true);ImGui.SetWindowPosition('a',20,20);ImGui.SetSize('a',220,180);ImGui.SetColor('a',2,0.111,0,0,1);ImGui.Show()");Render();unsigned count{};for(const auto& q:dockQuads)count+=q.rgba[0]==0.111F;assert(count==1);Rect(0.111F,20,20,220,180);Close(state);}
'''
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=driver)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
 def test_clipped_source_cannot_start_invisible_drag(self):
  prefix=DRIVER[:DRIVER.index('int main(){')].replace('static ', '[[maybe_unused]] static ')
  driver=prefix+r'''
int main(){const ImGuiGraphicsPort port{QuadDock,nullptr};SetRepentogonImGuiGraphicsPort(&port);SetRepentogonImGuiPointerReader(Pointer);auto* state=Open();SetupDock(state);
Run(state,"ImGui.SetWindowPosition('a',-100,20)");Render();Render(-50,30);Render(-50,30,true);Render(-40,31,true);for(int i=0;i<4;++i)Render(500,170,true);assert(!Find(0.421F));Release(500,170);assert(Find(0.111F)&&Find(0.222F));assert(Find(0.111F)->xy[0]==-100);Close(state);}
'''
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=driver)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
 def test_drag_tabs_split_undock_flags_and_actual_colors(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
