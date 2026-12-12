#pragma once
struct lua_State;
namespace isaac::runtime {
void RegisterRepentogonWeightedPicker(lua_State* state);
int RepentogonWeightedPickerConstruct(lua_State* state);
int RepentogonWeightedPickerAddOutcomeFloat(lua_State* state);
int RepentogonWeightedPickerAddOutcomeWeight(lua_State* state);
int RepentogonWeightedPickerClearOutcomes(lua_State* state);
int RepentogonWeightedPickerGetNumOutcomes(lua_State* state);
int RepentogonWeightedPickerGetOutcomes(lua_State* state);
int RepentogonWeightedPickerPickOutcome(lua_State* state);
int RepentogonWeightedPickerRemoveOutcome(lua_State* state);
}
