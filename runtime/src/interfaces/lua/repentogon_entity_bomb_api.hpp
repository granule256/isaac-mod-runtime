#pragma once

#include <cstddef>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Adds the remaining REPENTOGON EntityBomb field and vector accessors.
int RegisterRepentogonEntityBombApi(lua_State* state);

extern const RepentogonBatch kRepentogonEntityBombBatch;

#if !defined(__SWITCH__)
struct RepentogonEntityBombApiNativeTestBindings {
    void (*warning)(const char* text, std::size_t length){};
};

void SetRepentogonEntityBombApiNativeTestBindings(
    RepentogonEntityBombApiNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
