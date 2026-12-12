"""Tracker count persistence fails closed without freezing failed unlocks."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
DRIVER=r'''
#include "application/repentogon/completion_achievement_tracker.hpp"
#include "application/repentogon/achievement_state.hpp"
#include <cassert>
#include <map>
using namespace isaac::runtime;
namespace c=completion_achievements;
struct Files:ISaveFilePort {
 unsigned slot=1,writes{};bool failProgress{},failUnlock{};
 std::map<std::string,std::string> data;
 Status GetSaveSlot(unsigned* out) noexcept override{*out=slot;return Status::Ok();}
 Status GetSize(std::string_view name,std::size_t* out) noexcept override{
  const auto i=data.find(std::string(name));if(i==data.end())return Status{StatusCode::NotFound};*out=i->second.size();return Status::Ok();
 }
 Status Read(std::string_view name,char* out,std::size_t cap,std::size_t* size) noexcept override{
  const auto i=data.find(std::string(name));if(i==data.end())return Status{StatusCode::NotFound};
  *size=i->second.size();if(*size>cap)return Status{StatusCode::CapacityExceeded};std::memcpy(out,i->second.data(),*size);return Status::Ok();
 }
 Status Write(std::string_view name,std::string_view bytes) noexcept override{
  if((failProgress&&name.starts_with("repentogon-achievement-trackers")) ||
     (failUnlock&&name.starts_with("repentogon-achievements-")))return Status{StatusCode::IoFailure};
  ++writes;data[std::string(name)]=bytes;return Status::Ok();
 }
 Status Remove(std::string_view) noexcept override{return Status{StatusCode::Unsupported};}
 Status Exists(const char*,bool*) noexcept override{return Status{StatusCode::Unsupported};}
};
struct Owner {
 Files files;AchievementState achievement;unsigned unlocks{};
 c::Port Port(){return {this,[](void* p,int,bool* out) noexcept {
  auto& o=*static_cast<Owner*>(p);return o.achievement.Unlocked(&o.files,"Counted","A",out);
 },[](void* p,int) noexcept {
  auto& o=*static_cast<Owner*>(p);bool changed{};
  const auto status=o.achievement.Unlock(&o.files,"Counted","A",&changed);
  if(changed)++o.unlocks;return status;
 }};}
 bool Unlocked(){bool value{};assert(achievement.Unlocked(&files,"Counted","A",&value).ok());return value;}
};
int main(){
 Owner o;c::Tracker tracker;std::vector<c::Node> nodes{{"stable-name-source",641,1,41,-1,{}}};
 assert(!tracker.Mark(&o.files,nodes,-1,41,o.Port()).ok());
 o.files.failProgress=true;assert(!tracker.Mark(&o.files,nodes,1,41,o.Port()).ok());
 assert(o.files.data.empty()&&!o.Unlocked());o.files.failProgress=false;
 assert(tracker.Mark(&o.files,nodes,1,41,o.Port()).ok()&&!o.Unlocked());
 const auto partial=o.files.data.at("repentogon-achievement-trackers-1.dat");
 tracker.Reset();o.files.failUnlock=true;
 assert(!tracker.Mark(&o.files,nodes,1,41,o.Port()).ok()&&!o.Unlocked());
 assert(o.files.data.at("repentogon-achievement-trackers-1.dat")==partial);
 o.files.failUnlock=false;tracker.Reset();
 assert(tracker.Mark(&o.files,nodes,1,41,o.Port()).ok()&&o.Unlocked()&&o.unlocks==1);
 assert(tracker.Mark(&o.files,nodes,1,41,o.Port()).ok()&&o.unlocks==1);
 o.files.slot=2;assert(!o.Unlocked());
 assert(tracker.Mark(&o.files,nodes,1,0,o.Port()).ok()&&!o.Unlocked());
 assert(tracker.Mark(&o.files,nodes,1,41,o.Port()).ok()&&!o.Unlocked());
 tracker.Reset();assert(tracker.Mark(&o.files,nodes,1,41,o.Port()).ok()&&o.Unlocked());
 o.files.slot=3;tracker.Reset();
 o.files.data["repentogon-achievement-trackers-3.dat"]="bad";
 assert(tracker.Mark(&o.files,nodes,1,41,o.Port()).code()==StatusCode::Corrupted&&!o.Unlocked());
 o.files.slot=4;assert(!tracker.Mark(&o.files,nodes,1,41,o.Port()).ok());
 Owner different;tracker.Reset();assert(tracker.Mark(&different.files,nodes,1,41,different.Port()).ok()&&!different.Unlocked());
 // No listener causes no file access or mutation, even with a bad provider.
 assert(tracker.Mark(nullptr,nodes,2,41,different.Port()).ok());
}
'''


class CompletionAchievementProgressTests(unittest.TestCase):
    def test_real_owner_progress_reload_isolation_and_write_failures(self):
        with tempfile.TemporaryDirectory(prefix='completion-progress-') as folder:
            d=Path(folder);(d/'test.cpp').write_text(DRIVER)
            command=['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(ROOT/'src'),
                     str(d/'test.cpp'),str(ROOT/'src/application/repentogon/achievement_state.cpp'),'-o',str(d/'test')]
            result=subprocess.run(command,capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            result=subprocess.run([str(d/'test')],capture_output=True,text=True)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
