"""PC sidecars recover original fields using the actual native carrier kinds."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
DRIVER=r'''
#include "application/repentogon/entity_save_state_codec.hpp"
#include "application/repentogon/entity_save_state_file.hpp"
#include <cassert>
using namespace isaac::runtime::save_state_ids;
int main() {
 Store source;
 Words entity{0xffffffffU,-1},player{0x80000000U,0x12345678},familiar{77,-200000};
 source.HijackFresh(Kind::Entity,entity);source.HijackFresh(Kind::Player,player);
 source.HijackFresh(Kind::Familiar,familiar);
 Encoder encoder(source);
 const auto a=encoder.Encode(Kind::Entity,entity),b=encoder.Encode(Kind::Player,player),
            c=encoder.Encode(Kind::Familiar,familiar);
 std::vector<Words> original;
 for(const auto& record:encoder.Records())original.push_back(record.original);
 const auto file=EncodeFile(original,123);
 const std::vector<StateInput> input={
  {Kind::Entity,0x100,a.words},{Kind::Entity,0x100,a.words},
  {Kind::Entity,0x200,a.words},{Kind::Player,0x300,b.words},
  {Kind::Familiar,0x400,c.words}};
 Store target;Words existing{5,7};target.HijackFresh(Kind::Entity,existing);
 const auto restored=DecodeFileBatch(target,input,file.bytes,123);
 assert(restored.fileStatus==FileStatus::Ok&&restored.result.status==Status::Ok);
 assert(restored.result.states.size()==5&&restored.result.ids.size()==4&&target.ActiveCount()==5);
 assert(restored.result.states[0]==restored.result.states[1]);
 assert(restored.result.states[0]!=restored.result.states[2]);
 assert(target.Original(Kind::Entity,restored.result.states[0]).words==original[0]);
 assert(target.Original(Kind::Player,restored.result.states[3]).words==original[1]);
 assert(target.Original(Kind::Familiar,restored.result.states[4]).words==original[2]);
 const auto count=target.ActiveCount(),slots=target.SlotCount();
 const auto check=[&](auto& result,Status expected) {
  assert(result.result.status==expected&&result.result.ids.empty()&&
   target.ActiveCount()==count&&target.SlotCount()==slots);
 };
 auto bad=DecodeFileBatch(target,input,file.bytes,124);check(bad,Status::FileError);
 assert(bad.fileStatus==FileStatus::Checksum);
 auto truncated=file.bytes;truncated.pop_back();
 bad=DecodeFileBatch(target,input,truncated,123);check(bad,Status::FileError);
 auto wrong=input;wrong.back().words=a.words;
 bad=DecodeFileBatch(target,wrong,file.bytes,123);check(bad,Status::WrongKind);
 wrong=input;wrong.back().words.id=999;
 bad=DecodeFileBatch(target,wrong,file.bytes,123);check(bad,Status::InvalidId);
 wrong=input;wrong.back().words.marker=0;
 bad=DecodeFileBatch(target,wrong,file.bytes,123);check(bad,Status::Untracked);
 auto tooWide=original;tooWide[0].marker=100000;
 const auto invalidFile=EncodeFile(tooWide,123);
 bad=DecodeFileBatch(target,input,invalidFile.bytes,123);check(bad,Status::InvalidMarker);
 // No legacy interpretation when the sidecar is missing or corrupt.
 bad=DecodeFileBatch(target,input,{},123);check(bad,Status::FileError);
}
'''


class EntitySaveStateFileDecodeTests(unittest.TestCase):
    def test_native_kind_binding_aliases_and_fail_closed_file_errors(self):
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder);(p/'test.cpp').write_text(DRIVER)
            src=ROOT/'runtime/src/application/repentogon'
            r=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror',
                '-I',str(ROOT/'runtime/src'),str(p/'test.cpp'),
                str(src/'entity_save_state_ids.cpp'),str(src/'entity_save_state_codec.cpp'),
                str(src/'entity_save_state_file.cpp'),'-o',str(p/'test')],
                capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
            r=subprocess.run([str(p/'test')],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
