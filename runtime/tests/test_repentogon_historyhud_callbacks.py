"""HistoryHUD callbacks through the composed production Lua runtime and parser."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from . import test_repentogon_callbacks as fixture
from . import test_support

# Reuse only the callback harness setup. No replacement bootstrap, parser,
# argument packer, catalog, or production method is supplied by this test.
BASE=fixture.RUNTIME_DRIVER.split('static const RepentogonCallbackBinding expected[]=',1)[0]
DRIVER=BASE+r'''
#include "interfaces/lua/repentogon_historyhud_api.hpp"
#include <fstream>
#include <iterator>

static int historyStep;
static int Step(lua_State* L){lua_pushinteger(L,historyStep);return 1;}
static void HistoryExtensions(lua_State* L) noexcept {
 Extensions(L);lua_pushcfunction(L,Step);lua_setglobal(L,"_historyStep");
}
struct Hidden {bool collectibles[64]{},trinkets[64]{};};
static void AddHidden(void* opaque,std::int64_t id,bool trinket) noexcept {
 assert(id>=0&&id<64);auto& hidden=*static_cast<Hidden*>(opaque);
 (trinket?hidden.trinkets:hidden.collectibles)[id]=true;
}
int main(int argc,char**argv){
 assert(argc==2);
 // The remaining BASE declarations support other callback fixtures.
 (void)entity;(void)collider;(void)grid;(void)game;(void)room;(void)descriptor;
 (void)&RejectCleanupAllocation;
 std::ifstream file(argv[1],std::ios::binary);
 module.assign(std::istreambuf_iterator<char>(file),{});
 assert(module.size()>kGameOwnerGlobalSlotOffset+8);
 std::vector<unsigned char> historyGame(0x24ee70+0xb40);
 std::uintptr_t gamePointer=Address(historyGame.data());
 std::uintptr_t ownerPointer=Address(&gamePointer);
 LuaRuntime::SetGameBindings(Address(&ownerPointer),0);
 LuaRuntime::SetEngineModuleBase(Address(module.data()));
 const auto hud=gamePointer+kGameHudObjectOffset+0xc5c68;
 Files files;SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();
 SetNativePort(&port);LuaRuntime::SetRuntimeExtensionInstaller(HistoryExtensions);
 const char* script=R"lua(
assert(REPENTOGON)
canonicalNames=(ModCallbacks.MC_PRE_HISTORYHUD_RENDER==1027 and
 ModCallbacks.MC_POST_HISTORYHUD_RENDER==1028 and
 ModCallbacks.MC_POST_HISTORYHUD_RECOMPUTE==1029) and 1 or 0
local m=RegisterMod('history-native-dispatch',1)
preOrder=0;lateCalls=0;postCalls=0;index0=0;index1=0;indexAny=0
local function typed(h)
 assert(type(h)=='userdata' and getmetatable(h).__type=='HistoryHUD')
 assert(getmetatable(HistoryHUD).__class==getmetatable(h))
 assert(type(h.GetItems)=='function' and type(h.GetCollectibleOffsets)=='function')
 assert(h:GetPlayer(0)==nil and h:GetPlayer(1)==nil)
end
local function renderArgs(h,pos,mini,...)
 typed(h);assert(type(pos)=='userdata' and pos.X==12 and pos.Y==34)
 assert(pos:Length()==Vector(12,34):Length())
 assert(type(mini)=='boolean' and mini==true and select('#',...)==0)
end
m:AddPriorityCallback(1027,0,function(_,h,pos,mini,...)
 renderArgs(h,pos,mini,...);preOrder=1
 return {HideCollectibles={20,20},HideTrinkets={3}}
end,77) -- native render has nil filter, so this Param must still match
m:AddPriorityCallback(1027,1,function(_,h,pos,mini,...)
 renderArgs(h,pos,mini,...);preOrder=preOrder*10+2
 return {HideCollectibles={30},HideTrinkets={4,3}}
end,88)
m:AddPriorityCallback(1027,2,function()
 preOrder=preOrder*10+3
 if _historyStep()==1 then return false end
 return true -- true must neither stop traversal nor discard the merged table
end)
m:AddPriorityCallback(1027,3,function()preOrder=preOrder*10+4;lateCalls=lateCalls+1 end)
m:AddCallback(1028,function(_,h,pos,mini,...)
 renderArgs(h,pos,mini,...);postCalls=postCalls+1;pos.Y=88;return false
end,0)
m:AddCallback(1028,function(_,h,pos,mini,...)
 typed(h);assert(pos.X==12 and pos.Y==88 and mini==true and select('#',...)==0)
 postCalls=postCalls+1;return 123
end,1)
m:AddCallback(1028,function()postCalls=postCalls+1 end,999)
m:AddCallback(1029,function(_,h,index,...)
 typed(h);assert(index==0 and select('#',...)==0);index0=index0+1;return false
end,0)
m:AddCallback(1029,function(_,h,index,...)
 typed(h);assert(index==1 and select('#',...)==0);index1=index1+1;return false
end,1)
m:AddCallback(1029,function(_,h,index,...)
 typed(h);assert((index==0 or index==1) and select('#',...)==0);indexAny=indexAny+1;return 45
end)
m:AddCallback(1029,function(_,h,index)
 typed(h);assert(index==1);index1=index1+1;return {1,2}
end,1)
)lua";
 const auto initialized=LuaRuntime::InitializeFromBuffer(script,std::strlen(script),"@history-dispatch.lua");
 if(initialized!=LuaRuntime::LuaInitResult::Success){char error[2048]{};
  static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error,sizeof(error)));std::fprintf(stderr,"%s\n",error);return 1;
 }
 assert(Listening(1027)&&Listening(1028)&&Listening(1029));
 Vector position{12,34};Hidden hidden{};
 NativeCallbackArguments args;args.AddHistoryHud(hud);args.AddVector(&position);args.AddBoolean(true);
 HistoryHudHideSink sink{&hidden,AddHidden};
 Event pre{1027,EventKind::NativeBatch2};pre.nativeArguments=&args;pre.historyHudHide=&sink;
 auto result=Dispatch(pre);Check();
 assert(!result.failed&&result.hasTable&&!result.hasBoolean);
 assert(hidden.collectibles[20]&&hidden.collectibles[30]&&hidden.trinkets[3]&&hidden.trinkets[4]);
 assert(!hidden.trinkets[20]&&Number("preOrder")==1234&&Number("lateCalls")==1);
 historyStep=1;hidden={};result=Dispatch(pre);Check();
 assert(!result.failed&&result.hasBoolean&&!result.boolean&&!result.hasTable);
 assert(!hidden.collectibles[20]&&!hidden.trinkets[3]);
 assert(Number("preOrder")==123&&Number("lateCalls")==1);
 Event post{1028,EventKind::NativeBatch2};post.nativeArguments=&args;
 result=Dispatch(post);Check();
 assert(!result.failed&&!result.hasBoolean&&!result.hasInteger&&!result.hasTable&&Number("postCalls")==3);
 assert(position.x==12&&position.y==34); // Lua receives a copy, never the native Vector.
 NativeCallbackArguments recompute;recompute.AddHistoryHud(hud);recompute.AddInteger(1);recompute.filterByFirst=true;
 Event refresh{1029,EventKind::NativeBatch2};refresh.first=1;refresh.nativeArguments=&recompute;
 result=Dispatch(refresh);Check();
 assert(!result.failed&&!result.hasBoolean&&!result.hasInteger&&!result.hasTable);
 assert(Number("index0")==0&&Number("index1")==2&&Number("indexAny")==1);
 refresh.first=0;recompute.items[1].integer=0;result=Dispatch(refresh);Check();
 assert(!result.failed&&!result.hasBoolean&&!result.hasInteger&&!result.hasTable);
 assert(Number("index0")==1&&Number("index1")==2&&Number("indexAny")==2);
 const bool namesMatch=Number("canonicalNames")==1;
 assert(LuaRuntime::ShutdownForModReload());SetNativePort(nullptr);SetSessionSaveFilePort(nullptr);
 LuaRuntime::SetRuntimeExtensionInstaller(nullptr);LuaRuntime::SetGameBindings(0,0);LuaRuntime::SetEngineModuleBase(0);
 if(!namesMatch){std::fprintf(stderr,"HistoryHUD dispatch assertions passed, but PC callback names MC_PRE_HISTORYHUD_RENDER / MC_POST_HISTORYHUD_RENDER / MC_POST_HISTORYHUD_RECOMPUTE are missing\n");return 1;}
}
'''


class HistoryHudCallbackTests(unittest.TestCase):
    def test_composed_runtime_dispatch(self):
        nro = test_support.original_nro()
        with tempfile.TemporaryDirectory(prefix='historyhud-runtime-') as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=DRIVER)
            result=subprocess.run([str(binary),str(nro)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
