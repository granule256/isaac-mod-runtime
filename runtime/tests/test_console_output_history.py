"""Front deletion releases native resources and recycles blocks without touching commands."""
from pathlib import Path
import subprocess,tempfile,unittest
RUNTIME=Path(__file__).resolve().parents[1]
DRIVER=r'''
#include "infrastructure/console/console_output_history.hpp"
#include <array>
#include <cassert>
#include <vector>
using namespace isaac::runtime::console;
static std::vector<void*> singleFreed,arrayFreed;
void Single(void* p){singleFreed.push_back(p);}
void Array(void* p){arrayFreed.push_back(p);}
template<class T>void Put(unsigned char* p,std::size_t offset,T value){std::memcpy(p+offset,&value,sizeof(value));}
template<class T>T Get(const unsigned char* p,std::size_t offset){T out{};std::memcpy(&out,p+offset,sizeof(out));return out;}
int main(){
 alignas(8) std::array<unsigned char,0x200> console{};
 std::array<std::array<unsigned char,85*0x30>,4> blocks{};
 std::array<std::uintptr_t,4> map{};
 for(std::size_t b=0;b<4;++b){map[b]=reinterpret_cast<std::uintptr_t>(blocks[b].data());for(std::size_t j=0;j<85;++j){auto* e=blocks[b].data()+j*0x30;e[0]=2;e[1]='a';}}
 const auto m=reinterpret_cast<std::uintptr_t>(map.data());
 Put(console.data(),0x58,m);Put(console.data(),0x60,m+32);Put(console.data(),0x70,std::uint64_t{84});Put(console.data(),0x78,std::uint64_t{100});
 std::memset(console.data()+0x80,0xa5,0x40);
 char text[32]="a native long output line";int breaks[4]{};
 auto* longEntry=blocks[0].data()+84*0x30;Put(longEntry,0,std::uint64_t{33});Put(longEntry,8,std::uint64_t{25});Put(longEntry,16,reinterpret_cast<std::uintptr_t>(text));
 Put(blocks[1].data(),0x20,reinterpret_cast<std::uintptr_t>(breaks));
 assert(PopConsoleOutputHistoryObject(console.data(),2,Single,Array));
 assert(Get<std::uint64_t>(console.data(),0x70)==86&&Get<std::uint64_t>(console.data(),0x78)==98);
 assert(singleFreed.size()==1&&singleFreed[0]==text&&arrayFreed.size()==1&&arrayFreed[0]==breaks);
 assert(PopConsoleOutputHistoryObject(console.data(),85,Single,Array));
 assert(Get<std::uint64_t>(console.data(),0x70)==86&&Get<std::uint64_t>(console.data(),0x78)==13&&Get<std::uintptr_t>(console.data(),0x58)==m+8);
 assert(singleFreed.size()==2&&singleFreed[1]==blocks[0].data());
 assert(PopConsoleOutputHistoryObject(console.data(),1000,Single,Array));assert(Get<std::uint64_t>(console.data(),0x78)==0);
 for(std::size_t i=0x80;i<0xc0;++i)assert(console[i]==0xa5);
 const auto before=console;assert(PopConsoleOutputHistoryObject(console.data(),0,Single,Array));assert(console==before);
 Put(console.data(),0x78,std::uint64_t{65537});const auto corrupt=console;
 assert(!PopConsoleOutputHistoryObject(console.data(),2,Single,Array));assert(console==corrupt&&singleFreed.size()==2&&arrayFreed.size()==1);
}
'''
class ConsoleOutputHistoryTests(unittest.TestCase):
 def test_native_front_deletion_and_resource_lifetime(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'test.cpp').write_text(DRIVER)
   r=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-I'+str(RUNTIME/'src'),str(p/'test.cpp'),'-o',str(p/'test')],capture_output=True,text=True)
   self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'test')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
