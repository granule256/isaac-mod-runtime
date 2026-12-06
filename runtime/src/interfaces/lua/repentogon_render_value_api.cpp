#include "interfaces/lua/repentogon_render_value_api.hpp"

#include "interfaces/lua/api_descriptor.hpp"
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/engine_color_mod.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <utility>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

using Vec = LuaRuntime::VectorHandle;

constexpr char kPointMetatable[] = "IsaacRuntime.Point";
constexpr char kDestinationQuadMetatable[] = "IsaacRuntime.DestinationQuad";
constexpr float kPi = 3.14159265358979323846F;
constexpr ApiVersion kVersion{1, 0};

struct PointValue {
    // Upstream BeamRenderer::Point is the four fields plus this complete 44-byte
    // ColorMod value. Both contained values are runtime-owned copies.
    Vec position;
    float spritesheetCoordinate;
    float width;
    LuaRuntime::ColorHandle color;
    bool worldSpace;
};

struct DestinationQuadValue {
    // The Switch constructors at 0x4efc00/0x4efc98 and the scale/translate/
    // rotate entries at 0x4f0088/0x4f0210/0x4efe20 operate on four contiguous
    // Vector2 values (0x20 bytes total).
    Vec topLeft;
    Vec topRight;
    Vec bottomLeft;
    Vec bottomRight;
};
static_assert(sizeof(DestinationQuadValue) == 4 * sizeof(Vec));

struct RenderMatrix {
    float a;
    float b;
    float tx;
    float c;
    float d;
    float ty;
};

LuaRuntime::ColorHandle DefaultPointColor() noexcept {
    const auto color = DefaultEngineColorMod();
    LuaRuntime::ColorHandle result{};
    FillLuaColorHandleFromEngineColorMod(result, color);
    return result;
}

Vec RequireVector(lua_State* state, int index) {
    return *RequireVectorArgument(state, index);
}

LuaRuntime::ColorHandle RequireColor(lua_State* state, int index) {
    return *RequireColorArgument(state, index);
}

PointValue* CheckPoint(lua_State* state, int index) {
    void* value = luaL_testudata(state, index, kPointMetatable);
    if (value == nullptr || lua_rawlen(state, index) != sizeof(PointValue)) {
        luaL_argerror(state, index, "Point expected");
    }
    return static_cast<PointValue*>(value);
}

DestinationQuadValue* CheckDestinationQuad(lua_State* state, int index) {
    void* value = luaL_testudata(state, index, kDestinationQuadMetatable);
    if (value == nullptr ||
        lua_rawlen(state, index) != sizeof(DestinationQuadValue)) {
        luaL_argerror(state, index, "DestinationQuad expected");
    }
    return static_cast<DestinationQuadValue*>(value);
}

std::array<Vec*, 4> Corners(DestinationQuadValue* quad) noexcept {
    return {&quad->topLeft, &quad->topRight, &quad->bottomLeft,
            &quad->bottomRight};
}

void PushPoint(lua_State* state, const PointValue& value) {
    auto* point = static_cast<PointValue*>(
        lua_newuserdata(state, sizeof(PointValue)));
    *point = value;
    luaL_getmetatable(state, kPointMetatable);
    lua_setmetatable(state, -2);
}

void PushDestinationQuad(lua_State* state,
                         const DestinationQuadValue& value) {
    auto* quad = static_cast<DestinationQuadValue*>(
        lua_newuserdata(state, sizeof(DestinationQuadValue)));
    *quad = value;
    luaL_getmetatable(state, kDestinationQuadMetatable);
    lua_setmetatable(state, -2);
}

void PushColor(lua_State* state, const LuaRuntime::ColorHandle& value) {
    auto* color = static_cast<LuaRuntime::ColorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::ColorHandle)));
    *color = value;
    luaL_getmetatable(state, LuaRuntime::kColorMetatable);
    lua_setmetatable(state, -2);
}

int ConstructPoint(lua_State* state) {
    PointValue value{};
    value.position = RequireVector(state, 1);
    value.spritesheetCoordinate =
        static_cast<float>(luaL_checknumber(state, 2));
    value.width = static_cast<float>(luaL_optnumber(state, 3, 1.0));
    value.color = DefaultPointColor();
    if (lua_type(state, 4) == LUA_TUSERDATA) {
        value.color = RequireColor(state, 4);
    }
    if (!lua_isnoneornil(state, 5)) {
        luaL_checktype(state, 5, LUA_TBOOLEAN);
        value.worldSpace = lua_toboolean(state, 5) != 0;
    }
    PushPoint(state, value);
    return 1;
}

int PointGetSpritesheetCoordinate(lua_State* state) {
    lua_pushnumber(state, CheckPoint(state, 1)->spritesheetCoordinate);
    return 1;
}

int PointSetSpritesheetCoordinate(lua_State* state) {
    CheckPoint(state, 1)->spritesheetCoordinate =
        static_cast<float>(lua_tonumber(state, 2));
    return 0;
}

int PointGetWidth(lua_State* state) {
    lua_pushnumber(state, CheckPoint(state, 1)->width);
    return 1;
}

int PointSetWidth(lua_State* state) {
    CheckPoint(state, 1)->width = static_cast<float>(lua_tonumber(state, 2));
    return 0;
}

int PointGetPosition(lua_State* state) {
    const auto position = CheckPoint(state, 1)->position;
    PushLuaVector(state, position.x, position.y);
    return 1;
}

int PointSetPosition(lua_State* state) {
    CheckPoint(state, 1)->position = RequireVector(state, 2);
    return 0;
}

int PointGetColor(lua_State* state) {
    PushColor(state, CheckPoint(state, 1)->color);
    return 1;
}

int PointSetColor(lua_State* state) {
    CheckPoint(state, 1)->color = RequireColor(state, 2);
    return 0;
}

int PointGetIsWorldSpace(lua_State* state) {
    lua_pushboolean(state, CheckPoint(state, 1)->worldSpace);
    return 1;
}

int PointSetIsWorldSpace(lua_State* state) {
    luaL_checktype(state, 2, LUA_TBOOLEAN);
    CheckPoint(state, 1)->worldSpace = lua_toboolean(state, 2) != 0;
    return 0;
}

int DestinationQuadConstruct(lua_State* state) {
    const bool classCall =
        lua_istable(state, 1) &&
        lua_rawequal(state, 1, lua_upvalueindex(1));
    const int first = classCall ? 2 : 1;
    const DestinationQuadValue value{
        RequireVector(state, first),
        RequireVector(state, first + 1),
        RequireVector(state, first + 2),
        RequireVector(state, first + 3),
    };
    PushDestinationQuad(state, value);
    return 1;
}

int DestinationQuadNewFromBounds(lua_State* state) {
    const Vec topLeft = RequireVector(state, 1);
    const Vec bottomRight = RequireVector(state, 2);
    PushDestinationQuad(
        state, {topLeft, {bottomRight.x, topLeft.y},
                {topLeft.x, bottomRight.y}, bottomRight});
    return 1;
}

int DestinationQuadNewFromRectangle(lua_State* state) {
    const Vec topLeft = RequireVector(state, 1);
    const float width = static_cast<float>(luaL_checknumber(state, 2));
    const float height = static_cast<float>(luaL_checknumber(state, 3));
    const Vec bottomRight{topLeft.x + width, topLeft.y + height};
    PushDestinationQuad(
        state, {topLeft, {bottomRight.x, topLeft.y},
                {topLeft.x, bottomRight.y}, bottomRight});
    return 1;
}

int DestinationQuadCopy(lua_State* state) {
    PushDestinationQuad(state, *CheckDestinationQuad(state, 1));
    return 1;
}

int DestinationQuadGetTopLeft(lua_State* state) {
    const Vec value = CheckDestinationQuad(state, 1)->topLeft;
    PushLuaVector(state, value.x, value.y);
    return 1;
}

int DestinationQuadGetTopRight(lua_State* state) {
    const Vec value = CheckDestinationQuad(state, 1)->topRight;
    PushLuaVector(state, value.x, value.y);
    return 1;
}

int DestinationQuadGetBottomLeft(lua_State* state) {
    const Vec value = CheckDestinationQuad(state, 1)->bottomLeft;
    PushLuaVector(state, value.x, value.y);
    return 1;
}

int DestinationQuadGetBottomRight(lua_State* state) {
    const Vec value = CheckDestinationQuad(state, 1)->bottomRight;
    PushLuaVector(state, value.x, value.y);
    return 1;
}

int DestinationQuadSetTopLeft(lua_State* state) {
    CheckDestinationQuad(state, 1)->topLeft = RequireVector(state, 2);
    return 0;
}

int DestinationQuadSetTopRight(lua_State* state) {
    CheckDestinationQuad(state, 1)->topRight = RequireVector(state, 2);
    return 0;
}

int DestinationQuadSetBottomLeft(lua_State* state) {
    CheckDestinationQuad(state, 1)->bottomLeft = RequireVector(state, 2);
    return 0;
}

int DestinationQuadSetBottomRight(lua_State* state) {
    CheckDestinationQuad(state, 1)->bottomRight = RequireVector(state, 2);
    return 0;
}

int DestinationQuadTranslate(lua_State* state) {
    auto* quad = CheckDestinationQuad(state, 1);
    const Vec offset = RequireVector(state, 2);
    for (Vec* corner : Corners(quad)) {
        corner->x += offset.x;
        corner->y += offset.y;
    }
    return 0;
}

int DestinationQuadScale(lua_State* state) {
    auto* quad = CheckDestinationQuad(state, 1);
    const Vec scale = RequireVector(state, 2);
    const Vec anchor = RequireVector(state, 3);
    if (scale.x == 1.0F && scale.y == 1.0F) return 0;
    for (Vec* corner : Corners(quad)) {
        corner->x = anchor.x + (corner->x - anchor.x) * scale.x;
        corner->y = anchor.y + (corner->y - anchor.y) * scale.y;
    }
    return 0;
}

int DestinationQuadRotate(lua_State* state) {
    auto* quad = CheckDestinationQuad(state, 1);
    const float rotation = static_cast<float>(luaL_checknumber(state, 2));
    const Vec anchor = RequireVector(state, 3);
    if (rotation == 0.0F) return 0;

    const float radians = rotation * (kPi / 180.0F);
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    for (Vec* corner : Corners(quad)) {
        const float x = corner->x - anchor.x;
        const float y = corner->y - anchor.y;
        corner->x = anchor.x + cosine * x - sine * y;
        corner->y = anchor.y + sine * x + cosine * y;
    }
    return 0;
}

int DestinationQuadShear(lua_State* state) {
    auto* quad = CheckDestinationQuad(state, 1);
    const Vec shear = RequireVector(state, 2);
    const Vec anchor = RequireVector(state, 3);
    if (shear.x == 0.0F && shear.y == 0.0F) return 0;
    for (Vec* corner : Corners(quad)) {
        const float x = corner->x - anchor.x;
        const float y = corner->y - anchor.y;
        corner->x = anchor.x + x + shear.x * y;
        corner->y = anchor.y + y + shear.y * x;
    }
    return 0;
}

float MatrixElement(lua_State* state, int rowIndex, int column) {
    lua_rawgeti(state, rowIndex, column);
    if (!lua_isnumber(state, -1)) {
        luaL_error(state, "render matrix element is not a number");
    }
    const float value = static_cast<float>(lua_tonumber(state, -1));
    lua_pop(state, 1);
    return value;
}

RenderMatrix ReadRenderMatrix(lua_State* state, int index) {
    if (!lua_istable(state, index)) {
        luaL_argerror(state, index, "render matrix must be a table");
    }
    index = lua_absindex(state, index);
    lua_rawgeti(state, index, 1);
    if (!lua_istable(state, -1)) {
        luaL_error(state, "render matrix row 1 must be a table");
    }
    const int xRow = lua_absindex(state, -1);
    lua_rawgeti(state, index, 2);
    if (!lua_istable(state, -1)) {
        luaL_error(state, "render matrix row 2 must be a table");
    }
    const int yRow = lua_absindex(state, -1);
    const RenderMatrix matrix{
        MatrixElement(state, xRow, 1), MatrixElement(state, xRow, 2),
        MatrixElement(state, xRow, 3), MatrixElement(state, yRow, 1),
        MatrixElement(state, yRow, 2), MatrixElement(state, yRow, 3),
    };
    lua_pop(state, 2);
    return matrix;
}

int DestinationQuadApplyMatrix(lua_State* state) {
    auto* quad = CheckDestinationQuad(state, 1);
    const RenderMatrix matrix = ReadRenderMatrix(state, 2);
    const Vec anchor = RequireVector(state, 3);
    for (Vec* corner : Corners(quad)) {
        const float x = corner->x - anchor.x;
        const float y = corner->y - anchor.y;
        corner->x = anchor.x + matrix.a * x + matrix.b * y + matrix.tx;
        corner->y = anchor.y + matrix.c * x + matrix.d * y + matrix.ty;
    }
    return 0;
}

int DestinationQuadFlip(lua_State* state) {
    auto* quad = CheckDestinationQuad(state, 1);
    const bool flipX = lua_isnoneornil(state, 2) ? true
                                                  : lua_toboolean(state, 2) != 0;
    const bool flipY = lua_isnoneornil(state, 3) ? true
                                                  : lua_toboolean(state, 3) != 0;
    if (flipX) {
        std::swap(quad->topLeft, quad->topRight);
        std::swap(quad->bottomLeft, quad->bottomRight);
    }
    if (flipY) {
        std::swap(quad->topLeft, quad->bottomLeft);
        std::swap(quad->topRight, quad->bottomRight);
    }
    return 0;
}

int DestinationQuadToString(lua_State* state) {
    const auto value = *CheckDestinationQuad(state, 1);
    char text[320]{};
    std::snprintf(
        text, sizeof(text),
        "[DestQuad: TopLeft %f %f | TopRight %f %f | BottomLeft %f %f | BottomRight %f %f]",
        static_cast<double>(value.topLeft.x),
        static_cast<double>(value.topLeft.y),
        static_cast<double>(value.topRight.x),
        static_cast<double>(value.topRight.y),
        static_cast<double>(value.bottomLeft.x),
        static_cast<double>(value.bottomLeft.y),
        static_cast<double>(value.bottomRight.x),
        static_cast<double>(value.bottomRight.y));
    lua_pushstring(state, text);
    return 1;
}

struct FunctionRow {
    const char* name;
    lua_CFunction function;
};

constexpr FunctionRow kPointFunctions[] = {
    {"GetSpritesheetCoordinate", PointGetSpritesheetCoordinate},
    {"SetSpritesheetCoordinate", PointSetSpritesheetCoordinate},
    {"GetPosition", PointGetPosition},
    {"SetPosition", PointSetPosition},
    {"GetWidth", PointGetWidth},
    {"SetWidth", PointSetWidth},
    {"GetColor", PointGetColor},
    {"SetColor", PointSetColor},
    {"GetIsWorldSpace", PointGetIsWorldSpace},
    {"SetIsWorldSpace", PointSetIsWorldSpace},
    {"GetHeight", PointGetSpritesheetCoordinate},
    {"SetHeight", PointSetSpritesheetCoordinate},
};

constexpr FunctionRow kDestinationQuadFunctions[] = {
    {"DestinationQuad", DestinationQuadConstruct},
    {"NewFromBounds", DestinationQuadNewFromBounds},
    {"NewFromRectangle", DestinationQuadNewFromRectangle},
    {"Copy", DestinationQuadCopy},
    {"GetTopLeft", DestinationQuadGetTopLeft},
    {"GetTopRight", DestinationQuadGetTopRight},
    {"GetBottomLeft", DestinationQuadGetBottomLeft},
    {"GetBottomRight", DestinationQuadGetBottomRight},
    {"SetTopLeft", DestinationQuadSetTopLeft},
    {"SetTopRight", DestinationQuadSetTopRight},
    {"SetBottomLeft", DestinationQuadSetBottomLeft},
    {"SetBottomRight", DestinationQuadSetBottomRight},
    {"Translate", DestinationQuadTranslate},
    {"Scale", DestinationQuadScale},
    {"Rotate", DestinationQuadRotate},
    {"Shear", DestinationQuadShear},
    {"ApplyMatrix", DestinationQuadApplyMatrix},
    {"Flip", DestinationQuadFlip},
    {"__tostring", DestinationQuadToString},
};

void AddFallbackFunctions(lua_State* state, const FunctionRow* rows,
                          std::size_t count) {
    const int table = lua_absindex(state, -1);
    for (std::size_t index = 0; index < count; ++index) {
        lua_pushcfunction(state, rows[index].function);
        lua_setfield(state, table, rows[index].name);
    }
}

void AddFunctionIfMissing(lua_State* state, int table, const char* name,
                          lua_CFunction function) {
    table = lua_absindex(state, table);
    lua_getfield(state, table, name);
    const bool exists = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (exists) return;
    lua_pushcfunction(state, function);
    lua_setfield(state, table, name);
}

constexpr RepentogonApiBinding MakeApi(std::uint32_t id, const char* owner,
                                       const char* name,
                                       lua_CFunction handler) {
    return {{id, ApiDomain::Isaac, owner, name, kVersion, 0,
             ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
            handler, nullptr, nullptr, false};
}

constexpr RepentogonApiBinding kApis[] = {
    MakeApi(0x0E031000, "Point", "Point", ConstructPoint),
    MakeApi(0x0E031001, "Point", "GetColor", PointGetColor),
    MakeApi(0x0E031002, "Point", "GetIsWorldSpace", PointGetIsWorldSpace),
    MakeApi(0x0E031003, "Point", "GetPosition", PointGetPosition),
    MakeApi(0x0E031004, "Point", "GetSpritesheetCoordinate",
            PointGetSpritesheetCoordinate),
    MakeApi(0x0E031005, "Point", "GetWidth", PointGetWidth),
    MakeApi(0x0E031006, "Point", "SetColor", PointSetColor),
    MakeApi(0x0E031007, "Point", "SetIsWorldSpace", PointSetIsWorldSpace),
    MakeApi(0x0E031008, "Point", "SetPosition", PointSetPosition),
    MakeApi(0x0E031009, "Point", "SetSpritesheetCoordinate",
            PointSetSpritesheetCoordinate),
    MakeApi(0x0E03100A, "Point", "SetWidth", PointSetWidth),

    MakeApi(0x0E031010, "DestinationQuad", "__tostring",
            DestinationQuadToString),
    MakeApi(0x0E031011, "DestinationQuad", "ApplyMatrix",
            DestinationQuadApplyMatrix),
    MakeApi(0x0E031012, "DestinationQuad", "Copy", DestinationQuadCopy),
    MakeApi(0x0E031013, "DestinationQuad", "DestinationQuad",
            DestinationQuadConstruct),
    MakeApi(0x0E031014, "DestinationQuad", "Flip", DestinationQuadFlip),
    MakeApi(0x0E031015, "DestinationQuad", "GetBottomLeft",
            DestinationQuadGetBottomLeft),
    MakeApi(0x0E031016, "DestinationQuad", "GetBottomRight",
            DestinationQuadGetBottomRight),
    MakeApi(0x0E031017, "DestinationQuad", "GetTopLeft",
            DestinationQuadGetTopLeft),
    MakeApi(0x0E031018, "DestinationQuad", "GetTopRight",
            DestinationQuadGetTopRight),
    MakeApi(0x0E031019, "DestinationQuad", "NewFromBounds",
            DestinationQuadNewFromBounds),
    MakeApi(0x0E03101A, "DestinationQuad", "NewFromRectangle",
            DestinationQuadNewFromRectangle),
    MakeApi(0x0E03101B, "DestinationQuad", "Rotate", DestinationQuadRotate),
    MakeApi(0x0E03101C, "DestinationQuad", "Scale", DestinationQuadScale),
    MakeApi(0x0E03101D, "DestinationQuad", "SetBottomLeft",
            DestinationQuadSetBottomLeft),
    MakeApi(0x0E03101E, "DestinationQuad", "SetBottomRight",
            DestinationQuadSetBottomRight),
    MakeApi(0x0E03101F, "DestinationQuad", "SetTopLeft",
            DestinationQuadSetTopLeft),
    MakeApi(0x0E031020, "DestinationQuad", "SetTopRight",
            DestinationQuadSetTopRight),
    MakeApi(0x0E031021, "DestinationQuad", "Shear", DestinationQuadShear),
    MakeApi(0x0E031022, "DestinationQuad", "Translate",
            DestinationQuadTranslate),
};

} // namespace

int RegisterRepentogonRenderValueApi(lua_State* state) {
    if (state == nullptr) return 0;

    luaL_newmetatable(state, kPointMetatable);
    const int pointMetatable = lua_absindex(state, -1);
    lua_newtable(state);
    const int pointMethods = lua_absindex(state, -1);
    if (AttachRepentogonOwnerMethods(state, "Point") == 0) {
        AddFallbackFunctions(state, kPointFunctions,
                             std::size(kPointFunctions));
    } else {
        AddFunctionIfMissing(state, pointMethods, "GetHeight",
                             PointGetSpritesheetCoordinate);
        AddFunctionIfMissing(state, pointMethods, "SetHeight",
                             PointSetSpritesheetCoordinate);
    }
    lua_pushvalue(state, pointMethods);
    lua_setfield(state, pointMetatable, "__index");
    lua_pushliteral(state, "Point");
    lua_setfield(state, pointMetatable, "__name");
    lua_pushliteral(state, "Point");
    lua_setfield(state, pointMetatable, "__type");
    lua_pushliteral(state, "Point");
    lua_setfield(state, pointMetatable, "__class");
    lua_pop(state, 2);

    lua_pushcfunction(state, ConstructPoint);
    lua_setglobal(state, "Point");

    luaL_newmetatable(state, kDestinationQuadMetatable);
    const int quadMetatable = lua_absindex(state, -1);
    lua_newtable(state);
    const int quadClass = lua_absindex(state, -1);
    if (AttachRepentogonOwnerMethods(state, "DestinationQuad") == 0) {
        AddFallbackFunctions(state, kDestinationQuadFunctions,
                             std::size(kDestinationQuadFunctions));
    }
    lua_pushvalue(state, quadClass);
    lua_setfield(state, quadMetatable, "__index");
    lua_pushcfunction(state, DestinationQuadToString);
    lua_setfield(state, quadMetatable, "__tostring");
    lua_pushliteral(state, "DestinationQuad");
    lua_setfield(state, quadMetatable, "__name");
    lua_pushliteral(state, "DestinationQuad");
    lua_setfield(state, quadMetatable, "__type");
    lua_pushliteral(state, "DestinationQuad");
    lua_setfield(state, quadMetatable, "__class");

    lua_newtable(state);
    lua_pushvalue(state, quadClass);
    lua_pushcclosure(state, DestinationQuadConstruct, 1);
    lua_setfield(state, -2, "__call");
    lua_setmetatable(state, quadClass);
    lua_pushvalue(state, quadClass);
    lua_setglobal(state, "DestinationQuad");
    lua_pop(state, 2);
    return 0;
}

const RepentogonBatch kRepentogonRenderValueBatch{
    .name = "renderer-values",
    .apis = kApis,
    .apiCount = std::size(kApis),
    .initialize = RegisterRepentogonRenderValueApi,
};

} // namespace isaac::runtime
