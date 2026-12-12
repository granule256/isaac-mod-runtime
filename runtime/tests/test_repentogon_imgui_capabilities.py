"""Exercise retained input, window policies and style consumers through Lua/rendering."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
PREFIX=BASE[:BASE.index('int main()')].replace('static ImGuiInputFrame Press','[[maybe_unused]] static ImGuiInputFrame Press').replace('static void Draw()','[[maybe_unused]] static void Draw()').replace('static void LuaNumber','[[maybe_unused]] static void LuaNumber')
PREFIX=PREFIX.replace('const char* text, float, float, float, const float* rgba)','const char* text, float x, float y, float, const float* rgba)').replace('    captured.append(text ? text : "");','    textPositions.push_back({x,y,rgba[0]});\n    captured.append(text ? text : "");')
PREFIX=PREFIX.replace('static std::string captured;','#include <array>\n#include <vector>\nstatic std::vector<std::array<float,3>> textPositions;\nstatic std::string captured;')
DRIVER=PREFIX+r'''
#include "interfaces/lua/repentogon_imgui_style.hpp"
#include <array>
#include <vector>
#include <cmath>
struct Quad{std::array<float,8> xy;std::array<float,4> rgba;};
static std::vector<Quad> quads;

static ImGuiPointerSample pointer;
static imgui_input::Snapshot keys;
static ImGuiPointerSample Pointer() noexcept{return pointer;}
static imgui_input::Snapshot Keys() noexcept{return keys;}
static bool QuadDraw(const float* xy,const float* rgba) noexcept{
 const auto area=[](const float* p,int a,int b,int c){return (p[2*b]-p[2*a])*(p[2*c+1]-p[2*a+1])-(p[2*b+1]-p[2*a+1])*(p[2*c]-p[2*a]);};
 assert(area(xy,0,1,2)>0&&area(xy,2,1,3)>0&&"native quad backend requires two nondegenerate triangles");
 Quad quad;std::copy(xy,xy+8,quad.xy.begin());std::copy(rgba,rgba+4,quad.rgba.begin());quads.push_back(quad);return true;
}
static const Quad* FindQuad(float red){for(const auto& q:quads)if(q.rgba[0]==red)return &q;return nullptr;}
static void Run(lua_State* state,const char* script){if(luaL_dostring(state,script)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));std::abort();}}
static void Render(){quads.clear();textPositions.clear();Draw();}
int main(){
 auto* state=luaL_newstate();luaL_requiref(state,"_G",luaopen_base,1);lua_pop(state,1);
 RegisterRepentogonImGuiApi(state);SetRepentogonImGuiKeyReader(Keys);SetRepentogonImGuiPointerReader(Pointer);
 const ImGuiGraphicsPort graphics{QuadDraw,nullptr};SetRepentogonImGuiGraphicsPort(&graphics);
 Run(state,R"lua(
ImGui.CreateWindow('w','PolicyWindow');ImGui.Show();ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0)
assert(ImGui.GetWindowFlags('w')==0 and ImGui.GetWindowChildFlags('w')==1)
ImGui.SetWindowFlags('w',-1);assert(ImGui.GetWindowFlags('w')==0x7fffff)
ImGui.SetWindowChildFlags('w',-1);assert(ImGui.GetWindowChildFlags('w')==-1)
ImGui.SetWindowFlags('w',1);ImGui.SetWindowChildFlags('w',2)
assert(ImGui.GetWindowChildFlags('w')==2)
ImGui.AddText('w','policy body',false,'body')
assert(not pcall(ImGui.GetWindowFlags,'body'))
assert(not pcall(ImGui.SetWindowChildFlags,'body',0))
)lua");
 Render();assert(captured.find("PolicyWindow")==std::string::npos&&captured.find("policy body")!=std::string::npos);
 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Keys');ImGui.Show();ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0)
calls=0;code=0;name=''
ImGui.AddInputKeyboard('w','key','Keyboard',function(c,n)calls=calls+1;code=c;name=n end,546)
ImGui.AddInputController('w','pad','Controller',function(c,n)calls=calls+1;code=c;name=n end,632)
)lua");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));keys.Set(546);
 assert(UpdateRepentogonImGui({}));LuaNumber(state,"calls==1 and code==65 and name=='A'");
 assert(!UpdateRepentogonImGui({}));LuaNumber(state,"calls==1"); // held keys do not retrigger an inactive capture
 keys={};assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));
 assert(UpdateRepentogonImGui({}));LuaNumber(state,"calls==1"); // released keyboard has no candidate
 keys.Set(526);assert(UpdateRepentogonImGui({}));keys={};keys.Set(547);
 assert(!UpdateRepentogonImGui({}));LuaNumber(state,"calls==1"); // Escape cancels without edit
 keys={};assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));keys.Set(634);assert(UpdateRepentogonImGui({}));
 LuaNumber(state,"calls==2 and code==4 and name=='GamepadFaceLeft'");
 keys={};assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));keys.Set(646);assert(UpdateRepentogonImGui({}));
 Render();LuaNumber(state,"calls==2");assert(captured.find("GamepadL3")!=std::string::npos);
 keys={};assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));keys.Set(647);assert(UpdateRepentogonImGui({}));
 Render();LuaNumber(state,"calls==2");assert(captured.find("GamepadR3")!=std::string::npos);
 Run(state,"ImGui.UpdateData('pad',ImGuiData.Value,633)");Render();assert(captured.find("GamepadBack")!=std::string::npos);keys={};
 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Flags');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0)
ImGui.SetWindowSize('w',300,180);ImGui.SetColor('w',2,0.101,0,0,1)
ImGui.AddButton('w','button','Action',function()clicks=(clicks or 0)+1 end)
ImGui.SetColor('button',22,0.102,0,0,1)
ImGui.SetColor('button',23,0.103,0,0,1);ImGui.SetColor('button',24,0.104,0,0,1)
ImGui.SetColor('w',5,0.105,0,0,1);ImGui.SetColor('w',6,0.106,0,0,1)
ImGui.SetColor('w',11,0.107,0,0,1);ImGui.SetColor('w',12,0.108,0,0,1)
ImGui.SetColor('w',29,0.112,0,0,1);ImGui.SetColor('w',30,0.113,0,0,1)
ImGui.SetColor('w',31,0.109,0,0,1);ImGui.SetColor('w',32,0.110,0,0,1);ImGui.SetColor('w',33,0.111,0,0,1)
ImGui.SetWindowFlags('w',1<<16)
)lua");
 assert(!UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"clicks==nil");
 Render();assert(FindQuad(0.101F)&&FindQuad(0.102F)&&FindQuad(0.105F)&&FindQuad(0.106F)&&FindQuad(0.107F)&&FindQuad(0.109F));
 pointer={35,48,true,false};Render();assert(FindQuad(0.103F));
 pointer.pressed=true;Render();assert(FindQuad(0.104F));LuaNumber(state,"clicks==1");
 pointer.pressed=false;Render();Run(state,"ImGui.SetWindowFlags('w',(1<<9)|(1<<16))");pointer.pressed=true;Render();LuaNumber(state,"clicks==1");assert(!FindQuad(0.104F));
 pointer={};Render();Run(state,"ImGui.SetWindowFlags('w',1<<7)");Render();assert(!FindQuad(0.101F));for(const auto& q:quads)if(q.rgba[0]==0.105F||q.rgba[0]==0.106F)assert(q.xy[0]>=28&&q.xy[1]>=44);
 Run(state,"ImGui.SetWindowFlags('w',1<<1)");Render();assert(!FindQuad(0.109F));
 Run(state,"ImGui.SetWindowFlags('w',0)");pointer={296,80,true,false};Render();assert(FindQuad(0.112F));pointer.pressed=true;Render();assert(FindQuad(0.113F));pointer={};Render();pointer={296,176,true,false};Render();assert(FindQuad(0.110F));
 pointer.pressed=true;Render();assert(FindQuad(0.111F));pointer={};Render();
 // Title double-click collapses, NoCollapse preserves the content.
 pointer={40,25,true,true,0,0,true};Render();assert(captured.find("Action")==std::string::npos&&FindQuad(0.108F));
 pointer={};Render();pointer={40,25,true,true,0,0,true};Render();assert(captured.find("Action")!=std::string::npos);
 pointer={};Render();Run(state,"ImGui.SetWindowFlags('w',1<<5)");pointer={40,25,true,true,0,0,true};Render();assert(captured.find("Action")!=std::string::npos);
 // Window movement uses held pointer deltas, and NoMove blocks it.
 pointer={};Render();Run(state,"ImGui.SetWindowFlags('w',0)");pointer={40,20,true,true};Render();pointer={60,30,true,true};Render();assert(FindQuad(0.101F)->xy[0]==20&&FindQuad(0.101F)->xy[1]==10);
 pointer={};Render();Run(state,"ImGui.SetWindowFlags('w',1<<2)");pointer={50,30,true,true};Render();pointer={100,60,true,true};Render();assert(FindQuad(0.101F)->xy[0]==20);
 // Parent Window is BeginChild: root childflags have no geometry effect.
 pointer={};Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('root','Parent');ImGui.SetVisible('root',true);ImGui.SetWindowPosition('root',0,0);ImGui.SetWindowSize('root',400,300)
ImGui.CreateWindow('child','Nested','root');ImGui.SetSize('child',200,100)
ImGui.AddText('child','child text',false,'child.text')
ImGui.SetColor('child',3,0.201,0,0,1);ImGui.SetColor('child',5,0.202,0,0,1)
ImGui.SetColor('child',7,0.203,0,0,1);ImGui.SetColor('child.text',0,0.204,0,0,1)
)lua");Render();assert(captured.find("Nested")==std::string::npos&&captured.find("child text")!=std::string::npos);
 assert(FindQuad(0.201F)&&FindQuad(0.202F));for(const auto& text:textPositions)if(text[2]==0.204F)assert(text[0]==36&&text[1]==52);
 Run(state,"ImGui.SetWindowChildFlags('child',0)");Render();assert(FindQuad(0.201F)&&!FindQuad(0.202F));for(const auto& text:textPositions)if(text[2]==0.204F)assert(text[0]==28&&text[1]==44);
 Run(state,"ImGui.SetWindowChildFlags('child',128)");Render();assert(FindQuad(0.203F)&&FindQuad(0.202F));for(const auto& text:textPositions)if(text[2]==0.204F)assert(text[0]==32&&text[1]==47);
 Run(state,"ImGui.SetVisible('root',false)");captured.clear();quads.clear();const ImGuiDrawHooks hooks{nullptr,Capture};static_cast<void>(DrawRepentogonImGui({0,0,1280,720,1},hooks));assert(captured.find("child text")==std::string::npos);
 // Scrolling and forced bars consume their own real styles; NoScrollbar does not disable scrolling.
 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Scroll');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',300,160)
for i=1,30 do ImGui.AddText('w','row '..i,false,'row'..i)end
ImGui.SetColor('w',14,0.301,0,0,1);ImGui.SetColor('w',15,0.302,0,0,1)
ImGui.SetColor('w',16,0.303,0,0,1);ImGui.SetColor('w',17,0.304,0,0,1)
)lua");Render();assert(FindQuad(0.301F)&&FindQuad(0.302F)&&captured.find("row 1\n")!=std::string::npos);
 pointer={120,80,true,false,0,-2};Render();assert(captured.find("row 1\n")==std::string::npos&&captured.find("row 10")!=std::string::npos);
 const auto scrolled=captured;Run(state,"ImGui.SetWindowFlags('w',1<<4)");Render();assert(captured==scrolled);
 Run(state,"ImGui.SetWindowFlags('w',1<<3)");Render();assert(!FindQuad(0.301F)&&captured!=scrolled);
 pointer={};Run(state,"ImGui.SetWindowFlags('w',0)");Render();pointer={296,80,true,false};Render();assert(FindQuad(0.303F));pointer.pressed=true;Render();assert(FindQuad(0.304F));pointer={};Render();
 // AlwaysAutoResize measures changed retained content every frame.
 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Auto');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0);ImGui.SetColor('w',2,0.401,0,0,1)
ImGui.SetWindowSize('w',100,100);ImGui.SetWindowFlags('w',1<<6);ImGui.AddText('w','small',false,'t')
)lua");Render();const auto width=FindQuad(0.401F)->xy[2];Run(state,"ImGui.UpdateText('t','this is much longer retained content')");Render();assert(FindQuad(0.401F)->xy[2]>width);

 // Native color slots on slider, input step buttons, checkbox, separators, tabs and combo popup.
 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Styles');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',400,600)
ImGui.AddSliderInteger('w','slider','Slider',nil,5,0,10);ImGui.SetColor('slider',20,0.501,0,0,1);ImGui.SetColor('slider',21,0.502,0,0,1)
ImGui.AddCheckbox('w','check','Check');ImGui.UpdateData('check',ImGuiData.Value,true)
ImGui.SetColor('check',18,0.503,0,0,1);ImGui.SetColor('check',19,0.504,0,0,1)
ImGui.AddInputInteger('w','int','Integer',nil,1,1,10);ImGui.SetColor('int',22,0.505,0,0,1)
ImGui.AddElement('w','sep',6,'');ImGui.SetColor('sep',28,0.506,0,0,1)
ImGui.AddCombobox('w','combo','Choice',function(i)choice=i end,{'first','second'},0,false)
ImGui.SetColor('combo',4,0.507,0,0,1);ImGui.SetColor('combo',25,0.508,0,0,1)
ImGui.SetColor('combo',26,0.509,0,0,1);ImGui.SetColor('combo',27,0.510,0,0,1)
ImGui.AddButton('w','under','under popup',function()under=(under or 0)+1 end)
ImGui.AddButton('w','under2','under popup 2',function()under=(under or 0)+1 end)
ImGui.AddPlotLines('w','plot','Plot',{0,1,2},'',0,2,40);ImGui.SetColor('plot',4,0.511,0,0,1)
)lua");pointer={};Render();assert(FindQuad(0.501F)&&FindQuad(0.503F)&&FindQuad(0.504F)&&FindQuad(0.505F)&&FindQuad(0.506F));
 pointer={100,200,true,false};Render();assert(FindQuad(0.511F));
 Run(state,"ImGui.SetWindowFlags('w',1<<9)");Render();assert(!FindQuad(0.511F));Run(state,"ImGui.SetWindowFlags('w',0)");
 pointer={100,50,true,true};Render();assert(FindQuad(0.502F));pointer={};Render();
 for(int i=0;i<3;++i)assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));Render();assert(FindQuad(0.507F)&&FindQuad(0.508F));
 pointer={100,165,true,false};Render();assert(FindQuad(0.509F));pointer.pressed=true;Render();assert(FindQuad(0.510F));LuaNumber(state,"choice==1 and under==nil");
 pointer={};Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Tabs');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',400,300)
ImGui.AddTabBar('w','bar');ImGui.AddTab('bar','a','A');ImGui.AddTab('bar','b','B')
ImGui.AddText('a','tab A body',false,'a.body');ImGui.AddText('b','tab B body',false,'b.body')
ImGui.SetColor('bar',36,0.601,0,0,1);ImGui.SetColor('bar',37,0.602,0,0,1)
ImGui.SetColor('bar',35,0.603,0,0,1);ImGui.SetColor('bar',38,0.604,0,0,1)
ImGui.SetColor('bar',39,0.605,0,0,1);ImGui.SetColor('bar',40,0.606,0,0,1);ImGui.SetColor('bar',41,0.607,0,0,1)
)lua");Render();assert(FindQuad(0.601F)&&FindQuad(0.602F)&&FindQuad(0.604F));
 pointer={110,50,true,false};Render();assert(FindQuad(0.603F));pointer.pressed=true;Render();pointer={};Render();assert(captured.find("tab B body")!=std::string::npos);
 Run(state,"ImGui.CreateWindow('v','Other');ImGui.SetVisible('v',true);ImGui.SetWindowPosition('v',500,0)");Render();assert(FindQuad(0.605F)&&FindQuad(0.606F)&&FindQuad(0.607F));
 // NoNavFocus excludes windows from real Ctrl+Tab; highlight/dimming only exist during that operation.
 Run(state,"ImGui.SetWindowFlags('v',1<<17);ImGui.SetColor('w',60,0.701,0,0,1);ImGui.SetColor('w',61,0.702,0,0,1)");
 keys.Set(527);keys.Set(512);static_cast<void>(UpdateRepentogonImGui({}));Render();assert(FindQuad(0.701F)&&FindQuad(0.702F));
 keys={};static_cast<void>(UpdateRepentogonImGui({}));Render();assert(!FindQuad(0.701F)&&!FindQuad(0.702F));

 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Editor');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0)
ImGui.AddInputText('w','text','Text',nil,'abc','hint');ImGui.SetColor('text',54,0.801,0,0,1);ImGui.SetColor('text',34,0.802,0,0,1)
ImGui.SetColor('text',59,0.803,0,0,1)
)lua");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::NextTab)));
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Left)));Render();assert(FindQuad(0.801F)&&FindQuad(0.802F)&&FindQuad(0.803F));

 Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','MenuFlags');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',400,300)
ImGui.AddElement('w','menu',ImGuiElement.Menu,'Tools');ImGui.AddElement('menu','entry',ImGuiElement.MenuItem,'Command')
ImGui.AddCallback('entry',ImGuiCallback.Clicked,function()menuClicks=(menuClicks or 0)+1 end)
ImGui.SetColor('w',13,0.901,0,0,1);ImGui.SetColor('menu',4,0.902,0,0,1);ImGui.SetColor('entry',26,0.903,0,0,1)
)lua");pointer={};Render();assert(captured.find("Tools")==std::string::npos&&!FindQuad(0.901F));
 Run(state,"ImGui.SetWindowFlags('w',1<<10)");Render();assert(captured.find("Tools")!=std::string::npos&&FindQuad(0.901F));
 pointer={40,50,true,true};Render();pointer={40,70,true,false};Render();assert(captured.find("Command")!=std::string::npos&&FindQuad(0.902F)&&FindQuad(0.903F));
 pointer.pressed=true;Render();LuaNumber(state,"menuClicks==1");
 pointer={};Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Parent');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0);ImGui.SetWindowSize('w',500,300)
ImGui.CreateWindow('child','Child','w');ImGui.SetSize('child',50,100);ImGui.SetWindowChildFlags('child',17)
ImGui.SetColor('child',3,0.904,0,0,1);ImGui.AddText('child','x',false,'t')
)lua");Render();const auto childWidth=FindQuad(0.904F)->xy[2]-FindQuad(0.904F)->xy[0];
 Run(state,"ImGui.UpdateText('t','longer child content exceeds fifty pixels')");Render();assert(FindQuad(0.904F)->xy[2]-FindQuad(0.904F)->xy[0]>childWidth);
 // Nested native geometry must always remain in the parent's clip rectangle.
 Run(state,"ImGui.SetWindowChildFlags('child',1);ImGui.SetSize('child',1000,1000)");Render();
 for(const auto& q:quads)for(unsigned i=0;i<8;i+=2)assert(q.xy[i]>=0&&q.xy[i]<=500&&q.xy[i+1]>=0&&q.xy[i+1]<=300);

 pointer={};Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('w','Navigation');ImGui.SetVisible('w',true);ImGui.SetWindowPosition('w',0,0)
ImGui.AddButton('w','first','first',function()nav=1 end)
ImGui.CreateWindow('child','Child','w');ImGui.SetSize('child',200,100);ImGui.SetWindowChildFlags('child',257)
ImGui.AddButton('child','middle','middle',function()nav=2 end)
ImGui.AddButton('w','last','last',function()nav=3 end)
)lua");Render();assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"nav==2");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"nav==3");
 Run(state,"ImGui.SetColor('w',48,0.906,0,0,1)");Render();assert(!FindQuad(0.906F)); // TableHeaderBg has no table consumer here.

 pointer={};Run(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('a','FocusA');ImGui.SetVisible('a',true);ImGui.AddButton('a','a.button','a',function()focus='a' end)
ImGui.CreateWindow('b','FocusB');ImGui.SetWindowFlags('b',1<<12);ImGui.SetVisible('b',true);ImGui.AddButton('b','b.button','b',function()focus='b' end)
)lua");assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"focus=='a'");
 Run(state,"ImGui.SetWindowFlags('b',0);ImGui.SetVisible('b',true)");assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"focus=='b'");
 Run(state,"ImGui.SetWindowFlags('a',1<<13);ImGui.SetVisible('a',true)");Render();assert(captured.find("FocusA")<captured.find("FocusB"));
 Run(state,"ImGui.SetWindowFlags('a',0);ImGui.SetVisible('a',true)");Render();assert(captured.find("FocusA")>captured.find("FocusB"));
 Run(state,"ImGui.SetWindowFlags('a',1<<9)");assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"focus=='a'");
 Run(state,"ImGui.SetColor('a',14,0.907,0,0,1);ImGui.SetWindowFlags('a',(1<<14)|(1<<15));ImGui.SetSize('a',200,150)");Render();
 bool verticalBar=false,horizontalBar=false;for(const auto& q:quads)if(q.rgba[0]==0.907F){verticalBar|=q.xy[2]-q.xy[0]==8;horizontalBar|=q.xy[5]-q.xy[1]==8;}
 assert(verticalBar&&horizontalBar);
 ResetRepentogonImGui(state);SetRepentogonImGuiKeyReader(nullptr);SetRepentogonImGuiPointerReader(nullptr);SetRepentogonImGuiGraphicsPort(nullptr);lua_close(state);
}

'''
class ImGuiCapabilitiesTests(unittest.TestCase):
 def test_window_policy_and_input_contract(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
