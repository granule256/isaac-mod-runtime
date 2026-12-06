#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

struct RepentogonBatch;

// Pinned Repentance.nro build 91C73FDD575061318D68886316AFEAC72388B2AB.
// Room::Init stores Camera* at +0x1928 and allocates the 0xC8-byte object.
// Camera::SetFocusPosition writes ShouldOverride at +0xC0.
inline constexpr std::uintptr_t kRepentogonRoomCameraOffset = 0x1928;
inline constexpr std::uintptr_t kRepentogonCameraOverrideOffset = 0xC0;
inline constexpr std::size_t kRepentogonCameraObjectSize = 0xC8;
// Game::ShowVictoryLapPrompt passes Game+0x26FD58 to GenericPrompt::Show.
// GenericPrompt::Show clears the adjacent selection pair at +0x802C0/+0x802C4.
inline constexpr std::uintptr_t kRepentogonGameGenericPromptOffset = 0x26FD58;
inline constexpr std::uintptr_t kRepentogonGenericPromptCurrentSelectionOffset = 0x802C0;
inline constexpr std::uintptr_t kRepentogonGenericPromptSubmittedSelectionOffset = 0x802C4;
inline constexpr std::size_t kRepentogonGenericPromptObjectReadSize = 0x802C8;

// KAGE::Math::Vector2 is two floats with no vtable.
struct RepentogonStaticWorldVector {
    float x;
    float y;
};

static_assert(sizeof(RepentogonStaticWorldVector) == 8);
static_assert(offsetof(RepentogonStaticWorldVector, x) == 0);
static_assert(offsetof(RepentogonStaticWorldVector, y) == 4);

enum class RepentogonStaticWorldNative : std::uint8_t {
    CameraSetFocusPosition = 0,
    CameraSnapToPosition,
    CameraIsPosVisible,
    CameraDoUpdate,
    GenericPromptInitialize,
    GenericPromptShow,
    GenericPromptIsActive,
    GenericPromptUpdate,
    GenericPromptRender,
    GenericPromptSetText,
    Count,
};

struct RepentogonStaticWorldNativeEntry {
    std::uintptr_t offset;
    std::array<std::uint8_t, 16> guard;
};

// Exact REPENTOGON commit 03e04726f37aa0f5be4e438e5296fd70e7abbd4a
// maps these calls to LuaCamera.cpp and LuaGenericPrompt.cpp.
inline constexpr std::array<RepentogonStaticWorldNativeEntry,
                            static_cast<std::size_t>(
                                RepentogonStaticWorldNative::Count)>
    kRepentogonStaticWorldNativeEntries = {{
        // Camera::SetFocusPosition(KAGE::Math::Vector2 const&)
        {0x34510,
         {0xFD, 0x7B, 0xBE, 0xA9, 0xF4, 0x4F, 0x01, 0xA9,
          0xFD, 0x03, 0x00, 0x91, 0x08, 0x00, 0x43, 0x39}},
        // Camera::SnapToPosition(KAGE::Math::Vector2 const&)
        {0x34820,
         {0xFD, 0x7B, 0xBC, 0xA9, 0xF7, 0x0B, 0x00, 0xF9,
          0xFD, 0x03, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9}},
        // Camera::IsPosVisible(KAGE::Math::Vector2 const&)
        {0x34728,
         {0xFF, 0x03, 0x01, 0xD1, 0xFD, 0x7B, 0x02, 0xA9,
          0xFD, 0x83, 0x00, 0x91, 0xF4, 0x4F, 0x03, 0xA9}},
        // Camera::DoUpdate(bool)
        {0x3322C,
         {0xFD, 0x7B, 0xBE, 0xA9, 0xF4, 0x4F, 0x01, 0xA9,
          0xFD, 0x03, 0x00, 0x91, 0xC9, 0x53, 0x00, 0xB0}},
        // GenericPrompt::Initialize(bool)
        {0x37D5E0,
         {0xFF, 0xC3, 0x01, 0xD1, 0xFD, 0x7B, 0x03, 0xA9,
          0xFD, 0xC3, 0x00, 0x91, 0xF7, 0x23, 0x00, 0xF9}},
        // GenericPrompt::Show()
        {0x37DE94,
         {0x08, 0x58, 0x80, 0x52, 0x08, 0x01, 0xA0, 0x72,
          0xE1, 0x28, 0x00, 0xF0, 0x21, 0x08, 0x2C, 0x91}},
        // GenericPrompt::IsActive() const
        {0x37DE78,
         {0x81, 0x29, 0x00, 0xB0, 0x21, 0x88, 0x35, 0x91,
          0x38, 0xD2, 0x0B, 0x14, 0xA1, 0x29, 0x00, 0x90}},
        // GenericPrompt::Update(bool)
        {0x37D988,
         {0xFD, 0x7B, 0xBE, 0xA9, 0xF3, 0x0B, 0x00, 0xF9,
          0xFD, 0x03, 0x00, 0x91, 0xF3, 0x03, 0x00, 0xAA}},
        // GenericPrompt::Render()
        {0x37DACC,
         {0xFF, 0x43, 0x03, 0xD1, 0xEF, 0x3B, 0x04, 0x6D,
          0xED, 0x33, 0x05, 0x6D, 0xEB, 0x2B, 0x06, 0x6D}},
        // GenericPrompt::SetText(char const*, char const*, char const*,
        //                        char const*, char const*)
        {0x37DEFC,
         {0xFD, 0x7B, 0xBB, 0xA9, 0xFA, 0x67, 0x01, 0xA9,
          0xFD, 0x03, 0x00, 0x91, 0xF8, 0x5F, 0x02, 0xA9}},
    }};

struct RepentogonStaticWorldHandler {
    const char* owner;
    const char* name;
    lua_CFunction handler;
};

int RepentogonRoomGetCamera(lua_State* state);
int RepentogonCameraSetFocusPosition(lua_State* state);
int RepentogonCameraSnapToPosition(lua_State* state);
int RepentogonCameraIsPosVisible(lua_State* state);
int RepentogonCameraUpdate(lua_State* state);
int RepentogonGameGetGenericPrompt(lua_State* state);
int RepentogonGenericPromptInitialize(lua_State* state);
int RepentogonGenericPromptShow(lua_State* state);
int RepentogonGenericPromptIsActive(lua_State* state);
int RepentogonGenericPromptUpdate(lua_State* state);
int RepentogonGenericPromptRender(lua_State* state);
int RepentogonGenericPromptSetText(lua_State* state);
int RepentogonGenericPromptGetCurrentSelection(lua_State* state);
int RepentogonGenericPromptGetSubmittedSelection(lua_State* state);

// Camera and GenericPrompt handles are non-owning views. This tranche exposes
// Game's embedded GenericPrompt; standalone construction/copy and Sprite
// access are intentionally outside it.
inline constexpr std::array<RepentogonStaticWorldHandler, 14>
    kRepentogonStaticWorldHandlers = {{
        {"Room", "GetCamera", &RepentogonRoomGetCamera},
        {"Camera", "SetFocusPosition", &RepentogonCameraSetFocusPosition},
        {"Camera", "SnapToPosition", &RepentogonCameraSnapToPosition},
        {"Camera", "IsPosVisible", &RepentogonCameraIsPosVisible},
        {"Camera", "Update", &RepentogonCameraUpdate},
        {"Game", "GetGenericPrompt", &RepentogonGameGetGenericPrompt},
        {"GenericPrompt", "Initialize", &RepentogonGenericPromptInitialize},
        {"GenericPrompt", "Show", &RepentogonGenericPromptShow},
        {"GenericPrompt", "IsActive", &RepentogonGenericPromptIsActive},
        {"GenericPrompt", "Update", &RepentogonGenericPromptUpdate},
        {"GenericPrompt", "Render", &RepentogonGenericPromptRender},
        {"GenericPrompt", "SetText", &RepentogonGenericPromptSetText},
        {"GenericPrompt", "GetCurrentSelection",
         &RepentogonGenericPromptGetCurrentSelection},
        {"GenericPrompt", "GetSubmittedSelection",
         &RepentogonGenericPromptGetSubmittedSelection},
    }};

// Registers the two metatables and attaches the Room/Game owner methods.
int RegisterRepentogonStaticWorldApi(lua_State* state);

extern const RepentogonBatch kRepentogonStaticWorldBatch;
extern const RepentogonBatch kRepentogonGameStateApiBatch;
[[nodiscard]] const RepentogonBatch& StaticWorldBatch() noexcept;

#if !defined(__SWITCH__)
struct RepentogonStaticWorldNativeTestBindings {
    void (*cameraSetFocusPosition)(void*,
                                   const RepentogonStaticWorldVector&){};
    void (*cameraSnapToPosition)(void*,
                                 const RepentogonStaticWorldVector&){};
    bool (*cameraIsPosVisible)(void*,
                               const RepentogonStaticWorldVector&){};
    void (*cameraDoUpdate)(void*, bool){};
    void (*genericPromptInitialize)(void*, bool){};
    void (*genericPromptShow)(void*){};
    bool (*genericPromptIsActive)(const void*){};
    void (*genericPromptUpdate)(void*, bool){};
    void (*genericPromptRender)(void*){};
    void (*genericPromptSetText)(void*, const char*, const char*, const char*,
                                 const char*, const char*){};
    bool (*tryUnlock)(void*, std::int32_t){};
    void (*moveToRandomRoom)(void*, bool, std::uint32_t, void*){};
    bool (*devolveEnemy)(void*, void*){};
    void* (*spawnBombCrater)(void*, const RepentogonStaticWorldVector&, float){};
    bool (*shouldEraseEnemy)(const void*, std::int32_t, std::int32_t, std::int32_t){};
};

void SetRepentogonStaticWorldNativeTestBindings(
    RepentogonStaticWorldNativeTestBindings bindings) noexcept;
#endif

}  // namespace isaac::runtime
