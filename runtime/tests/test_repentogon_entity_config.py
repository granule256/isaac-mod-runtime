"""EntityConfig borrowed records follow native lookup and current owner membership."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_support

SOURCE = Path(__file__).resolve().parents[1] / 'source'
DRIVER = r'''
#include "interfaces/lua/repentogon_entity_config_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"
#include "program/xml_data_store.hpp"
extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
using namespace isaac::runtime;
static std::vector<unsigned char> moduleBytes,manager,entity,player,other,devolve,baby,collectibles,
 sprite0,sprite1,sprite2,sprite3,sprite4;
static std::uintptr_t managerPointer;
static std::vector<unsigned char> counterpartPlayers;static bool counterpartMode{};
static std::vector<unsigned char> owningMod(0x180);
static void* currentEntity{};static void* currentPlayer{};
static int entityCalls{},playerCalls{};
static bool NativeReady() noexcept{return true;}
static bool NativeInstall() noexcept{return true;}
template<class T>void Put(std::vector<unsigned char>& b,std::size_t o,T value){std::memcpy(b.data()+o,&value,sizeof(value));}
static void Text(std::vector<unsigned char>& b,std::size_t o,const char* text){
 std::memset(b.data()+o,0,24);b[o]=static_cast<unsigned char>(std::strlen(text)*2);
 std::memcpy(b.data()+o+1,text,std::strlen(text));
}
static void* Entity(void* self,std::int32_t type,std::uint32_t variant,std::uint32_t subtype){
 assert(self==manager.data()+kManagerEntityConfigOffset);++entityCalls;
 assert(type==20||type==999);
 if(type==999)return nullptr;
 assert((variant==1&&subtype==2)||(variant==UINT32_MAX&&subtype==UINT32_MAX));return currentEntity;
}
static void* Player(void* self,std::int32_t type){
 assert(self==manager.data()+kManagerEntityConfigOffset);++playerCalls;
 if(counterpartMode)return type<0||type>=45?nullptr:counterpartPlayers.data()+type*0x178;
 if(type<0||type>1)return nullptr;return currentPlayer;
}
static int Change(lua_State* L){
 switch(luaL_checkinteger(L,1)){
 case 28:Text(owningMod,0x18,"Config Owner");Put(entity,0x1a0,reinterpret_cast<std::uintptr_t>(owningMod.data()));break;
 case 29:Text(owningMod,0x18,"Changed Owner");break;
 case 30:Put(entity,0x1a0,std::uintptr_t{0});break;
 case 31:moduleBytes[0x6cbf8]^=1;break;
 case 24:{counterpartMode=true;counterpartPlayers.assign(45*0x178,0);
  for(int i=0;i<45;++i){Put(counterpartPlayers,i*0x178,i);Put(counterpartPlayers,i*0x178+0x138,std::int32_t{-1});}
  Text(counterpartPlayers,41*0x178+8,"Custom");Put(counterpartPlayers,41*0x178+0x138,std::int32_t{42});
  Text(counterpartPlayers,42*0x178+8,"Alt");Text(counterpartPlayers,42*0x178+0x120,"Custom");
  Text(counterpartPlayers,43*0x178+0x120,"Missing");Put(counterpartPlayers,44*0x178+0x138,std::int32_t{44});
  const auto begin=reinterpret_cast<std::uintptr_t>(counterpartPlayers.data());Put(manager,kManagerEntityConfigOffset+0x18,begin);Put(manager,kManagerEntityConfigOffset+0x20,begin+counterpartPlayers.size());break;}
 case 25:counterpartMode=false;Put(manager,kManagerEntityConfigOffset+0x18,reinterpret_cast<std::uintptr_t>(player.data()));Put(manager,kManagerEntityConfigOffset+0x20,reinterpret_cast<std::uintptr_t>(player.data())+0x178);break;
 case 26:Put(counterpartPlayers,41*0x178+0x138,std::int32_t{999});break;
 case 22:{xml_data::ResetXmlDataStore();const char xml[]="<entities><entity id='20' variant='1' subtype='2' customtags='Beta'/></entities>";assert(xml_data::IngestXmlDataFile(xml_data::XmlDataFileKind::Entities,"BaseGame",false,xml,sizeof(xml)-1));break;}
 case 23:xml_data::ResetXmlDataStore();break;
 case 1:Put(entity,0x58,7.25F);Text(player,0x80,"extra-new.png");break;
 case 2:currentEntity=other.data();currentPlayer=other.data();break;
 case 3:currentEntity=entity.data();currentPlayer=player.data();
 Put(manager,kManagerEntityConfigOffset+0x18,reinterpret_cast<std::uintptr_t>(player.data()));
 Put(manager,kManagerEntityConfigOffset+0x20,reinterpret_cast<std::uintptr_t>(player.data())+0x178);break;
 case 4:managerPointer=0;break;
 case 5:moduleBytes[0x68684]^=1;break;
 case 6:Put(player,0x13c,std::uint8_t{1});break;
 case 7:Put(player,0x13c,std::uint8_t{0});Put(player,0,std::int32_t{21});break;
 case 8:Put(player,0,std::int32_t{11});break;
 case 9:Put(player,0,std::int32_t{41});Text(player,0x120,"parent");break;
 case 10:Text(player,0x120,"");break;
 case 11:Put(manager,kManagerEntityConfigOffset+0x20,reinterpret_cast<std::uintptr_t>(player.data())+0x177);break;
 case 13:Put(player,0x120,std::uint8_t{1});Put(player,0x128,std::uint64_t{35});break;
 case 14:Put(player,0x128,std::uint64_t{0});break;
 case 12:Put(manager,kManagerEntityConfigOffset+0x20,reinterpret_cast<std::uintptr_t>(player.data()));break;
 case 15:Put(entity,0xe0,reinterpret_cast<std::uintptr_t>(devolve.data()));break;
 case 16:Put(entity,0xe0,reinterpret_cast<std::uintptr_t>(devolve.data())+0x0c);break;
 case 17:Put(entity,0xe0,reinterpret_cast<std::uintptr_t>(devolve.data())+1);break;
 case 18:Put(entity,0xe0,reinterpret_cast<std::uintptr_t>(devolve.data())+0x0c);break;
 case 19:Put(manager,kManagerEntityConfigOffset+0x38,reinterpret_cast<std::uintptr_t>(baby.data()));break;
 case 20:Put(manager,kManagerEntityConfigOffset+0x38,reinterpret_cast<std::uintptr_t>(baby.data())+1);break;
 case 21:Put(manager,kManagerEntityConfigOffset+0x38,reinterpret_cast<std::uintptr_t>(baby.data())+0x80);break;
 default:break;
 }
 return 0;
}
static const RepentogonApiBinding apis[]={
 {{0x0E023000,ApiDomain::Isaac,"EntityConfig","GetEntity",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigGetEntity},
 {{0x0E023001,ApiDomain::Isaac,"EntityConfig","GetPlayer",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigGetPlayer},
 {{0x0E023002,ApiDomain::Isaac,"EntityConfigEntity","CanBeChampion",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigEntityCanBeChampion},
 {{0x0E023003,ApiDomain::Isaac,"EntityConfigEntity","GetStageHP",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigEntityGetStageHP},
 {{0x0E023004,ApiDomain::Isaac,"EntityConfigEntity","GetCollisionRadius",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigEntityGetCollisionRadius},
 {{0x0E023005,ApiDomain::Isaac,"EntityConfigPlayer","GetPortraitPath",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetPortraitPath},
 {{0x0E023006,ApiDomain::Isaac,"EntityConfigPlayer","GetExtraPortraitPath",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetExtraPortraitPath},
 {{0x0E023007,ApiDomain::Isaac,"EntityConfigPlayer","GetNameImagePath",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetNameImagePath},
};
static const RepentogonApiBinding extraApis[]={
 {{0x0E023008,ApiDomain::Isaac,"EntityConfig","GetMaxPlayerType",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigGetMaxPlayerType},
 {{0x0E023009,ApiDomain::Isaac,"EntityConfigPlayer","IsHidden",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerIsHidden},
 {{0x0E02300A,ApiDomain::Isaac,"EntityConfigPlayer","IsTainted",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerIsTainted},
 {{0x0E02300B,ApiDomain::Isaac,"EntityConfigPlayer","GetName",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetName},
 {{0x0E02300C,ApiDomain::Isaac,"EntityConfigEntity","GetAnm2Path",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigEntityGetAnm2Path},
 {{0x0E02300D,ApiDomain::Isaac,"EntityConfigPlayer","GetModdedMenuBackgroundSprite",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetModdedMenuBackgroundSprite},
 {{0x0E02300E,ApiDomain::Isaac,"EntityConfigPlayer","GetModdedMenuPortraitSprite",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetModdedMenuPortraitSprite},
 {{0x0E02300F,ApiDomain::Isaac,"EntityConfigPlayer","GetModdedGameOverSprite",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetModdedGameOverSprite},
 {{0x0E023010,ApiDomain::Isaac,"EntityConfigPlayer","GetModdedCoopMenuSprite",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetModdedCoopMenuSprite},
 {{0x0E023011,ApiDomain::Isaac,"EntityConfigPlayer","GetModdedControlsSprite",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigPlayerGetModdedControlsSprite},
 {{0x0E023012,ApiDomain::Isaac,"EntityConfigEntity","GetEntityTags",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigEntityGetEntityTags},
 {{0x0E023013,ApiDomain::Isaac,"EntityConfigEntity","HasEntityTags",{},0,ThreadAffinity::ManagedCallback,ApiMaturity::Experimental},RepentogonEntityConfigEntityHasEntityTags},
};
static int Initialize(lua_State* L){RegisterRepentogonEntityConfigViews(L);return 0;}
static const RepentogonBatch batch{"entity-config",apis,8,nullptr,0,nullptr,0,Initialize};
static const RepentogonBatch extraBatch{"entity-config-extra",extraApis,std::size(extraApis)};
static const RepentogonBatch batches[]={batch,extraBatch,kRepentogonEntityConfigBatch};
static const RepentogonCatalog catalog{batches,3,nullptr};
static void Run(lua_State* L,const char* text){if(luaL_dostring(L,text)){std::fprintf(stderr,"%s\n",lua_tostring(L,-1));std::exit(1);}}
static void SetupVector(lua_State* L){
 luaL_newmetatable(L,LuaRuntime::kVectorMetatable);
 lua_pushcfunction(L,VectorIndex);lua_setfield(L,-2,"__index");
 lua_pushcfunction(L,VectorNewIndex);lua_setfield(L,-2,"__newindex");
 lua_newtable(L);static_cast<void>(AttachVectorMethods(L));lua_setfield(L,-2,"__methods");
 lua_pop(L,1);
}
int main(){
 moduleBytes.assign(kGameManagerGlobalSlotOffset+0x100,0);manager.assign(kManagerEntityConfigOffset+0x100,0);
 entity.assign(0x1b0,0);player.assign(0x178,0);other.assign(0x1b0,0);
 devolve.assign(0x0c,0);baby.assign(0x80,0);
 collectibles.assign(0x08,0);
 Put(devolve,0x00,std::int32_t{20});Put(devolve,0x04,std::uint16_t{1});
 Put(devolve,0x06,std::uint16_t{2});Put(devolve,0x08,1.0F);
 sprite0.assign(kSpriteObjectSize,0);sprite1.assign(kSpriteObjectSize,0);sprite2.assign(kSpriteObjectSize,0);sprite3.assign(kSpriteObjectSize,0);sprite4.assign(kSpriteObjectSize,0);
 managerPointer=reinterpret_cast<std::uintptr_t>(manager.data());
 Put(moduleBytes,kGameManagerGlobalSlotOffset,reinterpret_cast<std::uintptr_t>(&managerPointer));
 const unsigned char entityGuard[]={0x0a,0x8c,0x40,0xf8,0x29,0x2c,0x0c,0x53,0xca,0x02,0x00,0xb4,0x28,0x21,0x02,0x2a};
 const unsigned char playerGuard[]={0x81,0x01,0xf8,0x37,0x08,0xa4,0x41,0xa9,0x29,0x01,0x08,0xcb,0x29,0xfd,0x43,0xd3};
 std::memcpy(moduleBytes.data()+0x68684,entityGuard,16);std::memcpy(moduleBytes.data()+0x700cc,playerGuard,16);
 Put(entity,0x00,std::int32_t{20});Put(entity,0x04,std::int32_t{1});Put(entity,0x08,std::int32_t{2});
 Text(entity,0x10,"Gaper");
 Put(entity,0x28,16.0F);Put(entity,0x2c,1.25F);Put(entity,0x30,std::uint8_t{1});
 Put(entity,0x34,std::int32_t{17});Put(entity,0x40,1.5F);Put(entity,0x44,0.75F);
 Put(entity,0x48,7.0F);Put(entity,0x4c,std::int32_t{12});Put(entity,0x50,0.5F);
 Put(entity,0x38,std::uint8_t{1});Put(entity,0x3c,12.5F);Put(entity,0x54,10.0F);Put(entity,0x58,3.5F);
 Put(entity,0x5c,std::uint8_t{1});Put(entity,0x60,std::int32_t{4});
 Put(entity,0x68,std::uint64_t{0x2001});Put(entity,0x70,std::int32_t{-1});
 Put(entity,0xd8,reinterpret_cast<std::uintptr_t>(devolve.data()));
 Put(entity,0xe0,reinterpret_cast<std::uintptr_t>(devolve.data())+0x0c);
 Put(entity,0x110,std::uint8_t{1});Put(entity,0x111,std::uint8_t{1});
 Put(entity,0x114,std::int32_t{7});
 Put(entity,0x118,std::uint64_t{33});
 Put(entity,0x120,5.5F);Put(entity,0x128,std::uint8_t{1});
 Put(entity,0x12c,0.25F);Put(entity,0x130,-0.5F);Put(entity,0x134,2.0F);
 Text(entity,0x138,"bestiary.anm2");Text(entity,0x150,"Idle");
 Text(entity,0x168,"Head");Text(entity,0x180,"alt");
 Put(player,0x00,std::int32_t{1});Text(player,0x20,"skin.png");
 Text(player,0x98,"suffix");Put(player,0xb0,std::int32_t{42});
 Put(player,0xf4,std::int32_t{7});Put(player,0xb4,std::int32_t{3});
 Put(player,0xb8,std::int32_t{4});Put(player,0xbc,std::int32_t{5});
 Put(player,0xfc,std::int32_t{6});Put(player,0xc0,std::int32_t{7});
 Put(player,0xc4,std::int32_t{8});Put(player,0xc8,std::int32_t{9});
 Put(player,0xcc,std::int32_t{10});Put(player,0xd0,std::int32_t{11});
 Put(player,0xf0,std::int32_t{12});Put(player,0x100,std::int32_t{13});
 Put(player,0xd4,std::uint8_t{1});Put(player,0xf8,std::int32_t{14});
 Text(player,0x108,"birthright");
 Put(player,0xd8,reinterpret_cast<std::uintptr_t>(collectibles.data()));
 Put(player,0xe0,reinterpret_cast<std::uintptr_t>(collectibles.data())+0x08);
 Put(collectibles,0x0,std::int32_t{101});Put(collectibles,0x4,std::int32_t{202});
 Put(baby,0x00,std::int32_t{7});Text(baby,0x08,"Baby A");
 Text(baby,0x20,"gfx/a.png");Put(baby,0x38,std::int32_t{5});
 Put(baby,0x40,std::int32_t{9});Text(baby,0x48,"Baby B");
 Text(baby,0x60,"gfx/b.png");Put(baby,0x78,std::int32_t{6});
 Text(player,0x08,"fiend");Text(player,0x20,"skin.png");Text(player,0x38,"name.png");
 Text(player,0x50,"portrait.png");Text(player,0x80,"extra.png");
 Text(entity,0x90,"gfx/mgo/005.7407_toxic_wastepack.anm2");
 Put(player,0x150,reinterpret_cast<std::uintptr_t>(sprite0.data()));
 Put(player,0x158,reinterpret_cast<std::uintptr_t>(sprite1.data()));
 Put(player,0x160,reinterpret_cast<std::uintptr_t>(sprite2.data()));
 Put(player,0x168,reinterpret_cast<std::uintptr_t>(sprite3.data()));
 Put(player,0x170,reinterpret_cast<std::uintptr_t>(sprite4.data()));
 currentEntity=entity.data();currentPlayer=player.data();
 Put(manager,kManagerEntityConfigOffset+0x30,
      reinterpret_cast<std::uintptr_t>(baby.data()));
 Put(manager,kManagerEntityConfigOffset+0x38,
      reinterpret_cast<std::uintptr_t>(baby.data())+0x80);
 Put(manager,kManagerEntityConfigOffset+0x18,reinterpret_cast<std::uintptr_t>(player.data()));
 Put(manager,kManagerEntityConfigOffset+0x20,reinterpret_cast<std::uintptr_t>(player.data())+0x178);
 const unsigned char modEntryLayout[]={@modEntryLayout@};
 std::memcpy(moduleBytes.data()+0x6cbf8,modEntryLayout,16);
 const unsigned char counterpartLayout[]={@counterpartLayout@};
 std::memcpy(moduleBytes.data()+0x71b38,counterpartLayout,16);
 LuaRuntime::SetEngineModuleBase(reinterpret_cast<std::uintptr_t>(moduleBytes.data()));LuaRuntime::ObserveGameThread();
 SetRepentogonEntityConfigNativeTestBindings({Entity,Player});
 xml_data::ResetXmlDataStore();
 const char entityXml[]="<entities><entity id='20' variant='1' subtype='2' customtags='Zeta Alpha alpha' familiarignorebffs='true'/></entities>";
 assert(xml_data::IngestXmlDataFile(xml_data::XmlDataFileKind::Entities,"BaseGame",false,entityXml,sizeof(entityXml)-1));
 auto* L=luaL_newstate();luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);BeginRepentogonEnvironment(L,true,catalog);
 RegisterRepentogonEntityConfigViews(L);SetupVector(L);CompleteRepentogonEnvironment(L);
 lua_pushcfunction(L,Change);lua_setglobal(L,"change");
 Run(L,R"lua(
assert(REPENTOGON==nil)
local e=EntityConfig.GetEntity(20,1,2);assert(type(e)=='userdata')
assert(e:GetModName()==nil)
change(28);assert(e:GetModName()=='Config Owner')
change(29);assert(e:GetModName()=='Changed Owner')
change(31);assert(not pcall(e.GetModName,e));change(31)
change(30);assert(e:GetModName()==nil)
local tags=e:GetCustomTags();assert(#tags==3 and tags[1]=='alpha' and tags[2]=='familiarignorebffs' and tags[3]=='zeta')
assert(e:HasCustomTag('alpha') and not e:HasCustomTag('ALPHA'))
tags[1]='tampered';assert(e:GetCustomTags()[1]=='alpha')
assert(EntityConfig.GetEntity(20):HasCustomTag('alpha'))
change(22);assert(not e:HasCustomTag('alpha') and e:HasCustomTag('beta') and #e:GetCustomTags()==1)
change(23);assert(#e:GetCustomTags()==0 and not e:HasCustomTag('beta'))
assert(e:CanBeChampion() and e:GetStageHP()==3.5 and e:GetCollisionRadius()==12.5)
assert(e:GetType()==20 and e:GetVariant()==1 and e:GetSubType()==2 and e:GetName()=="Gaper")
assert(e:GetShadowSize()==16.0 and e:GetCollisionDamage()==1.25 and e:IsBoss())
assert(e:GetBossID()==17 and e:GetMass()==7.0 and e:GetGridCollisionPoints()==12)
assert(e:GetFriction()==0.5 and e:GetBaseHP()==10.0)
local radius=e:GetCollisionRadiusMultiplier();assert(radius.X==1.5 and radius.Y==0.75)
radius.X=99;assert(e:GetCollisionRadiusMultiplier().X==1.5)
assert(e:CanShutDoors() and e:GetGibsAmount()==4)
assert(e:GetGibFlags()==0x2001 and e:HasGibFlags(1) and e:HasGibFlags(0x2001))
assert(not e:HasGibFlags(0x4000) and not e:HasGibFlags(0) and not e:HasGibFlags(-1))
assert(e:GetPortraitID()==-1 and e:CanBeRerolledInto() and e:HasFloorAlts())
assert(e:GetCollisionInterval()==7 and e:GetShieldStrength()==5.5)
local bestiary=e:GetBestiaryOffset();assert(bestiary.X==0.25 and bestiary.Y==-0.5)
assert(e:GetBestiaryScale()==2.0 and e:GetBestiaryAnm2Path()=="bestiary.anm2")
assert(e:GetBestiaryAnimation()=="Idle" and e:GetBestiaryOverlay()=="Head")
assert(e:GetBestiaryFloorAlt()=="alt")
local evolved=e:GetDevolvedEntity();assert(evolved and evolved:GetType()==20 and evolved:GetVariant()==1)
change(15);assert(e:GetDevolvedEntity()==nil)
change(16);assert(e:GetDevolvedEntity():GetType()==20)
change(17);assert(not pcall(e.GetDevolvedEntity,e));change(18)
change(19);assert(EntityConfig.GetMaxBabyID()==-1 and EntityConfig.GetBaby(7)==nil)
change(20);assert(not pcall(EntityConfig.GetMaxBabyID));change(21)
change(20);assert(not pcall(EntityConfig.GetBaby,7));change(21)
assert(EntityConfig.GetMaxBabyID()==1)
assert(e:GetAnm2Path()=="gfx/mgo/005.7407_toxic_wastepack.anm2")
assert(e:GetEntityTags()==33 and e:HasEntityTags(33) and e:HasEntityTags(1))
assert(not e:HasEntityTags(3) and not e:HasEntityTags(0) and not e:HasEntityTags(-1))
assert(EntityConfig.GetEntity(999)==nil)
assert(EntityConfig.GetEntity(20):GetStageHP()==3.5)
local p=EntityConfig.GetPlayer(1);assert(type(p)=='userdata')
assert(p:GetName()=='fiend')
assert(p:GetPlayerType()==1 and p:GetSkinPath()=='skin.png')
assert(p:GetCostumeSuffix()=='suffix' and p:GetCostumeID()==42 and p:GetSkinColor()==7)
assert(p:GetRedHearts()==3 and p:GetSoulHearts()==4 and p:GetBlackHearts()==5)
assert(p:GetBrokenHearts()==6 and p:GetCoins()==7 and p:GetBombs()==8 and p:GetKeys()==9)
assert(p:GetCard()==10 and p:GetPill()==11 and p:GetTrinket()==12)
local items=p:GetCollectibles();assert(#items==2 and items[1]==101 and items[2]==202)
assert(p:GetPocketActive()==13 and p:CanShoot() and p:GetAchievementID()==14)
assert(p:GetBirthrightDescription()=="birthright")
assert(p:GetPortraitPath()=='portrait.png' and p:GetExtraPortraitPath()=='extra.png')
assert(p:GetNameImagePath()=='name.png');
local baby=EntityConfig.GetBaby(9);assert(baby and baby:GetID()==9)
assert(baby:GetName()=='Baby B' and baby:GetSpritesheetPath()=='gfx/b.png')
assert(baby:GetAchievementID()==6 and EntityConfig.GetBaby(99)==nil)
assert(type(p:GetModdedMenuBackgroundSprite())=='userdata')
assert(type(p:GetModdedMenuPortraitSprite())=='userdata')
assert(type(p:GetModdedGameOverSprite())=='userdata')
assert(type(p:GetModdedCoopMenuSprite())=='userdata')
assert(type(p:GetModdedControlsSprite())=='userdata')
assert(EntityConfig.GetMaxPlayerType()==0)
assert(not p:IsHidden() and not p:IsTainted())
change(6);assert(p:IsHidden() and not p:IsTainted())
change(7);assert(not p:IsHidden() and p:IsTainted())
change(8);assert(p:IsHidden() and not p:IsTainted())
change(9);assert(not p:IsHidden() and p:IsTainted())
change(10);assert(not p:IsHidden() and not p:IsTainted())
change(13);assert(p:IsTainted());change(14);assert(not p:IsTainted())
change(11);assert(not pcall(EntityConfig.GetMaxPlayerType))
change(12);assert(EntityConfig.GetMaxPlayerType()==-1)
assert(EntityConfig.GetPlayer(-1)==nil)
assert(not pcall(EntityConfig.GetEntity,{}));assert(not pcall(EntityConfig.GetPlayer,{}))
assert(not pcall(e.GetStageHP,p));assert(not pcall(p.GetPortraitPath,e))
change(1);assert(e:GetStageHP()==7.25 and p:GetExtraPortraitPath()=='extra-new.png')
change(2);assert(not pcall(e.GetStageHP,e));assert(not pcall(p.GetPortraitPath,p))
change(3);assert(e:GetStageHP()==7.25)
change(24)
assert(EntityConfig.GetPlayer(0):GetTaintedCounterpart():GetPlayerType()==21)
assert(EntityConfig.GetPlayer(12):GetTaintedCounterpart():GetPlayerType()==24)
assert(EntityConfig.GetPlayer(24):GetTaintedCounterpart():GetPlayerType()==3)
assert(EntityConfig.GetPlayer(39):GetTaintedCounterpart():GetPlayerType()==19)
assert(EntityConfig.GetPlayer(41):GetTaintedCounterpart():GetPlayerType()==42)
assert(EntityConfig.GetPlayer(42):GetTaintedCounterpart():GetPlayerType()==41)
assert(EntityConfig.GetPlayer(43):GetTaintedCounterpart()==nil)
assert(EntityConfig.GetPlayer(44):GetTaintedCounterpart()==nil)
change(26);assert(EntityConfig.GetPlayer(41):GetTaintedCounterpart()==nil)
change(25)
savedEntity=e;savedPlayer=p
)lua");
 bool tainted=false;
 Run(L,"change(9)");
 assert(RepentogonEntityConfigPlayerTaintedByType(1,&tainted)&&tainted);
 Run(L,"change(10)");
 assert(RepentogonEntityConfigPlayerTaintedByType(1,&tainted)&&!tainted);
 assert(!RepentogonEntityConfigPlayerTaintedByType(999,&tainted));
 const int callsBefore=entityCalls+playerCalls;
 std::thread worker([&]{auto* otherLua=luaL_newstate();
  for(auto fn:{RepentogonEntityConfigGetEntity,RepentogonEntityConfigGetPlayer,
               RepentogonEntityConfigGetMaxPlayerType,RepentogonEntityConfigGetMaxBabyID,
               RepentogonEntityConfigGetBaby,RepentogonEntityConfigEntityGetType,
               RepentogonEntityConfigEntityGetDevolvedEntity,
               RepentogonEntityConfigPlayerGetPlayerType,RepentogonEntityConfigBabyGetID,
               RepentogonEntityConfigPlayerGetName,RepentogonEntityConfigPlayerIsHidden,
               RepentogonEntityConfigPlayerIsTainted}){
   lua_pushcfunction(otherLua,fn);lua_pushinteger(otherLua,20);assert(lua_pcall(otherLua,1,1,0)!=LUA_OK);
   assert(std::strstr(lua_tostring(otherLua,-1),"game thread"));lua_pop(otherLua,1);
  }lua_close(otherLua);
 });worker.join();assert(entityCalls+playerCalls==callsBefore);
 Run(L,"change(5);assert(not pcall(EntityConfig.GetEntity,20));change(4);assert(not pcall(savedPlayer.GetPortraitPath,savedPlayer))");
 SuspendRepentogonEnvironment(L);lua_close(L);EndRepentogonEnvironment(nullptr);
 SetRepentogonEntityConfigNativeTestBindings({});
 const repentogon::NativePort port{NativeReady,NativeInstall};
 repentogon::SetNativePort(&port);
 const auto& defaults=DefaultRepentogonCatalog();
 bool foundEntityConfig=false;
 for(std::size_t i=0;i<defaults.count;++i)
  if(&defaults.At(i)==&kRepentogonEntityConfigBatch){foundEntityConfig=true;break;}
 assert(foundEntityConfig);
 repentogon::SetNativePort(nullptr);
}
'''


class EntityConfigTests(unittest.TestCase):
    def test_record_lookup_fields_strings_and_lifetime(self):
        header = (SOURCE.parent / 'src/interfaces/lua/repentogon_entity_config_api.hpp').read_text()
        for name in ('RepentogonEntityConfigGetMaxPlayerType', 'RepentogonEntityConfigGetMaxBabyID',
                     'RepentogonEntityConfigPlayerIsHidden', 'RepentogonEntityConfigPlayerIsTainted',
                     'kRepentogonEntityConfigBatch'):
            self.assertIn(name, header, 'Reverie character enumeration requires ' + name)
        driver = DRIVER
        driver = driver.replace("@modEntryLayout@", test_support.guard_initializer(
            "repentogon_entity_config_api.cpp", "4e83ddefe1aec2fead06ded8ab9d12744ae01a671f8928619b3e3ebe481af620"))
        driver = driver.replace("@counterpartLayout@", test_support.guard_initializer(
            "repentogon_entity_config_api.cpp", "b31c2b8f1f5f092822022702d07265cf428ebed2b7e107d97605840993c8833c"))
        with tempfile.TemporaryDirectory(prefix='rgon-entity-config-') as folder:
            extra = SOURCE.parent / 'src/interfaces/lua/repentogon_entity_config_api.cpp'
            sources = test_support.layered_lua_runtime_sources
            added = () if extra in sources(SOURCE) else (extra,)
            binary = test_support.build_lua_harness(source_root=SOURCE,workdir=Path(folder),
                                                    harness_source=driver,extra_sources=added)
            result = subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
