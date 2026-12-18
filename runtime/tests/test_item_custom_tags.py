"""Custom tags bind to actual accepted items and retain PC tokenization rules."""
from pathlib import Path
import subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[2]
DRIVER=r'''
#include "program/item_custom_tags.hpp"
#include <cassert>
#include <cstring>
using namespace isaac::runtime;using namespace item_custom_tags;
template<class T>void Put(unsigned char* p,unsigned off,T value){std::memcpy(p+off,&value,sizeof(value));}
int main(){
 alignas(16) unsigned char item[0x100]{},nullItem[0x100]{},other[0x100]{},config[0x60]{},node[0x50]{},attr[0x38]{};
 const auto ptr=[](void* p){return engine_memory::AddressOf(p);};
 Put(item,0,1);Put(item,4,1);Put(nullItem,0,0);Put(nullItem,4,1);
 std::uintptr_t items[]={0,ptr(item)},nulls[]={0,ptr(nullItem)};
 Put(config,0,ptr(items));Put(config,8,ptr(items+2));Put(config,0x30,ptr(nulls));Put(config,0x38,ptr(nulls+2));
 constexpr char xml[]="<items><passive id='1' customtags='Beta alpha BETA tab&#9;tag'/><null id='1' customtags='Revive revive_effect A'/><passive id='999' customtags='wrong'/></items>";
 assert(IngestBase(ptr(config),xml,sizeof(xml)-1)&&Ready());
 const auto* tags=Find(ptr(item));assert(tags&&tags->size()==3&&(*tags)[0]=="alpha"&&(*tags)[1]=="beta"&&(*tags)[2]=="tab\ttag");
 tags=Find(ptr(nullItem));assert(tags&&tags->size()==2&&(*tags)[0]=="a"&&(*tags)[1]=="revive_effect");
 Put(other,0,1);Put(other,4,1);assert(!Find(ptr(other)));
 Put(other,4,910);Put(other,0xf0,std::uintptr_t{0x5678});
 assert(Set(ptr(other),"revive chancerevive")&&g_Store->chanceRevives.size()==1);
 assert(ChangeTag(ptr(other),"hiddenrevive",true)&&g_Store->chanceRevives.empty());
 assert(ChangeTag(ptr(other),"hiddenrevive",true)&&Find(ptr(other))->size()==3);
 assert(ChangeTag(ptr(other),"hiddenrevive",false)&&g_Store->chanceRevives.size()==1);
 assert(ChangeTag(ptr(other),"Mixed Case",true)&&Find(ptr(other))->front()=="Mixed Case");
 assert(Set(ptr(other),"revive chancerevive hiddenrevive")&&g_Store->chanceRevives.empty());
 assert(Set(ptr(other),"reviveeffect chancerevive")&&g_Store->chanceRevives.begin()->second);
 assert(Set(ptr(other),"")&&g_Store->chanceRevives.empty());
 const char name[]="customtags",value[]="Actual FinalID";Put(node,0x40,ptr(attr));Put(attr,0,ptr(const_cast<char*>(name)));Put(attr,8,ptr(const_cast<char*>(value)));Put(attr,0x10,std::size_t{10});
 assert(CaptureNode(ptr(other),ptr(node)));tags=Find(ptr(other));assert(tags&&tags->size()==2&&(*tags)[0]=="actual"&&(*tags)[1]=="finalid");
 Put(other,0xf0,std::uintptr_t{0x9999});assert(!Find(ptr(other)));Put(other,0xf0,std::uintptr_t{0x5678});
 Put(node,0x40,std::uintptr_t{});assert(CaptureNode(ptr(other),ptr(node))&&!Find(ptr(other)));
 Reset();assert(!Ready());
 constexpr char malformed[]="<items><passive id='1' customtags='bad'>";assert(!IngestBase(ptr(config),malformed,sizeof(malformed)-1)&&!Ready()&&!Find(ptr(item)));
}
'''
class ItemCustomTagTests(unittest.TestCase):
 def test_actual_identity_base_xml_native_metadata_and_reload(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'test.cpp').write_text(DRIVER)
   args=['c++','-std=c++20','-Wall','-Wextra','-Werror','-I',str(ROOT/'runtime/source'),'-I',str(ROOT/'runtime/src'),str(p/'test.cpp'),str(ROOT/'runtime/source/program/xml_data_store.cpp'),'-o',str(p/'test')]
   r=subprocess.run(args,capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
   r=subprocess.run([str(p/'test')],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
