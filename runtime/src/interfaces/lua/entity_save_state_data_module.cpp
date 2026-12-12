#include "interfaces/lua/entity_save_state_data_module.hpp"
#include "interfaces/lua/save_state_table_codec.hpp"
extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {
constexpr char kModule[]=R"lua(
local modKey,entityKey,stateKey,codec=...
local encode,decode=json.encode,json.decode
local report=Isaac and Isaac.DebugString
local groups={}
local function groupKey(key)
 assert(type(key)=='string'and #key>0,'invalid mod identity')
 local value=groups[key]
 if not value then
  value={entities=setmetatable({},{__mode='k'}),states={}};groups[key]=value
 end
 return value
end
local function group(mod)return groupKey(modKey(mod))end
local function id(value)
 assert(type(value)=='number'and value>=1 and value%1==0,'invalid save state ID')
 return value
end
local function obtain(data,key)
 local value=data[key];local existed=value~=nil
 if not existed then value={};data[key]=value end
 return value,existed
end
local function getEntity(mod,entity)return obtain(group(mod).entities,entityKey(entity))end
local function tryEntity(mod,entity)return group(mod).entities[entityKey(entity)]end
local function getState(mod,state)return obtain(group(mod).states,id(stateKey(state)))end
local function tryState(mod,state)return group(mod).states[id(stateKey(state))]end
local function store(entity,saveId)
 local key=entityKey(entity);saveId=id(saveId)
 for _,value in pairs(groups)do
  local data=value.entities[key]
  if data then value.states[saveId]=codec.copy(data)end
 end
end
local function restore(entity,saveId)
 local key=entityKey(entity);saveId=id(saveId)
 for _,value in pairs(groups)do
  local data=value.states[saveId]
  value.entities[key]=data and codec.copy(data)or nil
 end
end
local function clear(ids)
 for _,number in ipairs(ids)do id(number)end
 for _,value in pairs(groups)do
  for _,number in ipairs(ids)do value.states[number]=nil end
 end
end
local function copy(sources,targets)
 assert(#sources==#targets,'save state copy size mismatch')
 for i=1,#sources do id(sources[i]);id(targets[i])end
 for _,value in pairs(groups)do
  for i=1,#sources do
   local data=value.states[sources[i]]
   if data then value.states[targets[i]]=codec.copy(data)end
  end
 end
end
local function export(ids,checksum)
 for fileId,number in pairs(ids)do id(fileId);id(number)end
 local result={}
 for owner,value in pairs(groups)do
  local remapped={}
  for fileId,number in pairs(ids)do remapped[fileId]=value.states[number]end
  result[owner]={version=1,checksum=checksum,data=codec.serialize(remapped)}
 end
 return result
end
local function decodePayload(sources,targets,payload,checksum)
 if #sources~=#targets then return false,'save state mapping size mismatch'end
 for i=1,#sources do
  if type(sources[i])~='number'or sources[i]<1 or sources[i]%1~=0 or
     type(targets[i])~='number'or targets[i]<1 or targets[i]%1~=0 then return false,'invalid save state mapping'end
 end
 if type(payload)~='table'or payload.version~=1 then return false,'unsupported save data version'end
 if payload.checksum~=checksum then return false,'save data checksum mismatch'end
 local ok,data=codec.deserialize(payload.data)
 if not ok then return false,data end
 local pending={}
 for i=1,#sources do
  local value=data[sources[i]]
  if type(value)=='table'then pending[targets[i]]=value end
 end
 return true,pending
end
local function import(owner,sources,targets,payload,checksum)
 if type(owner)~='string'or #owner==0 then return false,'invalid mod identity'end
 local ok,pending=decodePayload(sources,targets,payload,checksum)
 if not ok then return false,pending end
 local destination=groupKey(owner).states
 for key,value in pairs(pending)do destination[key]=value end
 return true
end
local function exportText(ids,checksum)
 for fileId,number in pairs(ids)do id(fileId);id(number)end
 local parts={}
 for owner,value in pairs(groups)do
  -- A bad owner's metamethod/value must not prevent healthy mods saving.
  -- Encode once per owner, as the PC writer does; combining JSON fragments
  -- avoids walking every serialized table a second time for the bundle.
  local ok,text=pcall(function()
   local remapped={}
   for fileId,number in pairs(ids)do remapped[fileId]=value.states[number]end
   return encode({version=1,checksum=checksum,data=codec.serialize(remapped)})
  end)
  if ok then parts[#parts+1]=encode(owner)..':'..text
  elseif report then pcall(report,'[ESSM] Cannot serialize '..owner..': '..tostring(text))end
 end
 return '{'..table.concat(parts,',')..'}'
end
local function importText(sources,targets,text,checksum)
 local decoded,payloads=pcall(decode,text)
 if not decoded or type(payloads)~='table'then return false,'invalid entity save data'end
 if #sources~=#targets then return false,'save state mapping size mismatch'end
 for i=1,#sources do
  if type(sources[i])~='number'or sources[i]<1 or sources[i]%1~=0 or
     type(targets[i])~='number'or targets[i]<1 or targets[i]%1~=0 then return false,'invalid save state mapping'end
 end
 local pending={}
 for owner,payload in pairs(payloads)do
  if type(owner)~='string'or #owner==0 then return false,'invalid mod identity'end
  local called,ok,data=pcall(decodePayload,sources,targets,payload,checksum)
  if called and ok then pending[owner]=data
  elseif report then pcall(report,'[ESSM] Cannot deserialize '..owner..': '..tostring(called and data or ok))end
 end
 -- A bad mod payload is isolated as in PC's per-mod files. All healthy
 -- payloads are validated before publishing any of their state tables.
 for owner,data in pairs(pending)do
  local destination=groupKey(owner).states
  for key,value in pairs(data)do destination[key]=value end
 end
 return true
end
return {getEntity=getEntity,tryEntity=tryEntity,getState=getState,tryState=tryState,
 store=store,restore=restore,clear=clear,copy=copy,export=export,import=import,
 exportText=exportText,importText=importText}
)lua";
}
int PushEntitySaveStateDataModule(lua_State* state) {
    const auto first=lua_gettop(state)-2;
    if(first<1)return luaL_error(state,"entity save state key resolvers are missing");
    for(int i=0;i<3;++i)luaL_checktype(state,first+i,LUA_TFUNCTION);
    if(luaL_loadbuffer(state,kModule,sizeof(kModule)-1,"@entity-save-state-data.lua")!=LUA_OK)
        return lua_error(state);
    lua_insert(state,first);PushSaveStateTableCodec(state);lua_call(state,4,1);return 1;
}
}
