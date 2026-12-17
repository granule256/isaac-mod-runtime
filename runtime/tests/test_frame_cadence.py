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
    using isaac::runtime::MissedRender;
    static_assert(!MissedRender(70, 70));
    static_assert(!MissedRender(70, 71));
    static_assert(MissedRender(70, 72));
    static_assert(!MissedRender(70, 73));
    static_assert(!MissedRender(70, 1));
    using isaac::runtime::LatePredictionSlot;
    using isaac::runtime::SecondPredictionSlot;
    constexpr unsigned ms=19200;
    static_assert(LatePredictionSlot(3,12*ms,false));
    static_assert(!LatePredictionSlot(3,12*ms-1,false));
    static_assert(!LatePredictionSlot(3,22*ms+1,false));
    static_assert(!LatePredictionSlot(3,16*ms,true));
    static_assert(!LatePredictionSlot(4,16*ms,false));
    static_assert(SecondPredictionSlot(4,29*ms,14*ms,false));
    static_assert(!SecondPredictionSlot(4,32*ms,14*ms-1,false));
    static_assert(!SecondPredictionSlot(4,29*ms-1,16*ms,false));
    static_assert(!SecondPredictionSlot(4,40*ms+1,20*ms,false));
    static_assert(!SecondPredictionSlot(4,32*ms,16*ms,true));
    static_assert(!SecondPredictionSlot(3,32*ms,16*ms,false));
    static_assert(!SecondPredictionSlot(5,32*ms,16*ms,false));
    constexpr isaac::runtime::PredictionScene room{4, 2, false};
    static_assert(room.Continues({4, 2, false}));
    static_assert(!room.Continues({5, 2, false})); // same-index reload
    static_assert(!room.Continues({4, 3, false})); // regenerated floor
    static_assert(!room.Continues({4, 2, true}));
    static_assert(!isaac::runtime::PredictionScene{4, 2, true}.Continues(room));
    using isaac::runtime::PredictionFocus;
    constexpr auto focus=PredictionFocus::FromScreen(213,60,426,240);
    static_assert(focus.valid && focus.x==0.5f && focus.y==0.25f);
    static_assert(!PredictionFocus::FromScreen(427,60,426,240).valid);
    static_assert(!PredictionFocus::FromScreen(0,0,0,240).valid);
    static_assert(!PredictionFocus{}.AllowsTurn(true,false,false,15*ms));
    static_assert(focus.AllowsTurn(true,false,false,22*ms));
    static_assert(!focus.AllowsTurn(true,false,false,22*ms+1));
    static_assert(!focus.AllowsTurn(false,false,false,15*ms));
    static_assert(!focus.AllowsTurn(true,true,false,19*ms));
    static_assert(focus.AllowsTurn(true,true,false,18*ms,true));
    static_assert(focus.AllowsTurn(true,true,false,22*ms,true));
    static_assert(!focus.AllowsTurn(true,true,false,18*ms-1,true));
    static_assert(!focus.AllowsTurn(true,true,false,22*ms+1,true));
    static_assert(!focus.AllowsTurn(true,true,true,19*ms,true));
    static_assert(!focus.AllowsTurn(false,true,false,19*ms,true));
    static_assert(!PredictionFocus{}.AllowsTurn(true,true,false,19*ms,true));
    static_assert(focus.AllowsTurn(true,false,true,35*ms));
    static_assert(!focus.AllowsTurn(true,false,true,40*ms+1));
    isaac::runtime::PredictionInput input;
    input.Observe(0);
    assert(!input.Consume());
    input.Observe(1);
    input.Observe(1);
    assert(input.Consume());
    input.Observe(1);
    assert(!input.Consume());
    input.Observe(2);
    assert(input.Consume());
    input.Observe(0);
    assert(input.Consume());
    input.Observe(16);
    input.Observe(0);
    assert(input.Consume());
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
    auto combat = [&](unsigned hz, unsigned late = 0) {
        for (unsigned i = 0; i < 12; ++i) {
            if (i < late) ++c.lateSubmits;
            c.Advance(t += c.frequency / hz, true);
        }
        return c.enabled;
    };
    assert(!combat(60));
    assert(combat(54));
    assert(combat(30, 7));
    assert(!c.Advance(t += c.frequency / 30));
    for (int i = 0; i < 24; ++i) c.Advance(t += c.frequency / 30, false, 258);
    assert(c.enabled);
    assert(c.Advance(t += c.frequency / 30, false, 38));
    assert(!c.Advance(t += c.frequency / 30, false, 2));
    assert(!window(54));
    assert(combat(51));
    assert(!combat(16));
    auto crowded=[&](unsigned hz,bool sustain) {
        for(unsigned i=0;i<12;++i)c.Advance(t+=c.frequency/hz,true,256,sustain);
        return c.enabled;
    };
    assert(!crowded(22,false));
    assert(crowded(22,true));
    assert(crowded(19,true));
    assert(!crowded(17,true));
    assert(!crowded(19,true));
    assert(!combat(22));
    assert(!combat(60));
    for (unsigned i = 0; i < 18; ++i) c.Advance(t += c.frequency / 52);
    assert(c.Advance(t += c.frequency / 52, true));
    assert(!c.Advance(t += c.frequency / 10, true));
}
'''
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'cadence'
            includes = Path(__file__).resolve().parents[1] / 'src'
            subprocess.run(['c++', '-std=c++20', '-I', includes, '-x', 'c++', '-', '-o', exe],
                           input=source, text=True, check=True)
            subprocess.run([exe], check=True)
