#pragma once
#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {
int RepentogonPersistentGameDataGetEventCounter(lua_State* state);
int RepentogonPersistentGameDataIsItemInCollection(lua_State* state);
int RepentogonPersistentGameDataUnlocked(lua_State* state);
int RepentogonPersistentGameDataTryUnlock(lua_State* state);
int RepentogonPersistentGameDataUnlock(lua_State* state);
void ResetRepentogonAchievementState() noexcept;
// Private VM ownership only; does not publish any Lua global. Real mark
// producers share the PersistentGameData custom-achievement/notification owner.
void PrepareRepentogonCompletionTracker(lua_State*) noexcept;
void RepentogonTrackCompletionMark(void*, int mark, int player) noexcept;
#if !defined(__SWITCH__)
struct RepentogonAchievementNativeTestBindings {
    std::uintptr_t unlocked{}, tryUnlock{};
    std::uintptr_t manager{};
};
void SetRepentogonAchievementNativeTestBindings(RepentogonAchievementNativeTestBindings) noexcept;
#endif
}
