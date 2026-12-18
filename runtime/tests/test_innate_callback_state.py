"""Real innate state: notifications, timers, groups, and silent restoration."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "application/player/innate_collectibles.hpp"
#include <cassert>
#include <vector>
#include <string>
#include <cstdlib>
#include <new>
using namespace isaac::runtime::innate_collectibles;
static std::size_t allocations;
void* operator new(std::size_t bytes) {
    ++allocations;
    if (auto* result=std::malloc(bytes)) return result;
    throw std::bad_alloc();
}
void operator delete(void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }
static std::vector<Notification> events;
static std::vector<std::string> order;
static void Changed(std::uintptr_t player, bool trinket, int item, int amount,
                    bool added, bool costume, bool legacy, bool evaluate) {
    assert(player==1 && item>0 && amount>0);
    (void)trinket; (void)added; (void)costume; (void)legacy;
    order.push_back("effects");
    if(evaluate)order.push_back("evaluate");
}
static void Evaluate(std::uintptr_t player) { assert(player==1);order.push_back("evaluate"); }
static void Notify(const Notification& event) {
    assert(std::find(order.rbegin(),order.rend(),"evaluate") <
           std::find(order.rbegin(),order.rend(),"effects"));
    events.push_back(event);
    order.push_back("callback");
    // Callbacks may mutate the same state: no map iterators may survive this.
    if(event.key=="recursive" && event.added) ResetPlayer(event.player);
    if(event.key=="cross-kind" && event.expired) {
        Add(event.player,true,20,1,"from-collectible",1,false,{});
    }
}
static const Port port{Changed,Evaluate,Notify};
int main() {
    Add(1, false, 20, 2, "room", -1, false, {});
    Add(1, false, 20, 1, "floor", -1, false, {});
    Add(1, true, 35, 1, "room", 30, false, {});
    ClearGroup(1, "room", {});
    assert(Count(1, 20)==1 && TrinketCount(1,35)==0);
    Reset();
    BeginReworks();
    g_ReworkedTrinkets[156] = true;
    g_ReworkedCollectibles[501] = true;
    assert(HiddenFromEngine(1,false,501,true));
    assert(HiddenFromEngine(1,true,156,false));
    g_LuaTrinketQuery = {1,156};
    assert(!HiddenFromEngine(1,true,156,false));
    SetBlocked(1,true,156|0x8000,true);
    SetBlocked(1,true,156,true);
    assert(HiddenFromEngine(1,true,156,false) && !Blocked(2,true,156));
    assert(!HiddenFromEngine(1,true,156,true));
    SetBlocked(1,true,156,false);
    assert(!Blocked(1,true,156));
    g_LuaTrinketQuery = {};
    SetBlocked(1,false,733,true);
    assert(Blocked(1,false,733) && !Blocked(1,true,733));
    ResetPlayer(1);
    assert(!Blocked(1,false,733) && Reworked(false,501));
    Reset();
    assert(Reworked(true,156));
    BeginReworks();
    assert(!Reworked(true,156) && !Reworked(false,501));
    Add(1,false,20,2,"a",-1,true,port);
    assert(Count(1,20)==2 && GroupCount(1,false,20,"a")==2);
    assert(events.size()==1 && events.back().id==1054 && events.back().amount==2);
    Add(1,true,20,3,"a",0,false,port);
    assert(Count(1,20)==2 && TrinketCount(1,20)==3 && events.back().id==1055);
    Add(1,false,20,0,"a",-1,true,port);
    assert(events.size()==2);
    assert(Remove(1,false,20,7,"wrong",false,port)==0 && events.size()==2);
    assert(Remove(1,false,20,7,"a",false,port)==2);
    assert(Count(1,20)==0 && events.back().id==1056 && events.back().amount==2 && !events.back().expired);
    assert(Remove(1,true,20,1,"a",false,port)==1);
    assert(TrinketCount(1,20)==2 && events.back().id==1057);
    Reset(); events.clear(); order.clear();
    // Temporary copies are removed oldest first, before persistent copies.
    Add(1,false,20,4,"timer",2,true,port);
    Add(1,false,20,3,"timer",1,true,port);
    Add(1,false,20,2,"timer",-1,true,port);
    assert(Remove(1,false,20,5,"timer",false,port)==5);
    assert(Count(1,20)==4);
    UpdateTemporaryTimers(1,port);
    assert(Count(1,20)==2 && events.back().amount==2 && events.back().expired);
    const auto previous=events.size();
    UpdateTemporaryTimers(1,port);
    assert(Count(1,20)==2 && events.size()==previous);
    // Expiry applies all state first, coalesces same ID/group, evaluates once,
    // then emits callbacks in group and ID order.
    Reset(); events.clear(); order.clear();
    Add(1,false,21,2,"b",1,true,port);
    Add(1,false,20,3,"a",1,true,port);
    Add(1,false,20,4,"a",1,true,port);
    Add(1,true,20|0x8000,2,"a",1,true,port);
    order.clear(); events.clear();
    UpdateTemporaryTimers(1,port);
    assert(events.size()==3 && Count(1,20)==0 && Count(1,21)==0 && TrinketCount(1,20|0x8000)==0);
    assert(events[0].key=="a" && events[0].amount==7 && events[0].id==1056);
    assert(events[1].key=="b" && events[1].amount==2 && events[2].id==1057);
    assert(std::count(order.begin(),order.end(),"evaluate")==2); // one per item kind, PC order
    // Restoration and lifecycle teardown are silent, like LoadInnateItems.
    Add(1,false,20,2,"saved",4,true,port);
    Add(1,false,21,1,"",-1,true,port);
    const auto saved=Save(1);
    Remove(1,false,20,2,"saved",false,port);
    const auto beforeRestore=events.size();
    for (int i=0;i<10;++i) UpdateTemporaryTimers(1,port);
    Restore(1,saved);
    assert(events.size()==beforeRestore && GroupCount(1,false,20,"saved")==2 && Count(1,21)==1);
    for (int i=0;i<3;++i) UpdateTemporaryTimers(1,port);
    assert(GroupCount(1,false,20,"saved")==2);
    UpdateTemporaryTimers(1,port);
    assert(GroupCount(1,false,20,"saved")==0 && events.size()==beforeRestore+1 && events.back().expired);
    ResetPlayer(1);
    assert(Count(1,20)==0 && events.size()==beforeRestore+1);
    Add(1,false,20,1,"recursive",1,true,port);
    assert(Count(1,20)==0);
    UpdateTemporaryTimers(1,port);
    // PC updates collectible timers, callbacks, then trinket timers. A trinket
    // inserted by a collectible expiry listener is ticked in that same pass.
    Reset(); events.clear(); order.clear();
    Add(1,false,20,1,"cross-kind",1,false,port);
    UpdateTemporaryTimers(1,port);
    assert(TrinketCount(1,20)==0);
    assert(events.back().id==1057 && events.back().key=="from-collectible" && events.back().expired);
    Reset();
    Add(1,false,20,2,"a-group-key-longer-than-the-small-string-buffer",2000,false,{});
    Add(1,true,20,3,"a-group-key-longer-than-the-small-string-buffer",2000,false,{});
    const auto allocated=allocations;
    for (int i=0;i<1000;++i) {
        UpdateTemporaryTimers(1,{});
        assert(Count(1,20)==2 && GroupCount(1,false,20,"a-group-key-longer-than-the-small-string-buffer")==2 && TrinketCount(1,20)==3);
    }
    assert(allocations==allocated); // no frame allocations before an actual expiry

}
'''

class InnateStateTests(unittest.TestCase):
    def test_actual_state_and_producers(self):
        with tempfile.TemporaryDirectory(prefix='innate-state-') as folder:
            work = Path(folder)
            source = work/'driver.cpp'
            source.write_text(DRIVER)
            binary = work/'state'
            build = subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror',
                                    '-I',str(ROOT/'src'),str(source),'-o',str(binary)],
                                   capture_output=True,text=True)
            self.assertEqual(build.returncode,0,build.stdout+build.stderr)
            result = subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
