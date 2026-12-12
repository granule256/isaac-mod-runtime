"""Cached Lua player references retain observed controller identity after destruction."""
from pathlib import Path
import tempfile,subprocess,unittest
from .test_support import build_lua_harness
from .test_lua_batch312_coop_ghost import HARNESS as PLAYER_HARNESS,SOURCE
PREFIX=PLAYER_HARNESS.split('int main(int argc, char** argv) {',1)[0]
DRIVER=PREFIX+r'''
#include "interfaces/lua/entity_lifetime.hpp"
static bool CheckErrors(){
 if(!LuaRuntime::TakeCallbackError())return true;
 char error[512]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error,sizeof(error)));
 std::fprintf(stderr,"controller retirement callback failed: %s\n",error);return false;
}
int main(){
 PublishFakeGame(0,0);
 WriteAt<std::int32_t>(g_PlayerBytes,0x19ec,33);
 LuaRuntime::SetGameBindings(AddressOf(g_OwnerSlotBytes),0x2222);
 const char script[]=R"LUA(
local p=assert(Isaac.GetPlayer(0))
assert(p.ControllerIndex==33)
local m=RegisterMod('controller-retirement',1)
local phase=0
m:AddCallback(ModCallbacks.MC_POST_RENDER,function()
 phase=phase+1
 assert(p.ControllerIndex==77,'retired player lost final native controller identity')
 assert(not p:Exists())
 assert(Input.IsButtonTriggered(-1,p.ControllerIndex)==false)
 assert(p.Position==nil,'retired player unexpectedly exposed native position')
 if phase==2 then
  local q=assert(Isaac.GetPlayer(0))
  assert(q.ControllerIndex==2147483647)
  assert(q~=p and p.ControllerIndex==77,'new player allocation replaced old identity')
 end
 print('CONTROLLER_RETIRED_PHASE',phase,p.ControllerIndex)
end)
)LUA";
 if(LuaRuntime::InitializeFromBuffer(script,sizeof(script)-1,"@controller-retirement.lua")!=LuaRuntime::LuaInitResult::Success)return 1;
 WriteAt<std::int32_t>(g_PlayerBytes,0x19ec,77);
 isaac::runtime::RetireEntityLifetime(AddressOf(g_PlayerBytes));
 WriteAt<std::uintptr_t>(g_PlayerBytes,0,0);
 WriteAt<std::int32_t>(g_PlayerBytes,0x19ec,-123);
 LuaRuntime::DispatchPostRender(1);if(!CheckErrors())return 2;
 WriteAt<std::uintptr_t>(g_PlayerBytes,0,g_EngineBase+kEntityPlayerVtableOffset);
 WriteAt<std::int32_t>(g_PlayerBytes,0x19ec,2147483647);
 LuaRuntime::DispatchPostRender(1);if(!CheckErrors())return 3;
}
'''
class ControllerRetirementTests(unittest.TestCase):
 def test_final_native_identity_survives_retirement_and_address_reuse(self):
  with tempfile.TemporaryDirectory(prefix='player-controller-retirement-')as directory:
   binary=build_lua_harness(source_root=SOURCE,workdir=Path(directory),harness_source=DRIVER)
   result=subprocess.run([str(binary)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
   self.assertIn('CONTROLLER_RETIRED_PHASE\t2',result.stdout)
