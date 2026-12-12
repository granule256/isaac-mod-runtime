"""Custom tag Lua getters return independent ordered tables and case-sensitive membership."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class ItemCustomTagApiTests(unittest.TestCase):
 def test_production_getters_with_real_item_handles(self):
  source='#include "program/item_custom_tags.hpp"\n'+fixture.RUNTIME_DRIVER
  source=source.replace('if (mode == "item_filter") {','if (mode == "item_filter" || mode=="item_tags") {',1)
  source=source.replace('        script += R"lua(\nlocal config=Isaac.GetItemConfig()',r'''        if(mode=="item_tags"){
 const char* xml="<items><passive id='1' customtags='Zulu alpha Zulu tab&#9;tag'/></items>";
 assert(item_custom_tags::IngestBase(Address(config),xml,std::strlen(xml)));
 script+=R"lua(
 local cfg=Isaac.GetItemConfig();local item=cfg:GetCollectible(1);local tags=item:GetCustomTags()
 assert(#tags==3 and tags[1]=='alpha' and tags[2]=='tab\ttag' and tags[3]=='zulu')
 assert(item:HasCustomTag('alpha') and not item:HasCustomTag('Alpha'))
 assert(item:HasCustomTag('alpha\0ignored'))
 tags[1]='mutated';assert(item:GetCustomTags()[1]=='alpha')
 assert(#cfg:GetCollectible(2):GetCustomTags()==0 and not cfg:GetCollectible(2):HasCustomTag('alpha'))
 )lua";
 }else script += R"lua(
local config=Isaac.GetItemConfig()''',1)
  source=source.replace('        if(mode=="item_filter") {','        if(mode=="item_tags"){assert(Number("calls")==0);}else if(mode=="item_filter") {',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source)
   r=subprocess.run([str(binary),'item_tags'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
