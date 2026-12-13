from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class TouchMouseTest(unittest.TestCase):
    def test_gestures(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'gestures'
            subprocess.run(['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'src'), '-x', 'c++', '-', '-o', str(exe)],
                           input=CASES, text=True, check=True)
            subprocess.run([str(exe)], check=True)


CASES = r"""
#include "interfaces/lua/touch_mouse.hpp"
#include <cassert>
using namespace isaac::runtime;
int main() {
    TouchMouse m;
    unsigned t=10;
    auto read=[&](int n,int x=100,int y=200,bool capture=false) {
        m.Step({n,x,y,1},t++,capture);
        return m.state;
    };
    assert(!read(1).buttons);
    auto a=read(0);
    assert(a.x==100 && a.y==200 && a.down(0) && !a.down(1) && !a.down(2));
    assert(!a.down(7) && !a.down(-1) && !a.down(99));
    read(0);assert(!read(0).buttons);
    read(1);read(2);read(1);assert(read(0).buttons==2);
    read(0);read(0);read(3);assert(read(0).buttons==4);
    read(0);read(0);read(1);read(2);
    a=read(2,100,140);assert(a.wheelY==2 && !a.buttons);
    assert(!read(2,100,140).wheelY);
    assert(!read(1).buttons && !read(0).buttons);
    for(int i=0;i<6;++i)read(1);
    assert(read(1,300).down(0));
    assert(!read(1,300,200,true).buttons);
    assert(!read(1,300).buttons);read(0);
    read(1);read(1);read(1);assert(read(1).down(0));
    assert(!read(0).buttons);
    m.SetPad(true);read(0);
    auto start=read(1);a=read(1,135);assert(a.x==start.x+35&&!a.buttons);
    assert(!read(0).buttons);
    read(1);assert(read(0).down(0));read(0);read(0);
    read(1);assert(read(1,150).down(0));read(0);
    for(int i=0;i<50;++i)read(4);
    assert(!m.pad);read(0);
    read(1);m.Step({1,450,511,2},t++,false);assert(!m.state.buttons);
    assert(!read(0).buttons);
    read(1);read(-1);assert(!read(0).buttons);
    m={};assert(!m.pad&&!m.state.x&&!m.state.buttons);
    // Switching owners mid-gesture must never click the newly exposed game.
    auto poll=[&](int n,int y,bool overlay) {
        PollTouchMouse({n,210,y,1},t++,overlay);
    };
    poll(0,100,false);
    poll(2,100,true);poll(2,160,true);
    assert(g_OverlayMouse.state.wheelY==-2&&!g_OverlayMouse.state.buttons);
    assert(!g_TouchMouse.state.wheelY&&!g_TouchMouse.state.buttons);
    poll(0,160,true);poll(1,100,true);poll(0,100,true);
    assert(g_OverlayMouse.state.down(0));
    poll(1,100,true);poll(1,100,false);poll(1,200,false);poll(0,200,false);
    assert(!g_TouchMouse.state.buttons&&!g_OverlayMouse.state.buttons);
    poll(1,100,false);poll(0,100,false);
    assert(g_TouchMouse.state.down(0));
    g_TouchMouseOnline=true;poll(1,100,false);poll(1,220,false);
    assert(!g_TouchMouse.state.buttons);
    g_TouchMouseOnline=false;poll(0,220,false);
    assert(!g_TouchMouse.state.buttons);
    for(int i=0;i<70;++i)poll(5,220,false);
    assert(g_TouchMouse.aim && !g_TouchMouse.state.buttons);
    poll(0,220,false);assert(!g_TouchMouse.state.buttons);
}
"""
