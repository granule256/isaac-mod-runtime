"""Weighted selection matches the pinned PC RNG, merge and overflow contracts."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_support
from .test_repentogon_in_game import PREFIX
SOURCE = Path(__file__).resolve().parents[1] / "source"
DRIVER = PREFIX + r'''
static int Seed(lua_State* L) {
 auto* r=static_cast<LuaRuntime::RngHandle*>(lua_newuserdata(L,sizeof(LuaRuntime::RngHandle)));
 new(r) LuaRuntime::RngHandle{};
 std::uint32_t fields[]{static_cast<std::uint32_t>(luaL_checkinteger(L,1)),5,9,7};
 std::memcpy(r->storage.data(),fields,sizeof(fields));
 luaL_getmetatable(L,LuaRuntime::kRngMetatable);lua_setmetatable(L,-2);return 1;
}
static void Extensions(lua_State* L) noexcept {lua_pushcfunction(L,Seed);lua_setglobal(L,"_rng");}
int main(){
 Files files(true);SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();
 const repentogon::NativePort port{Ready,Ready};repentogon::SetNativePort(&port);
 LuaRuntime::SetRuntimeExtensionInstaller(Extensions);
 const char* script=R"lua(
local p=WeightedOutcomePicker()
assert(getmetatable(p).__class=='WeightedOutcomePicker')
assert(p:GetNumOutcomes()==0)
local r=_rng(123)
assert(p:PickOutcome(r)==0 and r:GetSeed()==61848)
p:AddOutcomeWeight(10,2);p:AddOutcomeWeight(20,3);p:AddOutcomeWeight(10,4)
local o=p:GetOutcomes()
assert(#o==2 and o[1].Value==10 and o[1].Weight==6 and o[2].Weight==3)
o[1].Weight=100;assert(p:GetOutcomes()[1].Weight==6)
local r=_rng(123)
assert(p:PickOutcome(r)==10 and r:GetSeed()==61848)
assert(p:PickOutcome(r)==20 and r:GetSeed()==32442280)
p:AddOutcomeWeight(10,-7)
assert(p:GetOutcomes()[1].Weight==0)
p:AddOutcomeWeight(30,-1);assert(p:GetNumOutcomes()==2)
p:AddOutcomeFloat(30,1.239);p:AddOutcomeFloat(40,0.25,1000)
assert(p:GetOutcomes()[3].Weight==123 and p:GetOutcomes()[4].Weight==250)
p:RemoveOutcome(20);assert(p:GetNumOutcomes()==3 and p:GetOutcomes()[2].Value==30)
p:ClearOutcomes();assert(p:GetNumOutcomes()==0)
p:AddOutcomeWeight(1,2147483647);p:AddOutcomeWeight(1,1)
assert(p:GetOutcomes()[1].Weight==0)
p:ClearOutcomes();p:AddOutcomeWeight(1,2147483647);p:AddOutcomeWeight(2,2147483647)
-- uint32 total and signed cumulative comparison, as in PC PickOutcome.
local r=_rng(4294967295)
local n=r:GetSeed()
assert(p:PickOutcome(r)==1 and r:GetSeed()~=n)
assert(not pcall(function()p:PickOutcome({})end))
assert(not pcall(function()p:AddOutcomeWeight(1,'bad')end))
assert(not pcall(function()p:AddOutcomeFloat(1,0/0)end))
assert(not pcall(function()p:PickOutcome(_rng(0))end))
for i=1,200 do local q=WeightedOutcomePicker();q:AddOutcomeWeight(i,1) end
collectgarbage('collect')
)lua";
 if(LuaRuntime::InitializeFromBuffer(script,std::strlen(script),"@weighted-picker.lua")!=LuaRuntime::LuaInitResult::Success){
 char error[2048]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error,sizeof(error)));std::fprintf(stderr,"%s\n",error);return 1;}
 assert(LuaRuntime::ShutdownForModReload());LuaRuntime::SetRuntimeExtensionInstaller(nullptr);
 repentogon::SetNativePort(nullptr);SetSessionSaveFilePort(nullptr);
}
'''
class WeightedPickerTests(unittest.TestCase):
 def test_pc_selection_and_owned_lifetime(self):
  with tempfile.TemporaryDirectory(prefix="repentogon-picker-") as folder:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(folder),harness_source=DRIVER)
   result=subprocess.run([str(binary)],capture_output=True,text=True)
   self.assertEqual(result.returncode,0,result.stdout+result.stderr)
