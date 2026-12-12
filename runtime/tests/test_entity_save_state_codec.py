"""Serialized IDs are local, alias-aware and validated before changing live state."""
from pathlib import Path
import subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[2]
DRIVER=r'''
#include "application/repentogon/entity_save_state_codec.hpp"
#include <cassert>
using namespace isaac::runtime::save_state_ids;
int main(){
 Store source;Words a{0xfedcba98U,-1},b{0x80000001U,65};source.Hijack(Kind::Entity,a);source.Hijack(Kind::Player,b);
 Encoder writer(source);const auto ea=writer.Encode(Kind::Entity,a),eb=writer.Encode(Kind::Player,b);
 assert(ea.status==Status::Ok&&ea.id==0&&ea.words==Words({0,kWritten}));
 assert(eb.status==Status::Ok&&eb.id==1&&writer.Records().size()==2&&writer.SourceIds().size()==2);
 assert(a==Words({0,kHijacked})&&b==Words({1,kHijacked}));
 assert(writer.Encode(Kind::Entity,a).id==0&&writer.Records().size()==2);
 const auto records=std::vector<SerializedId>(writer.Records().begin(),writer.Records().end());
 source.UpdateOriginal(Kind::Entity,a,{12,2});assert(writer.Encode(Kind::Entity,a).status==Status::Changed);
 Store target;Words existing{9,4};target.Hijack(Kind::Familiar,existing);
 const std::vector<StateInput> input={{Kind::Entity,0x100,ea.words},{Kind::Entity,0x100,ea.words},{Kind::Entity,0x200,ea.words},{Kind::Player,0x300,eb.words}};
 const auto decoded=DecodeBatch(target,input,records);
 assert(decoded.status==Status::Ok&&decoded.states.size()==4&&decoded.ids.size()==3&&target.ActiveCount()==4);
 assert(decoded.states[0]==decoded.states[1]&&decoded.states[0].id!=decoded.states[2].id);
 assert(target.Original(Kind::Entity,decoded.states[0]).words==Words({0xfedcba98U,-1}));
 assert(target.Original(Kind::Player,decoded.states[3]).words==Words({0x80000001U,65}));
 assert(decoded.ids[0].sourceId==0&&decoded.ids[1].sourceId==0&&decoded.ids[2].sourceId==1);
 target.UpdateOriginal(Kind::Entity,decoded.states[0],{77,21});
 assert(target.Original(Kind::Entity,decoded.states[2]).words==Words({0xfedcba98U,-1}));
 const auto count=target.ActiveCount(),slots=target.SlotCount();
 auto bad=input;bad.back().words.id=999999;
 assert(DecodeBatch(target,bad,records).status==Status::InvalidId&&target.ActiveCount()==count&&target.SlotCount()==slots);
 bad=input;bad[1].kind=Kind::Player;
 assert(DecodeBatch(target,bad,records).status==Status::AliasMismatch&&target.ActiveCount()==count);
 bad={{Kind::Player,0x400,ea.words}};assert(DecodeBatch(target,bad,records).status==Status::WrongKind&&target.ActiveCount()==count);
 assert(DecodeBatch(target,input,{}).status==Status::InvalidId&&target.ActiveCount()==count);
 auto invalidRecords=records;invalidRecords[0].original.marker=100000;
 assert(DecodeBatch(target,input,invalidRecords).status==Status::InvalidMarker&&target.ActiveCount()==count);
 const std::vector<StateInput> legacy={{Kind::Entity,0x500,{0xffffffffU,-1}},{Kind::Familiar,0x600,{77,kHijacked}}};
 const auto old=DecodeBatch(target,legacy,{},ReadMode::Legacy);
 assert(old.status==Status::Ok&&!old.ids[0].sourceId&&!old.ids[1].sourceId);
 assert(target.Original(Kind::Familiar,old.states[1]).words==Words({77,kHijacked}));
}
'''
class SaveStateCodecTests(unittest.TestCase):
 def test_roundtrip_aliases_independent_copies_and_fail_closed_validation(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'test.cpp').write_text(DRIVER)
   args=['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(ROOT/'runtime/src'),str(p/'test.cpp'),str(ROOT/'runtime/src/application/repentogon/entity_save_state_ids.cpp'),str(ROOT/'runtime/src/application/repentogon/entity_save_state_codec.cpp'),str(ROOT/'runtime/src/application/repentogon/entity_save_state_file.cpp'),'-o',str(p/'test')]
   r=subprocess.run(args,capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'test')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
