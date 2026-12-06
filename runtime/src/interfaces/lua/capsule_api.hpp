#pragma once

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

// Registers the REPENTOGON 2.0.0 Capsule value type and its constructor.
// The owner-function registry exposes the methods documented on Capsule.
int RegisterCapsuleApi(lua_State* state);

} // namespace isaac::runtime
