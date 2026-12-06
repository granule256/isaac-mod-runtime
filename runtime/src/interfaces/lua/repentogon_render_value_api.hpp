#pragma once

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Publishes the pure-value renderer classes REPENTOGON exposes to Lua:
// Point and DestinationQuad. Their storage is owned by the Lua state; no game
// object address or private native entry is involved.
int RegisterRepentogonRenderValueApi(lua_State* state);

// Batch entry for composition by the central REPENTOGON environment.
extern const RepentogonBatch kRepentogonRenderValueBatch;

} // namespace isaac::runtime
