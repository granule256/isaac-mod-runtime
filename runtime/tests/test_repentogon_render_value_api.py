"""REPENTOGON Point and DestinationQuad are complete Lua-owned values."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
API_SOURCE = (
    ROOT
    / "runtime"
    / "src"
    / "interfaces"
    / "lua"
    / "repentogon_render_value_api.cpp"
)


HARNESS = r'''
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/repentogon_render_value_api.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"

extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}

#include <array>
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstring>

using namespace isaac::runtime;

using Vec = LuaRuntime::VectorHandle;
namespace LuaRuntime {
bool IsOnGameThread() noexcept {return true;}
int ReportAndRecordLuaError(lua_State* state,const char* format,...) {
    va_list args;va_start(args,format);lua_pushvfstring(state,format,args);va_end(args);
    return lua_error(state);
}
}

namespace isaac::runtime {

Vec* TryVectorArgument(lua_State* state, int index) {
    void* value = luaL_testudata(state, index, LuaRuntime::kVectorMetatable);
    if (value == nullptr || lua_rawlen(state, index) != sizeof(Vec)) return nullptr;
    return static_cast<Vec*>(value);
}

Vec* RequireVectorArgument(lua_State* state, int index) {
    auto* value = TryVectorArgument(state, index);
    if (value == nullptr) luaL_argerror(state, index, "Vector expected");
    return value;
}

void PushLuaVector(lua_State* state, float x, float y) {
    auto* value = static_cast<Vec*>(lua_newuserdata(state, sizeof(Vec)));
    *value = {x, y};
    luaL_getmetatable(state, LuaRuntime::kVectorMetatable);
    lua_setmetatable(state, -2);
}

std::size_t AttachRepentogonOwnerMethods(lua_State*, const char*) {
    return 0;
}

} // namespace isaac::runtime

static int TestVectorIndex(lua_State* state) {
    auto* value = RequireVectorArgument(state, 1);
    const char* key = lua_tostring(state, 2);
    if (key != nullptr && std::strcmp(key, "X") == 0) {
        lua_pushnumber(state, value->x);
    } else if (key != nullptr && std::strcmp(key, "Y") == 0) {
        lua_pushnumber(state, value->y);
    } else {
        lua_pushnil(state);
    }
    return 1;
}

static int TestVectorNewIndex(lua_State* state) {
    auto* value = RequireVectorArgument(state, 1);
    const char* key = lua_tostring(state, 2);
    if (key != nullptr && std::strcmp(key, "X") == 0) {
        value->x = static_cast<float>(luaL_checknumber(state, 3));
    } else if (key != nullptr && std::strcmp(key, "Y") == 0) {
        value->y = static_cast<float>(luaL_checknumber(state, 3));
    } else {
        return luaL_error(state, "unknown Vector field");
    }
    return 0;
}

static int CreateVector(lua_State* state) {
    PushLuaVector(state, static_cast<float>(luaL_optnumber(state, 1, 0.0)),
                  static_cast<float>(luaL_optnumber(state, 2, 0.0)));
    return 1;
}

struct ExpectedApi {
    std::uint32_t id;
    const char* owner;
    const char* name;
};

static constexpr std::array<ExpectedApi, 44> kExpectedApis{{
    {0x0E031000, "Point", "Point"},
    {0x0E031001, "Point", "GetColor"},
    {0x0E031002, "Point", "GetIsWorldSpace"},
    {0x0E031003, "Point", "GetPosition"},
    {0x0E031004, "Point", "GetSpritesheetCoordinate"},
    {0x0E031005, "Point", "GetWidth"},
    {0x0E031006, "Point", "SetColor"},
    {0x0E031007, "Point", "SetIsWorldSpace"},
    {0x0E031008, "Point", "SetPosition"},
    {0x0E031009, "Point", "SetSpritesheetCoordinate"},
    {0x0E03100A, "Point", "SetWidth"},
    {0x0E031010, "DestinationQuad", "__tostring"},
    {0x0E031011, "DestinationQuad", "ApplyMatrix"},
    {0x0E031012, "DestinationQuad", "Copy"},
    {0x0E031013, "DestinationQuad", "DestinationQuad"},
    {0x0E031014, "DestinationQuad", "Flip"},
    {0x0E031015, "DestinationQuad", "GetBottomLeft"},
    {0x0E031016, "DestinationQuad", "GetBottomRight"},
    {0x0E031017, "DestinationQuad", "GetTopLeft"},
    {0x0E031018, "DestinationQuad", "GetTopRight"},
    {0x0E031019, "DestinationQuad", "NewFromBounds"},
    {0x0E03101A, "DestinationQuad", "NewFromRectangle"},
    {0x0E03101B, "DestinationQuad", "Rotate"},
    {0x0E03101C, "DestinationQuad", "Scale"},
    {0x0E03101D, "DestinationQuad", "SetBottomLeft"},
    {0x0E03101E, "DestinationQuad", "SetBottomRight"},
    {0x0E03101F, "DestinationQuad", "SetTopLeft"},
    {0x0E031020, "DestinationQuad", "SetTopRight"},
    {0x0E031021, "DestinationQuad", "Shear"},
    {0x0E031022, "DestinationQuad", "Translate"},
    {0x0E031030, "SourceQuad", "SourceQuad"},
    {0x0E031031, "SourceQuad", "NewFromBounds"},
    {0x0E031032, "SourceQuad", "NewFromRectangle"},
    {0x0E031033, "SourceQuad", "Copy"},
    {0x0E031034, "SourceQuad", "IsUVSpace"},
    {0x0E031035, "SourceQuad", "__tostring"},
    {0x0E031036, "SourceQuad", "ConvertToPixelSpace"},
    {0x0E031037, "SourceQuad", "ConvertToUVSpace"},
    {0x0E031040, "Renderer", "LoadImage"},
    {0x0E031043, "Renderer", "CreateImage"},
    {0x0E031044, "Renderer", "RenderToImage"},
    {0x0E031045, "Image", "Render"},
    {0x0E031041, "Image", "GetWidth"},
    {0x0E031042, "Image", "GetHeight"},
}};

static void OpenVector(lua_State* state) {
    luaL_newmetatable(state, LuaRuntime::kVectorMetatable);
    lua_pushcfunction(state, TestVectorIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, TestVectorNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pop(state, 1);
    lua_pushcfunction(state, CreateVector);
    lua_setglobal(state, "Vector");
}

static int TestColorGetColorize(lua_State* state) {
    auto* color = static_cast<LuaRuntime::ColorHandle*>(
        luaL_checkudata(state, 1, LuaRuntime::kColorMetatable));
    lua_newtable(state);
    lua_pushnumber(state, color->colorizeRed);
    lua_setfield(state, -2, "R");
    lua_pushnumber(state, color->colorizeGreen);
    lua_setfield(state, -2, "G");
    lua_pushnumber(state, color->colorizeBlue);
    lua_setfield(state, -2, "B");
    lua_pushnumber(state, color->colorizeAmount);
    lua_setfield(state, -2, "A");
    return 1;
}

static int TestColorIndex(lua_State* state) {
    auto* color = static_cast<LuaRuntime::ColorHandle*>(
        luaL_checkudata(state, 1, LuaRuntime::kColorMetatable));
    const char* key = lua_tostring(state, 2);
    if (key == nullptr) {
        lua_pushnil(state);
    } else if (std::strcmp(key, "R") == 0) {
        lua_pushnumber(state, color->red);
    } else if (std::strcmp(key, "G") == 0) {
        lua_pushnumber(state, color->green);
    } else if (std::strcmp(key, "B") == 0) {
        lua_pushnumber(state, color->blue);
    } else if (std::strcmp(key, "A") == 0) {
        lua_pushnumber(state, color->alpha);
    } else if (std::strcmp(key, "RO") == 0) {
        lua_pushnumber(state, color->offsetRed);
    } else if (std::strcmp(key, "GO") == 0) {
        lua_pushnumber(state, color->offsetGreen);
    } else if (std::strcmp(key, "BO") == 0) {
        lua_pushnumber(state, color->offsetBlue);
    } else if (std::strcmp(key, "GetColorize") == 0) {
        lua_pushcfunction(state, TestColorGetColorize);
    } else {
        lua_pushnil(state);
    }
    return 1;
}

static int TestColorNewIndex(lua_State* state) {
    auto* color = static_cast<LuaRuntime::ColorHandle*>(
        luaL_checkudata(state, 1, LuaRuntime::kColorMetatable));
    const char* key = lua_tostring(state, 2);
    const auto value = static_cast<float>(luaL_checknumber(state, 3));
    if (key != nullptr && std::strcmp(key, "R") == 0) color->red = value;
    else if (key != nullptr && std::strcmp(key, "G") == 0) color->green = value;
    else if (key != nullptr && std::strcmp(key, "B") == 0) color->blue = value;
    else if (key != nullptr && std::strcmp(key, "A") == 0) color->alpha = value;
    else return luaL_error(state, "unknown Color field");
    return 0;
}

static int CreateColor(lua_State* state) {
    auto* color = static_cast<LuaRuntime::ColorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::ColorHandle)));
    const int first = lua_istable(state, 1) ? 2 : 1;
    *color = {
        static_cast<float>(luaL_optnumber(state, first, 1.0)),
        static_cast<float>(luaL_optnumber(state, first + 1, 1.0)),
        static_cast<float>(luaL_optnumber(state, first + 2, 1.0)),
        static_cast<float>(luaL_optnumber(state, first + 3, 1.0)),
        static_cast<float>(luaL_optnumber(state, first + 4, 0.0)),
        static_cast<float>(luaL_optnumber(state, first + 5, 0.0)),
        static_cast<float>(luaL_optnumber(state, first + 6, 0.0)),
        static_cast<float>(luaL_optnumber(state, first + 7, 0.0)),
        static_cast<float>(luaL_optnumber(state, first + 8, 0.0)),
        static_cast<float>(luaL_optnumber(state, first + 9, 0.0)),
        static_cast<float>(luaL_optnumber(state, first + 10, 0.0)),
    };
    luaL_getmetatable(state, LuaRuntime::kColorMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

static void OpenColor(lua_State* state) {
    luaL_newmetatable(state, LuaRuntime::kColorMetatable);
    lua_pushcfunction(state, TestColorIndex);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, TestColorNewIndex);
    lua_setfield(state, -2, "__newindex");
    lua_pop(state, 1);

    lua_newtable(state);
    lua_newtable(state);
    lua_pushcfunction(state, CreateColor);
    lua_setfield(state, -2, "__call");
    lua_setmetatable(state, -2);
    lua_pushvalue(state, -1);
    lua_setglobal(state, "KColor");
    lua_setglobal(state, "Color");
}

int main() {
    auto* state = luaL_newstate();
    if (state == nullptr) return 90;
    luaL_requiref(state, "_G", luaopen_base, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(state, 1);
    luaL_requiref(state, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(state, 1);
    OpenVector(state);
    OpenColor(state);

    if (kRepentogonRenderValueBatch.apiCount != kExpectedApis.size() ||
        kRepentogonRenderValueBatch.apis == nullptr ||
        kRepentogonRenderValueBatch.initialize ==
            nullptr ||
        std::strcmp(kRepentogonRenderValueBatch.name, "renderer-values") != 0) {
        return 91;
    }
    for (std::size_t index = 0; index < kExpectedApis.size(); ++index) {
        const auto& descriptor = kRepentogonRenderValueBatch.apis[index].descriptor;
        const auto& expected = kExpectedApis[index];
        if (descriptor.id != expected.id ||
            std::strcmp(descriptor.owner, expected.owner) != 0 ||
            std::strcmp(descriptor.name, expected.name) != 0 ||
            kRepentogonRenderValueBatch.apis[index].handler == nullptr) {
            return 92;
        }
    }

    if (kRepentogonRenderValueBatch.initialize(state) != 0 ||
        RegisterRepentogonRenderValueApi(state) != 0) {
        return 93;
    }

    const char* script = R"lua(
local function near(actual, expected, label)
  if math.abs(actual - expected) > 0.0001 then
    error(label .. ': expected ' .. expected .. ', got ' .. actual)
  end
end

assert(type(Point) == 'function')
local point = Point(Vector(10, 20), 32)
assert(type(point) == 'userdata')
assert(getmetatable(point).__type == 'Point')
assert(getmetatable(point).__class == 'Point')
local p = point:GetPosition()
near(p.X, 10, 'Point default X')
near(p.Y, 20, 'Point default Y')
near(point:GetSpritesheetCoordinate(), 32, 'Point coordinate')
assert(point:GetHeight() == 32)
near(point:GetWidth(), 1, 'Point default width')
assert(point:GetIsWorldSpace() == false)
local defaultColor = point:GetColor()
assert(defaultColor.R == 1 and defaultColor.G == 1 and defaultColor.B == 1 and defaultColor.A == 1)
assert(defaultColor.RO == 0 and defaultColor.GO == 0 and defaultColor.BO == 0)

point:SetPosition(Vector(-3, 7))
point:SetSpritesheetCoordinate(48)
point:SetHeight(64)
point:SetWidth(2.5)
point:SetIsWorldSpace(true)
point:SetColor(Color(.1,.2,.3,.4,.5,.6,.7,.8,.9,1,1.1))
p = point:GetPosition()
near(p.X, -3, 'Point set X')
near(p.Y, 7, 'Point set Y')
near(point:GetSpritesheetCoordinate(), 64, 'Point set coordinate')
near(point:GetWidth(), 2.5, 'Point set width')
assert(point:GetIsWorldSpace())
local color = point:GetColor()
near(color.R, .1, 'Point color R')
near(color.BO, .7, 'Point color BO')
near(color:GetColorize().A, 1.1, 'Point colorize A')
p = point:GetPosition(); p.X = 999
near(point:GetPosition().X, -3, 'Point vector is a copy')

local nonColor = Point(Vector(1,2), 3, 4, {}, true)
assert(nonColor:GetIsWorldSpace())
assert(type(nonColor:GetColor()) == 'userdata')
assert(not pcall(function() Point() end))
assert(not pcall(function() Point({}, 1) end))
assert(not pcall(function() Point(Vector(0,0)) end))
assert(not pcall(function() Point(Vector(0,0), 1, 1, point) end))
assert(not pcall(function() point:SetPosition({}) end))
assert(not pcall(function() point:SetColor({}) end))
assert(not pcall(function() point:SetIsWorldSpace(1) end))

assert(type(DestinationQuad) == 'table')
local quad = DestinationQuad(Vector(0,0), Vector(10,0), Vector(0,10), Vector(10,10))
assert(getmetatable(quad).__type == 'DestinationQuad')
assert(getmetatable(quad).__class == 'DestinationQuad')
local copy = quad:Copy()
assert(copy ~= quad)
assert(tostring(quad) == '[DestQuad: TopLeft 0.000000 0.000000 | TopRight 10.000000 0.000000 | BottomLeft 0.000000 10.000000 | BottomRight 10.000000 10.000000]')

local bounds = DestinationQuad.NewFromBounds(Vector(1,2), Vector(8,9))
local rect = DestinationQuad.NewFromRectangle(Vector(3,4), 5, 6)
assert(bounds:GetTopRight().X == 8 and bounds:GetTopRight().Y == 2)
assert(bounds:GetBottomLeft().X == 1 and bounds:GetBottomLeft().Y == 9)
assert(rect:GetTopRight().X == 8 and rect:GetTopRight().Y == 4)
assert(rect:GetBottomLeft().X == 3 and rect:GetBottomLeft().Y == 10)

quad = DestinationQuad.NewFromRectangle(Vector(0,0), 10, 10)
quad:Translate(Vector(3,-2))
assert(quad:GetTopLeft().X == 3 and quad:GetTopLeft().Y == -2)
assert(quad:GetBottomRight().X == 13 and quad:GetBottomRight().Y == 8)

quad = DestinationQuad.NewFromRectangle(Vector(10,10), 10, 10)
quad:Scale(Vector(2,3), Vector(10,10))
assert(quad:GetTopLeft().X == 10 and quad:GetTopLeft().Y == 10)
assert(quad:GetBottomRight().X == 30 and quad:GetBottomRight().Y == 40)

quad = DestinationQuad.NewFromRectangle(Vector(1,0), 10, 10)
quad:Rotate(90, Vector(0,0))
near(quad:GetTopLeft().X, 0, 'rotate TL X')
near(quad:GetTopLeft().Y, 1, 'rotate TL Y')
near(quad:GetTopRight().X, 0, 'rotate TR X')
near(quad:GetTopRight().Y, 11, 'rotate TR Y')
near(quad:GetBottomLeft().X, -10, 'rotate BL X')
near(quad:GetBottomLeft().Y, 1, 'rotate BL Y')

quad = DestinationQuad.NewFromRectangle(Vector(0,0), 10, 10)
quad:Shear(Vector(2,3), Vector(0,0))
assert(quad:GetTopRight().X == 10 and quad:GetTopRight().Y == 30)
assert(quad:GetBottomLeft().X == 20 and quad:GetBottomLeft().Y == 10)
assert(quad:GetBottomRight().X == 30 and quad:GetBottomRight().Y == 40)

quad = DestinationQuad.NewFromRectangle(Vector(10,10), 10, 10)
quad:ApplyMatrix({{2,0,5},{0,3,7}}, Vector(10,10))
assert(quad:GetTopLeft().X == 15 and quad:GetTopLeft().Y == 17)
assert(quad:GetBottomRight().X == 35 and quad:GetBottomRight().Y == 47)

quad = DestinationQuad(Vector(1,2), Vector(3,4), Vector(5,6), Vector(7,8))
quad:Flip()
local tl,tr,bl,br = quad:GetTopLeft(),quad:GetTopRight(),quad:GetBottomLeft(),quad:GetBottomRight()
assert(tl.X == 7 and tl.Y == 8 and tr.X == 5 and tr.Y == 6)
assert(bl.X == 3 and bl.Y == 4 and br.X == 1 and br.Y == 2)
quad:Flip(true, false)
tl,tr,bl,br = quad:GetTopLeft(),quad:GetTopRight(),quad:GetBottomLeft(),quad:GetBottomRight()
assert(tl.X == 5 and tr.X == 7 and bl.X == 1 and br.X == 3)

quad:SetTopLeft(Vector(-1,-2))
quad:SetTopRight(Vector(-3,-4))
quad:SetBottomLeft(Vector(-5,-6))
quad:SetBottomRight(Vector(-7,-8))
assert(quad:GetTopLeft().X == -1 and quad:GetBottomRight().Y == -8)
assert(not pcall(function() DestinationQuad() end))
assert(not pcall(function() DestinationQuad({}, Vector(), Vector(), Vector()) end))
assert(not pcall(function() DestinationQuad.NewFromBounds(Vector(), {}) end))
assert(not pcall(function() quad:Translate({}) end))
assert(not pcall(function() quad:Scale(Vector(1,1)) end))
assert(not pcall(function() quad:Rotate('bad', Vector()) end))
assert(not pcall(function() quad:Shear(Vector(), {}) end))
assert(not pcall(function() quad:ApplyMatrix({}, Vector()) end))
assert(not pcall(function() quad:ApplyMatrix({{1,0,0}}, Vector()) end))
assert(not pcall(function() quad:ApplyMatrix({{1,0,'x'},{0,1,0}}, Vector()) end))
assert(not pcall(function() quad:SetTopLeft({}) end))

local uv = SourceQuad(Vector(0,0), Vector(1,0), Vector(0,1), Vector(1,1), true)
assert(uv:IsUVSpace() and getmetatable(uv).__type == 'SourceQuad')
assert(tostring(uv):match('^%[SourceQuad: .* | UV true%]$'))
assert(tostring(uv) == uv:__tostring())
local uvCopy = uv:Copy()
assert(not rawequal(uv, uvCopy) and uvCopy:IsUVSpace())
uvCopy:SetTopLeft(Vector(-2,3))
uvCopy:Translate(Vector(1,2))
assert(uvCopy:GetTopLeft().X == -1 and uvCopy:GetTopLeft().Y == 5)
assert(uv:GetTopLeft().X == 0 and uv:GetTopLeft().Y == 0)
uvCopy:Scale(Vector(2,3), Vector(0,0))
uvCopy:ApplyMatrix({{1,0,1},{0,1,1}}, Vector(0,0))
assert(uvCopy:GetTopLeft().X == -1 and uvCopy:GetTopLeft().Y == 16)
uvCopy:Flip(true, false)
assert(uvCopy:GetTopLeft().X == 5 and uvCopy:GetTopLeft().Y == 7)

local px = SourceQuad.NewFromBounds(Vector(2,3), Vector(9,11), false)
assert(not px:IsUVSpace() and not px:Copy():IsUVSpace())
assert(px:GetTopRight().X == 9 and px:GetTopRight().Y == 3)
assert(px:GetBottomLeft().X == 2 and px:GetBottomLeft().Y == 11)
local rect = SourceQuad.NewFromRectangle(Vector(1,2), -3, 4, true)
assert(rect:IsUVSpace() and rect:GetBottomRight().X == -2 and rect:GetBottomRight().Y == 6)
assert(not SourceQuad.NewFromRectangle(Vector(1,2), 0, 0):IsUVSpace())
assert(not pcall(SourceQuad.NewFromBounds, {}, Vector()))
assert(not pcall(uv.IsUVSpace, quad))
assert(not pcall(quad.Copy, uv))
)lua";

    if (luaL_loadstring(state, script) != LUA_OK ||
        lua_pcall(state, 0, 0, 0) != LUA_OK) {
        std::fprintf(stderr, "%s\n", lua_tostring(state, -1));
        lua_close(state);
        return 1;
    }
    lua_close(state);
    return 0;
}
'''


class RepentogonRenderValueApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="repentogon-render-value-")
        workdir = test_support.prepare_harness_directory(Path(cls.temporary.name))
        harness = workdir / "harness.cpp"
        harness.write_text(HARNESS.lstrip(), encoding="utf-8")
        lua_root = SOURCE / test_support.LUA_SOURCE_RELATIVE
        includes = (
            str(workdir / "compatibility"),
            str(SOURCE),
            str(SOURCE.parent / "src"),
            str(lua_root),
        )
        flags = test_support.HARNESS_COMPILE_FLAGS
        fingerprint = test_support.runtime_header_fingerprint(SOURCE)
        objects = [
            test_support.cached_compile(
                source,
                tool="c++",
                flags=flags,
                includes=includes,
                header_fingerprint=fingerprint,
            )
            for source in (harness, API_SOURCE, API_SOURCE.with_name("repentogon_image_api.cpp"))
        ]
        objects += test_support.lua_harness_objects(SOURCE, workdir)
        cls.binary = workdir / "harness"
        build = subprocess.run(
            ["c++", *flags, *(str(path) for path in objects), "-lm", "-o", str(cls.binary)],
            text=True,
            capture_output=True,
        )
        if build.returncode != 0:
            raise AssertionError(build.stdout + build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def test_value_types_match_documented_behavior(self):
        result = subprocess.run([str(self.binary)], text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
