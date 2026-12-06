#pragma once

#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace LuaRuntime {
struct VectorHandle;
}

namespace isaac::runtime {

struct RepentogonBatch;

// Adds the remaining REPENTOGON methods to the ordinary Weapon class. The
// existing Weapon:GetWeaponType binding is deliberately excluded.
int RegisterRepentogonWeaponMethodsApi(lua_State* state);

extern const RepentogonBatch kRepentogonWeaponMethodsBatch;

#if !defined(__SWITCH__)
struct RepentogonWeaponMethodsNativeTestBindings {
    bool (*isAxisAligned)(void* weapon){};
    void (*playItemAnim)(void* weapon, std::uint32_t item, int animation,
                         const LuaRuntime::VectorHandle& direction,
                         float charge){};
    void (*clearItemAnim)(void* weapon, std::uint32_t item){};
    bool (*isItemAnimFinished)(void* weapon, std::uint32_t item){};
    void (*setHeadLockTime)(void* weapon, int time){};
};

void SetRepentogonWeaponMethodsNativeTestBindings(
    RepentogonWeaponMethodsNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
