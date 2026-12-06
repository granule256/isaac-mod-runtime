#include "interfaces/lua/repentogon_entity_bomb_api.hpp"

#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api_descriptor.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_console_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/sprite_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

constexpr char kOwner[] = "EntityBomb";
constexpr ApiVersion kVersion{1, 0};

// Pinned Switch layout, recovered from Entity_Bomb::Init @ 0x7AE98,
// Update @ 0x7B21C, SetScale @ 0x7EACC, load_costumes @ 0x7DD8C, and the
// constructor @ 0x7AD38. The upstream REPENTOGON source supplies the names:
// the native order is fallSpeed, fallAcceleration, rocketAngle, rocketSpeed,
// scale, then the costume state and five inline ANM2 objects.
constexpr std::uintptr_t kExplosionCountdownOffset = 0x400;
constexpr std::uintptr_t kFallSpeedOffset = 0x40c;
constexpr std::uintptr_t kFallAccelerationOffset = 0x410;
constexpr std::uintptr_t kRocketAngleOffset = 0x418;
constexpr std::uintptr_t kRocketSpeedOffset = 0x41c;
constexpr std::uintptr_t kScaleOffset = 0x424;
constexpr std::uintptr_t kPrismTouchedOffset = 0x454;
constexpr std::uintptr_t kLoadCostumesOffset = 0x457;
constexpr std::uintptr_t kCostumeSpriteOffset = 0x458;
constexpr std::size_t kCostumeSpriteStride = kSpriteObjectSize;
constexpr std::size_t kCostumeSpriteCount = 5;
constexpr std::uintptr_t kHitListOffset = 0xb10;
constexpr std::size_t kHitListVectorSize = 3 * sizeof(std::uintptr_t);
constexpr std::size_t kBombReadSize = kHitListOffset + kHitListVectorSize;

static_assert(kCostumeSpriteStride == 0x158);
static_assert(kCostumeSpriteOffset + (kCostumeSpriteCount - 1) *
                                           kCostumeSpriteStride +
                  kSpriteObjectSize ==
              kHitListOffset);

constexpr std::array<std::uint8_t, 16> kInitGuard = {
    0xFD, 0x7B, 0xBE, 0xA9, 0xF3, 0x0B, 0x00, 0xF9,
    0xFD, 0x03, 0x00, 0x91, 0xF3, 0x03, 0x00, 0xAA,
};
constexpr std::uintptr_t kInitOffset = 0x7AE98;
constexpr std::array<std::uint8_t, 16> kLoadCostumesGuard = {
    0xE8, 0x0F, 0x19, 0xFC, 0xFD, 0x7B, 0x01, 0xA9,
    0xFD, 0x43, 0x00, 0x91, 0xFC, 0x6F, 0x02, 0xA9,
};
constexpr std::uintptr_t kLoadCostumesOffsetCode = 0x7DD8C;
constexpr std::array<std::uint8_t, 16> kSetScaleGuard = {
    0x28, 0x00, 0x80, 0x52, 0x00, 0x24, 0x04, 0xBD,
    0x08, 0x5C, 0x11, 0x39, 0xC0, 0x03, 0x5F, 0xD6,
};
constexpr std::uintptr_t kSetScaleOffset = 0x7EACC;
struct LayoutCache {
    std::uintptr_t base{};
    bool valid{};
};
LayoutCache g_LayoutCache{};

std::atomic<bool> g_HeightWarningPrinted{false};
std::atomic<bool> g_FallingSpeedWarningPrinted{false};

#if !defined(__SWITCH__)
RepentogonEntityBombApiNativeTestBindings g_TestBindings{};
#endif

struct FunctionRow {
    const char* name;
    lua_CFunction function;
};

template <typename T>
T Read(lua_State* state, std::uintptr_t bomb, std::uintptr_t offset) {
    T value{};
    if (!engine_memory::ReadField(bomb, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "EntityBomb value is unavailable");
    }
    return value;
}

template <typename T>
void Write(lua_State* state, std::uintptr_t bomb, std::uintptr_t offset,
           const T& value) {
    if (!engine_memory::WriteField(bomb, offset, value,
                                   engine_memory::EngineMemoryWritable)) {
        luaL_error(state, "EntityBomb value is unavailable");
    }
}

bool GuardMatches(std::uintptr_t base, std::uintptr_t offset,
                  const std::array<std::uint8_t, 16>& expected) noexcept {
    std::array<std::uint8_t, 16> actual{};
    return engine_memory::ReadField(base, offset, &actual,
                                    engine_memory::EngineMemoryReadable) &&
           actual == expected;
}

void RequireLayout(lua_State* state) {
    const auto base = LuaRuntime::EngineModuleBase();
    if (base != 0 && g_LayoutCache.base == base && g_LayoutCache.valid) return;
    // Keep layout checks at unmodified entries. The callback installer
    // separately verifies the Update and Render entries before hooking them.
    if (base == 0 || !GuardMatches(base, kInitOffset, kInitGuard) ||
        !GuardMatches(base, kLoadCostumesOffsetCode, kLoadCostumesGuard) ||
        !GuardMatches(base, kSetScaleOffset, kSetScaleGuard)) {
        g_LayoutCache = {};
        luaL_error(state, "EntityBomb layout guard mismatch");
    }
    g_LayoutCache = {base, true};
}

std::uintptr_t BombAddress(lua_State* state) {
    static_cast<void>(luaL_checkudata(state, 1, LuaRuntime::kEntityBombMetatable));
    RequireLayout(state);
    const auto bomb = EntityPointerArgument(state, 1);
    const auto base = LuaRuntime::EngineModuleBase();
    std::uintptr_t vtable{};
    std::uint32_t type{};
    if (bomb == 0 || base == 0 ||
        !engine_memory::ReadField(bomb, 0, &vtable,
                                  engine_memory::EngineMemoryReadable) ||
        !engine_memory::ReadField(bomb, kEntityTypeOffset, &type,
                                  engine_memory::EngineMemoryReadable) ||
        vtable != base + kEntityBombVtableOffset || type != kEntityTypeBomb ||
        !engine_memory::EngineMemoryReadable(bomb, kBombReadSize)) {
        luaL_error(state, "EntityBomb receiver is no longer available");
    }
    return bomb;
}

void AddFunctionIfMissing(lua_State* state, int methods, const char* name,
                          lua_CFunction function) {
    methods = lua_absindex(state, methods);
    lua_getfield(state, methods, name);
    const bool exists = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (exists) return;
    lua_pushcfunction(state, function);
    lua_setfield(state, methods, name);
}

bool RequiredBoolean(lua_State* state, int index) {
    luaL_checktype(state, index, LUA_TBOOLEAN);
    return lua_toboolean(state, index) != 0;
}

bool OptionalTrue(lua_State* state, int index) {
    if (lua_isnoneornil(state, index)) return true;
    return RequiredBoolean(state, index);
}

void EmitWarning(const char* text, std::size_t length) {
#if !defined(__SWITCH__)
    if (g_TestBindings.warning != nullptr) {
        g_TestBindings.warning(text, length);
    }
#else
    static_cast<void>(PrintRepentogonConsoleWarning(text, length));
#endif
}

void HeightWarning() {
    if (g_HeightWarningPrinted.exchange(true, std::memory_order_relaxed)) return;
    constexpr char kMessage[] =
        "[WARN] EntityBomb:Get/SetHeight is deprecated - It was mislabeled and "
        "actually accesses the FallSpeed. For bomb \"height\", use "
        "`PositionOffset.Y`. For falling speed, use EntityBomb:Get/SetFallSpeed.\n";
    EmitWarning(kMessage, sizeof(kMessage) - 1);
}

void FallingSpeedWarning() {
    if (g_FallingSpeedWarningPrinted.exchange(true,
                                              std::memory_order_relaxed)) {
        return;
    }
    constexpr char kMessage[] =
        "[WARN] EntityBomb:Get/SetFallingSpeed is deprecated - It was mislabeled "
        "and actually accesses the FallAcceleration. Please use "
        "EntityBomb:Get/SetFallSpeed or EntityBomb:Get/SetFallAcceleration "
        "instead.\n";
    EmitWarning(kMessage, sizeof(kMessage) - 1);
}

int GetCostumeLayerSprite(lua_State* state) {
    const auto bomb = BombAddress(state);
    const auto requested = luaL_checkinteger(state, 2);
    const int index = static_cast<int>(requested);
    if (index < 0 || index >= static_cast<int>(kCostumeSpriteCount)) {
        return luaL_error(state,
                          "Invalid index %d, value must be between 0 and 4",
                          index);
    }
    const auto sprite = bomb + kCostumeSpriteOffset +
                        static_cast<std::size_t>(index) *
                            kCostumeSpriteStride;
    if (!engine_memory::EngineMemoryReadable(sprite, kSpriteObjectSize)) {
        return luaL_error(state, "EntityBomb costume Sprite is unavailable");
    }
    return PushEngineConfigSpriteHandle(state, engine_memory::AsObject(sprite));
}

int GetExplosionCountdown(lua_State* state) {
    lua_pushinteger(state, Read<std::int32_t>(
                              state, BombAddress(state),
                              kExplosionCountdownOffset));
    return 1;
}

int GetFallAcceleration(lua_State* state) {
    lua_pushnumber(state, Read<float>(state, BombAddress(state),
                                      kFallAccelerationOffset));
    return 1;
}

int GetFallingSpeed(lua_State* state) {
    const auto bomb = BombAddress(state);
    FallingSpeedWarning();
    lua_pushnumber(state, Read<float>(state, bomb, kFallAccelerationOffset));
    return 1;
}

int GetFallSpeed(lua_State* state) {
    lua_pushnumber(state,
                   Read<float>(state, BombAddress(state), kFallSpeedOffset));
    return 1;
}

int GetHeight(lua_State* state) {
    const auto bomb = BombAddress(state);
    HeightWarning();
    lua_pushnumber(state, Read<float>(state, bomb, kFallSpeedOffset));
    return 1;
}

int GetHitList(lua_State* state) {
    const auto bomb = BombAddress(state);
    const auto begin = Read<std::uintptr_t>(state, bomb, kHitListOffset);
    const auto end = Read<std::uintptr_t>(state, bomb, kHitListOffset + 8);
    const auto capacity = Read<std::uintptr_t>(state, bomb, kHitListOffset + 16);
    if (begin == 0) {
        if (end != 0 || capacity != 0) {
            return luaL_error(state, "EntityBomb hit list is unavailable");
        }
        lua_newtable(state);
        return 1;
    }
    if (end < begin || capacity < end ||
        (end - begin) % sizeof(std::uint32_t) != 0) {
        return luaL_error(state, "EntityBomb hit list is unavailable");
    }
    const auto bytes = static_cast<std::size_t>(end - begin);
    const auto count = bytes / sizeof(std::uint32_t);
    if (count == 0) {
        lua_newtable(state);
        return 1;
    }
    if (count > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        !engine_memory::EngineMemoryReadable(begin, bytes)) {
        return luaL_error(state, "EntityBomb hit list is unavailable");
    }
    lua_createtable(state, static_cast<int>(count), 0);
    for (std::size_t index = 0; index < count; ++index) {
        std::uint32_t unsignedValue{};
        if (!engine_memory::ReadField(begin, index * sizeof(unsignedValue),
                                      &unsignedValue,
                                      engine_memory::EngineMemoryReadable)) {
            lua_pop(state, 1);
            return luaL_error(state, "EntityBomb hit list is unavailable");
        }
        std::int32_t value{};
        std::memcpy(&value, &unsignedValue, sizeof(value));
        lua_pushinteger(state, static_cast<lua_Integer>(value));
        lua_rawseti(state, -2, static_cast<lua_Integer>(index + 1));
    }
    return 1;
}

int GetRocketAngle(lua_State* state) {
    lua_pushnumber(state,
                   Read<float>(state, BombAddress(state), kRocketAngleOffset));
    return 1;
}

int GetRocketSpeed(lua_State* state) {
    lua_pushnumber(state,
                   Read<float>(state, BombAddress(state), kRocketSpeedOffset));
    return 1;
}

int GetScale(lua_State* state) {
    lua_pushnumber(state, Read<float>(state, BombAddress(state), kScaleOffset));
    return 1;
}

int IsLoadingCostumes(lua_State* state) {
    lua_pushboolean(state,
                    Read<std::uint8_t>(state, BombAddress(state),
                                       kLoadCostumesOffset) != 0);
    return 1;
}

int IsPrismTouched(lua_State* state) {
    lua_pushboolean(state,
                    Read<std::uint8_t>(state, BombAddress(state),
                                       kPrismTouchedOffset) != 0);
    return 1;
}

int SetFallAcceleration(lua_State* state) {
    Write(state, BombAddress(state), kFallAccelerationOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetFallingSpeed(lua_State* state) {
    const auto bomb = BombAddress(state);
    FallingSpeedWarning();
    Write(state, bomb, kFallAccelerationOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetFallSpeed(lua_State* state) {
    Write(state, BombAddress(state), kFallSpeedOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetHeight(lua_State* state) {
    const auto bomb = BombAddress(state);
    HeightWarning();
    Write(state, bomb, kFallSpeedOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetLoadCostumes(lua_State* state) {
    Write(state, BombAddress(state), kLoadCostumesOffset,
          static_cast<std::uint8_t>(OptionalTrue(state, 2)));
    return 0;
}

int SetPrismTouched(lua_State* state) {
    Write(state, BombAddress(state), kPrismTouchedOffset,
          static_cast<std::uint8_t>(RequiredBoolean(state, 2)));
    return 0;
}

int SetRocketAngle(lua_State* state) {
    Write(state, BombAddress(state), kRocketAngleOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetRocketSpeed(lua_State* state) {
    Write(state, BombAddress(state), kRocketSpeedOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetScale(lua_State* state) {
    Write(state, BombAddress(state), kScaleOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

constexpr FunctionRow kFunctions[] = {
    {"GetCostumeLayerSprite", GetCostumeLayerSprite},
    {"GetExplosionCountdown", GetExplosionCountdown},
    {"GetFallAcceleration", GetFallAcceleration},
    {"GetFallingSpeed", GetFallingSpeed},
    {"GetFallSpeed", GetFallSpeed},
    {"GetHeight", GetHeight},
    {"GetHitList", GetHitList},
    {"GetRocketAngle", GetRocketAngle},
    {"GetRocketSpeed", GetRocketSpeed},
    {"GetScale", GetScale},
    {"IsLoadingCostumes", IsLoadingCostumes},
    {"IsPrismTouched", IsPrismTouched},
    {"SetFallAcceleration", SetFallAcceleration},
    {"SetFallingSpeed", SetFallingSpeed},
    {"SetFallSpeed", SetFallSpeed},
    {"SetHeight", SetHeight},
    {"SetLoadCostumes", SetLoadCostumes},
    {"SetPrismTouched", SetPrismTouched},
    {"SetRocketAngle", SetRocketAngle},
    {"SetRocketSpeed", SetRocketSpeed},
    {"SetScale", SetScale},
};

constexpr RepentogonApiBinding MakeApi(std::uint32_t id, const char* name,
                                       lua_CFunction handler) {
    return {{id, ApiDomain::Isaac, kOwner, name, kVersion, 0,
             ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
            handler, nullptr, nullptr, false};
}

constexpr RepentogonApiBinding kApis[] = {
    MakeApi(0x0E034000, "GetCostumeLayerSprite", GetCostumeLayerSprite),
    MakeApi(0x0E034001, "GetExplosionCountdown", GetExplosionCountdown),
    MakeApi(0x0E034002, "GetFallAcceleration", GetFallAcceleration),
    MakeApi(0x0E034003, "GetFallingSpeed", GetFallingSpeed),
    MakeApi(0x0E034004, "GetFallSpeed", GetFallSpeed),
    MakeApi(0x0E034005, "GetHeight", GetHeight),
    MakeApi(0x0E034006, "GetHitList", GetHitList),
    MakeApi(0x0E034007, "GetRocketAngle", GetRocketAngle),
    MakeApi(0x0E034008, "GetRocketSpeed", GetRocketSpeed),
    MakeApi(0x0E034009, "GetScale", GetScale),
    MakeApi(0x0E03400A, "IsLoadingCostumes", IsLoadingCostumes),
    MakeApi(0x0E03400B, "IsPrismTouched", IsPrismTouched),
    MakeApi(0x0E03400C, "SetFallAcceleration", SetFallAcceleration),
    MakeApi(0x0E03400D, "SetFallingSpeed", SetFallingSpeed),
    MakeApi(0x0E03400E, "SetFallSpeed", SetFallSpeed),
    MakeApi(0x0E03400F, "SetHeight", SetHeight),
    MakeApi(0x0E034010, "SetLoadCostumes", SetLoadCostumes),
    MakeApi(0x0E034011, "SetPrismTouched", SetPrismTouched),
    MakeApi(0x0E034012, "SetRocketAngle", SetRocketAngle),
    MakeApi(0x0E034013, "SetRocketSpeed", SetRocketSpeed),
    MakeApi(0x0E034014, "SetScale", SetScale),
};

static_assert(std::size(kFunctions) == std::size(kApis));

int Initialize(lua_State* state) {
    if (state == nullptr) return 0;
    luaL_getmetatable(state, LuaRuntime::kEntityBombMetatable);
    if (!lua_istable(state, -1)) {
        return luaL_error(state, "EntityBomb metatable is unavailable");
    }
    lua_getfield(state, -1, "__methods");
    if (!lua_istable(state, -1)) {
        return luaL_error(state, "EntityBomb method table is unavailable");
    }
    const int methods = lua_absindex(state, -1);
    if (AttachRepentogonOwnerMethods(state, kOwner) == 0) {
        for (const auto& function : kFunctions) {
            AddFunctionIfMissing(state, methods, function.name,
                                 function.function);
        }
    }
    lua_pop(state, 2);
    return 0;
}

void Reset() noexcept { g_LayoutCache = {}; }

} // namespace

int RegisterRepentogonEntityBombApi(lua_State* state) { return Initialize(state); }

constinit const RepentogonBatch kRepentogonEntityBombBatch{
    .name = "entity-bomb",
    .apis = kApis,
    .apiCount = std::size(kApis),
    .initialize = RegisterRepentogonEntityBombApi,
    .reset = Reset,
};

#if !defined(__SWITCH__)
void SetRepentogonEntityBombApiNativeTestBindings(
    RepentogonEntityBombApiNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    Reset();
}
#endif

} // namespace isaac::runtime
