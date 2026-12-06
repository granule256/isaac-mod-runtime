#include "interfaces/lua/repentogon_weapon_methods_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/api_descriptor.hpp"
#include "interfaces/lua/entity_lifetime.hpp"
#include "interfaces/lua/isaac_api.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/vector_api.hpp"
#include "lua_object_handles.hpp"
#include "lua_runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>

extern "C" {
#include <lauxlib.h>
}

namespace isaac::runtime {
namespace {

constexpr char kOwner[] = "Weapon";
constexpr char kWeaponMetatable[] = "IsaacRuntime.Weapon";
constexpr ApiVersion kVersion{1, 0};

// EntityPlayer::GetWeapon stores five Weapon pointers starting at +0x1758.
// The object itself is laid out by Weapon::Init @ 0x4a78cc, Weapon::Reset @
// 0x4a788c, and Weapon::Update @ 0x4a790c. GetOwner @ 0x4a76b8 proves +0x08;
// GetChargeBarAmount @ 0x4a89f4 reads charge from +0x20. The remaining scalar
// offsets follow Update/Reset and are the Switch equivalents of Weapon.zhl.
constexpr std::uintptr_t kWeaponSlotBase = 0x1758;
constexpr std::size_t kWeaponSlotCount = 5;
constexpr std::uintptr_t kOwnerOffset = 0x08;
constexpr std::uintptr_t kFireDelayOffset = 0x18;
constexpr std::uintptr_t kMaxFireDelayOffset = 0x1c;
constexpr std::uintptr_t kChargeOffset = 0x20;
constexpr std::uintptr_t kDirectionOffset = 0x28;
constexpr std::uintptr_t kModifiersOffset = 0x3c;
constexpr std::uintptr_t kNumFiredOffset = 0x40;
constexpr std::size_t kWeaponReadSize = 0x44;

// The object vptr is the address point at Weapon vtable symbol +0x10. The
// sixth and eleventh virtual entries are GetMaxCharge and GetMainEntity.
constexpr std::uintptr_t kGetMaxChargeSlot = 0x38;
constexpr std::uintptr_t kGetMainEntitySlot = 0x58;
#if defined(__SWITCH__)
constexpr std::uintptr_t kEngineImageSpan = 0xAB1000;
#endif

constexpr std::uint8_t kIsAxisAlignedGuard[] = {
    0xfd, 0x7b, 0xbe, 0xa9, 0xf3, 0x0b, 0x00, 0xf9,
    0xfd, 0x03, 0x00, 0x91, 0x13, 0x04, 0x40, 0xf9,
};
constexpr api100_native::Entry kIsAxisAligned{0x4a771c,
                                               kIsAxisAlignedGuard};
api100_native::Cache g_IsAxisAlignedCache{};

constexpr std::uint8_t kPlayItemAnimGuard[] = {
    0xff, 0x43, 0x03, 0xd1, 0xe8, 0x4b, 0x00, 0xfd,
    0xfd, 0x7b, 0x0a, 0xa9, 0xfd, 0x83, 0x02, 0x91,
};
constexpr api100_native::Entry kPlayItemAnim{0x4a8b18, kPlayItemAnimGuard};
api100_native::Cache g_PlayItemAnimCache{};

constexpr std::uint8_t kClearItemAnimGuard[] = {
    0xfd, 0x7b, 0xbe, 0xa9, 0xf3, 0x0b, 0x00, 0xf9,
    0xfd, 0x03, 0x00, 0x91, 0x13, 0x04, 0x40, 0xf9,
};
constexpr api100_native::Entry kClearItemAnim{0x4a9554,
                                              kClearItemAnimGuard};
api100_native::Cache g_ClearItemAnimCache{};

constexpr std::uint8_t kIsItemAnimFinishedGuard[] = {
    0xff, 0x03, 0x01, 0xd1, 0xfd, 0x7b, 0x02, 0xa9,
    0xfd, 0x83, 0x00, 0x91, 0xf3, 0x1b, 0x00, 0xf9,
};
constexpr api100_native::Entry kIsItemAnimFinished{0x4a95c8,
                                                    kIsItemAnimFinishedGuard};
api100_native::Cache g_IsItemAnimFinishedCache{};

constexpr std::uint8_t kSetHeadLockTimeGuard[] = {
    0x08, 0x04, 0x40, 0xf9, 0x08, 0x02, 0x00, 0xb4,
    0x0a, 0x39, 0x40, 0xb9, 0x5f, 0x0d, 0x00, 0x71,
};
constexpr api100_native::Entry kSetHeadLockTime{0x4a99dc,
                                                 kSetHeadLockTimeGuard};
api100_native::Cache g_SetHeadLockTimeCache{};

using Vec = LuaRuntime::VectorHandle;
using IsAxisAligned = bool (*)(void*);
using PlayItemAnim = void (*)(void*, std::uint32_t, int, const Vec&, float);
using ClearItemAnim = void (*)(void*, std::uint32_t);
using IsItemAnimFinished = bool (*)(void*, std::uint32_t);
using SetHeadLockTime = void (*)(void*, int);
using GetMaxCharge = float (*)(const void*);
using GetMainEntity = void* (*)(void*);

// This mirrors the current ordinary Weapon userdata. It is intentionally kept
// private: the handle identity is its player lifetime token plus live slot,
// while the native Weapon pointer is always re-read from that player slot.
struct WeaponRef {
    LuaRuntime::EntityLifetimeToken* lifetime;
    std::uintptr_t player;
    std::uintptr_t pointer;
    std::uintptr_t base;
    unsigned slot;
};

static_assert(offsetof(WeaponRef, slot) == 4 * sizeof(std::uintptr_t));
static_assert(sizeof(WeaponRef) == 5 * sizeof(std::uintptr_t));

#if !defined(__SWITCH__)
RepentogonWeaponMethodsNativeTestBindings g_TestBindings{};
#endif

struct FunctionRow {
    const char* name;
    lua_CFunction function;
};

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

std::uint32_t UInt32(lua_State* state, int index) {
    return static_cast<std::uint32_t>(luaL_checkinteger(state, index));
}

std::int32_t Int32(lua_State* state, int index) {
    const auto bits = static_cast<std::uint32_t>(luaL_checkinteger(state, index));
    std::int32_t value{};
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::uintptr_t WeaponAddress(lua_State* state) {
    void* data = luaL_checkudata(state, 1, kWeaponMetatable);
    if (lua_rawlen(state, 1) != sizeof(WeaponRef)) {
        luaL_error(state, "Weapon reference is no longer available");
    }
    const auto* ref = static_cast<const WeaponRef*>(data);
    const auto base = LuaRuntime::EngineModuleBase();
    if (ref->slot >= kWeaponSlotCount || base == 0 || ref->base != base ||
        ref->lifetime == nullptr || !EntityLifetimeAlive(ref->lifetime)) {
        luaL_error(state, "Weapon reference is no longer available");
    }
    std::uintptr_t current{};
    if (!engine_memory::ReadField(
            ref->player, kWeaponSlotBase + ref->slot * sizeof(std::uintptr_t),
            &current, engine_memory::EngineMemoryReadable) ||
        current == 0 || current != ref->pointer ||
        !engine_memory::EngineMemoryReadable(current, kWeaponReadSize)) {
        luaL_error(state, "Weapon reference is no longer available");
    }
    return current;
}

template <typename T>
T Read(lua_State* state, std::uintptr_t weapon, std::uintptr_t offset) {
    T value{};
    if (!engine_memory::ReadField(weapon, offset, &value,
                                  engine_memory::EngineMemoryReadable)) {
        luaL_error(state, "Weapon value is unavailable");
    }
    return value;
}

template <typename T>
void Write(lua_State* state, std::uintptr_t weapon, std::uintptr_t offset,
           const T& value) {
    if (!engine_memory::WriteField(weapon, offset, value,
                                   engine_memory::EngineMemoryWritable)) {
        luaL_error(state, "Weapon value is unavailable");
    }
}

template <typename Fn>
Fn DirectNative(lua_State* state, const api100_native::Entry& entry,
                api100_native::Cache& cache, std::uintptr_t host) {
    return engine_call::AsFunction<Fn>(
        api100_native::Resolve(state, entry, cache, host));
}

template <typename Fn>
Fn VirtualMethod(lua_State* state, std::uintptr_t weapon,
                 std::uintptr_t slot) {
    const auto vtable = Read<std::uintptr_t>(state, weapon, 0);
    if (vtable == 0) {
        luaL_error(state, "Weapon vtable is unavailable");
    }
    const auto method = Read<std::uintptr_t>(state, vtable, slot);
#if defined(__SWITCH__)
    const auto base = LuaRuntime::EngineModuleBase();
    if (base == 0 || method < base || method - base >= kEngineImageSpan ||
        !engine_memory::EngineMemoryReadable(method, sizeof(std::uint32_t))) {
        luaL_error(state, "Weapon virtual entry is unavailable");
    }
#endif
    if (method == 0) {
        luaL_error(state, "Weapon virtual entry is unavailable");
    }
    return engine_call::AsFunction<Fn>(method);
}

int ClearItemAnimMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    const auto item = UInt32(state, 2);
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.clearItemAnim == nullptr) {
        return luaL_error(state, "Weapon ClearItemAnim native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.clearItemAnim);
#endif
    DirectNative<ClearItemAnim>(state, kClearItemAnim, g_ClearItemAnimCache,
                                host)(engine_memory::AsObject(weapon), item);
    return 0;
}

int GetCharge(lua_State* state) {
    lua_pushnumber(state, Read<float>(state, WeaponAddress(state), kChargeOffset));
    return 1;
}

int GetDirection(lua_State* state) {
    const auto value = Read<Vec>(state, WeaponAddress(state), kDirectionOffset);
    PushLuaVector(state, value.x, value.y);
    return 1;
}

int GetFireDelay(lua_State* state) {
    lua_pushnumber(state,
                   Read<float>(state, WeaponAddress(state), kFireDelayOffset));
    return 1;
}

int GetMainEntityMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    const auto entity = engine_memory::AddressOf(
        VirtualMethod<GetMainEntity>(state, weapon, kGetMainEntitySlot)(
            engine_memory::AsObject(weapon)));
    if (entity && IsLiveEntityPointer(entity)) {
        PushEntityCallbackArgument(state, entity);
    } else {
        lua_pushnil(state);
    }
    return 1;
}

int GetMaxChargeMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    lua_pushnumber(state,
                   VirtualMethod<GetMaxCharge>(
                       state, weapon, kGetMaxChargeSlot)(
                       engine_memory::AsObject(weapon)));
    return 1;
}

int GetMaxFireDelay(lua_State* state) {
    lua_pushnumber(
        state, Read<float>(state, WeaponAddress(state), kMaxFireDelayOffset));
    return 1;
}

int GetModifiers(lua_State* state) {
    lua_pushinteger(
        state, Read<std::uint32_t>(state, WeaponAddress(state), kModifiersOffset));
    return 1;
}

int GetNumFired(lua_State* state) {
    lua_pushinteger(
        state, Read<std::int32_t>(state, WeaponAddress(state), kNumFiredOffset));
    return 1;
}

int GetOwner(lua_State* state) {
    const auto owner =
        Read<std::uintptr_t>(state, WeaponAddress(state), kOwnerOffset);
    if (owner && IsLiveEntityPointer(owner)) {
        PushEntityCallbackArgument(state, owner);
    } else {
        lua_pushnil(state);
    }
    return 1;
}

int IsAxisAlignedMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.isAxisAligned == nullptr) {
        return luaL_error(state, "Weapon IsAxisAligned native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.isAxisAligned);
#endif
    lua_pushboolean(
        state, DirectNative<IsAxisAligned>(state, kIsAxisAligned,
                                           g_IsAxisAlignedCache, host)(
                   engine_memory::AsObject(weapon)));
    return 1;
}

int IsItemAnimFinishedMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    const auto item = UInt32(state, 2);
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.isItemAnimFinished == nullptr) {
        return luaL_error(
            state, "Weapon IsItemAnimFinished native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.isItemAnimFinished);
#endif
    lua_pushboolean(
        state, DirectNative<IsItemAnimFinished>(
                   state, kIsItemAnimFinished, g_IsItemAnimFinishedCache, host)(
                   engine_memory::AsObject(weapon), item));
    return 1;
}

int PlayItemAnimMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    const auto item = UInt32(state, 2);
    const auto animation = Int32(state, 3);
    const auto direction = *RequireVectorArgument(state, 4);
    const auto charge = static_cast<float>(luaL_checknumber(state, 5));
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.playItemAnim == nullptr) {
        return luaL_error(state, "Weapon PlayItemAnim native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.playItemAnim);
#endif
    DirectNative<PlayItemAnim>(state, kPlayItemAnim, g_PlayItemAnimCache, host)(
        engine_memory::AsObject(weapon), item, animation, direction, charge);
    return 0;
}

int SetCharge(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    Write(state, weapon, kChargeOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetFireDelay(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    Write(state, weapon, kFireDelayOffset,
          static_cast<float>(luaL_checknumber(state, 2)));
    return 0;
}

int SetHeadLockTimeMethod(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    const auto time = Int32(state, 2);
    std::uintptr_t host{};
#if !defined(__SWITCH__)
    if (g_TestBindings.setHeadLockTime == nullptr) {
        return luaL_error(state, "Weapon SetHeadLockTime native binding is unavailable");
    }
    host = engine_call::AddressOfFunction(g_TestBindings.setHeadLockTime);
#endif
    DirectNative<SetHeadLockTime>(state, kSetHeadLockTime,
                                  g_SetHeadLockTimeCache, host)(
        engine_memory::AsObject(weapon), time);
    return 0;
}

int SetModifiers(lua_State* state) {
    const auto weapon = WeaponAddress(state);
    const auto modifiers = Read<std::uint32_t>(state, weapon, kModifiersOffset);
    Write(state, weapon, kModifiersOffset, modifiers | UInt32(state, 2));
    return 0;
}

constexpr FunctionRow kFunctions[] = {
    {"ClearItemAnim", ClearItemAnimMethod},
    {"GetCharge", GetCharge},
    {"GetDirection", GetDirection},
    {"GetFireDelay", GetFireDelay},
    {"GetMainEntity", GetMainEntityMethod},
    {"GetMaxCharge", GetMaxChargeMethod},
    {"GetMaxFireDelay", GetMaxFireDelay},
    {"GetModifiers", GetModifiers},
    {"GetNumFired", GetNumFired},
    {"GetOwner", GetOwner},
    {"IsAxisAligned", IsAxisAlignedMethod},
    {"IsItemAnimFinished", IsItemAnimFinishedMethod},
    {"PlayItemAnim", PlayItemAnimMethod},
    {"SetCharge", SetCharge},
    {"SetFireDelay", SetFireDelay},
    {"SetHeadLockTime", SetHeadLockTimeMethod},
    {"SetModifiers", SetModifiers},
};

constexpr RepentogonApiBinding MakeApi(std::uint32_t id, const char* name,
                                       lua_CFunction handler) {
    return {{id, ApiDomain::Isaac, kOwner, name, kVersion, 0,
             ThreadAffinity::ManagedCallback, ApiMaturity::Experimental},
            handler, nullptr, nullptr, false};
}

constexpr RepentogonApiBinding kApis[] = {
    MakeApi(0x0E033000, "ClearItemAnim", ClearItemAnimMethod),
    MakeApi(0x0E033001, "GetCharge", GetCharge),
    MakeApi(0x0E033002, "GetDirection", GetDirection),
    MakeApi(0x0E033003, "GetFireDelay", GetFireDelay),
    MakeApi(0x0E033004, "GetMainEntity", GetMainEntityMethod),
    MakeApi(0x0E033005, "GetMaxCharge", GetMaxChargeMethod),
    MakeApi(0x0E033006, "GetMaxFireDelay", GetMaxFireDelay),
    MakeApi(0x0E033007, "GetModifiers", GetModifiers),
    MakeApi(0x0E033008, "GetNumFired", GetNumFired),
    MakeApi(0x0E033009, "GetOwner", GetOwner),
    MakeApi(0x0E03300A, "IsAxisAligned", IsAxisAlignedMethod),
    MakeApi(0x0E03300B, "IsItemAnimFinished", IsItemAnimFinishedMethod),
    MakeApi(0x0E03300C, "PlayItemAnim", PlayItemAnimMethod),
    MakeApi(0x0E03300D, "SetCharge", SetCharge),
    MakeApi(0x0E03300E, "SetFireDelay", SetFireDelay),
    MakeApi(0x0E03300F, "SetHeadLockTime", SetHeadLockTimeMethod),
    MakeApi(0x0E033010, "SetModifiers", SetModifiers),
};

static_assert(std::size(kFunctions) == std::size(kApis));

int Initialize(lua_State* state) {
    if (state == nullptr) return 0;
    luaL_getmetatable(state, kWeaponMetatable);
    if (!lua_istable(state, -1)) {
        return luaL_error(state, "Weapon metatable is unavailable");
    }
    lua_getfield(state, -1, "__methods");
    if (!lua_istable(state, -1)) {
        return luaL_error(state, "Weapon method table is unavailable");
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

void ResetNativeCaches() noexcept {
    g_IsAxisAlignedCache = {};
    g_PlayItemAnimCache = {};
    g_ClearItemAnimCache = {};
    g_IsItemAnimFinishedCache = {};
    g_SetHeadLockTimeCache = {};
}

} // namespace

int RegisterRepentogonWeaponMethodsApi(lua_State* state) {
    return Initialize(state);
}

constinit const RepentogonBatch kRepentogonWeaponMethodsBatch{
    .name = "weapon-methods",
    .apis = kApis,
    .apiCount = std::size(kApis),
    .initialize = RegisterRepentogonWeaponMethodsApi,
    .reset = ResetNativeCaches,
};

#if !defined(__SWITCH__)
void SetRepentogonWeaponMethodsNativeTestBindings(
    RepentogonWeaponMethodsNativeTestBindings bindings) noexcept {
    g_TestBindings = bindings;
    ResetNativeCaches();
}
#endif

} // namespace isaac::runtime
