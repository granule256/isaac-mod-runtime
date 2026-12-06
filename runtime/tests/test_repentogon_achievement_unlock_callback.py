"""Host regression for the post-success MC_POST_ACHIEVEMENT_UNLOCK runner."""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


RUNTIME_ROOT = Path(__file__).resolve().parents[1]
SOURCE_ROOT = RUNTIME_ROOT / "source"


DRIVER = r'''
#include "repentogon_achievement_unlock_callback.hpp"

#include <cassert>
#include <cstdint>

using namespace isaac::runtime::repentogon;

static int phase;
static int unlockCalls;
static int listenCalls;
static int dispatchCalls;
static int filterSeen;
static int argumentSeen;
static bool unlockResult;
static bool listenResult;

static bool Unlock(void* object, std::int32_t achievementId) {
    assert(object == reinterpret_cast<void*>(0x1234));
    assert(achievementId == 7);
    assert(phase == 0);
    ++unlockCalls;
    phase = 1;
    return unlockResult;
}

static bool Listen(std::uint32_t callbackId) {
    assert(callbackId == kAchievementUnlockCallbackId);
    assert(phase == 1);
    ++listenCalls;
    return listenResult;
}

static void Dispatch(std::uint32_t callbackId, std::int32_t filter,
                     std::int32_t achievementId) {
    assert(callbackId == kAchievementUnlockCallbackId);
    assert(filter == 7);
    assert(achievementId == 7);
    assert(phase == 1);
    ++dispatchCalls;
    filterSeen = filter;
    argumentSeen = achievementId;
}

static void Reset() {
    phase = 0;
    unlockCalls = 0;
    listenCalls = 0;
    dispatchCalls = 0;
    filterSeen = 0;
    argumentSeen = 0;
    unlockResult = true;
    listenResult = true;
}

int main() {
    static_assert(kAchievementUnlockCallbackId == 1476);
    static_assert(kPersistentGameDataTryUnlockOffset == 0x4393d0);
    static_assert(kPersistentGameDataUnlockAchievementOffset == 0x4375f0);
    static_assert(kPersistentGameDataTryUnlockGuard[0] == 0xfd);
    static_assert(kPersistentGameDataUnlockAchievementGuard[0] == 0xc1);

    void* object = reinterpret_cast<void*>(0x1234);
    AchievementUnlockCallbackBindings bindings{Unlock, Listen, Dispatch};

    Reset();
    assert(RunAchievementUnlockCallback(object, 7, bindings));
    assert(unlockCalls == 1);
    assert(listenCalls == 1);
    assert(dispatchCalls == 1);
    assert(filterSeen == 7);
    assert(argumentSeen == 7);

    Reset();
    unlockResult = false;
    assert(!RunAchievementUnlockCallback(object, 7, bindings));
    assert(unlockCalls == 1);
    assert(listenCalls == 0);
    assert(dispatchCalls == 0);

    Reset();
    AchievementUnlockCallbackBindings missingNative{};
    missingNative.listening = Listen;
    missingNative.dispatch = Dispatch;
    assert(!RunAchievementUnlockCallback(object, 7, missingNative));
    assert(unlockCalls == 0);
    assert(listenCalls == 0);
    assert(dispatchCalls == 0);

    Reset();
    bindings.listening = nullptr;
    assert(RunAchievementUnlockCallback(object, 7, bindings));
    assert(unlockCalls == 1);
    assert(dispatchCalls == 0);

    Reset();
    bindings.listening = Listen;
    listenResult = false;
    assert(RunAchievementUnlockCallback(object, 7, bindings));
    assert(unlockCalls == 1);
    assert(listenCalls == 1);
    assert(dispatchCalls == 0);

    return 0;
}
'''


class AchievementUnlockCallbackTests(unittest.TestCase):
    def test_runner_dispatches_only_after_success(self):
        compiler = shutil.which("clang++") or shutil.which("c++")
        if compiler is None:
            self.skipTest("no C++ compiler")

        with tempfile.TemporaryDirectory(prefix="repentogon-1476-") as folder:
            root = Path(folder)
            source = root / "runner_test.cpp"
            binary = root / "runner_test"
            source.write_text(DRIVER, encoding="ascii")
            command = [
                compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                "-I", str(SOURCE_ROOT), str(source), "-o", str(binary),
            ]
            build = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
