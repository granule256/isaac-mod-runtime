"""PlayerManager must accept verified innate relays and reject damaged entries."""
import subprocess
import tempfile
import unittest
from pathlib import Path
from .test_firetear_installed_relay import function

ROOT = Path(__file__).resolve().parents[2]


class PlayerManagerInstalledEntryTests(unittest.TestCase):
    def test_actual_switch_trinket_queries_after_native_install(self):
        text = (ROOT/'runtime/src/interfaces/lua/repentogon_player_manager_api.cpp').read_text()
        body = function(text, 'bool HasTrinket(lua_State* state,')
        # ARM targets are represented by typed host functions; all production
        # entry checks and the real relay images remain in this test.
        body = body.replace('engine_call::AsFunction<', 'NativeFunction<')
        program = r'''
#include "infrastructure/call/engine_call_access.hpp"
#include "relay/entry_relay.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <type_traits>
using namespace isaac::runtime;
struct lua_State {};
alignas(16) static std::array<unsigned char,128> image{};
alignas(16) static std::array<unsigned char,relay::kSlotBytes> slots[2]{};
constexpr std::uintptr_t kEntityPlayerGetTrinketMultiplierOffset=32;
constexpr std::uintptr_t kEntityPlayerHasTrinketOffset=64;
constexpr std::array<std::uint8_t,16> kEntityPlayerGetTrinketMultiplierExpectedBytes{
 0xff,0x43,1,0xd1,0xfd,0x7b,1,0xa9,0xfd,0x43,0,0x91,0xf8,0x5f,2,0xa9};
constexpr std::array<std::uint8_t,16> kHasTrinketGuard{
 0xfd,0x7b,0xbe,0xa9,0xf4,0x4f,1,0xa9,0xfd,3,0,0x91,0xf3,3,1,0x2a};
namespace LuaRuntime { std::uintptr_t EngineModuleBase(){return reinterpret_cast<std::uintptr_t>(image.data());} }
static bool registered[2]{};
static unsigned calls{};
static bool Verify(std::uintptr_t a,const std::uint8_t* expected,std::size_t n,engine_call::ReadableCheck readable) noexcept {
 for(unsigned i=0;i<2;++i){auto off=i?64U:32U;const auto& guard=i?kHasTrinketGuard:kEntityPlayerGetTrinketMultiplierExpectedBytes;
  if(a!=LuaRuntime::EngineModuleBase()+off||!registered[i]||n!=16||std::memcmp(expected,guard.data(),16))continue;
  std::array<unsigned char,relay::kEntryPatchBytes> patch{};
  std::array<unsigned char,relay::kSlotBytes> slot{};
  auto address=reinterpret_cast<std::uintptr_t>(slots[i].data());
  relay::BuildEntryPatch(patch.data(),address);relay::BuildSlotImage(slot.data(),a,guard.data(),0);
  return readable(a,patch.size())&&readable(address,slot.size())&&
   !std::memcmp(reinterpret_cast<void*>(a),patch.data(),patch.size())&&slot==slots[i];
 }return false;
}
static int luaL_error(lua_State*,const char*message){throw std::runtime_error(message);}
static int Multiplier(void*p,std::uint32_t id){assert(p==reinterpret_cast<void*>(123));++calls;return id==17?2:0;}
static bool Held(void*p,std::uint32_t id,bool ignore){assert(p==reinterpret_cast<void*>(123)&&ignore);++calls;return id==17;}
template<class Fn>Fn NativeFunction(std::uintptr_t a){
 if constexpr(std::is_same_v<Fn,std::int32_t(*)(void*,std::uint32_t)>){assert(a==LuaRuntime::EngineModuleBase()+32);return &Multiplier;}
 else {assert(a==LuaRuntime::EngineModuleBase()+64);return &Held;}
}
#define __SWITCH__ 1
BODY
int main(){lua_State L;
 engine_call::SetInstalledEntryVerifier(Verify);
 for(unsigned i=0;i<2;++i){auto off=i?64U:32U;const auto& guard=i?kHasTrinketGuard:kEntityPlayerGetTrinketMultiplierExpectedBytes;
  auto* entry=image.data()+off;auto target=LuaRuntime::EngineModuleBase()+off;
  std::memcpy(entry,guard.data(),16);assert(HasTrinket(&L,123,17,i));assert(!HasTrinket(&L,123,18,i));
  relay::BuildSlotImage(slots[i].data(),target,guard.data(),0);
  relay::BuildEntryPatch(entry,reinterpret_cast<std::uintptr_t>(slots[i].data()));registered[i]=true;
  try { if(!HasTrinket(&L,123,17,i)){std::fprintf(stderr,"installed query returned false\n");return 1;} }
  catch(const std::exception&e){std::fprintf(stderr,"installed query rejected: %s\n",e.what());return 2;}
  for(unsigned fault=0;fault<3;++fault){auto before=calls;
   if(fault==0)registered[i]=false;else if(fault==1)entry[12]^=1;else slots[i].back()^=1;
   bool rejected=false;try{HasTrinket(&L,123,17,i);}catch(...){rejected=true;}assert(rejected&&calls==before);
   if(fault==0)registered[i]=true;else if(fault==1)entry[12]^=1;else slots[i].back()^=1;
  }
 }
}
'''.replace('BODY', body)
        with tempfile.TemporaryDirectory(prefix='player-manager-entry-') as directory:
            p=Path(directory);(p/'main.cpp').write_text(program)
            result=subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror',
                '-I'+str(ROOT/'runtime/src'),'-I'+str(ROOT/'runtime/source'),
                str(p/'main.cpp'),'-o',str(p/'test')],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            result=subprocess.run([str(p/'test')],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
