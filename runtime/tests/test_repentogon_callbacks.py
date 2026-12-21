"""Native REPENTOGON callback delivery through the production Lua callback table."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_support

SOURCE = Path(__file__).resolve().parents[1] / 'source'

# The small VM isolates the real shared-table runner from native installation.
POLICY_DRIVER = r'''
#include "program/callback_bootstrap.hpp"
extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}
#include <cassert>
#include <cstdio>
static int Invoke(lua_State* s) {
    const int n=lua_gettop(s);lua_getfield(s,2,"Function");lua_getfield(s,2,"Mod");
    for(int i=3;i<=n;++i)lua_pushvalue(s,i);lua_call(s,n-1,1);return 1;
}
static int Noop(lua_State*){return 0;}
static int Yes(lua_State* s){lua_pushboolean(s,1);return 1;}
static void Run(lua_State* s,const char* text){
    if(luaL_dostring(s,text)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(s,-1));assert(false);}
}
int main() {
    auto* s=luaL_newstate();
    luaL_requiref(s,"_G",luaopen_base,1);lua_pop(s,1);
    luaL_requiref(s,"table",luaopen_table,1);lua_pop(s,1);
    luaL_requiref(s,"string",luaopen_string,1);lua_pop(s,1);
    Run(s,"debug={getinfo=function()return {name=\'test\'}end}");
    Run(s,"Isaac={SetBuiltInCallbackState=function()end};ModCallbacks={MC_PRE_MOD_UNLOAD=73}");
    assert(luaL_loadbuffer(s,isaac::runtime::kPcCallbackBootstrap,sizeof(isaac::runtime::kPcCallbackBootstrap)-1,"@callbacks.lua")==LUA_OK);
    lua_pushcfunction(s,Invoke);lua_pushcfunction(s,Noop);lua_pushcfunction(s,Yes);
    lua_pushcfunction(s,Invoke);lua_pushnil(s);lua_pushcfunction(s,Yes);lua_call(s,6,5);lua_pop(s,5);
    Run(s,R"lua(
local mt={};mt.__index=mt
mt.__add=function(a,b)return setmetatable({X=a.X+b.X,Y=a.Y+b.Y},mt)end
local function V(x,y)return setmetatable({X=x,Y=y},mt)end
local m={};local calls=0
Isaac.AddPriorityCallback(m,1080,0,function(_,entity,offset)
    calls=calls+1;assert(offset.X==10 and offset.Y==20);return V(2,3)
end,7)
Isaac.AddPriorityCallback(m,1080,1,function(_,entity,offset)
    calls=calls+1;assert(offset.X==12 and offset.Y==23);return V(-1,4)
end,7)
local result=Isaac.RunCallbackWithParam(1080,7,{},V(10,20))
assert(calls==2 and result.X==11 and result.Y==27,'render offsets must accumulate')
local inside=false
Isaac.AddPriorityCallback(m,1084,0,function(_,entity,offset)
 if not inside then
  inside=true;local nested=Isaac.RunCallbackWithParam(1084,7,{},V(100,200));inside=false
  assert(nested.X==103 and nested.Y==207)
 else assert(offset.X==100 and offset.Y==200) end
 return V(2,3)
end,7)
Isaac.AddPriorityCallback(m,1084,1,function(_,entity,offset)
 assert(offset.X==(inside and 102 or 12));return V(1,4)
end,7)
local outer=Isaac.RunCallbackWithParam(1084,7,{},V(10,20));assert(outer.X==13 and outer.Y==27)

)lua");
    lua_close(s);
}
'''

ALLOCATION_DRIVER = POLICY_DRIVER.replace('int main() {', r"""
struct Allocations {lua_Alloc original;void* context;std::size_t calls{};};
static void* CountAllocation(void* opaque,void* pointer,std::size_t oldSize,std::size_t newSize) {
 auto& meter=*static_cast<Allocations*>(opaque);
 if(newSize&&(!pointer||newSize>oldSize))++meter.calls;
 return meter.original(meter.context,pointer,oldSize,newSize);
}
int main() {
""").replace('lua_close(s);', r"""
    Run(s,"local m={};Isaac.AddPriorityCallback(m,1083,0,function()end,7);_perfEntity={};_perfOffset={X=1,Y=2}");
    const char* loop="for i=1,1000 do assert(Isaac.RunCallbackWithParam(1083,7,_perfEntity,_perfOffset)==_perfOffset)end";
    assert(luaL_loadstring(s,loop)==LUA_OK);lua_pushvalue(s,-1);assert(lua_pcall(s,0,0,0)==LUA_OK);
    lua_gc(s,LUA_GCSTOP,0);
    void* previous{};const auto original=lua_getallocf(s,&previous);Allocations meter{original,previous};
    lua_setallocf(s,CountAllocation,&meter);assert(lua_pcall(s,0,0,0)==LUA_OK);lua_setallocf(s,original,previous);
    std::fprintf(stderr,"render runner allocations: %zu\\n",meter.calls);assert(meter.calls==0);
    lua_close(s);
""")

RUNTIME_DRIVER = r'''

#include "lua_runtime.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/engine_color_mod.hpp"
#include "application/callback/extended_callback_runtime.hpp"
#include "ports/save_file_port.hpp"
#include "runtime_constants.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "interfaces/lua/callback_table_api.hpp"
#include "infrastructure/memory/engine_memory_guard.hpp"
extern "C" {
#include <lauxlib.h>
}
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace isaac::runtime;
using namespace isaac::runtime::repentogon;
struct Files final : ISaveFilePort {
    std::string value="isaac-repentogon 1\nenabled 1\n";
    Status Read(std::string_view,char* out,std::size_t cap,std::size_t* size) noexcept override {
        *size=value.size();assert(cap>=value.size());std::memcpy(out,value.data(),value.size());return Status::Ok();
    }
    Status Write(std::string_view,std::string_view) noexcept override {return Status::Ok();}
    Status Remove(std::string_view) noexcept override {return Status{StatusCode::Unsupported};}
    Status Exists(const char*,bool*) noexcept override {return Status{StatusCode::Unsupported};}
};
struct CleanupAllocator {lua_Alloc original;void* context;unsigned attempts{};};
static void* RejectCleanupAllocation(void* opaque,void* pointer,std::size_t oldSize,std::size_t newSize) {
 auto& meter=*static_cast<CleanupAllocator*>(opaque);
 if(newSize&&(!pointer||newSize>oldSize)){++meter.attempts;return nullptr;}
 return meter.original(meter.context,pointer,oldSize,newSize);
}
static bool ready=true, install=true;
static unsigned readyCalls{},installCalls{};
static bool Ready() noexcept {++readyCalls;return ready;}
static bool Install() noexcept {++installCalls;return install;}
static NativePort port{Ready,Install};
alignas(16) static unsigned char entity[0x2000]{},collider[0x2000]{},grid[0x500]{};
alignas(16) static unsigned char game[0x22000]{},room[0x8000]{},descriptor[0x100]{};
static std::vector<unsigned char> module(0xab1000);
static std::uintptr_t Address(void* p){return reinterpret_cast<std::uintptr_t>(p);}
static void Check(){if(LuaRuntime::TakeCallbackError()){char text[2048]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(text,sizeof(text)));std::fprintf(stderr,"%s\n",text);assert(false);}}
static double Number(const char* key){double value{};assert(LuaRuntime::ReadLuaGlobalNumber(key,&value));return value;}
static int SpriteAlive(lua_State* state){lua_pushboolean(state,TryResolveSpriteArgument(state,1)!=nullptr);return 1;}
static int Reenter(lua_State* state){
    const auto epoch=EngineGuardDispatchEpoch().load();
    assert(LuaRuntime::InManagedCallbackScope()&&EngineGuardDispatchActive().load());
    Dispatch(Event{1021});
    assert(LuaRuntime::InManagedCallbackScope()&&EngineGuardDispatchActive().load()&&EngineGuardDispatchEpoch().load()==epoch);
    lua_pushboolean(state,1);return 1;
}
static int HasMethod(lua_State* state){
    const char* owner=luaL_checkstring(state,1);
    const char* name=luaL_checkstring(state,2);
    if(std::strcmp(owner,"GridEntityRock")==0){
        luaL_getmetatable(state,"IsaacRuntime.GridEntity");
        lua_getfield(state,-1,"__methods");lua_getfield(state,-1,"__rockMethods");
        lua_getfield(state,-1,name);lua_pushboolean(state,lua_isfunction(state,-1));return 1;
    }
    lua_pushfstring(state,"IsaacRuntime.%s",owner);
    lua_rawget(state,LUA_REGISTRYINDEX);
    if(!lua_istable(state,-1)){lua_pushboolean(state,0);return 1;}
    if(std::strcmp(owner,"Game")==0 || std::strcmp(owner,"Level")==0){
        std::memset(lua_newuserdata(state,64),0,64);
        lua_pushvalue(state,-2);lua_setmetatable(state,-2);
    }else if(std::strcmp(owner,"Room")==0){
        lua_getfield(state,-1,"__index");
    }else{
        lua_getfield(state,-1,"__methods");
        if(!lua_istable(state,-1)){lua_pop(state,1);}
    }
    lua_getfield(state,-1,name);lua_pushboolean(state,lua_isfunction(state,-1));return 1;
}
static void Extensions(lua_State* state) noexcept {
    lua_pushcfunction(state,HasMethod);lua_setglobal(state,"_hasMethod");
    lua_pushcfunction(state,SpriteAlive);lua_setglobal(state,"_spriteAlive");
    lua_pushcfunction(state,Reenter);lua_setglobal(state,"_reenter");
}
static const RepentogonCallbackBinding expected[]={
{1493,"MC_GET_BOSS_THEMATIC_ITEM"},
{1128,"MC_PLAYER_HEALTH_TYPE_CHANGE"},
{1092,"MC_PRE_PLAYER_APPLY_INNATE_COLLECTIBLE_NUM"},
{1116,"MC_PRE_REPLACE_SPRITESHEET"},
{1483,"MC_PRE_FORTUNE_DISPLAY"},
{1277,"MC_PRE_APPLY_TEARFLAG_EFFECTS"},
{1278,"MC_POST_APPLY_TEARFLAG_EFFECTS"},
{1291,"MC_PRE_BOMB_DAMAGE"},
{1275,"MC_POST_BOMB_DAMAGE"},
{1292,"MC_PRE_BOMB_TEARFLAG_EFFECTS"},
{1276,"MC_POST_BOMB_TEARFLAG_EFFECTS"},
{1004,"MC_PRE_ADD_COLLECTIBLE"},
{1005,"MC_POST_ADD_COLLECTIBLE"},
    {1006,"MC_POST_ENTITY_TAKE_DMG"},
{1008,"MC_PRE_PLAYER_TAKE_DMG"},
{1009,"MC_PRE_PLAYER_ADD_HEARTS"},
{1010,"MC_POST_PLAYER_ADD_HEARTS"},
{1066,"MC_GET_SHOP_ITEM_PRICE"},
{1067,"MC_PLAYER_GET_HEALTH_TYPE"},
{1063,"MC_GET_FOLLOWER_PRIORITY"},
{1011,"MC_POST_GRID_ROCK_DESTROY"},
{1012,"MC_GRID_HURT_DAMAGE"},{1017,"MC_PRE_GRID_HURT"},{1018,"MC_POST_GRID_HURT"},
    {1054,"MC_POST_ADD_INNATE_COLLECTIBLE"},
    {1055,"MC_POST_ADD_INNATE_TRINKET"},
    {1056,"MC_POST_REMOVE_INNATE_COLLECTIBLE"},
    {1057,"MC_POST_REMOVE_INNATE_TRINKET"},
{1465,"MC_PRE_STATUS_EFFECT_APPLY"},{1466,"MC_POST_STATUS_EFFECT_APPLY"},
{1025,"MC_POST_FIRE_SPLIT_TEAR"},
    {1027,"MC_PRE_HISTORYHUD_RENDER"},{1028,"MC_POST_HISTORYHUD_RENDER"},{1029,"MC_POST_HISTORYHUD_RECOMPUTE"},
{1264,"MC_PRE_PLAYERHUD_TRINKET_RENDER"},
{1354,"MC_POST_PLAYER_REMOVE_CARD"},{1355,"MC_POST_PLAYER_REMOVE_PILL"},
{1360,"MC_POST_PLAYER_DROP_CARD"},{1361,"MC_POST_PLAYER_DROP_PILL"},
{1123,"MC_PRE_SLOT_CREATE_EXPLOSION_DROPS"},
{1124,"MC_POST_SLOT_CREATE_EXPLOSION_DROPS"},
{1241,"MC_POST_SLOT_COLLISION"},
{1050,"MC_PRE_TRIGGER_PLAYER_DEATH"},
{1051,"MC_TRIGGER_PLAYER_DEATH_POST_CHECK_REVIVES"},
{1033,"MC_POST_TEAR_DEATH"},
{1034,"MC_PRE_MUSIC_PLAY"},
{1035,"MC_PRE_MUSIC_LAYER_TOGGLE"},
{1065,"MC_PRE_USE_PILL"},
{1016,"MC_POST_ADD_TO_BAG_OF_CRAFTING"},
{1290,"MC_PRE_GET_RANDOM_ROOM_INDEX"},
{1473,"MC_PRE_FAMILIAR_CAN_CHARM"},
    {1474,"MC_PRE_PLAYER_GIVE_BIRTH_CAMBION"},
    {1475,"MC_PRE_PLAYER_GIVE_BIRTH_IMMACULATE"},
{1064,"MC_PRE_USE_CARD"},
{1213,"MC_PRE_PICKUP_MORPH"},
{1243,"MC_POST_KNIFE_COLLISION"},
{1068,"MC_PRE_ROOM_TRIGGER_CLEAR"},
{1222,"MC_NPC_PICK_TARGET"},
{1077,"MC_POST_PLAYER_NEW_ROOM_TEMP_EFFECTS"},
{1078,"MC_POST_PLAYER_NEW_LEVEL"},
{1481,"MC_PRE_PLAYER_REVIVE"},
{1482,"MC_POST_PLAYER_REVIVE"},
{1484,"MC_PRE_ITEM_TEXT_DISPLAY"},
{1069,"MC_PRE_PLAYER_TRIGGER_ROOM_CLEAR"},
{1072,"MC_PLAYER_GET_ACTIVE_MAX_CHARGE"},
{1073,"MC_PLAYER_GET_ACTIVE_MIN_USABLE_CHARGE"},
{1074,"MC_PLAYER_GET_HEART_LIMIT"},
{1079,"MC_POST_PLAYERHUD_RENDER_ACTIVE_ITEM"},
{1216,"MC_PRE_COMPLETION_MARKS_RENDER"},
{1217,"MC_POST_COMPLETION_MARKS_RENDER"},
    {1328,"MC_CAN_SELECT_CHARACTER"},
    {1329,"MC_PRE_RENDER_CHARACTER_SELECT_PAGE"},
    {1330,"MC_POST_RENDER_CHARACTER_SELECT_PAGE"},
    {1331,"MC_PRE_RENDER_CHARACTER_SELECT_PORTRAIT"},
    {1332,"MC_POST_RENDER_CHARACTER_SELECT_PORTRAIT"},
{1333,"MC_PRE_RENDER_CUSTOM_CHARACTER_MENU"},
{1334,"MC_PRE_PICKUP_GET_LOOT_LIST"},
{1335,"MC_PRE_PICKUP_UPDATE_GHOST_PICKUPS"},
{1271,"MC_POST_ROOM_TRANSITION_UPDATE"},
{1020,"MC_HUD_UPDATE"},
{1021,"MC_POST_HUD_UPDATE"},
{1022,"MC_HUD_RENDER"},
{1023,"MC_MAIN_MENU_RENDER"},
{1024,"MC_POST_HUD_RENDER"},
{1026,"MC_PRE_UPDATE"},
{1030,"MC_PRE_SFX_PLAY"},
{1031,"MC_POST_SFX_PLAY"},
{1060,"MC_PRE_LEVEL_INIT"},
{1061,"MC_PRE_CHANGE_ROOM"},
{1080,"MC_PRE_FAMILIAR_RENDER"},
{1081,"MC_PRE_NPC_RENDER"},
{1082,"MC_PRE_PLAYER_RENDER"},
{1083,"MC_PRE_PICKUP_RENDER"},
{1084,"MC_PRE_TEAR_RENDER"},
{1085,"MC_PRE_PROJECTILE_RENDER"},
{1086,"MC_PRE_KNIFE_RENDER"},
{1087,"MC_PRE_EFFECT_RENDER"},
{1088,"MC_PRE_BOMB_RENDER"},
{1089,"MC_PRE_SLOT_RENDER"},
{1090,"MC_POST_SLOT_RENDER"},
{1091,"MC_POST_PLAYERHUD_RENDER_HEARTS"},
{1095,"MC_POST_TRIGGER_COLLECTIBLE_REMOVED"},
{1096,"MC_POST_TRIGGER_TRINKET_ADDED"},
{1098,"MC_POST_TRIGGER_WEAPON_FIRED"},
    {1099,"MC_POST_LEVEL_LAYOUT_GENERATED"},
    {1101,"MC_POST_GRID_ENTITY_SPAWN"},
{1102,"MC_POST_NIGHTMARE_SCENE_RENDER"},
{1104,"MC_PRE_LEVEL_SELECT"},
{1191,"MC_PRE_NPC_SPLIT"},
{1220,"MC_PRE_PLAYER_USE_BOMB"},
{1221,"MC_POST_PLAYER_USE_BOMB"},
{1190,"MC_PRE_M_MORPH_ACTIVE"},
{1223,"MC_POST_NPC_DARK_RED_CHAMPION_REGEN"},
{1032,"MC_POST_PROJECTILE_DEATH"},
{1287,"MC_PRE_PLAYER_POCKET_ITEMS_SWAP"},
{1110,"MC_PRE_PLANETARIUM_APPLY_STAGE_PENALTY"},
{1111,"MC_PRE_PLANETARIUM_APPLY_PLANETARIUM_PENALTY"},
{1112,"MC_PRE_PLANETARIUM_APPLY_TREASURE_PENALTY"},
{1113,"MC_PRE_PLANETARIUM_APPLY_ITEMS"},
{1114,"MC_PRE_PLANETARIUM_APPLY_TELESCOPE_LENS"},
{1115,"MC_POST_PLANETARIUM_CALCULATE"},
{1118,"MC_PRE_PLAYERHUD_RENDER_HEARTS"},
{1119,"MC_PRE_PLAYERHUD_RENDER_ACTIVE_ITEM"},
{1120,"MC_CONSOLE_AUTOCOMPLETE"},
{1121,"MC_POST_SLOT_INIT"},
{1122,"MC_POST_SLOT_UPDATE"},
{1131,"MC_PRE_DEVIL_APPLY_STAGE_PENALTY"},
{1130,"MC_PRE_DEVIL_APPLY_ITEMS"},
{1132,"MC_PRE_DEVIL_APPLY_SPECIAL_ITEMS"},
{1133,"MC_POST_DEVIL_CALCULATE"},
{1135,"MC_PRE_RENDER"},
    {1137,"MC_PRE_LEVEL_PLACE_ROOM"},
{1160,"MC_PRE_PLAYER_UPDATE"},
{1161,"MC_PRE_TEAR_UPDATE"},
{1162,"MC_PRE_FAMILIAR_UPDATE"},
{1163,"MC_PRE_BOMB_UPDATE"},
{1164,"MC_PRE_PICKUP_UPDATE"},
{1165,"MC_PRE_KNIFE_UPDATE"},
{1166,"MC_PRE_PROJECTILE_UPDATE"},
{1167,"MC_PRE_LASER_UPDATE"},
{1168,"MC_PRE_EFFECT_UPDATE"},
{1169,"MC_PRE_SLOT_UPDATE"},
{1171,"MC_PRE_PLAYER_GRID_COLLISION"},
{1200,"MC_PRE_NEW_ROOM"},
{1201,"MC_PRE_MEGA_SATAN_ENDING"},
{1210,"MC_POST_MODS_LOADED"},
{1218,"MC_PRE_PAUSE_SCREEN_RENDER"},
{1219,"MC_POST_PAUSE_SCREEN_RENDER"},
{1224,"MC_EVALUATE_CUSTOM_CACHE"},
{1225,"MC_EVALUATE_FAMILIAR_MULTIPLIER"},
{1226,"MC_EVALUATE_STAT"},
{1014,"MC_PRE_ADD_TRINKET"},
{1015,"MC_TRY_ADD_TO_BAG_OF_CRAFTING"},
{1231,"MC_POST_PLAYER_COLLISION"},
{1233,"MC_POST_TEAR_COLLISION"},
{1235,"MC_POST_FAMILIAR_COLLISION"},
{1237,"MC_POST_BOMB_COLLISION"},
{1239,"MC_POST_PICKUP_COLLISION"},
{1270,"MC_POST_BOSS_INTRO_SHOW"},
{1280,"MC_PRE_BOSS_SELECT"},
    {1300,"MC_POST_GLOWING_HOURGLASS_SAVE"},
    {1314,"MC_ENTITY_SAVE"},
    {1315,"MC_ENTITY_RESTORE"},
{1301,"MC_POST_GLOWING_HOURGLASS_LOAD"},
{1302,"MC_PRE_GLOWING_HOURGLASS_SAVE"},
{1303,"MC_PRE_GLOWING_HOURGLASS_LOAD"},
{1309,"MC_PRE_GAME_STATE_SAVE"},
{1310,"MC_POST_GAME_STATE_SAVE"},
{1311,"MC_PRE_GAME_STATE_RESTORE"},
{1312,"MC_POST_GAME_STATE_RESTORE"},
{1400,"MC_PRE_GRID_ENTITY_DECORATION_UPDATE"},
{1401,"MC_POST_GRID_ENTITY_DECORATION_UPDATE"},
{1402,"MC_PRE_GRID_ENTITY_DOOR_UPDATE"},
{1403,"MC_POST_GRID_ENTITY_DOOR_UPDATE"},
{1404,"MC_PRE_GRID_ENTITY_FIRE_UPDATE"},
{1405,"MC_POST_GRID_ENTITY_FIRE_UPDATE"},
{1406,"MC_PRE_GRID_ENTITY_GRAVITY_UPDATE"},
{1407,"MC_POST_GRID_ENTITY_GRAVITY_UPDATE"},
{1408,"MC_PRE_GRID_ENTITY_LOCK_UPDATE"},
{1409,"MC_POST_GRID_ENTITY_LOCK_UPDATE"},
{1410,"MC_PRE_GRID_ENTITY_PIT_UPDATE"},
{1411,"MC_POST_GRID_ENTITY_PIT_UPDATE"},
{1412,"MC_PRE_GRID_ENTITY_POOP_UPDATE"},
{1413,"MC_POST_GRID_ENTITY_POOP_UPDATE"},
{1414,"MC_PRE_GRID_ENTITY_PRESSUREPLATE_UPDATE"},
{1415,"MC_POST_GRID_ENTITY_PRESSUREPLATE_UPDATE"},
{1416,"MC_PRE_GRID_ENTITY_ROCK_UPDATE"},
{1417,"MC_POST_GRID_ENTITY_ROCK_UPDATE"},
{1418,"MC_PRE_GRID_ENTITY_SPIKES_UPDATE"},
{1419,"MC_POST_GRID_ENTITY_SPIKES_UPDATE"},
{1420,"MC_PRE_GRID_ENTITY_STAIRCASE_UPDATE"},
{1421,"MC_POST_GRID_ENTITY_STAIRCASE_UPDATE"},
{1422,"MC_PRE_GRID_ENTITY_STATUE_UPDATE"},
{1423,"MC_POST_GRID_ENTITY_STATUE_UPDATE"},
{1424,"MC_PRE_GRID_ENTITY_TELEPORTER_UPDATE"},
{1425,"MC_POST_GRID_ENTITY_TELEPORTER_UPDATE"},
{1426,"MC_PRE_GRID_ENTITY_TRAPDOOR_UPDATE"},
{1427,"MC_POST_GRID_ENTITY_TRAPDOOR_UPDATE"},
{1428,"MC_PRE_GRID_ENTITY_WEB_UPDATE"},
{1429,"MC_POST_GRID_ENTITY_WEB_UPDATE"},
{1430,"MC_PRE_GRID_ENTITY_TNT_UPDATE"},
{1431,"MC_POST_GRID_ENTITY_TNT_UPDATE"},
{1432,"MC_PRE_GRID_ENTITY_SPIKES_RENDER"},
{1433,"MC_POST_GRID_ENTITY_SPIKES_RENDER"},
{1434,"MC_PRE_GRID_ENTITY_WEB_RENDER"},
{1435,"MC_POST_GRID_ENTITY_WEB_RENDER"},
{1436,"MC_PRE_GRID_ENTITY_TNT_RENDER"},
{1437,"MC_POST_GRID_ENTITY_TNT_RENDER"},
{1438,"MC_PRE_GRID_ENTITY_TRAPDOOR_RENDER"},
{1439,"MC_POST_GRID_ENTITY_TRAPDOOR_RENDER"},
{1440,"MC_PRE_GRID_ENTITY_STAIRCASE_RENDER"},
{1441,"MC_POST_GRID_ENTITY_STAIRCASE_RENDER"},
{1444,"MC_PRE_GRID_ENTITY_DECORATION_RENDER"},
{1445,"MC_POST_GRID_ENTITY_DECORATION_RENDER"},
{1446,"MC_PRE_GRID_ENTITY_DOOR_RENDER"},
{1447,"MC_POST_GRID_ENTITY_DOOR_RENDER"},
{1448,"MC_PRE_GRID_ENTITY_FIRE_RENDER"},
{1449,"MC_POST_GRID_ENTITY_FIRE_RENDER"},
{1450,"MC_PRE_GRID_ENTITY_LOCK_RENDER"},
{1451,"MC_POST_GRID_ENTITY_LOCK_RENDER"},
{1452,"MC_PRE_GRID_ENTITY_TELEPORTER_RENDER"},
{1453,"MC_POST_GRID_ENTITY_TELEPORTER_RENDER"},
{1454,"MC_PRE_GRID_ENTITY_PIT_RENDER"},
{1455,"MC_POST_GRID_ENTITY_PIT_RENDER"},
{1456,"MC_PRE_GRID_ENTITY_POOP_RENDER"},
{1457,"MC_POST_GRID_ENTITY_POOP_RENDER"},
{1458,"MC_PRE_GRID_ENTITY_ROCK_RENDER"},
{1459,"MC_POST_GRID_ENTITY_ROCK_RENDER"},
{1460,"MC_PRE_GRID_ENTITY_PRESSUREPLATE_RENDER"},
{1461,"MC_POST_GRID_ENTITY_PRESSUREPLATE_RENDER"},
{1462,"MC_PRE_GRID_ENTITY_WALL_RENDER"},
{1463,"MC_POST_GRID_ENTITY_WALL_RENDER"},
{1464,"MC_MENU_INPUT_ACTION"},
{1470,"MC_POST_SAVESLOT_LOAD"},
{1103,"MC_POST_NIGHTMARE_SCENE_SHOW"},
{1255,"MC_POST_FIRE_BRIMSTONE"},
{1251,"MC_POST_PLAYER_GET_MULTI_SHOT_PARAMS"},
{1258,"MC_POST_FIRE_SWORD"},
{1259,"MC_POST_FIRE_TECH_LASER"},
{1260,"MC_POST_FIRE_TECH_X_LASER"},
{1265,"MC_PRE_PICKUP_VOIDED"},
    {1266,"MC_PRE_PICKUP_VOIDED_ABYSS"},
    {1267,"MC_PRE_PICKUP_COMPOSTED"},
{1038,"MC_PRE_RENDER_PLAYER_HEAD"},
{1039,"MC_PRE_RENDER_PLAYER_BODY"},
{1045,"MC_POST_RENDER_PLAYER_HEAD"},
{1046,"MC_POST_RENDER_PLAYER_BODY"},
{1070,"MC_PRE_RESTOCK_SHOP"},
{1071,"MC_POST_RESTOCK_SHOP"},
{1125,"MC_PRE_SLOT_SET_PRIZE_COLLECTIBLE"},
{1126,"MC_POST_SLOT_SET_PRIZE_COLLECTIBLE"},
{1138,"MC_POST_PLAYER_TRIGGER_ROOM_CLEAR"},
{1143,"MC_POST_ROOM_TRIGGER_CLEAR"},
{1215,"MC_POST_PICKUP_MORPH"},
{1245,"MC_POST_PROJECTILE_COLLISION"},
{1247,"MC_POST_NPC_COLLISION"},
{1253,"MC_POST_FIRE_BOMB"},
{1254,"MC_POST_FIRE_BONE_CLUB"},
{1272,"MC_POST_ROOM_TRANSITION_RENDER"},
{1477,"MC_PRE_MINIMAP_UPDATE"},
{1478,"MC_POST_MINIMAP_UPDATE"},
{1479,"MC_PRE_MINIMAP_RENDER"},
{1480,"MC_POST_MINIMAP_RENDER"},
{1036,"MC_PRE_BRIMSTONE_SNEEZE"},
{1037,"MC_POST_BRIMSTONE_SNEEZE"},
{1043,"MC_PRE_ROOM_EXIT"},
{1044,"MC_POST_ROOM_RENDER_ENTITIES"},
{1105,"MC_POST_WEAPON_FIRE"},
    {1075,"MC_POST_ITEM_OVERLAY_UPDATE"},
    {1139,"MC_POST_ITEM_OVERLAY_RENDER"},
    {1140,"MC_POST_DISCHARGE_ACTIVE_ITEM"},
    {1129,"MC_POST_FORCE_ADD_PILL_EFFECT"},
    {1476,"MC_POST_ACHIEVEMENT_UNLOCK"},
    {1094,"MC_PRE_MUSIC_PLAY_JINGLE"},
    {1150,"MC_PRE_GET_LIGHTING_ALPHA"},
    {1151,"MC_PRE_RENDER_GRID_LIGHTING"},
    {1152,"MC_PRE_RENDER_ENTITY_LIGHTING"},
    {1304,"MC_POST_ROOM_SAVE_STATE"},
    {1305,"MC_PRE_ROOM_RESTORE_STATE"},
    {1306,"MC_POST_SWAP_ROOMS"},
{1307,"MC_POST_BACKWARDS_ROOM_SAVE"},
{1308,"MC_POST_BACKWARDS_ROOM_RESTORE"},
    {1490,"MC_EVALUATE_TEAR_HIT_PARAMS"},
    {1289,"MC_EVALUATE_MULTI_SHOT_PARAMS"},
    {1047,"MC_COMPLETION_MARK_GET"},
    {1048,"MC_POST_COMPLETION_MARK_GET"},
    {1049,"MC_PRE_COMPLETION_EVENT"},
    {1052,"MC_POST_COMPLETION_EVENT"},
    {1249,"MC_POST_LASER_COLLISION"},
    {1471,"MC_PRE_CHALLENGE_DONE"},
    {1286,"MC_POST_TRIGGER_BED_SLEEP_EFFECT"},
    {1472,"MC_POST_CHALLENGE_DONE"},
    {1076,"MC_PRE_ITEM_OVERLAY_SHOW"},
    {1134,"MC_POST_ITEM_OVERLAY_SHOW"},
    {1263,"MC_IS_PERSISTENT_ROOM_ENTITY"},
    {1485,"MC_GET_STATUS_EFFECT_TARGET"},
{1252,"MC_POST_FAMILIAR_FIRE_PROJECTILE"},
{1261,"MC_POST_FAMILIAR_FIRE_BRIMSTONE"},
{1262,"MC_POST_FAMILIAR_FIRE_TECH_LASER"},
    {1003,"MC_POST_USE_ITEM"},
    {1097,"MC_POST_TRIGGER_TRINKET_REMOVED"},
    {1106,"MC_PRE_BACKDROP_RENDER_WALLS"},
    {1107,"MC_PRE_BACKDROP_RENDER_FLOOR"},
    {1108,"MC_PRE_BACKDROP_RENDER_WATER"},
    {1109,"MC_POST_BACKDROP_PRE_RENDER_WALLS"},
    {1488,"MC_POST_START_AMBUSH_WAVE"},
    {1489,"MC_POST_START_GREED_WAVE"},
{1127,"MC_PLAYER_INIT_PRE_LEVEL_INIT_STATS"},
{1042,"MC_PLAYER_INIT_POST_LEVEL_INIT_STATS"},
{1013,"MC_POST_GRID_HURT_DAMAGE"},
{1040,"MC_PRE_ENTITY_THROW"},
{1041,"MC_POST_ENTITY_THROW"},
{1053,"MC_POST_TRIGGER_COLLECTIBLE_ADDED"},
{1062,"MC_POST_PICKUP_SHOP_PURCHASE"},
{1117,"MC_POST_REPLACE_SPRITESHEET"},
{1141,"MC_PRE_BACKDROP_CHANGE"},
{1142,"MC_POST_BACKDROP_CHANGE"},
{1144,"MC_POST_PLAYER_DROP_TRINKET"},
{1172,"MC_PLAYER_GRID_COLLISION"},
    {1173,"MC_PRE_TEAR_GRID_COLLISION"},
    {1174,"MC_TEAR_GRID_COLLISION"},
    {1175,"MC_PRE_FAMILIAR_GRID_COLLISION"},
    {1176,"MC_FAMILIAR_GRID_COLLISION"},
    {1177,"MC_PRE_BOMB_GRID_COLLISION"},
    {1178,"MC_BOMB_GRID_COLLISION"},
    {1179,"MC_PRE_PICKUP_GRID_COLLISION"},
    {1180,"MC_PICKUP_GRID_COLLISION"},
    {1181,"MC_PRE_PROJECTILE_GRID_COLLISION"},
    {1182,"MC_PROJECTILE_GRID_COLLISION"},
    {1183,"MC_PRE_NPC_GRID_COLLISION"},
    {1184,"MC_NPC_GRID_COLLISION"},
{1212,"MC_PRE_NPC_MORPH"},
{1214,"MC_POST_NPC_MORPH"},
{1240,"MC_PRE_SLOT_COLLISION"},
{1256,"MC_POST_FIRE_BRIMSTONE_BALL"},
{1257,"MC_POST_FIRE_KNIFE"},
{1268,"MC_POST_PLAYER_TRIGGER_EFFECT_REMOVED"},
{1269,"MC_POST_ROOM_TRIGGER_EFFECT_REMOVED"},
{1273,"MC_POST_PLAYER_ADD_EFFECT"},
{1274,"MC_POST_ROOM_ADD_EFFECT"},
{1281,"MC_PRE_PLAYER_ADD_COSTUME"},
{1282,"MC_PRE_PLAYER_REMOVE_COSTUME"},
{1283,"MC_POST_PLAYER_ADD_COSTUME"},
{1284,"MC_POST_PLAYER_REMOVE_COSTUME"},
{1293,"MC_PRE_PLAYERHUD_RENDER_INVENTORY"},
{1294,"MC_POST_PLAYERHUD_RENDER_INVENTORY"},
{1295,"MC_PRE_PLAYERHUD_RENDER_POOP_SPELL_QUEUE"},
{1296,"MC_POST_PLAYERHUD_RENDER_POOP_SPELL_QUEUE"},
{1297,"MC_PRE_PLAYERHUD_RENDER_CRAFTING_TABLE"},
{1298,"MC_POST_PLAYERHUD_RENDER_CRAFTING_TABLE"},
{1336,"MC_POST_PICKUP_GET_LOOT_LIST"},
{1337,"MC_PRE_NPC_GET_LOOT_LIST"},
    {1338,"MC_PRE_NPC_UPDATE_GHOST_PICKUPS"},
{1339,"MC_POST_NPC_GET_LOOT_LIST"},
{1350,"MC_PRE_PLAYER_ADD_CARD"},
{1351,"MC_POST_PLAYER_ADD_CARD"},
{1352,"MC_PRE_PLAYER_ADD_PILL"},
{1353,"MC_POST_PLAYER_ADD_PILL"},
    {1227,"MC_PRE_ROOM_COLLISION_PASS"},
    {1058,"MC_PRE_SELECT_AMBUSH_WAVE"},
    {1059,"MC_PRE_SELECT_GREED_WAVE"},
    {1248,"MC_PRE_LASER_COLLISION"},
    {1100,"MC_PRE_GRID_ENTITY_SPAWN"},
    {1192,"MC_PRE_ROOM_GRID_ENTITY_SPAWN"},
    {1250,"MC_PICKUP_GET_COIN_VALUE"},
    {1285,"MC_PRE_TRIGGER_BED_SLEEP_EFFECT"},
    {1288,"MC_PRE_BED_SLEEP"},
{1356,"MC_PRE_PLAYER_COLLECT_CARD"},
    {1357,"MC_POST_PLAYER_COLLECT_CARD"},
    {1358,"MC_PRE_PLAYER_COLLECT_PILL"},
    {1359,"MC_POST_PLAYER_COLLECT_PILL"},
{1486,"MC_PRE_ENTITY_SET_COLOR"},
{1487,"MC_POST_ENTITY_SET_COLOR"},
{1491,"MC_PRE_OPEN_CHEST"},
{1492,"MC_POST_OPEN_CHEST"},
{1494,"MC_PRE_SHUFFLE_COSTUMES"},
{1495,"MC_POST_SHUFFLE_COSTUMES"},

};
int main(int argc,char** argv){
    assert(argc==2);const std::string mode=argv[1];
    if(mode=="sprite_cleanup") {
        auto* state=luaL_newstate();const auto ref=BeginCallbackSpriteScope(state);
        void* originalContext{};const auto original=lua_getallocf(state,&originalContext);
        CleanupAllocator meter{original,originalContext};lua_setallocf(state,RejectCleanupAllocation,&meter);
        EndCallbackSpriteScope(state,ref);lua_setallocf(state,original,originalContext);
        assert(meter.attempts==0);lua_close(state);return 0;
    }
    Files files;if(mode=="off")files.value="isaac-repentogon 1\nenabled 0\n";
    SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();LuaRuntime::SetRuntimeExtensionInstaller(Extensions);
    LuaRuntime::SetEngineModuleBase(Address(module.data()));
    SetNativePort(mode=="none"?nullptr:&port);
    ready=mode!="ready_fail";install=mode!="install_fail";
    const char* detection=(mode=="off"||mode=="none")?"assert(REPENTOGON==nil)":"assert(REPENTOGON and REPENTOGON.FullCompatibility==false)";
    std::string script=std::string(detection)+";local m=RegisterMod('callback102',1);calls=0;order=''\n";
    std::vector<unsigned char> manager(kManagerItemConfigOffset + 0x100);
    alignas(8) unsigned char firstItem[0x200]{}, otherItem[0x200]{};
    std::uintptr_t items[]{0, Address(firstItem), Address(otherItem)};
    std::uintptr_t managerPointer = Address(manager.data());
    if (mode == "item_filter") {
        const auto writePointer = [](void* dest, std::uintptr_t value) {
            std::memcpy(dest, &value, sizeof(value));
        };
        writePointer(module.data() + kGameManagerGlobalSlotOffset, Address(&managerPointer));
        auto* config = manager.data() + kManagerItemConfigOffset;
        writePointer(config + kItemConfigCollectibleBeginOffset, Address(items));
        writePointer(config + kItemConfigCollectibleEndOffset, Address(items + 3));
        const std::uint32_t itemType = kItemTypePassive, firstId = 1, otherId = 2;
        std::memcpy(firstItem + kItemConfigItemTypeOffset, &itemType, 4);
        std::memcpy(otherItem + kItemConfigItemTypeOffset, &itemType, 4);
        std::memcpy(firstItem + kItemConfigItemIdOffset, &firstId, 4);
        std::memcpy(otherItem + kItemConfigItemIdOffset, &otherId, 4);
        script += R"lua(
local config=Isaac.GetItemConfig()
local first, other=config:GetCollectible(1), config:GetCollectible(2)
local id=ModCallbacks.MC_POST_ROOM_ADD_EFFECT
assert(type(first)=='userdata' and type(other)=='userdata')
m:AddCallback(id,function(_,item)
    assert(GetPtrHash(item)==GetPtrHash(first))
    calls=calls+1
end,first)
m:AddCallback(id,function() error('wrong item') end,other)
m:AddCallback(id,function() error('item id must not match pointer filter') end,1)
m:AddCallback(id,function() calls=calls+10 end)
Isaac.RunCallbackWithParam(id,first,first)
assert(calls==11)
)lua";
    } else if(mode=="off"||mode=="none"){
        script+="assert(ModCallbacks.MC_PRE_GRID_ENTITY_DECORATION_UPDATE==nil);assert(EntityConfig==nil and MenuManager==nil and RoomTransition==nil and BlendMode==nil and StbType==nil and MainMenuType==nil and Dimension==nil and Point==nil and DestinationQuad==nil)";
        script+=";assert(ModCallbacks.MC_EVALUATE_CUSTOM_CACHE==nil)";
    }else if(mode=="custom_cache"){
        script+=R"lua(
local id=ModCallbacks.MC_EVALUATE_CUSTOM_CACHE
assert(id==1224)
m:AddPriorityCallback(id,-20,function(_,p,tag,value)
 assert(p and tag=='maxcoins' and value==99)
 calls=calls+1
 return 999999999
end,'maxcoins')
m:AddPriorityCallback(id,-15,function()error('wrong string filter')end,'MAXCOINS')
m:AddPriorityCallback(id,-10,function(_,_,_,value)
 assert(value==999999999)
 error('custom cache listener error')
end,'maxcoins')
m:AddPriorityCallback(id,-8,function()return "bad response" end,'maxcoins')
m:AddPriorityCallback(id,-5,function(_,p,tag,value)
 assert(p and tag=='maxcoins' and value=='bad response')
 calls=calls+1
 return 999999999
end,'maxcoins')
m:AddCallback(id,function(_,p,tag,value)
 assert(p and tag=='maxcoins' and value==999999999)
 calls=calls+1
 return value+0.25
end)
)lua";
    }else if(mode=="backdrop_batch"){
        script+=R"lua(
for _,id in ipairs({1106,1107}) do
 m:AddCallback(id,function(_,c) assert(c.R==1 and c.GO==0.5); c.R=0.25; kept=c; calls=calls+1 end)
 m:AddCallback(id,function(_,c) assert(c==kept and c.R==0.25); c.GO=0.75; calls=calls+1 end)
end
for _,id in ipairs({1108,1109,1489}) do
 m:AddCallback(id,function(_,...) assert(select('#',...)==0); calls=calls+1 end)
end
m:AddCallback(1488,function(_,boss) assert(type(boss)=='boolean'); waves=(waves or 0)+(boss and 10 or 1); calls=calls+1 end)
m:AddCallback(1097,function(_,p,id,innate) assert(type(p)=='userdata' and id==42 and innate==false); calls=calls+1 end,42)
m:AddCallback(1097,function() error('wrong trinket filter') end,43)
)lua";
    }else if(mode=="post_use_item"){
        script+=R"lua(
assert(ModCallbacks.MC_POST_USE_ITEM==1003)
m:AddCallback(1003,function() error('wrong collectible filter') end,2)
m:AddCallback(1003,function(_,id,rng,player,flags,slot,var,discharge,removed)
 assert(id==1 and type(rng)=='userdata' and rng:GetSeed()==123 and type(player)=='userdata')
 assert(flags==0x80000004 and slot==1 and var==77)
 assert(discharge==(calls==0) and removed==(calls==1))
 calls=calls+1
end,1)
)lua";
    }else if(mode=="lighting_batch"){
        script+=R"lua(
assert(ModCallbacks.MC_POST_ITEM_OVERLAY_UPDATE==1075)
assert(ModCallbacks.MC_POST_ITEM_OVERLAY_RENDER==1139)
assert(ModCallbacks.MC_PRE_GET_LIGHTING_ALPHA==1150)
assert(ModCallbacks.MC_PRE_RENDER_GRID_LIGHTING==1151)
assert(ModCallbacks.MC_PRE_RENDER_ENTITY_LIGHTING==1152)
assert(ModCallbacks.MC_POST_ROOM_SAVE_STATE==1304)
assert(ModCallbacks.MC_PRE_ROOM_RESTORE_STATE==1305)
assert(ModCallbacks.MC_POST_SWAP_ROOMS==1306)
assert(ModCallbacks.MC_POST_USE_ITEM==1003)
for _,id in ipairs({1075,1139}) do
 m:AddCallback(id,function(_,...) error('wrong overlay filter') end,99)
 m:AddCallback(id,function(_,overlay,...)
  assert(overlay==45)
  if id==1075 then assert(select('#',...)==1 and (...)==true)
  else assert(select('#',...)==0) end
  calls=calls+1
 end,45)
end
m:AddCallback(1150,function(_,alpha) assert(alpha==0.25);calls=calls+1;return 2 end)
m:AddCallback(1151,function(_,grid,offset)
 assert(type(grid)=='userdata' and offset.X==10 and offset.Y==20)
 calls=calls+1;return Vector(3,4)
end,4)
m:AddCallback(1152,function(_,ent,offset)
 assert(type(ent)=='userdata' and offset.X==10 and offset.Y==20)
 calls=calls+1;return false
end,20)
m:AddCallback(1305,function(_,room,desc)
 assert(type(room)=='userdata' and type(desc)=='userdata' and desc.GridIndex==77)
 calls=calls+1
end)
m:AddCallback(1308,function(_,stage,desc,key)
 assert(stage==3 and desc.GridIndex==77 and key=='treasure_1');calls=calls+1
end)
m:AddCallback(1307,function(_,stage,desc,key)
 assert(stage==2 and desc.GridIndex==77 and key=='boss_0');calls=calls+1
end)
m:AddCallback(1306,function(_,left,right)
 assert(left.GridIndex==77 and right.GridIndex==91)
 calls=calls+1
end)
m:AddCallback(1304,function(_,room,desc)
 assert(type(room)=='userdata' and type(desc)=='userdata' and desc.GridIndex==77)
 calls=calls+1
end)
)lua";
    }else if(mode=="next_batch"){
        script+=R"lua(
for owner, methods in pairs({
 Game={'AchievementUnlocksDisallowed','IsHardMode'},
 Level={'HasAbandonedMineshaft','HasMirrorDimension','HasPhotoDoor'},
 Room={'CanPickupGridEntity','CanSpawnObstacleAtPosition','GetBossVictoryJingle','IsPersistentRoomEntity','SetPauseTimer','TryGetShopDiscount'},
 Entity={'CanDevolve','AddBaited','AddBleeding','AddBrimstoneMark','AddIce','AddMagnetized','AddWeakness','GetHitListIndex','AddKnockback','ComputeStatusEffectDuration','TeleportToRandomPosition'},
 EntityFamiliar={'CanCharm','CanBlockProjectiles','RemoveFromPlayer','UpdateDirtColor','TriggerRoomClear'},
 Sprite={'StopOverlay'},GridEntity={'IsBreakableRock','GetRenderPosition','HurtSurroundings','HurtDamage'},
 EntityTear={'MakeMultidimensionalCopy'},
 EntityPickup={'SetForceBlind','TryRemoveCollectible','GetAlternatePedestal','SetAlternatePedestal','MakeShopItem','ReloadGraphics','SetNewOptionsPickupIndex','TriggerTheresOptionsPickup','TryFlip','TryInitOptionCycle'},
 EntityLaser={'ResetSpriteScale','RotateToAngle'},
 EntityPlayer={'IsFootstepFrame','GetWeaponModifiers'},
 EntityBomb={'UpdateDirtColor'},
 EntityNPC={'SpawnBloodSplash','TryForceTarget','UpdateDirtColor','TryThrow','TrySplit','UpdatePickupGhosts'},
 GridEntityDoor={'PlayAnimation'},
 GridEntityRock={'RenderTop','TrySpawnLadder','TrySpawnWorms','UpdateCollision','UpdateNeighbors','RegisterRockDestroyed'},
}) do
 for _,name in ipairs(methods) do assert(_hasMethod(owner,name),owner..'.'..name) end
end
assert(ModCallbacks.MC_PRE_BRIMSTONE_SNEEZE==1036)
assert(ModCallbacks.MC_POST_BRIMSTONE_SNEEZE==1037)
assert(ModCallbacks.MC_PRE_ROOM_EXIT==1043)
assert(ModCallbacks.MC_POST_ROOM_RENDER_ENTITIES==1044)
assert(ModCallbacks.MC_POST_WEAPON_FIRE==1105)
for _,id in ipairs({1036,1037}) do
 m:AddCallback(id,function(_,ent,dir,scale)
  assert(type(ent)=='userdata' and dir.X==10 and dir.Y==20 and scale==1.25)
  calls=calls+1
 end)
end
m:AddCallback(1043,function(_,p,newLevel)
 assert(type(p)=='userdata' and newLevel==true);calls=calls+1
end)
m:AddCallback(1044,function(_,...) assert(select('#',...)==0);calls=calls+1 end)
m:AddCallback(1105,function(_,weapon,dir,shooting,interpolated)
 assert(weapon:GetCharge()==4.5 and dir.X==10 and dir.Y==20)
 assert(shooting==true and interpolated==false);calls=calls+1
end,2)
m:AddCallback(1105,function()error('wrong weapon type filter')end,7)
assert(ModCallbacks.MC_PLAYER_INIT_PRE_LEVEL_INIT_STATS==1127)
assert(ModCallbacks.MC_PLAYER_INIT_POST_LEVEL_INIT_STATS==1042)
for _,id in ipairs({1127,1042}) do
 m:AddCallback(id,function(_,p)assert(type(p)=='userdata');calls=calls+1 end,7)
 m:AddCallback(id,function()error('wrong player filter')end,8)
end
)lua";
    }else if(mode=="catalog"){
        script+="assert(EvaluateStatStage.TEARS_UP==0 and EvaluateStatStage.FLAT_TEARS==1 and EvaluateStatStage.DAMAGE_UP==2 and EvaluateStatStage.FLAT_DAMAGE==3 and EvaluateStatStage.PRE_FLAT_DAMAGE==4)\n";
        script+="assert(type(Isaac.SetCompletionMark)=='function' and type(Isaac.FillCompletionMarks)=='function' and type(Isaac.ClearCompletionMarks)=='function')\n";
        script+="assert(type(EntityConfig.GetEntity)=='function' and type(MenuManager.GetActiveMenu)=='function' and type(RoomTransition.GetVersusScreenSprite)=='function');assert(type(Isaac.GetGiantBookIdByName)=='function' and type(Isaac.GetEntitySubTypeByName)=='function')\n";
        script+=R"lua(
local names={'SPECIAL_ROOMS','BASEMENT','CELLAR','BURNING_BASEMENT','CAVES','CATACOMBS','FLOODED_CAVES','DEPTHS','NECROPOLIS','DANK_DEPTHS','WOMB','UTERO','SCARRED_WOMB','BLUE_WOMB','SHEOL','CATHEDRAL','DARK_ROOM','CHEST'}
local menus={'TITLE','SAVES','GAME','DAILYRUN','CHARACTER','SPECIALSEEDS','CHALLENGE','COLLECTION','STATS','OPTIONS','CONTROLS','KEYCONFIG','ENDINGS','BESTIARY','MODCHALLENGES','MODS','SEED'}
for i,name in ipairs(menus) do assert(MainMenuType[name]==i, name) end
for i,name in ipairs(names) do assert(StbType[name]==i-1, name) end
assert(StbType.THE_VOID==26 and StbType.VOID==26)
for i,name in ipairs({'DOWNPOUR','DROSS','MINES','ASHPIT','MAUSOLEUM','GEHENNA','CORPSE','MORTIS','HOME','ASCENT'}) do assert(StbType[name]==i+26, name) end
local achievements={BLUE_MAP=134,STORE_UPGRADE_LV1=151,THERES_OPTIONS=135,STORE_UPGRADE_LV2=152,BLACK_CANDLE=136,STORE_UPGRADE_LV3=153,RED_CANDLE=137,STORE_UPGRADE_LV4=154,BLUE_CANDLE=59,STOP_WATCH=138,LUCKY_PENNIES=242,SPECIAL_HANGING_SHOPKEEPERS=243,WOODEN_NICKEL=244,CAIN_HOLDS_PAPERCLIP=245,EVERYTHING_IS_TERRIBLE_2=246,SPECIAL_SHOPKEEPERS=247,EVE_HOLDS_RAZOR_BLADE=248,GREEDIER=341,STORE_KEY=249,LOST_HOLDS_HOLY_MANTLE=250,GENEROSITY=275,KEEPER=251}
for name,value in pairs(achievements) do assert(Achievement[name]==value, name) end
assert(EventCounter.POOP_DESTROYED==5)
assert(EventCounter.DONATE_MACHINE_COUNTER==20)
for _,name in ipairs({'SetFlyingOverride','GetFlyingOverride','ClearFlyingOverride','GetShieldStrength'}) do
 assert(_hasMethod('EntityNPC',name),name)
end
assert(EventCounter.DONATION_MACHINE_COUNTER==20 and EventCounter.GREED_DONATION_MACHINE_COUNTER==115)
assert(Dimension.CURRENT==-1 and Dimension.NORMAL==0)
assert(Dimension.KNIFE_PUZZLE==1 and Dimension.MIRROR==1 and Dimension.MINESHAFT==1 and Dimension.DEATH_CERTIFICATE==2)
assert(AnimRenderFlags.GLITCH==2 and AnimRenderFlags.COLOROFFSET_CHAMPION==16)
assert(AnimRenderFlags.STATIC==32 and AnimRenderFlags.IGNORE_GAME_TIME==64)
assert(AnimRenderFlags.GOLDEN==128 and AnimRenderFlags.ENABLE_LAYER_LIGHTING==1024)
assert(AnimRenderFlags.ENABLE_NULL_LAYER_LIGHTING==2048)
)lua";
        for(const auto& c:expected)script+="assert(ModCallbacks."+std::string(c.name)+"=="+std::to_string(c.id)+");m:AddCallback("+std::to_string(c.id)+",function()calls=calls+1 end)\n";
    }else if(mode=="reverie"){
        script+=R"lua(
m:AddCallback(1069,function(_,p)assert(p);return false end,7)
m:AddCallback(1069,function()error('wrong room-clear filter')end,8)
m:AddCallback(1073,function(_,slot,p,normal)assert(slot==1 and p and normal==6);return -5 end,123)
m:AddCallback(1073,function()error('wrong active-item filter')end,124)
m:AddCallback(1079,function(_,p,slot,pos,alpha,size,charge)
 assert(p and slot==1 and pos.X==10 and pos.Y==20 and alpha==0.5 and size==0.25 and charge.X==9 and charge.Y==8)
 calls=calls+1
end,123)
)lua";
    }else if(mode=="render"){
        script+=R"lua(
m:AddPriorityCallback(1080,-1,function(_,e,v)assert(e and v.X==10 and v.Y==20);order=order..'A';return Vector(2,3)end,7)
m:AddPriorityCallback(1080,1,function(_,e,v)assert(v.X==12 and v.Y==23);order=order..'B';return Vector(-1,4)end,7)
m:AddCallback(1080,function()error('wrong variant')end,99)
)lua";
    }else if(mode=="booleans"){
        script+=R"lua(
m:AddCallback(1400,function()return false end,4)
m:AddCallback(1402,function()return true end,4)
m:AddCallback(1404,function()return nil end,4)
m:AddCallback(1160,function()return false end,7)
m:AddCallback(1161,function()return true end,7)
m:AddCallback(1162,function()return nil end,7)
m:AddCallback(1080,function()return false end,7)
m:AddCallback(1081,function()return true end,20)
m:AddCallback(1218,function()return false end)
m:AddCallback(1121,function()return true end,7)
)lua";
    }else if(mode=="filter"){
        script+=R"lua(
for _,id in ipairs({1081,1082,1086,1160,1165,1231,1233,1235,1237,1239,1444,1445})do
 local wanted=7;if id==1081 then wanted=20 elseif id==1165 then wanted=9 elseif id>=1400 then wanted=4 end
 m:AddCallback(id,function(_,a,b,low)
  assert(a);if id>=1231 and id<=1239 then assert(b and low==true) end
  if id==1444 then assert(b.X==10);return Vector(4,5) end
  if id==1445 then assert(b==nil) end
  calls=calls+1
 end,wanted)
 m:AddCallback(id,function()error('wrong filter '..id)end,999)
end
)lua";
    }else if(mode=="post_fire"){
        script+=R"lua(
m:AddCallback(1103,function(_,value)assert(type(value)=='boolean' and value);calls=calls+1 end)
for _,id in ipairs({1255,1258,1259,1260})do
 m:AddCallback(id,function(_,...)assert(select('#',...)==1);local entity=...;assert(type(entity)=='userdata');calls=calls+1;return false end)
end
m:AddCallback(1259,function()error('post-fire has no variant filter')end,7)
)lua";
    }else if(mode=="trinket_added"){
        script+=R"lua(
assert(ModCallbacks.MC_POST_TRIGGER_TRINKET_ADDED==1096)
m:AddCallback(1096,function(_,player,id,first,innate)
 assert(player:ToPlayer()==player and id==32771 and first==true and innate==false)
 calls=calls+1
end,32771)
m:AddCallback(1096,function()error('wrong trinket filter')end,32772)
)lua";
    }else if(mode=="sound"){
        script+=R"lua(
m:AddCallback(1030,function(_,id,volume,delay,loop,pitch,pan)
 assert(id==5 and volume==0.5 and delay==2 and loop==false and pitch==1 and pan==0)
 calls=calls+1;return {8,0.25,3,true,1.5,-0.5}
end,5)
m:AddCallback(1030,function()error('must stop at returned table')end,5)
m:AddCallback(1031,function(_,id,volume,delay,loop,pitch,pan)
 assert(id==8 and volume==0.25 and delay==3 and loop==true and pitch==1.5 and pan==-0.5);calls=calls+1;return false
end,8)
)lua";
    }else if(mode=="sound_error"){
        script+=R"lua(
m:AddCallback(1030,function()return {9,0.25,4,'bad loop',1.5,0}end,5)
)lua";
    }else if(mode=="level_boss"){
        script+=R"lua(
m:AddCallback(ModCallbacks.MC_PRE_RENDER,function(...)
    assert(select('#',...) == 1)
    calls=calls+1
    return false
end)
m:AddCallback(1060,function(...)
    assert(select('#',...) == 1)
    calls=calls+1
    return true
end)
m:AddCallback(1270,function(...)
    assert(select('#',...) == 3)
    local _, boss1, boss2 = ...
    assert(boss1 == 55 and boss2 == -1)
    calls=calls+1
    return false
end)
)lua";
    }else if(mode=="remaining_phases"){
        script+=R"lua(
m:AddCallback(1133,function(_,chance)
 assert(chance==0.375 or chance==0.5);calls=calls+1
 if chance==0.375 then return 0.75 end
end)
m:AddCallback(1201,function(...)assert(select('#',...)==1);calls=calls+1;return true end)
m:AddCallback(1099,function(_,g)assert(#g:GetAllRooms()==0);calls=calls+1 end)
m:AddCallback(1137,function(_,slot,cfg,seed)
 assert(slot:Shape()==0 and type(cfg)=='userdata' and seed==-1)
 calls=calls+1;return cfg
end)
m:AddCallback(1280,function(_,boss,pool,stage,stageType)
 assert(boss==12 and pool:GetWeight()==0 and stage==7 and stageType==1)
 calls=calls+1;return 38
end,12)
m:AddCallback(1280,function()error('wrong boss filter')end,3)
m:AddCallback(1095,function(_,player,item,removeForm,wispOrInnate)
 assert(player and item==42 and removeForm==false and wispOrInnate==true)
 calls=calls+1
end,42)
m:AddCallback(1095,function()error('wrong removed collectible filter')end,99)
)lua";
    }else if(mode=="bulk_callbacks"){
        script+=R"lua(
m:AddCallback(1061,function(_,target,dimension)
 assert(target==5 and dimension==0)
 calls=calls+1
 return {'42',1.0}
end)
m:AddCallback(1200,function(_,roomValue,descriptorValue)
 assert(type(roomValue)=='userdata' and type(descriptorValue)=='userdata')
 assert(descriptorValue:GetDimension()==1)
 assert(descriptorValue:GetTaintedKeeperCoinSpawns()==10)
 calls=calls+1
end)
m:AddCallback(1102,function(...)
 assert(select('#',...) == 1)
 calls=calls+1
end)
)lua";
    }else if(mode=="change_room_invalid"){
        script+=R"lua(
m:AddCallback(1061,function(_,target,dimension)
 assert(target==5 and dimension==0)
 calls=calls+1
 return {42}
end)
)lua";
    }else if(mode=="change_room_non_integer"){
        script+=R"lua(
m:AddCallback(1061,function(_,target,dimension)
 assert(target==5 and dimension==0)
 calls=calls+1
 return {42.5,1}
end)
)lua";
    }else if(mode=="nested"){
        script+=R"lua(
local once=true;local removed
removed=function()error('removed callback ran')end
m:AddPriorityCallback(1020,-1,function()
 order=order..'A';m:RemoveCallback(1020,removed)
 assert(_reenter());assert(Isaac.GetBuiltInCallbackState(1020));order=order..'C'
end)
m:AddCallback(1020,removed)
m:AddCallback(1021,function()order=order..'B';return nil end)
)lua";
    }else if(mode=="error"){
        script+=R"lua(
m:AddCallback(1020,function()Isaac.RunCallback(1021)end)
local n=RegisterMod('nested-error-owner',1)
n:AddCallback(1021,function()error('owned nested RGON error')end)
)lua";
    }else if(mode=="pause"||mode=="pause_error"){
        script+=R"lua(
m:AddCallback(1218,function(_,main,stats)
 assert(main and stats and _spriteAlive(main) and _spriteAlive(stats));savedMain=main;savedStats=stats
 if FAIL_PAUSE then error('pause scope error') end
 return false
end)
m:AddCallback(1020,function()
 assert(not _spriteAlive(savedMain) and not _spriteAlive(savedStats));savedMain=nil;savedStats=nil
 collectgarbage('collect');calls=calls+1
end)
)lua";
        const auto marker=script.find("FAIL_PAUSE");script.replace(marker,10,mode=="pause_error"?"true":"false");
    }else if(mode=="remove_all"){
        script+=R"lua(
local f;f=function()m:RemoveCallback(1400,f);calls=calls+1 end;m:AddCallback(1400,f,4)
)lua";
    }else if(mode=="reset"){
        script+="m:AddCallback(1400,function()end,4);Isaac.SetBuiltInCallbackState(1400,true)";
    }else if(mode=="bad_vector"){
        script+="m:AddCallback(1444,function()return RNG()end,4)";
    }else if(mode=="empty"){
        script+="assert(not Isaac.GetBuiltInCallbackState(1400))";
    }
    const auto init=LuaRuntime::InitializeFromBuffer(script.data(),script.size(),"@callback102.lua");
    if(mode=="ready_fail"||mode=="install_fail"){
        assert(init!=LuaRuntime::LuaInitResult::Success);assert(!Listening(1020));
        assert(readyCalls==1&&installCalls==(mode=="ready_fail"?0:1));return 0;
    }
    if(init!=LuaRuntime::LuaInitResult::Success){char text[2048]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(text,sizeof(text)));std::fprintf(stderr,"%s\n",text);assert(false);}
    if(mode=="off"||mode=="none"){
        assert(!Listening(1400));assert(installCalls==0&&readyCalls==0);assert(ExtendedCallbackCount()==0);
    }else{
        assert(installCalls==1&&readyCalls==1&&ExtendedCallbackCount()==std::size(expected));
        unsigned type=20,variant=7,subtype=9,gridType=4;
        std::memcpy(entity+kEntityTypeOffset,&type,4);std::memcpy(entity+kEntityVariantOffset,&variant,4);
        std::memcpy(entity+kEntitySubTypeOffset,&subtype,4);std::memcpy(grid+kGridEntityTypeOffset,&gridType,4);
        Vector offset{10,20};Sound sound{5,0.5f,2,false,1,0};
        auto send=[&](unsigned id,EventKind kind=EventKind::Global){return Dispatch(Event{id,kind,kind==EventKind::Grid||kind==EventKind::GridRender?Address(grid):Address(entity),Address(collider),&offset,true,&sound});};
        if(mode=="item_filter"){
            NativeCallbackArguments arguments;
            arguments.AddItemConfig(Address(firstItem));
            arguments.filterByFirst = true;
            Event event{1274, EventKind::NativeBatch2};
            event.first = 1;
            event.nativeArguments = &arguments;
            Dispatch(event);
            Check();
            assert(Number("calls") == 22);
        } else if(mode=="custom_cache"){
            Event cache{};
            cache.id=1224;cache.kind=EventKind::CustomCache;
            cache.object=Address(entity);cache.customCacheTag="maxcoins";
            cache.customCacheValue=99;
            const auto result=Dispatch(cache);
            assert(result.hasCustomCacheValue&&result.customCacheValue==999999999.25);
            assert(Number("calls")==3&&LuaRuntime::TakeCallbackError());
            LuaRuntime::LuaErrorHistoryEntryView errors[8]{};
            const auto count=LuaRuntime::CopyLuaErrorHistory(errors,8);
            assert(count==1&&errors[0].callbackId==1224);
        }else if(mode=="backdrop_batch"){
            for (const auto id : {1106U,1107U}) {
                auto color=DefaultEngineColorMod();color.shift[1]=0.5F;
                Event event{id,EventKind::BackdropColor}; event.color=&color;Dispatch(event);
                assert(color.tint[0]==0.25F&&color.shift[1]==0.75F);
            }
            for(const auto id : {1108U,1109U,1489U}) Dispatch({id});
            Event wave{1488,EventKind::Boolean};Dispatch(wave);wave.low=true;Dispatch(wave);
            Event removed{1097,EventKind::Global,Address(entity)};removed.first=42;Dispatch(removed);
            Check();assert(Number("waves")==11&&Number("calls")==10);
        }else if(mode=="post_use_item"){
            const auto playerVtable=Address(module.data())+kEntityPlayerVtableOffset;
            std::memcpy(entity,&playerVtable,sizeof(playerVtable));
            const std::uint32_t playerType=1;
            std::memcpy(entity+kEntityTypeOffset,&playerType,4);
            entity[kEntityExistsOffset]=1;
            alignas(8) unsigned char rng[2*kEntityPlayerRngVectorStride]{};
            const std::uint32_t seed=123;
            std::memcpy(rng+kEntityPlayerRngVectorStride,&seed,sizeof(seed));
            const auto begin=Address(rng),end=begin+sizeof(rng);
            std::memcpy(entity+kEntityPlayerCollectibleRngVectorOffset,&begin,8);
            std::memcpy(entity+kEntityPlayerCollectibleRngVectorOffset+8,&end,8);
            LuaRuntime::DispatchPostUseItem(Address(entity),0,0,0,0,0);
            LuaRuntime::DispatchPostUseItem(Address(entity),1,0x80000004,1,77,0x001);
            LuaRuntime::DispatchPostUseItem(Address(entity),1,0x80000004,1,77,0x100);
            Check();assert(Number("calls")==2);
        }else if(mode=="lighting_batch"){
            Event overlay{};overlay.id=1075;overlay.first=45;overlay.low=true;Dispatch(overlay);
            overlay.id=1139;Dispatch(overlay);
            Event alpha{};alpha.id=1150;alpha.kind=EventKind::Number;alpha.number=0.25F;
            const auto result=Dispatch(alpha);assert(result.hasNumber&&result.number==2);
            const auto renderGrid=send(1151,EventKind::GridRender);
            assert(renderGrid.hasOffset&&renderGrid.offset.x==3&&renderGrid.offset.y==4);
            const auto renderEntity=send(1152,EventKind::EntityRender);
            assert(renderEntity.hasBoolean&&!renderEntity.boolean);
            static std::uintptr_t gameOwner=Address(game);
            LuaRuntime::SetGameBindings(Address(&gameOwner),0x2222);
            const auto gameAddress=Address(game), roomAddress=Address(room);
            std::memcpy(game,&gameAddress,sizeof(gameAddress));
            std::memcpy(game+kGameRoomPointerOffset,&roomAddress,sizeof(roomAddress));
            const std::int32_t gridIndex=77;
            std::memcpy(descriptor,&gridIndex,sizeof(gridIndex));
            Dispatch({1304,EventKind::RoomDescriptor,Address(room),Address(descriptor)});
            Dispatch({1305,EventKind::RoomDescriptor,Address(room),Address(descriptor)});
            alignas(16) unsigned char rightDesc[sizeof(descriptor)]{};
            const std::int32_t rightIndex=91;
            std::memcpy(rightDesc,&rightIndex,sizeof(rightIndex));
            Event swapped{1306,EventKind::RoomDescriptorPair,gameAddress,Address(descriptor)};
            swapped.otherDescriptor=Address(rightDesc);
            Dispatch(swapped);
            Event saved{1307,EventKind::BackwardsRoom,gameAddress,Address(descriptor)};
            saved.first=2;saved.title="boss_0";Dispatch(saved);
            saved.id=1308;saved.first=3;saved.title="treasure_1";Dispatch(saved);
            Check();assert(Number("calls")==10);
        }else if(mode=="next_batch"){
            int playerType=7;
            std::memcpy(entity+kEntityPlayerTypeOffset,&playerType,4);
            send(1127,EventKind::PlayerLifecycle);send(1042,EventKind::PlayerLifecycle);
            for (const auto id : {1036U,1037U}) {
                Event e{id,EventKind::Global,Address(entity),0,&offset};
                e.number=1.25F;Dispatch(e);
            }
            send(1043,EventKind::PlayerLifecycle);Dispatch({1044});
            alignas(8) unsigned char weapon[0x40]{};
            auto owner=Address(entity);float charge=4.5F;int weaponType=2;
            std::memcpy(weapon+0x8,&owner,8);
            std::memcpy(weapon+0x20,&charge,4);
            std::memcpy(weapon+0x38,&weaponType,4);
            Dispatch({1105,EventKind::WeaponFired,Address(weapon),owner,&offset,true,nullptr,2,0});
            Check();assert(Number("calls")==7);
        }else if(mode=="catalog"){
            assert(std::size(expected)>0);
            for(const auto& c:expected){
                assert(Listening(c.id));
                if(c.id==1331||c.id==1332) {
                    auto color=DefaultEngineColorMod();
                    Event portrait{c.id,EventKind::Global,Address(entity),0,&offset};
                    portrait.chargeBar=&offset;portrait.color=&color;
                    Dispatch(portrait);
                } else send(c.id,(c.id==1050||c.id==1051)?EventKind::Entity:EventKind::Global);
            }
            Check();assert(Number("calls")==std::size(expected)&&g_ExtendedCallbackEnabledCount==std::size(expected));
        }else if(mode=="reverie"){
            const auto clear=send(1069,EventKind::Entity);Check();assert(clear.hasBoolean&&!clear.boolean);
            Event charge{};charge.id=1073;charge.kind=EventKind::PlayerActiveMinUsableCharge;
            charge.object=Address(entity);charge.first=1;charge.second=6;charge.third=123;
            const auto value=Dispatch(charge);Check();assert(value.hasInteger&&value.integer==-5);
            Vector chargePos{9,8};Event hud{};hud.id=1079;hud.kind=EventKind::PlayerHudActive;
            hud.object=Address(entity);hud.first=1;hud.second=123;hud.offset=&offset;
            hud.number=0.5F;hud.scale=0.25F;hud.chargeBar=&chargePos;
            static_cast<void>(Dispatch(hud));Check();assert(Number("calls")==1);
        }else if(mode=="render"){
            auto result=send(1080,EventKind::EntityRender);Check();assert(result.hasOffset&&result.offset.x==11&&result.offset.y==27);
        }else if(mode=="booleans"){
            auto r=send(1400,EventKind::Grid);assert(r.hasBoolean&&!r.boolean);
            r=send(1402,EventKind::Grid);assert(r.hasBoolean&&r.boolean);
            r=send(1404,EventKind::Grid);assert(!r.hasBoolean);
            r=send(1160,EventKind::Entity);assert(r.hasBoolean&&!r.boolean);
            r=send(1161,EventKind::Entity);assert(r.hasBoolean&&r.boolean);
            r=send(1162,EventKind::Entity);assert(!r.hasBoolean);
            r=send(1080,EventKind::EntityRender);assert(r.hasBoolean&&!r.boolean);
            r=send(1081,EventKind::EntityRender);assert(!r.hasBoolean&&r.hasOffset);
            r=send(1218);assert(r.hasBoolean&&!r.boolean);
            r=send(1121,EventKind::Entity);assert(!r.hasBoolean&&!r.hasOffset);Check();
        }else if(mode=="filter"){
            for(unsigned id:{1081,1082,1086,1160,1165})send(id,id<1100?EventKind::EntityRender:EventKind::Entity);
            for(unsigned id:{1231,1233,1235,1237,1239})send(id,EventKind::Collision);
            auto r=send(1444,EventKind::GridRender);assert(r.hasOffset&&r.offset.x==4&&r.offset.y==5);
            send(1445,EventKind::GridRender);Check();assert(Number("calls")==11);
        }else if(mode=="post_fire"){
            send(1103,EventKind::Boolean);Check();
            for(auto id:{1255,1258,1259,1260})send(id,EventKind::FiredEntity);
            Check();assert(Number("calls")==5);
        }else if(mode=="trinket_added"){
            type=1;std::memcpy(entity+kEntityTypeOffset,&type,4);
            const auto playerVtable=Address(module.data())+kEntityPlayerVtableOffset;
            std::memcpy(entity,&playerVtable,sizeof(playerVtable));
            Event trinket{1096,EventKind::TrinketAdded,Address(entity)};
            trinket.first=32771;trinket.low=true;
            Dispatch(trinket);Check();assert(Number("calls")==1);
        }else if(mode=="sound"){
            send(1030,EventKind::Sound);Check();assert(sound.id==8&&sound.loop&&sound.pan==-0.5f);
            send(1031,EventKind::Sound);Check();assert(Number("calls")==2);
        }else if(mode=="sound_error"){
            send(1030,EventKind::Sound);assert(LuaRuntime::TakeCallbackError());
            assert(sound.id==5&&sound.volume==0.5f&&sound.delay==2&&!sound.loop&&sound.pitch==1&&sound.pan==0);
            LuaRuntime::LuaErrorHistoryEntryView errors[8]{};
            const auto n=LuaRuntime::CopyLuaErrorHistory(errors,8);assert(n==1&&errors[0].owner!=0&&errors[0].callbackId==1030);
        }else if(mode=="level_boss"){
            Dispatch(Event{1135,EventKind::Global});
            Check();assert(Number("calls")==1);
            auto result=Dispatch(Event{1060});
            assert(!result.hasBoolean&&!result.hasOffset);
            Event boss{};
            boss.id=1270;boss.kind=EventKind::IntegerPair;boss.first=55;boss.second=-1;
            result=Dispatch(boss);
            assert(!result.hasBoolean&&!result.hasOffset);
            Check();assert(Number("calls")==3);
        }else if(mode=="remaining_phases"){
            Event event{};event.id=1133;event.kind=EventKind::Number;event.number=.375f;
            auto result=Dispatch(event);Check();assert(result.hasNumber&&result.number==.75f);
            event.number=.5f;result=Dispatch(event);Check();assert(result.hasNumber&&result.number==.5f);
            result=Dispatch({1201});Check();assert(result.hasBoolean&&result.boolean);
            event={};event.id=1099;event.kind=EventKind::LevelGenerator;event.object=Address(room);
            Dispatch(event);Check();
            event={};event.id=1137;event.kind=EventKind::LevelGeneratorRoom;
            event.object=Address(room);event.collider=Address(collider);event.first=-1;
            result=Dispatch(event);Check();assert(result.hasObject&&result.object==Address(collider));
            event={};event.id=1280;event.kind=EventKind::BossPool;event.object=Address(room);
            event.first=12;event.second=7;event.third=1;
            result=Dispatch(event);Check();assert(result.hasIntegerPair&&result.first==38);
            event={};event.id=1095;event.kind=EventKind::CollectibleRemoved;
            event.object=Address(entity);event.first=42;event.low=false;event.second=1;
            Dispatch(event);Check();assert(Number("calls")==7);
        }else if(mode=="bulk_callbacks"){
            static std::uintptr_t gameOwner{};
            gameOwner=Address(game);
            LuaRuntime::SetGameBindings(Address(&gameOwner),0x2222);
            const auto gameAddress=Address(game);
            std::memcpy(game,&gameAddress,sizeof(gameAddress));
            const auto roomAddress=Address(room);
            std::memcpy(game+kGameRoomPointerOffset,&roomAddress,sizeof(roomAddress));
            const std::int32_t gridIndex=77;
            std::memcpy(descriptor,&gridIndex,sizeof(gridIndex));
            const std::int32_t dimension=1;
            std::memcpy(descriptor+0x0C,&dimension,sizeof(dimension));
            const std::int16_t coins=10;
            std::memcpy(descriptor+0x5E,&coins,sizeof(coins));
            Event change{};
            change.id=1061;change.kind=EventKind::IntegerPair;change.first=5;change.second=0;
            auto result=Dispatch(change);
            assert(result.hasIntegerPair&&result.first==42&&result.second==1);
            Event roomInit{};
            roomInit.id=1200;roomInit.kind=EventKind::RoomDescriptor;
            roomInit.object=Address(room);roomInit.collider=Address(descriptor);
            auto wrongRoom=roomInit;
            wrongRoom.object=Address(entity);
            result=Dispatch(wrongRoom);
            Check();assert(Number("calls")==1);
            result=Dispatch(roomInit);
            assert(!result.hasBoolean&&!result.hasOffset&&!result.hasIntegerPair);
            result=send(1102);
            assert(!result.hasBoolean&&!result.hasOffset&&!result.hasIntegerPair);
            Check();assert(Number("calls")==3);
        }else if(mode=="change_room_invalid"){
            Event change{};
            change.id=1061;change.kind=EventKind::IntegerPair;change.first=5;change.second=0;
            const auto result=Dispatch(change);
            assert(!result.hasIntegerPair);
            Check();assert(Number("calls")==1);
        }else if(mode=="change_room_non_integer"){
            Event change{};
            change.id=1061;change.kind=EventKind::IntegerPair;change.first=5;change.second=0;
            const auto result=Dispatch(change);
            assert(!result.hasIntegerPair&&LuaRuntime::TakeCallbackError());
            char text[2048]{};
            static_cast<void>(LuaRuntime::CopyLastLuaErrorText(text,sizeof(text)));
            assert(std::strstr(text,"number has no integer representation"));
            LuaRuntime::LuaErrorHistoryEntryView errors[8]{};
            const auto n=LuaRuntime::CopyLuaErrorHistory(errors,8);
            assert(n==1&&errors[0].owner!=0&&errors[0].callbackId==1061);
        }else if(mode=="nested"){
            send(1020);Check();
        }else if(mode=="error"){
            send(1020);assert(LuaRuntime::TakeCallbackError());char text[2048]{};
            static_cast<void>(LuaRuntime::CopyLastLuaErrorText(text,sizeof(text)));
            assert(std::strstr(text,"owned nested RGON error"));
            LuaRuntime::LuaErrorHistoryEntryView errors[8]{};
            const auto n=LuaRuntime::CopyLuaErrorHistory(errors,8);assert(n==1&&errors[0].owner!=0&&errors[0].callbackId==1021);
        }else if(mode=="pause"||mode=="pause_error"){
            auto r=send(1218);assert(mode=="pause_error"?!r.hasBoolean:(r.hasBoolean&&!r.boolean));
            assert(LuaRuntime::TakeCallbackError()==(mode=="pause_error"));send(1020);Check();assert(Number("calls")==1);
        }else if(mode=="bad_vector"){
            auto r=send(1444,EventKind::GridRender);assert(!r.hasBoolean&&!r.hasOffset&&LuaRuntime::TakeCallbackError());
            LuaRuntime::LuaErrorHistoryEntryView errors[8]{};
            const auto n=LuaRuntime::CopyLuaErrorHistory(errors,8);assert(n==1&&errors[0].owner!=0&&errors[0].callbackId==1444);
        }else if(mode=="remove_all"||mode=="reset"){
            assert(g_ExtendedCallbackEnabledCount==1);
            if(mode=="remove_all"){send(1400,EventKind::Grid);Check();assert(Number("calls")==1);}
            else ResetCallbackRuntimeState();
            assert(!Listening(1400)&&g_ExtendedCallbackEnabledCount==0);
            Dispatch(Event{1400,EventKind::Grid,1});Check();
        }else if(mode=="empty"){
            Event boss{};
            boss.id=1270;boss.kind=EventKind::IntegerPair;boss.first=55;boss.second=-1;
            for(unsigned i=0;i<10000;++i){
                assert(!Listening(1444));assert(!Listening(1060));assert(!Listening(1270));
                Dispatch(Event{1444,EventKind::GridRender,1,1,reinterpret_cast<Vector*>(1),true,reinterpret_cast<Sound*>(1)});
                Dispatch(Event{1060});
                Dispatch(boss);
            }
            assert(ExtendedCallbackDispatchCount(1444)==0);
            assert(ExtendedCallbackDispatchCount(1060)==0);
            assert(ExtendedCallbackDispatchCount(1270)==0);
            assert(g_ExtendedCallbackEnabledCount==0);Check();
        }
    }
    assert(LuaRuntime::ShutdownForModReload());assert(!Listening(1400)&&g_ExtendedCallbackEnabledCount==0&&ExtendedCallbackCount()==0);
    assert(LuaRuntime::InitializeFromBuffer(detection,std::strlen(detection),"@reload.lua")==LuaRuntime::LuaInitResult::Success);
    assert(LuaRuntime::ShutdownForModReload());SetNativePort(nullptr);SetSessionSaveFilePort(nullptr);
    LuaRuntime::SetGameBindings(0,0);LuaRuntime::SetEngineModuleBase(0);
}
'''

class RepentogonCallbackTests(unittest.TestCase):
    def test_reverie_callback_exports(self):
        source = (SOURCE.parent / 'src/interfaces/lua/repentogon_callbacks.cpp').read_text()
        for name in ('MC_PRE_PLAYER_TRIGGER_ROOM_CLEAR', 'MC_PLAYER_GET_ACTIVE_MIN_USABLE_CHARGE', 'MC_POST_PLAYERHUD_RENDER_ACTIVE_ITEM'):
            self.assertTrue(name in source, name)

    def _run_policy_driver(self, driver_text):
        with tempfile.TemporaryDirectory(prefix='repentogon-policy-') as tmp:
            work=test_support.prepare_harness_directory(Path(tmp))
            driver=work/'policy.cpp';driver.write_text(driver_text)
            lua_root=SOURCE/test_support.LUA_SOURCE_RELATIVE
            binary=work/'policy'
            build=subprocess.run(['c++','-std=c++17','-I'+str(SOURCE),'-I'+str(lua_root),str(driver),
                *(str(p) for p in test_support.lua_harness_objects(SOURCE,work)),'-lm','-o',str(binary)],capture_output=True,text=True)
            self.assertEqual(build.returncode,0,build.stdout+build.stderr)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_active_min_charge_chains_third_argument(self):
        driver = POLICY_DRIVER.replace('local outer=Isaac.RunCallbackWithParam', """local chargeMod={};local order=0
Isaac.AddPriorityCallback(chargeMod,1073,0,function(_,slot,p,current)
 assert(slot==1 and p and current==6);order=order+1;return -5
end,123)
Isaac.AddPriorityCallback(chargeMod,1073,1,function(_,slot,p,current)
 assert(current==-5);order=order+1;return 'pass-through'
end,123)
Isaac.AddPriorityCallback(chargeMod,1073,2,function(_,slot,p,current)
 assert(current=='pass-through');order=order+1;return 3
end,123)
assert(Isaac.RunCallbackWithParam(1073,123,1,{},6)==3 and order==3)
local outer=Isaac.RunCallbackWithParam""")
        self._run_policy_driver(driver)

    def test_post_use_item_notifies_all_matching_listeners(self):
        script = r"""
local count=0
Isaac.AddPriorityCallback(m,1003,0,function() count=count+1;return false end,5)
Isaac.AddPriorityCallback(m,1003,1,function() count=count+1;return 'ignored' end,5)
Isaac.AddPriorityCallback(m,1003,2,function() error('wrong item') end,6)
assert(Isaac.RunCallbackWithParam(1003,5)==nil and count==2)
"""
        self._run_policy_driver(POLICY_DRIVER.replace(
            'local outer=Isaac.RunCallbackWithParam', script+'\nlocal outer=Isaac.RunCallbackWithParam'))

    def test_pre_render_runner_accumulates_offsets(self):
        self._run_policy_driver(POLICY_DRIVER)

    def test_iterator_filters_then_applies_destination_return_policy(self):
        self._run_policy_driver(POLICY_DRIVER.replace('local inside=false', '''
local it=Isaac.GetCallbackIterator(1080,7)
local accumulated=Isaac.RunCallbackOverIterator(1080,it,{},V(10,20))
assert(accumulated.X==11 and accumulated.Y==27 and it()==nil)
local count=0
Isaac.AddPriorityCallback(m,"custom",0,function() count=count+1 end)
Isaac.AddPriorityCallback(m,"custom",1,function() error("wrong parameter") end,8)
Isaac.AddPriorityCallback(m,"custom",2,function() return false end,7)
Isaac.AddPriorityCallback(m,"custom",3,function() error("after false") end,7)
assert(Isaac.RunCallbackOverIterator(1,Isaac.GetCallbackIterator("custom",7))==false)
assert(count==1 and Isaac.GetCallbackIterator("absent",1)()==nil)
local inside=false'''))

    def test_pre_add_collectible_chains_overrides_and_cancels(self):
        script = """
local itemMod={}; local p={}; local cancel=false;local calls=0
Isaac.AddPriorityCallback(itemMod,1004,-5,function(_,id,charge,first,slot,data,player)
 assert(id==5 and charge==2 and first and slot==0 and data==7 and player==p)
 return {6,3,false,nil,8}
end,5)
Isaac.AddPriorityCallback(itemMod,1004,0,function(_,id,charge,first,slot,data,player)
 assert(id==6 and charge==3 and not first and slot==0 and data==8 and player==p)
 if cancel then return false end
 return {[4]=2}
end,5)
Isaac.AddPriorityCallback(itemMod,1004,5,function() calls=calls+1 end,5)
local v=Isaac.RunCallbackWithParam(1004,5,5,2,true,0,7,p)
assert(type(v)=='table' and v[1]==6 and v[2]==3 and v[3]==false and v[4]==2 and v[5]==8)
assert(calls==1)
cancel=true
assert(Isaac.RunCallbackWithParam(1004,5,5,2,true,0,7,p)==false and calls==1)
"""
        self._run_policy_driver(POLICY_DRIVER.replace(
            'local outer=Isaac.RunCallbackWithParam', script+'\nlocal outer=Isaac.RunCallbackWithParam'))

    def test_death_callbacks_stop_on_revive_but_not_true_return(self):
        script = r'''
local originalIpairs=ipairs
for custom=0,1 do
 if custom==1 then
  ipairs=function(t)
   return function(s,i) i=i+1;if s[i] then return i,s[i] end end,t,0
  end
 end
 for _,id in originalIpairs({1050,1051}) do
  local mod={};local mode=0;local count=0
  local player={dead=true,exists=true}
  function player:IsDead()return self.dead end
  function player:Exists()return self.exists end
  local function first(_,p)
   count=count+1
   if mode==1 then p.dead=false
   elseif mode==2 then p.exists=false
   elseif mode==3 then return false
   else return true end
  end
  local function second() count=count+1;return true end
  Isaac.AddPriorityCallback(mod,id,0,first)
  Isaac.AddPriorityCallback(mod,id,1,second)
  for test=0,3 do
   mode=test;count=0;player.dead=true;player.exists=true
   local result=Isaac.RunCallback(id,player)
   if test==0 then assert(result==true and count==2,'true must continue')
   elseif test==3 then assert(result==false and count==1,'false must stop')
   else assert(result==nil and count==1,'revived/removed player must stop') end
  end
  Isaac.RemoveCallback(mod,id,first);Isaac.RemoveCallback(mod,id,second)
 end
end
ipairs=originalIpairs
'''
        self._run_policy_driver(POLICY_DRIVER.replace(
            'local outer=Isaac.RunCallbackWithParam', script+'\nlocal outer=Isaac.RunCallbackWithParam'))

    def test_pre_render_runner_reuses_functions_without_allocating(self):
        self._run_policy_driver(ALLOCATION_DRIVER)

    def test_native_catalog_delivery_and_lifecycle(self):
        with tempfile.TemporaryDirectory(prefix='repentogon-native-') as tmp:
            binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(tmp),harness_source=RUNTIME_DRIVER)
            for mode in ('sprite_cleanup','off','none','ready_fail','install_fail','catalog','next_batch','lighting_batch','post_use_item','backdrop_batch','item_filter','custom_cache','reverie','render','booleans','filter','post_fire','trinket_added','sound','sound_error','level_boss','bulk_callbacks','remaining_phases','change_room_invalid','change_room_non_integer','nested','error','pause','pause_error','bad_vector','remove_all','reset','empty'):
                with self.subTest(mode=mode):
                    result=subprocess.run([str(binary),mode],capture_output=True,text=True)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_ordinary_ids_do_not_read_extended_storage(self):
        driver=r'''
#include "application/callback/extended_callback_runtime.hpp"
#include <cassert>
using namespace isaac::runtime;
int main(){
 g_ExtendedCallbacks=reinterpret_cast<ExtendedCallbackState*>(1);g_ExtendedCallbackCount=110;
 for(unsigned id=0;id<1000;++id)assert(FindExtendedCallback(id)==nullptr);
 g_ExtendedCallbackDelivery=false;g_ExtendedCallbackEnabledCount=100;
 assert(!ExtendedCallbackEnabled(1400));
 g_ExtendedCallbackDelivery=true;g_ExtendedCallbackEnabledCount=0;
 assert(!ExtendedCallbackEnabled(1400));
}
'''
        with tempfile.TemporaryDirectory(prefix='repentogon-fast-gate-') as tmp:
            tmp=Path(tmp);source=tmp/'gate.cpp';source.write_text(driver);binary=tmp/'gate'
            build=subprocess.run(['c++','-std=c++17','-I'+str(SOURCE.parent/'src'),str(source),'-o',str(binary)],capture_output=True,text=True)
            self.assertEqual(build.returncode,0,build.stdout+build.stderr)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
