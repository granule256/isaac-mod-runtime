"""ImGui coordinate helpers use the active native render target and PC transforms."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
from .test_repentogon_in_game import PREFIX
SOURCE=Path(__file__).resolve().parents[1]/'source'
DRIVER=PREFIX+r'''
#include <vector>
#include "game_observer.hpp"
GameRoomObservation ReadGameRenderOffset(std::uintptr_t slot,GameRenderOffset* out) {
 assert(slot==0x1234);*out={5,8};return GameRoomObservation::Success;
}
int main(){
 std::vector<unsigned char> module(kIsaacScreenHeightSlotOffset+8);float width=1280,height=720;
 auto wp=reinterpret_cast<std::uintptr_t>(&width),hp=reinterpret_cast<std::uintptr_t>(&height);
 std::memcpy(module.data()+kIsaacScreenWidthSlotOffset,&wp,8);std::memcpy(module.data()+kIsaacScreenHeightSlotOffset,&hp,8);
 LuaRuntime::SetGameBindings(0x1234,0);
 LuaRuntime::SetEngineModuleBase(reinterpret_cast<std::uintptr_t>(module.data()));
 Files files(true);SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();
 const repentogon::NativePort port{Ready,Ready};repentogon::SetNativePort(&port);
 const char* script=R"lua(
 local origin,size=ImGui.GetGameWindowRect()
 assert(origin.X==0 and origin.Y==0 and size.X==1280 and size.Y==720)
 local original=Isaac.RenderToWorld(Vector(502,290))
 assert(math.abs(original.X-100)<0.0001 and math.abs(original.Y-160)<0.0001)
 assert(not pcall(Isaac.RenderToWorld,{}))
 Isaac.WorldToScreen=function(pos)return Vector(pos.X+10,pos.Y+20)end
 Isaac.RenderToWorld=function(pos)return Vector(pos.X-10,pos.Y-20)end
 Isaac.GetScreenWidth=function()return 640 end
 Isaac.GetScreenHeight=function()return 360 end
 local point=Vector(23,47)
 local projected=ImGui.WorldToImGui(point)
 assert(projected.X==66 and projected.Y==134 and point.X==23)
 local roundtrip=ImGui.ImGuiToWorld(projected)
 assert(roundtrip.X==point.X and roundtrip.Y==point.Y)
 )lua";
 if(LuaRuntime::InitializeFromBuffer(script,std::strlen(script),"@imgui-coordinates.lua")!=LuaRuntime::LuaInitResult::Success){
 char error[2048]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error,sizeof(error)));std::fprintf(stderr,"%s\n",error);return 1;}
 assert(LuaRuntime::ShutdownForModReload());repentogon::SetNativePort(nullptr);SetSessionSaveFilePort(nullptr);
}
'''
class ImGuiCoordinateTests(unittest.TestCase):
 def test_native_size_and_coordinate_roundtrip(self):
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(d),harness_source=DRIVER)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
