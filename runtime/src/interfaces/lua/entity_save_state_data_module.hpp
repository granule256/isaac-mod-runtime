#pragma once
struct lua_State;
namespace isaac::runtime {
// Consumes three trusted key resolvers (mod, entity, saved state); pushes the data module.
int PushEntitySaveStateDataModule(lua_State*);
}
