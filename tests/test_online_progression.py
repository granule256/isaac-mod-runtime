from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

HARNESS = r'''
#include "online_progression.hpp"
#include <cassert>
#include <limits>
namespace p = isaac::runtime::online_progression;
int main() {
    p::Snapshot a{}, b{};
    a.achievements[4] = b.achievements[4] = 1;
    a.achievements[12] = 1; b.achievements[15] = 1;
    a.events[30] = 9; b.events[30] = 3;
    a.events[31] = 2; b.events[31] = 7;
    a.events[21] = 4; b.events[21] = 3;
    a.collection[10] = b.collection[10] = 1;
    a.collection[11] = 1;
    a.bosses[5] = b.bosses[5] = 1;
    a.bosses[6] = 1;
    a.levels[2] = 10; b.levels[2] = 5;
    a.cutscenes[2] = -1; b.cutscenes[2] = 2;
    auto common = a;
    p::Intersect(common, b);
    assert(common.achievements[4] && !common.achievements[12] && !common.achievements[15]);
    assert(common.events[30] == 3 && common.events[31] == 2);
    assert(common.collection[10] && !common.collection[11]);
    assert(common.bosses[5] && !common.bosses[6]);
    assert(common.levels[2] == 5 && common.cutscenes[2] == -1);
    assert(p::kWireBytes == 3680);
    auto reverse = b; p::Intersect(reverse, a);
    assert(p::Encode(common) == p::Encode(reverse));
    p::Intersect(common, common);
    assert(p::Encode(common) == p::Encode(reverse));
    const auto wire = p::Encode(common);
    p::Snapshot restored{};
    assert(p::Decode(wire.data(), wire.size(), restored));
    assert(p::Encode(restored) == wire);
    assert(!p::Decode(wire.data(), wire.size()-1, restored));
    auto bad = wire; bad[0] = 99;
    assert(!p::Decode(bad.data(), bad.size(), restored));
    assert(p::Encode(restored) == wire); // failed decode is atomic
    p::Snapshot personal = a;
    personal.events[30] = 2;
    personal.events[50] = 100;
    personal.events[21] = 10;
    auto earned = common;
    earned.achievements[15] = 1;
    earned.events[30] = 1;
    earned.events[50] = common.events[50] + 4;
    earned.events[21] = common.events[21] - 1;
    p::EventRules rules{};
    rules.maximum[30] = true;
    auto saved = p::MergeEarned(personal, common, earned, rules);
    assert(saved.achievements[12] && saved.achievements[15]);
    assert(saved.events[30] == 2 && saved.events[50] == 104);
    assert(saved.events[21] == 9);
    p::Snapshot allowances = personal, start = common, finish = common;
    allowances.events[114] = 5;
    start.events[114] = 2; finish.events[114] = 0;
    auto consumed = p::MergeEarned(allowances, start, finish, rules);
    assert(consumed.events[114] == 3); // Only this run's allowance was consumed.
    auto again = p::MergeEarned(saved, earned, earned, rules);
    assert(p::Encode(again) == p::Encode(saved));
    p::Transfer transfer;
    assert(transfer.Begin(7, wire.size(), p::Checksum(wire)));
    assert(!transfer.Finish(7, restored));
    // Out-of-order chunks, exact retransmits and missing chunk detection.
    for (std::size_t i = p::kChunkCount; i-- > 0;) {
        auto hex = p::ChunkHex(wire, i);
        assert(transfer.Chunk(7, i, hex));
        assert(transfer.Chunk(7, i, hex));
    }
    assert(!transfer.Chunk(8, 0, p::ChunkHex(wire,0)));
    auto changed = p::ChunkHex(wire,0); changed[3] = changed[3] == '1' ? '0' : '1';
    assert(!transfer.Chunk(7,0,changed));
    assert(transfer.Finish(7,restored));
    assert(p::Encode(restored) == wire);
    assert(!transfer.Begin(0, wire.size(),p::Checksum(wire)));
    assert(!transfer.Begin(8, wire.size()+1,p::Checksum(wire)));
}
'''

class OnlineProgressionTests(unittest.TestCase):
    def test_intersection_codec_and_atomic_transfer(self):
        header = ROOT / 'runtime/source/online_progression.hpp'
        self.assertTrue(header.exists(), 'shared progression implementation is missing')
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp)/'test.cpp'; binary = Path(tmp)/'test'
            source.write_text(HARNESS)
            subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(header.parent),str(source),'-o',str(binary)], check=True)
            subprocess.run([str(binary)],check=True)

if __name__ == '__main__': unittest.main()
