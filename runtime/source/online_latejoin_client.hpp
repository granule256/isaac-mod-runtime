#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace isaac::runtime::online_latejoin_client {

enum class BoundaryOrigin : std::uint8_t {
    NativeTransitionComplete,
    GameUpdate,
};

struct Boundary {
    std::uint64_t generation{};
    std::uint64_t frame{};
    BoundaryOrigin origin{BoundaryOrigin::NativeTransitionComplete};
};

// Correlation metadata only. The native port must separately validate the
// complete join identity, including seed, ticket, slot and input generation.
struct Request {
    std::uint64_t id{};
    std::uint64_t source_generation{};
    std::uint64_t effective_frame{};
    bool joining_client{};
    std::uint32_t seed{};
    std::uint8_t source_player_count{};
};

enum class BoundaryResult : std::uint8_t { Waiting, Complete, Fatal };
enum class State : std::uint8_t {
    Idle,
    Pending,
    GuestStaged,
    HostCaptured,
    NativeCommitted,
    Failed,
};

struct Port {
    bool (*begin)(const Request&, void*) noexcept{};
    bool (*stage)(const std::uint8_t*, std::size_t, void*) noexcept{};
    BoundaryResult (*capture)(const Boundary&, std::vector<std::uint8_t>&, void*) noexcept{};
    BoundaryResult (*commit)(const Boundary&, void*) noexcept{};
    void (*clear)(void*) noexcept{};
    void* context{};

    [[nodiscard]] bool Ready() const noexcept {
        return begin && stage && capture && commit && clear;
    }
};

} // namespace isaac::runtime::online_latejoin_client
