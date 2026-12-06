#include "interfaces/lua/rng_api.hpp"

#include "infrastructure/call/engine_call_access.hpp"  // 引擎调用层（调引擎只在这里转换签名）
#include "interfaces/lua/api100_native.hpp"
#include "interfaces/lua/lua_integer_argument.hpp"
#include "interfaces/lua/owner_binding.hpp"
#include "interfaces/lua/repentogon_environment.hpp"
#include "interfaces/lua/vector_api.hpp"

#include "lua_object_handles.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/memory/engine_memory_guard.hpp"
#include "lua_runtime_state.hpp"
#include "lua_runtime.hpp"
#include "runtime_constants.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

extern "C" {
#include <lauxlib.h>
}

// 引擎调用层的短别名：本文件里"把已核对过的地址变成可调用签名"只走它。
namespace engine_call = isaac::runtime::engine_call;

namespace isaac::runtime {

void* TryResolveRngObject(LuaRuntime::RngHandle* handle, bool writable) noexcept {
    if (handle == nullptr) return nullptr;
    if (handle->resolver == nullptr) { return handle->storage.data(); }
    const auto address = handle->resolver(handle);
    if (address == 0 || !engine_memory::EngineMemoryReadable(address, kRngObjectSize) ||
        (writable && !engine_memory::EngineMemoryWritable(address, kRngObjectSize))) {
        return nullptr;
    }
    return engine_memory::AsObject(address);
}

void* ResolveRngObject(lua_State* state, LuaRuntime::RngHandle* handle, bool writable) {
    auto* object=TryResolveRngObject(handle,writable);
    if (object == nullptr) luaL_error(state, "RNG reference is no longer available");
    return object;
}

namespace {

// 句柄体就是"一份 RNG 对象快照"（16 字节：种子 + 移位三元组），必须与引擎里 `RNG` 的尺寸
// 一致 —— 否则 `RNG:SetSeed`/`Next` 打到引擎函数上的那块内存会越界（证据见
// `runtime_constants.hpp` 的 `kRngObjectSize` 注释）。
static_assert(sizeof(LuaRuntime::RngHandle::storage) == kRngObjectSize,
              "the RNG handle body must match the engine RNG object size");

using LuaRuntime::kRngMetatable;
using LuaRuntime::RngHandle;
using LuaRuntime::RngNextThunk;
using LuaRuntime::RngRandomThunk;
using LuaRuntime::RngRandomUintThunk;
using LuaRuntime::RngSetSeedThunk;
using LuaRuntime::ValidateRngNextBinding;
using LuaRuntime::ValidateRngRandomBinding;
using LuaRuntime::ValidateRngRandomUintBinding;
using LuaRuntime::ValidateRngSetSeedBinding;

int RngSetSeed(lua_State* state);
int RngNext(lua_State* state);
int RngGetSeed(lua_State* state);
// PC 的 `RNG:RandomInt(int Max)` / `RNG:RandomFloat()`。
int RngRandomInt(lua_State* state);
int RngRandomFloat(lua_State* state);

constexpr LuaHandlerBinding kRngHandlers[] = {
    {0x07010001, &RngSetSeed},
    {0x07010002, &RngNext},
    {0x07010003, &RngGetSeed},
    // id 取域内下一个空号（`0x0003` 之后连着的两个，见 `api_catalog.cpp`
    // 同两行的注释）—— 与 `Isaac`/`EntityPlayer` 家族取号的规则相同。
    {0x07010004, &RngRandomInt},
    {0x07010005, &RngRandomFloat},
};

constexpr char kRngOwner[] = "RNG";

// The SetSeed entry loads RNG::s_Shifts via its GOT slot, indexing 12-byte rows.
// The same NRO's defined s_Shifts symbol resolves to this read-only range.
constexpr std::uintptr_t kShiftTableOffset = 0x8c0260;
constexpr std::size_t kShiftCount = 81;
using ShiftTriple = std::array<std::uint32_t, 3>;
api100_native::Cache g_ShiftTableGuard{};

// RandomUnitVector(unsigned) receives seed in w0 and returns two floats in s0/s1.
constexpr std::uintptr_t kSeedVectorOffset = 0x358d0;
constexpr std::uint8_t kSeedVectorGuard[]{
    0xff,0x03,0x01,0xd1,0xe9,0x23,0x02,0x6d,
    0xfd,0x7b,0x03,0xa9,0xfd,0xc3,0x00,0x91};
api100_native::Cache g_SeedVectorGuard{};
#if !defined(__SWITCH__)
std::uintptr_t g_SeedVectorTestBinding{};
#endif

int RngSetSeed(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    if (lua_gettop(state) != 3 || !isaac::runtime::IsIntegerArgument(state, 2) || !isaac::runtime::IsIntegerArgument(state, 3)) {
        return luaL_error(state, "RNG:SetSeed accepts seed and shift integers");
    }
    const lua_Integer seed = lua_tointegerx(state, 2, nullptr);
    const lua_Integer shift = lua_tointegerx(state, 3, nullptr);
    // PC 0x84582B取lua_Integer后只将eax传入uint32种子，允许和式溢出取低32位。
    if (shift < 0 || static_cast<std::uint64_t>(shift) > std::numeric_limits<std::uint32_t>::max()) {
        return luaL_error(state, "RNG:SetSeed arguments are outside uint32 range");
    }
    const std::uintptr_t method = RngSetSeedThunk();
    if (!ValidateRngSetSeedBinding(method)) {
        return luaL_error(state, "RNG:SetSeed native bindings are unavailable");
    }
    using SetSeedFn = void (*)(void*, std::uint32_t, std::uint32_t);
    engine_call::AsFunction<SetSeedFn>(method)(ResolveRngObject(state, rng, true),
                                               static_cast<std::uint32_t>(seed),
                                               static_cast<std::uint32_t>(shift));
    return 0;
}

int RngNext(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    if (lua_gettop(state) != 1) {
        return luaL_error(state, "RNG:Next accepts no arguments");
    }
    const std::uintptr_t method = RngNextThunk();
    if (!ValidateRngNextBinding(method)) {
        return luaL_error(state, "RNG:Next native bindings are unavailable");
    }
    using NextFn = void (*)(void*);
    void* object = ResolveRngObject(state, rng, true);
    engine_call::AsFunction<NextFn>(method)(object);
    std::uint32_t value = 0;
    std::memcpy(&value, object, sizeof(value));
    lua_pushinteger(state, static_cast<lua_Integer>(value));
    return 1;
}

// `RNG:GetSeed()`：PC 文档 `analysis/isaacdocs-snapshot/docs/RNG.md:56`
// —— "Returns the current seed of the RNG object"，返回类型 `int`。
//
// 为什么不需要引擎调用：RNG 的种子就是它自己的**头 4 字节**。证据在
// `RNG::SetSeed(uint seed, uint shift) @ 0x44E3C0`：第一条就是 `str w1, [x0]`（w1 即 seed 参数），
// 随后才写 `[x0+0x4..0xB]`（移位三元组）与 `[x0+0xC]`；`RNG::Next() @ 0x44E4E4` 也是原地更新
// `[x19]` 后把新值返回。所以本句柄里那 16 字节的**前半**就是引擎语义上的"当前种子"。
//
// 与 `SetSeed`/`Next` 不同，这条**不查** `InManagedCallbackScope()`：它只读本句柄自己的字节，
// 不碰任何引擎状态（PC 侧 `RNG():GetSeed()` 在脚本顶层同样是合法的）。
int RngGetSeed(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    if (lua_gettop(state) != 1) {
        return luaL_error(state, "RNG:GetSeed accepts no arguments");
    }
    std::uint32_t seed = 0;
    std::memcpy(&seed, ResolveRngObject(state, rng, false), sizeof(seed));
    lua_pushinteger(state, static_cast<lua_Integer>(seed));
    return 1;
}

// `RNG:RandomInt(int Max)` / `RNG:RandomFloat()`。
//
// **为什么必须补这两条**（不是"顺手加的"）：语料里的 Trinity 写的是
// `GetCollectibleRNG(CollectibleType.BIRTHRIGHT):RandomFloat()`（`analysis/mod-corpus/Trinity/main.lua:173`）
// —— 本批刚把四条 `Get*RNG` 从恒 nil 改成真返回 RNG 句柄，链上就只剩 `RandomFloat` 这一环是 nil
// ⇒ 那一条仍然抛 `attempt to call a nil value`（回调被派发器整条摘掉）。PC 契约
// （`analysis/isaacdocs-snapshot/docs/RNG.md:101-104` 与 `:124-127`）两条都明写
// "**Since this mutates the RNG object**, you should use this method with care."
// ⇒ 它们**会推进**这颗 RNG，与 `SetSeed`/`Next` 同族。
//
// 引擎底座（地址与入口 16 字节指纹见 `runtime_constants.hpp` 的 `kRngRandomUintOffset` /
// `kRngRandomOffset`；`Hook 安装`时按同一条判据核对后发布）：
//   * `RNG::Random(unsigned Max)` → `uint`（引擎自己在 `UsePill` 里 `.Random(50)`、`UseCard` 里 `.Random(97)`）；
//   * `RNG::Random()` → `float`。
//
// 与另外三条一样，这里操作的是本句柄自己的 16 字节快照（PC 改的是实体里那颗 RNG）——
//   这正是 `api_deviation.cpp` 的 `0x0E010054` 与 `0x0E010033`~`0x0E010036` 那几条 `design`
//   登记的口径差异；"同一个句柄上连续 `Next()`/`RandomInt()` 得到的序列与 PC 相同"。
//
// 参数口径：PC 的签名是 `int RandomInt(int Max)`；引擎收的是 `unsigned`。只要求"是一个整数、
// 且能放进 uint32"，**不做别的范围校验**（与 `SetSeed` 同一口径）；绑定没发布时报错而不是
// 编一个随机数（假随机数比报错更难查，而且会导致模组偷偷走进错误分支）。
template <bool Phantom>
void* RandomState(lua_State* state, RngHandle* rng,
                  std::array<std::uint32_t, 4>& snapshot) {
    void* object = ResolveRngObject(state, rng, !Phantom);
    if constexpr (Phantom) {
        std::memcpy(snapshot.data(), object, kRngObjectSize);
        return snapshot.data();
    }
    return object;
}

template <bool Phantom>
int RngRandomIntImpl(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    lua_Integer minimum = 0;
    lua_Integer bound = 0;
    if (lua_gettop(state) == 3 && RepentogonEnvironmentActive()) {
        minimum = luaL_checkinteger(state, 2);
        const auto maximum = luaL_checkinteger(state, 3);
        if (minimum < INT32_MIN || maximum > INT32_MAX || minimum > maximum ||
            maximum - minimum >= UINT32_MAX)
            return luaL_argerror(state, 3, "invalid inclusive int32 interval");
        bound = maximum - minimum + 1;
    } else if (lua_gettop(state) != 2 || !IsIntegerArgument(state, 2) ||
        (bound = lua_tointegerx(state, 2, nullptr)) < 0 ||
        static_cast<std::uint64_t>(bound) > UINT32_MAX) {
        return luaL_error(state, "RNG:RandomInt accepts one integer maximum inside uint32 range");
    }
    const std::uintptr_t method = RngRandomUintThunk();
    if (!ValidateRngRandomUintBinding(method)) {
        return luaL_error(state, "RNG:RandomInt native bindings are unavailable");
    }
    using RandomUintFn = std::uint32_t (*)(void*, std::uint32_t);
    std::array<std::uint32_t, 4> snapshot;
    const std::uint32_t value =
        engine_call::AsFunction<RandomUintFn>(method)(RandomState<Phantom>(state, rng, snapshot),
                                                      static_cast<std::uint32_t>(bound));
    lua_pushinteger(state, minimum + static_cast<lua_Integer>(value));
    return 1;
}

template <bool Phantom>
int RngRandomFloatImpl(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    if (lua_gettop(state) != 1) {
        return luaL_error(state, "RNG:RandomFloat accepts no arguments");
    }
    const std::uintptr_t method = RngRandomThunk();
    if (!ValidateRngRandomBinding(method)) {
        return luaL_error(state, "RNG:RandomFloat native bindings are unavailable");
    }
    using RandomFn = float (*)(void*);
    std::array<std::uint32_t, 4> snapshot;
    const float value = engine_call::AsFunction<RandomFn>(method)(RandomState<Phantom>(state, rng, snapshot));
    lua_pushnumber(state, static_cast<lua_Number>(value));
    return 1;
}

int RngRandomInt(lua_State* state) { return RngRandomIntImpl<false>(state); }
int RngRandomFloat(lua_State* state) { return RngRandomFloatImpl<false>(state); }

// Undo x ^= x >> shift (or its left-shift counterpart) by summing the
// successive shifted terms over GF(2). Only the seed is written back.
template <bool Left>
std::uint32_t UndoXorShift(std::uint32_t value, unsigned shift) noexcept {
    std::uint32_t result = value;
    for (unsigned distance = shift; distance < 32; distance += shift) {
        result ^= Left ? value << distance : value >> distance;
    }
    return result;
}

template <bool Phantom>
int RngPreviousImpl(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    luaL_argcheck(state, lua_gettop(state) == 1, 1, "Previous accepts no arguments");
    auto* object = ResolveRngObject(state, rng, !Phantom);
    std::array<std::uint32_t, 4> fields;
    std::memcpy(fields.data(), object, kRngObjectSize);
    const auto [seed, first, second, third] = fields;
    if (!first || first >= 32 || !second || second >= 32 || !third || third >= 32) {
        return luaL_error(state, "RNG has invalid shifts");
    }
    const auto previous = UndoXorShift<false>(UndoXorShift<true>(
        UndoXorShift<false>(seed, third), second), first);
    if constexpr (!Phantom) std::memcpy(object, &previous, sizeof(previous));
    lua_pushinteger(state, previous);
    return 1;
}

template <bool Phantom>
int RngVectorImpl(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    const auto next = RngNextThunk();
    if constexpr (!Phantom) {
        if (!ValidateRngNextBinding(next))
            return luaL_error(state, "RNG:Next native binding is unavailable");
    }
    void* object = ResolveRngObject(state, rng, !Phantom);
#if !defined(__SWITCH__)
    if (!g_SeedVectorTestBinding)
        return luaL_error(state, "RNG seeded vector host binding is unavailable");
#endif
    const auto entry = api100_native::Resolve(state, {kSeedVectorOffset, kSeedVectorGuard},
        g_SeedVectorGuard
#if !defined(__SWITCH__)
        , g_SeedVectorTestBinding
#endif
    );
    std::uint32_t seed{};
    std::memcpy(&seed, object, sizeof(seed));
    using SeedVector = LuaRuntime::VectorHandle (*)(std::uint32_t);
    const auto vector = engine_call::AsFunction<SeedVector>(entry)(seed);
    if constexpr (!Phantom) engine_call::AsFunction<void (*)(void*)>(next)(object);
    PushLuaVector(state, vector.x, vector.y);
    return 1;
}

} // namespace

int RepentogonRngGetShiftIdx(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    const void* object = ResolveRngObject(state, rng, false);
    static_cast<void>(api100_native::Resolve(state,
        {kRngSetSeedOffset, kRngSetSeedExpectedBytes.data()}, g_ShiftTableGuard));
    const auto base = LuaRuntime::EngineModuleBase();
    constexpr std::size_t tableBytes = kShiftCount * sizeof(ShiftTriple);
    if (base > UINTPTR_MAX - kShiftTableOffset - tableBytes ||
        !engine_memory::EngineMemoryReadable(base + kShiftTableOffset, tableBytes)) {
        return luaL_error(state, "RNG shift table is unavailable");
    }
    const auto* shifts = reinterpret_cast<const unsigned char*>(base + kShiftTableOffset);
    const auto* current = static_cast<const unsigned char*>(object) + sizeof(std::uint32_t);
    for (std::size_t i = 0; i < kShiftCount; ++i) {
        if (std::memcmp(current, shifts + i * sizeof(ShiftTriple), sizeof(ShiftTriple)) == 0) {
            lua_pushinteger(state, static_cast<lua_Integer>(i));
            return 1;
        }
    }
    lua_pushnil(state);
    return 1;
}

int RepentogonRngRandomVector(lua_State* state) { return RngVectorImpl<false>(state); }
int RepentogonRngPhantomVector(lua_State* state) { return RngVectorImpl<true>(state); }

#if !defined(__SWITCH__)
void SetRepentogonRngVectorTestBinding(std::uintptr_t address) noexcept {
    g_SeedVectorTestBinding = address;
    g_SeedVectorGuard = {};
}
#endif

int RepentogonRngPhantomNext(lua_State* state) {
    auto* rng = static_cast<RngHandle*>(luaL_checkudata(state, 1, kRngMetatable));
    luaL_argcheck(state, lua_gettop(state) == 1, 1, "PhantomNext accepts no arguments");
    const auto method = RngNextThunk();
    if (!ValidateRngNextBinding(method)) return luaL_error(state, "RNG:Next native binding is unavailable");
    std::array<std::uint32_t, 4> snapshot;
    engine_call::AsFunction<void (*)(void*)>(method)(RandomState<true>(state, rng, snapshot));
    lua_pushinteger(state, snapshot[0]);
    return 1;
}

int RepentogonRngPrevious(lua_State* state) { return RngPreviousImpl<false>(state); }
int RepentogonRngPhantomPrevious(lua_State* state) { return RngPreviousImpl<true>(state); }
int RepentogonRngPhantomInt(lua_State* state) { return RngRandomIntImpl<true>(state); }
int RepentogonRngPhantomFloat(lua_State* state) { return RngRandomFloatImpl<true>(state); }

int RepentogonRngSetSeed(lua_State* state) {
    if (!LuaRuntime::IsOnGameThread()) return luaL_error(state, "RNG:SetSeed requires the game thread");
    auto* rng = static_cast<LuaRuntime::RngHandle*>(luaL_checkudata(state, 1, LuaRuntime::kRngMetatable));
    const auto seed = static_cast<std::uint32_t>(luaL_checkinteger(state, 2));
    const auto shift = static_cast<std::uint32_t>(luaL_optinteger(state, 3, 35));
    if (seed == 0) return luaL_argerror(state, 2, "RNG seed must be an integer above 0");
    if (shift > 80) return luaL_argerror(state, 3, "RNG shift index must be between 0 and 80 (inclusive)");
    SeedRngObject(state, rng, seed, shift);
    return 0;
}

void SeedRngObject(lua_State* state, LuaRuntime::RngHandle* rng,
                   std::uint32_t seed, std::uint32_t shift) {
    const auto method = LuaRuntime::RngSetSeedThunk();
    if (!LuaRuntime::ValidateRngSetSeedBinding(method)) {
        luaL_error(state, "RNG:SetSeed native bindings are unavailable");
        return;
    }
    using SetSeedFn = void (*)(void*, std::uint32_t, std::uint32_t);
    engine_call::AsFunction<SetSeedFn>(method)(ResolveRngObject(state, rng, true), seed, shift);
}

std::size_t AttachRngMethods(lua_State* state) noexcept {
    return AttachOwnerMethods(state, kRngOwner, kRngHandlers,
                              sizeof(kRngHandlers) / sizeof(kRngHandlers[0]));
}

} // namespace isaac::runtime
