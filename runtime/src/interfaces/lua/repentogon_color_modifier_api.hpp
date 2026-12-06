#pragma once

#include <cstddef>
#include <cstdint>

#include "lua_object_handles.hpp"

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

inline constexpr char kRepentogonColorModifierMetatable[] =
    "IsaacRuntime.ColorModifier";
inline constexpr char kRepentogonColorParamsMetatable[] =
    "IsaacRuntime.ColorParams";

// Layout transcribed from REPENTOGON's ColorModState and confirmed by the
// fixed Switch NRO MenuManager::SetColorModifier @0x3FF9B8, which copies three
// 64-bit words from its const& argument.
struct RepentogonColorModifierValue {
    float r;
    float g;
    float b;
    float a;
    float brightness;
    float contrast;
};

static_assert(sizeof(RepentogonColorModifierValue) == 0x18);
static_assert(offsetof(RepentogonColorModifierValue, r) == 0x00);
static_assert(offsetof(RepentogonColorModifierValue, g) == 0x04);
static_assert(offsetof(RepentogonColorModifierValue, b) == 0x08);
static_assert(offsetof(RepentogonColorModifierValue, a) == 0x0c);
static_assert(offsetof(RepentogonColorModifierValue, brightness) == 0x10);
static_assert(offsetof(RepentogonColorModifierValue, contrast) == 0x14);

// Runtime-owned value storage for REPENTOGON's ColorParams class. It copies the
// 44-byte Color value, matching ColorParams(Color, ...) rather than retaining a
// Lua reference to the constructor argument.
struct RepentogonColorParamsValue {
    LuaRuntime::ColorHandle color;
    std::int32_t priority;
    std::int32_t duration;
    std::int32_t lifespan;
    bool fadeout;
    bool shared;
};

// Returns the typed userdata storage directly. The pointer remains valid for
// the lifetime of the Lua value and has the native ColorModState layout.
[[nodiscard]] RepentogonColorModifierValue* TryRepentogonColorModifierArgument(
    lua_State* state, int index) noexcept;
[[nodiscard]] RepentogonColorModifierValue* RequireRepentogonColorModifierArgument(
    lua_State* state, int index);

int CreateRepentogonColorModifierHandle(lua_State* state);
int RepentogonColorModifierIndex(lua_State* state);
int RepentogonColorModifierNewIndex(lua_State* state);
int RepentogonColorModifierEqual(lua_State* state);
int RepentogonColorModifierAdd(lua_State* state);
int RepentogonColorModifierSubtract(lua_State* state);
int RepentogonColorModifierMultiply(lua_State* state);
int RepentogonColorModifierDivide(lua_State* state);
int PushRepentogonColorModifierSnapshot(lua_State* state, std::uintptr_t owner,
                                       std::uintptr_t offset);
int RepentogonGameGetCurrentColorModifier(lua_State* state);
int RepentogonGameGetTargetColorModifier(lua_State* state);
int RepentogonGameGetLerpColorModifier(lua_State* state);
int RepentogonGameSetColorModifier(lua_State* state);
int RepentogonRoomUpdateColorModifier(lua_State* state);

// Publishes the callable global ColorModifier class and its value metatable.
int RegisterRepentogonColorModifierApi(lua_State* state);

// Publishes ColorParams plus the Color and ColorModifier value members owned by
// this batch. Ordinary Color construction/setters remain in color_api.cpp.
int RegisterRepentogonColorApi(lua_State* state);

// Batch entry for composition by the main integration worker.
extern const RepentogonBatch kRepentogonColorBatch;
[[nodiscard]] const RepentogonBatch& ColorBatch() noexcept;

#if !defined(__SWITCH__)
struct RepentogonColorModifierNativeTestBindings {
    void (*set)(void*, const RepentogonColorModifierValue&, bool, float){};
    RepentogonColorModifierValue (*compute)(const void*){};
};
void SetRepentogonColorModifierNativeTestBindings(
    RepentogonColorModifierNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
