"""Window visibility and pinning change actual render output without capturing gameplay."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_imgui import DRIVER as BASE,SOURCE
DRIVER=BASE.replace('static bool sawCustomTextColor;','static bool sawCustomTextColor;\nstatic float windowX,windowY;')
DRIVER=DRIVER.replace('const char* text, float, float, float, const float* rgba)','const char* text, float x, float y, float, const float* rgba)')
DRIVER=DRIVER.replace('    captured.append(text ? text : "");','    if(text&&std::strstr(text,"WindowAlpha")){windowX=x;windowY=y;}\n    captured.append(text ? text : "");')
DRIVER=DRIVER.replace('    ResetRepentogonImGui(state);',r'''
    if(luaL_dostring(state,R"lua(
ImGui.Reset()
ImGui.CreateWindow('alpha','WindowAlpha')
ImGui.CreateWindow('beta','WindowBeta')
ImGui.AddText('alpha','alpha content',false,'alpha.text')
ImGui.AddCallback('alpha',ImGuiCallback.Render,function()renderAlpha=(renderAlpha or 0)+1 end)
ImGui.AddText('beta','beta content',false,'beta.text')
ImGui.Show()
ImGui.PushNotification('unique notice',ImGuiNotificationType.INFO,1000)
assert(not ImGui.GetVisible('alpha'))
ImGui.SetVisible('alpha',true)
ImGui.SetVisible('beta',true)
assert(not ImGui.GetVisible('alpha'))
assert(not pcall(ImGui.SetVisible,'missing',true))
assert(not pcall(ImGui.SetVisible,'alpha',1))
)lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
    Draw();assert(captured.find("alpha content")!=std::string::npos&&captured.find("beta content")!=std::string::npos);
    assert(captured.find("unique notice")==captured.rfind("unique notice"));
    LuaNumber(state,"ImGui.GetVisible('alpha') and ImGui.GetVisible('beta') and renderAlpha==1");
    if(luaL_dostring(state,R"lua(
ImGui.SetWindowPinned('alpha',true)
-- Pinned upstream GetWindowPinned reads argument #2.
assert(ImGui.GetWindowPinned(nil,'alpha') and not ImGui.GetWindowPinned(nil,'beta'))
ImGui.Hide()
assert(not ImGui.IsVisible() and ImGui.GetVisible('alpha') and not ImGui.GetVisible('beta'))
)lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
    assert(RepentogonImGuiNeedsRender());Draw();
    assert(captured.find("alpha content")!=std::string::npos&&captured.find("beta content")==std::string::npos);
    assert(!UpdateRepentogonImGui(Press(ImGuiNavAction::Right)));
    assert(luaL_dostring(state,"ImGui.SetVisible('alpha',false)")==LUA_OK);
    captured.clear();const ImGuiDrawHooks hooks{nullptr,&Capture};
    assert(!DrawRepentogonImGui({0,0,1280,720,1},hooks));
    LuaNumber(state,"not ImGui.GetVisible('alpha')");assert(!RepentogonImGuiNeedsRender());
    assert(luaL_dostring(state,"ImGui.SetWindowPinned('alpha',false);ImGui.Show();ImGui.SetVisible('alpha',true);ImGui.SetVisible('beta',false);ImGui.SetWindowPosition('alpha',100,200)")==LUA_OK);
    Draw();assert(windowX==128&&windowY==224);
    assert(luaL_dostring(state,"ImGui.RemoveWindow('alpha');ImGui.RemoveWindow('beta');ImGui.Hide()")==LUA_OK);
    captured.clear();assert(!DrawRepentogonImGui({0,0,1280,720,1},hooks));assert(!RepentogonImGuiNeedsRender());
    if(luaL_dostring(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('doomed','Doomed');ImGui.SetVisible('doomed',true);ImGui.Show()
ImGui.AddCallback('doomed',ImGuiCallback.Render,function()
 ImGui.RemoveWindow('doomed')
 ImGui.CreateWindow('replacement','Replacement')
 ImGui.AddText('replacement','surviving content',false,'replacement.text')
 ImGui.SetVisible('replacement',true)
end)
)lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
    captured.clear();static_cast<void>(DrawRepentogonImGui({0,0,1280,720,1},hooks));
    Draw();assert(captured.find("surviving content")!=std::string::npos);
    ResetRepentogonImGui(state);''',1)
class ImGuiWindowTests(unittest.TestCase):
 def test_multiple_visible_windows_and_pinned_output(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
