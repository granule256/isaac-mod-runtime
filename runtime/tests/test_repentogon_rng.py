"""REPENTOGON SetSeed defaults stay scoped to the extension environment."""
import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support

SOURCE = Path(__file__).resolve().parents[1] / 'source'
DRIVER = r'''
#include "lua_runtime.hpp"
#include "lua_runtime_state.hpp"
#include "interfaces/lua/rng_api.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
#include "lua_object_handles.hpp"
#include "runtime_constants.hpp"
#include "ports/save_file_port.hpp"
extern "C" {
#include <lauxlib.h>
}
#include <cassert>
#include <cstring>
using namespace isaac::runtime;
struct Files final : ISaveFilePort {
 bool enabled;
 explicit Files(bool value):enabled(value){}
 Status Read(std::string_view name, char* out, std::size_t capacity, std::size_t* size) noexcept override {
  if(name!="isaac-repentogon-state.txt"){*size=0;return Status{StatusCode::NotFound};}
  const char* value=enabled?"isaac-repentogon 1\nenabled 1\n":"isaac-repentogon 1\nenabled 0\n";
  *size=std::strlen(value);assert(capacity>=*size);std::memcpy(out,value,*size);return Status::Ok();
 }
 Status Write(std::string_view,std::string_view) noexcept override {return Status::Ok();}
 Status Remove(std::string_view) noexcept override {return Status{StatusCode::Unsupported};}
 Status Exists(const char*,bool*) noexcept override {return Status{StatusCode::Unsupported};}
};
static bool Ready() noexcept{return true;}
static unsigned calls;
static std::uint32_t lastSeed,lastShift;
static unsigned vectorCalls;
static unsigned char module[0x8c0260 + 81 * 12];
static LuaRuntime::VectorHandle SeedVector(std::uint32_t seed) {
 assert(seed == 0x12345678); ++vectorCalls;
 return {0.6F, -0.8F};
}
static void SetSeed(void* object,std::uint32_t seed,std::uint32_t shift){
 ++calls;lastSeed=seed;lastShift=shift;
 const std::uint32_t fields[]{seed,5,9,7};
 std::memcpy(object,fields,sizeof(fields));
}
static std::uint32_t Step(void* object){
 std::uint32_t fields[4];std::memcpy(fields,object,sizeof(fields));
 auto value=fields[0];value^=value>>fields[1];value^=value<<fields[2];value^=value>>fields[3];
 std::memcpy(object,&value,sizeof(value));return value;
}
static void Next(void* object){Step(object);}
static std::uint32_t RandomInt(void* object,std::uint32_t bound){const auto value=Step(object);return bound?value%bound:0;}
static float RandomFloat(void* object){return static_cast<float>(Step(object))*0x1p-32f;}
int main(int argc,char**argv){
 const bool enabled=argc>1&&!std::strcmp(argv[1],"enabled");
 Files files(enabled);SetSessionSaveFilePort(&files);LuaRuntime::ObserveGameThread();
 const repentogon::NativePort port{Ready,Ready};repentogon::SetNativePort(&port);
 LuaRuntime::SetRngBindings(reinterpret_cast<std::uintptr_t>(&SetSeed),reinterpret_cast<std::uintptr_t>(&Next));
 LuaRuntime::SetRngRandomBindings(reinterpret_cast<std::uintptr_t>(&RandomInt),reinterpret_cast<std::uintptr_t>(&RandomFloat));
 const unsigned char vectorEntry[]{0xff,0x03,0x01,0xd1,0xe9,0x23,0x02,0x6d,
                                   0xfd,0x7b,0x03,0xa9,0xfd,0xc3,0x00,0x91};
 const std::uint32_t triple[]{5,9,7};
 std::memcpy(module+0x358d0,vectorEntry,sizeof(vectorEntry));
 std::memcpy(module+0x44e3c0,kRngSetSeedExpectedBytes.data(),16);
 std::memcpy(module+0x8c0260+80*12,triple,sizeof(triple));
 LuaRuntime::SetEngineModuleBase(reinterpret_cast<std::uintptr_t>(module));
 SetRepentogonRngVectorTestBinding(reinterpret_cast<std::uintptr_t>(&SeedVector));
 const char* script=enabled?R"lua(
assert(REPENTOGON and REPENTOGON.FullCompatibility==false)
local r=RNG()
r:SetSeed(123);assert(r:GetSeed()==123)
r:SetSeed(456,nil);assert(r:GetSeed()==456)
r:SetSeed(-1);assert(r:GetSeed()==4294967295)
r:SetSeed('789','80');assert(r:GetSeed()==789)
r:SetSeed(321,4294967331);assert(r:GetSeed()==321)
for _,args in ipairs({{}, {0}, {4294967296}, {1.5}, {1,-1}, {1,81}, {1,0.5}, {'x'}, {1,{}}}) do
 assert(not pcall(function()r:SetSeed(table.unpack(args))end))
end
r:SetSeed(1,0);assert(r:GetSeed()==1)
local expected=r:PhantomNext();assert(r:GetSeed()==1 and expected==r:Next())
assert(r:PhantomPrevious()==1 and r:GetSeed()==expected)
assert(r:Previous()==1 and r:GetSeed()==1)
local f=r:PhantomFloat();assert(r:GetSeed()==1 and f==r:RandomFloat())
local seed=r:GetSeed()
local i=r:PhantomInt(-5,5);assert(r:GetSeed()==seed and i==r:RandomInt(-5,5))
seed=r:GetSeed();assert(not pcall(function()r:PhantomInt(4,3)end) and r:GetSeed()==seed)
assert(r:GetShiftIdx()==80 and r:GetSeed()==seed)
local v=RNG(0x12345678,80)
local old=v:GetSeed()
local phantom=v:PhantomVector();assert(v:GetSeed()==old)
assert(math.abs(phantom.X-0.6)<1e-6 and math.abs(phantom.Y+0.8)<1e-6)
local nextSeed=v:PhantomNext()
local actual=v:RandomVector();assert(actual.X==phantom.X and actual.Y==phantom.Y)
assert(v:GetSeed()==nextSeed and nextSeed~=old)
)lua":R"lua(
local r=RNG()
assert(r.PhantomNext==nil and r.Previous==nil and r.PhantomInt==nil)
assert(r.GetShiftIdx==nil and r.PhantomVector==nil and r.RandomVector==nil)
assert(not pcall(function()r:SetSeed(123)end))
assert(not pcall(function()r:SetSeed(123,nil)end))
r:SetSeed(456,7);assert(r:GetSeed()==456)
)lua";
 const auto result=LuaRuntime::InitializeFromBuffer(script,std::strlen(script),"@rng-extension.lua");
 if(result!=LuaRuntime::LuaInitResult::Success){
  char error[2048]{};static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error,sizeof(error)));
  std::fprintf(stderr,"%s\n",error);return 1;
 }
 assert(calls==(enabled?8u:1u));assert(lastSeed==(enabled?0x12345678u:456u));
 assert(lastShift==(enabled?80u:7u));assert(vectorCalls==(enabled?2u:0u));
 assert(LuaRuntime::ShutdownForModReload());
 repentogon::SetNativePort(nullptr);SetSessionSaveFilePort(nullptr);
}
'''


class RepentogonRngTests(unittest.TestCase):
    def test_optional_shift_and_invalid_arguments_are_extension_scoped(self):
        with tempfile.TemporaryDirectory(prefix='repentogon-rng-') as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            for mode in ('enabled', 'disabled'):
                with self.subTest(mode=mode):
                    result = subprocess.run([str(binary), mode], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
