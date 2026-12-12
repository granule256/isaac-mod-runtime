"""Bounded INI parser, PC identity and atomic-port failure behavior."""
from pathlib import Path
import subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[1]
DRIVER=r'''
#include "interfaces/lua/repentogon_imgui_settings.hpp"
#include <cassert>
#include <cstring>
#include <string>
using namespace isaac::runtime;
namespace settings=isaac::runtime::imgui_settings;
struct Files:ISaveFilePort {
 std::string bytes;unsigned reads{},writes{};StatusCode readStatus=StatusCode::NotFound;bool failure{};
 Status Read(std::string_view,char* out,std::size_t cap,std::size_t* size) noexcept override {++reads;*size=bytes.size();if(readStatus!=StatusCode::Ok)return Status{readStatus};if(bytes.size()>cap)return Status{StatusCode::CapacityExceeded};std::memcpy(out,bytes.data(),bytes.size());return Status::Ok();}
 Status Write(std::string_view,std::string_view data) noexcept override {++writes;if(failure)return Status{StatusCode::IoFailure};bytes=data;readStatus=StatusCode::Ok;return Status::Ok();}
 Status Remove(std::string_view) noexcept override{return Status{StatusCode::Unsupported};}
 Status Exists(const char*,bool*) noexcept override{return Status{StatusCode::Unsupported};}
};
int main(){
 // Independently calculated from the pinned PC CRC lookup table (not this helper).
 assert(settings::WindowId("123456789")==0xe3069283U);
 assert(settings::WindowId("Title")==0x85aee38bU);
 assert(settings::WindowId("Title###stable")==0xa449029aU);
 assert(settings::WindowId("Other###stable")==0xa449029aU);
 assert(settings::WindowId(std::string_view("Title\0ignored",13))==0x85aee38bU);
 Files file;settings::Store store;assert(store.Load(nullptr).code()==StatusCode::Unsupported);
 assert(store.Load(&file).ok()&&file.reads==1);const settings::Geometry g{10,20,300,100,true};
 assert(store.Put(1,g).ok());file.failure=true;assert(store.Flush(&file).code()==StatusCode::IoFailure);
 file.failure=false;assert(store.Flush(&file).ok()&&file.writes==2);
 assert(store.Put(1,g).ok()&&store.Flush(&file).ok()&&file.writes==2);
 settings::Store startup;assert(startup.Load(&file).ok());assert(*startup.Find(1)==g);
 assert(startup.Put(2,{30,40,50,60,false}).ok()&&startup.Flush(&file).ok());
 settings::Store next;assert(next.Load(&file).ok()&&next.Find(1)&&next.Find(2));
 Files other;assert(next.Load(&other).code()==StatusCode::Rejected&&next.Flush(&other).code()==StatusCode::Rejected&&other.writes==0);
 for(const char* broken:{"[Window][ID=00000001]\nPos=1,2\n", "[Window][ID=00000001]\nPos=1,2\nSize=0,100\nCollapsed=0\n", "[Window][ID=00000001]\nPos=1,2\nSize=10,10\nCollapsed=2\n"}) {
  Files corrupt;corrupt.bytes=broken;corrupt.readStatus=StatusCode::Ok;settings::Store bad;
  assert(bad.Load(&corrupt).code()==StatusCode::Corrupted);assert(!bad.Flush(&corrupt).ok()&&corrupt.writes==0);
 }
 Files capacity;settings::Store full;assert(full.Load(&capacity).ok());
 for(std::uint32_t i=0;i<settings::kCapacity;++i)assert(full.Put(i,g).ok());
 assert(full.Put(0x10000,g).code()==StatusCode::CapacityExceeded&&full.Flush(&capacity).ok());
 assert(capacity.bytes.size()<settings::kMaximumBytes);
 settings::Store reload;assert(reload.Load(&capacity).ok()&&reload.Find(255));
 Files docked;docked.readStatus=StatusCode::Ok;
 docked.bytes="[Docking][Data]\nDockNode ID=0x00000001 Pos=350,20 Size=300,300 Split=X\n  DockNode ID=0x00000002 Parent=0x00000001 SizeRef=147,300 Selected=0x9AD984F4\n  DockNode ID=0x00000003 Parent=0x00000001 SizeRef=151,300 Selected=0xD2EA3400\n\n[Window][ID=00000001]\nPos=10,20\nSize=300,100\nCollapsed=0\n";
 settings::Store docking;assert(docking.Load(&docked).ok());
 assert(docking.Put(1,{20,30,300,100,false}).ok()&&docking.Flush(&docked).ok());
 assert(docked.bytes.find("[Docking][Data]")!=std::string::npos&&docked.bytes.find("Selected=0x9AD984F4")!=std::string::npos);
}
'''
class ImGuiSettingsStoreTests(unittest.TestCase):
 def test_pc_hash_bounded_ini_and_failed_writes(self):
  with tempfile.TemporaryDirectory() as d:
   source=Path(d)/'test.cpp';source.write_text(DRIVER);binary=Path(d)/'test'
   r=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(ROOT/'src'),str(source),'-o',str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(binary)],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
