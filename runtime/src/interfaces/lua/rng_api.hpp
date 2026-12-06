#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace LuaRuntime { struct RngHandle; }

namespace isaac::runtime {

// 与公开RNG方法共用来源/读写检查；用于只读身份查询时不抛错、不推进随机数。
[[nodiscard]] void* TryResolveRngObject(LuaRuntime::RngHandle* handle,bool writable) noexcept;
// 在交给原生方法前统一复核引用身份与读写权限，失效抛Lua错误。
[[nodiscard]] void* ResolveRngObject(lua_State* state, LuaRuntime::RngHandle* handle, bool writable);
void SeedRngObject(lua_State* state, LuaRuntime::RngHandle* handle,
                   std::uint32_t seed, std::uint32_t shift);

// Installed only by the REPENTOGON extension; ordinary SetSeed keeps its contract.
int RepentogonRngSetSeed(lua_State* state);
int RepentogonRngPhantomNext(lua_State* state);
int RepentogonRngPrevious(lua_State* state);
int RepentogonRngPhantomPrevious(lua_State* state);
int RepentogonRngPhantomInt(lua_State* state);
int RepentogonRngPhantomFloat(lua_State* state);
int RepentogonRngGetShiftIdx(lua_State* state);
int RepentogonRngRandomVector(lua_State* state);
int RepentogonRngPhantomVector(lua_State* state);
#if !defined(__SWITCH__)
void SetRepentogonRngVectorTestBinding(std::uintptr_t address) noexcept;
#endif

// Registers the `RNG` owner methods (SetSeed / Next) from the API catalog.
//
// Slice 8 of the per-family split: the binding table and the handler bodies
// live here. The RNG object is the Lua userdata itself, so the handlers only
// need the method byte-guard verdict from `lua_runtime_state.hpp`.
//
// Returns how many methods were attached.
[[nodiscard]] std::size_t AttachRngMethods(lua_State* state) noexcept;

} // namespace isaac::runtime
