"""ESSM sidecars use the pinned PC format and validate before allocating."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
DRIVER = r'''
#include "application/repentogon/entity_save_state_file.hpp"
#include <array>
#include <cassert>
#include <cstring>
using namespace isaac::runtime::save_state_ids;
int main() {
    const std::array<Words,2> fields={Words{0xfedcba98U,-1},Words{0x80000001U,0x5247}};
    const auto encoded=EncodeFile(fields,0x12345678);
    assert(encoded.status==FileStatus::Ok&&encoded.bytes.size()==36);
    const std::array<unsigned char,36> pcBytes={
      1,0,0,0,0x78,0x56,0x34,0x12,0x54,0x4e,0x45,0x73,2,0,0,0,
      0x98,0xba,0xdc,0xfe,0xff,0xff,0xff,0xff,1,0,0,0x80,0x47,0x52,0,0,
      0x54,0x4e,0x45,0x65};
    assert(std::memcmp(encoded.bytes.data(),pcBytes.data(),pcBytes.size())==0);
    const auto decoded=DecodeFile(pcBytes,0x12345678,2);
    assert(decoded.status==FileStatus::Ok&&decoded.fields.size()==2);
    assert(decoded.fields[0]==fields[0]&&decoded.fields[1]==fields[1]);
    for(std::size_t n=0;n<pcBytes.size();++n)
      assert(DecodeFile(std::span{pcBytes}.first(n),0x12345678).status!=FileStatus::Ok);
    assert(DecodeFile(pcBytes,9).status==FileStatus::Checksum);
    assert(DecodeFile(pcBytes,0x12345678,3).status==FileStatus::Count);
    auto bad=pcBytes;bad[0]=2;
    assert(DecodeFile(bad,0x12345678).status==FileStatus::Version);
    bad=pcBytes;bad[8]=0;
    assert(DecodeFile(bad,0x12345678).status==FileStatus::Section);
    bad=pcBytes;bad[32]=0;
    assert(DecodeFile(bad,0x12345678).status==FileStatus::Section);
    bad=pcBytes;bad[12]=0xff;bad[13]=0xff;bad[14]=0xff;bad[15]=0xff;
    assert(DecodeFile(bad,0x12345678).status==FileStatus::Count);
    const auto empty=EncodeFile({},17);
    assert(empty.status==FileStatus::Ok&&empty.bytes.size()==20);
    assert(DecodeFile(empty.bytes,17).fields.empty());
    std::vector<Words> large(kMaxFileStates+1);
    assert(EncodeFile(large,0).status==FileStatus::Count);
    large.resize(kMaxFileStates);
    const auto limit=EncodeFile(large,0);
    assert(limit.status==FileStatus::Ok);
    assert(DecodeFile(limit.bytes,0,kMaxFileStates).fields.size()==kMaxFileStates);
    // PC allows later sections after the entity footer.
    auto extended=encoded.bytes;extended.push_back(0xaa);
    assert(DecodeFile(extended,0x12345678).status==FileStatus::Ok);
}
'''


class EntitySaveStateFileTests(unittest.TestCase):
    def test_pc_bytes_roundtrip_limits_and_corruption(self):
        with tempfile.TemporaryDirectory() as folder:
            p = Path(folder)
            (p / "test.cpp").write_text(DRIVER)
            result = subprocess.run([
                "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-I", str(ROOT / "runtime/src"), str(p / "test.cpp"),
                str(ROOT / "runtime/src/application/repentogon/entity_save_state_file.cpp"),
                "-o", str(p / "test"),
            ], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(p / "test")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
