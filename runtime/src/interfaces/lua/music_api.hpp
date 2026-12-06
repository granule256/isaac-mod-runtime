#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

// Registers the `MusicManager` owner methods (GetCurrentMusicID / Pause /
// Resume) from the API catalog.
//
// Slice 8 of the per-family split: the binding table and the handler bodies
// live here. Resolving the native Music object still needs the legacy
// translation unit (callback Manager slot and method byte guards), so the
// handlers call the transitional accessors in `lua_runtime_state.hpp` instead
// of touching that file's internals.
//
// Returns how many methods were attached.
[[nodiscard]] std::size_t AttachMusicMethods(lua_State* state) noexcept;
// `SFXManager()` 的方法表与构造器（元表/全局由中枢建）。
[[nodiscard]] std::size_t AttachSfxManagerMethods(lua_State* state) noexcept;
int SfxManagerCtor(lua_State* state);
int RepentogonMusicGetCurrentPitch(lua_State* state);
int RepentogonMusicSetCurrentPitch(lua_State* state);
int RepentogonMusicPlayJingle(lua_State* state);
int RepentogonMusicStopJingle(lua_State* state);
int RepentogonMusicGetCurrentJingleID(lua_State* state);
int RepentogonMusicCrossfade(lua_State* state);
using MusicPlayJingleOriginal = void (*)(void*, std::int32_t, std::int32_t, bool);
void RunRepentogonMusicPlayJingle(void* music, std::int32_t id, std::int32_t duration,
                                bool fade, MusicPlayJingleOriginal original);
#if !defined(__SWITCH__)
void SetRepentogonMusicTestBindings(
    void (*play)(void*, std::int32_t, std::int32_t, bool),
    void (*stop)(void*),
    void (*crossfade)(void*, std::int32_t, float)) noexcept;
#endif
void BeginGameOverSfx() noexcept;
void EndGameOverSfx() noexcept;

} // namespace isaac::runtime
