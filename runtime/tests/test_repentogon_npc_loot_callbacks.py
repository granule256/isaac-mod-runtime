"""NPC loot callbacks use NPC Type filters and preserve list ownership."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_repentogon_pickup_loot_list as loot
from . import test_support
class NpcLootCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  helpers=loot.DRIVER[loot.DRIVER.index('namespace {'):loot.DRIVER.index('int main(')]
  helpers=helpers.replace('LuaRuntime::RngHandle* PushRng','[[maybe_unused]] LuaRuntime::RngHandle* PushRng')
  source=fixture.RUNTIME_DRIVER.replace('int main(',helpers+'\nint main(',1)
  source='#include \"interfaces/lua/repentogon_pickup_loot_list.hpp\"\n'+source
  source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="npc_loot"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_NPC_GET_LOOT_LIST==1337 and ModCallbacks.MC_POST_NPC_GET_LOOT_LIST==1339)
 assert(_hasMethod('EntityNPC','GetLootList') and _hasMethod('EntityPickup','GetLootList'))
 m:AddCallback(1337,function(_,npc,advance,rng)
 assert(npc.Type==20 and advance==false and rng:GetSeed()==123)
 local own=npc:GetLootList();assert(#own:GetEntries()==1 and own:GetEntries()[1]:GetSeed()==88)
 local advanced=npc:GetLootList(true);assert(advanced:GetEntries()[1]:GetSeed()==89)
 saved_rng=rng;local list=LootList();list:PushEntry(5,20,1,42,rng);return list end,20)
 m:AddCallback(1337,function()error('wrong NPC type')end,7)
 m:AddCallback(1339,function(_,npc,list,advance,rng)
 assert(npc.Type==20 and not advance and rng:GetSeed()==123)
 assert(#list:GetEntries()==1);list:PushEntry(5,10,2,43,rng);saved_list=list;calls=calls+1 end,20)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="npc_loot"){
 SetRepentogonPickupLootListTestBindings({0,AddBack,Destroy});
 entity[kEntityExistsOffset]=1;const auto vtable=Address(module.data())+kEntityNpcVtableOffset;std::memcpy(entity,&vtable,sizeof(vtable));
 const std::array<std::uint32_t,4> rng{123,13,7,17};std::memcpy(entity+0x3d8,rng.data(),16);
 port.queryEntityLootList=+[](std::uintptr_t object,bool advance,std::uintptr_t destination)noexcept {
  assert(object==Address(entity));auto* h=reinterpret_cast<Header*>(destination);AddBack(h);
  auto* entry=reinterpret_cast<StoredEntry*>(*reinterpret_cast<std::uintptr_t*>(h->mapBegin));
  *entry={5,20,1,advance?89U:88U,0};h->size=1;return true;
 };
 Header list{};Event event{1337,EventKind::PickupLootList,Address(entity)};
 event.lootList=Address(&list);event.lootRng=Address(entity+0x3d8);
 auto r=Dispatch(event);Check();assert(r.hasObject&&list.size==1);
 event.id=1339;r=Dispatch(event);Check();assert(list.size==2&&Number("calls")==1);
 Destroy(&list);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'npc_loot'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
