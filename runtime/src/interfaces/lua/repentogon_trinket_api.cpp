#include "interfaces/lua/repentogon_trinket_api.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "lua_runtime.hpp"
extern "C" {
#include <lauxlib.h>
}
namespace isaac::runtime {
int RepentogonPlayerAddSmeltedTrinket(lua_State* state) {
    if(!LuaRuntime::IsOnGameThread())return luaL_error(state,"AddSmeltedTrinket requires the game thread");
    const auto player=ResolveEngineReceiver(state,FieldReceipt::EntityPlayer,1);
    if(!player)return luaL_argerror(state,1,"live EntityPlayer expected");
    const auto id=static_cast<int>(luaL_checkinteger(state,2));
    bool first=true;
    if(!lua_isnoneornil(state,3)) {
        luaL_checktype(state,3,LUA_TBOOLEAN);first=lua_toboolean(state,3)!=0;
    }
    if(!repentogon::HasSmeltedTrinketPort())
        return luaL_error(state,"AddSmeltedTrinket native support is unavailable");
    lua_pushboolean(state,repentogon::AddSmeltedTrinket(player,id,first));return 1;
}
}
