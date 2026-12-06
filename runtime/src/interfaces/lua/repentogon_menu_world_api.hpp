#pragma once

#include <array>
#include <cstdint>

struct lua_State;

namespace isaac::runtime {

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
int RepentogonPauseMenuGetSprite(lua_State* state);
int RepentogonPauseMenuGetStatsSprite(lua_State* state);
int RepentogonPauseMenuGetMyStuffSprite(lua_State* state);
int RepentogonPauseMenuGetCompletionMarksSprite(lua_State* state);
int RepentogonIsaacGetCompletionMark(lua_State* state);
int RepentogonIsaacSetCompletionMarks(lua_State* state);
bool RepentogonGetCustomCompletionMarks(
    int playerType, std::array<std::uint8_t, 15>* marks, bool* tainted) noexcept;
void ResetRepentogonCustomCompletionMarks() noexcept;
bool RepentogonApplyCustomCompletionMarks(
    int playerType, std::uintptr_t sprite) noexcept;

int RepentogonRoomDescriptorGetDimension(lua_State* state);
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
};
void SetRepentogonMenuWorldNativeTestBindings(
    RepentogonMenuWorldNativeTestBindings bindings) noexcept;
#endif

}  // namespace isaac::runtime
