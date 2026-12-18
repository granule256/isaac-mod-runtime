"""Quad conversions use owned native Image references and preserve the pinned SDK tag."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from . import test_repentogon_callbacks as fixture
from . import test_support


class SourceQuadImageTests(unittest.TestCase):
    def test_image_lifetime_dimensions_conversion_and_repeated_calls(self):
        source='#include "interfaces/lua/repentogon_image_api.hpp"\n'+fixture.RUNTIME_DRIVER
        source=source.replace('static void Extensions(lua_State* state) noexcept {',r'''
static unsigned imageRefs{},imageReleases{},imageDimensions{};
static bool ImageReady()noexcept{return true;}
static bool ImageLoad(const char* path,RepentogonImageReference* out) {
 if(std::strcmp(path,"gfx/sample.png"))return false;
 ++imageRefs;*out={0x1234,0x5678,0,0};return true;
}
static bool ImageCreate(unsigned w,unsigned h,const char* key,RepentogonImageReference* out) {
 assert(w==64&&h==32&&std::strcmp(key,"owned.procedural")==0);
 ++imageRefs;*out={0x1234,0x5678,0,0};return true;
}
static bool ImageDimension(const RepentogonImageReference& ref,bool height,int* value)noexcept {
 assert(ref.pointer==0x1234&&ref.control==0x5678);++imageDimensions;*value=height?32:64;return true;
}
static void ImageRelease(RepentogonImageReference& ref)noexcept {
 assert(ref.pointer==0x1234&&ref.control==0x5678&&imageRefs);--imageRefs;++imageReleases;ref={};
}
static int ImageStats(lua_State* state){
 lua_pushinteger(state,imageRefs);lua_pushinteger(state,imageReleases);lua_pushinteger(state,imageDimensions);return 3;
}
static int ClearImageProvider(lua_State*){SetRepentogonImageNativePort(nullptr);return 0;}
static void Extensions(lua_State* state) noexcept {
 const RepentogonImageNativePort imagePort{ImageReady,ImageLoad,ImageDimension,ImageRelease,ImageCreate};
 SetRepentogonImageNativePort(&imagePort);
 lua_pushcfunction(state,ImageStats);lua_setglobal(state,"_imageStats");
 lua_pushcfunction(state,ClearImageProvider);lua_setglobal(state,"_clearImageProvider");''',1)
        source=source.replace('if(mode=="off"||mode=="none"){\n        script+=',r'''if(mode=="source_quad_image"){
 script+=R"lua(
 local image=Renderer.LoadImage('gfx/sample.png')
 assert(type(image)=='userdata' and getmetatable(image).__type=='Image')
 assert(image:GetWidth()==64 and image:GetHeight()==32)
 local q=SourceQuad.NewFromBounds(Vector(.25,.5),Vector(.5,1),true)
 q:ConvertToPixelSpace(image)
 assert(q:GetTopLeft().X==16 and q:GetTopLeft().Y==16 and q:GetBottomRight().X==32)
 assert(q:IsUVSpace())
 q:ConvertToPixelSpace(image)
 assert(q:GetTopLeft().X==1024 and q:GetTopLeft().Y==512)
 local _,_,before=_imageStats()
 q:ConvertToUVSpace(image)
 local _,_,after=_imageStats()
 assert(before==after and q:GetTopLeft().X==1024)
 local p=SourceQuad.NewFromBounds(Vector(16,16),Vector(32,32),false)
 p:ConvertToUVSpace(image)
 assert(not p:IsUVSpace() and p:GetTopLeft().X==.25 and p:GetTopLeft().Y==.5)
 p:ConvertToUVSpace(image)
 assert(p:GetTopLeft().X==.00390625 and p:GetTopLeft().Y==.015625)
 assert(not pcall(p.ConvertToPixelSpace,p,Vector(1,1)))
 assert(not pcall(Renderer.LoadImage,'/absolute.png'))
 assert(not pcall(Renderer.LoadImage,'gfx/missing.png'))
 local meta=getmetatable(image)
 meta.__gc(image);meta.__gc(image)
 assert(not pcall(image.GetWidth,image))
 local refs,releases=_imageStats();assert(refs==0 and releases==1)
 local created=Renderer.CreateImage(64,32,"owned")
 assert(created:GetWidth()==64 and created:GetHeight()==32)
 meta.__gc(created);meta.__gc(created)
 assert(not pcall(Renderer.CreateImage,-1,32,"invalid"))
 assert(not pcall(Renderer.CreateImage,4096,4096,"too large"))
 local retained=Renderer.LoadImage('gfx/sample.png')
 _clearImageProvider()
 assert(retained:GetWidth()==64)
 getmetatable(retained).__gc(retained)
 refs,releases=_imageStats();assert(refs==0 and releases==3)
 assert(not pcall(Renderer.LoadImage,'gfx/sample.png'))
 )lua";
 }else if(mode=="off"||mode=="none"){
        script+=''',1)
        source=source.replace('if(mode=="catalog"){\n            assert(',r'''if(mode=="source_quad_image"){
 assert(imageRefs==0&&imageReleases==3);
 }else if(mode=="catalog"){
            assert(''',1)
        with tempfile.TemporaryDirectory() as folder:
            binary=test_support.build_lua_harness(source_root=fixture.SOURCE,
                workdir=Path(folder),harness_source=source)
            r=subprocess.run([str(binary),'source_quad_image'],capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
