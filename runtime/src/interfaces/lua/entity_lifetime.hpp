#pragma once
#include <cstdint>
struct lua_State;
namespace LuaRuntime { struct EntityLifetimeToken; }
namespace isaac::runtime {
// 留下token userdata在栈顶；创建/挂接只在Lua保护内执行。
LuaRuntime::EntityLifetimeToken* PushEntityLifetimeToken(lua_State*, std::uintptr_t entity);
std::uint64_t EntityLifetimeRevision() noexcept;
bool EntityLifetimeAlive(const LuaRuntime::EntityLifetimeToken*) noexcept;
// Controller identity is metadata held by the Lua reference, not permission to
// access a destroyed native entity. Only observed native values are retained.
void CaptureEntityPlayerController(LuaRuntime::EntityLifetimeToken*) noexcept;
void RememberEntityPlayerController(LuaRuntime::EntityLifetimeToken*, std::int32_t) noexcept;
bool RetiredEntityPlayerController(const LuaRuntime::EntityLifetimeToken*, std::int32_t*) noexcept;
int PushEntityLifetimeData(lua_State*, std::uintptr_t entity);
// Native清理不分配、不扩栈、不调用Lua代码；Remove清data，D2使token失效。
void ClearEntityLifetimeData(std::uintptr_t entity) noexcept;
// Native base Init/Morph starts fresh data while preserving live aliases.
void ReinitializeEntityLifetime(std::uintptr_t entity) noexcept;
void RetireEntityLifetime(std::uintptr_t entity) noexcept;
void ResetEntityLifetimeState() noexcept;
void SetPickupRerollOverride(lua_State*, std::uintptr_t entity, std::int8_t value);
bool TryPickupRerollOverride(std::uintptr_t entity, bool* result) noexcept;
}
