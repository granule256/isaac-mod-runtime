"""ESSM mod-isolated payloads keep cyclic snapshots and reject corrupt imports."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class EntitySaveStateDataModuleTests(unittest.TestCase):
 def test_payload_isolation_snapshot_copy_restore_export_and_import(self):
  source='#include "interfaces/lua/entity_save_state_data_module.hpp"\n'+fixture.RUNTIME_DRIVER
  source=source.replace('static void Extensions(lua_State* state) noexcept {',r'''static int Factory(lua_State* state){return PushEntitySaveStateDataModule(state);}
static void Extensions(lua_State* state) noexcept {
 lua_pushcfunction(state,Factory);lua_setglobal(state,"_factory");''',1)
  source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="entity_state_data"){
 script+=R"lua(
 local function owner(mod)assert(type(mod)=='table'and mod.identity,'invalid mod');return mod.identity end
 local function entity(e)assert(type(e)=='table'and e.alive,'expired entity');return e.token end
 local function state(id)assert(math.type(id)=='integer'and id>0,'invalid state');return id end
 local function make()return _factory(owner,entity,state)end
 local sm=make();local ma={identity='Alpha'};local alias={identity='Alpha'};local mb={identity='Beta'}
 local a={alive=true,token={}};local b={alive=true,token={}}
 local data,existed=sm.getEntity(ma,a);assert(not existed);data.value=17;data.self=data;data.bad=function()end
 local same,exists=sm.getEntity(alias,a);assert(exists and rawequal(same,data))
 assert(sm.tryEntity(mb,a)==nil);sm.getEntity(mb,a).value=31
 sm.store(a,1);data.value=99
 local saved,had=sm.getState(ma,1);assert(had and saved.value==17 and saved.self==saved and saved.bad==nil)
 sm.restore(b,1);local restored=sm.getEntity(ma,b);assert(restored.value==17 and restored.self==restored and restored~=saved)
 assert(sm.getEntity(mb,b).value==31)
 sm.copy({1},{2});local second=sm.getState(ma,2);assert(second~=saved and second.value==17);second.value=23
 local payloads=sm.export({1,2},55);local text=json.encode(payloads.Alpha)
 local loaded=make();assert(loaded.import('Alpha',{1,2},{10,11},json.decode(text),55))
 assert(loaded.getState(ma,10).value==17 and loaded.getState(ma,11).value==23)
 local before=loaded.getState(ma,10)
 local packed=sm.exportText({1,2},55)
 local aggregate=make();assert(aggregate.importText({1,2},{10,11},packed,55))
 assert(aggregate.getState(ma,10).value==17 and aggregate.getState(ma,11).value==23)
 local savedBefore=aggregate.getState(ma,10)
 local invalid=json.decode(packed);invalid.Beta.checksum=56
 savedBefore.value=999
 assert(aggregate.importText({1,2},{10,11},json.encode(invalid),55))
 assert(aggregate.getState(ma,10).value==17 and aggregate.getState(ma,10)~=savedBefore)
 assert(not aggregate.importText({1,2},{10,11},'{',55))
 assert(loaded.import('Alpha',{1,2},{10,11},json.decode(text),56)==false and loaded.getState(ma,10)==before)
 local corrupt=json.decode(text);corrupt.data._links[1].bad=999
 assert(loaded.import('Alpha',{1,2},{10,11},corrupt,55)==false and loaded.getState(ma,10)==before)
 sm.clear({1});assert(sm.tryState(ma,1)==nil and sm.tryState(ma,2)==second)
 a.alive=false;assert(not pcall(sm.getEntity,ma,a))
 local reused={alive=true,token={}};assert(sm.tryEntity(ma,reused)==nil)
 assert(not pcall(sm.getEntity,{},b))
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'entity_state_data'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
