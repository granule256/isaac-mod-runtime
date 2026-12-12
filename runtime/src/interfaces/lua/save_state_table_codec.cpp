#include "interfaces/lua/save_state_table_codec.hpp"
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr char kModule[]=R"lua(
local function scalar(value)
 local kind=type(value)
 return kind=='string' or kind=='number' or kind=='boolean'
end
local function duplicate(value,memo)
 if memo[value] then return memo[value] end
 local result={};memo[value]=result
 for key,item in pairs(value)do
  if scalar(key)then
   if type(item)=='table' then result[key]=duplicate(item,memo)
   elseif scalar(item)then result[key]=item end
  end
 end
 return result
end
local function copy(value)
 assert(type(value)=='table','table expected')
 return duplicate(value,{})
end
local function serialize(value)
 assert(type(value)=='table','table expected')
 local graph={_data={},_links={},_specialKeyData={},_specialKeyLinks={}}
 local seen={}
 local function visit(current)
  if seen[current]then return seen[current]end
  local id=#graph._data+1;seen[current]=id
  local data,links,special,specialLinks={},{},{},{}
  graph._data[id]=data;graph._links[id]=links
  graph._specialKeyData[id]=special;graph._specialKeyLinks[id]=specialLinks
  for key,item in pairs(current)do
   if scalar(key)and(scalar(item)or type(item)=='table')then
    local reference=type(item)=='table'
    local stored=reference and visit(item)or item
    if type(key)=='string'then
     if reference then links[key]=stored else data[key]=stored end
    else
     local target=reference and specialLinks or special
     target[#target+1]={key,stored}
    end
   end
  end
  return id
 end
 visit(value)
 return graph
end
local function decode(graph)
 assert(type(graph)=='table','invalid save table graph')
 local function array(value)
  assert(type(value)=='table','invalid save table array')
  local count=0
  for key in pairs(value)do
   assert(type(key)=='number'and key>=1 and key%1==0,'invalid save table array key')
   count=count+1
  end
  assert(count==#value,'sparse save table array')
  for i=1,count do assert(value[i]~=nil,'missing save table array entry')end
  return count
 end
 local names={'_data','_links','_specialKeyData','_specialKeyLinks'}
 for _,name in ipairs(names)do assert(type(graph[name])=='table','missing save table column')end
 local count=array(graph._data)
 assert(count>0,'missing save table root')
 for _,name in ipairs(names)do assert(array(graph[name])==count,'save table column size mismatch')end
 local result={}
 for i=1,count do result[i]={}end
 local function link(id)
  assert(type(id)=='number'and id>=1 and id<=count and id%1==0,'invalid save table link')
  return result[id]
 end
 for i=1,count do
  for _,name in ipairs(names)do assert(type(graph[name][i])=='table','invalid save table node')end
  local target=result[i]
  for key,value in pairs(graph._data[i])do
   assert(type(key)=='string'and scalar(value),'invalid save table scalar')
   target[key]=value
  end
  for key,id in pairs(graph._links[i])do
   assert(type(key)=='string','invalid save table reference key');target[key]=link(id)
  end
  local special=graph._specialKeyData[i]
  for j=1,array(special)do
   local pair=special[j];assert(array(pair)==2,'invalid save table pair size')
   assert(type(pair)=='table'and(type(pair[1])=='number'or type(pair[1])=='boolean')and scalar(pair[2]),'invalid save table key/value')
   target[pair[1]]=pair[2]
  end
  local references=graph._specialKeyLinks[i]
  for j=1,array(references)do
   local pair=references[j];assert(array(pair)==2,'invalid save table reference size')
   assert(type(pair)=='table'and(type(pair[1])=='number'or type(pair[1])=='boolean'),'invalid save table reference pair')
   target[pair[1]]=link(pair[2])
  end
 end
 return result[1]
end
return {copy=copy,serialize=serialize,deserialize=function(graph)return pcall(decode,graph)end}
)lua";
}
int PushSaveStateTableCodec(lua_State* state) {
    if(luaL_loadbuffer(state,kModule,sizeof(kModule)-1,"@save-state-table-codec.lua")!=LUA_OK)
        return lua_error(state);
    lua_call(state,0,1);return 1;
}
}
