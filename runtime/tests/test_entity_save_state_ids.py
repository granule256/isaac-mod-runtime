"""ESSM state identities preserve original fields and survive copy/clear/reuse."""
from pathlib import Path
import subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[2]
DRIVER=r'''
#include "application/repentogon/entity_save_state_ids.hpp"
#include <cassert>
using namespace isaac::runtime::save_state_ids;
static void LateSnapshotRelease(){
 Store ids;
 Words retired{91,-1};
 assert(ids.Hijack(Kind::Entity,retired).status==Status::Ok);
 const auto old=retired;
 assert(ids.Clear(Kind::Entity,retired).status==Status::Ok);
 for(unsigned i=0;i<40000;++i) {
  Words live{i,12};
  assert(ids.Hijack(Kind::Entity,live).status==Status::Ok);
  const auto token=live.id;
  auto late=old;
  assert(ids.Clear(Kind::Entity,late).status==Status::InvalidId);
  assert(ids.Original(Kind::Entity,old).status==Status::InvalidId);
  assert(ids.UpdateOriginal(Kind::Entity,late,{42,-1}).status==Status::InvalidId);
  assert(ids.Copy(Kind::Entity,late).status==Status::InvalidId);
  assert(ids.Unwrap(Kind::Entity,live).status==Status::Ok);
  assert(ids.Rewrap(Kind::Entity,live,old.id).status==Status::InvalidId);
  assert(live==Words({i,12}));
  assert(ids.Rewrap(Kind::Entity,live,token).status==Status::Ok);
  assert(ids.ActiveCount()==1&&ids.Clear(Kind::Entity,live).status==Status::Ok);
 }
}
int main(){
 LateSnapshotRelease();
 Store store;Words entity{0xfedcba98U,-1};const auto first=store.Hijack(Kind::Entity,entity);
 assert(first.status==Status::Ok&&first.id==0&&entity.id==0&&entity.marker==kHijacked&&store.ActiveCount()==1);
 const auto original=store.Original(Kind::Entity,entity);assert(original.status==Status::Ok&&original.words.id==0xfedcba98U&&original.words.marker==-1);
 const auto unchanged=entity;assert(store.Original(Kind::Player,entity).status==Status::WrongKind&&entity==unchanged);
 auto copy=entity;const auto cloned=store.Copy(Kind::Entity,copy);assert(cloned.status==Status::Ok&&cloned.id==1&&copy.id==1&&store.ActiveCount()==2);
 assert(store.Original(Kind::Entity,copy).words==original.words);
 assert(store.UpdateOriginal(Kind::Entity,copy,{0xffffffffU,21}).status==Status::Ok);
 assert(copy.id==1&&copy.marker==kHijacked&&store.Original(Kind::Entity,copy).words==Words({0xffffffffU,21}));
 const auto unwrapped=store.Unwrap(Kind::Entity,entity);assert(unwrapped.status==Status::Ok&&unwrapped.id==0&&entity==original.words);
 entity.id=0x80000001U;entity.marker=123;
 assert(store.Rewrap(Kind::Player,entity,0).status==Status::WrongKind&&entity.id==0x80000001U);
 assert(store.Rewrap(Kind::Entity,entity,0).status==Status::Ok&&entity.marker==kHijacked);
 const auto changed=store.Original(Kind::Entity,entity);assert(changed.words.id==0x80000001U&&changed.words.marker==123);
 assert(store.Original(Kind::Entity,copy).words==Words({0xffffffffU,21}));
 assert(store.Clear(Kind::Entity,entity).status==Status::Ok&&store.ActiveCount()==1);
 assert(store.Clear(Kind::Entity,entity).status!=Status::Ok&&store.ActiveCount()==1);
 Words player{64,32};const auto reused=store.Hijack(Kind::Player,player);assert(reused.status==Status::Ok&&reused.id!=first.id&&store.ActiveCount()==2&&store.SlotCount()==2);
 assert(store.Original(Kind::Player,player).words==Words({64,32}));
 Words corrupt{999999,kHijacked};const auto before=corrupt;
 assert(store.Copy(Kind::Entity,corrupt).status==Status::InvalidId&&corrupt==before);
 assert(store.Clear(Kind::Entity,corrupt).status==Status::InvalidId&&corrupt==before);
 Words plain{123,-1};assert(store.Original(Kind::Entity,plain).status==Status::Untracked&&plain==Words({123,-1}));
 // Repeated transitions reuse the high-water storage instead of growing per visit.
 assert(store.Clear(Kind::Entity,copy).status==Status::Ok);
 assert(store.Clear(Kind::Player,player).status==Status::Ok);
 for(unsigned n=0;n<10000;++n){Words familiar{n,17};const auto r=store.Hijack(Kind::Familiar,familiar);assert(r.status==Status::Ok);assert(store.Clear(Kind::Familiar,familiar).status==Status::Ok);}
 assert(store.ActiveCount()==0&&store.SlotCount()==2);
 Words familiarReserved{77,kHijacked};assert(store.Hijack(Kind::Familiar,familiarReserved).status==Status::AlreadyTracked);
 const auto fresh=store.HijackFresh(Kind::Familiar,familiarReserved);assert(fresh.status==Status::Ok);
 assert(store.Original(Kind::Familiar,familiarReserved).words==Words({77,kHijacked}));
 Words badMarker{0,100000};assert(store.Hijack(Kind::Entity,badMarker).status==Status::InvalidMarker&&badMarker.marker==100000);
 assert(store.CanAllocate(1000)&&!store.CanAllocate(static_cast<std::size_t>(0xffffffffULL)));
}
'''
class SaveStateIdTests(unittest.TestCase):
 def test_zero_id_original_bits_copy_clear_kind_and_reuse(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'test.cpp').write_text(DRIVER)
   r=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(ROOT/'runtime/src'),str(p/'test.cpp'),str(ROOT/'runtime/src/application/repentogon/entity_save_state_ids.cpp'),'-o',str(p/'test')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'test')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
