#pragma once

#include <cstdint>
#include "interfaces/lua/repentogon_imgui_input.hpp"

struct lua_State;

namespace isaac::runtime {

// Retained ImGui compatibility for mods that build custom menus.
//
// Reverie's Make Good Omissions uses the REPENTOGON ImGui API as a configuration
// surface. This implementation keeps that element graph alive between frames and
// provides navigation, editing, callbacks, notifications, text and plot/bar geometry.
// It deliberately implements only the element and callback families used by that
// menu and the restored plot/bar families; unsupported widgets fail at registration instead
// of pretending to work.
//
// Parent integration:
//   * call RegisterRepentogonImGuiApi(L) once after the base Lua libraries and the
//     Font bindings are installed;
//   * call SetRepentogonImGuiVisible(true/false) with the console/overlay lifecycle;
//   * call UpdateRepentogonImGui(...) from the native update path with edge-triggered
//     navigation bits;
//   * call DrawRepentogonImGui(...) after the game (and console) render callbacks,
//     while the game render target is still active.
//
// The API is deliberately single-state: the hosted Isaac Lua VM owns one ImGui
// overlay. Registering another state replaces the previous registration.

enum class ImGuiNavAction : std::uint8_t {
    Up,
    Down,
    Left,
    Right,
    Accept,
    Back,
    PreviousTab,
    NextTab,
};

struct ImGuiInputFrame {
    // All fields are single-frame edges, not held-key state.
    bool up{};
    bool down{};
    bool left{};
    bool right{};
    bool accept{};
    bool back{};
    bool previousTab{};
    bool nextTab{};
    // Wall-clock elapsed since the previous update; also the host fallback for
    // settings time. Production settings use their monotonic render clock.
    std::uint32_t elapsedMilliseconds{};
};

inline ImGuiInputFrame ImGuiInputFromEngineEdges(std::uint32_t edges) noexcept {
    ImGuiInputFrame frame{};
    // Native menu actions 17..22 correspond to Lua actions 20..25.
    frame.left=(edges&((1U<<0)|(1U<<17)))!=0;
    frame.right=(edges&((1U<<1)|(1U<<18)))!=0;
    frame.up=(edges&((1U<<2)|(1U<<19)))!=0;
    frame.down=(edges&((1U<<3)|(1U<<20)))!=0;
    frame.accept=(edges&(1U<<14))!=0;
    frame.back=(edges&(1U<<15))!=0;
    frame.previousTab=(edges&(1U<<21))!=0;
    frame.nextTab=(edges&(1U<<22))!=0;
    frame.elapsedMilliseconds=17;
    return frame;
}

struct ImGuiViewport {
    float x{};
    float y{};
    float width{};
    float height{};
    float scale{1.0F};
};

struct ImGuiDrawHooks {
    void* user{};
    // Draws one retained-menu line. The color is four floats (RGBA). The hook is
    // called only from the game thread and must leave the Lua stack unchanged.
    void (*drawText)(void* user, const char* text, float x, float y, float scale,
                     const float* rgba){};
};

struct ImGuiGraphicsPort {
    // Corners are TL, TR, BL, BR in the active render target's pixels.
    bool (*drawQuad)(const float* xy8, const float* rgba4) noexcept{};
    void (*reset)() noexcept{};
};
void SetRepentogonImGuiGraphicsPort(const ImGuiGraphicsPort* port) noexcept;

struct ImGuiPointerSample {
    float x{}, y{};
    bool valid{}, pressed{};
    float wheelX{}, wheelY{};
    bool doubleClicked{};
};
using ImGuiKeyReader = imgui_input::Snapshot (*)() noexcept;
void SetRepentogonImGuiKeyReader(ImGuiKeyReader reader) noexcept;
using ImGuiClockReader=std::uint64_t (*)() noexcept;
void SetRepentogonImGuiClockReader(ImGuiClockReader reader) noexcept;

// HID coordinates share the existing pointer canvas conversion. Cumulative
// wheel totals preserve events read by Lua queries before the renderer runs.
struct ImGuiMouseSample {
    std::int32_t x{},y{};
    std::int64_t wheelX{},wheelY{};
    bool valid{},pressed{};
};
using ImGuiMouseReader = ImGuiMouseSample (*)() noexcept;
void SetRepentogonImGuiMouseReader(ImGuiMouseReader reader) noexcept;

using ImGuiPointerReader = ImGuiPointerSample (*)() noexcept;
void SetRepentogonImGuiPointerReader(ImGuiPointerReader reader) noexcept;

inline ImGuiPointerSample ImGuiPointerFromTouch(std::uint32_t x, std::uint32_t y,
    bool valid, bool pressed, float width, float height) noexcept {
    return {static_cast<float>(x)*width/1280.0F,
            static_cast<float>(y)*height/720.0F,valid,pressed};
}

struct ImGuiRuntimeMetrics {
    std::uint32_t elementCount{};
    std::uint32_t callbackCount{};
    std::uint32_t lastBuildMicroseconds{};
    std::uint32_t lastTextCommands{};
    std::uint32_t lastCallbackCalls{};
};

int RegisterRepentogonImGuiApi(lua_State* state) noexcept;
int RepentogonIsaacRenderToWorld(lua_State* state);

// Releases retained Lua callback references and clears the menu graph. Safe to
// call more than once. The parent should call this before closing the Lua state.
void ResetRepentogonImGui(lua_State* state) noexcept;

// Flush changed reached-window/dock settings through the active profile port.
// Lifecycle boundaries flush immediately; the clock also honors PC's five-second
// first-dirty deadline, with no file I/O on ordinary clean frames.
[[nodiscard]] bool FlushRepentogonImGuiSettings() noexcept;

void SetRepentogonImGuiVisible(bool visible) noexcept;
[[nodiscard]] bool RepentogonImGuiVisible() noexcept;
[[nodiscard]] bool RepentogonImGuiNeedsRender() noexcept;
[[nodiscard]] bool RepentogonImGuiAvailable() noexcept;

// Returns true when the frame consumed at least one navigation action.
[[nodiscard]] bool UpdateRepentogonImGui(const ImGuiInputFrame& input) noexcept;

// Default renderer: CJK overlay font first, then the existing default screen font
// for ASCII-only text. Returns false when nothing could be drawn.
[[nodiscard]] bool DrawRepentogonImGui(const ImGuiViewport& viewport) noexcept;

// Host/test renderer injection. Passing an empty hook restores the native renderer.
[[nodiscard]] bool DrawRepentogonImGui(const ImGuiViewport& viewport,
                                       const ImGuiDrawHooks& hooks) noexcept;

[[nodiscard]] ImGuiRuntimeMetrics RepentogonImGuiMetrics() noexcept;

}  // namespace isaac::runtime
