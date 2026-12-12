"""Native ESSM innate snapshots, independent of Lua and engine actor layouts."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "application/repentogon/entity_state_extensions.hpp"
#include <array>
#include <cassert>
#include <climits>
#include <cstring>
#include <limits>
namespace ex = isaac::runtime::entity_state_extensions;
namespace in = isaac::runtime::innate_collectibles;
using K = ex::Kind;
using V = std::vector<std::uint8_t>;
static constexpr auto P=K::Player, E=K::Entity, F=K::Familiar;
static void u32(V& b,std::uint32_t v) {for(unsigned n=0;n<4;++n)b.push_back(v>>(n*8));}
static void u64(V& b,std::uint64_t v) {for(unsigned n=0;n<8;++n)b.push_back(v>>(n*8));}
static void set32(V& b,std::size_t p,std::uint32_t v) {for(unsigned n=0;n<4;++n)b[p+n]=v>>(n*8);}
static void named(std::uintptr_t p) {
 in::Add(p,false,20,2,"mod",-1,false,{});
 in::Add(p,false,20,3,"mod",5,false,{});
 in::Add(p,false,20,4,"mod",2,false,{});
 in::Add(p,true,0x8009,2,"trinkets",-1,false,{});
 in::Add(p,true,9,1,"trinkets",4,false,{});
 in::Change(p,99,6); // excluded legacy group
}
static void lifecycle() {
 in::Reset();named(0x1); // deliberately invalid address; must never dereference
 assert(ex::Store(0,P,1).ok());
 in::Remove(1,false,20,8,"mod",false,{});
 in::g_Players[2].kinds[0].tick=100;
 in::g_Players[2].kinds[1].tick=200;
 in::Change(2,99,7);
 in::Add(2,true,8,3,"",-1,false,{});
 assert(ex::Restore(0,P,2).ok());
 assert(in::Count(2,20)==9&&in::Count(2,99)==7);
 assert(in::TrinketCount(2,8)==3&&in::TrinketCount(2,0x8009)==2);
 auto& a=in::g_Players.at(2).kinds[0];
 assert(a.tick==100&&a.nextDeadline==102);
 const auto& t=a.groups.at("mod").temporary;
 assert(t.size()==2&&t[0].amount==3&&t[0].deadline==105&&t[1].deadline==102);
 // Oldest insertion is removed first, even though its deadline is later.
 in::Remove(2,false,20,2,"mod",false,{});
 assert(a.groups.at("mod").temporary[0].amount==1);
 in::UpdateTemporaryTimers(2,{});assert(in::Count(2,20)==7);
 in::UpdateTemporaryTimers(2,{});assert(in::Count(2,20)==3);
 const std::array<std::uint32_t,2> src{0,999},dst{4,0};
 assert(ex::Copy(src,dst).ok()); // staged: copy 0 before erasing it
 assert(ex::Restore(4,P,3).ok()&&in::Count(3,20)==9);
 in::Remove(3,false,20,9,"mod",false,{});
 assert(ex::Restore(4,P,4).ok()&&in::Count(4,20)==9);
 assert(ex::Restore(0,P,5).ok()&&in::Count(5,20)==0);
 const std::array<std::uint32_t,1> clear{4};ex::Clear(clear);
 assert(ex::Restore(4,P,6).ok()&&in::Count(6,20)==0);
 // PC GetEntitySaveStateEx(reset=false) creates an empty Player record when
 // absent: Restore must clear stale named state while keeping native legacy.
 named(8);assert(ex::Restore(4,P,8).ok());
 assert(in::Count(8,20)==0&&in::Count(8,99)==6&&in::TrinketCount(8,9)==0);
 assert(ex::Store(4,P,1).ok());assert(ex::Store(4,F,0).ok());
 assert(ex::Restore(4,P,6).ok()&&in::Count(6,20)==0);
 assert(ex::Store(7,P,700).ok()); // captured empty is distinct from absent
 in::Add(6,false,25,2,"old",-1,false,{});in::Change(6,99,1);
 assert(ex::Restore(7,P,6).ok()&&in::Count(6,25)==0&&in::Count(6,99)==1);
 assert(!ex::Store(7,P,0).ok());assert(!ex::Restore(7,P,0).ok());
 assert(!ex::Store(7,K{},1).ok());assert(ex::Restore(7,E,0).ok());
 const std::array<std::uint32_t,2> cs{7,999},ct{9,9};
 assert(!ex::Copy(cs,ct).ok());assert(!ex::Copy(src,std::span{dst}.first(1)).ok());
 // Restore cannot wrap timer arithmetic at the destination's current tick.
 named(10);assert(ex::Store(10,P,10).ok());
 in::g_Players[11].kinds[0].tick=UINT64_MAX-1;
 in::Change(11,99,3);assert(!ex::Restore(10,P,11).ok());
 assert(in::Count(11,99)==3&&in::Count(11,20)==0);
}
// Independent wire producer; variants violate one semantic invariant each.
static V wire(unsigned variant=0) {
 V b{'I','S','E','X','I','N','1',0};u32(b,1);u32(b,0);u32(b,4);u32(b,1);
 u32(b,2);u32(b,0); // file index 2; length filled below
 u64(b,7);u32(b,variant==2?2:1);
 for(unsigned g=0;g<(variant==2?2U:1U);++g) {
  const std::string key=variant==1?"":"mod";
  u32(b,key.size());b.insert(b.end(),key.begin(),key.end());
  u32(b,variant==3?2:1);u32(b,2);
  u32(b,20);u32(b,variant==4?0:variant==5?UINT32_MAX:variant==7?INT32_MAX:2);
  if(variant==3){u32(b,20);u32(b,1);}
  u32(b,20);u32(b,variant==9?0:variant==10?UINT32_MAX:3);u64(b,variant==6?6:12);
  u32(b,21);u32(b,4);u64(b,7); // deadline == saved tick is valid
 }
 u64(b,9);u32(b,1);u32(b,1);b.push_back('t');u32(b,1);u32(b,0);
 u32(b,variant==8?0x10000:0x8009);u32(b,2);
 set32(b,28,b.size()-32);set32(b,12,b.size());return b;
}
static void codec() {
 in::Reset();named(1);assert(ex::Store(17,P,1).ok());
 const std::array<std::uint32_t,4> ids{999,17,888,17};
 const auto encoded=ex::Encode(ids);assert(encoded.ok());
 const auto decoded=ex::Decode(encoded.bytes,4);assert(decoded.ok());
 assert(decoded.fileRecordCount==4&&decoded.records.size()==2);
 assert(decoded.records[0].fileIndex==1&&decoded.records[1].fileIndex==3);
 assert(!decoded.records[0].player.kinds[0].groups.contains(""));
 const std::array<std::uint32_t,4> fi{1,3,1,0},ri{100,101,102,103};
 const std::array<K,4> kinds{P,P,P,F};
 assert(ex::Store(103,P,1).ok());
 assert(ex::Import(decoded,fi,ri,kinds).ok());
 assert(ex::Restore(100,P,2).ok()&&in::Count(2,20)==9);
 assert(ex::Restore(102,P,3).ok()&&in::Count(3,20)==9);
 assert(ex::Restore(103,P,4).ok()&&in::Count(4,20)==0);
 const auto manual=ex::Decode(wire(),4);assert(manual.ok());
 const std::array<std::uint32_t,1> f{2},r{200};const std::array<K,1> p{P};
 assert(ex::Import(manual,f,r,p).ok());
 in::g_Players[5].kinds[0].tick=100;in::Change(5,99,4);
 assert(ex::Restore(200,P,5).ok());
 assert(in::Count(5,20)==5&&in::Count(5,21)==4&&in::Count(5,99)==4);
 assert(in::g_Players.at(5).kinds[0].nextDeadline==100);
 in::UpdateTemporaryTimers(5,{});assert(in::Count(5,21)==0&&in::Count(5,20)==5);
 assert(in::TrinketCount(5,0x8009)==2);
 // Derived fields never trusted, even with caller-edited staging.
 auto edited=manual;edited.records[0].player.kinds[0].totals[20]=999;
 edited.records[0].player.kinds[0].groups.at("mod").totals[20]=999;
 edited.records[0].player.kinds[0].nextDeadline=UINT64_MAX;
 assert(ex::Import(edited,f,r,p).ok());
 assert(ex::Restore(200,P,6).ok()&&in::Count(6,20)==5);
 assert(in::GroupCount(6,false,20,"mod")==5);
 const auto empty=ex::Encode({});assert(empty.ok()&&empty.bytes.size()==24);
 assert(ex::Decode(empty.bytes,0).ok());
 assert(ex::Encode(ids,encoded.bytes.size()-1).error==ex::Error::Capacity);
 assert(ex::Decode(encoded.bytes,4,encoded.bytes.size()-1).error==ex::Error::Capacity);
}
static void invalid() {
 in::Reset();named(1);assert(ex::Store(77,P,1).ok());
 const std::array<std::uint32_t,1> old{77};const auto baseline=ex::Encode(old).bytes;
 const auto good=wire();
 for(std::size_t n=0;n<good.size();++n)assert(!ex::Decode(std::span{good}.first(n),4).ok());
 for(unsigned n=1;n<=10;++n)assert(!ex::Decode(wire(n),4).ok());
 for(auto offset:std::array<std::size_t,8>{0,8,12,16,20,24,28,40}) {
  auto b=good;set32(b,offset,UINT32_MAX);assert(!ex::Decode(b,4).ok());
 }
 for(auto offset:std::array<std::size_t,3>{44,51,55}) {
  auto b=good;set32(b,offset,UINT32_MAX);assert(!ex::Decode(b,4).ok());
 }
 auto trail=good;trail.push_back(0);set32(trail,12,trail.size());assert(!ex::Decode(trail,4).ok());
 auto nul=good;nul[49]=0;
 const auto nulKey=ex::Decode(nul,4);assert(nulKey.ok());
 assert(nulKey.records[0].player.kinds[0].groups.contains(std::string("m\0d",3)));
 assert(!ex::Decode(good,3).ok());
 // Duplicate record index, despite a valid length/count envelope.
 auto twice=good;twice.insert(twice.end(),good.begin()+24,good.end());
 set32(twice,12,twice.size());set32(twice,20,2);assert(!ex::Decode(twice,4).ok());
 auto staged=ex::Decode(good,4);assert(staged.ok());
 const std::array<std::uint32_t,2> file{2,1},runtime{77,78};const std::array<K,2> kinds{P,P};
 auto reject=[&](const ex::Staged& s,auto f,auto r,auto k) {
  assert(!ex::Import(s,f,r,k).ok());assert(ex::Encode(old).bytes==baseline);
 };
 const std::array<std::uint32_t,2> oob{2,4},dup{77,77};
 const std::array<K,2> wrong{F,P},badkind{P,K{}};
 reject(staged,oob,runtime,kinds);reject(staged,file,dup,kinds);
 reject(staged,file,runtime,wrong);reject(staged,file,runtime,badkind);
 reject(staged,std::span{file}.first(1),runtime,kinds);
 auto broken=staged;broken.records[0].player.kinds[0].groups["bad"].persistent[5]=0;
 reject(broken,file,runtime,kinds);
 broken=staged;broken.records.push_back(broken.records[0]);reject(broken,file,runtime,kinds);
 broken=staged;broken.records[0].fileIndex=4;reject(broken,file,runtime,kinds);
 broken=staged;broken.error=ex::Error::Version;reject(broken,file,runtime,kinds);
 // Every failed decode leaves no partially accepted staged records.
 for(unsigned n=1;n<=10;++n)assert(ex::Decode(wire(n),4).records.empty());
 // Invalid live snapshot also leaves its previous repository value intact.
 in::g_Players[9].kinds[0].groups["bad"].persistent[1]=-1;
 assert(!ex::Store(77,P,9).ok());assert(ex::Encode(old).bytes==baseline);
 std::vector<std::uint32_t> many(isaac::runtime::save_state_ids::kMaxFileStates+1);
 assert(!ex::Encode(many).ok());
}
int main(int argc,char** argv) {
 assert(argc==2);
 if(!std::strcmp(argv[1],"lifecycle"))lifecycle();
 else if(!std::strcmp(argv[1],"codec"))codec();
 else {assert(!std::strcmp(argv[1],"invalid"));invalid();}
}
'''


class EntityStateExtensionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix="entity-state-extensions-")
        cls.addClassCleanup(cls.tmp.cleanup)
        folder = Path(cls.tmp.name)
        (folder / "test.cpp").write_text(DRIVER)
        cls.binary = folder / "test"
        result = subprocess.run([
            "c++", "-std=c++20", "-fno-exceptions", "-Wall", "-Wextra", "-Werror",
            "-I", str(ROOT / "src"), str(folder / "test.cpp"),
            str(ROOT / "src/application/repentogon/entity_state_extensions.cpp"),
            "-o", str(cls.binary),
        ], capture_output=True, text=True)
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)

    def run_mode(self, mode):
        result = subprocess.run([str(self.binary), mode], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_real_player_snapshot_copy_clear_and_timer_restore(self):
        self.run_mode("lifecycle")

    def test_file_indices_and_staged_import(self):
        self.run_mode("codec")

    def test_bad_binary_and_mappings_do_not_pollute_repository(self):
        self.run_mode("invalid")
