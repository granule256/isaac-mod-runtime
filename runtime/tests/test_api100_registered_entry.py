"""API entry caches accept only a fully verified installed extension relay."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_support
ROOT=Path(__file__).resolve().parents[1]
DRIVER=r'''
#include "interfaces/lua/api100_native.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include <cassert>
using namespace isaac::runtime;
static std::array<std::uint8_t,16> original,patched,image;
static std::uintptr_t base;
static unsigned failures,checks;
namespace LuaRuntime {std::uintptr_t EngineModuleBase()noexcept{return base;} int ReportAndRecordLuaError(lua_State*,const char*,...){++failures;return 0;}}
extern "C" int luaL_error(lua_State*,const char*,...){++failures;return 0;}
static bool Verify(std::uintptr_t a,const std::uint8_t* bytes,std::size_t n,engine_call::ReadableCheck read)noexcept{
 ++checks;return n==16&&a==base+64&&read(a,n)&&std::memcmp(bytes,original.data(),16)==0&&std::memcmp(engine_memory::AsObject(a),patched.data(),16)==0;
}
int main(){
 original.fill(1);patched.fill(2);image=patched;base=engine_memory::AddressOf(image.data())-64;
 api100_native::Entry entry{64,original.data()};api100_native::Cache cache{};
 assert(api100_native::Resolve(nullptr,entry,cache)==0&&failures==1);
 engine_call::SetInstalledEntryVerifier(Verify);
 assert(api100_native::Resolve(nullptr,entry,cache)==base+64&&checks==1);
 assert(api100_native::Resolve(nullptr,entry,cache)==base+64&&checks==1);
 image[5]^=1;api100_native::Cache bad{};assert(api100_native::Resolve(nullptr,entry,bad)==0&&failures==2);
 engine_call::SetInstalledEntryVerifier(nullptr);
}
'''
SWITCH_SPAWN_DRIVER=r'''
// Keep platform memory/Lua declarations host-side, then compile the unchanged
// production resolver's Switch branch. No extracted body or verifier bypass.
#include "interfaces/lua/repentogon_entity_api.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "lua_runtime.hpp"
#define __SWITCH__ 1
#include "interfaces/lua/api100_native.cpp"
#undef __SWITCH__
#include "interfaces/lua/repentogon_split_tear_api.hpp"
#include <cassert>
#include <cstdio>
#include <stdexcept>
using namespace isaac::runtime;
alignas(16) static std::array<std::uint8_t,kGameSpawnExOffset+32> image{},nextImage{};
alignas(16) static std::array<std::uint8_t,relay::kSlotBytes> slot{},foreignSlot{};
static std::uintptr_t base=reinterpret_cast<std::uintptr_t>(image.data()),fallback{};
static unsigned lookups{},errors{};
namespace LuaRuntime {
std::uintptr_t EngineModuleBase()noexcept{return base;}
int ReportAndRecordLuaError(lua_State*,const char* message,...){++errors;throw std::runtime_error(message);}
}
namespace isaac::runtime {
std::uintptr_t EntryRelayFallbackEntry(HookId id)noexcept {
 ++lookups;return id==HookId::GameSpawnEx?fallback:0;
}
}
int main(){
 const auto& spawn=split_tear_api::abi::kEntries[split_tear_api::abi::Spawn];
 assert(spawn.offset==kGameSpawnExOffset&&spawn.guard==kGameSpawnExExpectedBytes);
 const api100_native::Entry spec{spawn.offset,spawn.guard.data()};
 auto* entry=image.data()+spawn.offset;
 auto target=base+spawn.offset;
 api100_native::Cache cache{};
 std::memcpy(entry,spawn.guard.data(),16);
 assert(api100_native::Resolve(nullptr,spec,cache)==target&&lookups==0);
 auto reject=[&](const char* label,const api100_native::Entry& candidate){
  api100_native::Cache fresh{};const auto before=errors;bool rejected=false;
  try{api100_native::Resolve(nullptr,candidate,fresh);}
  catch(const std::runtime_error& e){rejected=std::strcmp(e.what(),"api100 native entry guard mismatch")==0;}
  assert(rejected&&errors==before+1&&!fresh.valid);
  std::printf("rejected: %s\n",label);
 };
 relay::BuildSlotImage(slot.data(),target,spawn.guard.data(),0);
 const auto slotBase=reinterpret_cast<std::uintptr_t>(slot.data());
 relay::BuildEntryPatch(entry,slotBase);
 reject("missing registered fallback",spec);
 fallback=slotBase+relay::kSlotFallbackOffset;
 relay::BuildSlotImage(foreignSlot.data(),target,spawn.guard.data(),0);
 relay::BuildEntryPatch(entry,reinterpret_cast<std::uintptr_t>(foreignSlot.data()));
 reject("foreign slot with identical original prologue",spec);
 relay::BuildEntryPatch(entry,slotBase);
 entry[0]^=1;reject("foreign entry instruction",spec);entry[0]^=1;
 for(auto byte:{relay::kSlotFallbackOffset,relay::kSlotFallbackJumpOffset,relay::kSlotFallbackTargetOffset}){
  slot[byte]^=1;reject("corrupt fallback prologue/jump/return target",spec);slot[byte]^=1;
 }
 const auto& unknown=split_tear_api::abi::kEntries[split_tear_api::abi::RandomU32];
 relay::BuildSlotImage(foreignSlot.data(),base+unknown.offset,unknown.guard.data(),0);
 relay::BuildEntryPatch(image.data()+unknown.offset,reinterpret_cast<std::uintptr_t>(foreignSlot.data()));
 reject("unmapped entry with a well-formed relay",{unknown.offset,unknown.guard.data()});
 cache={};
 try{
  if(api100_native::Resolve(nullptr,spec,cache,0x1234)!=target)return 1;
 }catch(const std::runtime_error& e){
  std::fprintf(stderr,"legal GameSpawnEx relay rejected by production Resolve: %s\n",e.what());return 2;
 }
 assert(cache.valid&&cache.base==base);
 std::puts("accepted: owned GameSpawnEx relay; returned public entry, not fallback or host");
 const auto checked=lookups;
 assert(api100_native::Resolve(nullptr,spec,cache)==target&&lookups==checked);
 // A changed module base must invalidate the old success and authenticate again.
 base=reinterpret_cast<std::uintptr_t>(nextImage.data());
 bool rejected=false;
 try{api100_native::Resolve(nullptr,spec,cache);}catch(const std::runtime_error&){rejected=true;}
 assert(rejected&&!cache.valid&&cache.base==base&&lookups>checked);
 target=base+spawn.offset;
 relay::BuildSlotImage(slot.data(),target,spawn.guard.data(),0);
 relay::BuildEntryPatch(nextImage.data()+spawn.offset,slotBase);
 assert(api100_native::Resolve(nullptr,spec,cache)==target&&cache.valid);
 std::puts("passed: hot cache, base invalidation, retry after failed authentication");
}
'''
class Api100RegisteredEntryTests(unittest.TestCase):
 def test_switch_spawn_owned_relay_through_production_resolver(self):
  with tempfile.TemporaryDirectory(prefix='api100-spawn-')as tmp:
   p=test_support.prepare_harness_directory(Path(tmp));(p/'test.cpp').write_text(SWITCH_SPAWN_DRIVER)
   includes=[p/'compatibility',ROOT/'source',ROOT/'src',ROOT/'source/third_party/lua-5.3.3/src']
   cmd=['c++',*test_support.HARNESS_COMPILE_FLAGS,*[f'-I{x}'for x in includes],str(p/'test.cpp'),'-o',str(p/'test')]
   r=subprocess.run(cmd,capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'test')],capture_output=True,text=True)
   print(r.stdout,end='')
   self.assertEqual(r.returncode,0,r.stdout+r.stderr)

 def test_registered_relay_and_foreign_patch_rejection(self):
  with tempfile.TemporaryDirectory(prefix='api100-entry-')as tmp:
   p=test_support.prepare_harness_directory(Path(tmp));(p/'test.cpp').write_text(DRIVER)
   includes=[p/'compatibility',ROOT/'source',ROOT/'src',ROOT/'source/third_party/lua-5.3.3/src']
   cmd=['c++',*test_support.HARNESS_COMPILE_FLAGS,*[f'-I{x}'for x in includes],str(p/'test.cpp'),str(ROOT/'src/interfaces/lua/api100_native.cpp'),'-o',str(p/'test')]
   r=subprocess.run(cmd,capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'test')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
