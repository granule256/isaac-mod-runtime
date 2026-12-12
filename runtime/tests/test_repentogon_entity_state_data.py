"""ESSM production registration preserves mod identity and entity lifetimes."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_support
from .test_entity_save_state_resolution import DRIVER as BASE, SOURCE

DRIVER = BASE.replace('#include "interfaces/lua/repentogon_save_state_api.hpp"', r'''
#include "interfaces/lua/repentogon_save_state_api.hpp"
#include "interfaces/lua/repentogon_entity_state_data.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/mod_lifecycle_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "application/repentogon/entity_save_state_ids.hpp"
''', 1)
DRIVER = DRIVER.replace('static void Extensions(lua_State* state) noexcept {', r'''
static std::vector<unsigned char> entity(0x800);
static std::uintptr_t E() {return Address(entity);}
static bool StateId(std::uintptr_t state,std::uint32_t* id) noexcept {
 if(state!=entityBeginAddress)return false;*id=0;return true;
}
static save_state_ids::Words original{0xfedcba98U,-1};
static RepentogonEntityStateLookup OriginalWords(std::uintptr_t saved,save_state_ids::Words* out) noexcept {
 if(saved!=entityBeginAddress)return RepentogonEntityStateLookup::Untracked;
 *out=original;return RepentogonEntityStateLookup::Tracked;
}
static bool UpdateOriginalWords(std::uintptr_t saved,const save_state_ids::Words& words) noexcept {
 if(saved!=entityBeginAddress)return false;original=words;return true;
}
static int Store(lua_State*) {RepentogonStoreEntityStateData(E(),0);return 0;}
static int Restore(lua_State*) {RepentogonRestoreEntityStateData(E(),0);return 0;}
static int Origin(lua_State* state) {
 TrackLoadedMod(state,1,luaL_checkstring(state,2),false);return 0;
}
static int Export(lua_State* state) {
 const std::uint32_t ids[]{0};std::string text;
 assert(RepentogonExportEntityStateData(ids,55,&text));
 lua_pushlstring(state,text.data(),text.size());return 1;
}
static int Retire(lua_State* state) {
 RetireEntityLifetime(E());PushEntityCallbackArgument(state,E());lua_setglobal(state,"fresh");return 0;
}
static bool closedWithoutData{};
static int Suspend(lua_State* state) {
 SuspendRepentogonEnvironment(state);
 assert(RepentogonEntityStateDataReady());return 0;
}
static int Closing(lua_State*) {
 assert(!RepentogonEntityStateDataReady());closedWithoutData=true;return 0;
}
static void Extensions(lua_State* state) noexcept {
 lua_pushcfunction(state,Suspend);lua_setglobal(state,"_suspend");
 lua_newuserdata(state,1);lua_newtable(state);
 lua_pushcfunction(state,Closing);lua_setfield(state,-2,"__gc");
 lua_setmetatable(state,-2);lua_setglobal(state,"_closeProbe");
 PushEntityCallbackArgument(state,E());lua_setglobal(state,"entity");
 PushEntityCallbackArgument(state,E());lua_setglobal(state,"alias");
 lua_pushcfunction(state,Store);lua_setglobal(state,"_store");
 lua_pushcfunction(state,Restore);lua_setglobal(state,"_restore");
 lua_pushcfunction(state,Origin);lua_setglobal(state,"_origin");
 lua_pushcfunction(state,Export);lua_setglobal(state,"_export");
 lua_pushcfunction(state,Retire);lua_setglobal(state,"_retire");
''', 1)
DRIVER = DRIVER.replace('LuaRuntime::ObserveGameThread();', r'''
 Put(entity,0,std::uintptr_t{Address(module)+kEntityVtableRangeBeginOffset});
 Put(entity,kEntityTypeOffset,std::uint32_t{10});
 const RepentogonEntityStateDataPort entityStatePort{StateId,OriginalWords,UpdateOriginalWords};
 SetRepentogonEntityStateDataPort(&entityStatePort);
 LuaRuntime::ObserveGameThread();''', 1)
start = DRIVER.index('local entities = desc:GetEntitiesSaveState()')
end = DRIVER.index(')lua";', start)
DRIVER = DRIVER[:start] + r'''
local m=RegisterMod('entity-state',1)
local n=RegisterMod('entity-state-other',1)
_origin(m,'mods/first');_origin(n,'mods/second')
assert(type(EntitySaveStateManager.GetEntityData)=='function')
assert(type(SaveStateManager.GetEntitySaveStateData)=='function')
local sm=EntitySaveStateManager
local data,exists=sm.GetEntityData(m,entity);assert(not exists)
data.value=17;data.self=data
local sameName=RegisterMod('entity-state',1);_origin(sameName,'mods/other')
assert(sm.TryGetEntityData(sameName,entity)==nil)
local sameRoot=RegisterMod('other-reference-name',1);_origin(sameRoot,'mods/first')
assert(sm.GetEntityData(sameRoot,entity)==data)
assert(sm.GetEntityData(m,alias)==data)
assert(SaveStateManager.GetEntityData(m,entity)==data)
assert(sm.TryGetEntityData(n,entity)==nil)
sm.GetEntityData(n,entity).value=29
local view=desc:GetEntitiesSaveState():Get(0)
local unsupported=desc:GetEntitiesSaveState():Get(1)
assert(view:GetI7()==0xfedcba98 and view:GetGridSpawnIdx()==-1)
view:SetI7(0x80000002);assert(view:GetI7()==0x80000002)
assert(not pcall(sm.GetEntitySaveStateData,m,unsupported))
local saves,restores=0,0
m:AddCallback(ModCallbacks.MC_ENTITY_SAVE,function(_,e)
 assert(e.Type==10);saves=saves+1;sm.GetEntityData(m,e).value=21
end)
m:AddCallback(ModCallbacks.MC_ENTITY_RESTORE,function(_,e)
 restores=restores+1;assert(sm.GetEntityData(m,e).value==21)
end)
_store();assert(saves==1)
local saved,had=sm.GetEntitySaveStateData(m,view)
assert(had and saved.value==21 and saved.self==saved)
data.value=99;_restore();assert(restores==1)
local restored=sm.GetEntityData(m,entity)
assert(restored~=data and restored~=saved and restored.self==restored)
assert(sm.GetEntityData(n,entity).value==29)
local bad=RegisterMod('bad-export',1);_origin(bad,'mods/bad')
setmetatable(sm.GetEntitySaveStateData(bad,view),{
 __pairs=function()error('bad owner serialization')end})
local exported=json.decode(_export())
assert(exported['mod:mods/first'].checksum==55)
assert(exported['mod:mods/bad']==nil)
_retire();assert(not pcall(sm.GetEntityData,m,entity))
assert(sm.TryGetEntityData(m,fresh)==nil)
assert(not pcall(sm.GetEntityData,{},fresh))
_reallocateEntityVector();assert(not pcall(sm.GetEntitySaveStateData,m,view))
_suspend();assert(json.decode(_export())['mod:mods/first'].checksum==55)
''' + DRIVER[end:]
DRIVER = DRIVER.replace('assert(LuaRuntime::ShutdownForModReload());',
    'assert(LuaRuntime::ShutdownForModReload());assert(closedWithoutData);', 1)


class EntityStateDataTests(unittest.TestCase):
    def test_internal_data_owner_exists_without_public_extension_apis(self):
        source = DRIVER.replace('Files files(true);', 'Files files(false);', 1)
        start = source.index('const char* script = R"lua(') + len('const char* script = R"lua(')
        end = source.index(')lua";', start)
        source = source[:start] + '''
assert(EntitySaveStateManager==nil and SaveStateManager==nil and REPENTOGON==nil)
assert(_export()=='{}')
_suspend();assert(_export()=='{}')
''' + source[end:]
        with tempfile.TemporaryDirectory(prefix='entity-state-off-') as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=source)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_production_registration_callback_order_and_stale_entities(self):
        with tempfile.TemporaryDirectory(prefix='entity-state-data-') as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
