#pragma once
#include "ports/hook_port.hpp"
#include "domain/console/console_panel_state.hpp"
namespace isaac::runtime {
Status InstallConsoleLifecycleHook(const HookTarget&) noexcept;
struct ModMenuFontDrawBinding {
    std::uintptr_t callSite;
    std::uintptr_t original;
    std::uintptr_t plt;
    std::uintptr_t got;
    std::array<std::uint8_t, 4> callBytes;
    std::array<std::uint8_t, 16> originalBytes;
    std::array<std::uint8_t, 16> pltBytes;
};
bool InstallModMenuFontDraw(const HookTarget&, const ModMenuFontDrawBinding&) noexcept;
namespace console {
using GameFrameFunction=void(*)(void*);
void RenderConsoleAfterGame() noexcept;
// Registered during module initialization, before the console can open.
using FontDrawPredecessor = void (*)(void*, const char*, float, float, const void*, int, bool);
void RegisterFontDrawPredecessor(FontDrawPredecessor draw) noexcept;
void PrepareConsoleFontRendering() noexcept;
inline void RunConsoleGameInput(void* game,GameFrameFunction original) noexcept {
    if (!ConsoleCapturesInput()) original(game);
}
inline void RunConsoleGameUpdate(void* game,GameFrameFunction original) noexcept {
    if (!ConsolePaused()) original(game);
}
inline void RunConsoleGameRender(void* game,GameFrameFunction original) noexcept {
    original(game);
    RenderConsoleAfterGame();
}
}
}
