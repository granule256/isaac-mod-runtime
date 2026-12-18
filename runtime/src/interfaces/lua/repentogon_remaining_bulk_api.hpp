#pragma once

#include <cstdint>

struct lua_State;

namespace isaac::runtime {
int RepentogonEntityToDelirium(lua_State*);
int RepentogonItemPoolHasCollectible(lua_State*);
int RepentogonPlayerGetHallowedGroundCountdown(lua_State*);
int RepentogonTearIsMultidimensionalTouched(lua_State*);
int RepentogonGameGetDebugFlags(lua_State*);
int RepentogonPlayerCheckFamiliarEx(lua_State*);

void RegisterRepentogonRemainingBulkViews(lua_State* state);

int RepentogonEntityPlayerGetDamageModifier(lua_State* state);
int RepentogonEntityPlayerGetEdenDamage(lua_State* state);
int RepentogonEntityPlayerGetD8DamageModifier(lua_State* state);
int RepentogonEntityPlayerGetD8RangeModifier(lua_State* state);
int RepentogonEntityPlayerGetActiveItemSlot(lua_State* state);
int RepentogonEntityPlayerGetFlippedForm(lua_State* state);
int RepentogonEntityPickupIsBlind(lua_State* state);
int RepentogonItemPoolGetNumItemPools(lua_State* state);
int RepentogonItemPoolGetCollectiblesFromPool(lua_State* state);
int RepentogonItemPoolGetRemovedCollectibles(lua_State* state);

#if !defined(__SWITCH__)
struct RepentogonRemainingBulkNativeTestBindings {
    void* itemPool{};
};
void SetRepentogonRemainingBulkNativeTestBindings(
    RepentogonRemainingBulkNativeTestBindings value) noexcept;
#endif

}
