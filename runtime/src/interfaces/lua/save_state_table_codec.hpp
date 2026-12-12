#pragma once
struct lua_State;
namespace isaac::runtime {
// Pushes the internal copy/serialize/deserialize module. Call under Lua protection.
int PushSaveStateTableCodec(lua_State*);
}
