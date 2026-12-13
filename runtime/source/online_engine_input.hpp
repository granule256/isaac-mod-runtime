#pragma once

#if __has_include("online_client_features.hpp")
#include "online_client_features.hpp"
#endif

// Optional deterministic local-co-op input seam.
//
// The default build is unchanged. Define ISAAC_RUNTIME_ONLINE_INPUT=1 only after a
// transport supplies frame-numbered controller data through SetFrameSource().

#ifndef ISAAC_RUNTIME_ONLINE_INPUT
#define ISAAC_RUNTIME_ONLINE_INPUT 0
#endif

#if ISAAC_RUNTIME_ONLINE_INPUT != 0 && ISAAC_RUNTIME_ONLINE_INPUT != 1
#error ISAAC_RUNTIME_ONLINE_INPUT must be 0 or 1
#endif

#include "infrastructure/call/engine_call_access.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "pc_ns_input_device_map.hpp"
#include "interfaces/lua/touch_mouse.hpp"
#include "runtime_constants.hpp"

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace isaac::runtime::online_engine_input {

inline constexpr bool kCompiledIn = ISAAC_RUNTIME_ONLINE_INPUT == 1;
inline constexpr std::size_t kPlayerSlotCount = 4;
inline constexpr std::uint32_t kEngineActionCount = 24;
inline constexpr std::uint32_t kButtonMask = (std::uint32_t{1} << 18u) - 1u;
inline constexpr std::uint32_t kActionMask = (std::uint32_t{1} << kEngineActionCount) - 1u;
// DeviceNX raw button 13 is R3/chat and button 14 is Plus. Those raw buttons
// and actions 12/13/16/17..23 are local UI controls. Movement actions 0..3
// stay shared.
inline constexpr std::uint32_t kChatButtonMask = 1u << 13u;
inline constexpr std::uint32_t kPauseButtonMask = 1u << 14u;
inline constexpr std::uint32_t kMenuActionMask =
    (1u << 12u) | (1u << 13u) | (1u << 16u) | (0x7Fu << 17u);
inline constexpr std::int16_t kMinimumAxis = -32767;
inline constexpr std::int16_t kMaximumAxis = 32767;
inline constexpr std::uint32_t kNoFrame = 0xFFFFFFFFu;

// These IDs are engine device IDs, not Npad IDs. The low 31 bits are distinct so
// the runtime's per-device input-edge tables cannot fold the two slots together.
inline constexpr std::array<std::uint32_t, kPlayerSlotCount> kVirtualControllerIds = {
    0x10000001u,
    0x10000002u,
    0x10000003u,
    0x10000004u,
};

struct ControllerFrame {
    // PC controller button state, codes 0..17.
    std::uint32_t buttons{};
    // Native KAGE action state, codes 0..23.
    std::uint32_t actions{};
    std::int16_t left_x{};
    std::int16_t left_y{};
    std::int16_t right_x{};
    std::int16_t right_y{};
};

struct PlayerPosition {
    float x{};
    float y{};
};

using LocalControllerTransform =
    ControllerFrame (*)(ControllerFrame raw, void* context) noexcept;

struct InputFrame {
    std::uint32_t frame{kNoFrame};
    std::array<ControllerFrame, kPlayerSlotCount> controllers{};
};

using EnsureControllerSlotsFn =
    bool (*)(void* game, std::uint32_t player_mask, void* context) noexcept;
using ClearControllerSlotsFn = void (*)(void* context) noexcept;
using PlaceSpawnedPlayerFn =
    bool (*)(void* game, void* player, std::uint32_t slot,
             void* context) noexcept;

// The platform owner installs this port after guarding its native entrypoints.
// Offline builds and paths never invoke the callbacks.
struct ControllerSlotPort {
    EnsureControllerSlotsFn ensure{};
    ClearControllerSlotsFn clear{};
    PlaceSpawnedPlayerFn place_spawned{};
    void* context{};
};

[[nodiscard]] inline ControllerFrame SanitizeSharedController(
    ControllerFrame frame) noexcept {
    frame.buttons &= ~(kChatButtonMask | kPauseButtonMask);
    frame.actions &= ~kMenuActionMask;
    return frame;
}

struct RunStartContract {
    RunStartContract() = default;

    RunStartContract(std::uint32_t seed, std::uint32_t mask,
                     const std::array<std::int32_t, kPlayerSlotCount>& types,
                     std::size_t local_player = 0) noexcept
        : start_seed(seed),
          player_mask(mask),
          player_types(types),
          local_player(static_cast<std::uint8_t>(local_player)),
          player_count(PlayerCountForMask(mask)) {}

    // Preserve the existing two-player attach call while the transport grows to
    // four slots independently.
    RunStartContract(std::uint32_t seed, std::uint32_t mask,
                     const std::array<std::int32_t, 2>& types,
                     std::size_t local_player = 0) noexcept
        : start_seed(seed), player_mask(mask), player_types{
              types[0], types[1], 0, 0},
          local_player(static_cast<std::uint8_t>(local_player)),
          player_count(PlayerCountForMask(mask)) {}

    [[nodiscard]] static constexpr std::uint8_t PlayerCountForMask(
        std::uint32_t mask) noexcept {
        return mask == 0x1u ? 1
             : mask == 0x3u ? 2
             : mask == 0x7u ? 3
             : mask == 0xFu ? 4
                            : 0;
    }

    // 1..UINT32_MAX, the value stored at Game + kGameSeedsStartSeedOffset.
    std::uint32_t start_seed{};
    // Consecutive slots from bit 0. Supported masks are 0x1, 0x3, 0x7, 0xF.
    std::uint32_t player_mask{};
    // Exact ePlayerType values. Missing slots are spawned through SpawnCoPlayer(type).
    std::array<std::int32_t, kPlayerSlotCount> player_types{};
    // The local client's post-transition canonical slot. Zero is also the
    // backward-compatible default for callers that do not need slot metadata.
    std::uint8_t local_player{};
    // Derived from player_mask. Zero keeps manually assembled legacy contracts
    // accepted and is normalized by SetRunStartContract().
    std::uint8_t player_count{};
};

enum class FrameStatus : std::uint8_t {
    Inactive,
    Waiting,
    Ready,
    Invalid,
    EngineUnavailable,
};

enum class RunStatus : std::uint8_t {
    NotConfigured,
    InvalidContract,
    WaitingForPlayers,
    SeedMismatch,
    PlayerTypeMismatch,
    CoopSpawnFailed,
    PlayerPlacementFailed,
    ControllerSlotUnavailable,
    ControllerSlotMismatch,
    ControllerLifecycleUnavailable,
    Matched,
};

struct StatusSnapshot {
    FrameStatus frame{FrameStatus::Inactive};
    RunStatus run{RunStatus::NotConfigured};
    std::uint32_t expected_frame{};
    std::uint32_t received_frame{kNoFrame};
    std::uint32_t source_misses{};
    std::uint32_t rejected_frames{};
    std::uint32_t injected_frames{};
};

extern "C" {
[[gnu::used]] inline std::array<std::uint32_t, 8> g_OnlineRunFailureState{};
[[gnu::used]] inline std::array<char, 32> g_OnlineRunFailureReason{};
// Retained across teardown: seed, frame, slot, expected/actual type, player,
// PlayerIndex, controller, parent and twin. Written only on a binding failure.
[[gnu::used]] inline std::array<std::uint64_t, 10> g_OnlinePlayerTypeMismatch{};
}

// Called once after the native KAGE::Input::Manager::Poll returns. The provider
// must be game-thread safe and idempotent: the same expected frame may be asked
// for more than once when the host is waiting or rendering without an Update.
using FrameSource = bool (*)(std::uint32_t expected_frame, InputFrame* frame,
                             void* context) noexcept;

[[nodiscard]] inline bool ValidControllerFrame(const ControllerFrame& frame) noexcept {
    return (frame.buttons & ~kButtonMask) == 0u &&
           (frame.actions & ~kActionMask) == 0u &&
           frame.left_x >= kMinimumAxis && frame.left_x <= kMaximumAxis &&
           frame.left_y >= kMinimumAxis && frame.left_y <= kMaximumAxis &&
           frame.right_x >= kMinimumAxis && frame.right_x <= kMaximumAxis &&
           frame.right_y >= kMinimumAxis && frame.right_y <= kMaximumAxis;
}

[[nodiscard]] inline bool ValidInputFrame(const InputFrame& frame) noexcept {
    if (frame.frame == kNoFrame) {
        return false;
    }
    for (const ControllerFrame& controller : frame.controllers) {
        if (!ValidControllerFrame(controller)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool ValidRunStartContract(const RunStartContract& contract) noexcept {
    if (contract.start_seed == 0u ||
        (contract.player_mask != 0x1u && contract.player_mask != 0x3u &&
         contract.player_mask != 0x7u && contract.player_mask != 0xFu)) {
        return false;
    }
    const auto player_count =
        RunStartContract::PlayerCountForMask(contract.player_mask);
    if ((contract.player_count != 0 &&
         contract.player_count != player_count) ||
        contract.local_player >= player_count)
        return false;
    for (std::size_t index = 0; index < kPlayerSlotCount; ++index) {
        if ((contract.player_mask & (std::uint32_t{1} << index)) != 0u &&
            contract.player_types[index] < 0) {
            return false;
        }
    }
    return true;
}

namespace detail {

inline constexpr std::uintptr_t kDeviceActiveOffset = 0x0C;
inline constexpr std::uintptr_t kDeviceEnabledOffset = 0x0D;
inline constexpr std::uintptr_t kDeviceActionCountOffset = 0x1C;
inline constexpr std::uintptr_t kDeviceButtonsCurrentOffset = 0x30;
inline constexpr std::uintptr_t kDeviceButtonsPreviousOffset = 0x38;
inline constexpr std::uintptr_t kDeviceDirectionsCurrentOffset = 0x40;
inline constexpr std::uintptr_t kDeviceDirectionsPreviousOffset = 0x48;
inline constexpr std::uintptr_t kDeviceActionCurrentPointerOffset = 0xD0;
inline constexpr std::uintptr_t kDeviceActionPreviousPointerOffset = 0xD8;
inline constexpr std::uintptr_t kDeviceLeftStickOffset = 0x48C;
inline constexpr std::uintptr_t kDeviceRightStickOffset = 0x494;
inline constexpr std::size_t kDeviceGamepadSize = 0x4C8;

inline constexpr std::uintptr_t kManagerDeviceBeginOffset = 0x08;
inline constexpr std::uintptr_t kManagerDeviceEndOffset = 0x10;
inline constexpr std::uintptr_t kManagerDeviceCapacityOffset = 0x18;

inline constexpr std::uintptr_t kDeviceGamepadCtorOffset = 0x4FBD60;
inline constexpr std::uintptr_t kDeviceNXInitializeOffset = 0x4FC5AC;
inline constexpr std::uintptr_t kManagerAddDeviceOffset = 0x4FB598;
inline constexpr std::uintptr_t kSpawnCoPlayerTypeOffset = 0x43D0F0;
inline constexpr std::uintptr_t kInitCoPlayerPostLevelStatsOffset = 0x29BA8C;
inline constexpr std::uintptr_t kSetControllerIndexOffset = 0x29B6FC;
inline constexpr std::uintptr_t kManagerGameTickOffset = 0x36D40;
inline constexpr std::uintptr_t kManagerGameTickBranchOffset = 0x3F9048;
inline constexpr std::array<std::uint8_t, 16> kManagerGameTickBranchGuard = {
    0x88, 0x82, 0x73, 0x39, 0x08, 0x02, 0x00, 0x37,
    0xC0, 0x02, 0x40, 0xF9, 0x5F, 0x0E, 0x0A, 0x94,
};

inline constexpr std::array<std::uint8_t, 16> kDeviceGamepadCtorGuard = {
    0xFD, 0x7B, 0xBE, 0xA9, 0xF3, 0x0B, 0x00, 0xF9,
    0xFD, 0x03, 0x00, 0x91, 0xF3, 0x03, 0x00, 0xAA,
};
inline constexpr std::array<std::uint8_t, 16> kDeviceNXInitializeGuard = {
    0x28, 0x00, 0x40, 0xB9, 0x08, 0x08, 0x00, 0xB9,
    0xFF, 0x15, 0x06, 0x14, 0xFD, 0x7B, 0xBF, 0xA9,
};
inline constexpr std::array<std::uint8_t, 16> kManagerAddDeviceGuard = {
    0xFD, 0x7B, 0xBB, 0xA9, 0xFA, 0x67, 0x01, 0xA9,
    0xFD, 0x03, 0x00, 0x91, 0xF8, 0x5F, 0x02, 0xA9,
};
inline constexpr std::array<std::uint8_t, 16> kSpawnCoPlayerTypeGuard = {
    0xFD, 0x7B, 0xBB, 0xA9, 0xFA, 0x67, 0x01, 0xA9,
    0xFD, 0x03, 0x00, 0x91, 0xF8, 0x5F, 0x02, 0xA9,
};
inline constexpr std::array<std::uint8_t, 16> kInitCoPlayerPostLevelStatsGuard = {
    0xFF, 0x83, 0x03, 0xD1, 0xFD, 0x7B, 0x08, 0xA9,
    0xFD, 0x03, 0x02, 0x91, 0xFC, 0x6F, 0x09, 0xA9,
};
inline constexpr std::array<std::uint8_t, 16> kSetControllerIndexGuard = {
    0xFD, 0x7B, 0xBC, 0xA9, 0xF7, 0x0B, 0x00, 0xF9,
    0xFD, 0x03, 0x00, 0x91, 0xF6, 0x57, 0x02, 0xA9,
};

inline std::uintptr_t g_image_base{};
inline bool g_image_bound{};
inline FrameSource g_source{};
inline void* g_source_context{};
inline RunStartContract g_run_contract{};
inline bool g_run_contract_configured{};
inline bool g_leaving_online_run{};
inline std::atomic<bool> g_online_input_lifecycle_ready{};
inline FrameStatus g_frame_status{FrameStatus::Inactive};
inline RunStatus g_run_status{RunStatus::NotConfigured};
inline bool g_frame_ready{};
inline bool g_update_admitted{};
inline bool g_interpolation_allowed{};
inline bool g_interpolation_admitted{};
inline bool g_input_cadence_60hz{};
inline bool g_interpolation_pending{};
enum class GameTick { Unknown, Update, Interpolate };
inline GameTick g_game_tick{GameTick::Unknown};
inline GameTick g_expected_simulation_phase{GameTick::Update};
inline std::uint32_t g_expected_frame{};
inline std::uint32_t g_received_frame{kNoFrame};
inline std::uint32_t g_source_misses{};
inline std::uint32_t g_rejected_frames{};
inline std::uint32_t g_injected_frames{};
inline InputFrame g_ready_frame{};
inline void* g_manager{};
inline std::array<std::array<std::uint8_t, kDeviceGamepadSize>, kPlayerSlotCount>
    g_virtual_device_storage{};
inline std::array<bool, kPlayerSlotCount> g_virtual_constructed{};
inline std::array<bool, kPlayerSlotCount> g_virtual_initialized{};
inline bool g_virtual_entries_present{};
inline std::array<bool, kPlayerSlotCount> g_coop_spawn_attempted{};
inline std::array<bool, kPlayerSlotCount> g_coop_spawn_placed{};
inline std::array<bool, kPlayerSlotCount> g_coop_spawn_initialized{};
inline std::array<bool, kPlayerSlotCount> g_coop_initial_type_validated{};
inline ControllerSlotPort g_controller_slot_port{};
inline bool g_controller_slots_ready{};

inline std::array<std::uint64_t, kPlayerSlotCount> g_last_buttons{};
inline std::array<std::uint64_t, kPlayerSlotCount> g_last_directions{};
inline std::array<ControllerFrame, kPlayerSlotCount> g_last_controllers{};

struct MutedDevice {
    std::uintptr_t device{};
    std::uint8_t enabled{};
};
inline std::array<MutedDevice, 16> g_muted_devices{};
inline std::size_t g_muted_count{};
inline LocalControllerTransform g_local_controller_transform{};
inline void* g_local_controller_transform_context{};
inline std::uintptr_t g_local_controller_device{};

[[nodiscard]] inline std::uintptr_t VirtualDevice(std::size_t slot) noexcept {
    return engine_memory::AddressOf(g_virtual_device_storage[slot].data());
}

template <std::size_t N>
[[nodiscard]] inline bool GuardImage(std::uintptr_t base, std::uintptr_t offset,
                                     const std::array<std::uint8_t, N>& bytes) noexcept {
    const std::uintptr_t address = base + offset;
    return engine_memory::EngineMemoryReadable(address, N) &&
           std::memcmp(engine_memory::AsObject(address), bytes.data(), N) == 0;
}

template <typename T>
[[nodiscard]] inline bool Read(std::uintptr_t address, T& value) noexcept {
    return engine_memory::ReadAt(address, &value, &engine_memory::EngineMemoryReadable);
}

template <typename T>
[[nodiscard]] inline bool Write(std::uintptr_t address, const T& value) noexcept {
    return engine_memory::WriteAt(address, value, &engine_memory::EngineMemoryWritable);
}

inline void ResetFrameState() noexcept {
    g_frame_status = FrameStatus::Inactive;
    g_frame_ready = false;
    g_update_admitted = false;
    g_interpolation_allowed = false;
    g_interpolation_admitted = false;
    g_game_tick = GameTick::Unknown;
    g_expected_simulation_phase = GameTick::Update;
    g_interpolation_pending = false;
    g_expected_frame = 0;
    g_received_frame = kNoFrame;
    g_source_misses = 0;
    g_rejected_frames = 0;
    g_injected_frames = 0;
    g_ready_frame = {};
    g_last_buttons.fill(0);
    g_last_directions.fill(0);
    g_last_controllers.fill({});
    g_local_controller_device = 0;
}

inline void RestoreMutedDevices() noexcept {
    if constexpr (kCompiledIn) {
        for (std::size_t index = 0; index < g_muted_count; ++index) {
            const MutedDevice& muted = g_muted_devices[index];
            if (muted.device != 0) {
                static_cast<void>(Write(muted.device + kDeviceEnabledOffset, muted.enabled));
            }
        }
        g_muted_count = 0;
    }
}

[[nodiscard]] inline bool ReadManagerEntries(
    std::uintptr_t manager, std::uintptr_t& begin, std::uintptr_t& end,
    std::uintptr_t& capacity) noexcept {
    return manager != 0 &&
           Read(manager + kManagerDeviceBeginOffset, begin) &&
           Read(manager + kManagerDeviceEndOffset, end) &&
           Read(manager + kManagerDeviceCapacityOffset, capacity) &&
           begin != 0 && end >= begin && capacity >= end;
}

inline bool IsVirtualDevice(std::uintptr_t device) noexcept {
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if (device == VirtualDevice(slot)) {
            return true;
        }
    }
    return false;
}

inline void RemoveVirtualEntries(std::uintptr_t manager) noexcept {
    if constexpr (!kCompiledIn) {
        return;
    }
    std::uintptr_t begin{};
    std::uintptr_t end{};
    std::uintptr_t capacity{};
    if (!ReadManagerEntries(manager, begin, end, capacity)) {
        g_virtual_entries_present = false;
        return;
    }
    const std::size_t count = static_cast<std::size_t>(end - begin) / sizeof(std::uintptr_t);
    if (count > 32u) {
        return;
    }
    std::array<std::uintptr_t, 32> entries{};
    std::size_t kept = 0;
    for (std::size_t index = 0; index < count; ++index) {
        std::uintptr_t device = 0;
        if (!Read(begin + index * sizeof(std::uintptr_t), device)) {
            return;
        }
        if (!IsVirtualDevice(device)) {
            entries[kept++] = device;
        }
    }
    if (kept != count) {
        for (std::size_t index = 0; index < kept; ++index) {
            if (!Write(begin + index * sizeof(std::uintptr_t), entries[index])) {
                return;
            }
        }
        static_cast<void>(Write(manager + kManagerDeviceEndOffset,
                                begin + kept * sizeof(std::uintptr_t)));
    }
    g_virtual_entries_present = false;
}

inline bool AppendVirtualEntry(std::uintptr_t manager, std::uintptr_t device) noexcept {
    std::uintptr_t begin{};
    std::uintptr_t end{};
    std::uintptr_t capacity{};
    if (ReadManagerEntries(manager, begin, end, capacity) &&
        end + sizeof(std::uintptr_t) <= capacity) {
        if (!Write(end, device) ||
            !Write(manager + kManagerDeviceEndOffset, end + sizeof(std::uintptr_t))) {
            return false;
        }
        return true;
    }

    using AddDeviceFn = void (*)(void*, void*);
    const auto add = engine_call::AsFunction<AddDeviceFn>(
        g_image_base + kManagerAddDeviceOffset);
    add(engine_memory::AsObject(manager), engine_memory::AsObject(device));
    return true;
}

[[nodiscard]] inline bool EnsureVirtualDevices(std::uintptr_t manager) noexcept {
    using ConstructFn = void (*)(void*);
    using InitializeFn = bool (*)(void*, void*);
    const auto construct = engine_call::AsFunction<ConstructFn>(
        g_image_base + kDeviceGamepadCtorOffset);
    const auto initialize = engine_call::AsFunction<InitializeFn>(
        g_image_base + kDeviceNXInitializeOffset);

    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        const std::uintptr_t device = VirtualDevice(slot);
        if (!g_virtual_constructed[slot]) {
            construct(engine_memory::AsObject(device));
            g_virtual_constructed[slot] = true;
        }
        if (!g_virtual_initialized[slot]) {
            std::uint32_t id = kVirtualControllerIds[slot];
            if (!initialize(engine_memory::AsObject(device), &id) ||
                !Write(device + 0x08u, id)) {
                return false;
            }
            g_virtual_initialized[slot] = true;
        }
        if (!AppendVirtualEntry(manager, device)) {
            return false;
        }
    }
    g_virtual_entries_present = true;
    return true;
}

inline void ArrangeVirtualDevices(std::uintptr_t manager) noexcept {
    std::uintptr_t begin{};
    std::uintptr_t end{};
    std::uintptr_t capacity{};
    if (!ReadManagerEntries(manager, begin, end, capacity)) {
        return;
    }
    const std::size_t count = static_cast<std::size_t>(end - begin) / sizeof(std::uintptr_t);
    if (count > 32u) {
        return;
    }

    std::array<std::uintptr_t, 32> input{};
    std::array<std::uintptr_t, 32> ordered{};
    for (std::size_t index = 0; index < count; ++index) {
        if (!Read(begin + index * sizeof(std::uintptr_t), input[index])) {
            return;
        }
    }
    std::size_t output = 0;
    for (const std::uintptr_t device : input) {
        if (output == count) break;
        std::uint32_t id = 1;
        if (!Read(device + 0x08u, id)) continue;
        if (id == kNsTouchscreenDeviceId) {
            ordered[output++] = device;
        }
    }
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        ordered[output++] = VirtualDevice(slot);
    }
    for (std::size_t index = 0; index < count; ++index) {
        const std::uintptr_t device = input[index];
        if (IsVirtualDevice(device)) {
            continue;
        }
        std::uint32_t id = 1;
        if (Read(device + 0x08u, id) && id == kNsTouchscreenDeviceId) {
            continue;
        }
        if (output < ordered.size()) {
            ordered[output++] = device;
        }
    }
    for (std::size_t index = 0; index < output; ++index) {
        static_cast<void>(Write(begin + index * sizeof(std::uintptr_t), ordered[index]));
    }
}

inline void MuteOtherDevices(std::uintptr_t manager) noexcept {
    RestoreMutedDevices();
    std::uintptr_t begin{};
    std::uintptr_t end{};
    std::uintptr_t capacity{};
    if (!ReadManagerEntries(manager, begin, end, capacity)) {
        return;
    }
    const std::size_t count = static_cast<std::size_t>(end - begin) / sizeof(std::uintptr_t);
    for (std::size_t index = 0; index < count && g_muted_count < g_muted_devices.size();
         ++index) {
        std::uintptr_t device = 0;
        std::uint32_t id = 1;
        std::uint8_t enabled = 0;
        if (!Read(begin + index * sizeof(std::uintptr_t), device) ||
            device == 0 || IsVirtualDevice(device) ||
            !Read(device + 0x08u, id) || id == kNsTouchscreenDeviceId ||
            !Read(device + kDeviceEnabledOffset, enabled)) {
            continue;
        }
        if (Write(device + kDeviceEnabledOffset, std::uint8_t{0})) {
            g_muted_devices[g_muted_count++] = MutedDevice{device, enabled};
        }
    }
}

[[nodiscard]] inline std::uint64_t DirectionBits(const ControllerFrame& controller) noexcept {
    constexpr std::int16_t kThreshold = 6553;
    std::uint64_t bits = 0;
    if (controller.left_x < -kThreshold) bits |= 0x01u;
    if (controller.left_x > kThreshold) bits |= 0x02u;
    if (controller.left_y < -kThreshold) bits |= 0x04u;
    if (controller.left_y > kThreshold) bits |= 0x08u;
    if (controller.right_x < -kThreshold) bits |= 0x10u;
    if (controller.right_x > kThreshold) bits |= 0x20u;
    if (controller.right_y < -kThreshold) bits |= 0x40u;
    if (controller.right_y > kThreshold) bits |= 0x80u;
    return bits;
}

[[nodiscard]] inline std::array<float, kEngineActionCount> ControllerActions(
    const ControllerFrame& controller) noexcept {
    std::array<float, kEngineActionCount> values{};
    for (std::uint32_t action = 0; action < kEngineActionCount; ++action)
        values[action] = (controller.actions & (std::uint32_t{1} << action)) ? 1.0f : 0.0f;
    const auto axis = [&values](std::size_t negative, std::int16_t value) {
        const auto magnitude = value < 0 ? -static_cast<int>(value) : value;
        if (magnitude < 6553) return;
        auto& action = values[negative + (value > 0)];
        if (action == 0.0f) action = static_cast<float>(magnitude) / 32767.0f;
    };
    axis(0, controller.left_x);
    axis(2, controller.left_y);
    axis(4, controller.right_x);
    axis(6, controller.right_y);
    for (std::size_t direction = 0; direction < 4; ++direction)
        if (values[17 + direction] == 0.0f) values[17 + direction] = values[direction];
    return values;
}

inline bool WriteController(std::size_t slot, const ControllerFrame& controller) noexcept {
    const std::uintptr_t device = VirtualDevice(slot);
    const std::uint64_t directions = DirectionBits(controller);
    if (!Write(device + 0x08u, kVirtualControllerIds[slot]) ||
        !Write(device + kDeviceActiveOffset, std::uint8_t{1}) ||
        !Write(device + kDeviceEnabledOffset, std::uint8_t{1}) ||
        !Write(device + kDeviceButtonsPreviousOffset, g_last_buttons[slot]) ||
        !Write(device + kDeviceButtonsCurrentOffset,
               static_cast<std::uint64_t>(controller.buttons)) ||
        !Write(device + kDeviceDirectionsPreviousOffset, g_last_directions[slot]) ||
        !Write(device + kDeviceDirectionsCurrentOffset, directions) ||
        !Write(device + kDeviceLeftStickOffset,
               static_cast<float>(controller.left_x) / 32767.0f) ||
        !Write(device + kDeviceLeftStickOffset + sizeof(float),
               static_cast<float>(controller.left_y) / 32767.0f) ||
        !Write(device + kDeviceRightStickOffset,
               static_cast<float>(controller.right_x) / 32767.0f) ||
        !Write(device + kDeviceRightStickOffset + sizeof(float),
               static_cast<float>(controller.right_y) / 32767.0f)) {
        return false;
    }

    std::uintptr_t currentValues{};
    std::uintptr_t previousValues{};
    if (!Read(device + kDeviceActionCurrentPointerOffset, currentValues) ||
        !Read(device + kDeviceActionPreviousPointerOffset, previousValues) ||
        currentValues == 0 || previousValues == 0) {
        return false;
    }
    const auto current = ControllerActions(controller);
    const auto previous = ControllerActions(g_last_controllers[slot]);
    constexpr std::size_t kBytes = kEngineActionCount * sizeof(float);
    if (!engine_memory::EngineMemoryWritable(currentValues, kBytes) ||
        !engine_memory::EngineMemoryWritable(previousValues, kBytes)) {
        return false;
    }
    std::memcpy(engine_memory::AsObject(currentValues), current.data(), kBytes);
    std::memcpy(engine_memory::AsObject(previousValues), previous.data(), kBytes);

    return true;
}

[[nodiscard]] inline GameTick ReadGameTick() noexcept {
    std::uintptr_t managerSlot{}, manager{};
    std::uint32_t tick{};
    if (!g_image_bound ||
        !Read(g_image_base + kGameManagerGlobalSlotOffset, managerSlot) ||
        !Read(managerSlot, manager) || !manager ||
        !Read(manager + kManagerGameTickOffset, tick)) {
        return GameTick::Unknown;
    }
    return tick & 1u ? GameTick::Interpolate : GameTick::Update;
}

[[nodiscard]] inline const std::array<ControllerFrame, kPlayerSlotCount>&
ControllersForGameTick() noexcept {
    if (g_input_cadence_60hz) {
        if (!g_leaving_online_run && g_frame_ready &&
            g_game_tick == g_expected_simulation_phase) {
            return g_ready_frame.controllers;
        }
        return g_last_controllers;
    }
    // The native interpolation step updates players too. Keep the last
    // committed pad on that step, even if the next pair is already buffered.
    if (g_game_tick == GameTick::Interpolate && g_interpolation_allowed)
        return g_last_controllers;
    if (g_game_tick == GameTick::Update && g_frame_ready)
        return g_ready_frame.controllers;
    static constexpr std::array<ControllerFrame, kPlayerSlotCount> neutral{};
    return neutral;
}

[[nodiscard]] inline bool InjectFrame() noexcept {
    const auto& controllers = ControllersForGameTick();
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if (!WriteController(slot, controllers[slot])) {
            return false;
        }
    }
    ++g_injected_frames;
    return true;
}

[[nodiscard]] inline bool PollFrame() noexcept {
    InputFrame candidate{};
    if (g_source(g_expected_frame, &candidate, g_source_context)) {
        if (!ValidInputFrame(candidate) || candidate.frame != g_expected_frame) {
            ++g_rejected_frames;
            if (!g_frame_ready) {
                g_frame_status = FrameStatus::Invalid;
            }
            return g_frame_ready;
        }
        for (ControllerFrame& controller : candidate.controllers) {
            controller = SanitizeSharedController(controller);
        }
        g_ready_frame = candidate;
        g_received_frame = candidate.frame;
        g_frame_ready = true;
        g_frame_status = FrameStatus::Ready;
        return true;
    }

    ++g_source_misses;
    if (!g_frame_ready) {
        g_frame_status = FrameStatus::Waiting;
    }
    return g_frame_ready;
}

struct PlayerSlotMap {
    std::array<std::uintptr_t, kPlayerSlotCount> players{};
    std::array<bool, kPlayerSlotCount> present{};
};

inline constexpr std::uint32_t kSubPlayerIndexMask = 0x80000000u;

// Jacob/Esau both occupy ordinary native indices. Like IsCoopPlay, count the
// lower-index member of a reciprocal twin pair once, then compact logical
// controller slots without rewriting the engine's physical PlayerIndex.
template <typename Reader>
[[nodiscard]] inline bool ReadPlayerSlotMap(std::uintptr_t gameAddress,
                                            PlayerSlotMap& slots,
                                            const Reader& read) noexcept {
    slots = {};
    std::uintptr_t begin{};
    std::uintptr_t end{};
    if (!read(gameAddress + kGamePlayerArrayBeginOffset, begin) ||
        !read(gameAddress + kGamePlayerArrayEndOffset, end) || end < begin ||
        (end - begin) % sizeof(std::uintptr_t) != 0u ||
        (end - begin) / sizeof(std::uintptr_t) > kEnginePlayerMaximumCount ||
        (begin == 0 && end != 0)) {
        return false;
    }

    const std::size_t count =
        static_cast<std::size_t>(end - begin) / sizeof(std::uintptr_t);
    std::array<bool, kEnginePlayerMaximumCount> seen{};
    std::size_t slot{};
    for (std::size_t index = 0; index < count; ++index) {
        std::uintptr_t player = 0;
        std::uint32_t playerIndex = 0;
        if (!read(begin + index * sizeof(std::uintptr_t), player) ||
            player == 0 ||
            !read(player + kEntityPlayerIndexOffset, playerIndex)) {
            return false;
        }
        if ((playerIndex & kSubPlayerIndexMask) != 0u) {
            continue;
        }
        if (playerIndex >= seen.size() || seen[playerIndex]) {
            return false;
        }
        seen[playerIndex] = true;
        std::uintptr_t twin{};
        if (!read(player + kEntityPlayerTwinOffset, twin)) return false;
        if (twin != 0u) {
            std::uint32_t twinIndex{};
            std::uintptr_t reciprocal{};
            if (!read(twin + kEntityPlayerIndexOffset, twinIndex) ||
                !read(twin + kEntityPlayerTwinOffset, reciprocal) ||
                reciprocal != player || twinIndex == playerIndex) {
                return false;
            }
            if (twinIndex < playerIndex) continue;
        }
        if (slot == kPlayerSlotCount) return false;
        slots.players[slot] = player;
        slots.present[slot++] = true;
    }
    return true;
}

[[nodiscard]] inline bool ReadPlayerSlotMap(std::uintptr_t gameAddress,
                                            PlayerSlotMap& slots) noexcept {
    return ReadPlayerSlotMap(gameAddress, slots,
        [](std::uintptr_t address, auto& value) noexcept {
            return Read(address, value);
        });
}

inline void ClearControllerSlotMapping() noexcept {
    if (g_controller_slots_ready &&
        g_controller_slot_port.clear != nullptr) {
        g_controller_slot_port.clear(g_controller_slot_port.context);
    }
    g_controller_slots_ready = false;
}

[[nodiscard]] inline bool BindPlayersForContract(void* game) noexcept {
    if (!g_run_contract_configured) {
        return true;
    }
    if (game == nullptr) {
        return false;
    }
    if (!ValidRunStartContract(g_run_contract)) {
        g_run_status = RunStatus::InvalidContract;
        return false;
    }

    const std::uintptr_t gameAddress = engine_memory::AddressOf(game);
    std::uint32_t seed = 0;
    if (!Read(gameAddress + kGameSeedsObjectOffset + kSeedsStartSeedOffset,
              seed) ||
        seed != g_run_contract.start_seed) {
        g_run_status = RunStatus::SeedMismatch;
        return false;
    }

    PlayerSlotMap slots{};
    if (!ReadPlayerSlotMap(gameAddress, slots) || !slots.present[0]) {
        g_run_status = RunStatus::WaitingForPlayers;
        return false;
    }

    using SpawnFn = void* (*)(void*, std::int32_t);
    using SetControllerFn = void (*)(void*, std::uint32_t, bool);
    const auto spawn = engine_call::AsFunction<SpawnFn>(
        g_image_base + kSpawnCoPlayerTypeOffset);
    const auto setController = engine_call::AsFunction<SetControllerFn>(
        g_image_base + kSetControllerIndexOffset);
    const auto assignHud = engine_call::AsFunction<void (*)(void*)>(
        g_image_base + kApi200HUDAssignPlayerHUDsOffset);
    const auto initPostLevelStats = engine_call::AsFunction<void (*)(void*)>(
        g_image_base + kInitCoPlayerPostLevelStatsOffset);

    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if ((g_run_contract.player_mask & (std::uint32_t{1} << slot)) == 0u) {
            continue;
        }
        if (!slots.present[slot]) {
            if (g_coop_spawn_attempted[slot]) {
                g_run_status = RunStatus::CoopSpawnFailed;
                return false;
            }
            g_coop_spawn_attempted[slot] = true;
            if (spawn(engine_memory::AsObject(
                          gameAddress + kGamePlayerManagerOffset),
                      g_run_contract.player_types[slot]) == nullptr ||
                !ReadPlayerSlotMap(gameAddress, slots) ||
                !slots.present[slot]) {
                g_run_status = RunStatus::CoopSpawnFailed;
                return false;
            }
        }

        if (!g_coop_initial_type_validated[slot]) {
            std::uint32_t playerType = 0;
            if (!Read(slots.players[slot] + kEntityPlayerTypeOffset,
                      playerType)) {
                g_run_status = RunStatus::WaitingForPlayers;
                return false;
            }
            if (playerType != static_cast<std::uint32_t>(
                                  g_run_contract.player_types[slot])) {
                std::uint32_t index{}, controller{};
                std::uintptr_t parent{}, twin{};
                const auto player = slots.players[slot];
                (void)Read(player + kEntityPlayerIndexOffset, index);
                (void)Read(player + kEntityPlayerControllerIndexOffset, controller);
                (void)Read(player + kEntityParentOffset, parent);
                (void)Read(player + kEntityPlayerTwinOffset, twin);
                g_OnlinePlayerTypeMismatch = {
                    g_run_contract.start_seed, g_expected_frame, slot,
                    static_cast<std::uint32_t>(g_run_contract.player_types[slot]),
                    playerType, player, index, controller, parent, twin,
                };
                g_run_status = RunStatus::PlayerTypeMismatch;
                return false;
            }
        }

        g_coop_initial_type_validated[slot] = true;
    }

    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if ((g_run_contract.player_mask & (std::uint32_t{1} << slot)) == 0u) {
            continue;
        }
        std::uint32_t assigned = 0;
        if (!Read(slots.players[slot] + kEntityPlayerControllerIndexOffset,
                  assigned)) {
            g_run_status = RunStatus::WaitingForPlayers;
            return false;
        }
        if (assigned != kVirtualControllerIds[slot]) {
            setController(engine_memory::AsObject(slots.players[slot]),
                          kVirtualControllerIds[slot], true);
        }
    }

    // SpawnCoPlayer constructs and registers the entity but has no position
    // parameter. Native co-op joins place the new player once through
    // PlayerManager::GetSpawnPosition using the local primary player's
    // position as the search origin.
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if ((g_run_contract.player_mask & (std::uint32_t{1} << slot)) == 0u ||
            !g_coop_spawn_attempted[slot] ||
            g_coop_spawn_placed[slot]) {
            continue;
        }
        if (g_controller_slot_port.place_spawned == nullptr) {
            g_run_status = RunStatus::ControllerSlotUnavailable;
            return false;
        }
        if (!g_controller_slot_port.place_spawned(
                game, engine_memory::AsObject(slots.players[slot]),
                static_cast<std::uint32_t>(slot),
                g_controller_slot_port.context)) {
            g_run_status = RunStatus::PlayerPlacementFailed;
            return false;
        }
        g_coop_spawn_placed[slot] = true;
    }

    // Rebuild the stale controller-to-playerSlot table only after the full
    // contracted player set exists. Register virtual IDs in managed-slot
    // order and assign the HUD once; repeated updates and transformations
    // must preserve this mapping.
    if (!g_controller_slots_ready) {
        if (g_controller_slot_port.ensure == nullptr ||
            g_controller_slot_port.clear == nullptr) {
            g_run_status = RunStatus::ControllerSlotUnavailable;
            return false;
        }
        if (!g_controller_slot_port.ensure(
                game, g_run_contract.player_mask,
                g_controller_slot_port.context)) {
            g_run_status = RunStatus::ControllerSlotMismatch;
            return false;
        }
        assignHud(engine_memory::AsObject(gameAddress + kGameHudObjectOffset));
        g_controller_slots_ready = true;
    }

    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if ((g_run_contract.player_mask & (std::uint32_t{1} << slot)) == 0u ||
            !g_coop_spawn_attempted[slot] ||
            g_coop_spawn_initialized[slot]) {
            continue;
        }
        initPostLevelStats(engine_memory::AsObject(slots.players[slot]));
        g_coop_spawn_initialized[slot] = true;
    }

    g_run_status = RunStatus::Matched;
    return true;
}

inline void DeactivateNative() noexcept {
    if constexpr (kCompiledIn) {
        detail::ClearControllerSlotMapping();
        RestoreMutedDevices();
        if (g_manager != nullptr) {
            RemoveVirtualEntries(engine_memory::AddressOf(g_manager));
        }
        g_manager = nullptr;
    }
}

} // namespace detail

[[nodiscard]] inline bool BindEngineImage(std::uintptr_t imageBase) noexcept {
    if constexpr (!kCompiledIn) {
        static_cast<void>(imageBase);
        return true;
    } else {
#if defined(__SWITCH__)
        if (imageBase == 0 ||
            !detail::GuardImage(imageBase, detail::kDeviceGamepadCtorOffset,
                                detail::kDeviceGamepadCtorGuard) ||
            !detail::GuardImage(imageBase, detail::kDeviceNXInitializeOffset,
                                detail::kDeviceNXInitializeGuard) ||
            !detail::GuardImage(imageBase, detail::kManagerAddDeviceOffset,
                                detail::kManagerAddDeviceGuard) ||
            !detail::GuardImage(imageBase, detail::kSpawnCoPlayerTypeOffset,
                                detail::kSpawnCoPlayerTypeGuard) ||
            !detail::GuardImage(imageBase, detail::kInitCoPlayerPostLevelStatsOffset,
                                detail::kInitCoPlayerPostLevelStatsGuard) ||
            !detail::GuardImage(imageBase, kApi200HUDAssignPlayerHUDsOffset,
                                kApi200HUDAssignPlayerHUDsExpectedBytes) ||
            !detail::GuardImage(imageBase, detail::kSetControllerIndexOffset,
                                detail::kSetControllerIndexGuard) ||
            !detail::GuardImage(imageBase, detail::kManagerGameTickBranchOffset,
                                detail::kManagerGameTickBranchGuard)) {
            detail::g_image_bound = false;
            return false;
        }
#else
        static_cast<void>(imageBase);
#endif
        detail::g_image_base = imageBase;
        detail::g_image_bound = true;
        return true;
    }
}

inline void SetControllerSlotPort(const ControllerSlotPort& port) noexcept {
    if constexpr (kCompiledIn) {
        detail::ClearControllerSlotMapping();
        if (port.ensure == nullptr || port.clear == nullptr ||
            port.place_spawned == nullptr) {
            detail::g_controller_slot_port = {};
            return;
        }
        detail::g_controller_slot_port = port;
    } else {
        static_cast<void>(port);
    }
}

inline void SetFrameSource(FrameSource source, void* context) noexcept {
    if constexpr (kCompiledIn) {
        detail::DeactivateNative();
        g_TouchMouseOnline = source != nullptr;
        g_TouchMouse.Cancel(true);
        detail::g_source = source;
        detail::g_source_context = context;
        detail::ResetFrameState();
        detail::g_coop_spawn_attempted.fill(false);
        detail::g_coop_spawn_placed.fill(false);
        detail::g_coop_spawn_initialized.fill(false);
        detail::g_coop_initial_type_validated.fill(false);
        detail::g_frame_status = source != nullptr ? FrameStatus::Waiting
                                                   : FrameStatus::Inactive;
    } else {
        static_cast<void>(source);
        static_cast<void>(context);
    }
}

inline void SetInputCadence60Hz(bool enabled) noexcept {
    if constexpr (kCompiledIn) {
        if (detail::g_input_cadence_60hz == enabled) return;
        detail::g_input_cadence_60hz = enabled;
        detail::ResetFrameState();
        detail::g_frame_status =
            detail::g_source != nullptr ? FrameStatus::Waiting
                                        : FrameStatus::Inactive;
    } else {
        static_cast<void>(enabled);
    }
}

[[nodiscard]] inline bool InputCadence60Hz() noexcept {
    return kCompiledIn && detail::g_input_cadence_60hz;
}

inline void ClearFrameSource() noexcept {
    SetFrameSource(nullptr, nullptr);
}

inline void SetLocalControllerTransform(
    LocalControllerTransform transform, void* context) noexcept {
    if constexpr (kCompiledIn) {
        detail::g_local_controller_transform = transform;
        detail::g_local_controller_transform_context = context;
    } else {
        static_cast<void>(transform);
        static_cast<void>(context);
    }
}

[[nodiscard]] inline bool EngineReady() noexcept {
    return kCompiledIn && detail::g_image_bound;
}

[[nodiscard]] inline bool UsesVirtualControllers() noexcept {
    return kCompiledIn && (detail::g_leaving_online_run ||
                           (detail::g_source && detail::g_run_contract_configured));
}

inline void SetOnlineRunLeaving(bool leaving) noexcept {
    if constexpr (kCompiledIn) detail::g_leaving_online_run = leaving;
}

[[nodiscard]] inline bool SetRunStartContract(const RunStartContract& contract) noexcept {
    if constexpr (!kCompiledIn) {
        static_cast<void>(contract);
        return false;
    } else {
        detail::ClearControllerSlotMapping();
        auto normalized = contract;
        normalized.player_count =
            RunStartContract::PlayerCountForMask(
                normalized.player_mask);
        if (!ValidRunStartContract(normalized)) {
            detail::g_run_contract = {};
            detail::g_run_contract_configured = false;
            detail::g_run_status = RunStatus::InvalidContract;
            return false;
        }
        if (!detail::g_online_input_lifecycle_ready.load(
                std::memory_order_acquire)) {
            detail::g_run_contract = {};
            detail::g_run_contract_configured = false;
            detail::g_run_status =
                RunStatus::ControllerLifecycleUnavailable;
            return false;
        }
        detail::g_run_contract = normalized;
        detail::g_run_contract_configured = true;
        detail::g_run_status = RunStatus::WaitingForPlayers;
        detail::g_coop_spawn_attempted.fill(false);
        detail::g_coop_spawn_placed.fill(false);
        detail::g_coop_spawn_initialized.fill(false);
        detail::g_coop_initial_type_validated.fill(false);
        return true;
    }
}

using RunRosterSlotMap =
    std::array<std::uint8_t, kPlayerSlotCount>;

// A committed roster boundary changes player slots and validated types while
// the engine frame timeline remains absolute across relay generations. The
// mapping preserves per-player init/validation state for surviving entities;
// the native callback only hard-removes the departed entity and rebuilds HUD
// and controller slots after this contract is installed.
[[nodiscard]] inline bool UpdateRunRosterContract(
    const RunStartContract& contract,
    const RunRosterSlotMap& old_to_new) noexcept {
    if constexpr (!kCompiledIn) {
        static_cast<void>(contract);
        static_cast<void>(old_to_new);
        return false;
    } else {
        auto normalized = contract;
        normalized.player_count =
            RunStartContract::PlayerCountForMask(
                normalized.player_mask);
        if (!detail::g_run_contract_configured ||
            contract.start_seed !=
                detail::g_run_contract.start_seed ||
            !ValidRunStartContract(normalized) ||
            !detail::g_online_input_lifecycle_ready.load(
                std::memory_order_acquire)) {
            detail::g_run_status = RunStatus::InvalidContract;
            return false;
        }

        std::array<bool, kPlayerSlotCount> new_seen{};
        for (std::size_t old_slot = 0;
             old_slot < old_to_new.size();
             ++old_slot) {
            const auto new_slot = old_to_new[old_slot];
            const bool old_present =
                (detail::g_run_contract.player_mask &
                 (std::uint32_t{1} << old_slot)) != 0u;
            if (new_slot == 0xFFu)
                continue;
            if (!old_present ||
                new_slot >= normalized.player_count ||
                new_seen[new_slot]) {
                detail::g_run_status = RunStatus::InvalidContract;
                return false;
            }
            new_seen[new_slot] = true;
        }
        for (std::size_t slot = 0;
             slot < normalized.player_count;
             ++slot) {
            if (!new_seen[slot]) {
                detail::g_run_status = RunStatus::InvalidContract;
                return false;
            }
        }

        const auto remap = [&old_to_new](const auto& source) {
            std::array<bool, kPlayerSlotCount> result{};
            for (std::size_t old_slot = 0;
                 old_slot < old_to_new.size();
                 ++old_slot) {
                const auto new_slot = old_to_new[old_slot];
                if (new_slot < result.size())
                    result[new_slot] = source[old_slot];
            }
            return result;
        };
        const auto attempted =
            remap(detail::g_coop_spawn_attempted);
        const auto placed =
            remap(detail::g_coop_spawn_placed);
        const auto initialized =
            remap(detail::g_coop_spawn_initialized);
        const auto validated =
            remap(detail::g_coop_initial_type_validated);

        detail::ClearControllerSlotMapping();
        detail::g_run_contract = normalized;
        detail::g_coop_spawn_attempted = attempted;
        detail::g_coop_spawn_placed = placed;
        detail::g_coop_spawn_initialized = initialized;
        detail::g_coop_initial_type_validated = validated;
        detail::g_run_status = RunStatus::WaitingForPlayers;
        return true;
    }
}

[[nodiscard]] inline RunStartContract
CurrentRunStartContract() noexcept {
    return detail::g_run_contract;
}

inline void SetOnlineInputLifecycleReady(bool ready) noexcept {
    if constexpr (kCompiledIn) {
        detail::g_online_input_lifecycle_ready.store(
            ready, std::memory_order_release);
    } else {
        static_cast<void>(ready);
    }
}

[[nodiscard]] inline bool OnlineInputLifecycleReady() noexcept {
    return kCompiledIn &&
           detail::g_online_input_lifecycle_ready.load(
               std::memory_order_acquire);
}

inline void ClearRunStartContract() noexcept {
    if constexpr (kCompiledIn) {
        detail::ClearControllerSlotMapping();
        detail::g_run_contract = {};
        detail::g_run_contract_configured = false;
        detail::g_run_status = RunStatus::NotConfigured;
        detail::g_coop_spawn_attempted.fill(false);
        detail::g_coop_spawn_placed.fill(false);
        detail::g_coop_spawn_initialized.fill(false);
        detail::g_coop_initial_type_validated.fill(false);
    }
}

inline void BeforeNativePoll(void* manager) noexcept {
    if constexpr (kCompiledIn) {
        if (detail::g_source == nullptr) {
            return;
        }
        detail::RestoreMutedDevices();
        if (manager != nullptr) {
            detail::g_manager = manager;
            detail::RemoveVirtualEntries(engine_memory::AddressOf(manager));
        }
    } else {
        static_cast<void>(manager);
    }
}

inline void AfterNativePoll(void* manager) noexcept {
    if constexpr (!kCompiledIn) {
        static_cast<void>(manager);
        return;
    } else {
        if (detail::g_source == nullptr) {
            return;
        }
        detail::g_manager = manager;
        detail::g_game_tick = detail::ReadGameTick();
        const bool ready =
            detail::g_input_cadence_60hz &&
                    detail::g_leaving_online_run
                ? detail::g_frame_ready
                : detail::PollFrame();
#if defined(__SWITCH__)
        if (manager == nullptr || !detail::g_image_bound ||
            !detail::EnsureVirtualDevices(engine_memory::AddressOf(manager))) {
            detail::g_game_tick = detail::GameTick::Unknown;
            detail::g_frame_ready = false;
            detail::g_frame_status = FrameStatus::EngineUnavailable;
            return;
        }
        detail::ArrangeVirtualDevices(engine_memory::AddressOf(manager));
        if (!detail::InjectFrame()) {
            detail::g_game_tick = detail::GameTick::Unknown;
            detail::g_frame_ready = false;
            detail::g_frame_status = FrameStatus::EngineUnavailable;
            return;
        }
        detail::MuteOtherDevices(engine_memory::AddressOf(manager));
#else
        static_cast<void>(manager);
#endif
        detail::g_frame_ready = ready;
        detail::g_frame_status = ready ? FrameStatus::Ready : FrameStatus::Waiting;
    }
}

[[nodiscard]] inline ControllerFrame ReadLocalController() noexcept {
    if constexpr (!kCompiledIn) return {};
    using namespace detail;
    const auto transformed = [](ControllerFrame result) noexcept {
        return g_local_controller_transform != nullptr
                   ? g_local_controller_transform(
                         result, g_local_controller_transform_context)
                   : result;
    };
    const auto read_device = [](std::uintptr_t device,
                                ControllerFrame& result) noexcept {
        std::uintptr_t values{};
        std::uint32_t actionCount{};
        if (!Read(device + kDeviceActionCountOffset, actionCount) ||
            !Read(device + kDeviceActionCurrentPointerOffset, values) ||
            values == 0u) {
            return false;
        }
        std::uint64_t buttons{};
        if (Read(device + kDeviceButtonsCurrentOffset, buttons)) {
            result.buttons =
                static_cast<std::uint32_t>(buttons) & kButtonMask;
        }
        for (std::uint32_t action = 0;
             action < actionCount && action < kEngineActionCount;
             ++action) {
            float value{};
            if (Read(values + action * sizeof(value), value) &&
                value > 0.2f) {
                result.actions |= std::uint32_t{1} << action;
            }
        }
        const auto axis = [device](std::uintptr_t offset) noexcept
            -> std::int16_t {
            float value{};
            if (!Read(device + offset, value) ||
                !std::isfinite(value)) {
                return 0;
            }
            if (value > 1.0f) value = 1.0f;
            if (value < -1.0f) value = -1.0f;
            return static_cast<std::int16_t>(value * kMaximumAxis);
        };
        result.left_x = axis(kDeviceLeftStickOffset);
        result.left_y = axis(kDeviceLeftStickOffset + sizeof(float));
        result.right_x = axis(kDeviceRightStickOffset);
        result.right_y = axis(kDeviceRightStickOffset + sizeof(float));
        return true;
    };
    std::uintptr_t begin{}, end{}, capacity{};
    if (!ReadManagerEntries(engine_memory::AddressOf(g_manager), begin, end, capacity))
        return transformed({});
    const auto count = (end - begin) / sizeof(std::uintptr_t);
    std::uintptr_t first_active{};
    std::uintptr_t first_enabled{};
    std::uintptr_t sticky_device{};
    std::uintptr_t selected_device{};
    ControllerFrame sticky{};
    ControllerFrame selected{};
    unsigned selected_score{};
    for (std::size_t index = 0; index < count && index < kNsInputDeviceCapacity; ++index) {
        std::uintptr_t device{};
        std::uint32_t id{};
        std::uint8_t active{}, enabled{};
        if (!Read(begin + index * sizeof(device), device) || !device || IsVirtualDevice(device) ||
            !Read(device + 8, id) || IsNsTouchscreenEntry(index, id) ||
            !Read(device + kDeviceActiveOffset, active) || !active ||
            !Read(device + kDeviceEnabledOffset, enabled) || !enabled) {
            continue;
        }
        ControllerFrame result{};
        if (!read_device(device, result)) continue;
        if (!first_enabled) first_enabled = device;
        if (active && !first_active) first_active = device;
        if (device == g_local_controller_device) {
            sticky_device = device;
            sticky = result;
        }
        const unsigned score =
            result.buttons != 0u || result.actions != 0u
                ? 4u
                : result.left_x != 0 || result.left_y != 0 ||
                          result.right_x != 0 || result.right_y != 0
                      ? 1u
                      : 0u;
        if (score > selected_score) {
            selected_device = device;
            selected = result;
            selected_score = score;
        }
    }
    if (selected_score != 0u) {
        g_local_controller_device = selected_device;
        return transformed(selected);
    }
    if (sticky_device != 0u) {
        g_local_controller_device = sticky_device;
        return transformed(sticky);
    }
    selected_device = first_active != 0u ? first_active : first_enabled;
    g_local_controller_device = selected_device;
    if (selected_device != 0u) {
        ControllerFrame result{};
        if (read_device(selected_device, result)) {
            return transformed(result);
        }
    }
    return transformed({});
}

[[nodiscard]] inline bool AllowGameInput(void* game) noexcept {
    if constexpr (!kCompiledIn) {
        static_cast<void>(game);
        return true;
    } else {
        if (detail::g_leaving_online_run) return false;
        if (detail::g_source == nullptr) {
            return true;
        }
        if (detail::g_input_cadence_60hz) {
            if (detail::g_game_tick == detail::GameTick::Interpolate) {
                return detail::g_expected_simulation_phase ==
                           detail::GameTick::Interpolate &&
                       detail::g_interpolation_allowed &&
                       detail::g_frame_ready &&
                       detail::BindPlayersForContract(game);
            }
            if (detail::g_game_tick != detail::GameTick::Update ||
                detail::g_expected_simulation_phase !=
                    detail::GameTick::Update ||
                detail::g_interpolation_pending ||
                !detail::g_frame_ready) {
                return false;
            }
            return detail::BindPlayersForContract(game);
        }
        if (detail::g_game_tick == detail::GameTick::Interpolate)
            return detail::g_interpolation_allowed;
        if (detail::g_game_tick != detail::GameTick::Update || !detail::g_frame_ready) {
            return false;
        }
        return detail::BindPlayersForContract(game);
    }
}

[[nodiscard]] inline bool BeginGameUpdate(void* game) noexcept {
    if constexpr (!kCompiledIn) {
        static_cast<void>(game);
        return true;
    } else {
        detail::g_update_admitted = false;
        if (detail::g_source == nullptr) {
            return true;
        }
        if (detail::g_input_cadence_60hz) {
            if (detail::g_game_tick != detail::GameTick::Update ||
                detail::g_expected_simulation_phase !=
                    detail::GameTick::Update ||
                detail::g_interpolation_pending ||
                !detail::g_frame_ready ||
                !detail::BindPlayersForContract(game)) {
                return false;
            }
            detail::g_update_admitted = true;
            return true;
        }
        detail::g_interpolation_allowed = false;
        if (detail::g_game_tick != detail::GameTick::Update ||
            !detail::g_frame_ready || !detail::BindPlayersForContract(game)) {
            return false;
        }
        detail::g_update_admitted = true;
        return true;
    }
}

inline void EndGameUpdate() noexcept {
    if constexpr (kCompiledIn) {
        if (detail::g_source == nullptr) {
            detail::g_interpolation_allowed = true;
            return;
        }
        if (!detail::g_update_admitted) {
            return;
        }
        if (detail::g_input_cadence_60hz &&
            (detail::g_game_tick != detail::GameTick::Update ||
             detail::g_expected_simulation_phase !=
                 detail::GameTick::Update ||
             !detail::g_frame_ready)) {
            detail::g_update_admitted = false;
            return;
        }
        for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
            const auto& controller = detail::g_ready_frame.controllers[slot];
            detail::g_last_buttons[slot] = controller.buttons;
            detail::g_last_directions[slot] = detail::DirectionBits(controller);
            detail::g_last_controllers[slot] = controller;
        }
        detail::g_update_admitted = false;
        detail::g_frame_ready = false;
        ++detail::g_expected_frame;
        if (detail::g_input_cadence_60hz) {
            detail::g_expected_simulation_phase =
                detail::GameTick::Interpolate;
            detail::g_interpolation_pending = true;
        }
        detail::g_interpolation_allowed = true;
    }
}

inline void CancelGameUpdate() noexcept {
    if constexpr (kCompiledIn) {
        detail::g_update_admitted = false;
        if (!detail::g_input_cadence_60hz) {
            detail::g_interpolation_allowed = false;
            detail::g_interpolation_admitted = false;
        }
    }
}

[[nodiscard]] inline bool AllowGameInterpolate() noexcept {
    if constexpr (!kCompiledIn) {
        return true;
    } else {
        if (detail::g_leaving_online_run) return false;
        if (detail::g_source == nullptr) return true;
        if (detail::g_input_cadence_60hz) {
            if (detail::g_game_tick != detail::GameTick::Interpolate ||
                detail::g_expected_simulation_phase !=
                    detail::GameTick::Interpolate ||
                !detail::g_frame_ready) {
                return false;
            }
            detail::g_interpolation_admitted = true;
            return true;
        }
        if (detail::g_game_tick != detail::GameTick::Interpolate ||
            !detail::g_interpolation_allowed) return false;
        detail::g_interpolation_allowed = false;
        return true;
    }
}

inline void EndGameInterpolate() noexcept {
    if constexpr (kCompiledIn) {
        if (detail::g_source == nullptr) return;
        if (!detail::g_input_cadence_60hz ||
            !detail::g_interpolation_admitted) {
            return;
        }
        if (detail::g_game_tick != detail::GameTick::Interpolate ||
            detail::g_expected_simulation_phase !=
                detail::GameTick::Interpolate ||
            !detail::g_interpolation_pending ||
            !detail::g_frame_ready) {
            detail::g_interpolation_admitted = false;
            return;
        }
        for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
            const auto& controller =
                detail::g_ready_frame.controllers[slot];
            detail::g_last_buttons[slot] = controller.buttons;
            detail::g_last_directions[slot] =
                detail::DirectionBits(controller);
            detail::g_last_controllers[slot] = controller;
        }
        detail::g_interpolation_admitted = false;
        detail::g_interpolation_pending = false;
        detail::g_frame_ready = false;
        ++detail::g_expected_frame;
        detail::g_expected_simulation_phase = detail::GameTick::Update;
        detail::g_interpolation_allowed = false;
    }
}

[[nodiscard]] inline detail::GameTick ExpectedSimulationPhase() noexcept {
    return detail::g_expected_simulation_phase;
}

[[nodiscard]] inline detail::GameTick CurrentGameTick() noexcept {
    return detail::g_game_tick;
}

[[nodiscard]] inline std::uint32_t ExpectedFrame() noexcept {
    return detail::g_expected_frame;
}

[[nodiscard]] inline StatusSnapshot Snapshot() noexcept {
    return StatusSnapshot{
        detail::g_source == nullptr ? FrameStatus::Inactive : detail::g_frame_status,
        detail::g_run_status,
        detail::g_expected_frame,
        detail::g_received_frame,
        detail::g_source_misses,
        detail::g_rejected_frames,
        detail::g_injected_frames,
    };
}

} // namespace isaac::runtime::online_engine_input
