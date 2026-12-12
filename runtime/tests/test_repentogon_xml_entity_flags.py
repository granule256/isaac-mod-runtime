"""Native familiar tag policy is compiled when XML records are ingested."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_xml_data as fixture


class XmlEntityFlagTests(unittest.TestCase):
    def test_tag_case_legacy_attribute_and_record_replacement(self):
        driver=r'''
#include "program/xml_data_store.hpp"
#include <cassert>
#include <cstring>
using namespace isaac::runtime::xml_data;
int main(){
 const char* xml="<entities>"
 "<entity id='3' variant='100' customtags=' other  FAMILIARIGNOREBFFS '/>"
 "<entity id='3' variant='101' familiarignorebffs='true'/>"
 "<entity id='3' variant='102' familiarignorebffs='false'/>"
 "<entity id='3' variant='103' customtags='xfamiliarignorebffs familiarignorebffsx'/>"
 "</entities>";
 assert(IngestXmlDataFile(XmlDataFileKind::Entities,"BaseGame",false,xml,std::strlen(xml)));
 assert(FindEntityByTypeVarSub(3,100,0,true)->familiarIgnoreBffs);
 assert(FindEntityByTypeVarSub(3,101,0,true)->familiarIgnoreBffs);
 assert(!FindEntityByTypeVarSub(3,102,0,true)->familiarIgnoreBffs);
 assert(!FindEntityByTypeVarSub(3,103,0,true)->familiarIgnoreBffs);
 const char* replacement="<entities><entity id='3' variant='100'/></entities>";
 assert(IngestXmlDataFile(XmlDataFileKind::Entities,"BaseGame",false,replacement,std::strlen(replacement)));
 assert(!FindEntityByTypeVarSub(3,100,0,true)->familiarIgnoreBffs);
 ResetXmlDataStore();
}
'''
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder);(p/'test.cpp').write_text(driver)
            r=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror',
                '-I',str(fixture.SOURCE),'-I',str(fixture.ROOT/'src'),str(p/'test.cpp'),
                str(fixture.SOURCE/'program/xml_data_store.cpp'),'-o',str(p/'test')],
                capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
            r=subprocess.run([str(p/'test')],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
