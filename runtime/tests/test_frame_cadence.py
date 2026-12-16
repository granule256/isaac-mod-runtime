from pathlib import Path
import subprocess
import tempfile
import unittest


class FrameCadenceTest(unittest.TestCase):
    def test_source_rate_hysteresis_and_display_backpressure(self):
        source = r'''
#include "application/shader/frame_cadence.hpp"
#include <cassert>
int main() {
    isaac::runtime::FrameCadence c;
    std::uint64_t t = 1;
    assert(!c.Advance(t));
    auto window = [&](unsigned hz, unsigned late = 0) {
        for (unsigned i = 0; i < 24; ++i) {
            if (i < late) ++c.lateSubmits;
            c.Advance(t += c.frequency / hz);
        }
        return c.enabled;
    };
    assert(!window(60));
    assert(window(32));
    assert(window(42));
    assert(!window(60));
    assert(!window(42));
    assert(window(24));
    assert(window(22));
    assert(!window(16));
    assert(!window(22));
    assert(window(30));
    assert(window(30, 5));
    assert(!window(30, 6));
    assert(!window(60));
    assert(window(30));
    assert(!c.Advance(t += c.frequency / 10));
    assert(window(30));
    assert(!c.Advance(t));
}
'''
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'cadence'
            includes = Path(__file__).resolve().parents[1] / 'src'
            subprocess.run(['c++', '-std=c++20', '-I', includes, '-x', 'c++', '-', '-o', exe],
                           input=source, text=True, check=True)
            subprocess.run([exe], check=True)
