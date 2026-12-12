#pragma once
#include <cstdint>
struct lua_State;
namespace isaac::runtime {
struct RepentogonBatch;

void RegisterRepentogonEntityConfigViews(lua_State*);
int RepentogonEntityConfigGetEntity(lua_State*);
int RepentogonEntityConfigEntityGetCustomTags(lua_State*);
int RepentogonEntityConfigEntityGetModName(lua_State*);
int RepentogonEntityConfigEntityHasCustomTag(lua_State*);
int RepentogonEntityConfigGetPlayer(lua_State*);
int RepentogonEntityConfigPlayerGetTaintedCounterpart(lua_State*);
int RepentogonEntityConfigGetBaby(lua_State*);
int RepentogonEntityConfigGetMaxPlayerType(lua_State*);
int RepentogonEntityConfigGetMaxBabyID(lua_State*);
int RepentogonEntityConfigPlayerGetPlayerType(lua_State*);
int RepentogonEntityConfigPlayerGetSkinPath(lua_State*);
int RepentogonEntityConfigPlayerGetCostumeSuffix(lua_State*);
int RepentogonEntityConfigPlayerGetCostumeID(lua_State*);
int RepentogonEntityConfigPlayerGetSkinColor(lua_State*);
int RepentogonEntityConfigPlayerGetRedHearts(lua_State*);
int RepentogonEntityConfigPlayerGetSoulHearts(lua_State*);
int RepentogonEntityConfigPlayerGetBlackHearts(lua_State*);
int RepentogonEntityConfigPlayerGetBrokenHearts(lua_State*);
int RepentogonEntityConfigPlayerGetCoins(lua_State*);
int RepentogonEntityConfigPlayerGetBombs(lua_State*);
int RepentogonEntityConfigPlayerGetKeys(lua_State*);
int RepentogonEntityConfigPlayerGetCard(lua_State*);
int RepentogonEntityConfigPlayerGetPill(lua_State*);
int RepentogonEntityConfigPlayerGetTrinket(lua_State*);
int RepentogonEntityConfigPlayerGetCollectibles(lua_State*);
int RepentogonEntityConfigPlayerGetPocketActive(lua_State*);
int RepentogonEntityConfigPlayerCanShoot(lua_State*);
int RepentogonEntityConfigPlayerGetAchievementID(lua_State*);
int RepentogonEntityConfigPlayerGetBirthrightDescription(lua_State*);
int RepentogonEntityConfigBabyGetID(lua_State*);
int RepentogonEntityConfigBabyGetName(lua_State*);
int RepentogonEntityConfigBabyGetSpritesheetPath(lua_State*);
int RepentogonEntityConfigBabyGetAchievementID(lua_State*);
int RepentogonEntityConfigPlayerIsHidden(lua_State*);
int RepentogonEntityConfigPlayerIsTainted(lua_State*);
int RepentogonEntityConfigPlayerGetName(lua_State*);
bool RepentogonEntityConfigPlayerTaintedByType(
    std::int32_t type, bool* tainted) noexcept;
int RepentogonEntityConfigEntityGetType(lua_State*);
int RepentogonEntityConfigEntityGetVariant(lua_State*);
int RepentogonEntityConfigEntityGetSubType(lua_State*);
int RepentogonEntityConfigEntityGetName(lua_State*);
int RepentogonEntityConfigEntityGetShadowSize(lua_State*);
int RepentogonEntityConfigEntityGetCollisionDamage(lua_State*);
int RepentogonEntityConfigEntityIsBoss(lua_State*);
int RepentogonEntityConfigEntityGetBossID(lua_State*);
int RepentogonEntityConfigEntityGetCollisionRadiusMultiplier(lua_State*);
int RepentogonEntityConfigEntityGetMass(lua_State*);
int RepentogonEntityConfigEntityGetGridCollisionPoints(lua_State*);
int RepentogonEntityConfigEntityGetFriction(lua_State*);
int RepentogonEntityConfigEntityGetBaseHP(lua_State*);
int RepentogonEntityConfigEntityGetDevolvedEntity(lua_State*);
int RepentogonEntityConfigEntityCanShutDoors(lua_State*);
int RepentogonEntityConfigEntityGetGibsAmount(lua_State*);
int RepentogonEntityConfigEntityGetGibFlags(lua_State*);
int RepentogonEntityConfigEntityHasGibFlags(lua_State*);
int RepentogonEntityConfigEntityGetPortraitID(lua_State*);
int RepentogonEntityConfigEntityCanBeRerolledInto(lua_State*);
int RepentogonEntityConfigEntityHasFloorAlts(lua_State*);
int RepentogonEntityConfigEntityGetCollisionInterval(lua_State*);
int RepentogonEntityConfigEntityGetShieldStrength(lua_State*);
int RepentogonEntityConfigEntityGetBestiaryOffset(lua_State*);
int RepentogonEntityConfigEntityGetBestiaryScale(lua_State*);
int RepentogonEntityConfigEntityGetBestiaryAnm2Path(lua_State*);
int RepentogonEntityConfigEntityGetBestiaryAnimation(lua_State*);
int RepentogonEntityConfigEntityGetBestiaryOverlay(lua_State*);
int RepentogonEntityConfigEntityGetBestiaryFloorAlt(lua_State*);
int RepentogonEntityConfigEntityCanBeChampion(lua_State*);
int RepentogonEntityConfigEntityGetStageHP(lua_State*);
int RepentogonEntityConfigEntityGetCollisionRadius(lua_State*);
int RepentogonEntityConfigEntityGetAnm2Path(lua_State*);
int RepentogonEntityConfigEntityGetEntityTags(lua_State*);
int RepentogonEntityConfigEntityHasEntityTags(lua_State*);
int RepentogonEntityConfigPlayerGetPortraitPath(lua_State*);
int RepentogonEntityConfigPlayerGetExtraPortraitPath(lua_State*);
int RepentogonEntityConfigPlayerGetNameImagePath(lua_State*);
int RepentogonEntityConfigPlayerGetModdedMenuBackgroundSprite(lua_State*);
int RepentogonEntityConfigPlayerGetModdedMenuPortraitSprite(lua_State*);
int RepentogonEntityConfigPlayerGetModdedGameOverSprite(lua_State*);
int RepentogonEntityConfigPlayerGetModdedCoopMenuSprite(lua_State*);
int RepentogonEntityConfigPlayerGetModdedControlsSprite(lua_State*);
extern const RepentogonBatch kRepentogonEntityConfigBatch;
#if !defined(__SWITCH__)
struct RepentogonEntityConfigNativeTestBindings {
    void* (*getEntity)(void*,std::int32_t,std::uint32_t,std::uint32_t){};
    void* (*getPlayer)(void*,std::int32_t){};
};
void SetRepentogonEntityConfigNativeTestBindings(RepentogonEntityConfigNativeTestBindings) noexcept;
#endif
}
