#pragma once

#include "interfaces/lua/repentogon_minimap_api.hpp"
#include <cstdint>
struct lua_State;

namespace isaac::runtime {
struct RepentogonBatch;
// Pointer-valued HistoryHUD userdata, shared by HUD.GetHistoryHUD and callbacks.
void PushRepentogonHistoryHud(lua_State*,std::uintptr_t historyHud);
int RegisterRepentogonHistoryHudApi(lua_State*);
extern const RepentogonBatch kRepentogonHistoryHudBatch;
#if !defined(__SWITCH__)
void SetRepentogonHistoryHudNativeTestBinding(
    RepentogonMinimapVector (*displayedSize)(void*)) noexcept;
#endif
} // namespace isaac::runtime
