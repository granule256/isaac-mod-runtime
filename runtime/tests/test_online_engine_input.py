"""Online input seam contract and inactive-build behavior."""

import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
SRC = ROOT / "runtime" / "src"
POLL = SRC / "infrastructure" / "gotslot" / "input_poll_pointer_hook.cpp"
LIFECYCLE = SRC / "infrastructure" / "gotslot" / "console_lifecycle_hook.cpp"

ACTIVE_DRIVER = r'''
#include "online_engine_input.hpp"
#include "online_game_random.hpp"

#include <cassert>
#include <cstdint>
#include <thread>
#include <vector>

using namespace isaac::runtime::online_engine_input;

namespace {
bool receive = true;
std::int16_t hostAxis = 16384;

bool Provider(std::uint32_t expected, InputFrame* frame, void*) noexcept {
    if (!receive) return false;
    assert(frame != nullptr);
    frame->frame = expected;
    frame->controllers[0].buttons = 0x3ffffu;
    frame->controllers[0].actions = 0xffffffu;
    frame->controllers[0].left_x = hostAxis;
    frame->controllers[1].buttons = 0x00001u;
    frame->controllers[1].actions = 0x00001u;
    frame->controllers[1].right_y = -16384;
    return true;
}
}

int main() {
    namespace random = isaac::runtime::online_game_random;
    random::Seed(5489);
    const auto offline = +[]() noexcept -> std::uint64_t { return 42; };
    assert(random::Next(offline) == 42);
    {
        random::Scope simulation;
        assert(random::Next(offline) == 3499211612u);
        std::thread other([&] { assert(random::Next(offline) == 42); });
        other.join();
        {
            random::Scope nested;
            assert(random::Next(offline) == 581869302u);
        }
        assert(random::Next(offline) == 3890346734u);
    }
    assert(random::Next(offline) == 42);
    random::Seed(5489);
    {
        random::Scope rematch;
        assert(random::Next(offline) == 3499211612u);
    }

    static_assert(kCompiledIn);
    static_assert(kPlayerSlotCount == 2);
    static_assert(kEngineActionCount == 24);

    ControllerFrame bad{};
    bad.buttons = 1u << 18u;
    assert(!ValidControllerFrame(bad));
    bad = {};
    bad.actions = 1u << 24u;
    assert(!ValidControllerFrame(bad));
    bad = {};
    bad.left_x = -32768;
    assert(!ValidControllerFrame(bad));
    bad = {};
    bad.left_x = 32767;
    bad.right_y = -32767;
    assert(ValidControllerFrame(bad));
    const auto directions = detail::ControllerActions({0, 1u << 8, 16384, -8192, -32767, 0});
    assert(directions[0] == 0.0f && directions[1] > 0.49f);
    assert(directions[2] > 0.24f && directions[3] == 0.0f);
    assert(directions[4] == 1.0f && directions[5] == 0.0f);
    assert(directions[8] == 1.0f && directions[18] == directions[1]);

    RunStartContract contract{};
    assert(!ValidRunStartContract(contract));
    contract.start_seed = 0x12345678u;
    contract.player_mask = 0x3u;
    contract.player_types[0] = 0;
    contract.player_types[1] = 1;
    assert(ValidRunStartContract(contract));
    contract.player_mask = 0x4u;
    assert(!ValidRunStartContract(contract));

    std::vector<std::uint8_t> image(kGameManagerGlobalSlotOffset + sizeof(std::uintptr_t));
    std::vector<std::uint8_t> manager(0x36D44);
    const auto managerAddress = reinterpret_cast<std::uintptr_t>(manager.data());
    const auto managerSlot = reinterpret_cast<std::uintptr_t>(&managerAddress);
    std::memcpy(image.data() + kGameManagerGlobalSlotOffset, &managerSlot, sizeof(managerSlot));
    const auto nativeTick = [&](std::uint32_t tick) {
        std::memcpy(manager.data() + 0x36D40, &tick, sizeof(tick));
        AfterNativePoll(nullptr);
    };
    assert(BindEngineImage(reinterpret_cast<std::uintptr_t>(image.data())));
    SetFrameSource(&Provider, nullptr);
    AfterNativePoll(nullptr);
    assert(Snapshot().frame == FrameStatus::Ready);
    assert(Snapshot().received_frame == 0u);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    assert(!AllowGameInterpolate());
    EndGameUpdate();
    assert(ExpectedFrame() == 1u);
    // The odd tick still simulates the committed pad while the next pair is missing.
    receive = false;
    nativeTick(1);
    assert(Snapshot().frame == FrameStatus::Waiting);
    assert(detail::ControllersForGameTick()[0].left_x == 16384);
    assert(AllowGameInput(nullptr));
    assert(AllowGameInterpolate());
    assert(!AllowGameInterpolate());
    nativeTick(2);
    assert(!AllowGameInput(nullptr));
    assert(!BeginGameUpdate(nullptr));

    // A frame arriving on the odd tick after an update stall waits for the even tick.
    receive = true;
    hostAxis = -16384;
    nativeTick(3);
    assert(Snapshot().received_frame == 1u);
    assert(detail::ControllersForGameTick()[0].left_x == 0);
    assert(!AllowGameInput(nullptr));
    assert(!AllowGameInterpolate());
    nativeTick(4);
    assert(detail::ControllersForGameTick()[0].left_x == -16384);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    EndGameUpdate();

    // An early future pad cannot replace the pad used for the interpolation step.
    hostAxis = 0;
    nativeTick(5);
    assert(Snapshot().received_frame == 2u);
    assert(detail::ControllersForGameTick()[0].left_x == -16384);
    assert(AllowGameInput(nullptr));
    assert(AllowGameInterpolate());

    ClearFrameSource();
    assert(Snapshot().frame == FrameStatus::Inactive);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    EndGameUpdate();
    assert(AllowGameInterpolate());
}
'''

INACTIVE_DRIVER = r'''
#include "online_engine_input.hpp"

#include <cassert>

using namespace isaac::runtime::online_engine_input;

int main() {
    static_assert(!kCompiledIn);
    BeforeNativePoll(nullptr);
    AfterNativePoll(nullptr);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    EndGameUpdate();
    assert(AllowGameInterpolate());
}
'''


class OnlineEngineInputTests(unittest.TestCase):
    def _compile(self, driver: str, *flags: str):
        with tempfile.TemporaryDirectory(prefix="isaac-online-input-") as directory:
            path = Path(directory)
            source = path / "driver.cpp"
            binary = path / "driver"
            source.write_text(driver.lstrip(), encoding="utf-8")
            build = subprocess.run(
                [
                    "c++",
                    "-std=c++23",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-pthread",
                    *flags,
                    "-I",
                    str(SOURCE),
                    "-I",
                    str(SRC),
                    str(source),
                    "-o",
                    str(binary),
                ],
                text=True,
                capture_output=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_active_interface_state_machine(self):
        self._compile(ACTIVE_DRIVER, "-DISAAC_RUNTIME_ONLINE_INPUT=1")

    def test_default_build_is_inactive(self):
        self._compile(INACTIVE_DRIVER)

    def test_native_coop_spawn_finalizes_after_controller_binding(self):
        implementation = (SOURCE / "online_engine_input.hpp").read_text(encoding="utf-8")
        bind = implementation.split("inline bool BindPlayersForContract(", 1)[1]
        bind = bind.split("inline void DeactivateNative(", 1)[0]
        self.assertIn("kInitCoPlayerPostLevelStatsOffset = 0x29BA8C", implementation)
        self.assertLess(bind.index("setController(engine_memory::AsObject(player1)"),
                        bind.index("initPostLevelStats(spawnedPlayer)"))
        self.assertIn("if (spawnedPlayer != nullptr)", bind)
        self.assertLess(bind.index("assignHud(engine_memory::AsObject(gameAddress"),
                        bind.index("initPostLevelStats(spawnedPlayer)"))
        self.assertIn("detail::GuardImage(imageBase, detail::kInitCoPlayerPostLevelStatsOffset",
                      implementation)

    def test_existing_hooks_own_the_seam(self):
        poll = POLL.read_text(encoding="utf-8")
        lifecycle = LIFECYCLE.read_text(encoding="utf-8")
        self.assertIn('#include "online_engine_input.hpp"', poll)
        self.assertIn('#include "online_engine_input.hpp"', lifecycle)
        self.assertLess(
            poll.index("online_engine_input::BeforeNativePoll(manager)"),
            poll.index("CurrentInputPollOriginal()(manager)"),
        )
        self.assertLess(
            poll.index("online_engine_input::AfterNativePoll(manager)"),
            poll.index("NativeFrameClock::CompleteInputPoll()"),
        )
        self.assertIn("online_engine_input::AllowGameInput(game)", lifecycle)
        self.assertIn("online_engine_input::BeginGameUpdate(game)", lifecycle)
        self.assertIn("online_engine_input::EndGameUpdate()", lifecycle)
        self.assertIn("online_engine_input::AllowGameInterpolate()", lifecycle)


if __name__ == "__main__":
    unittest.main()
