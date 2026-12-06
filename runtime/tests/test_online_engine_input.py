"""Online input seam contract and inactive-build behavior."""

import subprocess
import tempfile
import unittest
import platform
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
SRC = ROOT / "runtime" / "src"
POLL = SRC / "infrastructure" / "gotslot" / "input_poll_pointer_hook.cpp"
LIFECYCLE = SRC / "infrastructure" / "gotslot" / "console_lifecycle_hook.cpp"

ACTIVE_DRIVER = r'''
#include "online_engine_input.hpp"
#include "online_game_random.hpp"

#include <cassert>
#include <cstdint>
#include <thread>
#include <vector>

using namespace isaac::runtime::online_engine_input;

namespace {
bool receive = true;
std::int16_t hostAxis = 16384;

bool Provider(std::uint32_t expected, InputFrame* frame, void*) noexcept {
    if (!receive) return false;
    assert(frame != nullptr);
    frame->frame = expected;
    frame->controllers[0].buttons = 0x3ffffu;
    frame->controllers[0].actions = 0xffffffu;
    frame->controllers[0].left_x = hostAxis;
    frame->controllers[1].buttons = 0x00001u;
    frame->controllers[1].actions = 0x00001u;
    frame->controllers[1].right_y = -16384;
    return true;
}
}

int main() {
    namespace random = isaac::runtime::online_game_random;
    random::Seed(5489);
    const auto offline = +[]() noexcept -> std::uint64_t { return 42; };
    assert(random::Next(offline) == 42);
    {
        random::Scope simulation;
        assert(random::Next(offline) == 3499211612u);
        {
            random::LocalScope menu;
            assert(random::Next(offline) == 42);
            {
                random::LocalScope nestedMenu;
                assert(random::Next(offline) == 42);
            }
            assert(random::Next(offline) == 42);
        }
        assert(random::g_draws == 1u);
        std::thread other([&] { assert(random::Next(offline) == 42); });
        other.join();
        {
            random::Scope nested;
            assert(random::Next(offline) == 581869302u);
        }
        assert(random::Next(offline) == 3890346734u);
    }
    assert(random::Next(offline) == 42);
    random::Seed(5489);
    {
        random::Scope rematch;
        assert(random::Next(offline) == 3499211612u);
    }

    static_assert(kCompiledIn);
    static_assert(kPlayerSlotCount == 4);
    static_assert(kEngineActionCount == 24);
    static_assert(kVirtualControllerIds[2] == 0x10000003u);
    static_assert(kVirtualControllerIds[3] == 0x10000004u);

    ControllerFrame bad{};
    bad.buttons = 1u << 18u;
    assert(!ValidControllerFrame(bad));
    bad = {};
    bad.actions = 1u << 24u;
    assert(!ValidControllerFrame(bad));
    bad = {};
    bad.left_x = -32768;
    assert(!ValidControllerFrame(bad));
    bad = {};
    bad.left_x = 32767;
    bad.right_y = -32767;
    assert(ValidControllerFrame(bad));
    const auto directions = detail::ControllerActions({0, 1u << 8, 16384, -8192, -32767, 0});
    assert(directions[0] == 0.0f && directions[1] > 0.49f);
    assert(directions[2] > 0.24f && directions[3] == 0.0f);
    assert(directions[4] == 1.0f && directions[5] == 0.0f);
    assert(directions[8] == 1.0f && directions[18] == directions[1]);

    RunStartContract contract{};
    assert(!ValidRunStartContract(contract));
    contract.start_seed = 0x12345678u;
    for (const std::uint32_t mask : {0x1u, 0x3u, 0x7u, 0xfu}) {
        contract.player_mask = mask;
        for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot)
            contract.player_types[slot] = static_cast<std::int32_t>(slot);
        assert(ValidRunStartContract(contract));
    }
    contract.player_mask = 0x5u;
    assert(!ValidRunStartContract(contract));
    contract.player_mask = 0x10u;
    assert(!ValidRunStartContract(contract));
    const RunStartContract legacy{
        0x12345678u, 0x3u, std::array<std::int32_t, 2>{3, 4}};
    assert(legacy.player_types[0] == 3 && legacy.player_types[1] == 4);
    assert(legacy.player_types[2] == 0 && legacy.player_types[3] == 0);

    RunStartContract gated{};
    gated.start_seed = 0x12345678u;
    gated.player_mask = 0x3u;
    gated.player_types = {3, 4, 0, 0};
    assert(!OnlineInputLifecycleReady());
    assert(!SetRunStartContract(gated));
    assert(Snapshot().run == RunStatus::ControllerLifecycleUnavailable);
    SetOnlineInputLifecycleReady(true);
    assert(OnlineInputLifecycleReady());
    assert(SetRunStartContract(gated));
    const RunStartContract initial{
        0x12345678u, 0x7u,
        std::array<std::int32_t, kPlayerSlotCount>{0, 1, 2, 0},
        2};
    assert(SetRunStartContract(initial));
    detail::g_coop_spawn_attempted = {true, true, true, false};
    detail::g_coop_spawn_placed = {true, true, true, false};
    detail::g_coop_spawn_initialized = {true, true, true, false};
    detail::g_coop_initial_type_validated =
        {true, true, true, false};
    detail::g_expected_frame = 9;
    const RunStartContract transitioned{
        0x12345678u, 0x3u,
        std::array<std::int32_t, kPlayerSlotCount>{0, 2, 0, 0},
        1};
    assert(transitioned.player_count == 2);
    const RunRosterSlotMap old_to_new{
        0, 0xFF, 1, 0xFF};
    assert(UpdateRunRosterContract(transitioned, old_to_new));
    const auto current = CurrentRunStartContract();
    assert(current.player_mask == 0x3u);
    assert(current.player_count == 2);
    assert(current.local_player == 1);
    assert(current.player_types[0] == 0);
    assert(current.player_types[1] == 2);
    const std::array<bool, kPlayerSlotCount> expected_flags{
        true, true, false, false};
    assert(detail::g_coop_spawn_attempted ==
           expected_flags);
    assert(detail::g_coop_spawn_placed ==
           expected_flags);
    assert(detail::g_coop_spawn_initialized ==
           expected_flags);
    assert(detail::g_coop_initial_type_validated ==
           expected_flags);
    assert(ExpectedFrame() == 9);
    ClearRunStartContract();
    SetOnlineInputLifecycleReady(false);

    std::vector<std::uint8_t> image(kGameManagerGlobalSlotOffset + sizeof(std::uintptr_t));
    std::vector<std::uint8_t> manager(0x36D44);
    const auto managerAddress = reinterpret_cast<std::uintptr_t>(manager.data());
    const auto managerSlot = reinterpret_cast<std::uintptr_t>(&managerAddress);
    std::memcpy(image.data() + kGameManagerGlobalSlotOffset, &managerSlot, sizeof(managerSlot));
    const auto nativeTick = [&](std::uint32_t tick) {
        std::memcpy(manager.data() + 0x36D40, &tick, sizeof(tick));
        AfterNativePoll(nullptr);
    };
    assert(BindEngineImage(reinterpret_cast<std::uintptr_t>(image.data())));
    SetFrameSource(&Provider, nullptr);
    AfterNativePoll(nullptr);
    assert(Snapshot().frame == FrameStatus::Ready);
    assert(Snapshot().received_frame == 0u);
    assert((detail::g_ready_frame.controllers[0].buttons & kPauseButtonMask) == 0u);
    assert((detail::g_ready_frame.controllers[0].buttons & kChatButtonMask) == 0u);
    assert((detail::g_ready_frame.controllers[0].actions & kMenuActionMask) == 0u);
    assert((detail::g_ready_frame.controllers[0].actions & (1u << 13u)) == 0u);
    assert((detail::g_ready_frame.controllers[0].buttons & 1u) != 0u);
    assert((detail::g_ready_frame.controllers[0].actions & 1u) != 0u);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    assert(!AllowGameInterpolate());
    EndGameUpdate();
    assert(ExpectedFrame() == 1u);
    // The odd tick still simulates the committed pad while the next pair is missing.
    receive = false;
    nativeTick(1);
    assert(Snapshot().frame == FrameStatus::Waiting);
    assert(detail::ControllersForGameTick()[0].left_x == 16384);
    assert(AllowGameInterpolate());
    assert(!AllowGameInterpolate());
    nativeTick(2);
    assert(!AllowGameInput(nullptr));
    assert(!BeginGameUpdate(nullptr));

    // A frame arriving on the odd tick after an update stall waits for the even tick.
    receive = true;
    hostAxis = -16384;
    nativeTick(3);
    assert(Snapshot().received_frame == 1u);
    assert(detail::ControllersForGameTick()[0].left_x == 0);
    assert(!AllowGameInput(nullptr));
    assert(!AllowGameInterpolate());
    nativeTick(4);
    assert(detail::ControllersForGameTick()[0].left_x == -16384);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    EndGameUpdate();

    // An early future pad cannot replace the pad used for the interpolation step.
    hostAxis = 0;
    nativeTick(5);
    assert(Snapshot().received_frame == 2u);
    assert(detail::ControllersForGameTick()[0].left_x == -16384);
    assert(AllowGameInput(nullptr));
    assert(AllowGameInterpolate());

    ClearFrameSource();
    assert(Snapshot().frame == FrameStatus::Inactive);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    EndGameUpdate();
    assert(AllowGameInterpolate());
}
'''

INACTIVE_DRIVER = r'''
#include "online_engine_input.hpp"

#include <cassert>

using namespace isaac::runtime::online_engine_input;

int main() {
    static_assert(!kCompiledIn);
    BeforeNativePoll(nullptr);
    AfterNativePoll(nullptr);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    EndGameUpdate();
    assert(AllowGameInterpolate());
}
'''

CADENCE_60_DRIVER = r'''
#include "online_engine_input.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace isaac::runtime::online_engine_input;

namespace {
bool available = true;
std::vector<std::uint32_t> requests;
std::vector<std::uint64_t> hashes;
std::vector<std::uint32_t> phases;

bool Provider(std::uint32_t expected, InputFrame* frame, void*) noexcept {
    requests.push_back(expected);
    if (!available) return false;
    frame->frame = expected;
    frame->controllers[0].buttons = expected & 1u;
    frame->controllers[0].actions =
        (expected & 2u) != 0u ? 1u : 0u;
    frame->controllers[0].left_x = 16384;
    return true;
}

std::uint64_t Hash(ControllerFrame controller) noexcept {
    std::uint64_t result = 1469598103934665603ull;
    const auto add = [&result](std::uint64_t value) {
        for (unsigned byte = 0; byte < 8; ++byte) {
            result ^= (value >> (byte * 8u)) & 0xFFu;
            result *= 1099511628211ull;
        }
    };
    add(controller.buttons);
    add(controller.actions);
    add(static_cast<std::uint16_t>(controller.left_x));
    add(static_cast<std::uint16_t>(controller.left_y));
    add(static_cast<std::uint16_t>(controller.right_x));
    add(static_cast<std::uint16_t>(controller.right_y));
    return result;
}

template <typename T>
T Load(std::uintptr_t address) {
    T value{};
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}
}

int main() {
    std::vector<std::uint8_t> image(
        kGameManagerGlobalSlotOffset + sizeof(std::uintptr_t));
    std::vector<std::uint8_t> manager(0x36D44);
    const auto managerAddress =
        reinterpret_cast<std::uintptr_t>(manager.data());
    const auto managerSlot =
        reinterpret_cast<std::uintptr_t>(&managerAddress);
    std::memcpy(image.data() + kGameManagerGlobalSlotOffset,
                &managerSlot, sizeof(managerSlot));
    assert(BindEngineImage(reinterpret_cast<std::uintptr_t>(image.data())));

    const auto nativeTick = [&](std::uint32_t tick) {
        std::memcpy(manager.data() + 0x36D40, &tick, sizeof(tick));
        AfterNativePoll(nullptr);
    };
    std::array<float, kEngineActionCount> currentActions{};
    std::array<float, kEngineActionCount> previousActions{};
    const auto device = detail::VirtualDevice(0);
    const auto currentActionsAddress =
        reinterpret_cast<std::uintptr_t>(currentActions.data());
    const auto previousActionsAddress =
        reinterpret_cast<std::uintptr_t>(previousActions.data());
    std::memcpy(
        reinterpret_cast<void*>(
            device + detail::kDeviceActionCurrentPointerOffset),
        &currentActionsAddress, sizeof(currentActionsAddress));
    std::memcpy(
        reinterpret_cast<void*>(
            device + detail::kDeviceActionPreviousPointerOffset),
        &previousActionsAddress, sizeof(previousActionsAddress));
    const auto currentButtons = [&] {
        return Load<std::uint64_t>(
            device + detail::kDeviceButtonsCurrentOffset);
    };
    const auto previousButtons = [&] {
        return Load<std::uint64_t>(
            device + detail::kDeviceButtonsPreviousOffset);
    };
    const auto inject = [&](const ControllerFrame& controller) {
        assert(detail::WriteController(0, controller));
    };
    const auto bindPlayers = [&] {
        detail::g_run_contract_configured = false;
        detail::g_run_status = RunStatus::Matched;
    };
    const auto reset = [&] {
        available = true;
        requests.clear();
        hashes.clear();
        phases.clear();
        SetFrameSource(&Provider, nullptr);
        detail::g_expected_simulation_phase =
            detail::GameTick::Update;
        bindPlayers();
    };
    const auto commitUpdate = [&] {
        assert(detail::g_update_admitted);
        const auto& controller =
            detail::g_ready_frame.controllers[0];
        hashes.push_back(Hash(controller));
        phases.push_back(
            ExpectedSimulationPhase() == detail::GameTick::Update ? 0u : 1u);
        inject(controller);
        EndGameUpdate();
    };
    const auto commitInterpolate = [&] {
        assert(detail::g_interpolation_admitted);
        const auto& controller =
            detail::g_ready_frame.controllers[0];
        hashes.push_back(Hash(controller));
        phases.push_back(
            ExpectedSimulationPhase() == detail::GameTick::Update ? 0u : 1u);
        inject(controller);
        EndGameInterpolate();
    };

    assert(!InputCadence60Hz());
    SetInputCadence60Hz(true);
    assert(InputCadence60Hz());
    assert(!SetRunStartContract(
        RunStartContract{0x12345678u, 0x1u,
                         std::array<std::int32_t, 2>{0, 0}}));
    SetOnlineInputLifecycleReady(true);
    assert(SetRunStartContract(
        RunStartContract{0x12345678u, 0x1u,
                         std::array<std::int32_t, 2>{0, 0}}));
    reset();

    nativeTick(0);
    assert((requests == std::vector<std::uint32_t>{0u}));
    assert(Snapshot().frame == FrameStatus::Ready);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    assert(ExpectedSimulationPhase() == detail::GameTick::Update);
    assert(detail::g_update_admitted);
    commitUpdate();
    assert(previousButtons() == 0u && currentButtons() == 0u);
    assert(ExpectedFrame() == 1u);

    nativeTick(1);
    assert((requests == std::vector<std::uint32_t>{0u, 1u}));
    assert(AllowGameInput(nullptr));
    assert(AllowGameInterpolate());
    assert(ExpectedSimulationPhase() == detail::GameTick::Interpolate);
    assert(detail::g_interpolation_admitted);
    commitInterpolate();
    assert(previousButtons() == 0u && currentButtons() == 1u);
    assert(ExpectedFrame() == 2u);

    // Cancelling a later Update hook does not erase the Interpolate phase
    // already opened by the committed Update.
    reset();
    nativeTick(0);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    commitUpdate();
    CancelGameUpdate();
    assert(ExpectedFrame() == 1u);
    assert(ExpectedSimulationPhase() ==
           detail::GameTick::Interpolate);
    nativeTick(1);
    assert(AllowGameInput(nullptr));
    assert(AllowGameInterpolate());
    commitInterpolate();
    assert(ExpectedFrame() == 2u);

    // An odd Interpolate miss must remain pending through the next physical
    // Update. That Update may not consume the odd input as a complete frame.
    reset();
    nativeTick(0);
    assert(BeginGameUpdate(nullptr));
    commitUpdate();
    assert(ExpectedFrame() == 1u);
    available = false;
    nativeTick(1);
    assert(ExpectedSimulationPhase() == detail::GameTick::Interpolate);
    assert(!AllowGameInterpolate());
    assert(!BeginGameUpdate(nullptr));
    assert(ExpectedFrame() == 1u);
    available = true;
    nativeTick(2);
    assert((requests == std::vector<std::uint32_t>{0u, 1u, 1u}));
    assert(ExpectedSimulationPhase() == detail::GameTick::Interpolate);
    assert(detail::ControllersForGameTick()[0].buttons == 0u);
    assert(!AllowGameInput(nullptr));
    assert(!BeginGameUpdate(nullptr));
    assert(ExpectedFrame() == 1u);
    nativeTick(3);
    assert((requests ==
            std::vector<std::uint32_t>{0u, 1u, 1u, 1u}));
    assert(detail::ControllersForGameTick()[0].buttons == 1u);
    assert(AllowGameInterpolate());
    commitInterpolate();
    assert(ExpectedFrame() == 2u);
    assert(ExpectedSimulationPhase() == detail::GameTick::Update);

    // EndGameUpdate must not synthesize a commit when Begin/admission was
    // skipped. The ready Update frame remains for the matching next Update.
    nativeTick(4);
    assert(ExpectedFrame() == 2u);
    assert(detail::g_frame_ready);
    EndGameUpdate();
    assert(ExpectedFrame() == 2u);
    assert(detail::g_frame_ready);
    nativeTick(5);
    assert(!AllowGameInput(nullptr));
    nativeTick(6);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    commitUpdate();
    assert(ExpectedFrame() == 3u);

    // A blocked Update is retried on the next Update phase. The intervening
    // Interpolate phase may not overtake it or consume its frame number.
    reset();
    available = false;
    nativeTick(0);
    assert(!AllowGameInput(nullptr));
    assert(ExpectedFrame() == 0u);
    assert(!BeginGameUpdate(nullptr));
    nativeTick(1);
    assert((requests ==
            std::vector<std::uint32_t>{0u, 0u}));
    assert(!AllowGameInterpolate());
    available = true;
    nativeTick(2);
    assert((requests ==
            std::vector<std::uint32_t>{0u, 0u, 0u}));
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    commitUpdate();
    assert(ExpectedFrame() == 1u);

    // A blocked Interpolate likewise holds the following Update behind it.
    nativeTick(3);
    assert((requests ==
            std::vector<std::uint32_t>{0u, 0u, 0u, 1u}));
    assert(ExpectedFrame() == 1u);
    available = false;
    nativeTick(4);
    assert(!AllowGameInterpolate());
    assert(!BeginGameUpdate(nullptr));
    available = true;
    nativeTick(5);
    assert((requests ==
            std::vector<std::uint32_t>{0u, 0u, 0u, 1u, 1u, 1u}));
    assert(AllowGameInput(nullptr));
    assert(!BeginGameUpdate(nullptr));
    assert(AllowGameInterpolate());
    commitInterpolate();
    assert(ExpectedFrame() == 2u);

    // Cancellation keeps the fetched frame pending for the same phase. It
    // neither duplicates the edge nor advances the stream.
    reset();
    nativeTick(0);
    CancelGameUpdate();
    assert(ExpectedFrame() == 0u);
    nativeTick(1);
    assert(!AllowGameInterpolate());
    nativeTick(2);
    assert(AllowGameInput(nullptr));
    assert(BeginGameUpdate(nullptr));
    commitUpdate();
    assert(ExpectedFrame() == 1u);

    // Leaving blocks both phases without consuming input.
    SetOnlineRunLeaving(true);
    const auto beforeLeaving = requests.size();
    nativeTick(3);
    assert(!AllowGameInterpolate());
    assert(ExpectedFrame() == 1u);
    nativeTick(4);
    assert(!AllowGameInput(nullptr));
    assert(!BeginGameUpdate(nullptr));
    assert(requests.size() == beforeLeaving);
    SetOnlineRunLeaving(false);
    nativeTick(5);
    assert(AllowGameInterpolate());
    commitInterpolate();
    assert(ExpectedFrame() == 2u);

    // Both peers observe the same phase/pad stream even when ready frames
    // arrive on different physical ticks. The hash is over committed input,
    // in expected simulation-phase order.
    const auto runPeer = [&](bool earlySecondPhase) {
        reset();
        available = true;
        nativeTick(0);
        assert(AllowGameInput(nullptr));
        assert(BeginGameUpdate(nullptr));
        commitUpdate();
        available = false;
        nativeTick(1);
        assert(!AllowGameInterpolate());
        available = true;
        if (earlySecondPhase) {
            nativeTick(2);
            assert(!AllowGameInput(nullptr));
            nativeTick(3);
            assert(AllowGameInterpolate());
            commitInterpolate();
        } else {
            nativeTick(2);
            nativeTick(3);
            assert(AllowGameInterpolate());
            commitInterpolate();
        }
        nativeTick(4);
        assert(AllowGameInput(nullptr));
        assert(BeginGameUpdate(nullptr));
        commitUpdate();
        nativeTick(5);
        assert(AllowGameInterpolate());
        commitInterpolate();
        return std::array<std::uint64_t, 4>{
            hashes[0], hashes[1], hashes[2], hashes[3]};
    };
    const auto peerA = runPeer(true);
    const auto phasesA = phases;
    const auto peerB = runPeer(false);
    assert(peerA == peerB);
    assert(phasesA == phases);
    assert(phasesA ==
           (std::vector<std::uint32_t>{
               0u, 1u, 0u, 1u}));

    SetFrameSource(nullptr, nullptr);
    SetInputCadence60Hz(false);
    ClearRunStartContract();
    SetOnlineInputLifecycleReady(false);
    assert(!InputCadence60Hz());
}
'''

HOST_COOP_DRIVER = r'''
#include "online_engine_input.hpp"

#include <sys/mman.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace isaac::runtime::online_engine_input;

namespace {

constexpr std::size_t kPlayerImageSize =
    kEntityPlayerTwinOffset + sizeof(std::uintptr_t);
constexpr std::size_t kRawImageSize = detail::kSpawnCoPlayerTypeOffset + 32u;
constexpr std::uint32_t kSubPlayerIndex = 0x80000000u;

alignas(16) std::array<std::array<std::uint8_t, kPlayerImageSize>, 8> entities{};
std::vector<std::uint8_t> game;
std::vector<std::uintptr_t> players;
std::size_t nextEntity{};
std::uint32_t nextPlayerIndex{};

unsigned spawnCalls{};
unsigned controllerCalls{};
unsigned hudCalls{};
unsigned initCalls{};
unsigned ensureSlotsCalls{};
unsigned clearSlotsCalls{};
unsigned placementCalls{};
unsigned spawnFailureAt{};
unsigned wrongTypeAt{};
unsigned placementFailureAt{};
bool ensureSlotsFailure{};
std::array<std::int32_t, 8> spawnedTypes{};
std::array<std::uintptr_t, kPlayerSlotCount> placedPlayers{};
std::array<std::uintptr_t, 8> initializedPlayers{};
std::array<int, kPlayerSlotCount> controllerSlots{33, -1, -1, -1};
std::array<int, kPlayerSlotCount> assignedHudSlots{-1, -1, -1, -1};

template <typename T>
void Store(std::uintptr_t address, const T& value) {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
}

template <typename T>
T Load(std::uintptr_t address) {
    T value{};
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value));
    return value;
}

void PublishPlayers() {
    const auto gameAddress = reinterpret_cast<std::uintptr_t>(game.data());
    const std::uintptr_t begin = reinterpret_cast<std::uintptr_t>(players.data());
    const std::uintptr_t end = begin + players.size() * sizeof(std::uintptr_t);
    Store(gameAddress + kGamePlayerArrayBeginOffset, begin);
    Store(gameAddress + kGamePlayerArrayEndOffset, end);
}

std::uintptr_t AddPlayer(std::int32_t type, std::uint32_t index) {
    assert(nextEntity < entities.size());
    auto& storage = entities[nextEntity++];
    const std::uintptr_t player =
        reinterpret_cast<std::uintptr_t>(storage.data());
    Store(player + kEntityPlayerTypeOffset, type);
    Store(player + kEntityPlayerIndexOffset, index);
    Store(player + kEntityPlayerControllerIndexOffset, 1000u + index);
    players.push_back(player);
    PublishPlayers();
    return player;
}

void* SpawnPlayer(void* manager, std::int32_t type) {
    assert(manager == game.data() + kGamePlayerManagerOffset);
    ++spawnCalls;
    spawnedTypes[spawnCalls - 1] = type;
    if (spawnFailureAt == spawnCalls)
        return nullptr;
    const std::uint32_t actualType =
        wrongTypeAt == spawnCalls ? 0u : static_cast<std::uint32_t>(type);
    return reinterpret_cast<void*>(AddPlayer(
        static_cast<std::int32_t>(actualType), nextPlayerIndex++));
}

void SetController(void* player, std::uint32_t controller, bool includeOwned) {
    assert(includeOwned);
    ++controllerCalls;
    Store(reinterpret_cast<std::uintptr_t>(player) +
              kEntityPlayerControllerIndexOffset,
          controller);
}

bool EnsureSlots(void*, std::uint32_t mask, void*) noexcept {
    ++ensureSlotsCalls;
    if (ensureSlotsFailure) return false;
    controllerSlots.fill(-1);
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        if ((mask & (std::uint32_t{1} << slot)) != 0u)
            controllerSlots[slot] =
                static_cast<int>(kVirtualControllerIds[slot]);
    }
    return true;
}

void ClearSlots(void*) noexcept {
    ++clearSlotsCalls;
    controllerSlots.fill(-1);
}

bool PlaceSpawned(
    void* gameObject, void* player, std::uint32_t slot, void*) noexcept {
    assert(gameObject == game.data());
    assert(slot > 0 && slot < kPlayerSlotCount);
    assert(Load<std::uint32_t>(
               reinterpret_cast<std::uintptr_t>(player) +
               kEntityPlayerControllerIndexOffset) ==
           kVirtualControllerIds[slot]);
    ++placementCalls;
    if (placementFailureAt == placementCalls) return false;
    placedPlayers[slot] =
        reinterpret_cast<std::uintptr_t>(player);
    return true;
}

void AssignHud(void* hud) {
    assert(hud == game.data() + kGameHudObjectOffset);
    ++hudCalls;
    assignedHudSlots.fill(-1);
    for (std::size_t hudSlot = 0;
         hudSlot < kPlayerSlotCount; ++hudSlot) {
        for (std::size_t controllerSlot = 0;
             controllerSlot < kPlayerSlotCount; ++controllerSlot) {
            if (controllerSlots[controllerSlot] ==
                static_cast<int>(kVirtualControllerIds[hudSlot])) {
                assignedHudSlots[hudSlot] =
                    static_cast<int>(controllerSlot);
                break;
            }
        }
    }
}

void InitStats(void* player) {
    initializedPlayers[initCalls++] =
        reinterpret_cast<std::uintptr_t>(player);
}

template <typename Fn>
void WriteJump(std::uint8_t* image, std::size_t offset, Fn function) {
    constexpr std::uint32_t kLoadTarget = 0x58000050u;
    constexpr std::uint32_t kBranchTarget = 0xd61f0200u;
    const std::uint64_t target = isaac::runtime::engine_call::AddressOfFunction(function);
    std::memcpy(image + offset, &kLoadTarget, sizeof(kLoadTarget));
    std::memcpy(image + offset + sizeof(kLoadTarget),
                &kBranchTarget, sizeof(kBranchTarget));
    std::memcpy(image + offset + 2 * sizeof(std::uint32_t),
                &target, sizeof(target));
}

void ResetScenario() {
    ClearRunStartContract();
    entities = {};
    game.assign(kGameHudObjectOffset + 64u, 0);
    players.clear();
    nextEntity = 0;
    nextPlayerIndex = 1;
    spawnCalls = 0;
    controllerCalls = 0;
    hudCalls = 0;
    initCalls = 0;
    ensureSlotsCalls = 0;
    clearSlotsCalls = 0;
    placementCalls = 0;
    spawnFailureAt = 0;
    wrongTypeAt = 0;
    placementFailureAt = 0;
    ensureSlotsFailure = false;
    spawnedTypes = {};
    placedPlayers = {};
    initializedPlayers = {};
    controllerSlots = {33, -1, -1, -1};
    assignedHudSlots = {-1, -1, -1, -1};
}

void StartWithPlayerZero(std::int32_t type) {
    const auto gameAddress = reinterpret_cast<std::uintptr_t>(game.data());
    Store(gameAddress + kGameSeedsObjectOffset + kSeedsStartSeedOffset,
          0x12345678u);
    AddPlayer(type, 0);
    nextPlayerIndex = 1;
}

void BindMask(std::uint32_t mask,
              std::array<std::int32_t, kPlayerSlotCount> types) {
    RunStartContract contract{};
    contract.start_seed = 0x12345678u;
    contract.player_mask = mask;
    contract.player_types = types;
    assert(SetRunStartContract(contract));
}

void FourSlotsIgnoreTwinEntityForSlotMapping(bool nativeTwin) {
    ResetScenario();
    StartWithPlayerZero(19);
    const auto twin = AddPlayer(20, nativeTwin ? 1u : kSubPlayerIndex);
    if (nativeTwin) {
        Store(players[0] + kEntityPlayerTwinOffset, twin);
        Store(twin + kEntityPlayerTwinOffset, players[0]);
        nextPlayerIndex = 2;
    }
    BindMask(0xfu, {19, 1, 7, 15});

    assert(detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::Matched);
    assert(spawnCalls == 3);
    assert(spawnedTypes[0] == 1 && spawnedTypes[1] == 7 &&
           spawnedTypes[2] == 15);
    assert(players.size() == 5);
    assert(ensureSlotsCalls == 1);
    assert(hudCalls == 1);
    assert(initCalls == 3);
    assert(placementCalls == 3);
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        assert(controllerSlots[slot] ==
               static_cast<int>(kVirtualControllerIds[slot]));
        assert(assignedHudSlots[slot] == static_cast<int>(slot));
    }

    const std::array<std::uintptr_t, kPlayerSlotCount> expectedPlayers = {
        players[0], players[2], players[3], players[4],
    };
    for (std::size_t slot = 0; slot < kPlayerSlotCount; ++slot) {
        assert(Load<std::uint32_t>(
                   expectedPlayers[slot] + kEntityPlayerControllerIndexOffset) ==
               kVirtualControllerIds[slot]);
    }
    for (std::size_t slot = 1; slot < kPlayerSlotCount; ++slot)
        assert(initializedPlayers[slot - 1] == expectedPlayers[slot]);
    for (std::size_t slot = 1; slot < kPlayerSlotCount; ++slot)
        assert(placedPlayers[slot] == expectedPlayers[slot]);

    assert(detail::BindPlayersForContract(game.data()));
    assert(spawnCalls == 3);
    assert(controllerCalls == 4);
    assert(ensureSlotsCalls == 1);
    assert(hudCalls == 1);
    assert(initCalls == 3);
    assert(placementCalls == 3);
}

void SpawnFailureIsRememberedPerSlot() {
    ResetScenario();
    StartWithPlayerZero(0);
    spawnFailureAt = 2;
    BindMask(0x7u, {0, 1, 2, 3});

    assert(!detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::CoopSpawnFailed);
    assert(spawnCalls == 2);
    assert(ensureSlotsCalls == 0 && hudCalls == 0 && initCalls == 0);
    assert(!detail::BindPlayersForContract(game.data()));
    assert(spawnCalls == 2);
    assert(ensureSlotsCalls == 0 && hudCalls == 0 && initCalls == 0);
}

void SpawnedTypeIsReadBack() {
    ResetScenario();
    StartWithPlayerZero(0);
    wrongTypeAt = 1;
    BindMask(0x3u, {0, 1, 2, 3});

    assert(!detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::PlayerTypeMismatch);
    assert(spawnCalls == 1);
    assert(hudCalls == 0 && initCalls == 0);
    assert(!detail::BindPlayersForContract(game.data()));
    assert(spawnCalls == 1);
}

void InitialPlayerTypeIsValidatedOncePerAttach() {
    ResetScenario();
    StartWithPlayerZero(9);
    const auto twin = AddPlayer(20, kSubPlayerIndex);
    Store(players[0] + kEntityParentOffset, std::uintptr_t{123});
    Store(players[0] + kEntityPlayerTwinOffset, twin);
    Store(twin + kEntityPlayerTwinOffset, players[0]);
    BindMask(0x1u, {8, 0, 0, 0});
    assert(!detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::PlayerTypeMismatch);
    assert(spawnCalls == 0 && hudCalls == 0 && initCalls == 0);
    const std::array<std::uint64_t, 10> expectedMismatch = {
        detail::g_run_contract.start_seed, 0, 0, 8, 9, players[0],
        0, 1000, 123, twin,
    };
    assert(g_OnlinePlayerTypeMismatch == expectedMismatch);
    ClearRunStartContract();
    assert(g_OnlinePlayerTypeMismatch == expectedMismatch);

    ResetScenario();
    StartWithPlayerZero(8);
    BindMask(0x3u, {8, 1, 0, 0});
    assert(detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::Matched);
    assert(spawnCalls == 1 && hudCalls == 1 && initCalls == 1 &&
           placementCalls == 1);
    assert(ensureSlotsCalls == 1);
    const auto player0 = players[0];
    const auto player1 = players[1];
    const auto initialControllerCalls = controllerCalls;

    // Lazarus revives as Lazarus II (11); Eden (9) is a different character.
    Store(player0 + kEntityPlayerTypeOffset, std::uint32_t{11});
    // Esau (20) is an owned, non-selectable twin type; use Bethany (18).
    Store(player1 + kEntityPlayerTypeOffset, std::uint32_t{18});
    assert(detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::Matched);
    assert(spawnCalls == 1 && hudCalls == 1 && initCalls == 1 &&
           placementCalls == 1);
    assert(ensureSlotsCalls == 1);
    assert(controllerCalls == initialControllerCalls);
    assert(initializedPlayers[0] == player1);

    Store(player0 + kEntityPlayerControllerIndexOffset, 1234u);
    assert(detail::BindPlayersForContract(game.data()));
    assert(controllerCalls == initialControllerCalls + 1);
    assert(ensureSlotsCalls == 1 && hudCalls == 1 && initCalls == 1 &&
           placementCalls == 1);
    assert(Load<std::uint32_t>(
               player0 + kEntityPlayerControllerIndexOffset) ==
           kVirtualControllerIds[0]);

    BindMask(0x3u, {8, 1, 0, 0});
    assert(!detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::PlayerTypeMismatch);
    assert(spawnCalls == 1 && ensureSlotsCalls == 1 &&
           hudCalls == 1 && initCalls == 1 && placementCalls == 1);
}

void PlacementFailureRetriesWithoutRespawning() {
    ResetScenario();
    StartWithPlayerZero(0);
    placementFailureAt = 1;
    BindMask(0x3u, {0, 1, 0, 0});

    assert(!detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::PlayerPlacementFailed);
    assert(spawnCalls == 1 && placementCalls == 1);
    assert(ensureSlotsCalls == 0 && hudCalls == 0 && initCalls == 0);

    placementFailureAt = 0;
    assert(detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::Matched);
    assert(spawnCalls == 1 && placementCalls == 2);
    assert(ensureSlotsCalls == 1 && hudCalls == 1 && initCalls == 1);

    assert(detail::BindPlayersForContract(game.data()));
    assert(spawnCalls == 1 && placementCalls == 2);
    assert(ensureSlotsCalls == 1 && hudCalls == 1 && initCalls == 1);
}

void ControllerSlotFailureDoesNotPublishHud() {
    ResetScenario();
    StartWithPlayerZero(8);
    BindMask(0x1u, {8, 0, 0, 0});
    ensureSlotsFailure = true;
    assert(!detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::ControllerSlotMismatch);
    assert(ensureSlotsCalls == 1 && hudCalls == 0 && initCalls == 0);

    ensureSlotsFailure = false;
    assert(detail::BindPlayersForContract(game.data()));
    assert(Snapshot().run == RunStatus::Matched);
    assert(ensureSlotsCalls == 2 && hudCalls == 1 && initCalls == 0);
    assert(controllerSlots[0] ==
           static_cast<int>(kVirtualControllerIds[0]));
}

void ReopenAfterOfflineLeavesNoVirtualSlotResidue() {
    ResetScenario();
    StartWithPlayerZero(8);
    AddPlayer(1, 1);
    BindMask(0x3u, {8, 1, 0, 0});
    assert(detail::BindPlayersForContract(game.data()));
    assert(hudCalls == 1);
    assert(controllerSlots[0] ==
               static_cast<int>(kVirtualControllerIds[0]) &&
           controllerSlots[1] ==
               static_cast<int>(kVirtualControllerIds[1]));

    ClearFrameSource();
    assert(clearSlotsCalls == 1);
    for (const int slot : controllerSlots) assert(slot == -1);
    ClearRunStartContract();

    // Simulate the native offline table being repopulated with physical33
    // before the next online run.
    controllerSlots[0] = 33;
    BindMask(0x3u, {8, 1, 0, 0});
    assert(detail::BindPlayersForContract(game.data()));
    assert(controllerSlots[0] ==
               static_cast<int>(kVirtualControllerIds[0]) &&
           controllerSlots[1] ==
               static_cast<int>(kVirtualControllerIds[1]));
    assert(controllerSlots[2] == -1 && controllerSlots[3] == -1);
    assert(hudCalls == 2);
    assert(ensureSlotsCalls == 2);
}

} // namespace

int main() {
    static_assert(kPlayerSlotCount == 4);
    static_assert(kVirtualControllerIds[2] == 0x10000003u);
    static_assert(kVirtualControllerIds[3] == 0x10000004u);

    constexpr std::size_t kMappedSize = (kRawImageSize + 4095u) & ~4095u;
    auto* image = static_cast<std::uint8_t*>(
        mmap(nullptr, kMappedSize, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANON, -1, 0));
    assert(image != MAP_FAILED);
    WriteJump(image, detail::kSpawnCoPlayerTypeOffset, &SpawnPlayer);
    WriteJump(image, detail::kSetControllerIndexOffset, &SetController);
    WriteJump(image, kApi200HUDAssignPlayerHUDsOffset, &AssignHud);
    WriteJump(image, detail::kInitCoPlayerPostLevelStatsOffset, &InitStats);
    __builtin___clear_cache(reinterpret_cast<char*>(image),
                            reinterpret_cast<char*>(image + kRawImageSize));
    assert(mprotect(image, kMappedSize, PROT_READ | PROT_EXEC) == 0);
    assert(BindEngineImage(reinterpret_cast<std::uintptr_t>(image)));
    SetOnlineInputLifecycleReady(true);
    SetControllerSlotPort(
        {&EnsureSlots, &ClearSlots, &PlaceSpawned, nullptr});

    FourSlotsIgnoreTwinEntityForSlotMapping(false);
    FourSlotsIgnoreTwinEntityForSlotMapping(true);
    SpawnFailureIsRememberedPerSlot();
    SpawnedTypeIsReadBack();
    InitialPlayerTypeIsValidatedOncePerAttach();
    PlacementFailureRetriesWithoutRespawning();
    ControllerSlotFailureDoesNotPublishHud();
    ReopenAfterOfflineLeavesNoVirtualSlotResidue();

    assert(munmap(image, kMappedSize) == 0);
}
'''

PAUSE_BRIDGE_DRIVER = r'''
#include "input_poll_pointer_hook.cpp"

#include <cassert>

namespace isaac::runtime {
void NativeFrameClock::CompleteInputPoll() noexcept {}
}

int main() {
    namespace input = isaac::runtime::online_engine_input;
    input::SetOnlineRunLeaving(true);
    assert(input::UsesVirtualControllers());
    assert(!isaac::runtime::HandleControllerDisconnect(
        nullptr, input::kVirtualControllerIds[0], 0u));
}
'''

LOCAL_TRANSFORM_DRIVER = r'''
#include "online_engine_input.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace isaac::runtime::online_engine_input;

namespace {
struct TransformState {
    unsigned calls{};
    ControllerFrame raw{};
};

ControllerFrame Transform(ControllerFrame raw, void* context) noexcept {
    auto& state = *static_cast<TransformState*>(context);
    ++state.calls;
    state.raw = raw;
    raw.actions = 1u;
    return raw;
}

bool NoFrame(std::uint32_t, InputFrame*, void*) noexcept {
    return false;
}

template <typename T>
void Store(std::uintptr_t address, const T& value) {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
}
}

int main() {
    std::vector<std::uintptr_t> entries(3);
    std::vector<std::uint8_t> neutralDevice(detail::kDeviceGamepadSize, 0);
    std::vector<std::uint8_t> activeDevice(detail::kDeviceGamepadSize, 0);
    std::array<float, kEngineActionCount> neutralActions{};
    std::array<float, kEngineActionCount> activeActions{};
    activeActions[0] = 1.0f;
    activeActions[12] = 1.0f;
    activeActions[13] = 1.0f;
    activeActions[17] = 1.0f;
    activeActions[20] = 1.0f;
    const std::uint8_t active = 1, enabled = 1;
    const std::uint32_t actionCount = kEngineActionCount;
    const std::uint64_t buttons = (1u << 13u) | (1u << 14u) | 1u;
    const auto neutralAddress =
        reinterpret_cast<std::uintptr_t>(neutralDevice.data());
    const auto activeAddress =
        reinterpret_cast<std::uintptr_t>(activeDevice.data());
    const auto neutralActionsAddress =
        reinterpret_cast<std::uintptr_t>(neutralActions.data());
    const auto activeActionsAddress =
        reinterpret_cast<std::uintptr_t>(activeActions.data());
    const std::uint32_t neutralId = 1;
    const std::uint32_t activeId = 33;
    Store(neutralAddress + 0x08u, neutralId);
    Store(neutralAddress + detail::kDeviceActiveOffset, active);
    Store(neutralAddress + detail::kDeviceEnabledOffset, enabled);
    Store(neutralAddress + detail::kDeviceActionCountOffset, actionCount);
    Store(neutralAddress + detail::kDeviceActionCurrentPointerOffset,
          neutralActionsAddress);
    Store(activeAddress + 0x08u, activeId);
    Store(activeAddress + detail::kDeviceActiveOffset, active);
    Store(activeAddress + detail::kDeviceEnabledOffset, enabled);
    Store(activeAddress + detail::kDeviceActionCountOffset, actionCount);
    Store(activeAddress + detail::kDeviceButtonsCurrentOffset, buttons);
    Store(activeAddress + detail::kDeviceActionCurrentPointerOffset,
          activeActionsAddress);
    entries[0] = 0;
    entries[1] = neutralAddress;
    entries[2] = activeAddress;

    std::vector<std::uint8_t> manager(0x20);
    const auto managerAddress =
        reinterpret_cast<std::uintptr_t>(manager.data());
    const auto begin = reinterpret_cast<std::uintptr_t>(entries.data());
    const auto end = begin + entries.size() * sizeof(std::uintptr_t);
    const auto capacity = end;
    Store(managerAddress + detail::kManagerDeviceBeginOffset, begin);
    Store(managerAddress + detail::kManagerDeviceEndOffset, end);
    Store(managerAddress + detail::kManagerDeviceCapacityOffset, capacity);

    TransformState transform{};
    SetLocalControllerTransform(&Transform, &transform);
    SetFrameSource(&NoFrame, nullptr);
    BeforeNativePoll(manager.data());
    const auto controller = ReadLocalController();
    assert(transform.calls == 1);
    assert((transform.raw.buttons & kChatButtonMask) != 0u);
    assert((transform.raw.buttons & kPauseButtonMask) != 0u);
    assert((transform.raw.actions & kMenuActionMask) != 0u);
    assert(controller.actions == 1u);
    const auto shared = SanitizeSharedController(transform.raw);
    assert((shared.buttons & (kChatButtonMask | kPauseButtonMask)) == 0u);
    assert((shared.buttons & 1u) != 0u);
    ClearFrameSource();
}
'''


class OnlineEngineInputTests(unittest.TestCase):
    def _compile(self, driver: str, *flags: str):
        with tempfile.TemporaryDirectory(prefix="isaac-online-input-") as directory:
            path = Path(directory)
            source = path / "driver.cpp"
            binary = path / "driver"
            source.write_text(driver.lstrip(), encoding="utf-8")
            build = subprocess.run(
                [
                    "c++",
                    "-std=c++23",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-pthread",
                    *flags,
                    "-I",
                    str(SOURCE),
                    "-I",
                    str(SRC),
                    str(source),
                    "-o",
                    str(binary),
                ],
                text=True,
                capture_output=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_active_interface_state_machine(self):
        self._compile(ACTIVE_DRIVER, "-DISAAC_RUNTIME_ONLINE_INPUT=1")

    def test_default_build_is_inactive(self):
        self._compile(INACTIVE_DRIVER)

    def test_60hz_phases_are_ordered_and_consume_edges_once(self):
        self._compile(CADENCE_60_DRIVER, "-DISAAC_RUNTIME_ONLINE_INPUT=1")

    def test_host_coop_binding_spawns_each_continuous_player_slot(self):
        if platform.system() != "Darwin" or platform.machine() != "arm64":
            self.skipTest("需要 Apple ARM64 host 执行本地引擎调用桩")
        self._compile(HOST_COOP_DRIVER, "-DISAAC_RUNTIME_ONLINE_INPUT=1")

    def test_online_controller_disconnect_does_not_stop_pause_input(self):
        with tempfile.TemporaryDirectory(prefix="isaac-online-pause-") as directory:
            path = Path(directory)
            shim = path / "lib" / "util" / "sys" / "rw_pages.hpp"
            shim.parent.mkdir(parents=True)
            shim.write_text("""#pragma once
#include <cstddef>
#include <cstdint>
namespace exl::util {
struct RwPages {
    std::uintptr_t address;
    RwPages(std::uintptr_t value, std::size_t) : address(value) {}
    std::uintptr_t GetRw() const { return address; }
    void Flush() {}
};
}
""", encoding="utf-8")
            source = path / "pause_bridge.cpp"
            binary = path / "pause_bridge"
            source.write_text(PAUSE_BRIDGE_DRIVER.lstrip(), encoding="utf-8")
            build = subprocess.run(
                [
                    "c++",
                    "-std=c++23",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-DISAAC_RUNTIME_ONLINE_INPUT=1",
                    "-I",
                    str(path),
                    "-I",
                    str(POLL.parent),
                    "-I",
                    str(SOURCE),
                    "-I",
                    str(SRC),
                    str(source),
                    "-o",
                    str(binary),
                ],
                text=True,
                capture_output=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_local_controller_transform_and_shared_sanitize(self):
        self._compile(LOCAL_TRANSFORM_DRIVER, "-DISAAC_RUNTIME_ONLINE_INPUT=1")

    def test_native_coop_spawn_finalizes_after_controller_binding(self):
        implementation = (SOURCE / "online_engine_input.hpp").read_text(encoding="utf-8")
        bind = implementation.split("inline bool BindPlayersForContract(", 1)[1]
        bind = bind.split("inline void DeactivateNative(", 1)[0]
        self.assertIn("kInitCoPlayerPostLevelStatsOffset = 0x29BA8C", implementation)
        controller = bind.index(
            "setController(engine_memory::AsObject(slots.players[slot])"
        )
        ensure = bind.index("g_controller_slot_port.ensure(")
        assign = bind.index("assignHud(engine_memory::AsObject(gameAddress")
        stats = bind.index(
            "initPostLevelStats(engine_memory::AsObject(slots.players[slot]))"
        )
        placement_loop = bind.index(
            "g_controller_slot_port.place_spawned("
        )
        placement_flag = bind.index(
            "g_coop_spawn_placed[slot] = true"
        )
        self.assertLess(controller, ensure)
        self.assertLess(ensure, assign)
        self.assertLess(assign, stats)
        self.assertLess(controller, placement_loop)
        self.assertLess(placement_flag, ensure)
        self.assertLess(
            bind.index("if (!g_controller_slots_ready)"),
            bind.index("g_controller_slots_ready = true"),
        )
        self.assertIn("g_coop_spawn_initialized[slot] = true", bind)
        self.assertIn("g_coop_spawn_placed[slot] = true", bind)
        self.assertIn("PlayerPlacementFailed", implementation)
        self.assertIn("detail::GuardImage(imageBase, detail::kInitCoPlayerPostLevelStatsOffset",
                      implementation)
        self.assertIn("ControllerSlotUnavailable", implementation)
        self.assertIn("ControllerSlotMismatch", implementation)
        self.assertIn("SetControllerSlotPort", implementation)
        self.assertNotIn("0x43E3B4", implementation)
        self.assertNotIn("0x43E3F4", implementation)

    def test_existing_hooks_own_the_seam(self):
        poll = POLL.read_text(encoding="utf-8")
        lifecycle = LIFECYCLE.read_text(encoding="utf-8")
        self.assertIn('#include "online_engine_input.hpp"', poll)
        self.assertIn('#include "online_engine_input.hpp"', lifecycle)
        self.assertLess(
            poll.index("online_engine_input::BeforeNativePoll(manager)"),
            poll.index("CurrentInputPollOriginal()(manager)"),
        )
        self.assertLess(
            poll.index("online_engine_input::AfterNativePoll(manager)"),
            poll.index("NativeFrameClock::CompleteInputPoll()"),
        )
        self.assertIn("online_engine_input::AllowGameInput(game)", lifecycle)
        self.assertIn("online_engine_input::BeginGameUpdate(game)", lifecycle)
        self.assertIn("online_engine_input::EndGameUpdate()", lifecycle)
        self.assertIn("online_engine_input::AllowGameInterpolate()", lifecycle)
        self.assertIn("online_engine_input::EndGameInterpolate()", lifecycle)


if __name__ == "__main__":
    unittest.main()
