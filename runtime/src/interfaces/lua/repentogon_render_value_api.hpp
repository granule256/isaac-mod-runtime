#pragma once

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Publishes Lua-owned Point/quad values and the native Image reference bridge.
// Coordinate conversions obtain dimensions from the owned Image resource.
int RegisterRepentogonRenderValueApi(lua_State* state);

// Batch entry for composition by the central REPENTOGON environment.
extern const RepentogonBatch kRepentogonRenderValueBatch;

} // namespace isaac::runtime
