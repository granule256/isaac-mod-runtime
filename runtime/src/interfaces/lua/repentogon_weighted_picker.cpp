#include "interfaces/lua/repentogon_weighted_picker.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/rng_api.hpp"
#include "lua_object_handles.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>
extern "C" {
#include <lauxlib.h>
}
namespace isaac::runtime {
namespace {
constexpr char kMetatable[]="IsaacRuntime.WeightedOutcomePicker";
struct Outcome {std::uint32_t value,weight;};
using Picker=std::vector<Outcome>;
Picker& Check(lua_State* L) {return *static_cast<Picker*>(luaL_checkudata(L,1,kMetatable));}
int Destroy(lua_State* L) {Check(L).~Picker();return 0;}
void Add(Picker& picker,std::uint32_t value,std::uint32_t weight) {
 // PC AddOutcomeWeight(false): merge first, then signed-clamp the wrapped sum.
 for(auto& outcome:picker)if(outcome.value==value){
  outcome.weight+=weight;if(outcome.weight&0x80000000U)outcome.weight=0;return;
 }
 if(weight && !(weight&0x80000000U))picker.push_back({value,weight});
}
bool SignedLess(std::uint32_t a,std::uint32_t b) noexcept {
 return (a^0x80000000U)<(b^0x80000000U);
}
}
int RepentogonWeightedPickerConstruct(lua_State* L) {
 new(lua_newuserdata(L,sizeof(Picker))) Picker;
 luaL_getmetatable(L,kMetatable);lua_setmetatable(L,-2);return 1;
}
int RepentogonWeightedPickerAddOutcomeWeight(lua_State* L) {
 auto& picker=Check(L);const auto value=static_cast<std::uint32_t>(luaL_checkinteger(L,2));
 const auto weight=static_cast<std::uint32_t>(luaL_checkinteger(L,3));Add(picker,value,weight);return 0;
}
int RepentogonWeightedPickerAddOutcomeFloat(lua_State* L) {
 auto& picker=Check(L);const auto value=static_cast<std::uint32_t>(luaL_checkinteger(L,2));
 const float weight=static_cast<float>(luaL_checknumber(L,3));
 const auto scale=static_cast<std::uint32_t>(luaL_optinteger(L,4,100));
 const float scaled=weight*static_cast<float>(scale);
 // PC truncates a float product before converting to uint32. Non-finite inputs
 // have no defined C++ conversion; reject them before touching the picker.
 if(!std::isfinite(scaled))return luaL_argerror(L,3,"weight must be finite");
 const auto wrapped=std::fmod(std::trunc(static_cast<double>(scaled)),4294967296.0);
 const auto amount=static_cast<std::uint32_t>(wrapped<0?wrapped+4294967296.0:wrapped);
 Add(picker,value,amount);return 0;
}
int RepentogonWeightedPickerClearOutcomes(lua_State* L) {Check(L).clear();return 0;}
int RepentogonWeightedPickerGetNumOutcomes(lua_State* L) {lua_pushinteger(L,Check(L).size());return 1;}
int RepentogonWeightedPickerGetOutcomes(lua_State* L) {
 const auto& picker=Check(L);lua_createtable(L,static_cast<int>(picker.size()),0);
 for(std::size_t i=0;i<picker.size();++i){
  lua_createtable(L,0,2);lua_pushinteger(L,picker[i].value);lua_setfield(L,-2,"Value");
  lua_pushinteger(L,picker[i].weight);lua_setfield(L,-2,"Weight");lua_rawseti(L,-2,i+1);
 }
 return 1;
}
int RepentogonWeightedPickerPickOutcome(lua_State* L) {
 const auto& picker=Check(L);
 auto* rng=static_cast<LuaRuntime::RngHandle*>(luaL_checkudata(L,2,LuaRuntime::kRngMetatable));
 void* object=ResolveRngObject(L,rng,true);std::uint32_t state[4];std::memcpy(state,object,sizeof(state));
 if(!state[0])return luaL_argerror(L,2,"RNG seed must be nonzero");
 // Pinned PC PickOutcome takes RNG by value; the wrapper advances the original
 // once afterward. Both use the same step, including x86's masked shift counts.
 auto next=state[0];next^=next>>(state[1]&31);next^=next<<(state[2]&31);next^=next>>(state[3]&31);
 std::uint32_t total{};for(const auto& outcome:picker)total+=outcome.weight;
 const auto draw=total?next%total:0U;std::uint32_t cumulative{},result{};
 for(const auto& outcome:picker){cumulative+=outcome.weight;if(SignedLess(draw,cumulative)){result=outcome.value;break;}}
 lua_pushinteger(L,result);std::memcpy(object,&next,sizeof(next));return 1;
}
int RepentogonWeightedPickerRemoveOutcome(lua_State* L) {
 auto& picker=Check(L);const auto value=static_cast<std::uint32_t>(luaL_checkinteger(L,2));
 picker.erase(std::remove_if(picker.begin(),picker.end(),[value](const auto& x){return x.value==value;}),picker.end());return 0;
}
void RegisterRepentogonWeightedPicker(lua_State* L) {
 luaL_newmetatable(L,kMetatable);lua_pushcfunction(L,Destroy);lua_setfield(L,-2,"__gc");
 lua_pushliteral(L,"WeightedOutcomePicker");lua_setfield(L,-2,"__class");
 lua_pushliteral(L,"WeightedOutcomePicker");lua_setfield(L,-2,"__type");
 static_cast<void>(AttachOwnerMethods(L,"WeightedOutcomePicker",nullptr,0));
 lua_pushvalue(L,-1);lua_setfield(L,-2,"__index");lua_pop(L,1);
 lua_pushcfunction(L,RepentogonWeightedPickerConstruct);lua_setglobal(L,"WeightedOutcomePicker");
}
}
