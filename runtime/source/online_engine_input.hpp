#pragma once

#if __has_include("netplay_endpoint.generated.hpp")
#include "netplay_endpoint.generated.hpp"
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
#include "runtime_constants.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace isaac::runtime::online_engine_input {

inline constexpr bool kCompiledIn = ISAAC_RUNTIME_ONLINE_INPUT == 1;
inline constexpr std::size_t kPlayerSlotCount = 2;
inline constexpr std::uint32_t kEngineActionCount = 24;
inline constexpr std::uint32_t kButtonMask = (std::uint32_t{1} << 18u) - 1u;
inline constexpr std::uint32_t kActionMask = (std::uint32_t{1} << kEngineActionCount) - 1u;
inline constexpr std::int16_t kMinimumAxis = -32767;
inline constexpr std::int16_t kMaximumAxis = 32767;
inline constexpr std::uint32_t kNoFrame = 0xFFFFFFFFu;

// These IDs are engine device IDs, not Npad IDs. The low 31 bits are distinct so
// the runtime's per-device input-edge tables cannot fold the two slots together.
inline constexpr std::array<std::uint32_t, kPlayerSlotCount> kVirtualControllerIds = {
    0x10000001u,
    0x10000002u,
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

struct InputFrame {
    std::uint32_t frame{kNoFrame};
    std::array<ControllerFrame, kPlayerSlotCount> controllers{};
};

struct RunStartContract {
    // 1..UINT32_MAX, the value stored at Game + kGameSeedsStartSeedOffset.
    std::uint32_t start_seed{};
    // Bits 0 and 1 select player slots. Supported values are 0x1 and 0x3.
    std::uint32_t player_mask{};
    // Exact ePlayerType values. Slot 1 is spawned through SpawnCoPlayer(type).
    std::array<std::int32_t, kPlayerSlotCount> player_types{};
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
        (contract.player_mask != 0x1u && contract.player_mask != 0x3u)) {
        return false;
    }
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
inline FrameStatus g_frame_status{FrameStatus::Inactive};
inline RunStatus g_run_status{RunStatus::NotConfigured};
inline bool g_frame_ready{};
inline bool g_update_admitted{};
inline bool g_interpolation_allowed{};
enum class GameTick { Unknown, Update, Interpolate };
inline GameTick g_game_tick{GameTick::Unknown};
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
inline bool g_coop_spawn_attempted{};

inline std::array<std::uint64_t, kPlayerSlotCount> g_last_buttons{};
inline std::array<std::uint64_t, kPlayerSlotCount> g_last_directions{};
inline std::array<ControllerFrame, kPlayerSlotCount> g_last_controllers{};

struct MutedDevice {
    std::uintptr_t device{};
    std::uint8_t enabled{};
};
inline std::array<MutedDevice, 16> g_muted_devices{};
inline std::size_t g_muted_count{};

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
    g_game_tick = GameTick::Unknown;
    g_expected_frame = 0;
    g_received_frame = kNoFrame;
    g_source_misses = 0;
    g_rejected_frames = 0;
    g_injected_frames = 0;
    g_ready_frame = {};
    g_last_buttons.fill(0);
    g_last_directions.fill(0);
    g_last_controllers.fill({});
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

    std::uint32_t seed = 0;
    if (!Read(engine_memory::AddressOf(game) + kGameSeedsObjectOffset +
                  kSeedsStartSeedOffset,
              seed) ||
        seed != g_run_contract.start_seed) {
        g_run_status = RunStatus::SeedMismatch;
        return false;
    }

    std::uintptr_t begin{};
    std::uintptr_t end{};
    const std::uintptr_t gameAddress = engine_memory::AddressOf(game);
    if (!Read(gameAddress + kGamePlayerArrayBeginOffset, begin) ||
        !Read(gameAddress + kGamePlayerArrayEndOffset, end) ||
        begin == 0 || end < begin) {
        g_run_status = RunStatus::WaitingForPlayers;
        return false;
    }
    std::size_t count = static_cast<std::size_t>(end - begin) / sizeof(std::uintptr_t);
    if (count == 0) {
        g_run_status = RunStatus::WaitingForPlayers;
        return false;
    }

    std::uintptr_t player0 = 0;
    std::uint32_t playerType0 = 0;
    if (!Read(begin, player0) || player0 == 0 ||
        !Read(player0 + kEntityPlayerTypeOffset, playerType0)) {
        g_run_status = RunStatus::WaitingForPlayers;
        return false;
    }
    if (playerType0 != static_cast<std::uint32_t>(g_run_contract.player_types[0])) {
        g_run_status = RunStatus::PlayerTypeMismatch;
        return false;
    }

    void* spawnedPlayer = nullptr;
    if ((g_run_contract.player_mask & 0x2u) != 0u && count < 2u) {
        if (g_coop_spawn_attempted) {
            g_run_status = RunStatus::CoopSpawnFailed;
            return false;
        }
        g_coop_spawn_attempted = true;
        using SpawnFn = void* (*)(void*, std::int32_t);
        const auto spawn = engine_call::AsFunction<SpawnFn>(
            g_image_base + kSpawnCoPlayerTypeOffset);
        spawnedPlayer = spawn(
            engine_memory::AsObject(gameAddress + kGamePlayerManagerOffset),
            g_run_contract.player_types[1]);
        if (spawnedPlayer == nullptr) {
            g_run_status = RunStatus::CoopSpawnFailed;
            return false;
        }
        if (!Read(gameAddress + kGamePlayerArrayBeginOffset, begin) ||
            !Read(gameAddress + kGamePlayerArrayEndOffset, end) || !begin || end < begin ||
            end - begin < 2 * sizeof(std::uintptr_t)) {
            g_run_status = RunStatus::CoopSpawnFailed;
            return false;
        }
        count = static_cast<std::size_t>(end - begin) / sizeof(std::uintptr_t);
    }

    using SetControllerFn = void (*)(void*, std::uint32_t, bool);
    const auto setController = engine_call::AsFunction<SetControllerFn>(
        g_image_base + kSetControllerIndexOffset);
    std::uint32_t assigned = 0;
    if (!Read(player0 + kEntityPlayerControllerIndexOffset, assigned)) {
        g_run_status = RunStatus::WaitingForPlayers;
        return false;
    }
    if (assigned != kVirtualControllerIds[0]) {
        setController(engine_memory::AsObject(player0), kVirtualControllerIds[0], true);
    }

    if ((g_run_contract.player_mask & 0x2u) != 0u) {
        if (count < 2u) {
            g_run_status = RunStatus::WaitingForPlayers;
            return false;
        }
        std::uintptr_t player1 = 0;
        std::uint32_t playerType1 = 0;
        if (!Read(begin + sizeof(std::uintptr_t), player1) || player1 == 0 ||
            !Read(player1 + kEntityPlayerTypeOffset, playerType1)) {
            g_run_status = RunStatus::WaitingForPlayers;
            return false;
        }
        if (playerType1 != static_cast<std::uint32_t>(g_run_contract.player_types[1])) {
            g_run_status = RunStatus::PlayerTypeMismatch;
            return false;
        }
        if (!Read(player1 + kEntityPlayerControllerIndexOffset, assigned)) {
            g_run_status = RunStatus::WaitingForPlayers;
            return false;
        }
        if (assigned != kVirtualControllerIds[1]) {
            setController(engine_memory::AsObject(player1), kVirtualControllerIds[1], true);
        }
        if (spawnedPlayer != nullptr) {
            // Match the native co-op join order after binding the controller.
            // Assign the player's HUD, then apply post-level starting stats.
            const auto initPostLevelStats = engine_call::AsFunction<void (*)(void*)>(
                g_image_base + kInitCoPlayerPostLevelStatsOffset);
            const auto assignHud = engine_call::AsFunction<void (*)(void*)>(
                g_image_base + kApi200HUDAssignPlayerHUDsOffset);
            assignHud(engine_memory::AsObject(gameAddress + kGameHudObjectOffset));
            initPostLevelStats(spawnedPlayer);
        }
    }

    g_run_status = RunStatus::Matched;
    return true;
}

inline void DeactivateNative() noexcept {
    if constexpr (kCompiledIn) {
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

inline void SetFrameSource(FrameSource source, void* context) noexcept {
    if constexpr (kCompiledIn) {
        detail::DeactivateNative();
        detail::g_source = source;
        detail::g_source_context = context;
        detail::ResetFrameState();
        detail::g_coop_spawn_attempted = false;
        detail::g_frame_status = source != nullptr ? FrameStatus::Waiting
                                                   : FrameStatus::Inactive;
    } else {
        static_cast<void>(source);
        static_cast<void>(context);
    }
}

inline void ClearFrameSource() noexcept {
    SetFrameSource(nullptr, nullptr);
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
        if (!ValidRunStartContract(contract)) {
            detail::g_run_contract = {};
            detail::g_run_contract_configured = false;
            detail::g_run_status = RunStatus::InvalidContract;
            return false;
        }
        detail::g_run_contract = contract;
        detail::g_run_contract_configured = true;
        detail::g_run_status = RunStatus::WaitingForPlayers;
        detail::g_coop_spawn_attempted = false;
        return true;
    }
}

inline void ClearRunStartContract() noexcept {
    if constexpr (kCompiledIn) {
        detail::g_run_contract = {};
        detail::g_run_contract_configured = false;
        detail::g_run_status = RunStatus::NotConfigured;
        detail::g_coop_spawn_attempted = false;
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
        const bool ready = detail::PollFrame();
        detail::g_game_tick = detail::ReadGameTick();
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
    std::uintptr_t begin{}, end{}, capacity{};
    if (!ReadManagerEntries(engine_memory::AddressOf(g_manager), begin, end, capacity)) return {};
    const auto count = (end - begin) / sizeof(std::uintptr_t);
    for (std::size_t index = 0; index < count && index < kNsInputDeviceCapacity; ++index) {
        std::uintptr_t device{}, values{};
        std::uint32_t id{}, actionCount{};
        std::uint8_t active{}, enabled{};
        if (!Read(begin + index * sizeof(device), device) || !device || IsVirtualDevice(device) ||
            !Read(device + 8, id) || IsNsTouchscreenEntry(index, id) ||
            !Read(device + kDeviceActiveOffset, active) || !active ||
            !Read(device + kDeviceEnabledOffset, enabled) || !enabled ||
            !Read(device + kDeviceActionCountOffset, actionCount) ||
            !Read(device + kDeviceActionCurrentPointerOffset, values) || !values) continue;
        ControllerFrame result{};
        std::uint64_t buttons{};
        if (Read(device + kDeviceButtonsCurrentOffset, buttons))
            result.buttons = static_cast<std::uint32_t>(buttons) & kButtonMask;
        for (std::uint32_t action = 0; action < actionCount && action < kEngineActionCount; ++action) {
            float value{};
            if (Read(values + action * sizeof(value), value) && value > 0.2f)
                result.actions |= std::uint32_t{1} << action;
        }
        const auto axis = [device](std::uintptr_t offset) noexcept -> std::int16_t {
            float value{};
            if (!Read(device + offset, value) || !std::isfinite(value)) return 0;
            if (value > 1.0f) value = 1.0f;
            if (value < -1.0f) value = -1.0f;
            return static_cast<std::int16_t>(value * kMaximumAxis);
        };
        result.left_x = axis(kDeviceLeftStickOffset);
        result.left_y = axis(kDeviceLeftStickOffset + sizeof(float));
        result.right_x = axis(kDeviceRightStickOffset);
        result.right_y = axis(kDeviceRightStickOffset + sizeof(float));
        return result;
    }
    return {};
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
        if (detail::g_game_tick == detail::GameTick::Interpolate) {
            return detail::g_interpolation_allowed;
        }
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
        detail::g_interpolation_allowed = false;
        detail::g_update_admitted = false;
        if (detail::g_source == nullptr) {
            return true;
        }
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
        for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
            const auto& controller = detail::g_ready_frame.controllers[slot];
            detail::g_last_buttons[slot] = controller.buttons;
            detail::g_last_directions[slot] = detail::DirectionBits(controller);
            detail::g_last_controllers[slot] = controller;
        }
        detail::g_update_admitted = false;
        detail::g_frame_ready = false;
        ++detail::g_expected_frame;
        detail::g_interpolation_allowed = true;
    }
}

inline void CancelGameUpdate() noexcept {
    if constexpr (kCompiledIn) {
        detail::g_update_admitted = false;
        detail::g_interpolation_allowed = false;
    }
}

[[nodiscard]] inline bool AllowGameInterpolate() noexcept {
    if constexpr (!kCompiledIn) {
        return true;
    } else {
        if (detail::g_source == nullptr) return true;
        if (detail::g_game_tick != detail::GameTick::Interpolate ||
            !detail::g_interpolation_allowed) return false;
        detail::g_interpolation_allowed = false;
        return true;
    }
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
