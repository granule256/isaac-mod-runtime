"""Completion APIs and native transactions share the profile/slot owner."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from . import test_support
from . import test_repentogon_menu_world_api as fixture

SUPPORT = r'''
#include "program/xml_data_store.hpp"
#include <map>
struct CompletionFiles : ISaveFilePort {
    unsigned slot=1, reads{}, writes{};
    bool fail=false;
    std::map<std::string,std::string> data;
    explicit CompletionFiles(bool) {}
    Status GetSaveSlot(unsigned* out) noexcept override {*out=slot;return Status::Ok();}
    Status GetSize(std::string_view key,std::size_t* size) noexcept override {
        auto it=data.find(std::string(key));
        if(it==data.end())return Status{StatusCode::NotFound};
        *size=it->second.size();return Status::Ok();
    }
    Status Read(std::string_view key,char* out,std::size_t cap,std::size_t* size) noexcept override {
        if(key.substr(0,15)!="completionmarks"){
            const char* config="isaac-repentogon 1\nenabled 1\n";
            *size=std::strlen(config);assert(*size<=cap);std::memcpy(out,config,*size);return Status::Ok();
        }
        ++reads;auto it=data.find(std::string(key));
        if(it==data.end())return Status{StatusCode::NotFound};
        *size=it->second.size();if(*size>cap)return Status{StatusCode::CapacityExceeded};
        std::memcpy(out,it->second.data(),*size);return Status::Ok();
    }
    Status Write(std::string_view key,std::string_view bytes) noexcept override {
        ++writes;if(fail)return Status{StatusCode::IoFailure};
        data[std::string(key)]=bytes;return Status::Ok();
    }
    Status Remove(std::string_view key) noexcept override {data.erase(std::string(key));return Status::Ok();}
    Status Exists(const char*,bool*) noexcept override {return Status{StatusCode::Unsupported};}
};
static bool Veto(void*,unsigned) noexcept {return true;}
static completion_marks::Decision Deny(void*,unsigned,int,int) noexcept {return {false,true,false};}
static unsigned nameCalls{}, incrementCalls{};
static void Increment(void* pgd,int event,int delta) {
    assert(completion_marks::g_NativeCompletionContext.mark==11);
    ++incrementCalls;auto* at=static_cast<unsigned char*>(pgd)+0x2a8+event*4;
    std::int32_t value{};std::memcpy(&value,at,4);value+=delta;std::memcpy(at,&value,4);
}
static const char* PlayerName(void*,const char* category,int language,const char* key,bool* failed) {
    if (!std::strcmp(category,"Items")) {
        assert(language==13 && !std::strcmp(key,"TEST"));
        *failed=false;return "Translated";
    }
    assert(std::strcmp(category,"Players")==0 && std::strcmp(key,"RAW")==0);
    ++nameCalls;*failed=language!=13;return language==13?"OtherLanguage":nullptr;
}
static bool Translate(void*,const char*,const char*,char* out,std::size_t,std::size_t* size) noexcept {
    const char name[]="Localized";*size=sizeof(name)-1;std::memcpy(out,name,*size);return true;
}
static void Players(bool reorder=false) {
    using namespace xml_data;
    ResetXmlDataStore();
    if(reorder) {
        const char* first="<players><player name='Another'/></players>";
        assert(IngestXmlDataFile(XmlDataFileKind::Players,"other",true,first,std::strlen(first)));
    }
    const char* xml=R"xml(<players><player name="Hero"/><player name="Alias" completionparent="Hero"/>
      <player name="HeroT" bskinparent="Hero"/><player name="#RAW"/>
      <player name="Quote &quot; Slash &#92; 星"/></players>)xml";
    assert(IngestXmlDataFile(XmlDataFileKind::Players,"owner",true,xml,std::strlen(xml),{nullptr,Translate}));
}
'''

ROUNDTRIP = r'''
    using namespace isaac::runtime;
    using namespace completion_marks;
    SetRepentogonMenuWorldNativeTestBindings({RenderingBossIntro,StartBossIntro,CompletionCounterId,Increment,PlayerName});
    std::array<std::uint8_t,15> saved{};bool tainted{};
    assert(files.data.count("completionmarks1.json")==1);
    assert(files.data.at("completionmarks1.json").find("owner-Hero")!=std::string::npos);
    ResetRepentogonCustomCompletionMarks();
    assert(RepentogonGetCustomCompletionMarks(42,&saved,&tainted) && saved[0]==2 && !tainted);
    const auto reads=files.reads;
    for(int i=0;i<100;++i)assert(RepentogonGetCustomCompletionMarks(41,&saved,&tainted));
    assert(files.reads==reads);
    Players(true);
    assert(RepentogonGetCustomCompletionMarks(42,&saved,&tainted) && saved[0]==2);
    assert(RepentogonGetCustomCompletionMarks(41,&saved,&tainted) && saved[0]==0);
    Players();
    auto evaluate=[&](const char* text){
        assert(LuaRuntime::InitializeFromBuffer(text,std::strlen(text),"@completion-owner.lua")==LuaRuntime::LuaInitResult::Success);
    };
    Put(manager,0x36cc0,std::int32_t{13});
    evaluate("assert(Isaac.GetString('Items','#TEST')=='Translated' and Isaac.GetString('Items','TEST')=='Translated')");
    evaluate("Isaac.SetCompletionMark(43,0,1);assert(Isaac.GetCompletionMark(41,0)==2);assert(Isaac.GetCompletionMark(43,0)==1)");
    assert(RepentogonGetCustomCompletionMarks(43,&saved,&tainted) && tainted && saved[0]==1);
    assert(RepentogonApplyCustomCompletionMarks(43,0x7000) && completionFrames[0]==5);
    evaluate("Isaac.SetCompletionMark(44,12,2);Isaac.SetCompletionMark(45,0,1)");
    assert(files.data.at("completionmarks1.json").find("owner-#RAW")!=std::string::npos);
    // Save reload also exercises JSON escaping and raw XML identity.
    ResetRepentogonCustomCompletionMarks();
    assert(RepentogonGetCustomCompletionMarks(45,&saved,&tainted) && saved[0]==1);
    auto& json=files.data.at("completionmarks1.json");
    json.replace(json.find("owner-#RAW"),std::strlen("owner-#RAW"),"owner-OtherLanguage");
    ResetRepentogonCustomCompletionMarks();nameCalls=0;
    assert(RepentogonGetCustomCompletionMarks(44,&saved,&tainted) && saved[12]==2 && nameCalls==14);
    assert(RepentogonGetCustomCompletionMarks(44,&saved,&tainted) && nameCalls==14);
    Put<std::uint32_t>(manager,0x18+0x2a8+107*4,0x15);
    evaluate("Isaac.SetCompletionMark(0,11,2);assert(Isaac.GetCompletionMark(0,7)==2)");
    assert(incrementCalls==2 && Read<std::uint32_t>(manager,0x18+0x2a8+107*4)==0x16);
    assert(g_NativeCompletionContext.mark==-1);
    RepentogonCompletionMarkStore transaction;
    assert(transaction.Begin().ok());
    auto real=transaction.Store();Callbacks deny{nullptr,Veto,Deny,nullptr};
    const auto writes=files.writes;
    assert(SetCustomMark(41,0,1,real,deny)==Outcome::Vetoed && files.writes==writes);
    assert(RecordCustomMark(41,14,2,real,{})==Outcome::Applied);
    assert(real.persist(real.context));
    assert(RepentogonGetCustomCompletionMarks(42,&saved,&tainted) && saved[14]==2);
    files.slot=2;
    assert((RepentogonGetCustomCompletionMarks(41,&saved,&tainted) && saved==std::array<std::uint8_t,15>{}));
    evaluate("Isaac.SetCompletionMark(41,0,1)");
    files.slot=1;
    assert(RepentogonGetCustomCompletionMarks(41,&saved,&tainted) && saved[0]==2 && saved[14]==2);
    assert(!real.write(real.context,41,Marks{})); // old epoch cannot write after switching away/back
    CompletionFiles other(true);SetSessionSaveFilePort(&other);
    assert(RepentogonGetCustomCompletionMarks(41,&saved,&tainted) && saved[0]==0);
    SetSessionSaveFilePort(&files);
    evaluate("Isaac.ClearCompletionMarks(43);assert(Isaac.GetCompletionMark(43,0)==0);Isaac.FillCompletionMarks(43)");
    assert(RepentogonGetCustomCompletionMarks(43,&saved,&tainted) && saved[14]==2);
    files.fail=true;
    evaluate("assert(not pcall(Isaac.SetCompletionMark,41,0,1))");
    assert(files.data.at("completionmarks1.json").find("owner-Hero")!=std::string::npos);
    files.fail=false;ResetRepentogonCustomCompletionMarks();
    assert(RepentogonGetCustomCompletionMarks(41,&saved,&tainted) && saved[0]==2);
    files.slot=3;files.data["completionmarks3.json"]="broken";
    ResetRepentogonCustomCompletionMarks();
    evaluate("assert(not pcall(Isaac.SetCompletionMark,41,0,1));assert(not pcall(Isaac.GetCompletionMark,41,0))");
    assert(files.data["completionmarks3.json"]=="broken");
    files.slot=0;ResetRepentogonCustomCompletionMarks();
    assert(RepentogonGetCustomCompletionMarks(41,&saved,&tainted) && saved[0]==2);
    SetSessionSaveFilePort(nullptr);assert(!RepentogonGetCustomCompletionMarks(41,&saved,&tainted));
    SetSessionSaveFilePort(&files);
'''


def completion_driver():
    driver=fixture.DRIVER.replace('static std::vector<unsigned char> moduleBytes;',SUPPORT+'\nstatic std::vector<unsigned char> moduleBytes;',1)
    driver=driver.replace('manager.assign(kManagerMusicOffset + 0x440, 0);','manager.assign(0x36cc0 + 4, 0);')
    driver=driver.replace('Files files(true);','CompletionFiles files(true);',1)
    driver=driver.replace('    const unsigned char completionGuard[] = {',r'''
    const unsigned char completionPltGuard[]={@completionPltGuard@};
    std::memcpy(moduleBytes.data()+0x674bb0,completionPltGuard,16);
    const unsigned char completionEntryGuard[]={@completionEntryGuard@};
    std::memcpy(moduleBytes.data()+0x437604,completionEntryGuard,16);
    const unsigned char nameGuard[]={@nameGuard@};
    std::memcpy(moduleBytes.data()+0x525710,nameGuard,16);
    const unsigned char completionGuard[] = {''',1)
    driver=driver.replace('static void Extensions(lua_State* state) noexcept {',
            'static void Extensions(lua_State* state) noexcept {\nPlayers();\n'
            'Bind(state,"Isaac","SetCompletionMark",RepentogonIsaacSetCompletionMark);\n'
            'Bind(state,"Isaac","FillCompletionMarks",RepentogonIsaacFillCompletionMarks);\n'
            'Bind(state,"Isaac","ClearCompletionMarks",RepentogonIsaacClearCompletionMarks);',1)
    # Used by both menu API regression and persistence integration tests.
    driver=driver.replace('static bool Veto(', '[[maybe_unused]] static bool Veto(').replace(
        'static completion_marks::Decision Deny(', '[[maybe_unused]] static completion_marks::Decision Deny(')
    driver=driver.replace('static void Increment(', '[[maybe_unused]] static void Increment(').replace(
        'static const char* PlayerName(', '[[maybe_unused]] static const char* PlayerName(')
    driver=driver.replace('assert(Isaac.GetCompletionMark(42,0)==0)',
                          'assert(Isaac.GetCompletionMark(42,0)==2)')
    driver = driver.replace("@completionPltGuard@", test_support.guard_initializer(
        "repentogon_menu_world_api.cpp", "edad8b07087c7faa7d40a8374813605f221f7733ae38a36c3527bfc4104ce96d"))
    driver = driver.replace("@completionEntryGuard@", test_support.guard_initializer(
        "repentogon_menu_world_api.cpp", "64c3c6a19430256b6356d89b323ee703936c2f54545432356c007845a446945b"))
    driver = driver.replace("@nameGuard@", test_support.guard_initializer(
        "repentogon_menu_world_api.cpp", "825ce8098a96fd240475c33ce4af5930a3a3887bfe456ee83e1464027786b791"))
    return driver


class CompletionMarkPersistenceTests(unittest.TestCase):
    def test_real_owner_roundtrip_and_transactions(self):
        header=(fixture.PUBLIC_ROOT/'runtime/src/interfaces/lua/repentogon_menu_world_api.hpp').read_text()
        self.assertIn('RepentogonCompletionMarkStore',header,'missing consumed persistence owner binding')
        driver=completion_driver()
        # Reset before the final scene teardown while a real game/owner is live.
        driver=driver.replace('    Put<std::uintptr_t>(menuSlot, 0, 0);',ROUNDTRIP+'\n    Put<std::uintptr_t>(menuSlot, 0, 0);',1)
        with tempfile.TemporaryDirectory(prefix='completion-persistence-') as directory:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(directory),harness_source=driver)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
