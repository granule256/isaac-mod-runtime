"""Production ImGui Lua registration, navigation, and Edited delivery for text."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_support
from .test_repentogon_imgui import DRIVER as BASE, SOURCE

PREFIX=BASE[:BASE.index('int main()')]
DRIVER=PREFIX+r'''
#include "interfaces/lua/repentogon_imgui_text_editor.hpp"
namespace text=isaac::runtime::imgui_text;
static text::KeyboardRequest lastRequest;
static text::KeyboardCompletion completion;
static bool completionReady;
static unsigned launches;
static text::KeyboardLaunchResult Launch(const text::KeyboardRequest& request) {
 lastRequest=request;++launches;return text::KeyboardLaunchResult::Opened;
}
static bool Take(text::KeyboardCompletion& result) {
 if(!completionReady)return false;
 result=std::move(completion);completionReady=false;return true;
}
static void ResetKeyboard(){completionReady=false;}
static void Queue(text::Ticket ticket,text::KeyboardResultStatus status,std::string value) {
 completion={ticket,status,std::move(value)};completionReady=true;
}
static void Run(lua_State* state,const char* script) {
 if(luaL_dostring(state,script)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(state,-1));std::abort();}
}
static void Scene(lua_State* state,bool multiline,std::string_view initial) {
 lua_pushboolean(state,multiline);lua_setglobal(state,"multiline");
 lua_pushlstring(state,initial.data(),initial.size());lua_setglobal(state,"initial");
 Run(state,R"lua(
ImGui.Reset()
ImGui.CreateMenu('text-menu','Text')
ImGui.AddElement('text-menu','open-text',ImGuiElement.MenuItem,'Open')
ImGui.CreateWindow('text-window','Text window');ImGui.SetWindowSize('text-window',600,500)
ImGui.LinkWindowToElement('text-window','open-text')
local function edited(value) assert(type(value)=='string');state.value=value;state.edits=state.edits+1 end
if multiline then
 ImGui.AddInputTextMultiline('text-window','field','Field',edited,initial,3)
else
 ImGui.AddInputText('text-window','field','Field',edited,initial,'Hint')
end
ImGui.Show()
)lua");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept))); // open window
 Draw();
}
static void Start(){assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));}
static void Pump(){static_cast<void>(UpdateRepentogonImGui({}));}
static std::string Initial() {
 std::string output;
 assert(text::DecodeKeyboardUnits(lastRequest.initialUnits.data(),lastRequest.initialUnits.size(),output));
 return output;
}
static std::string Value(lua_State* state) {
 lua_getglobal(state,"state");lua_getfield(state,-1,"value");
 std::size_t length{};const char* value=lua_tolstring(state,-1,&length);
 std::string output(value?value:"",length);lua_pop(state,2);return output;
}
int main() {
 auto* state=luaL_newstate();assert(state);
 luaL_requiref(state,"_G",luaopen_base,1);lua_pop(state,1);
 luaL_requiref(state,LUA_TABLIBNAME,luaopen_table,1);lua_pop(state,1);
 assert(RegisterRepentogonImGuiApi(state)==0);
 text::SetKeyboardPort({Launch,Take,ResetKeyboard});
 Run(state,"assert(type(ImGui.AddInputText)=='function','missing production AddInputText');"
           "assert(type(ImGui.AddInputTextMultiline)=='function','missing production AddInputTextMultiline');"
           "state={edits=0,value='unset'}");
 // Rejected UTF8 registration must roll back the final slot, even when the
 // same ID is retried more times than the entire retained element capacity.
 const char invalidUtf8[]={static_cast<char>(0xed),static_cast<char>(0xa0),static_cast<char>(0x80)};
 lua_pushlstring(state,invalidUtf8,sizeof(invalidUtf8));lua_setglobal(state,"invalidUtf8");
 Run(state,"ImGui.CreateWindow('capacity-parent','Capacity')");
 const auto beforeInvalid=RepentogonImGuiMetrics();
 Run(state,R"lua(
local rejectedCallback=function() error('rejected registration callback ran') end
for _,add in ipairs({ImGui.AddInputText,ImGui.AddInputTextMultiline}) do
 for i=1,512 do
  assert(not pcall(add,'capacity-parent','rejected-field','Rejected',rejectedCallback,invalidUtf8))
  assert(not ImGui.ElementExists('rejected-field'))
 end
end
assert(state.edits==0)
)lua");
 const auto afterInvalid=RepentogonImGuiMetrics();
 assert(afterInvalid.elementCount==beforeInvalid.elementCount && afterInvalid.callbackCount==beforeInvalid.callbackCount);
 Run(state,R"lua(
ImGui.AddInputText('capacity-parent','valid-single','Valid',nil,'正常😀')
ImGui.AddInputTextMultiline('capacity-parent','valid-multi','Valid',nil,'正常😀')
assert(ImGui.ElementExists('valid-single') and ImGui.ElementExists('valid-multi'))
)lua");
 assert(RepentogonImGuiMetrics().elementCount==beforeInvalid.elementCount+2);
 Scene(state,false,"初始😀");Start();assert(Initial()=="初始😀" && launches==1);
 Start();assert(launches==1); // pending session cannot open another system keyboard
 const auto replay=lastRequest.ticket;
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Confirmed,"初始😀");Pump();
 LuaNumber(state,"state.edits==0");
 Queue(replay,text::KeyboardResultStatus::Confirmed,"重复完成");Pump();
 LuaNumber(state,"state.edits==0");
 Start();Queue(lastRequest.ticket,text::KeyboardResultStatus::Confirmed,"");Pump();
 LuaNumber(state,"state.edits==1 and state.value==''");
 Run(state,"ImGui.UpdateData('field',ImGuiData.Value,'保留😀')");
 LuaNumber(state,"state.edits==1");
 Start();assert(Initial()=="保留😀");
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Cancelled,"");Pump();
 LuaNumber(state,"state.edits==1 and state.value==''");
 Start();assert(Initial()=="保留😀");
 Queue(lastRequest.ticket,text::KeyboardResultStatus::InvalidText,"损坏结果");Pump();
 LuaNumber(state,"state.edits==1 and state.value==''");
 Start();assert(Initial()=="保留😀");
 const auto beforeDelete=lastRequest.ticket;
 Run(state,R"lua(
ImGui.RemoveElement('field')
ImGui.AddInputText('text-window','field','Field',function(value)
 state.value=value;state.edits=state.edits+1
end,'新元素','Hint')
)lua");
 Draw();
 Queue(beforeDelete,text::KeyboardResultStatus::Confirmed,"过期删除回调");Pump();
 LuaNumber(state,"state.edits==1");Start();assert(Initial()=="新元素");
 const auto beforeReset=lastRequest.ticket;
 Scene(state,false,"Reset后");
 Queue(beforeReset,text::KeyboardResultStatus::Confirmed,"过期Reset回调");Pump();
 LuaNumber(state,"state.edits==1");Start();assert(Initial()=="Reset后");
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Cancelled,"");Pump();
 Scene(state,true,"前\n中😀\n后");
 assert(captured.find("前")!=std::string::npos&&captured.find("中😀")!=std::string::npos&&captured.find("后")!=std::string::npos);
 Start();assert(Initial()=="后");
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Confirmed,"尾😀");Pump();
 assert(Value(state)=="前\n中😀\n尾😀");LuaNumber(state,"state.edits==2");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::PreviousTab)));
 assert(Value(state)=="前\n中😀\n尾😀\n");LuaNumber(state,"state.edits==3");
 static_cast<void>(UpdateRepentogonImGui(Press(ImGuiNavAction::Left)));
 static_cast<void>(UpdateRepentogonImGui(Press(ImGuiNavAction::Up)));
 LuaNumber(state,"state.edits==3");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::NextTab))); // selection mode, not a text change
 static_cast<void>(UpdateRepentogonImGui(Press(ImGuiNavAction::Left)));
 LuaNumber(state,"state.edits==3");
 Draw();assert(captured.find('|')!=std::string::npos);
 auto selectionDrawing=captured;
 selectionDrawing.erase(std::remove(selectionDrawing.begin(),selectionDrawing.end(),'|'),selectionDrawing.end());
 assert(selectionDrawing.find("[😀]")!=std::string::npos);
 const std::string large(1300,'x');Scene(state,false,large);Start();
 assert(lastRequest.begin>0 && lastRequest.initialUnits.size()<=501 && lastRequest.end==large.size());
 const auto expected=large.substr(0,lastRequest.begin)+"替换😀"+large.substr(lastRequest.end);
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Confirmed,"替换😀");Pump();
 assert(Value(state)==expected && Value(state).size()>500);LuaNumber(state,"state.edits==4");
 Scene(state,false,"隐藏前");Start();
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Confirmed,"隐藏完成😀");
 LuaNumber(state,"state.edits==4");
 Run(state,"ImGui.Hide()");Pump();
 assert(!completionReady);LuaNumber(state,"state.edits==5 and state.value=='隐藏完成😀'");
 // Edited may Reset and reuse every slot while the same input frame still
 // carries Accept. Neither the old pointer nor its replacement may be edited.
 Run(state,R"lua(
ImGui.Reset()
state.reentryEdits=0
state.replacementEdits=0
local function build(callback,value)
 ImGui.CreateMenu('text-menu','Text')
 ImGui.AddElement('text-menu','open-text',ImGuiElement.MenuItem,'Open')
 ImGui.CreateWindow('text-window','Text window');ImGui.SetWindowSize('text-window',600,500)
 ImGui.LinkWindowToElement('text-window','open-text')
 ImGui.AddInputTextMultiline('text-window','field','Field',callback,value,3)
 ImGui.Show()
end
build(function(value)
 assert(value=='原始\n')
 state.reentryEdits=state.reentryEdits+1
 ImGui.Reset()
 build(function() state.replacementEdits=state.replacementEdits+1 end,'复用😀')
end,'原始')
)lua");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));Draw();
 Start();assert(Initial()=="原始");
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Cancelled,"");Pump();
 const auto beforeReentry=launches;
 ImGuiInputFrame reentry{};reentry.previousTab=true;reentry.accept=true;
 assert(UpdateRepentogonImGui(reentry));
 assert(launches==beforeReentry && !completionReady);
 LuaNumber(state,"state.reentryEdits==1 and state.replacementEdits==0 and state.edits==5");
 assert(UpdateRepentogonImGui(Press(ImGuiNavAction::Accept)));Draw();
 assert(captured.find("复用😀")!=std::string::npos && captured.find("原始")==std::string::npos);
 Start();assert(launches==beforeReentry+1 && Initial()=="复用😀");
 Queue(lastRequest.ticket,text::KeyboardResultStatus::Cancelled,"");Pump();
 LuaNumber(state,"state.reentryEdits==1 and state.replacementEdits==0 and state.edits==5");
 ResetRepentogonImGui(state);text::SetKeyboardPort({});lua_close(state);
}
'''

class ImGuiTextTests(unittest.TestCase):
 def test_actual_lua_registration_and_keyboard_edit_delivery(self):
  with tempfile.TemporaryDirectory(prefix='imgui-text-frontend-') as temp:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(temp),harness_source=DRIVER)
   result=subprocess.run([str(binary)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
