#pragma once

#include <cstdint>

namespace isaac::runtime {
// Source render intervals only. Generated frames must not feed this estimate.
struct FrameCadence {
    static constexpr std::uint64_t frequency = 19200000;
    std::uint64_t last{}, elapsed{};
    unsigned samples{}, lateSubmits{};
    bool enabled{};

    bool Advance(std::uint64_t now) noexcept {
        if (!last || now <= last || now - last >= frequency / 10) {
            *this = {};
            last = now;
            return false;
        }
        elapsed += now - last;
        last = now;
        if (++samples == 24) {
            const auto span = frequency * samples;
            const auto low = enabled ? 21u : 24u;
            const auto high = enabled ? 46u : 39u;
            // At the display limit, two presents can throttle the source to
            // 30 Hz. Release it when updates regularly leave no submit slot.
            enabled = lateSubmits < 6 && span >= elapsed * low && span <= elapsed * high;
            samples = 0;
            lateSubmits = 0;
            elapsed = 0;
        }
        return enabled;
    }
};
}
