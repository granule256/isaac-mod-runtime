#pragma once

#include <atomic>
#include <cstdint>
#include <random>

namespace isaac::runtime::online_game_random {

inline std::mt19937 g_simulation{};
inline std::atomic<std::uintptr_t> g_simulation_thread{};
inline std::uint32_t g_draws{};

inline std::uintptr_t ThreadToken() noexcept {
#if defined(__SWITCH__)
    std::uintptr_t token{};
    asm volatile("mrs %0, tpidrro_el0" : "=r"(token));
    return token;
#else
    static thread_local unsigned char token;
    return reinterpret_cast<std::uintptr_t>(&token);
#endif
}

inline void Seed(std::uint32_t seed) noexcept {
    g_simulation.seed(seed);
    g_draws = 0;
}

// The game thread owns the online stream. Rendering and other threads keep
// using the engine's original process RNG.
class Scope {
public:
    explicit Scope(bool enabled = true) noexcept : enabled_(enabled) {
        if (enabled_)
            previous_ = g_simulation_thread.exchange(ThreadToken(), std::memory_order_relaxed);
    }

    ~Scope() {
        if (enabled_) g_simulation_thread.store(previous_, std::memory_order_relaxed);
    }

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    bool enabled_;
    std::uintptr_t previous_{};
};

// A local menu may run inside the game update hook. Keep its cosmetic draws
// on the original process stream so only synchronized world work consumes the
// online stream. Nested local menus restore the previous owner exactly.
class LocalScope {
public:
    explicit LocalScope(bool enabled = true) noexcept : enabled_(enabled) {
        if (enabled_)
            previous_ = g_simulation_thread.exchange(0, std::memory_order_relaxed);
    }
    ~LocalScope() {
        if (enabled_) g_simulation_thread.store(previous_, std::memory_order_relaxed);
    }
    LocalScope(const LocalScope&) = delete;
    LocalScope& operator=(const LocalScope&) = delete;
private:
    bool enabled_{};
    std::uintptr_t previous_{};
};

inline std::uint64_t Next(std::uint64_t (*original)()) noexcept {
    const auto owner = g_simulation_thread.load(std::memory_order_relaxed);
    if (!owner || owner != ThreadToken()) return original();
    ++g_draws;
    return g_simulation();
}

} // namespace isaac::runtime::online_game_random
