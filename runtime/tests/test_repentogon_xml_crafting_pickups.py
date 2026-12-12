"""Bag ingredient metadata follows the pinned parser's stop and truncation rules."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_xml_data as fixture


class XmlCraftingPickupsTests(unittest.TestCase):
    def test_names_none_invalid_spacing_and_eight_item_limit(self):
        driver=r'''
#include "program/xml_data_store.hpp"
#include <cassert>
#include <cstring>
using namespace isaac::runtime::xml_data;
int main(){
 const char* text="<entities>"
 "<entity id='5' variant='100' bagofcrafting='redheart SoulHeart bomb rune'/>"
 "<entity id='5' variant='101' bagofcrafting='none key'/>"
 "<entity id='5' variant='102' bagofcrafting='heart  key'/>"
 "<entity id='5' variant='103' bagofcrafting=' heart'/>"
 "<entity id='5' variant='104' bagofcrafting='key unknown bomb'/>"
 "<entity id='5' variant='105' bagofcrafting='penny key bomb pill card rune battery poop goldkey'/>"
 "<entity id='5' variant='106' bagofcrafting='heart false key'/>"
 "</entities>";
 assert(IngestXmlDataFile(XmlDataFileKind::Entities,"BaseGame",false,text,std::strlen(text)));
 auto row=[](int variant){return FindEntityByTypeVarSub(5,variant,0,true);};
 assert(row(100)->bagOfCraftingCount==4);
 const auto& values=row(100)->bagOfCraftingPickups;
 assert(values[0]==1&&values[1]==2&&values[2]==15&&values[3]==23);
 assert(row(101)->bagOfCraftingCount==1&&row(101)->bagOfCraftingPickups[0]==0);
 assert(row(102)->bagOfCraftingCount==1&&row(102)->bagOfCraftingPickups[0]==1);
 assert(row(103)->bagOfCraftingCount==0);
 assert(row(104)->bagOfCraftingCount==1&&row(104)->bagOfCraftingPickups[0]==12);
 assert(row(105)->bagOfCraftingCount==8&&row(105)->bagOfCraftingPickups[7]==29);
 assert(row(106)->bagOfCraftingCount==1&&row(106)->bagOfCraftingPickups[0]==1);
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
