#pragma once

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Restores the REPENTOGON EntityPlayer.GetHistory, History, and HistoryItem
// families from the pinned Switch layout and values.
int RegisterRepentogonHistoryApi(lua_State* state);

extern const RepentogonBatch kRepentogonHistoryBatch;

#if !defined(__SWITCH__)
struct RepentogonHistoryNativeTestBindings {
    bool (*removeHistoryItemByIndex)(void* history, int index){};
};

void SetRepentogonHistoryNativeTestBindings(
    RepentogonHistoryNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
