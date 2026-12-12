"""Actual plot/bar geometry, retained data and sizing reach the drawing port.

SetColor casts raw native ImGuiCol values at pinned submodule 0782a345.
The upstream enums_ex.lua labels after CheckMark are stale (see style helper).
"""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
PREFIX=BASE[:BASE.index('int main()')].replace('static ImGuiInputFrame Press','[[maybe_unused]] static ImGuiInputFrame Press')
PREFIX=PREFIX.replace('static bool sawCustomTextColor;','static bool sawCustomTextColor;\nstatic float capturedLabelRight,capturedClippedRight;')
PREFIX=PREFIX.replace('const char* text, float, float, float, const float* rgba)','const char* text, float x, float, float scale, const float* rgba)')
PREFIX=PREFIX.replace('    captured.append(text ? text : "");','    if(text&&std::strstr(text,"LongBarLabel"))capturedLabelRight=x+std::strlen(text)*7*scale;\n    if(text&&text[0]&&rgba[0]==0.31F)capturedClippedRight=x+std::strlen(text)*7*scale;\n    captured.append(text ? text : "");')
DRIVER=PREFIX+r'''
#include <array>
#include <vector>
#include <cmath>
struct Quad{std::array<float,8> xy;std::array<float,4> rgba;};
static std::vector<Quad> quads;
static ImGuiPointerSample Hover()noexcept{return {100,84,true,false};}
static bool QuadDraw(const float* xy,const float* rgba)noexcept{
 Quad q{};std::copy(xy,xy+8,q.xy.begin());std::copy(rgba,rgba+4,q.rgba.begin());quads.push_back(q);return true;
}
static float TriangleArea2(const Quad& q,unsigned a,unsigned b,unsigned c){
 return (q.xy[b*2]-q.xy[a*2])*(q.xy[c*2+1]-q.xy[a*2+1])-
        (q.xy[b*2+1]-q.xy[a*2+1])*(q.xy[c*2]-q.xy[a*2]);
}
static void AssertLineWinding(float red){
 // The first emitted quad is a GraphicRect: TL, TR, BL, BR.
 assert(!quads.empty());
 const auto rectArea=TriangleArea2(quads.front(),0,1,2);
 assert(rectArea>0&&TriangleArea2(quads.front(),2,1,3)>0);
 unsigned lines{};
 for(const auto& q:quads)if(q.rgba[0]==red){
  const auto first=TriangleArea2(q,0,1,2),second=TriangleArea2(q,2,1,3);
  if(first*rectArea<=0||second*rectArea<=0)
   std::fprintf(stderr,"PlotLines winding: rect=%g line=(%g,%g)\n",rectArea,first,second);
  assert(first*rectArea>0&&second*rectArea>0&&"PlotLines must match GraphicRect winding");
  assert(std::abs(std::hypot(q.xy[4]-q.xy[0],q.xy[5]-q.xy[1])-1)<0.01F);
  ++lines;
 }
 assert(lines>0);
}
int main(){
 auto* state=luaL_newstate();luaL_requiref(state,"_G",luaopen_base,1);lua_pop(state,1);
 assert(RegisterRepentogonImGuiApi(state)==0);
 const ImGuiGraphicsPort port{QuadDraw,nullptr};SetRepentogonImGuiGraphicsPort(&port);
 const char* setup=R"lua(
 ImGui.CreateWindow('w','Graphics');ImGui.SetWindowPosition('w',0,0);ImGui.SetVisible('w',true);ImGui.Show()
 ImGui.AddProgressBar('w','bar','Loading',0.25,'__DEFAULT__')
 ImGui.SetSize('bar',200,20)
 ImGui.AddPlotLines('w','line','Samples',{0,0.5,1},'Line',0,1,40)
 ImGui.SetSize('line',200,40)
 ImGui.SetColor('line',44,0.47,0.2,0.2,1)
 ImGui.SetColor('line',45,0.47,0.2,0.2,1)
 ImGui.AddPlotHistogram('w','hist','Buckets',{-1,0,1},'Bars',-1,1,40)
 ImGui.SetWindowSize('w',360,420)
 ImGui.SetColor('bar',46,0.2,0.4,0.6,0.8)
 )lua";
 if(luaL_dostring(state,setup)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
 SetRepentogonImGuiPointerReader(Hover);
 Draw();assert(quads.size()>=8&&captured.find("25%")!=std::string::npos);
 assert(captured.find("1:      0.5")!=std::string::npos);
 bool fill=false;
 for(const auto& q:quads){for(float p:q.xy)assert(std::isfinite(p));
  if(q.rgba[0]==0.2F&&q.rgba[1]==0.4F&&q.rgba[2]==0.6F){
   assert(std::abs(q.xy[2]-q.xy[0]-49)<0.01F);fill=true;
  }
 }
 assert(fill);
 AssertLineWinding(0.47F);
 LuaNumber(state,"ImGui.UpdateData('line',ImGuiData.ListValues,{0.5,0.5,0.5})==nil");
 quads.clear();Draw();AssertLineWinding(0.47F);
 LuaNumber(state,"ImGui.UpdateData('line',ImGuiData.ListValues,{1,0.5,0})==nil");
 quads.clear();Draw();AssertLineWinding(0.47F);
 LuaNumber(state,"select('#',ImGui.SetSize('bar',100,16))==0");
 LuaNumber(state,"select('#',ImGui.RemoveColor('bar',46))==0");
 LuaNumber(state,"not pcall(ImGui.AddPlotLines,'w','bad','Bad',{false})");
 LuaNumber(state,"not pcall(ImGui.SetSize,'missing',10,10)");
 LuaNumber(state,"not pcall(ImGui.SetColor,'missing',0,1,1,1)");
 LuaNumber(state,"ImGui.UpdateData('bar',ImGuiData.Value,2)==nil");
 LuaNumber(state,"ImGui.UpdateData('hist',ImGuiData.ListValues,{-2,0,2})==nil");
 LuaNumber(state,"ImGui.UpdateData('line',ImGuiData.HintText,'Changed')==nil");
 quads.clear();Draw();assert(captured.find("100%")!=std::string::npos&&captured.find("Changed")!=std::string::npos);
 LuaNumber(state,"(function() local values={} for i=1,10000 do values[i]=i%2 end ImGui.UpdateData('line',ImGuiData.ListValues,values) return true end)()");
 quads.clear();Draw();assert(quads.size()<400);
 AssertLineWinding(0.47F);
 LuaNumber(state,"ImGui.UpdateData('bar',ImGuiData.Value,-1)==nil");
 quads.clear();Draw();assert(captured.find("0%")!=std::string::npos);
 LuaNumber(state,"ImGui.Reset()==nil");
 LuaNumber(state,"(function()ImGui.CreateWindow('s','Styled');ImGui.SetWindowPosition('s',0,0);return true end)()");
 LuaNumber(state,"ImGui.SetVisible('s',true)==nil");
 LuaNumber(state,"ImGui.AddButton('s','button','Wide button')==nil");
 LuaNumber(state,"ImGui.SetSize('button',80,44)==nil");
 LuaNumber(state,"ImGui.SetColor('button',22,0.7,0.2,0.3,1)==nil");
 LuaNumber(state,"ImGui.SetColor('s',ImGuiColor.WindowBg,0.2,0.3,0.4,0.8)==nil");
 LuaNumber(state,"ImGui.SetWindowSize('s',240,200)==nil");
 SetRepentogonImGuiPointerReader(nullptr);quads.clear();Draw();
 bool buttonSize=false,windowSize=false;
 for(const auto& q:quads){
  if(q.rgba[0]==0.7F){assert(q.xy[2]-q.xy[0]==80&&q.xy[5]-q.xy[1]==44);buttonSize=true;}
  if(q.rgba[0]==0.2F&&q.rgba[1]==0.3F){assert(q.xy[2]-q.xy[0]==240&&q.xy[5]-q.xy[1]==200);windowSize=true;}
 }
 assert(buttonSize&&windowSize);
 LuaNumber(state,"ImGui.SetWindowSize('s',0,0)==nil");
 quads.clear();Draw();bool autoFit=false;
 for(const auto& q:quads)if(q.rgba[0]==0.2F&&q.rgba[1]==0.3F){
  assert(q.xy[2]-q.xy[0]<240&&q.xy[5]-q.xy[1]<200);autoFit=true;
 }
 assert(autoFit);
 LuaNumber(state,"ImGui.AddProgressBar('s','long','LongBarLabel123456789012345678901234567890',0.5)==nil and ImGui.SetSize('long',80,20)==nil and ImGui.SetWindowSize('s',0,0)==nil");
 quads.clear();capturedLabelRight=0;Draw();float windowRight{};
 for(const auto& q:quads)if(q.rgba[0]==0.2F&&q.rgba[1]==0.3F)windowRight=q.xy[2];
 assert(capturedLabelRight>0&&capturedLabelRight<=windowRight);

 LuaNumber(state,"ImGui.SetWindowSize('s',-1,-1)==nil");quads.clear();Draw();
 for(const auto& q:quads)if(q.rgba[0]==0.2F&&q.rgba[1]==0.3F)assert(q.xy[2]>=capturedLabelRight);

 LuaNumber(state,"ImGui.RemoveColor('button',22)==nil");
 quads.clear();Draw();for(const auto& q:quads)assert(q.rgba[0]!=0.7F);
 LuaNumber(state,"not pcall(ImGui.SetSize,'button',0/0,20)");
 LuaNumber(state,"ImGui.Reset()==nil");
 LuaNumber(state,"ImGui.CreateWindow('z','Zero')==nil and ImGui.SetWindowPosition('z',0,0)==nil and ImGui.SetWindowSize('z',400,420)==nil and ImGui.SetVisible('z',true)==nil");
 LuaNumber(state,"ImGui.AddPlotLines('z','zero','Zero',{1,2})==nil and ImGui.SetSize('zero',0,0)==nil");
 LuaNumber(state,"ImGui.AddProgressBar('z','pzero','',0.5)==nil and ImGui.SetSize('pzero',0,0)==nil");
 LuaNumber(state,"ImGui.SetColor('zero',ImGuiColor.FrameBg,0.11,0.22,0.33,1)==nil and ImGui.SetColor('pzero',ImGuiColor.FrameBg,0.12,0.23,0.34,1)==nil");
 quads.clear();Draw();unsigned defaults{};
 for(const auto& q:quads)if(q.rgba[0]==0.11F||q.rgba[0]==0.12F){
  assert(std::abs(q.xy[2]-q.xy[0]-260)<0.01F);
  assert(std::abs(q.xy[5]-q.xy[1]-19)<0.01F);++defaults;
 }
 assert(defaults==2);
 LuaNumber(state,"ImGui.AddProgressBar('z','clip','',0.5,'OVERLAYLONG')==nil and ImGui.SetSize('clip',16,19)==nil and ImGui.SetColor('clip',ImGuiColor.Text,0.31,0.2,0.2,1)==nil");
 capturedClippedRight=0;quads.clear();Draw();assert(capturedClippedRight>0&&capturedClippedRight<=44);
 LuaNumber(state,"ImGui.AddPlotLines('z','reverse','Reverse',{0,1},'',1,0,40)==nil and ImGui.SetSize('reverse',200,40)==nil and ImGui.SetColor('reverse',44,0.41,0.2,0.2,1)==nil");
 quads.clear();Draw();bool reverseScale=false;
 for(const auto& q:quads)if(q.rgba[0]==0.41F){assert(q.xy[1]<q.xy[3]);reverseScale=true;}
 assert(reverseScale);
 AssertLineWinding(0.41F);
 LuaNumber(state,"ImGui.AddPlotHistogram('z','hreverse','HReverse',{-1,-5},'',-1,-5,40)==nil and ImGui.SetSize('hreverse',200,40)==nil and ImGui.SetColor('hreverse',46,0.43,0.2,0.2,1)==nil");
 quads.clear();Draw();bool reverseHistogram=false;
 for(const auto& q:quads)if(q.rgba[0]==0.43F){assert(q.xy[0]<100);reverseHistogram=true;}
 assert(reverseHistogram);
 LuaNumber(state,"(function() local values={} for i=1,10000 do values[i]=i-1 end ImGui.AddPlotLines('z','dense','Dense',values,'',0,10000,40) ImGui.SetSize('dense',200,40) ImGui.SetColor('dense',44,0.45,0.2,0.2,1) ImGui.AddPlotHistogram('z','hdense','HDense',values,'',0,10000,40) ImGui.SetSize('hdense',200,40) ImGui.SetColor('hdense',46,0.46,0.2,0.2,1) return true end)()");
 quads.clear();Draw();bool denseLine=false,denseBars=false;
 for(const auto& q:quads){
  if(q.rgba[0]==0.45F&&!denseLine){const auto height=std::abs(q.xy[3]-q.xy[1]);assert(height>0.0001F&&height<0.01F);denseLine=true;}
  if(q.rgba[0]==0.46F&&!denseBars){assert(std::abs(q.xy[5]-q.xy[1])<0.01F);denseBars=true;}
 }
 assert(denseLine&&denseBars);
 AssertLineWinding(0.45F);





 ResetRepentogonImGui(state);SetRepentogonImGuiGraphicsPort(nullptr);SetRepentogonImGuiPointerReader(nullptr);lua_close(state);
}
'''
class ImGuiGraphicsTests(unittest.TestCase):
 def test_real_geometry_and_data_updates(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
