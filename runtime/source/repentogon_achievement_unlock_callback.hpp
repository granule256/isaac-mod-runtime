#pragma once

#include <array>
#include <cstdint>

namespace isaac::runtime::repentogon {

inline constexpr std::uint32_t kAchievementUnlockCallbackId = 1476;

// Native PersistentGameData::TryUnlock(eAchievement) -> bool.
// The first 16 bytes are the verified entry for the pinned Switch build.
inline constexpr std::uintptr_t kPersistentGameDataTryUnlockOffset = 0x4393d0;
inline constexpr std::array<std::uint8_t, 16> kPersistentGameDataTryUnlockGuard{
    0xfd, 0x7b, 0xbd, 0xa9, 0xf5, 0x0b, 0x00, 0xf9,
    0xfd, 0x03, 0x00, 0x91, 0xf4, 0x4f, 0x02, 0xa9};

// Native PersistentGameData::unlock_achievement(eAchievement).
// This function only tail-calls the logging import; it is not a second
// achievement state mutation path and must not dispatch callback 1476.
inline constexpr std::uintptr_t kPersistentGameDataUnlockAchievementOffset = 0x4375f0;
inline constexpr std::array<std::uint8_t, 16> kPersistentGameDataUnlockAchievementGuard{
    0xc1, 0x23, 0x00, 0xb0, 0x21, 0x74, 0x31, 0x91,
    0x40, 0x00, 0x80, 0x52, 0xb1, 0xe1, 0x08, 0x14};

using PersistentGameDataTryUnlockFn = bool (*)(void*, std::int32_t);
using AchievementUnlockListeningFn = bool (*)(std::uint32_t);
using AchievementUnlockDispatchFn = void (*)(std::uint32_t, std::int32_t,
                                             std::int32_t);

struct AchievementUnlockCallbackBindings {
    PersistentGameDataTryUnlockFn tryUnlock{};
    AchievementUnlockListeningFn listening{};
    AchievementUnlockDispatchFn dispatch{};
};

// Mirrors REPENTOGON's post callback contract: call the native method first,
// dispatch only when it returns true, and pass the achievement ID as both the
// optional filter and the callback argument. A missing dispatch binding is
// inert and never changes the native return value.
[[nodiscard]] inline bool RunAchievementUnlockCallback(
    void* persistentGameData, std::int32_t achievementId,
    const AchievementUnlockCallbackBindings& bindings) {
    if (bindings.tryUnlock == nullptr) {
        return false;
    }

    const bool unlocked = bindings.tryUnlock(persistentGameData, achievementId);
    if (!unlocked || bindings.listening == nullptr || bindings.dispatch == nullptr ||
        !bindings.listening(kAchievementUnlockCallbackId)) {
        return unlocked;
    }

    bindings.dispatch(kAchievementUnlockCallbackId, achievementId, achievementId);
    return true;
}

}  // namespace isaac::runtime::repentogon
