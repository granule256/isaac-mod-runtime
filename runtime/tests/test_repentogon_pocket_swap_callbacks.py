"""Pocket-swap and natural projectile-death callbacks use real entity views."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class PocketSwapCallbackTests(unittest.TestCase):
 def test_production_dispatch(self):
  source=fixture.RUNTIME_DRIVER.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="pocket_swap"){
 script+=R"lua(
 assert(ModCallbacks.MC_PRE_PLAYER_POCKET_ITEMS_SWAP==1287)
 m:AddCallback(1223,function(_,npc)assert(npc and npc.Type==20);calls=calls+1 end,20)
 m:AddCallback(1223,function()error("wrong NPC type filter")end,7)
 m:AddCallback(1032,function(_,projectile)assert(projectile and projectile.Type==9);calls=calls+1 end,7)
 m:AddCallback(1287,function(_,player)assert(player and player.Type==1);calls=calls+1;return true end)
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="pocket_swap"){
 const unsigned playerType=1;std::memcpy(entity+kEntityTypeOffset,&playerType,4);entity[kEntityExistsOffset]=1;
 const auto playerVtable=Address(module.data())+kEntityPlayerVtableOffset;std::memcpy(entity,&playerVtable,sizeof(playerVtable));
 NativeCallbackArguments args;args.AddEntity(Address(entity));Event e{1287,EventKind::NativeBatch2};e.nativeArguments=&args;
 auto r=Dispatch(e);Check();assert(r.hasBoolean&&r.boolean&&Number("calls")==1);
 const unsigned projectileType=9;std::memcpy(collider+kEntityTypeOffset,&projectileType,4);const unsigned variant=7;std::memcpy(collider+kEntityVariantOffset,&variant,4);collider[kEntityExistsOffset]=1;
 const auto projectileVtable=Address(module.data())+kEntityProjectileVtableOffset;std::memcpy(collider,&projectileVtable,sizeof(projectileVtable));
 Dispatch({1032,EventKind::Entity,Address(collider)});Check();assert(Number("calls")==2);
 NativeCallbackArguments regenArgs;regenArgs.AddEntity(Address(entity));regenArgs.filterByFirst=true;
 const unsigned npcType=20;std::memcpy(entity+kEntityTypeOffset,&npcType,4);const auto npcVtable=Address(module.data())+kEntityNpcVtableOffset;std::memcpy(entity,&npcVtable,sizeof(npcVtable));
 Event regen{1223,EventKind::NativeBatch2};regen.nativeArguments=&regenArgs;regen.first=20;Dispatch(regen);Check();assert(Number("calls")==3);
 const unsigned otherVariant=8;std::memcpy(collider+kEntityVariantOffset,&otherVariant,4);Dispatch({1032,EventKind::Entity,Address(collider)});Check();assert(Number("calls")==3);
 }else if(mode=="catalog"){
            assert(''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'pocket_swap'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
