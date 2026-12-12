"""Familiar caches invalidate by owner without scanning live entities."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
DRIVER=r'''
#include "application/player/familiar_multiplier_cache.hpp"
#include <cassert>
using namespace isaac::runtime::familiar_multipliers;
int main() {
 Cache cache;assert(!cache.Find(10,100));
 auto ticket=cache.Begin(10,100);assert(cache.Publish(10,ticket,100,2));
 assert(cache.Find(10,100)==2&&!cache.Find(10,200));
 auto b=cache.Begin(20,100);assert(cache.Publish(20,b,100,3));
 auto c=cache.Begin(30,200);assert(cache.Publish(30,c,200,4));
 cache.InvalidateOwner(100);
 assert(!cache.Find(10,100)&&!cache.Find(20,100)&&cache.Find(30,200)==4);
 ticket=cache.Begin(10,100);
 // A nested evaluation and invalidation still allow the outer value to commit.
 auto nested=cache.Begin(10,100);assert(cache.Publish(10,nested,100,5));
 cache.InvalidateOwner(100);assert(cache.Publish(10,ticket,100,6)&&cache.Find(10,100)==6);
 cache.Forget(10);assert(!cache.Find(10,100));
 auto reused=cache.Begin(10,100);
 assert(reused!=ticket&&!cache.Publish(10,ticket,100,99));
 assert(cache.Publish(10,reused,100,7)&&cache.Find(10,100)==7);
 cache.Forget(100);assert(!cache.Find(10,100));
 reused=cache.Begin(10,100);assert(cache.Publish(10,reused,100,8));
 assert(cache.Find(10,100)==8&&cache.Find(30,200)==4);
 cache.Reset();auto fresh=cache.Begin(10,100);
 assert(fresh!=reused&&!cache.Publish(10,reused,100,99));
 assert(cache.Publish(10,fresh,200,9)&&cache.Find(10,200)==9);
}
'''


class FamiliarMultiplierCacheTests(unittest.TestCase):
    def test_owner_epoch_nested_evaluation_and_address_reuse(self):
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder);(p/'test.cpp').write_text(DRIVER)
            r=subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror',
                '-I',str(ROOT/'runtime/src'),str(p/'test.cpp'),'-o',str(p/'test')],
                capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
            r=subprocess.run([str(p/'test')],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
