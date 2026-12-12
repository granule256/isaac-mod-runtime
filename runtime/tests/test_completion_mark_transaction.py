"""Completion mark producer semantics, independent of engine/Lua bindings."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / 'src/domain/callback/completion_mark_transaction.hpp'

DRIVER = r'''
#include "domain/callback/completion_mark_transaction.hpp"
#include <cassert>
#include <vector>
using namespace isaac::runtime::completion_marks;
struct World {
    Marks marks{};
    std::vector<int> log;
    int veto = -1;
    bool failed{}, listening = true, readable = true, writable = true;
    bool hasBoolean = true;
    bool durable = true, reenter{};
    unsigned persists{};
    std::int32_t counter = 0x15;
};
bool Listen(void* p, unsigned) noexcept { return static_cast<World*>(p)->listening; }
Decision Dispatch(void* p, unsigned id, int mark, int player) noexcept {
    auto& w = *static_cast<World*>(p);
    assert(player == 41 || player == 0);
    w.log.push_back((id == kPre ? 100 : 300) + mark);
    if (w.reenter && id == kPre) { w.reenter = false; w.marks[14] = 2; }
    return {w.failed, w.hasBoolean, mark != w.veto};
}
void Track(void* p, int mark, int) noexcept { static_cast<World*>(p)->log.push_back(200+mark); }
bool Read(void* p, int, Marks& out) noexcept {
    auto& w=*static_cast<World*>(p); out=w.marks; return w.readable;
}
bool Write(void* p, int, const Marks& in) noexcept {
    auto& w=*static_cast<World*>(p); if(!w.writable)return false;
    w.marks=in; w.log.push_back(400); return true;
}
bool Persist(void* p) noexcept {
    auto& w=*static_cast<World*>(p); ++w.persists; w.log.push_back(500); return w.durable;
}
int Counter(void* p, int, int) noexcept { return static_cast<World*>(p)->counter; }
void Increase(void* p, int mark, int, int delta) noexcept {
    auto& w=*static_cast<World*>(p); assert(mark!=11);w.counter+=delta;w.log.push_back(600+delta);
}
Callbacks Call(World& w) { return {&w,Listen,Dispatch,Track}; }
CustomStore Store(World& w) { return {&w,Read,Write,Persist}; }
struct NativeProfile {
    std::array<std::int32_t,15> values{};
    std::vector<int> writes;
};
int ProfileRead(void* p,int mark,int) noexcept {
    assert(mark!=8 && mark!=10 && mark!=11);
    return static_cast<NativeProfile*>(p)->values[mark];
}
void ProfileIncrease(void* p,int mark,int,int delta) noexcept {
    auto& profile=*static_cast<NativeProfile*>(p);
    profile.values[mark]+=delta;profile.writes.push_back(mark);
}
int main() {
    static_assert(kPre==1047 && kPost==1048);
    World w;
    assert(SetCustomMark(41,0,2,Store(w),Call(w))==Outcome::Applied);
    assert(w.marks[0]==2 && w.persists==1);
    assert((w.log==std::vector<int>{100,400,500,200,300}));
    w={};w.veto=0;w.marks[0]=1;
    assert(SetCustomMark(41,0,2,Store(w),Call(w))==Outcome::Vetoed);
    assert(w.marks[0]==1 && w.persists==0 && w.log.size()==1);
    w.log.clear();
    assert(SetCustomMark(41,0,0,Store(w),Call(w))==Outcome::Applied);
    assert((w.log==std::vector<int>{400,500}));
    w={};w.failed=true;w.veto=0;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::Applied);
    w={};w.hasBoolean=false;w.veto=0;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::Applied);
    w={};w.listening=false;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::Applied);
    assert((w.log==std::vector<int>{400,500,200}));
    w={};w.reenter=true;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::Applied);
    assert(w.marks[14]==2); // single-set reads after pre, as pinned PC does
    w={};w.marks[0]=1;
    assert(RecordCustomMark(41,0,1,Store(w),Call(w))==Outcome::Unchanged);
    assert(w.log.empty() && w.persists==0);
    assert(RecordCustomMark(41,0,2,Store(w),Call(w))==Outcome::Applied);
    assert((w.log==std::vector<int>{100,400,200,300})); // record batch persists outside
    w={};w.veto=0;w.marks[0]=1;
    Marks incoming{};incoming[0]=2;incoming[7]=2;
    assert(SetCustomMarks(41,incoming,Store(w),Call(w))==Outcome::Applied);
    assert(w.marks[0]==1 && w.marks[7]==2 && w.marks[11]==2);
    assert((w.log==std::vector<int>{100,107,207,307,111,211,311,400,500}));
    w={};incoming={};incoming[11]=1;
    assert(SetCustomMarks(41,incoming,Store(w),Call(w))==Outcome::Applied);
    assert(w.marks[7]==2 && w.marks[11]==2);
    w={};w.veto=7;
    assert(FillCustomMarks(41,Store(w),Call(w))==Outcome::Applied);
    assert(w.marks[7]==0 && w.marks[8]==2 && w.marks[10]==2 && w.marks[11]==2);
    assert(w.persists==1); // PC fill includes the otherwise unused slots
    w.log.clear();
    assert(ClearCustomMarks(41,Store(w))==Outcome::Applied);
    assert(w.marks==Marks{} && (w.log==std::vector<int>{400,500}));
    w={};w.readable=false;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::Unavailable);
    w={};w.writable=false;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::Unavailable);
    assert(w.persists==0 && w.log.size()==1);
    w={};w.durable=false;
    assert(SetCustomMark(41,0,1,Store(w),Call(w))==Outcome::PersistenceFailed);
    assert(w.marks[0]==1 && (w.log==std::vector<int>{100,400,500}));
    for(int mark : {-1,15,17})
        assert(SetCustomMark(41,mark,1,Store(w),Call(w))==Outcome::Invalid);
    assert(SetCustomMark(40,0,1,Store(w),Call(w))==Outcome::Invalid);
    assert(SetCustomMark(41,0,3,Store(w),Call(w))==Outcome::Invalid);
    assert(SetCustomMark(41,0,1,CustomStore{},Call(w))==Outcome::Unavailable);

    w={};NativeStore native{&w,Counter,Increase};
    assert(SetNativeMark(0,11,2,native,Call(w))==Outcome::Applied);
    assert(w.counter==0x16); // preserve online bits
    assert((w.log==std::vector<int>{111,600-0x15,600+0x16,211,311}));
    w.log.clear();w.veto=0;
    assert(SetNativeMark(0,0,1,native,Call(w))==Outcome::Vetoed);
    assert(w.log.size()==1);
    w.log.clear();
    assert(SetNativeMark(0,0,0,native,Call(w))==Outcome::Applied);
    assert(w.counter==0x14 && w.log.size()==2);
    w={};w.counter=2;
    assert(FillNativeMarks(0,native,Call(w))==Outcome::Applied);
    assert(w.log.empty());
    w.counter=0;w.veto=0;
    assert(FillNativeMarks(0,native,Call(w))==Outcome::Applied);
    assert(w.counter==2 && w.log[0]==100 && w.log[1]==101);
    assert(w.log[2]==602 && w.log[3]==301); // outer Fill has no tracker
    w.log.clear();
    assert(ClearNativeMarks(0,native)==Outcome::Applied);
    assert(w.counter==0 && w.log.size()==12);
    NativeProfile profile;
    NativeStore indexed{&profile,ProfileRead,ProfileIncrease};
    profile.values[0]=0x15;profile.values[7]=0x21;profile.values[9]=0x10;
    incoming={};incoming[0]=2;incoming[11]=1;incoming[9]=1;
    w={};w.veto=0;
    assert(SetNativeMarks(0,incoming,indexed,Call(w))==Outcome::Applied);
    assert(profile.values[0]==0x15 && profile.values[7]==0x22 && profile.values[9]==0x11);
    assert(w.log[0]==100 && w.log[1]==109 && w.log[2]==309);
    for(auto entry:w.log)assert(entry<200 || entry>=300); // no outer table trackers
    assert(profile.writes.size()==22); // veto leaves its counter completely alone
    profile={};w={};incoming.fill(1);incoming[8]=incoming[10]=0;
    assert(SetNativeMarks(0,incoming,indexed,Call(w))==Outcome::Applied);
    assert((w.log==std::vector<int>{100,300,102,302,106,306,109,309,101,301,
        104,304,113,313,112,312,114,314,107,307,103,303,105,305}));
    profile={};profile.values[1]=2;w={};
    assert(FillNativeMarks(0,indexed,Call(w))==Outcome::Applied);
    assert(profile.writes.size()==11 && profile.values[0]==2 && profile.values[14]==2);
    assert(SetNativeMark(0,8,1,indexed,Call(w))==Outcome::Invalid);
    assert(SetNativeMark(0,10,1,indexed,Call(w))==Outcome::Invalid);
}
'''


class CompletionMarkTransactionTests(unittest.TestCase):
    def test_all_producer_transactions(self):
        self.assertTrue(HEADER.is_file(), 'missing completion-mark business implementation')
        with tempfile.TemporaryDirectory(prefix='completion-marks-') as directory:
            work = Path(directory)
            source = work / 'driver.cpp'
            source.write_text(DRIVER)
            binary = work / 'driver'
            result = subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror',
                '-I',str(ROOT/'src'),str(source),'-o',str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__ == '__main__':
    unittest.main()
