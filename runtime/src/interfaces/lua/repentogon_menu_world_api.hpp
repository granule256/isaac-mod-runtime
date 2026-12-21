#pragma once

#include <array>
#include <cstdint>
#include "domain/callback/completion_mark_transaction.hpp"
#include "domain/runtime/status.hpp"

struct lua_State;

namespace isaac::runtime {
class ISaveFilePort;

int RepentogonMenuManagerGetActiveMenu(lua_State* state);
int RepentogonMenuManagerSetActiveMenu(lua_State* state);
int RepentogonMenuManagerGetShadowSprite(lua_State* state);
int RepentogonMenuManagerIsActive(lua_State* state);
int RepentogonMenuManagerGetViewPosition(lua_State* state);
int RepentogonCollectionMenuGetSelectedPage(lua_State* state);
int RepentogonCollectionMenuGetSelectedElement(lua_State* state);
int RepentogonSaveMenuGetDeletePopupSprite(lua_State* state);
int RepentogonMainMenuGetContinueWidgetSprite(lua_State* state);
int RepentogonMainMenuGetGameMenuSprite(lua_State* state);
int RepentogonMainMenuGetSelectedElement(lua_State* state);
int RepentogonMainMenuSetSelectedElement(lua_State* state);
int RepentogonMenuManagerSetViewPosition(lua_State* state);

int RepentogonWorldToMenuPosition(lua_State* state);

int RepentogonRoomTransitionIsRenderingBossIntro(lua_State* state);
int RepentogonRoomTransitionGetVersusScreenSprite(lua_State* state);
int RepentogonRoomTransitionStartBossIntro(lua_State* state);

int RepentogonAmbushGetCurrentWave(lua_State* state);
int RepentogonNightmareSceneIsDogmaNightmare(lua_State* state);
int RepentogonNightmareSceneGetProgressBarSprite(lua_State* state);
int RepentogonNightmareSceneGetBackgroundSprite(lua_State* state);
int RepentogonGameIsPauseMenuOpen(lua_State* state);
int RepentogonPauseMenuGetState(lua_State* state);
int RepentogonMenuGetCurrentColorModifier(lua_State* state);
int RepentogonMenuGetTargetColorModifier(lua_State* state);
int RepentogonMenuGetColorModifierLerpAmount(lua_State* state);
int RepentogonGameGetPauseMenuState(lua_State* state);
int RepentogonPauseMenuSetState(lua_State* state);
int RepentogonPauseMenuGetSelectedElement(lua_State* state);
int RepentogonPauseMenuSetSelectedElement(lua_State* state);
int RepentogonIsaacGetString(lua_State* state);
int RepentogonPauseMenuGetSprite(lua_State* state);
int RepentogonPauseMenuGetStatsSprite(lua_State* state);
int RepentogonPauseMenuGetMyStuffSprite(lua_State* state);
int RepentogonPauseMenuGetCompletionMarksSprite(lua_State* state);
int RepentogonIsaacGetCompletionMark(lua_State* state);
int RepentogonIsaacGetCompletionMarks(lua_State* state);
int RepentogonIsaacSetCompletionMarks(lua_State* state);
int RepentogonIsaacSetCompletionMark(lua_State* state);
int RepentogonIsaacFillCompletionMarks(lua_State* state);
int RepentogonIsaacClearCompletionMarks(lua_State* state);

// A transaction binds the one completion owner to the current profile/slot.
// Keep this object alive while consuming Store(), including the record runner.
// Reset, profile/slot changes and callback reentry cannot redirect its writes.
class RepentogonCompletionMarkStore {
public:
    [[nodiscard]] Status Begin() noexcept;
    [[nodiscard]] completion_marks::CustomStore Store() noexcept;
    [[nodiscard]] Status status() const noexcept { return status_; }
private:
    bool Current() noexcept;
    static bool Read(void*, int, completion_marks::Marks&) noexcept;
    static bool Write(void*, int, const completion_marks::Marks&) noexcept;
    static bool Persist(void*) noexcept;
    ISaveFilePort* files_{};
    unsigned slot_{};
    std::uint64_t generation_{};
    Status status_{StatusCode::InvalidState};
};
bool RepentogonGetCustomCompletionMarks(
    int playerType, std::array<std::uint8_t, 15>* marks, bool* tainted) noexcept;
void ResetRepentogonCustomCompletionMarks() noexcept;
bool RepentogonApplyCustomCompletionMarks(
    int playerType, std::uintptr_t sprite) noexcept;

int RepentogonRoomDescriptorGetDimension(lua_State* state);
int RepentogonRoomDescriptorGetNeighboringRooms(lua_State* state);
int RepentogonIsaacGetCurrentStageConfigId(lua_State* state);
int RepentogonRoomDescriptorGetTaintedKeeperCoinSpawns(lua_State* state);
int RepentogonRoomDescriptorSetTaintedKeeperCoinSpawns(lua_State* state);

[[nodiscard]] bool RepentogonMenuWorldSpriteAlive(
    std::uintptr_t sprite) noexcept;

int RegisterRepentogonMenuWorldApi(lua_State* state);

#if !defined(__SWITCH__)
struct RepentogonMenuWorldNativeTestBindings {
    bool (*isRenderingBossIntro)(const void*){};
    void (*startBossIntro)(void*, std::uint32_t, std::uint32_t){};
    std::int32_t (*completionCounterId)(std::int32_t, std::int32_t){};
    void (*increaseEventCounter)(void*, std::int32_t, std::int32_t){};
    const char* (*completionPlayerName)(void*, const char*, int, const char*, bool*){};
};
void SetRepentogonMenuWorldNativeTestBindings(
    RepentogonMenuWorldNativeTestBindings bindings) noexcept;
#endif

}  // namespace isaac::runtime
