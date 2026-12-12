#pragma once

#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Native HistoryItem value shared by History and cached HistoryHUD snapshots.
struct RepentogonHistoryItemValue {
    std::int32_t time;
    std::uint8_t isTrinket;
    std::uint8_t padding[3];
    std::int32_t itemID;
    std::int32_t levelStage;
    std::int32_t stageType;
    std::int32_t roomType;
    std::int32_t itemPoolType;
};
static_assert(sizeof(RepentogonHistoryItemValue)==0x1c);
void PushRepentogonHistoryItem(lua_State*,const RepentogonHistoryItemValue&);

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
