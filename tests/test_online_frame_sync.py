import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "runtime/source/online_frame_sync.hpp"


DRIVER = r"""
#include "online_frame_sync.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

using isaac::runtime::online_frame_sync::BeginResult;
using isaac::runtime::online_frame_sync::FrameSync;
using isaac::runtime::online_frame_sync::InputPacket;
using isaac::runtime::online_frame_sync::Pad;
using isaac::runtime::online_frame_sync::SubmitResult;

namespace sync = isaac::runtime::online_frame_sync;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::cerr << __FILE__ << ':' << __LINE__                            \
                      << ": CHECK failed: " #condition << '\n';                \
            return 1;                                                           \
        }                                                                       \
    } while (false)

static int DefaultsAndPadLayout() {
    static_assert(sync::kTickRateHz == 30);
    static_assert(sync::kMaxPlayers == 4);
    static_assert(sync::kInitialPlayerCount == 2);
    static_assert(sync::kMinInputDelayTicks == 1);
    static_assert(sync::kMaxInputDelayTicks == 5);
    static_assert(sync::kDefaultInputDelayTicks == 3);
    static_assert(sync::kMaxRemoteLeadTicks == 11);

    const auto pad = sync::PackPad(0x89ABCDEFU, -1, -128, 127, 1);
    CHECK((pad & 0xFFFFFFFFULL) == 0x89ABCDEFULL);
    CHECK(((pad >> 32U) & 0xFFU) == 0xFFU);
    CHECK(((pad >> 40U) & 0xFFU) == 0x80U);
    CHECK(((pad >> 48U) & 0xFFU) == 0x7FU);
    CHECK(((pad >> 56U) & 0xFFU) == 0x01U);
    CHECK(sync::PadButtons(pad) == 0x89ABCDEFU);
    CHECK(sync::PadLeftX(pad) == -1);
    CHECK(sync::PadLeftY(pad) == -128);
    CHECK(sync::PadRightX(pad) == 127);
    CHECK(sync::PadRightY(pad) == 1);

    FrameSync frame_sync;
    CHECK(!frame_sync.Active());
    CHECK(frame_sync.BeginGeneration(10) == BeginResult::Started);
    CHECK(frame_sync.Active());
    CHECK(frame_sync.Generation() == 10);
    CHECK(frame_sync.PlayerCount() == 2);
    CHECK(frame_sync.LocalPlayer() == 0);
    CHECK(frame_sync.InputDelayTicks() == 3);
    CHECK(frame_sync.CurrentFrame() == 0);
    CHECK(frame_sync.LocalTargetFrame() == 3);
    return 0;
}

static int ZeroInputWarmupBindsLocalFrameWhileWaiting() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(11, 2, 0, 3, 20) == BeginResult::Started);
    CHECK(frame_sync.CurrentFrame() == 20);
    CHECK(frame_sync.CanAdvance());

    const Pad first_input = sync::PackPad(1, 7, -8, 9, -10);
    const Pad waiting_input = sync::PackPad(3, 15, -16, 17, -18);
    const Pad replacement = sync::PackPad(2, 11, 12, 13, 14);
    CHECK(frame_sync.SubmitLocalInput(first_input) == SubmitResult::Accepted);
    CHECK(frame_sync.LocalTargetFrame() == 23);

    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 21);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 22);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 23);
    CHECK(!frame_sync.CanAdvance());

    CHECK(frame_sync.SubmitLocalInput(waiting_input) == SubmitResult::Accepted);
    CHECK(frame_sync.SubmitLocalInput(waiting_input) == SubmitResult::Duplicate);
    CHECK(frame_sync.SubmitLocalInput(replacement) ==
          SubmitResult::ConflictingDuplicate);
    CHECK(frame_sync.CurrentFrame() == 23);
    CHECK(frame_sync.LocalTargetFrame() == 26);
    return 0;
}

static int LocalInputWindowRollsAfterInitialDelay() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(12, 2, 0, 3, 0) == BeginResult::Started);

    for (std::uint64_t frame = 0; frame < 9; ++frame) {
        CHECK(frame_sync.SubmitLocalInput(
                  sync::PackPad(static_cast<std::uint32_t>(frame + 1U))) ==
              SubmitResult::Accepted);
        if (frame >= 3) {
            CHECK(frame_sync.SubmitRemoteInput(
                      {12, frame, 1, sync::PackPad(0x100U)}) ==
                  SubmitResult::Accepted);
        }
        CHECK(frame_sync.CanAdvance());
        CHECK(frame_sync.TryAdvance());
    }
    CHECK(frame_sync.CurrentFrame() == 9);
    CHECK(frame_sync.LocalTargetFrame() == 12);
    CHECK(frame_sync.SubmitLocalInput(sync::PackPad(0x200U)) ==
          SubmitResult::Accepted);
    return 0;
}

static int RejectsStaleFutureWrongGenerationAndConflicts() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(77, 2, 0, 3, 10) == BeginResult::Started);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 13);
    CHECK(frame_sync.RemoteHorizonFrame() == 20);

    const Pad a = sync::PackPad(0x100U, 0, 0, 0, 0);
    const Pad b = sync::PackPad(0x200U, 0, 0, 0, 0);
    CHECK(frame_sync.SubmitRemoteInput({77, 13, 1, a}) ==
          SubmitResult::Accepted);
    CHECK(frame_sync.SubmitRemoteInput({77, 13, 1, a}) ==
          SubmitResult::Duplicate);
    CHECK(frame_sync.SubmitRemoteInput({77, 13, 1, b}) ==
          SubmitResult::ConflictingDuplicate);
    CHECK(frame_sync.SubmitRemoteInput({77, 12, 1, a}) ==
          SubmitResult::StaleFrame);
    CHECK(frame_sync.SubmitRemoteInput({77, 20, 1, a}) ==
          SubmitResult::Accepted);
    CHECK(frame_sync.SubmitRemoteInput({77, 21, 1, a}) ==
          SubmitResult::FarFutureFrame);
    CHECK(frame_sync.SubmitRemoteInput({76, 13, 1, a}) ==
          SubmitResult::WrongGeneration);
    CHECK(frame_sync.SubmitRemoteInput({77, 13, 2, a}) ==
          SubmitResult::InvalidPlayer);
    CHECK(frame_sync.SubmitRemoteInput({77, 13, 0, a}) ==
          SubmitResult::Accepted);
    return 0;
}

static int DivergentSchedulingAllowsFullPeerLead() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(88, 2, 0, 3, 0) ==
          BeginResult::Started);

    for (std::uint64_t frame = 3; frame <= 7; ++frame) {
        CHECK(frame_sync.SubmitRemoteInput(
                  {88, frame, 1, sync::PackPad(
                       static_cast<std::uint32_t>(frame))}) ==
              SubmitResult::Accepted);
    }
    CHECK(frame_sync.SubmitRemoteInput({88, 8, 1, sync::PackPad(8)}) ==
          SubmitResult::FarFutureFrame);

    for (std::uint64_t frame = 3; frame <= 6; ++frame) {
        CHECK(frame_sync.SubmitLocalInput(
                  sync::PackPad(static_cast<std::uint32_t>(frame + 16U))) ==
              SubmitResult::Accepted);
        if (frame != 6)
            CHECK(frame_sync.TryAdvance());
    }
    CHECK(frame_sync.CurrentFrame() == 3);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 6);
    CHECK(frame_sync.CanAdvance());

    const auto pads = frame_sync.CurrentInputs();
    CHECK(pads[0] == sync::PackPad(22));
    CHECK(pads[1] == sync::PackPad(6));
    return 0;
}

static int MaximumRemoteWindowIsBounded() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(91, 2, 0, 5, 100) ==
          BeginResult::Started);
    CHECK(frame_sync.RemoteHorizonFrame() == 111);
    CHECK(frame_sync.SubmitRemoteInput(
              {91, 111, 1, sync::PackPad(0x111U)}) ==
          SubmitResult::Accepted);
    CHECK(frame_sync.SubmitRemoteInput(
              {91, 112, 1, sync::PackPad(0x112U)}) ==
          SubmitResult::FarFutureFrame);
    return 0;
}

static int AdvancesOnlyWhenEveryActivePlayerHasInput() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(31, 2, 0, 2, 0) == BeginResult::Started);

    const Pad local_zero = sync::PackPad(0x10U, 0, 0, 0, 0);
    CHECK(frame_sync.SubmitLocalInput(local_zero) == SubmitResult::Accepted);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 1);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 2);
    CHECK(!frame_sync.CanAdvance());
    CHECK(!frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 2);

    const auto waiting = frame_sync.CurrentInputs();
    CHECK(waiting[0] == local_zero);
    CHECK(waiting[1] == sync::kZeroInput);

    const Pad remote = sync::PackPad(0x20U, -4, 5, -6, 7);
    CHECK(frame_sync.SubmitRemoteInput({31, 2, 1, remote}) ==
          SubmitResult::Accepted);
    CHECK(frame_sync.CanAdvance());
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 3);
    CHECK(!frame_sync.CanAdvance());
    return 0;
}

static int NewGenerationClearsBufferedState() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(100, 2, 0, 1, 0) == BeginResult::Started);
    CHECK(frame_sync.SubmitLocalInput(sync::PackPad(1)) ==
          SubmitResult::Accepted);
    CHECK(frame_sync.SubmitRemoteInput({100, 1, 1, sync::PackPad(2)}) ==
          SubmitResult::Accepted);

    CHECK(frame_sync.BeginGeneration(200, 2, 0, 1, 50) ==
          BeginResult::Started);
    CHECK(frame_sync.Generation() == 200);
    CHECK(frame_sync.CurrentFrame() == 50);
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 51);
    CHECK(!frame_sync.CanAdvance());
    CHECK(frame_sync.SubmitRemoteInput({100, 51, 1, sync::PackPad(3)}) ==
          SubmitResult::WrongGeneration);
    CHECK(frame_sync.SubmitRemoteInput({200, 50, 1, sync::PackPad(3)}) ==
          SubmitResult::StaleFrame);

    CHECK(frame_sync.BeginGeneration(300, 4, 2, 1, 8) ==
          BeginResult::Started);
    CHECK(frame_sync.PlayerCount() == 4);
    CHECK(frame_sync.LocalPlayer() == 2);
    for (std::uint8_t player = 0; player < 4; ++player) {
        CHECK(frame_sync.SubmitRemoteInput(
                  {300, 9, player, sync::PackPad(player)}) ==
              SubmitResult::Accepted);
    }
    CHECK(frame_sync.TryAdvance());
    CHECK(frame_sync.CurrentFrame() == 9);
    CHECK(frame_sync.CanAdvance());
    return 0;
}

static int RejectsInvalidConfigurationAndStopsCleanly() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(1, 0) ==
          BeginResult::InvalidPlayerCount);
    CHECK(frame_sync.BeginGeneration(1, 5) ==
          BeginResult::InvalidPlayerCount);
    CHECK(frame_sync.BeginGeneration(1, 2, 2) ==
          BeginResult::InvalidLocalPlayer);
    CHECK(frame_sync.BeginGeneration(1, 2, 0, 0) ==
          BeginResult::InvalidDelay);
    CHECK(frame_sync.BeginGeneration(1, 2, 0, 6) ==
          BeginResult::InvalidDelay);
    CHECK(frame_sync.BeginGeneration(
              1, 2, 0, 1, std::numeric_limits<std::uint64_t>::max()) ==
          BeginResult::FrameOverflow);
    CHECK(!frame_sync.Active());

    CHECK(frame_sync.BeginGeneration(1) == BeginResult::Started);
    CHECK(frame_sync.SubmitLocalInput(sync::kZeroInput) ==
          SubmitResult::Accepted);
    frame_sync.Stop();
    CHECK(!frame_sync.Active());
    CHECK(frame_sync.SubmitLocalInput(sync::kZeroInput) ==
          SubmitResult::NotActive);
    CHECK(frame_sync.SubmitRemoteInput({1, 0, 1, 0}) ==
          SubmitResult::NotActive);
    CHECK(!frame_sync.TryAdvance());
    return 0;
}

static int SixtyHzDelayProfilesAreExplicit() {
    FrameSync frame_sync;
    CHECK(frame_sync.BeginGeneration(1, 2, 0, 2, 0, 60) ==
          BeginResult::InvalidDelay);
    CHECK(frame_sync.BeginGeneration(1, 2, 0, 5, 0, 60) ==
          BeginResult::InvalidDelay);
    CHECK(frame_sync.BeginGeneration(1, 2, 0, 3, 0, 60) ==
          BeginResult::Started);
    CHECK(frame_sync.InputCadenceHz() == 60);
    CHECK(frame_sync.InputDelayHalfSteps() == 3);
    CHECK(frame_sync.InputDelayMilliseconds() == 50);
    CHECK(frame_sync.LocalTargetFrame() == 3);
    CHECK(frame_sync.RemoteHorizonFrame() == 7);
    CHECK(frame_sync.BeginGeneration(2, 2, 0, 4, 10, 60) ==
          BeginResult::Started);
    CHECK(frame_sync.InputCadenceHz() == 60);
    CHECK(frame_sync.InputDelayHalfSteps() == 4);
    CHECK(frame_sync.InputDelayMilliseconds() == 66);
    CHECK(frame_sync.LocalTargetFrame() == 14);
    CHECK(frame_sync.RemoteHorizonFrame() == 19);
    frame_sync.Stop();
    CHECK(frame_sync.InputCadenceHz() == 30);
    return 0;
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    if (std::strcmp(argv[1], "defaults-and-pad-layout") == 0)
        return DefaultsAndPadLayout();
    if (std::strcmp(argv[1], "warmup-and-local-binding") == 0)
        return ZeroInputWarmupBindsLocalFrameWhileWaiting();
    if (std::strcmp(argv[1], "rolling-local-window") == 0)
        return LocalInputWindowRollsAfterInitialDelay();
    if (std::strcmp(argv[1], "packet-validation") == 0)
        return RejectsStaleFutureWrongGenerationAndConflicts();
    if (std::strcmp(argv[1], "advance-gate") == 0)
        return AdvancesOnlyWhenEveryActivePlayerHasInput();
    if (std::strcmp(argv[1], "divergent-scheduling") == 0)
        return DivergentSchedulingAllowsFullPeerLead();
    if (std::strcmp(argv[1], "maximum-remote-window") == 0)
        return MaximumRemoteWindowIsBounded();
    if (std::strcmp(argv[1], "generation-boundary") == 0)
        return NewGenerationClearsBufferedState();
    if (std::strcmp(argv[1], "configuration") == 0)
        return RejectsInvalidConfigurationAndStopsCleanly();
    if (std::strcmp(argv[1], "sixty-hz-delay") == 0)
        return SixtyHzDelayProfilesAreExplicit();
    std::cerr << "unknown test case\n";
    return 2;
}
"""


class OnlineFrameSyncTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp_dir = tempfile.TemporaryDirectory(prefix="online-frame-sync-")
        work = Path(cls.temp_dir.name)
        source = work / "driver.cpp"
        source.write_text(textwrap.dedent(DRIVER))
        cls.binary = work / "driver"
        result = subprocess.run(
            [
                "c++",
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-pedantic",
                "-fno-rtti",
                "-fno-exceptions",
                "-I" + str(HEADER.parent),
                str(source),
                "-o",
                str(cls.binary),
            ],
            capture_output=True,
            text=True,
        )
        if result.returncode != 0:
            raise AssertionError(result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temp_dir.cleanup()

    def run_case(self, name):
        result = subprocess.run(
            [str(self.binary), name],
            capture_output=True,
            text=True,
            timeout=2,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_defaults_and_pad_layout(self):
        self.run_case("defaults-and-pad-layout")

    def test_zero_input_warmup_preserves_local_binding(self):
        self.run_case("warmup-and-local-binding")

    def test_local_input_window_rolls_after_initial_delay(self):
        self.run_case("rolling-local-window")

    def test_rejects_invalid_packets_and_duplicates(self):
        self.run_case("packet-validation")

    def test_advance_waits_for_all_players(self):
        self.run_case("advance-gate")

    def test_divergent_scheduling_allows_full_peer_lead(self):
        self.run_case("divergent-scheduling")

    def test_maximum_remote_window_is_bounded(self):
        self.run_case("maximum-remote-window")

    def test_generation_boundary_clears_old_state(self):
        self.run_case("generation-boundary")

    def test_invalid_configuration_and_stop_are_nonblocking(self):
        self.run_case("configuration")

    def test_sixty_hz_delay_profiles_are_explicit(self):
        self.run_case("sixty-hz-delay")


if __name__ == "__main__":
    unittest.main()
