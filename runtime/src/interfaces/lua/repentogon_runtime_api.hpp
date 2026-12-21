#pragma once

struct lua_State;

namespace isaac::runtime {
int RepentogonIsaacIsInGame(lua_State* state);
int RepentogonRoomGetWaterAmount(lua_State* state);
int RepentogonRoomGetGridIndexByTile(lua_State* state);
int RepentogonRoomGetItemPool(lua_State* state);
int RepentogonRoomSetWaterAmount(lua_State* state);
int RepentogonRoomSetWaterCurrent(lua_State* state);
int RepentogonGameAchievementUnlocksDisallowed(lua_State* state);
int RepentogonGameIsHardMode(lua_State* state);
int RepentogonLevelHasAbandonedMineshaft(lua_State* state);
int RepentogonLevelHasMirrorDimension(lua_State* state);
int RepentogonLevelHasPhotoDoor(lua_State* state);
int RepentogonEntityCanDevolve(lua_State* state);
int RepentogonEntityFamiliarCanCharm(lua_State* state);
int RepentogonEntityFamiliarCanBlockProjectiles(lua_State* state);
int RepentogonEntityPlayerIsFootstepFrame(lua_State* state);
int RepentogonEntityPlayerGetWeaponModifiers(lua_State* state);
int RepentogonRoomCanPickupGridEntity(lua_State* state);
int RepentogonRoomPickupGridEntity(lua_State* state);
#if !defined(__SWITCH__)
void SetRepentogonRoomPickupGridEntityTestBinding(void* (*pickup)(void*,int)) noexcept;
#endif
int RepentogonRoomCanSpawnObstacleAtPosition(lua_State* state);
int RepentogonRoomGetBossVictoryJingle(lua_State* state);
int RepentogonRoomIsPersistentRoomEntity(lua_State* state);
int RepentogonRoomSetPauseTimer(lua_State* state);
int RepentogonRoomTryGetShopDiscount(lua_State* state);
int RepentogonEntityAddBaited(lua_State* state);
int RepentogonEntityAddBleeding(lua_State* state);
int RepentogonEntityAddBrimstoneMark(lua_State* state);
int RepentogonEntityAddIce(lua_State* state);
int RepentogonEntityAddMagnetized(lua_State* state);
int RepentogonEntityAddWeakness(lua_State* state);
int RepentogonEntityGetHitListIndex(lua_State* state);
int RepentogonSpriteStopOverlay(lua_State* state);
int RepentogonGridEntityIsBreakableRock(lua_State* state);
int RepentogonEntityPickupSetForceBlind(lua_State* state);
int RepentogonEntityPickupTryRemoveCollectible(lua_State* state);
int RepentogonEntityLaserResetSpriteScale(lua_State* state);
int RepentogonEntityPickupGetAlternatePedestal(lua_State* state);
int RepentogonEntityPickupSetAlternatePedestal(lua_State* state);
int RepentogonEntityPickupMakeShopItem(lua_State* state);
int RepentogonEntityPickupReloadGraphics(lua_State* state);
int RepentogonEntityPickupSetNewOptionsPickupIndex(lua_State* state);
int RepentogonEntityPickupTriggerTheresOptionsPickup(lua_State* state);
int RepentogonEntityPickupTryFlip(lua_State* state);
int RepentogonEntityPickupTryInitOptionCycle(lua_State* state);
int RepentogonEntityAddKnockback(lua_State* state);
int RepentogonEntityComputeStatusEffectDuration(lua_State* state);
int RepentogonEntityTeleportToRandomPosition(lua_State* state);
int RepentogonEntityBombUpdateDirtColor(lua_State* state);
int RepentogonEntityFamiliarRemoveFromPlayer(lua_State* state);
int RepentogonEntityFamiliarUpdateDirtColor(lua_State* state);
int RepentogonEntityFamiliarTriggerRoomClear(lua_State* state);
int RepentogonEntityLaserRotateToAngle(lua_State* state);
int RepentogonEntityNPCSetFlyingOverride(lua_State* state);
int RepentogonEntityNPCGetShieldStrength(lua_State* state);
int RepentogonEntityNPCGetFlyingOverride(lua_State* state);
int RepentogonEntityNPCClearFlyingOverride(lua_State* state);
int RepentogonEntityNPCSpawnBloodSplash(lua_State* state);
int RepentogonEntityNPCTryForceTarget(lua_State* state);
int RepentogonEntityNPCUpdateDirtColor(lua_State* state);
int RepentogonGridEntityDoorPlayAnimation(lua_State* state);
int RepentogonGridEntityRockRenderTop(lua_State* state);
int RepentogonGridEntityRockTrySpawnLadder(lua_State* state);
int RepentogonGridEntityRockTrySpawnWorms(lua_State* state);
int RepentogonGridEntityRockUpdateCollision(lua_State* state);
int RepentogonGridEntityRockUpdateNeighbors(lua_State* state);
int RepentogonGridEntityGetRenderPosition(lua_State* state);

int RepentogonEntityNPCTryThrow(lua_State* state);
int RepentogonEntityNPCTrySplit(lua_State* state);
int RepentogonEntityNPCUpdatePickupGhosts(lua_State* state);
int RepentogonGridEntityHurtSurroundings(lua_State* state);
int RepentogonGridEntityHurtDamage(lua_State* state);
int RepentogonGridEntityRockRegisterRockDestroyed(lua_State* state);
int RepentogonEntityTearMakeMultidimensionalCopy(lua_State* state);

}
