#pragma once

#include <cstdint>
#include <array>

struct lua_State;

namespace isaac::runtime {

void RegisterRepentogonBocViews(lua_State* state);

int RepentogonEntityPlayerCalculateBagOfCraftingOutput(lua_State* state);
int RepentogonEntityPlayerGetBagOfCraftingContent(lua_State* state);
int RepentogonEntityPlayerGetBagOfCraftingOutput(lua_State* state);
int RepentogonEntityPlayerGetActiveItemDesc(lua_State* state);

std::uint64_t RepentogonCraftingRecipeKey(
    std::array<std::int8_t, 8> pickups) noexcept;
bool ReadRepentogonCraftingRecipe(std::uintptr_t base, std::uintptr_t config,
    std::uint64_t key, std::int32_t* output) noexcept;
bool RecordRepentogonCraftingRecipePool(std::uintptr_t config,
    std::uint64_t key, std::int32_t pool);

#if !defined(__SWITCH__)
struct RepentogonBocNativeTestBindings {
    std::int32_t (*calculate)(void*, const void*, bool){};
    bool (*isFixedRecipe)(const void*, std::int32_t){};
    std::uintptr_t itemPool{};
    std::uintptr_t itemConfig{};
};
void SetRepentogonBocNativeTestBindings(RepentogonBocNativeTestBindings) noexcept;
#endif

}
