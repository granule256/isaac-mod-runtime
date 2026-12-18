#pragma once

#include <cstdint>
struct lua_State;

namespace isaac::runtime {
int RepentogonClearInnateItemGroup(lua_State*);
int RepentogonIsaacReworkCollectible(lua_State*);
int RepentogonEntityPlayerBlockCollectible(lua_State*);
int RepentogonEntityPlayerUnblockCollectible(lua_State*);
int RepentogonEntityPlayerIsCollectibleBlocked(lua_State*);
int RepentogonIsaacReworkTrinket(lua_State*);
int RepentogonEntityPlayerBlockTrinket(lua_State*);
int RepentogonEntityPlayerUnblockTrinket(lua_State*);
int RepentogonEntityPlayerIsTrinketBlocked(lua_State*);
int RepentogonEntityPlayerAddInnateCollectible(lua_State*);
int RepentogonEntityPlayerAddInnateTrinket(lua_State*);
int RepentogonEntityPlayerRemoveInnateCollectible(lua_State*);
int RepentogonEntityPlayerRemoveInnateTrinket(lua_State*);
int RepentogonEntityPlayerGetInnateCollectibleCount(lua_State*);
int RepentogonEntityPlayerGetInnateTrinketCount(lua_State*);
int RepentogonEntityPlayerSetInnateCollectibleCount(lua_State*);
int RepentogonEntityPlayerSetInnateTrinketCount(lua_State*);

// Installed originals preserve native trigger effects without dispatching an
// ordinary (non-innate) 1096/1097 as well. Explicit removals use the existing
// private innate removal context for 1095. Legacy negative Add bypasses it.
struct InnateTriggerPort {
    bool (*ready)(bool trinket, bool added) noexcept{};
    void (*trigger)(std::uintptr_t player, bool trinket, std::int32_t id,
                    std::int32_t amount, bool added){};
};
void SetInnateTriggerPort(InnateTriggerPort) noexcept;
void SyncPlayerTypeInnates(std::uintptr_t player,bool restoring);
// Call before the original Entity_Player::UpdateEffects, once per simulation
// tick (not render frame). Returns false if native effects are unavailable.
bool UpdateInnateItemTimers(std::uintptr_t player);

#if !defined(__SWITCH__)
struct InnateCollectibleTestBindings {
    std::uintptr_t (*collectible)(std::int32_t){};
    void (*addCostume)(void*, const void*, bool){};
    void (*evaluate)(void*){};
    std::uintptr_t (*trinket)(std::int32_t){};
    void (*removeCostume)(void*, const void*){};
    bool (*hasTrinket)(std::uintptr_t, std::int32_t){};
    void (*updateBookOfVirtues)(void*, bool){};
};
void SetInnateCollectibleTestBindings(InnateCollectibleTestBindings) noexcept;
#endif
}  // namespace isaac::runtime
