"""Numeric and radio controls edit retained values and dispatch typed callbacks."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
DRIVER=BASE.replace('    ResetRepentogonImGui(state);',r'''
 if(luaL_dostring(state,R"lua(
 ImGui.Reset();ImGui.CreateWindow('n','Numeric');ImGui.SetWindowSize('n',640,480);ImGui.SetWindowPosition('n',0,0);ImGui.SetVisible('n',true);ImGui.Show()
 edits={}
 ImGui.AddInputInteger('n','input','Input',function(v)edits.input=v end,5,2,10)
 ImGui.AddDragInteger('n','di','DragInt',function(v)edits.di=v end,2,0.5,0,3,'%03d')
 ImGui.AddDragFloat('n','df','DragFloat',function(v)edits.df=v end,1,0.25,0,2,'%.2f')
 ImGui.AddSliderFloat('n','sf','SliderFloat',function(v)edits.sf=v end,0,0,1,'%.2f')
 ImGui.AddInputColor('n','c','Color',function(r,g,b,a)edits.color={r,g,b,a} end,0.2,0.4,0.6,0.8)
 ImGui.AddRadioButtons('n','r',function(i,label)edits.radio=i;edits.label=label end,{'One','Two','Three'},0,false)
 )lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
 Draw();assert(captured.find("DragInt: 002")!=std::string::npos);
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.input==7");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));LuaNumber(state,"edits.input==17");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.di==3");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.di==3");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.df==1.25");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.sf>0 and edits.sf<=1");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.color[1]>0.2 and edits.color[1]<0.22 and edits.color[4]>0.79");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));
 LuaNumber(state,"edits.color[2]>0.4 and edits.color[2]<0.42");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Down)));assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.radio==1 and edits.label=='Two'");
 if(luaL_dostring(state,R"lua(
 ImGui.UpdateData('di',ImGuiData.Value,1);ImGui.UpdateData('df',ImGuiData.Value,1.75)
 ImGui.UpdateData('r',ImGuiData.ListValues,{'A','B'});ImGui.UpdateData('r',ImGuiData.Value,0)
 )lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));LuaNumber(state,"edits.radio==1 and edits.label=='B'");
 Draw();assert(captured.find("DragInt: 001")!=std::string::npos&&captured.find("DragFloat: 1.75")!=std::string::npos);
 ResetRepentogonImGui(state);''',1)
class ImGuiNumericTests(unittest.TestCase):
 def test_values_render_and_callbacks(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
