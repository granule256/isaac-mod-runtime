"""Lua save snapshots preserve cycles, shared tables and non-string scalar keys."""
from pathlib import Path
import subprocess,tempfile,unittest
from . import test_repentogon_callbacks as fixture
from . import test_support
class SaveStateTableCodecTests(unittest.TestCase):
 def test_copy_json_roundtrip_and_corruption_rejection(self):
  source='#include "interfaces/lua/save_state_table_codec.hpp"\n'+fixture.RUNTIME_DRIVER
  source=source.replace('static void Extensions(lua_State* state) noexcept {','static void Extensions(lua_State* state) noexcept {\n PushSaveStateTableCodec(state);lua_setglobal(state,"_codec");',1)
  source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="table_codec"){
 script+=R"lua(
 local shared={value=17};local root={name='original',a=shared,b=shared}
 root.self=root;root[false]=shared;root[true]=false;root[1]='number';root['1']='string';root[2.5]='fraction'
 root.bad=function()end;root[{}]='unsupported';root.ud=Vector(1,2)
 local copied=_codec.copy(root)
 assert(copied~=root and copied.self==copied and copied.a==copied.b and copied[false]==copied.a)
 assert(copied.bad==nil and copied.ud==nil and copied[true]==false and copied[1]=='number' and copied['1']=='string')
 copied.a.value=99;assert(root.a.value==17)
 local encoded=_codec.serialize(root);assert(#encoded._data==2 and #encoded._links==2)
 local ok,decoded=_codec.deserialize(json.decode(json.encode(encoded)));assert(ok,tostring(decoded))
 assert(decoded.self==decoded and decoded.a==decoded.b and decoded[false]==decoded.a and decoded.a.value==17)
 assert(decoded[true]==false and decoded[2.5]=='fraction' and decoded[1]=='number' and decoded['1']=='string')
 local ok2,again=_codec.deserialize(encoded);assert(ok2 and again~=decoded and again.a~=decoded.a)
 local bad=_codec.serialize(root);bad._links[1].self=999;assert(_codec.deserialize(bad)==false)
 bad=_codec.serialize(root);bad._data[2]=nil;assert(_codec.deserialize(bad)==false)
 bad=_codec.serialize(root);bad._specialKeyData[1]={[2]={7,'lost'}};assert(_codec.deserialize(bad)==false)
 bad=_codec.serialize(root);bad._links.extra={};assert(_codec.deserialize(bad)==false)
 assert(not pcall(_codec.copy,42))
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
  with tempfile.TemporaryDirectory() as d:
   binary=test_support.build_lua_harness(source_root=fixture.SOURCE,workdir=Path(d),harness_source=source,extra_sources=(fixture.SOURCE.parent/'src/interfaces/lua/save_state_table_codec.cpp',))
   r=subprocess.run([str(binary),'table_codec'],capture_output=True,text=True);self.assertEqual(r.returncode,0,r.stdout+r.stderr)
