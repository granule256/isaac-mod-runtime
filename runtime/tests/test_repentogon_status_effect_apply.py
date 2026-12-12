"""Per-status Lua arguments and native return decoding for 1465/1466."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from . import test_support

ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "interfaces/lua/repentogon_entity_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "interfaces/lua/color_api.hpp"
#include "lua_object_handles.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
extern "C" {
#include "lauxlib.h"
#include "lualib.h"
}
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <string>
#include <cstdarg>
namespace LuaRuntime {
std::uintptr_t EngineModuleBase() noexcept{return 0;}
int ReportAndRecordLuaError(lua_State* L,const char* message,...){
 va_list args;va_start(args,message);lua_pushvfstring(L,message,args);va_end(args);return lua_error(L);
}
}
namespace isaac::runtime {
bool EntityLifetimeAlive(const LuaRuntime::EntityLifetimeToken*)noexcept{return false;}
bool IsLiveEntityPointer(std::uintptr_t)noexcept{return false;}
std::uintptr_t ResolveEngineReceiver(lua_State*,FieldReceipt,int){return 0;}
}
using namespace isaac::runtime;
using namespace isaac::runtime::status_effect;
static Parameters p;
static int Decode(lua_State* L) {
 const int top=lua_gettop(L);
 const bool apply=DecodeReturn(L,1,p);
 assert(lua_gettop(L)==top);
 lua_pushboolean(L,apply);lua_pushinteger(L,p.duration);
 lua_pushnumber(L,p.amount);lua_pushboolean(L,p.flag);
 lua_pushnumber(L,p.direction.x);lua_pushnumber(L,p.direction.y);
 lua_pushnumber(L,p.color.tint[0]);lua_pushnumber(L,p.color.colorize[3]);
 lua_pushnumber(L,p.color.shift[2]);return 9;
}
struct Arguments {
 std::string types;
 void AddInteger(std::int64_t n){types+='i';assert(n==p.status||n==p.duration);}
 void AddEntity(std::uintptr_t n){types+='e';assert(n==p.entity);}
 void AddReference(std::uintptr_t n){types+='r';assert(n==p.source);}
 void AddBoolean(bool n){types+='b';assert(n==p.flag);}
 void AddFloat(float n){types+='f';assert(n==p.amount);}
 void AddVector(float x,float y){types+='v';assert(x==p.direction.x&&y==p.direction.y);}
 void AddColor(std::uintptr_t n){types+='c';assert(n==reinterpret_cast<std::uintptr_t>(&p.color));}
};
int main(int argc,char** argv){
 assert(!VerifiedNativeEntry(1,2,nullptr,16));
 SetNativeEntryVerifier(+[](std::uintptr_t base,std::uintptr_t offset,const std::uint8_t*,std::size_t size)noexcept{return base==1&&offset==2&&size==16;});
 assert(VerifiedNativeEntry(1,2,nullptr,16));assert(!VerifiedNativeEntry(1,3,nullptr,16));
 SetNativeEntryVerifier(nullptr);
 auto* L=luaL_newstate();luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);
 luaL_requiref(L,"math",luaopen_math,1);lua_pop(L,1);
 luaL_requiref(L,"table",luaopen_table,1);lua_pop(L,1);
 luaL_requiref(L,"string",luaopen_string,1);lua_pop(L,1);
 for(const auto* name:{LuaRuntime::kVectorMetatable,LuaRuntime::kColorMetatable}){
  luaL_newmetatable(L,name);lua_pushstring(L,name==LuaRuntime::kVectorMetatable?"Vector":"Color");lua_setfield(L,-2,"__type");lua_pop(L,1);
 }
 lua_pushcfunction(L,CreateVectorHandle);lua_setglobal(L,"Vector");
 lua_pushcfunction(L,CreateColorHandle);lua_setglobal(L,"Color");
 lua_pushcfunction(L,ColorSetColorize);lua_setglobal(L,"SetColorize");
 lua_pushcfunction(L,Decode);lua_setglobal(L,"decode");
 lua_pushcfunction(L,CombineReturn);lua_setglobal(L,"_combineStatus");
 auto run=[&](const char* script){if(luaL_dostring(L,script)){std::fprintf(stderr,"%s\n",lua_tostring(L,-1));std::abort();}};
 for(int status=0;status<16;++status){
  p={};p.status=status;p.duration=20;p.entity=123;p.source=456;
  Arguments args;AppendArguments(args,p);
  const auto expected=status==9?"iervb":status==14?"ierfcb":(status==3||status==12)?"ierfb":"ierb";
  // Duration is an integer immediately after Source.
  std::string shape=expected;shape.insert(3,"i");assert(args.types==shape);
  run("local a,d=decode(false);assert(not a and d==20);a,d=decode(true);assert(a and d==20);a,d=decode(37);assert(a and d==37);a,d=decode(3.5);assert(a and d==37)");
  const bool tableAllowed=status==3||status==4||status==5||status==6||status==7||status==9||status==11||status==12||status==13||status==14;
  if(!tableAllowed){run("local a,d=decode({99,true});assert(a and d==37)");continue;}
  if(status==9)run("local a,d,_,f,x,y=decode({41,Vector(3,-4),true});assert(a and d==41 and f and x==3 and y==-4)");
  else if(status==14)run("local c=Color(0.5,0.6,0.7,0.8,1,2,3);SetColorize(c,0.1,0.2,0.3,0.4);local a,d,n,f,_,_,r,z,b=decode({42,0.25,c,true});assert(a and d==42 and n==0.25 and f and r==0.5 and math.abs(z-0.4)<0.00001 and b==3)");
  else if(status==3||status==12)run("local a,d,n,f=decode({43,7.25,true});assert(a and d==43 and n==7.25 and f)");
  else run("local a,d,_,f=decode({44,true});assert(a and d==44 and f)");
  const auto saved=p;
  run("decode({'bad',true});decode({2, 'bad'});decode({1,false,false,false,false})");
  assert(std::memcmp(&saved,&p,sizeof(p))==0);
 }
 p={};p.status=7;p.duration=9;
 run("local _,d=decode(4294967297);assert(d==1);_,d=decode({2147483648,false,nil,17});assert(d==-2147483648)");
 run("local d,f,_,_,t=_combineStatus(7,{30,true},20,false,nil,nil,nil);assert(d==30 and f and t[1]==30 and t[2]);d,f,_,_,t=_combineStatus(7,40,d,f,nil,nil,t);assert(d==40 and t[1]==40);assert(not pcall(_combineStatus,7,{1,'bad'},20,false,nil,nil,nil));assert(not pcall(_combineStatus,0,{},20,false,nil,nil,nil));assert(not pcall(_combineStatus,7,2.5,20,false,nil,nil,nil))");
 if(argc>1&&luaL_dofile(L,argv[1])){std::fprintf(stderr,"%s\n",lua_tostring(L,-1));return 1;}
 lua_close(L);
}
'''


class StatusEffectApplyTests(unittest.TestCase):
    def test_all_status_shapes_and_return_values(self):
        header = ROOT / 'src/interfaces/lua/repentogon_entity_api.hpp'
        self.assertIn('namespace status_effect', header.read_text(),
                      '1465/1466 per-status ABI is not implemented')
        with tempfile.TemporaryDirectory(prefix='status-lua-') as folder:
            work = test_support.prepare_harness_directory(Path(folder))
            (work / 'test.cpp').write_text(DRIVER)
            objects = test_support.lua_harness_objects(ROOT / 'source', work)
            binary = work / 'test'
            command = ['c++', *test_support.HARNESS_COMPILE_FLAGS, '-ffunction-sections', '-fdata-sections',
                       '-Wl,-dead_strip', '-I', str(work / 'compatibility'),
                       '-I', str(ROOT / 'source'), '-I', str(ROOT / 'src'),
                       '-I', str(ROOT / 'source' / test_support.LUA_SOURCE_RELATIVE),
                       str(work / 'test.cpp'),
                       *[str(ROOT / 'src/interfaces/lua' / name) for name in
                         ['repentogon_entity_api.cpp', 'vector_api.cpp', 'color_api.cpp']],
                       *map(str, objects), '-o', str(binary)]
            build = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            arguments = [str(binary)]
            if os.environ.get('STATUS_EFFECT_CONTRACT_SCRIPT'):
                arguments.append(os.environ['STATUS_EFFECT_CONTRACT_SCRIPT'])
            result = subprocess.run(arguments, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
