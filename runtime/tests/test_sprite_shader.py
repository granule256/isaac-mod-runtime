import subprocess
import tempfile
import unittest
from pathlib import Path


class SpriteShaderTest(unittest.TestCase):
    def test_bindings_and_path_identity(self):
        src = Path(__file__).resolve().parents[1] / "src"
        harness = r'''
#include "application/shader/sprite_shader.hpp"
#include <cassert>
using namespace isaac::runtime::sprite_shader;
int main() {
    char path[32];
    assert(Normalize("Shaders\\foo//TEST",path,sizeof(path)));
    assert(!std::strcmp(path,"shaders/foo/test"));
    for (auto input:{"", "/absolute", "../escape", "a/../b", "a:/b", "a/."})
        assert(!Normalize(input,path,sizeof(path)));
    assert(!Normalize("shaders/test",path,4));
    Registry r{};
    Program a{},b{};
    int x=0,y=1;
    assert(r.Set(&x,-1,&a) && r.Set(&y,0,&b));
    assert(!r.Find(&x,0) && r.Find(&x,0,true)==&a);
    assert(r.Set(&x,0,&b) && r.Find(&x,0,true)==&b);
    assert(r.Find(&x,1,true)==&a && !r.Find(&y,1,true));
    assert(r.Set(&x,0,&a) && r.count==3);
    r.Clear(&x,0);
    assert(!r.Find(&x,0) && r.Find(&x,0,true)==&a);
    r.Clear(&x,-1,true);
    assert(!r.Find(&x,0,true) && r.Find(&y,0)==&b);
    r.Reset();
    assert(!r.count && !r.Find(&y,0));
}
'''
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "test"
            subprocess.run(["c++", "-std=c++17", "-I", str(src),
                            str(src / "application/shader/sprite_shader.cpp"),
                            "-x", "c++", "-", "-o", str(exe)],
                           text=True, input=harness, check=True)
            subprocess.run([exe], check=True)
