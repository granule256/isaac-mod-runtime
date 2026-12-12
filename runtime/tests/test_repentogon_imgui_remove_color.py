"""Removing a color restores the real inherited/default drawing color."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_support
from .test_repentogon_imgui import DRIVER as BASE, SOURCE

DRIVER = BASE.replace(
    'static bool sawCustomTextColor;',
    'static bool sawCustomTextColor;\nstatic float observedColor[4];')
DRIVER = DRIVER.replace(
    '    captured.append(text ? text : "");',
    '    if(text&&std::strstr(text,"color target"))std::memcpy(observedColor,rgba,sizeof(observedColor));\n'
    '    captured.append(text ? text : "");')
DRIVER = DRIVER.replace('    ResetRepentogonImGui(state);', r'''
    if(luaL_dostring(state,R"lua(
ImGui.Reset();ImGui.CreateWindow('colors','Colors');ImGui.SetVisible('colors',true);ImGui.Show()
ImGui.AddText('colors','color target',false,'target')
ImGui.SetTextColor('colors',0.1,0.2,0.3,0.4)
ImGui.SetTextColor('target',0.9,0.8,0.7,0.6)
assert(type(ImGui.RemoveColor)=='function')
-- Removing a style which was never set must preserve the active text color.
assert(select('#',ImGui.RemoveColor('target',7))==0)
)lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
    Draw();assert(observedColor[0]==0.9F&&observedColor[3]==0.6F);
    assert(luaL_dostring(state,"ImGui.RemoveColor('target',0)")==LUA_OK);
    Draw();assert(observedColor[0]==0.1F&&observedColor[3]==0.4F);
    assert(luaL_dostring(state,"ImGui.RemoveColor('colors',0);ImGui.RemoveColor('target',0)")==LUA_OK);
    Draw();assert(observedColor[0]==0.92F&&observedColor[3]==1.0F);
    if(luaL_dostring(state,R"lua(
assert(not pcall(ImGui.RemoveColor,'missing',0))
assert(not pcall(ImGui.RemoveColor,'target',{}))
ImGui.RemoveElement('target')
assert(not pcall(ImGui.RemoveColor,'target',0))
ImGui.AddText('colors','color target',false,'target')
)lua")!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));return 1;}
    Draw();assert(observedColor[0]==0.92F&&observedColor[3]==1.0F);
    ResetRepentogonImGui(state);''', 1)


class ImGuiRemoveColorTests(unittest.TestCase):
    def test_drawing_inheritance_and_default_after_removal(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
