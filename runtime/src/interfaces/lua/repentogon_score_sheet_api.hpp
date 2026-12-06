#pragma once

#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Publishes the REPENTOGON global ScoreSheet table. The pinned Switch build
// embeds the 0x140-byte object at Game + 0x26fc10; getters/setters use the
// verified scalar offsets, while Calculate and AddFinishedStage call guarded
// engine entries.
int RegisterRepentogonScoreSheetApi(lua_State* state);

extern const RepentogonBatch kRepentogonScoreSheetBatch;

#if !defined(__SWITCH__)
struct RepentogonScoreSheetNativeTestBindings {
    void (*calculate)(void* scoreSheet){};
    void (*addFinishedStage)(void* scoreSheet, int stage, int stageType,
                             std::uint32_t time){};
};

void SetRepentogonScoreSheetNativeTestBindings(
    RepentogonScoreSheetNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
