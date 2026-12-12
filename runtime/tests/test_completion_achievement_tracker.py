"""Real XML -> completion producers -> the shared custom achievement owner."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_support
from .test_repentogon_in_game import PREFIX

SOURCE=Path(__file__).resolve().parents[1]/'source'
DRIVER=PREFIX+r'''
#include "interfaces/lua/repentogon_persistent_api.hpp"
#include "interfaces/lua/repentogon_menu_world_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "application/callback/extended_callback_runtime.hpp"
#include "program/xml_data_store.hpp"
#include <array>
#include <map>
#include <string>
#include <vector>
static std::vector<unsigned char> moduleBytes,managerSlot,manager;
static lua_State* vm;
struct TrackerFiles:ISaveFilePort {
 unsigned slot=1,writes{};bool enabled=true,fail=false;
 std::map<std::string,std::string> data;
 Status GetSaveSlot(unsigned* out) noexcept override{*out=slot;return Status::Ok();}
 Status GetSize(std::string_view key,std::size_t* out) noexcept override{
  const auto i=data.find(std::string(key));if(i==data.end())return Status{StatusCode::NotFound};
  *out=i->second.size();return Status::Ok();
 }
 Status Read(std::string_view key,char* out,std::size_t cap,std::size_t* size) noexcept override{
  std::string value;
  if(key=="isaac-repentogon-state.txt")value=enabled?"isaac-repentogon 1\nenabled 1\n":"isaac-repentogon 1\nenabled 0\n";
  else {const auto i=data.find(std::string(key));if(i==data.end())return Status{StatusCode::NotFound};value=i->second;}
  *size=value.size();if(*size>cap)return Status{StatusCode::CapacityExceeded};std::memcpy(out,value.data(),*size);return Status::Ok();
 }
 Status Write(std::string_view key,std::string_view value) noexcept override{
  if(fail)return Status{StatusCode::IoFailure};++writes;data[std::string(key)]=value;return Status::Ok();
 }
 Status Remove(std::string_view key) noexcept override{data.erase(std::string(key));return Status::Ok();}
 Status Exists(const char*,bool*) noexcept override{return Status{StatusCode::Unsupported};}
};
static void Run(const char* text){
 if(luaL_dostring(vm,text)!=LUA_OK){std::fprintf(stderr,"%s\n",lua_tostring(vm,-1));assert(false);}
 assert(!LuaRuntime::TakeCallbackError());
}
static std::int32_t Counter(std::int32_t mark,std::int32_t player){return 100+mark+player;}
static void RawIncrease(void* object,int event,int delta){
 auto* bytes=static_cast<unsigned char*>(object);if(bytes[1])return;
 std::int32_t value{};std::memcpy(&value,bytes+0x2a8+event*4,4);value+=delta;
 std::memcpy(bytes+0x2a8+event*4,&value,4);
}
// NATIVE_PRODUCER
static void Increase(void* object,int event,int delta){RawIncrease(object,event,delta);}
static void Extensions(lua_State* L) noexcept {vm=L;}
static void Init(){const char* script="return true";assert(LuaRuntime::InitializeFromBuffer(script,std::strlen(script),"@tracker-fixture.lua")==LuaRuntime::LuaInitResult::Success);}
static void Xml(){
 using namespace xml_data;
 const char* base="<players><player id='0' name='Isaac'/><player id='1' name='Magdalene'/></players>";
 assert(IngestXmlDataFile(XmlDataFileKind::Players,"base",false,base,std::strlen(base)));
 const char* hero="<players><player name='Hero'/></players>";
 assert(IngestXmlDataFile(XmlDataFileKind::Players,"A",true,hero,std::strlen(hero)));
 const char* achievements=R"xml(<achievements>
 <achievement name='Counted' hidden='true'><condition conditiontype='completionmark' conditionvalue='ISAAC' conditioncharacter='Hero' count='2'/></achievement>
 <achievement name='Chain' hidden='true'><condition conditiontype='achievement' conditionvalue='Counted'/></achievement>
 <achievement name='Both' hidden='true'><condition conditiontype='completionmark' conditionvalue='SATAN'/><condition conditiontype='completionmark' conditionvalue='MOTHER'/></achievement>
 <achievement name='Native' hidden='true'><condition conditiontype='completionmark' conditionvalue='ISAAC' conditioncharacter='Isaac' count='2'/></achievement>
 <achievement name='Wild' hidden='true'><condition conditiontype='completionmark' conditionvalue='BEAST' count='2'/></achievement>
 <achievement name='Same' hidden='true'><condition conditiontype='completionmark' conditionvalue='BOSS_RUSH' count='2'/></achievement>
 <achievement name='CombinedChain' hidden='true'><condition conditiontype='achievement' conditionvalue='Counted,Both'/></achievement>
 <achievement name='Manual' hidden='true'/>
 <achievement name='FromManual' hidden='true'><condition conditiontype='achievement' conditionvalue='Manual'/></achievement>
 </achievements>)xml";
 assert(IngestXmlDataFile(XmlDataFileKind::Achievements,"A",true,achievements,std::strlen(achievements)));
 const char* other="<achievements><achievement name='Same' hidden='true'><condition conditiontype='completionmark' conditionvalue='BOSS_RUSH'/></achievement></achievements>";
 assert(IngestXmlDataFile(XmlDataFileKind::Achievements,"B",true,other,std::strlen(other)));
}
int main(int argc,char**){
 moduleBytes.resize(kGameManagerGlobalSlotOffset+8);managerSlot.resize(8);manager.resize(0x37000);
 const auto slot=reinterpret_cast<std::uintptr_t>(managerSlot.data()),owner=reinterpret_cast<std::uintptr_t>(manager.data());
 std::memcpy(moduleBytes.data()+kGameManagerGlobalSlotOffset,&slot,8);std::memcpy(managerSlot.data(),&owner,8);
 LuaRuntime::SetEngineModuleBase(reinterpret_cast<std::uintptr_t>(moduleBytes.data()));
 TrackerFiles files;files.enabled=argc==1;SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();
 const repentogon::NativePort native{Ready,Ready};repentogon::SetNativePort(&native);
 SetRepentogonMenuWorldNativeTestBindings({nullptr,nullptr,Counter,Increase});
 LuaRuntime::SetRuntimeExtensionInstaller(Extensions);Xml();
 Init();assert(vm);
 if(argc>1){
  Run("assert(REPENTOGON==nil and Isaac.SetCompletionMark==nil)");
  const auto before=files.writes;RepentogonTrackCompletionMark(nullptr,1,41);
  assert(files.writes==before&&files.data.empty());
  assert(LuaRuntime::ShutdownForModReload());return 0;
 }
 Run(R"lua(
 p=Isaac.GetPersistentGameData();events={};veto=false
 local mod=RegisterMod('completion tracker fixture',1)
 mod:AddCallback(1047,function(_,mark,player) events[#events+1]='pre'..mark;if veto then return false end end)
 mod:AddCallback(1048,function(_,mark,player) events[#events+1]='post'..mark end)
 mod:AddCallback(1476,function(_,id) assert(p:Unlocked(id));events[#events+1]='unlock'..id end)
 assert(Isaac.GetAchievementIdByName('Counted')==641)
 Isaac.SetCompletionMark(41,1,1);assert(not p:Unlocked(641) and table.concat(events,',')=='pre1,post1')
 events={};veto=true;Isaac.SetCompletionMark(41,1,2)
 assert(not p:Unlocked(641) and table.concat(events,',')=='pre1');veto=false
 events={};Isaac.SetCompletionMark(41,1,1)
 assert(p:Unlocked(641) and p:Unlocked(642))
 assert(table.concat(events,',')=='pre1,unlock642,unlock641,post1',table.concat(events,','))
 assert(not p:TryUnlock(641))
 events={};Isaac.SetCompletionMark(41,2,1);assert(not p:Unlocked(643))
 assert(not p:Unlocked(644)) -- Hero does not satisfy conditioncharacter=Isaac.
 events={};Isaac.SetCompletionMark(41,3,1)
 assert(not p:Unlocked(646) and p:Unlocked(650)) -- same name, separate source identity.
 Isaac.SetCompletionMark(41,3,1);assert(p:Unlocked(646))
 assert(p:TryUnlock(648) and p:Unlocked(649));assert(not p:TryUnlock(648))
 )lua");
 assert(files.data.count("repentogon-achievement-trackers-1.dat"));
 assert(LuaRuntime::ShutdownForModReload());
 // Recreate the real VM, reusing persisted partial composite/count progress.
 Init();
 Run(R"lua(
 local p=Isaac.GetPersistentGameData()
 assert(p:Unlocked(641) and not p:Unlocked(643))
 local seen={};local mod=RegisterMod('reload tracker fixture',1)
 mod:AddCallback(1476,function(_,id)seen[#seen+1]=id end)
 Isaac.SetCompletionMark(41,13,1)
 assert(p:Unlocked(643) and p:Unlocked(647))
 assert(table.concat(seen,',')=='647,643',table.concat(seen,','))
 )lua");
 files.slot=2;Run("local p=Isaac.GetPersistentGameData();assert(not p:Unlocked(641));Isaac.SetCompletionMark(41,1,1);assert(not p:Unlocked(641))");
 files.slot=1;Run("assert(Isaac.GetPersistentGameData():Unlocked(641))");
 files.slot=3;manager[0x18+1]=1;Run("Isaac.SetCompletionMark(41,14,1);assert(not Isaac.GetPersistentGameData():Unlocked(645))");
 manager[0x18+1]=0;Run("Isaac.SetCompletionMark(41,14,1);assert(not Isaac.GetPersistentGameData():Unlocked(645));Isaac.SetCompletionMark(41,14,1);assert(Isaac.GetPersistentGameData():Unlocked(645))");
 // NATIVE_CASES
 const auto before=files.writes;g_ExtendedCallbackDelivery=false;
 RepentogonTrackCompletionMark(nullptr,1,41);assert(files.writes==before);
 g_ExtendedCallbackDelivery=true;SuspendRepentogonEnvironment(vm);
 RepentogonTrackCompletionMark(nullptr,1,41);assert(files.writes==before);
 assert(LuaRuntime::ShutdownForModReload());SetSessionSaveFilePort(nullptr);
}
'''


class CompletionAchievementTrackerTests(unittest.TestCase):
    def test_childless_root_uses_pinned_init_achievs_final_attributes(self):
        driver=DRIVER[:DRIVER.index('int main(int argc,char**)')]+r'''
int main(){
 moduleBytes.resize(kGameManagerGlobalSlotOffset+8);managerSlot.resize(8);manager.resize(0x37000);
 const auto slot=reinterpret_cast<std::uintptr_t>(managerSlot.data()),owner=reinterpret_cast<std::uintptr_t>(manager.data());
 std::memcpy(moduleBytes.data()+kGameManagerGlobalSlotOffset,&slot,8);std::memcpy(managerSlot.data(),&owner,8);
 LuaRuntime::SetEngineModuleBase(reinterpret_cast<std::uintptr_t>(moduleBytes.data()));
 TrackerFiles files;SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();
 const repentogon::NativePort native{Ready,Ready};repentogon::SetNativePort(&native);
 SetRepentogonMenuWorldNativeTestBindings({nullptr,nullptr,Counter,Increase});
 LuaRuntime::SetRuntimeExtensionInstaller(Extensions);Xml();
 using namespace xml_data;
 const char* players="<players><player name='Other'/></players>";
 assert(IngestXmlDataFile(XmlDataFileKind::Players,"roots",true,players,std::strlen(players)));
 const auto* otherPlayer=FindEntryByOrder(XmlNodeType::Player,static_cast<int>(CountEntries(XmlNodeType::Player)));
 assert(otherPlayer && otherPlayer->FindAttribute("name") && otherPlayer->FindAttribute("name")->value=="Other");
 const auto otherPlayerId=otherPlayer->id;assert(otherPlayerId>=kFirstCustomPlayerId && otherPlayerId!=41);
 const char* roots=R"xml(<achievements>
 <achievement name='RootMark' hidden='true' conditiontype='completionmark' conditionvalue='ISAAC' conditioncharacter='Hero' count='2'/>
 <achievement name='RootUnknown' hidden='true' conditiontype='completionmark' conditionvalue='unknown'/>
 <achievement name='RootEmpty' hidden='true' conditiontype='completionmark'/>
 <achievement name='RootAchievement' hidden='true' conditiontype='achievement' conditionvalue='Manual'/>
 <achievement name='RootNoType' hidden='true' conditionvalue='ISAAC'/>
 <achievement name='ChildMark' hidden='true' conditiontype='completionmark' conditionvalue='BEAST'><condition conditiontype='completionmark' conditionvalue='ISAAC' conditioncharacter='Hero' count='2'/></achievement>
 <achievement name='ChildUnknown' hidden='true'><condition conditiontype='completionmark' conditionvalue='unknown'/></achievement>
 </achievements>)xml";
 assert(IngestXmlDataFile(XmlDataFileKind::Achievements,"roots",true,roots,std::strlen(roots)));
 Init();assert(vm);
 lua_pushinteger(vm,otherPlayerId);lua_setglobal(vm,"otherPlayer");
 Run(R"lua(
 local p=Isaac.GetPersistentGameData()
 local root=Isaac.GetAchievementIdByName('RootMark')
 local unknown=Isaac.GetAchievementIdByName('RootUnknown')
 local empty=Isaac.GetAchievementIdByName('RootEmpty')
 local dependency=Isaac.GetAchievementIdByName('RootAchievement')
 local inert=Isaac.GetAchievementIdByName('RootNoType')
 local child=Isaac.GetAchievementIdByName('ChildMark')
 local childUnknown=Isaac.GetAchievementIdByName('ChildUnknown')
 Isaac.SetCompletionMark(41,1,1);Isaac.SetCompletionMark(41,1,1)
 assert(not p:Unlocked(root),'childless root must discard direct ISAAC conditionvalue')
 assert(p:Unlocked(child),'condition children must retain ISAAC/count/character')
 assert(p:TryUnlock(Isaac.GetAchievementIdByName('Manual')))
 assert(not p:Unlocked(dependency),'childless achievement must discard direct dependency')
 Isaac.SetCompletionMark(otherPlayer,0,1);Isaac.SetCompletionMark(otherPlayer,0,1)
 assert(not p:Unlocked(root),'root character filter must survive normalization')
 assert(p:Unlocked(unknown) and p:Unlocked(empty),'empty root completionmark defaults to mark zero')
 assert(p:Unlocked(childUnknown),'PC reverse map defaults unknown child mark to zero')
 Isaac.SetCompletionMark(41,0,1)
 assert(not p:Unlocked(root),'root count must survive normalization')
 Isaac.SetCompletionMark(41,0,1)
 assert(p:Unlocked(root),'childless completionmark must listen to mark zero')
 assert(not p:Unlocked(inert) and not p:Unlocked(dependency))
 )lua");
 assert(LuaRuntime::ShutdownForModReload());SetSessionSaveFilePort(nullptr);
}
'''
        with tempfile.TemporaryDirectory(prefix='completion-root-parity-') as folder:
            binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(folder),harness_source=driver)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_actual_public_producers_xml_chains_persistence_and_off(self):
        with tempfile.TemporaryDirectory(prefix='completion-achievements-') as folder:
            binary=test_support.build_lua_harness(source_root=SOURCE,workdir=Path(folder),harness_source=DRIVER)
            for args in ([],['off']):
                result=subprocess.run([str(binary),*args],capture_output=True,text=True)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
