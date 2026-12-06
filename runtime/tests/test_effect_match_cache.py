"""Exercise the exact native matching helper with the bundled Lua VM."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from .test_support import lua_harness_objects
from .test_lua_api_method_lookup_cost import function

ROOT = Path(__file__).resolve().parents[2]


class EffectMatchCacheTests(unittest.TestCase):
    def test_reuses_matches_and_observes_live_mutations(self):
        source = (ROOT/'runtime/src/interfaces/lua/callback_table_api.cpp').read_text()
        helper = source[source.index('struct EffectMatchCache {'):source.index('int NextMatchingCallback(lua_State* state)')]
        body = function(source, 'int NextMatchingCallbackGeneric(') + '\n' + helper + '\n' + function(source, 'int NextMatchingCallback(lua_State* state)')
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            cpp = p/'test.cpp'
            cpp.write_text('''#include <array>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <limits>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "lstate.h"
#include "ltable.h"
#include "ltm.h"
#include "lvm.h"
}
''' + body + r'''
int State(lua_State* L) {
    const auto& slots = g_EffectMatches;
    const unsigned index = static_cast<unsigned>(lua_tointeger(L, 1));
    lua_pushinteger(L, slots[index].count);
    return 1;
}
int SimulateAddressReuse(lua_State* L) {
    // Substitute a freshly allocated, unwatched table for the cached address.
    auto& slot = g_EffectMatches[19];
    auto* table = hvalue(L->ci->func + 1);
    if (!slot.table || (table->flags & LUA_TABLE_WATCHED) != 0)
        return luaL_error(L, "invalid cache identity fixture");
    slot.table = table;
    return 0;
}
int main() {
    auto* L=luaL_newstate();
    luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);
    luaL_requiref(L,"table",luaopen_table,1);lua_pop(L,1);
    luaL_requiref(L,"coroutine",luaopen_coroutine,1);lua_pop(L,1);
    luaL_requiref(L,"string",luaopen_string,1);lua_pop(L,1);
    g_EffectMatchVm = G(L);
    lua_pushliteral(L,"Param");
    lua_pushcclosure(L,NextMatchingCallback,1);lua_setglobal(L,"match");
    lua_pushcfunction(L,State);lua_setglobal(L,"cached");
    lua_pushcfunction(L,SimulateAddressReuse);lua_setglobal(L,"reuse");
    if (luaL_dostring(L,R"lua(
      local function scan(list,from,param)
        local a={}
        while true do
          local index,entry=match(list,from,param,55)
          if index==nil then break end
          assert((rawget(list,index)==entry) or (rawget(list,index)==nil and type(entry)=='table'))
          a[#a+1]=index;from=index
        end
        return table.concat(a,',')
      end
      local list=setmetatable({},{})
      for i=1,170 do list[i]={Param=1000+i} end
      list[84].Param=99;list[90].Param=false;list[93].Param=99.0
      assert(scan(list,0,99)=='84,90,93')
      assert(scan(list,0,99)=='84,90,93' and cached(19)==3)
      local fresh={{Param=99},{Param=0}}
      reuse(fresh)
      assert(scan(fresh,0,99)=='1', 'reused table address')
      assert(scan(list,0,99)=='84,90,93')
      local early=list[1];list[1]=nil
      assert(scan(list,84,99)=='90,93', 'hole behind current cursor')
      list[1]=early
      assert(scan(list,84,1010)=='90')
      rawset(list[85], 'Param',99); list[93].Param='99'
      list[89].Param=nil
      assert(scan(list,84,99)=='85,89,90')
      table.remove(list,1);assert(scan(list,0,99)=='83,84,88,89')
      list[84]=nil;assert(scan(list,0,99)=='83')
      local calls=0
      getmetatable(list).__index=function(_,i)
        calls=calls+1;if i==84 then return {Param=-1} end
      end
      assert(scan(list,0,99)=='83,84,88,89' and calls==2)
      getmetatable(list).__index=nil
      assert(scan(list,0,99)=='83')
      setmetatable(list[1],{__index=function(_,k) if k=='Param' then error('proxy observed') end end})
      rawset(list[1],'Param',nil)
      local ok,err=pcall(scan,list,0,99);assert(not ok and err:find('proxy observed'))
      local mt = {__mode='v'}
      local weak=setmetatable({{Param=99}},mt)
      assert(scan(weak,0,99)=='1')
      collectgarbage('collect');assert(scan(weak,0,99)=='')
      local nested = coroutine.create(function() rawset(list,83,{Param=0}) end)
      coroutine.resume(nested)
      setmetatable(list[1],nil); list[1].Param=0
      assert(scan(list,0,99)=='')
    )lua")) { std::fprintf(stderr,"%s\n",lua_tostring(L,-1)); return 1; }
    lua_close(L);
}
''')
            objects = lua_harness_objects(ROOT/'runtime/source',p)
            subprocess.run(['c++','-std=c++17','-O2','-I'+str(ROOT/'runtime/source/third_party/lua-5.3.3/src'),str(cpp),*map(str,objects),'-o',str(p/'test')],check=True)
            subprocess.run([p/'test'],check=True)
