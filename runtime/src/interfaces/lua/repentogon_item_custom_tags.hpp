#pragma once
struct lua_State;
namespace isaac::runtime {
int RepentogonItemAddTag(lua_State*);
int RepentogonItemRemoveTag(lua_State*);
int RepentogonCardSetCondition(lua_State*);
int RepentogonCardClearCondition(lua_State*);
int RepentogonCardGetCondition(lua_State*);
int RepentogonPlayerHasChanceRevive(lua_State*);
int RepentogonItemConfigItemGetCustomTags(lua_State*);
int RepentogonItemConfigItemHasCustomTag(lua_State*);
}
