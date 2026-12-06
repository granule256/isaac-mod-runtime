#include "interfaces/lua/repentogon_color_modifier_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/color_api.hpp"
#include "interfaces/lua/field_api.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/lua_integer_argument.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"

#include <cstring>
#include <limits>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

struct ColorModifierField {
    const char* name;
    std::size_t offset;
};

constexpr ColorModifierField kFields[] = {
    {"R", offsetof(RepentogonColorModifierValue, r)},
    {"G", offsetof(RepentogonColorModifierValue, g)},
    {"B", offsetof(RepentogonColorModifierValue, b)},
    {"A", offsetof(RepentogonColorModifierValue, a)},
    {"Brightness", offsetof(RepentogonColorModifierValue, brightness)},
    {"Contrast", offsetof(RepentogonColorModifierValue, contrast)},
};

constexpr std::uint8_t kSetGameColorGuard[] = {
    0x2d, 0x08, 0x40, 0xf9, 0x89, 0xd0, 0x8b, 0x52,
    0x89, 0x06, 0xa0, 0x72, 0x2b, 0x30, 0x40, 0xa9,
};
constexpr api100_native::Entry kSetGameColor{0x35ca3c, kSetGameColorGuard};
api100_native::Cache g_SetGameColor{};

constexpr std::uint8_t kComputeRoomColorGuard[] = {
    0xef, 0x3b, 0xb9, 0x6d, 0xed, 0x33, 0x01, 0x6d,
    0xf5, 0x2b, 0x00, 0xf9, 0xeb, 0x2b, 0x02, 0x6d,
};
constexpr api100_native::Entry kComputeRoomColor{0x48a5ec, kComputeRoomColorGuard};
api100_native::Cache g_ComputeRoomColor{};

// Room::ComputeColorModifier copies the first six floats of FXParams from
// Room+0x1f30 before applying room-specific changes to the result in x8.
constexpr std::uintptr_t kRoomFxColor = 0x1f30;
constexpr float kDefaultLerpRate = 0.015F;

using SetGameColor = void (*)(void*, const RepentogonColorModifierValue&, bool, float);
using ComputeRoomColor = RepentogonColorModifierValue (*)(const void*);

#if !defined(__SWITCH__)
RepentogonColorModifierNativeTestBindings g_TestBindings{};
#endif

float OptionalNumber(lua_State* state, int index, float fallback) {
    if (lua_isnoneornil(state, index)) {
        return fallback;
    }
    return static_cast<float>(luaL_checknumber(state, index));
}

bool OptionalTrue(lua_State* state, int index) {
    if (lua_isnoneornil(state, index)) return true;
    luaL_checktype(state, index, LUA_TBOOLEAN);
    return lua_toboolean(state, index) != 0;
}

bool RequiredBoolean(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TBOOLEAN);
    return lua_toboolean(state, index) != 0;
}

std::int32_t RequiredInteger32(lua_State* state, int index) {
    lua_Integer value{};
    if (!IntegerArgumentAt(state, index, &value) ||
        value < std::numeric_limits<std::int32_t>::min() ||
        value > std::numeric_limits<std::int32_t>::max()) {
        luaL_argerror(state, index, "integer in the signed 32-bit range expected");
    }
    return static_cast<std::int32_t>(value);
}

int ColorParamsFirstArgument(lua_State* state) noexcept {
    if (lua_gettop(state) < 1 || !lua_istable(state, 1)) return 1;
    const int candidate = lua_absindex(state, 1);
    lua_getglobal(state, "ColorParams");
    const bool classCall =
        lua_istable(state, -1) && lua_rawequal(state, candidate, -1);
    lua_pop(state, 1);
    return classCall ? 2 : 1;
}

void SetHandler(lua_State* state, int table, const char* name,
                lua_CFunction handler) {
    table = lua_absindex(state, table);
    lua_pushcfunction(state, handler);
    lua_setfield(state, table, name);
}

void PushColorModifierValue(lua_State* state,
                            const RepentogonColorModifierValue& value) {
    auto* result = static_cast<RepentogonColorModifierValue*>(
        lua_newuserdata(state, sizeof(RepentogonColorModifierValue)));
    *result = value;
    luaL_getmetatable(state, kRepentogonColorModifierMetatable);
    lua_setmetatable(state, -2);
}

RepentogonColorParamsValue* TryColorParamsArgument(lua_State* state, int index) {
    void* value = luaL_testudata(state, index, kRepentogonColorParamsMetatable);
    if (value == nullptr ||
        lua_rawlen(state, index) != sizeof(RepentogonColorParamsValue)) {
        return nullptr;
    }
    return static_cast<RepentogonColorParamsValue*>(value);
}

RepentogonColorParamsValue* RequireColorParamsArgument(lua_State* state,
                                                       int index) {
    auto* value = TryColorParamsArgument(state, index);
    if (value == nullptr) luaL_argerror(state, index, "ColorParams expected");
    return value;
}

std::uintptr_t CurrentGame(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) {
        luaL_error(state, "Game color modifier requires the game thread");
    }
    // Level starts at the Game address on the pinned image.
    const auto game = ResolveEngineReceiver(state, FieldReceipt::Level, 0);
    if (!game) luaL_error(state, "Game is unavailable");
    return game;
}

void ApplyGameColor(lua_State* state, std::uintptr_t game,
                    const RepentogonColorModifierValue& color, bool lerp, float rate) {
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_TestBindings.set) luaL_error(state, "Game color native binding is unavailable");
    host = engine_call::AddressOfFunction(g_TestBindings.set);
#endif
    const auto method = api100_native::Resolve(state, kSetGameColor, g_SetGameColor, host);
    engine_call::AsFunction<SetGameColor>(method)(engine_memory::AsObject(game), color, lerp, rate);
}

RepentogonColorModifierValue ComputeColor(lua_State* state, std::uintptr_t room) {
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (!g_TestBindings.compute) luaL_error(state, "Room color native binding is unavailable");
    host = engine_call::AddressOfFunction(g_TestBindings.compute);
#endif
    const auto method = api100_native::Resolve(state, kComputeRoomColor, g_ComputeRoomColor, host);
    return engine_call::AsFunction<ComputeRoomColor>(method)(engine_memory::AsObject(room));
}

int ColorModifierFirstArgument(lua_State* state) {
    if (lua_gettop(state) >= 1 && lua_istable(state, 1)) {
        lua_getglobal(state, "ColorModifier");
        const bool classCall = lua_istable(state, -1) && lua_rawequal(state, 1, -1);
        lua_pop(state, 1);
        if (classCall) {
            return 2;
        }
    }
    return 1;
}

} // namespace

RepentogonColorModifierValue* TryRepentogonColorModifierArgument(
    lua_State* state, int index) noexcept {
    void* value = luaL_testudata(
        state, index, kRepentogonColorModifierMetatable);
    if (value == nullptr ||
        lua_rawlen(state, index) != sizeof(RepentogonColorModifierValue)) {
        return nullptr;
    }
    return static_cast<RepentogonColorModifierValue*>(value);
}

RepentogonColorModifierValue* RequireRepentogonColorModifierArgument(
    lua_State* state, int index) {
    auto* value = TryRepentogonColorModifierArgument(state, index);
    if (value == nullptr) {
        luaL_argerror(state, index, "ColorModifier expected");
    }
    return value;
}

int RepentogonColorModifierIndex(lua_State* state) {
    auto* value = RequireRepentogonColorModifierArgument(state, 1);
    const char* field = luaL_checkstring(state, 2);
    for (const auto& candidate : kFields) {
        if (std::strcmp(candidate.name, field) != 0) {
            continue;
        }
        const auto* number = reinterpret_cast<const float*>(
            reinterpret_cast<const unsigned char*>(value) + candidate.offset);
        lua_pushnumber(state, *number);
        return 1;
    }
    lua_pushnil(state);
    return 1;
}

int RepentogonColorModifierNewIndex(lua_State* state) {
    auto* value = RequireRepentogonColorModifierArgument(state, 1);
    const char* field = luaL_checkstring(state, 2);
    for (const auto& candidate : kFields) {
        if (std::strcmp(candidate.name, field) != 0) {
            continue;
        }
        auto* number = reinterpret_cast<float*>(
            reinterpret_cast<unsigned char*>(value) + candidate.offset);
        *number = static_cast<float>(luaL_checknumber(state, 3));
        return 0;
    }
    return luaL_error(state, "ColorModifier has no writable field named %s", field);
}

int RepentogonColorModifierEqual(lua_State* state) {
    const auto* left = RequireRepentogonColorModifierArgument(state, 1);
    const auto* right = RequireRepentogonColorModifierArgument(state, 2);
    lua_pushboolean(
        state, left->r == right->r && left->g == right->g &&
                   left->b == right->b && left->a == right->a &&
                   left->brightness == right->brightness &&
                   left->contrast == right->contrast);
    return 1;
}

int RepentogonColorModifierAdd(lua_State* state) {
    const auto left = *RequireRepentogonColorModifierArgument(state, 1);
    const auto right = *RequireRepentogonColorModifierArgument(state, 2);
    PushColorModifierValue(state,
                           {left.r + right.r, left.g + right.g,
                            left.b + right.b, left.a + right.a,
                            left.brightness + right.brightness,
                            left.contrast + right.contrast});
    return 1;
}

int RepentogonColorModifierSubtract(lua_State* state) {
    const auto left = *RequireRepentogonColorModifierArgument(state, 1);
    const auto right = *RequireRepentogonColorModifierArgument(state, 2);
    PushColorModifierValue(state,
                           {left.r - right.r, left.g - right.g,
                            left.b - right.b, left.a - right.a,
                            left.brightness - right.brightness,
                            left.contrast - right.contrast});
    return 1;
}

int RepentogonColorModifierMultiply(lua_State* state) {
    if (lua_type(state, 1) == LUA_TNUMBER) {
        return luaL_error(
            state, "Cannot left multiply a ColorModifier with a number");
    }
    const auto value = *RequireRepentogonColorModifierArgument(state, 1);
    if (lua_type(state, 2) != LUA_TNUMBER) {
        return luaL_argerror(state, 2, "number expected");
    }
    const auto factor = static_cast<float>(lua_tonumber(state, 2));
    PushColorModifierValue(state,
                           {value.r * factor, value.g * factor,
                            value.b * factor, value.a * factor,
                            value.brightness * factor,
                            value.contrast * factor});
    return 1;
}

int RepentogonColorModifierDivide(lua_State* state) {
    if (lua_type(state, 1) == LUA_TNUMBER) {
        return luaL_error(
            state, "Cannot left divide a ColorModifier with a number");
    }
    const auto value = *RequireRepentogonColorModifierArgument(state, 1);
    if (lua_type(state, 2) != LUA_TNUMBER) {
        return luaL_argerror(state, 2, "number expected");
    }
    const auto divisor = static_cast<float>(lua_tonumber(state, 2));
    if (divisor == 0.0F) return luaL_error(state, "Divide by zero");
    PushColorModifierValue(state,
                           {value.r / divisor, value.g / divisor,
                            value.b / divisor, value.a / divisor,
                            value.brightness / divisor,
                            value.contrast / divisor});
    return 1;
}

int PushRepentogonColorModifierSnapshot(lua_State* state, std::uintptr_t owner,
                                       std::uintptr_t offset) {
    RepentogonColorModifierValue value{};
    if (!engine_memory::ReadField(owner, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "ColorModifier state is unavailable");
    }
    PushColorModifierValue(state, value);
    return 1;
}

// Game::SetColorModifier stores the current, target and absolute rate states at
// 0x35caec, 0x35ca74 and 0x35cac8 respectively.
int RepentogonGameGetCurrentColorModifier(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    return PushRepentogonColorModifierSnapshot(state, CurrentGame(state), 0x345e5c);
}

int RepentogonGameGetTargetColorModifier(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    return PushRepentogonColorModifierSnapshot(state, CurrentGame(state), 0x345e74);
}

int RepentogonGameGetLerpColorModifier(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    return PushRepentogonColorModifierSnapshot(state, CurrentGame(state), 0x345e8c);
}

int RepentogonGameSetColorModifier(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kGameMetatable);
    const auto* color = RequireRepentogonColorModifierArgument(state, 2);
    const bool lerp = OptionalTrue(state, 3);
    const auto rate = OptionalNumber(state, 4, kDefaultLerpRate);
    ApplyGameColor(state, CurrentGame(state), *color, lerp, rate);
    return 0;
}

int RepentogonRoomUpdateColorModifier(lua_State* state) {
    luaL_checkudata(state, 1, LuaRuntime::kRoomMetatable);
    const bool process = OptionalTrue(state, 2);
    const bool lerp = OptionalTrue(state, 3);
    const auto rate = OptionalNumber(state, 4, kDefaultLerpRate);
    const auto game = CurrentGame(state);
    const auto room = ResolveEngineReceiver(state, FieldReceipt::Room, 1);
    if (!room) return luaL_error(state, "Room is unavailable");

    RepentogonColorModifierValue color{};
    if (process) {
        color = ComputeColor(state, room);
    } else if (!engine_memory::ReadField(room, kRoomFxColor, &color,
                                         engine_memory::EngineMemoryReadable)) {
        return luaL_error(state, "Room FX color is unavailable");
    }
    ApplyGameColor(state, game, color, lerp, rate);
    return 0;
}

int CreateRepentogonColorModifierHandle(lua_State* state) {
    const int first = ColorModifierFirstArgument(state);
    const int argumentCount = lua_gettop(state) - (first - 1);
    if (argumentCount < 0 || argumentCount > 6) {
        return luaL_error(
            state,
            "ColorModifier accepts R, G, B, A, Brightness and Contrast");
    }
    const float r = OptionalNumber(state, first, 1.0F);
    const float g = OptionalNumber(state, first + 1, 1.0F);
    const float b = OptionalNumber(state, first + 2, 1.0F);
    const float a = OptionalNumber(state, first + 3, 0.0F);
    const float brightness = OptionalNumber(state, first + 4, 0.0F);
    const float contrast = OptionalNumber(state, first + 5, 1.0F);
    auto* value = static_cast<RepentogonColorModifierValue*>(
        lua_newuserdata(state, sizeof(RepentogonColorModifierValue)));
    value->r = r;
    value->g = g;
    value->b = b;
    value->a = a;
    value->brightness = brightness;
    value->contrast = contrast;
    luaL_getmetatable(state, kRepentogonColorModifierMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

namespace {

int CreateColorParamsHandle(lua_State* state) {
    const int first = ColorParamsFirstArgument(state);
    const int argumentCount = lua_gettop(state) - (first - 1);
    // The pinned implementation accepts the five-argument source spelling;
    // the public REPENTOGON contract documents the clearer six-argument form.
    // Both set the same value, with the short form making lifespan=duration.
    if (argumentCount != 5 && argumentCount != 6) {
        return luaL_error(
            state,
            "ColorParams accepts color, priority, duration, optional lifespan, fadeout and shared");
    }
    const auto* color = RequireColorArgument(state, first);
    const auto priority = RequiredInteger32(state, first + 1);
    const auto duration = RequiredInteger32(state, first + 2);
    const bool hasLifespan = argumentCount == 6;
    const auto lifespan = hasLifespan
                              ? RequiredInteger32(state, first + 3)
                              : duration;
    const bool fadeout =
        RequiredBoolean(state, first + (hasLifespan ? 4 : 3));
    const bool shared =
        RequiredBoolean(state, first + (hasLifespan ? 5 : 4));

    auto* value = static_cast<RepentogonColorParamsValue*>(
        lua_newuserdata(state, sizeof(RepentogonColorParamsValue)));
    value->color = *color;
    value->priority = priority;
    value->duration = duration;
    value->lifespan = lifespan;
    value->fadeout = fadeout;
    value->shared = shared;
    luaL_getmetatable(state, kRepentogonColorParamsMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

int ColorParamsGetColor(lua_State* state) {
    const auto* value = RequireColorParamsArgument(state, 1);
    auto* color = static_cast<LuaRuntime::ColorHandle*>(
        lua_newuserdata(state, sizeof(LuaRuntime::ColorHandle)));
    *color = value->color;
    luaL_getmetatable(state, LuaRuntime::kColorMetatable);
    lua_setmetatable(state, -2);
    return 1;
}

int ColorParamsSetColor(lua_State* state) {
    auto* value = RequireColorParamsArgument(state, 1);
    value->color = *RequireColorArgument(state, 2);
    return 0;
}

int ColorParamsGetPriority(lua_State* state) {
    lua_pushinteger(state, RequireColorParamsArgument(state, 1)->priority);
    return 1;
}

int ColorParamsSetPriority(lua_State* state) {
    RequireColorParamsArgument(state, 1)->priority =
        RequiredInteger32(state, 2);
    return 0;
}

int ColorParamsGetDuration(lua_State* state) {
    lua_pushinteger(state, RequireColorParamsArgument(state, 1)->duration);
    return 1;
}

int ColorParamsSetDuration(lua_State* state) {
    RequireColorParamsArgument(state, 1)->duration =
        RequiredInteger32(state, 2);
    return 0;
}

int ColorParamsGetLifespan(lua_State* state) {
    lua_pushinteger(state, RequireColorParamsArgument(state, 1)->lifespan);
    return 1;
}

int ColorParamsSetLifespan(lua_State* state) {
    RequireColorParamsArgument(state, 1)->lifespan =
        RequiredInteger32(state, 2);
    return 0;
}

int ColorParamsGetFadeout(lua_State* state) {
    lua_pushboolean(state, RequireColorParamsArgument(state, 1)->fadeout);
    return 1;
}

int ColorParamsSetFadeout(lua_State* state) {
    RequireColorParamsArgument(state, 1)->fadeout =
        RequiredBoolean(state, 2);
    return 0;
}

int ColorParamsGetShared(lua_State* state) {
    lua_pushboolean(state, RequireColorParamsArgument(state, 1)->shared);
    return 1;
}

int ColorParamsSetShared(lua_State* state) {
    RequireColorParamsArgument(state, 1)->shared = RequiredBoolean(state, 2);
    return 0;
}

}  // namespace

int RegisterRepentogonColorModifierApi(lua_State* state) {
    if (state == nullptr) {
        return 0;
    }
    const bool created =
        luaL_newmetatable(state, kRepentogonColorModifierMetatable) != 0;
    const int metatable = lua_gettop(state);
    if (created) {
        lua_pushliteral(state, "ColorModifier");
        lua_setfield(state, metatable, "__name");
        lua_pushliteral(state, "ColorModifier");
        lua_setfield(state, metatable, "__type");
        lua_pushcfunction(state, RepentogonColorModifierIndex);
        lua_setfield(state, metatable, "__index");
        lua_pushcfunction(state, RepentogonColorModifierNewIndex);
        lua_setfield(state, metatable, "__newindex");
        lua_pushvalue(state, metatable);
        lua_setfield(state, metatable, "__class");
    }
    SetHandler(state, metatable, "__eq", RepentogonColorModifierEqual);
    SetHandler(state, metatable, "__add", RepentogonColorModifierAdd);
    SetHandler(state, metatable, "__sub", RepentogonColorModifierSubtract);
    SetHandler(state, metatable, "__mul", RepentogonColorModifierMultiply);
    SetHandler(state, metatable, "__div", RepentogonColorModifierDivide);
    static_cast<void>(AttachRepentogonOwnerMethods(state, "ColorModifier"));
    lua_pop(state, 1);

    lua_getglobal(state, "ColorModifier");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_newtable(state);
        lua_pushcfunction(state, CreateRepentogonColorModifierHandle);
        lua_setfield(state, -2, "__call");
        luaL_getmetatable(state, kRepentogonColorModifierMetatable);
        lua_setfield(state, -2, "__class");
        lua_setmetatable(state, -2);
        lua_setglobal(state, "ColorModifier");
    } else {
        lua_pop(state, 1);
    }
    return 0;
}

namespace {

int RegisterColorParams(lua_State* state) {
    const bool created =
        luaL_newmetatable(state, kRepentogonColorParamsMetatable) != 0;
    const int metatable = lua_gettop(state);
    if (created) {
        lua_pushliteral(state, "ColorParams");
        lua_setfield(state, metatable, "__name");
        lua_pushliteral(state, "ColorParams");
        lua_setfield(state, metatable, "__type");
        lua_pushvalue(state, metatable);
        lua_setfield(state, metatable, "__class");
    }

    lua_getfield(state, metatable, "__index");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_pushvalue(state, -1);
        lua_setfield(state, metatable, "__index");
    }
    const int methods = lua_gettop(state);
    SetHandler(state, methods, "GetColor", ColorParamsGetColor);
    SetHandler(state, methods, "SetColor", ColorParamsSetColor);
    SetHandler(state, methods, "GetPriority", ColorParamsGetPriority);
    SetHandler(state, methods, "SetPriority", ColorParamsSetPriority);
    SetHandler(state, methods, "GetDuration", ColorParamsGetDuration);
    SetHandler(state, methods, "SetDuration", ColorParamsSetDuration);
    SetHandler(state, methods, "GetLifespan", ColorParamsGetLifespan);
    SetHandler(state, methods, "SetLifespan", ColorParamsSetLifespan);
    SetHandler(state, methods, "GetFadeout", ColorParamsGetFadeout);
    SetHandler(state, methods, "SetFadeout", ColorParamsSetFadeout);
    SetHandler(state, methods, "GetShared", ColorParamsGetShared);
    SetHandler(state, methods, "SetShared", ColorParamsSetShared);
    static_cast<void>(AttachRepentogonOwnerMethods(state, "ColorParams"));
    lua_pop(state, 2);

    lua_getglobal(state, "ColorParams");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        lua_newtable(state);
        lua_newtable(state);
        lua_pushcfunction(state, CreateColorParamsHandle);
        lua_setfield(state, -2, "__call");
        luaL_getmetatable(state, kRepentogonColorParamsMetatable);
        lua_setfield(state, -2, "__class");
        lua_setmetatable(state, -2);
        lua_setglobal(state, "ColorParams");
    } else {
        lua_pop(state, 1);
    }
    return 0;
}

int RegisterColorQueries(lua_State* state) {
    luaL_getmetatable(state, LuaRuntime::kColorMetatable);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        return luaL_error(state, "Color metatable is unavailable");
    }
    lua_getfield(state, -1, "__methods");
    if (!lua_istable(state, -1)) {
        lua_pop(state, 2);
        return luaL_error(state, "Color method table is unavailable");
    }
    SetHandler(state, -1, "GetTint", ColorGetTint);
    SetHandler(state, -1, "GetColorize", ColorGetColorize);
    SetHandler(state, -1, "GetOffset", ColorGetOffset);
    static_cast<void>(AttachRepentogonOwnerMethods(state, "Color"));
    lua_pop(state, 2);
    return 0;
}

}  // namespace

int RegisterRepentogonColorApi(lua_State* state) {
    if (state == nullptr) return 0;
    if (RegisterRepentogonColorModifierApi(state) != 0) return LUA_ERRRUN;
    if (RegisterColorParams(state) != 0) return LUA_ERRRUN;
    return RegisterColorQueries(state);
}

namespace {

int Initialize(lua_State* state) {
    return RegisterRepentogonColorApi(state);
}

constexpr RepentogonApiBinding kColorApis[] = {
    {{0x0E02F050, ApiDomain::Isaac, "Color", "GetTint",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorGetTint},
    {{0x0E02F051, ApiDomain::Isaac, "Color", "GetColorize",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorGetColorize},
    {{0x0E02F052, ApiDomain::Isaac, "Color", "GetOffset",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorGetOffset},
    {{0x0E02F060, ApiDomain::Isaac, "ColorModifier", "__eq",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonColorModifierEqual},
    {{0x0E02F061, ApiDomain::Isaac, "ColorModifier", "__add",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonColorModifierAdd},
    {{0x0E02F062, ApiDomain::Isaac, "ColorModifier", "__sub",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonColorModifierSubtract},
    {{0x0E02F063, ApiDomain::Isaac, "ColorModifier", "__mul",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonColorModifierMultiply},
    {{0x0E02F064, ApiDomain::Isaac, "ColorModifier", "__div",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &RepentogonColorModifierDivide},
    {{0x0E02F070, ApiDomain::Isaac, "ColorParams", "GetColor",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsGetColor},
    {{0x0E02F071, ApiDomain::Isaac, "ColorParams", "SetColor",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsSetColor},
    {{0x0E02F072, ApiDomain::Isaac, "ColorParams", "GetPriority",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsGetPriority},
    {{0x0E02F073, ApiDomain::Isaac, "ColorParams", "SetPriority",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsSetPriority},
    {{0x0E02F074, ApiDomain::Isaac, "ColorParams", "GetDuration",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsGetDuration},
    {{0x0E02F075, ApiDomain::Isaac, "ColorParams", "SetDuration",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsSetDuration},
    {{0x0E02F076, ApiDomain::Isaac, "ColorParams", "GetLifespan",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsGetLifespan},
    {{0x0E02F077, ApiDomain::Isaac, "ColorParams", "SetLifespan",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsSetLifespan},
    {{0x0E02F078, ApiDomain::Isaac, "ColorParams", "GetFadeout",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsGetFadeout},
    {{0x0E02F079, ApiDomain::Isaac, "ColorParams", "SetFadeout",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsSetFadeout},
    {{0x0E02F07A, ApiDomain::Isaac, "ColorParams", "GetShared",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsGetShared},
    {{0x0E02F07B, ApiDomain::Isaac, "ColorParams", "SetShared",
      {}, 0, ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
     &ColorParamsSetShared},
};

static_assert(sizeof(kColorApis) / sizeof(kColorApis[0]) == 20);

}  // namespace

constinit const RepentogonBatch kRepentogonColorBatch{
    "color-values",
    kColorApis,
    sizeof(kColorApis) / sizeof(kColorApis[0]),
    nullptr,
    0,
    nullptr,
    0,
    &Initialize,
    nullptr,
    nullptr,
};

const RepentogonBatch& ColorBatch() noexcept { return kRepentogonColorBatch; }

#if !defined(__SWITCH__)
void SetRepentogonColorModifierNativeTestBindings(
    RepentogonColorModifierNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    g_SetGameColor = {};
    g_ComputeRoomColor = {};
}
#endif

} // namespace isaac::runtime
