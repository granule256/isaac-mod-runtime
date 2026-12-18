#include "interfaces/lua/api100_bindings.hpp"
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"

#include "interfaces/lua/owner_binding.hpp"

#include "lua_object_handles.hpp"

#include <cstdio>
#include <cstring>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

using LuaRuntime::ColorHandle;
using LuaRuntime::kColorMetatable;

constexpr char kColorOwner[] = "Color";
constexpr LuaHandlerBinding kColorMethods[] = {
    {0x0E011020, &ColorSetColorize},
    {0x0E011021, &ColorLerp},
    {0x0E02F050, &ColorGetTint},
    {0x0E02F051, &ColorGetColorize},
    {0x0E02F052, &ColorGetOffset},
};

// The colour fields a Mod reads back. PC exposes the four components as floats in 0..1.
struct ColorField {
    const char* name;
    std::size_t offset;
};

// PC 的 `KColor` 字段是**长名**：`Red`/`Green`/`Blue`/`Alpha`。短名 `R/G/B/A` 属于另一个类
// （`Color`），两者很容易混。这一条是拿真实 Mod 的证据改过来的：EID 全程写
// `color.Red`/`color.Alpha`（`analysis/pc-mod-contract/…/external item descriptions_836319872/
// features/eid_api.lua:1440`、`main.lua:232`），而本实现原先只认短名 —— 结果 EID 那种写法会在
// 赋值处直接报错。短名保留为**别名**：PC 上能跑的 Mod 不会因此失效，多接受一组名字没有代价。
//
// 追加 `RO`/`GO`/`BO`（PC `Color` 文档的变量名，
// `analysis/isaacdocs-snapshot/docs/Color.md:115`–`141`）：三个颜色**偏移**分量，与
// `Color(R,G,B,A,RO,GO,BO)` 构造函数的后三个参数对应。
constexpr ColorField kColorFields[] = {
    {"Red", offsetof(ColorHandle, red)},
    {"Green", offsetof(ColorHandle, green)},
    {"Blue", offsetof(ColorHandle, blue)},
    {"Alpha", offsetof(ColorHandle, alpha)},
    {"R", offsetof(ColorHandle, red)},
    {"G", offsetof(ColorHandle, green)},
    {"B", offsetof(ColorHandle, blue)},
    {"A", offsetof(ColorHandle, alpha)},
    {"RO", offsetof(ColorHandle, offsetRed)},
    {"GO", offsetof(ColorHandle, offsetGreen)},
    {"BO", offsetof(ColorHandle, offsetBlue)},
};

// 文档化的 `KColor` 常量（`analysis/isaacdocs-snapshot/docs/KColor.md` 的 Constants 一节）。
struct ColorConstant {
    const char* name;
    float red;
    float green;
    float blue;
    float alpha;
};

constexpr ColorConstant kColorConstants[] = {
    {"Black", 0.0f, 0.0f, 0.0f, 1.0f},
    {"Red", 1.0f, 0.0f, 0.0f, 1.0f},
    {"Green", 0.0f, 1.0f, 0.0f, 1.0f},
    {"Blue", 0.0f, 0.0f, 1.0f, 1.0f},
    {"Yellow", 1.0f, 1.0f, 0.0f, 1.0f},
    {"Cyan", 0.0f, 1.0f, 1.0f, 1.0f},
    {"Magenta", 1.0f, 0.0f, 1.0f, 1.0f},
    {"White", 1.0f, 1.0f, 1.0f, 1.0f},
    {"Transparent", 0.0f, 0.0f, 0.0f, 0.0f},
};

struct RepentogonColorPreset {
    const char* name;
    float red;
    float green;
    float blue;
    float alpha;
    float offsetRed;
    float offsetGreen;
    float offsetBlue;
    float colorizeRed;
    float colorizeGreen;
    float colorizeBlue;
    float colorizeAmount;
};

// Values are copied from REPENTOGON 03e04726 main_ex.lua. ProjectileCorpseClusterLight
// intentionally follows the executable source (tint 4), not the generated page (tint 1).
constexpr RepentogonColorPreset kRepentogonColorPresets[] = {
    {"EmberFade", 0, 0, 0, 1.1F, 1, 0.514F, 0.004F, 0, 0, 0, 0},
    {"LaserAlmond", 1, 1, 1, 1, 0, 0, 0, 5.6F, 5.2F, 3.8F, 1},
    {"LaserChocolate", 1, 1, 1, 1, 0, 0, 0, 3, 1.7F, 1.7F, 1},
    {"LaserCoal", 3, 3, 3, 1, -0.5F, -0.5F, -0.5F, 1.3F, 1.2F, 1.2F, 1},
    {"LaserFireMind", 1, 1, 1, 1, 0, 0, 0, 5, 3, 1, 1},
    {"LaserHoming", 1, 1, 1, 1, 0, 0, 0, 3, 1, 3.5F, 1},
    {"LaserIpecac", 1, 1, 1, 1, 0, 0, 0, 1.8F, 3, 1, 1},
    {"LaserMother", 1, 1, 1, 1, 0, 0, 0, 2, 2.2F, 1, 1},
    {"LaserNumberOne", 1, 1, 1, 1, 0, 0, 0, 5, 4.9F, 1, 1},
    {"LaserPoison", 1, 1, 1, 1, 0, 0, 0, 1.8F, 4, 1, 1},
    {"LaserSoy", 1, 1, 1, 1, 0, 0, 0, 5.6F, 5, 4.2F, 1},
    {"ProjectileCageBlue", 1, 1, 1, 1, 0, 0, 0, 0.8F, 1, 0.85F, 1},
    {"ProjectileCorpseClusterDark", 1, 1, 1, 1, 0, 0, 0, 0.63F, 0.85F, 0.32F, 1},
    {"ProjectileCorpseClusterLight", 4, 4, 4, 1, 0, 0, 0, 0.63F, 0.85F, 0.32F, 1},
    {"ProjectileCorpseGreen", 1, 1, 1, 1, 0, 0, 0, 1.5F, 2, 1, 1},
    {"ProjectileCorpsePink", 1, 1, 1, 1, 0, 0, 0, 4, 3.5F, 3.2F, 1},
    {"ProjectileCorpseWhite", 1, 1, 1, 1, 0, 0, 0, 2.7F, 3, 2, 1},
    {"ProjectileCorpseYellow", 1, 1, 1, 1, 0, 0, 0, 3.5F, 2.5F, 1, 1},
    {"ProjectileFireWave", 1, 1, 1, 1, 1, 0.3F, 0, 0, 0, 0, 0},
    {"ProjectileHoming", 1, 1, 1, 1, 0.26F, 0.05F, 0.4F, 0.8F, 0.15F, 1, 1},
    {"ProjectileHushBlue", 1, 1, 1, 1, 0, 0.2F, 0.4F, 0, 0, 0, 0},
    {"ProjectileHushGreen", 1, 1, 1, 1, 0.2F, 0.2F, 0, 0, 0, 0, 0},
    {"ProjectileHushYellow", 1, 1, 1, 1, 0.4F, 0.2F, 0, 0, 0, 0, 0},
    {"ProjectileIpecac", 1, 1, 1, 1, 0, 0, 0, 0.4F, 2, 0.5F, 1},
    {"ProjectileMegaSatanBlack", 1, 1, 1, 1, 0, 0, 0, 0.6F, 0.6F, 0.6F, 1},
    {"ProjectileMegaSatanWhite", 1, 1, 1, 1, 0, 0, 0, 2, 2, 2, 1},
    {"ProjectileSoy", 1, 1, 1, 1, 0.8F, 0.7F, 0.5F, 1, 1, 1, 1},
    {"ProjectileTar", 1, 1, 1, 1, 0, 0, 0, 0.5F, 0.5F, 0.5F, 1},
    {"TearAlmond", 1.8F, 1.7F, 1, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearChocolate", 0.33F, 0.18F, 0.18F, 1, 66.0F / 255.0F, 40.0F / 255.0F,
     40.0F / 255.0F, 0, 0, 0, 0},
    {"TearCoal", 0.2F, 0.09F, 0.065F, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearCommonCold", 0.4F, 0.97F, 0.5F, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearHoming", 0.4F, 0.15F, 0.38F, 1, 71.0F / 255.0F, 0, 116.0F / 255.0F,
     0, 0, 0, 0},
    {"TearIpecac", 0.5F, 0.9F, 0.4F, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearNumberOne", 1, 1, 0, 1, 45.0F / 255.0F, 15.0F / 255.0F, 0, 0, 0, 0, 0},
    {"TearScorpio", 50.0F / 255.0F, 1, 50.0F / 255.0F, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearSerpentsKiss", 0.5F, 0.97F, 0.5F, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearSoy", 1.5F, 2, 2, 1, 0, 0, 0, 0, 0, 0, 0},
    {"TearTar", 0.95F, 0.8F, 0.6F, 1, -150.0F / 255.0F, -150.0F / 255.0F,
     -150.0F / 255.0F, 0, 0, 0, 0},
};

int ColorFirstArgument(lua_State* state) noexcept {
    if (lua_gettop(state) < 1 || !lua_istable(state, 1)) return 1;
    const int candidate = lua_absindex(state, 1);
    bool classCall = false;
    constexpr const char* kClassNames[] = {"Color", "KColor"};
    for (const char* name : kClassNames) {
        lua_getglobal(state, name);
        classCall = lua_istable(state, -1) && lua_rawequal(state, candidate, -1);
        lua_pop(state, 1);
        if (classCall) break;
    }
    return classCall ? 2 : 1;
}

float OptionalColorNumber(lua_State* state, int index, float fallback,
                          bool zeroMeansDefault) {
    if (lua_isnoneornil(state, index)) return fallback;
    if (zeroMeansDefault && lua_isboolean(state, index) &&
        lua_toboolean(state, index) == 0) {
        return fallback;
    }
    return static_cast<float>(luaL_checknumber(state, index));
}

void PushColorComponentTable(lua_State* state, const ColorHandle& color,
                             bool includeAlpha) {
    lua_createtable(state, 0, includeAlpha ? 4 : 3);
    lua_pushnumber(state, color.red);
    lua_setfield(state, -2, "R");
    lua_pushnumber(state, color.green);
    lua_setfield(state, -2, "G");
    lua_pushnumber(state, color.blue);
    lua_setfield(state, -2, "B");
    if (includeAlpha) {
        lua_pushnumber(state, color.alpha);
        lua_setfield(state, -2, "A");
    }
}

void SetColorValue(ColorHandle* color, const RepentogonColorPreset& preset) noexcept {
    *color = {};
    color->red = preset.red;
    color->green = preset.green;
    color->blue = preset.blue;
    color->alpha = preset.alpha;
    color->offsetRed = preset.offsetRed;
    color->offsetGreen = preset.offsetGreen;
    color->offsetBlue = preset.offsetBlue;
    color->colorizeRed = preset.colorizeRed;
    color->colorizeGreen = preset.colorizeGreen;
    color->colorizeBlue = preset.colorizeBlue;
    color->colorizeAmount = preset.colorizeAmount;
}

int PushColorString(lua_State* state, const ColorHandle& color, bool bracketed) {
    char buffer[320];
    const int length = bracketed
        ? std::snprintf(buffer, sizeof(buffer),
                        "[Color: Tint %g %g %g %g | Colorize %g %g %g %g | Offset %g %g %g]",
                        static_cast<double>(color.red), static_cast<double>(color.green),
                        static_cast<double>(color.blue), static_cast<double>(color.alpha),
                        static_cast<double>(color.colorizeRed),
                        static_cast<double>(color.colorizeGreen),
                        static_cast<double>(color.colorizeBlue),
                        static_cast<double>(color.colorizeAmount),
                        static_cast<double>(color.offsetRed),
                        static_cast<double>(color.offsetGreen),
                        static_cast<double>(color.offsetBlue))
        : std::snprintf(buffer, sizeof(buffer),
                        "Color: %g %g %g %g\nColorize: %g %g %g %g\nOffset: %g %g %g",
                        static_cast<double>(color.red), static_cast<double>(color.green),
                        static_cast<double>(color.blue), static_cast<double>(color.alpha),
                        static_cast<double>(color.colorizeRed),
                        static_cast<double>(color.colorizeGreen),
                        static_cast<double>(color.colorizeBlue),
                        static_cast<double>(color.colorizeAmount),
                        static_cast<double>(color.offsetRed),
                        static_cast<double>(color.offsetGreen),
                        static_cast<double>(color.offsetBlue));
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(buffer)) {
        return luaL_error(state, "Color string representation is too long");
    }
    lua_pushlstring(state, buffer, static_cast<std::size_t>(length));
    return 1;
}

}  // namespace

int ColorIndex(lua_State* state) {
    auto* color = RequireColorArgument(state, 1);
    const char* field = luaL_checkstring(state, 2);
    for (const ColorField& candidate : kColorFields) {
        if (std::strcmp(candidate.name, field) == 0) {
            const auto* value = reinterpret_cast<const float*>(
                reinterpret_cast<const unsigned char*>(color) + candidate.offset);
            lua_pushnumber(state, static_cast<lua_Number>(*value));
            return 1;
        }
    }
    if (std::strcmp(field, "__mul") == 0) {
        lua_pushcfunction(state, ColorMultiply);
        return 1;
    }
    luaL_getmetatable(state,kColorMetatable);lua_getfield(state,-1,"__methods");
    if(lua_istable(state,-1)){lua_pushvalue(state,2);lua_rawget(state,-2);}else lua_pushnil(state);
    return 1;
}

int ColorNewIndex(lua_State* state) {
    auto* color = RequireColorArgument(state, 1);
    if (lua_type(state, 2) != LUA_TSTRING) {
        return luaL_error(state, "KColor fields are R, G, B and A");
    }
    const char* field = lua_tostring(state, 2);
    for (const ColorField& candidate : kColorFields) {
        if (std::strcmp(candidate.name, field) != 0) {
            continue;
        }
        if (!lua_isnumber(state, 3)) {
            return luaL_error(state, "KColor.%s must be a number", field);
        }
        auto* value = reinterpret_cast<float*>(
            reinterpret_cast<unsigned char*>(color) + candidate.offset);
        *value = static_cast<float>(lua_tonumber(state, 3));
        WriteBackSpriteColor(state,*color);
        return 0;
    }
    return luaL_error(state, "KColor has no writable field named %s", field);
}

// REPENTOGON extends Color to eleven optional arguments:
// Color(R=1, G=1, B=1, A=1, RO=0, GO=0, BO=0,
//       RC=0, GC=0, BC=0, AC=0).
int CreateColorHandle(lua_State* state) {
    const int arguments = lua_gettop(state);
    const int first = ColorFirstArgument(state);
    const int given = arguments - (first - 1);
    if (given < 0 || given > 11) {
        return luaL_error(
            state, "Color accepts at most eleven numeric components");
    }
    auto* color = static_cast<ColorHandle*>(lua_newuserdata(state, sizeof(ColorHandle)));
    *color = {};
    const auto value = [&](int offset, float fallback, bool zeroMeansDefault) {
        return offset < given
                   ? OptionalColorNumber(state, first + offset, fallback,
                                         zeroMeansDefault)
                   : fallback;
    };
    color->red = value(0, 1.0F, false);
    color->green = value(1, 1.0F, false);
    color->blue = value(2, 1.0F, false);
    color->alpha = value(3, 1.0F, true);
    color->offsetRed = value(4, 0.0F, true);
    color->offsetGreen = value(5, 0.0F, true);
    color->offsetBlue = value(6, 0.0F, true);
    color->colorizeRed = value(7, 0.0F, true);
    color->colorizeGreen = value(8, 0.0F, true);
    color->colorizeBlue = value(9, 0.0F, true);
    color->colorizeAmount = value(10, 0.0F, true);
    luaL_getmetatable(state, kColorMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

std::size_t AttachColorMethods(lua_State* state) noexcept {
    // `KColor` is read through `__index`, so it owns no method table of its own yet; the
    // catalog-driven attach still runs so a future method lands here without touching Lua
    // registration code.
    std::size_t attached = AttachApi100Methods(state,"Color") +
        AttachOwnerMethods(state,kColorOwner,kColorMethods,sizeof(kColorMethods)/sizeof(kColorMethods[0]));
    // This family is registered while REPENTOGON is still building, before
    // CompleteRepentogonEnvironment flips Active. The extension pointer is the
    // available production-time signal; it remains null when REPENTOGON is disabled.
    // Color and KColor intentionally share one class table, instance metatable, and
    // userdata representation, so these REPENTOGON members are necessarily visible
    // through both names while the extension is active.
    if (g_LuaApiExtension != nullptr) {
        lua_pushcfunction(state, ColorPrint);
        lua_setfield(state, -2, "Print");
        lua_pushcfunction(state, ColorToString);
        lua_setfield(state, -2, "__tostring");
        ++attached;
        luaL_getmetatable(state, kColorMetatable);
        if (lua_istable(state, -1)) {
            lua_pushcfunction(state, ColorToString);
            lua_setfield(state, -2, "__tostring");
        }
        lua_pop(state, 1);
        ++attached;
    }
    return attached;
}

// `KColor` 类表的 `__index`：文档化的 9 个常量。每次读取都产出**新**的颜色值 —— 共享同一个
// userdata 会让某个 Mod 的 `KColor.White.Alpha = 0` 改坏所有 Mod 看到的常量。
int KColorClassIndex(lua_State* state) {
    if (lua_type(state, 2) != LUA_TSTRING) {
        lua_pushnil(state);
        return 1;
    }
    const char* field = lua_tostring(state, 2);
    if(std::strcmp(field,"Lerp")==0){PushHandler(state,ColorLerp,0,0x0E011021);return 1;}
    for (const ColorConstant& candidate : kColorConstants) {
        if (std::strcmp(candidate.name, field) != 0) {
            continue;
        }
        auto* color = static_cast<ColorHandle*>(lua_newuserdata(state, sizeof(ColorHandle)));
        *color = {};
        color->red = candidate.red;
        color->green = candidate.green;
        color->blue = candidate.blue;
        color->alpha = candidate.alpha;
        // 常量没有颜色偏移（`KColor.White` 等就是纯 RGBA）——顺带把整块内存初始化干净。
        color->offsetRed = 0.0f;
        color->offsetGreen = 0.0f;
        color->offsetBlue = 0.0f;
        luaL_getmetatable(state, kColorMetatable);
        lua_setmetatable(state, -2);
        return 1;
    }
    // The same documented Color == KColor alias makes the REPENTOGON presets
    // visible through both names once the environment is active.
    if (RepentogonEnvironmentActive()) {
        for (const RepentogonColorPreset& candidate : kRepentogonColorPresets) {
            if (std::strcmp(candidate.name, field) != 0) {
                continue;
            }
            auto* color = static_cast<ColorHandle*>(
                lua_newuserdata(state, sizeof(ColorHandle)));
            SetColorValue(color, candidate);
            luaL_getmetatable(state, kColorMetatable);
            lua_setmetatable(state, -2);
            // REPENTOGON stores one preset object in the class table. Cache our value the
            // same way so later lookups are stable and avoid another userdata allocation.
            const int self = lua_absindex(state, 1);
            const int value = lua_absindex(state, -1);
            lua_pushvalue(state, 2);
            lua_pushvalue(state, value);
            lua_rawset(state, self);
            return 1;
        }
    }
    lua_pushnil(state);
    return 1;
}

int ColorSetColorize(lua_State* state) {
    auto* color=RequireColorArgument(state,1);
    // PC65AEB0直接存入四个float，不夹值，不改变tint/offset。
    const float r=static_cast<float>(luaL_checknumber(state,2));
    const float g=static_cast<float>(luaL_checknumber(state,3));
    const float b=static_cast<float>(luaL_checknumber(state,4));
    const float amount=static_cast<float>(luaL_checknumber(state,5));
    color->colorizeRed=r;color->colorizeGreen=g;color->colorizeBlue=b;color->colorizeAmount=amount;
    WriteBackSpriteColor(state,*color);return 0;
}
int ColorLerp(lua_State* state) {
    auto* a=RequireColorArgument(state,1);
    auto* b=RequireColorArgument(state,2);
    const float t=static_cast<float>(luaL_checknumber(state,3));
    auto* out=static_cast<ColorHandle*>(lua_newuserdata(state,sizeof(ColorHandle)));
    // PC65B210对全部11格做(1-t)*a+t*b，t允许外插，保持独立返回值。
    static_assert(sizeof(ColorHandle)==11*sizeof(float));
    float inputA[11],inputB[11],result[11];std::memcpy(inputA,a,sizeof(inputA));std::memcpy(inputB,b,sizeof(inputB));
    for(unsigned i=0;i<11;++i){const float first=(1.0f-t)*inputA[i];const float second=t*inputB[i];result[i]=first+second;}
    std::memcpy(out,result,sizeof(result));luaL_getmetatable(state,kColorMetatable);lua_setmetatable(state,-2);return 1;
}

int ColorGetTint(lua_State* state) {
    PushColorComponentTable(state, *RequireColorArgument(state, 1), true);
    return 1;
}

int ColorGetColorize(lua_State* state) {
    const auto* color = RequireColorArgument(state, 1);
    lua_createtable(state, 0, 4);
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

int ColorGetOffset(lua_State* state) {
    const auto* color = RequireColorArgument(state, 1);
    lua_createtable(state, 0, 3);
    lua_pushnumber(state, color->offsetRed);
    lua_setfield(state, -2, "R");
    lua_pushnumber(state, color->offsetGreen);
    lua_setfield(state, -2, "G");
    lua_pushnumber(state, color->offsetBlue);
    lua_setfield(state, -2, "B");
    return 1;
}

int ColorToString(lua_State* state) {
    return PushColorString(state, *RequireColorArgument(state, 1), true);
}

int ColorPrint(lua_State* state) {
    auto* color = RequireColorArgument(state, 1);
    lua_getglobal(state, "print");
    static_cast<void>(PushColorString(state, *color, false));
    static_cast<void>(lua_pcall(state, 1, 0, 0));
    return 0;
}

int ColorMultiply(lua_State* state) {
    auto* left = RequireColorArgument(state, 1);
    // PC844990先复制右值；自乘或两个引用指向同一根值时也必须保留原输入。
    const ColorHandle right = *RequireColorArgument(state, 2);
    left->red *= right.red;
    left->green *= right.green;
    left->blue *= right.blue;
    left->alpha *= right.alpha;
    // PC65B0F0：右染色RGB和为零则保留左染色；左和为零则复制右染色，
    // 否则平均四格。染色强度本身不参与“是否存在染色”的判断。
    if ((right.colorizeRed + right.colorizeGreen) + right.colorizeBlue != 0.0f) {
        if ((left->colorizeRed + left->colorizeGreen) + left->colorizeBlue == 0.0f) {
            left->colorizeRed = right.colorizeRed;
            left->colorizeGreen = right.colorizeGreen;
            left->colorizeBlue = right.colorizeBlue;
            left->colorizeAmount = right.colorizeAmount;
        } else {
            left->colorizeRed = (left->colorizeRed + right.colorizeRed) * 0.5f;
            left->colorizeGreen = (left->colorizeGreen + right.colorizeGreen) * 0.5f;
            left->colorizeBlue = (left->colorizeBlue + right.colorizeBlue) * 0.5f;
            left->colorizeAmount = (left->colorizeAmount + right.colorizeAmount) * 0.5f;
        }
    }
    left->offsetRed += right.offsetRed;
    left->offsetGreen += right.offsetGreen;
    left->offsetBlue += right.offsetBlue;
    WriteBackSpriteColor(state,*left);
    auto* reference = static_cast<ColorReferenceHandle*>(
        lua_newuserdata(state, sizeof(ColorReferenceHandle)));
    reference->value = left;
    luaL_getmetatable(state, kColorMetatable);
    lua_setmetatable(state, -2);
    // 直接持有根对象，避免 a=a*b 的每次调用保留上一层引用而形成长链。
    if (lua_rawlen(state, 1) == sizeof(ColorReferenceHandle)) lua_getuservalue(state, 1);
    else lua_pushvalue(state, 1);
    lua_setuservalue(state, -2);
    return 1;
}
} // namespace isaac::runtime
