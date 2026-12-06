#pragma once

#include <cstdint>

namespace isaac::runtime {

struct RepentogonBatch;

extern const RepentogonBatch kRepentogonRoomLevelBatch;

#if !defined(__SWITCH__)
struct RepentogonRoomLevelNativeTestBindings {
    void (*triggerOutput)(void* room, std::uint32_t output){};
    int (*getShopItemPrice)(void* room, std::uint32_t variant,
                            std::uint32_t subtype, int shopItemID){};
    void (*triggerRestock)(void* room, int gridIndex, int shopIndex){};
    void (*saveState)(void* room){};
    bool (*isStageAvailable)(void* level, int stage, int stageType){};
    bool (*canSpawnDoorOutline)(void* level, int roomIndex,
                                std::uint32_t doorSlot){};
};

void SetRepentogonRoomLevelNativeTestBindings(
    RepentogonRoomLevelNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
