"""真实Lua调用生产IndexEntity：方法查找不扫描字段，覆写及继承仍即时生效。"""
from pathlib import Path
import subprocess,tempfile,unittest
from .test_support import lua_harness_objects
ROOT=Path(__file__).resolve().parents[2]
def function(source,name):
 start=source.index(name);brace=source.index('{',start);depth=1;i=brace+1
 while depth:
  depth+=(source[i]=='{')-(source[i]=='}');i+=1
 return source[start:i]
class MethodLookupCostTests(unittest.TestCase):
 def test_production_index_preserves_lookup_and_skips_field_probes(self):
  source=(ROOT/'runtime/src/interfaces/lua/isaac_api.cpp').read_text()
  pre=r'''
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <initializer_list>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "lgc.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
}
unsigned methodTableCalls{};
int CountMethodTableCall(lua_State* L,int index){++methodTableCalls;return lua_gettable(L,index);}
#define lua_gettable CountMethodTableCall
struct EntityHandle {bool valid;void* lifetime;};
namespace isaac::runtime {
bool RetiredEntityPlayerController(void*,std::int32_t*){return false;}
void RememberEntityPlayerController(void*,std::int32_t){}
}
enum class EntityView {Base,Player,Pickup,Projectile,Tear,Laser,Npc,Familiar,Bomb,Knife};
constexpr const char* kEntityMetatable="Entity";
constexpr const char* kEntityTearMetatable="Player";
constexpr const char* kEntityPlayerMetatable="Player";
constexpr const char* kEntityProjectileMetatable="Projectile";
const char* EntityViewMetatable(EntityView v){return v==EntityView::Base?"Entity":v==EntityView::Projectile?"Projectile":"Player";}
EntityHandle* CheckEntityHandle(lua_State* L,int i){return static_cast<EntityHandle*>(lua_touserdata(L,i));}
unsigned validations=0;
std::uintptr_t ValidatedEntity(EntityHandle*h){++validations;return h->valid?1:0;}
std::uintptr_t ValidatedEntityPlayer(EntityHandle*h){return ValidatedEntity(h);}
std::uintptr_t ValidatedTypedEntity(EntityHandle*h,int,int){return ValidatedEntity(h);}
constexpr int kEntityBombVtableOffset=0,kEntityTypeBomb=0,kEntityBombIsFetusOffset=0,kEntityTearVtableOffset=0,kEntityTypeTear=0,kEntityTearScaleOffset=0;
constexpr int kEntityNpcCanShutDoorsOffset=0,kEntityNpcCanShutDoorsMethodOffset=0,kEntityNpcCanShutDoorsExpectedBytes=0;
bool IsNpcFamilyEntity(std::uintptr_t){return false;}
void PushNil(lua_State*L){lua_pushnil(L);}
void PushEntityHandle(lua_State*L,std::uintptr_t,const char*){lua_pushnil(L);}
template<class T>std::uintptr_t EntityMethodByExpectedBytes(std::uintptr_t,const T&){return 0;}
template<class T>bool ReadEngine(std::uintptr_t,T*){return false;}
bool IsFamiliarOrbitField(const char*){return false;}
int PushFamiliarOrbitField(lua_State*,EntityHandle*,const char*){return 0;}
int probes=0,fieldValue=7;bool readable=true;
constexpr int kEntityTypeOffset=16,kEntityVariantOffset=20;
std::atomic<unsigned> g_EntityTypeFieldReads{},g_LastEntityTypeValue{},g_LastEntityVariantValue{};
bool ReadEngine(std::uintptr_t address,std::uint32_t* value){
 if(!readable||(address!=1+kEntityTypeOffset&&address!=1+kEntityVariantOffset))return false;
 *value=fieldValue;return true;
}
int Probe(lua_State*,std::uintptr_t,const char*){++probes;return 0;}
#define TryPushApi400EffectMethod Probe
#define TryPushApi400EntityField Probe
#define TryPushRPlusEntityField Probe
int TryPushExtendedEntityField(lua_State*L,std::uintptr_t,const char*name){
 ++probes;
 if(!std::strcmp(name,"SpawnerEntity")){lua_pushinteger(L,fieldValue);return 1;}
 return 0;
}
#define TryPushApi500EntityField Probe
#define TryPushApi600EntityField Probe
#define TryPushApi600ExtraEntityField Probe
#define TryPushApi600PlayerField Probe
bool PushEntityField(lua_State*L,std::uintptr_t,const char*k,bool){++probes;if(readable&&(!std::strcmp(k,"HitPoints")||!std::strcmp(k,"ControllerIndex")||!std::strcmp(k,"FrameCount")||!std::strcmp(k,"InitSeed")||!std::strcmp(k,"Size")||!std::strcmp(k,"Position")||!std::strcmp(k,"Velocity")||!std::strcmp(k,"Type")||!std::strcmp(k,"Variant")||!std::strcmp(k,"SubType"))){lua_pushinteger(L,fieldValue);return true;}return false;}
bool PushEntityPickupField(lua_State*,std::uintptr_t,const char*){++probes;return false;}
bool PushEntityProjectileField(lua_State*,std::uintptr_t,const char*){++probes;return false;}
bool PushEntityNpcField(lua_State*,std::uintptr_t,const char*){++probes;return false;}
std::atomic<unsigned long long>g_EntityStringFieldReads{},g_LastEntityStringFieldHead{};
int EntityIndex(lua_State*);
int EntityPlayerIndex(lua_State*);
int EntityTearIndex(lua_State*);
int EntityProjectileIndex(lua_State*);
unsigned indexCalls{};
void countHook(lua_State*,lua_Debug*){}
'''
  body='\n'.join(function(source, name) for name in (
   'TString** EntityLookupKeys(', 'bool PushMethodFromMetatable(', 'bool PushMethodFrom(',
   'int EntityRegistryKey(', 'const TValue* LookupEntityMethod(', 'int ResolveEntityIndex(',
   'int IndexEntity(', 'int EntityIndex(lua_State* state) {', 'int EntityToNpc(lua_State* state) {'))
  body+=r'''
int EntityPlayerIndex(lua_State*L){++indexCalls;return IndexEntity(L,EntityView::Player);}
int EntityTearIndex(lua_State*L){++indexCalls;return IndexEntity(L,EntityView::Tear);}
int EntityProjectileIndex(lua_State*L){++indexCalls;return IndexEntity(L,EntityView::Projectile);}
'''
  main=r'''
int main(){auto*L=luaL_newstate();luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);
 for(const char*n:{"Entity","Player"}){luaL_newmetatable(L,n);lua_pushcfunction(L,!std::strcmp(n,"Entity")?EntityIndex:EntityPlayerIndex);lua_setfield(L,-2,"__index");lua_newtable(L);lua_setfield(L,-2,"__methods");lua_setglobal(L,!std::strcmp(n,"Entity")?"base":"sub");}
 auto*h=static_cast<EntityHandle*>(lua_newuserdata(L,sizeof(EntityHandle)));h->valid=true;luaL_getmetatable(L,"Player");lua_setmetatable(L,-2);lua_setglobal(L,"p");
 auto*b=static_cast<EntityHandle*>(lua_newuserdata(L,sizeof(EntityHandle)));b->valid=true;luaL_getmetatable(L,"Entity");lua_setmetatable(L,-2);lua_setglobal(L,"e");
 luaL_newmetatable(L,"Projectile");lua_pushcfunction(L,EntityProjectileIndex);lua_setfield(L,-2,"__index");lua_newtable(L);lua_setfield(L,-2,"__methods");lua_setglobal(L,"bullet");
 auto*q=static_cast<EntityHandle*>(lua_newuserdata(L,sizeof(EntityHandle)));q->valid=true;luaL_getmetatable(L,"Projectile");lua_setmetatable(L,-2);lua_setglobal(L,"shot");
 lua_pushcfunction(L,EntityToNpc);lua_setglobal(L,"productionToNPC");
 EntityLookupKeys(L);
#if !EXL_DIAGNOSTIC_PROBES
 G(L)->isaacEntityIndex=ResolveEntityIndex;
#endif
 lua_pushcfunction(L,EntityTearIndex);lua_setglobal(L,"tearIndex");
 if(luaL_dostring(L,R"lua(
 base.__methods.GetData=function(self)return self end
 assert(p:GetData()==p)
 playerIndex=sub.__index
 sub.__index=tearIndex
 assert(p:GetData()==p)
 sub.__methods.GetData=false;assert(p.GetData==false)
 sub.__methods.GetData=nil;collectgarbage('collect')
 base.__methods.GetData=function()return 42 end
 assert(p:GetData()==42)
 assert(shot:GetData()==42)
 bullet.__methods.GetData=false;assert(shot.GetData==false)
 bullet.__methods={GetData=function(self)return self end}
 assert(shot:GetData()==shot)
 bullet.__methods={};collectgarbage('collect');assert(shot:GetData()==42)
 )lua"))return 42;
#if !EXL_DIAGNOSTIC_PROBES
 if(indexCalls){std::fprintf(stderr,"plain lookup entered C __index %u times",indexCalls);return 43;}
#endif
 indexCalls=0;lua_sethook(L,countHook,LUA_MASKCALL,0);
 if(luaL_dostring(L,"assert(p:GetData()==42 and shot:GetData()==42)")||indexCalls!=2)return 44;
 lua_sethook(L,nullptr,0,0);
 if(luaL_dostring(L,"sub.__index=playerIndex;base.__methods.GetData=nil"))return 45;
 indexCalls=0;
 if(luaL_dostring(L,"assert(shot.Type==7 and shot.Variant==7)"))return 52;
 fieldValue=26;
 if(luaL_dostring(L,"assert(shot.Variant==26)"))return 53;
#if !EXL_DIAGNOSTIC_PROBES
 if(indexCalls||g_LastEntityVariantValue!=26||g_EntityTypeFieldReads!=1)return 54;
#endif
 q->valid=false;
 if(luaL_dostring(L,"bullet.__methods.Variant=81;assert(shot.Variant==81);bullet.__methods.Variant=nil"))return 55;
 q->valid=true;
 if(luaL_dostring(L,R"lua(
 local idx=bullet.__index
 bullet.__index=function(o,k) return k=='Variant' and 99 or idx(o,k) end
 assert(shot.Variant==99)
 bullet.__index=idx
 )lua"))return 56;
 lua_sethook(L,countHook,LUA_MASKCALL,0);indexCalls=0;
 if(luaL_dostring(L,"assert(shot.Variant==26)")||indexCalls!=1)return 57;
 lua_sethook(L,nullptr,0,0);
 fieldValue=7;validations=0;probes=0;methodTableCalls=0;g_EntityTypeFieldReads=0;
 const char*script=R"lua(
 for _,k in ipairs({'GetData','ToPlayer','IsVulnerableEnemy','IsActiveEnemy','IsFrame'})do
  base.__methods[k]=function()return 10 end;assert(e[k](e)==10)
  base.__methods[k]=false;assert(e[k]==false)
  base.__methods[k]=nil;assert(e[k]==nil)
 end
 for _,k in ipairs({'GetActiveItem','GetCollectibleRNG','GetName','GetMainTwin','GetCollectibleNum','AreControlsEnabled','IsSubPlayer','IsCoopGhost','HasCurseMistEffect','GetPlayerType','GetData','ToPlayer','GetEffects','HasCollectible','GetSprite','IsDead','HasTrinket','ToNPC','ToPickup','ToEffect','ToFamiliar','ToTear','ToLaser','ToProjectile','ToBomb','ToKnife'})do
  base.__methods[k]=function()return 10 end
  assert(p[k](p)==10)
  sub.__methods[k]=function()return 20 end;assert(p[k](p)==20)
  sub.__methods[k]=false;assert(p[k]==false)
  sub.__methods[k]=nil;base.__methods[k]=function()return 30 end;assert(p[k](p)==30)
  base.__methods[k]=nil;assert(p[k]==nil)
 end
 )lua";
 if(luaL_loadstring(L,script)||lua_pcall(L,0,0,0)){std::fprintf(stderr,"%s",lua_tostring(L,-1));return 2;}
 if(probes){std::fprintf(stderr,"method-only lookup entered field probes %d times",probes);return 1;}
 if(validations){std::fprintf(stderr,"method-only lookup performed %u unused native validations",validations);return 10;}
 if(methodTableCalls){std::fprintf(stderr,"plain method lookup used %u generic Lua lookups",methodTableCalls);return 21;}
 probes=0;
 if(luaL_dostring(L,R"lua(
 originalIndex=base.__index
 local override={TakeDamage=false}
 base.__index=function(o,k) return override[k] or originalIndex(o,k) end
 assert(e.Type==7)
 override.Type=42;assert(e.Type==42);override.Type=nil
 )lua"))return 46;
 fieldValue=19;
 if(luaL_dostring(L,"assert(e.Type==19)"))return 47;
 if(probes || g_EntityTypeFieldReads!=2 || g_LastEntityTypeValue!=19)return 48;
 lua_sethook(L,countHook,LUA_MASKCALL,0);
 if(luaL_dostring(L,"assert(e.Type==19)"))return 49;
 lua_sethook(L,nullptr,0,0);
 if(luaL_dostring(L,"base.__methods.Type=37"))return 50;
 b->valid=false;
 if(luaL_dostring(L,"assert(e.Type==37)"))return 51;
 b->valid=true;readable=false;
 if(luaL_dostring(L,"assert(e.Type==37);base.__index=originalIndex;originalIndex=nil"))return 52;
 readable=true;fieldValue=7;
 if(luaL_loadstring(L,"assert(p.HitPoints==7);base.__index=function(o,k)return (k=='GetData' or k=='ToNPC') and 99 or nil end;assert(p.GetData==99 and p.ToNPC==99)")||lua_pcall(L,0,0,0)){std::fprintf(stderr,"%s",lua_tostring(L,-1));return 3;}
 fieldValue=8;if(luaL_loadstring(L,"assert(p.HitPoints==8)")||lua_pcall(L,0,0,0))return 4;
 h->valid=false;probes=0;if(luaL_loadstring(L,"assert(p.HitPoints==nil);assert(p.GetData==99 and p.ToNPC==99)")||lua_pcall(L,0,0,0)||probes)return 5;
 lua_getglobal(L,"base");lua_pushcfunction(L,EntityIndex);lua_setfield(L,-2,"__index");lua_pop(L,1);
 h->valid=true;probes=0;
 if(luaL_dostring(L,"assert(e.FrameCount==8 and e.InitSeed==8)")||probes!=2)return 40;
 probes=0;
 if(luaL_dostring(L,"base.__methods.Type=123;assert(p.Type==8 and p.Variant==8 and p.SubType==8)"))return 6;
 const int expectedProbes=EXL_DIAGNOSTIC_PROBES?3:1;
 if(probes!=expectedProbes){std::fprintf(stderr,"identity fields entered %d probes instead of %d",probes,expectedProbes);return 7;}
 probes=0;
 if(luaL_dostring(L,"assert(p.ControllerIndex==8 and p.FrameCount==8 and p.Position==8 and p.Velocity==8)"))return 15;
 if(probes!=4){std::fprintf(stderr,"player fields entered %d probes instead of 4",probes);return 16;}
 lua_pushcfunction(L,[](lua_State* state){return IndexEntity(state,EntityView::Projectile);});
 lua_setglobal(L,"projectile");probes=0;
 if(luaL_dostring(L,"assert(projectile(shot,'Position')==8 and projectile(shot,'Velocity')==8 and projectile(shot,'Size')==8)"))return 30;
 if(luaL_dostring(L,"assert(shot.FrameCount==8)")||probes!=4)return 31;
 lua_pushcfunction(L,[](lua_State* state){return IndexEntity(state,EntityView::Tear);});
 lua_setglobal(L,"tear");probes=0;
 if(luaL_dostring(L,"assert(tear(p,'FrameCount')==8 and tear(p,'Velocity')==8 and tear(p,'Position')==8)"))return 33;
 if(probes!=3){std::fprintf(stderr,"tear field probes: %d",probes);return 34;}
 probes=0;
 if(luaL_dostring(L,"assert(tear(p,'SpawnerEntity')==8)")||probes!=1)return 38;
 probes=0;validations=0;
 if(luaL_dostring(L,R"lua(
 base.__methods.GetData=11
 assert(tear(p,'GetData')==11)
 sub.__methods.GetData=false;assert(tear(p,'GetData')==false)
 sub.__methods.GetData=nil;collectgarbage('collect')
 base.__methods.GetData=12;assert(tear(p,'GetData')==12)
 local saved=base.__index
 base.__index=function(o,k) assert(o==p);return k end
 assert(tear(p,'GetData')=='GetData')
 base.__index=saved;base.__methods.GetData=nil
 assert(tear(p,'HasTearFlags')==nil)
 )lua"))return 35;
 if(probes||validations)return 36;
 h->valid=false;probes=0;
 if(luaL_dostring(L,"assert(tear(p,'FrameCount')==nil and tear(p,'Velocity')==nil)")||probes)return 37;
 q->valid=false;
 if(luaL_dostring(L,"assert(projectile(shot,'Position')==nil and projectile(shot,'Size')==nil)")||probes)return 32;
 h->valid=true;
 readable=false;
 if(luaL_dostring(L,"assert(p.Type==123);assert(p.Variant==nil)"))return 8;
 h->valid=false;
 if(luaL_dostring(L,"assert(p.Type==123)"))return 9;
 // A stale receiver can still retrieve a method; its production body validates
 // at execution and refuses to turn the retired identity into an NPC.
 probes=0;validations=0;
 if(luaL_dostring(L,"base.__methods.ToNPC=productionToNPC;assert(p.ToNPC==productionToNPC)"))return 11;
 if(probes||validations)return 12;
 if(luaL_dostring(L,"assert(p:ToNPC()==nil)"))return 13;
 if(probes||validations!=1)return 14;
 const char* fallback=R"lua(
 local keys={}
 setmetatable(sub.__methods,{__index=function(_,k) keys[#keys+1]=k;return k=='GetData' and 123 or nil end})
 assert(p['GetData\0suffix']==123 and keys[1]=='GetData')
 local f=sub.__index
 assert(not pcall(f,{},'GetData'))
 assert(f(p,'GetData','extra')==123)
 sub.__methods.GetData=false
 assert(p.GetData==false and #keys==2)
 sub.__methods.GetData=nil
 )lua";
 if(luaL_dostring(L,fallback))return 17;
 if(methodTableCalls!=1)return 22;
 if(luaL_dostring(L,R"lua(
 local hits=0
 setmetatable(base.__methods,{__index=function(_,k) hits=hits+1;return k=='IsFrame' and 456 or nil end})
 assert(e.IsFrame==456 and e.IsActiveEnemy==nil and hits==2)
 setmetatable(base.__methods,nil)
 )lua"))return 41;
 g_EntityStringFieldReads=0;g_LastEntityStringFieldHead=0;
 if(luaL_dostring(L,"assert(p.GetData==123)"))return 18;
#if EXL_DIAGNOSTIC_PROBES
 if(g_EntityStringFieldReads!=1||g_LastEntityStringFieldHead!=0x61746144746547ULL){
  std::fprintf(stderr,"diagnostic lookup did not record the key");return 19;
 }
#else
 if(g_EntityStringFieldReads||g_LastEntityStringFieldHead){
  std::fprintf(stderr,"production lookup updated diagnostic counters");return 20;
 }
#endif
 lua_close(L);return 0;}
'''
  with tempfile.TemporaryDirectory()as tmp:
   work=Path(tmp);objects=lua_harness_objects(ROOT/'runtime/source',work)
   (work/'host.cpp').write_text(pre+body+main)
   for diagnostics in (0,1):
    with self.subTest(diagnostics=diagnostics):
     r=subprocess.run(['c++','-std=c++17',f'-DEXL_DIAGNOSTIC_PROBES={diagnostics}','-I'+str(ROOT/'runtime/source/third_party/lua-5.3.3/src'),str(work/'host.cpp'),*[str(p)for p in objects],'-o',str(work/'host')],capture_output=True,text=True)
     self.assertEqual(r.returncode,0,r.stdout+r.stderr)
     r=subprocess.run([str(work/'host')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
