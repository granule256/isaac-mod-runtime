#pragma once

#include <cstdint>

namespace isaac::runtime {
// The manager advances once per native cycle even when it skips Render.
// A long update in a single cycle can still be followed by a real frame.
constexpr bool MissedRender(std::uint64_t source, std::uint64_t current) noexcept {
    return current > source && current - source == 2;
}
// A fast second cycle can end before the first prediction is due. The next
// input/update boundary is still useful if the engine has not begun drawing.
constexpr bool LatePredictionSlot(std::uint64_t cycles, std::uint64_t age,
                                  bool beforeScene) noexcept {
    return !beforeScene && cycles == 3 && age >= 12 * 19200 && age <= 22 * 19200;
}
// Only a second missed pair of native cycles can use the retained texture.
// Leave at least 14 ms after the first draw. Never wait on the game thread.
constexpr bool SecondPredictionSlot(std::uint64_t cycles, std::uint64_t age,
                                    std::uint64_t gap, bool beforeScene) noexcept {
    return !beforeScene && cycles == 4 && age >= 29 * 19200 && age <= 40 * 19200 &&
           gap >= 14 * 19200;
}
// A room may reload at the same index and resolution within a single refresh.
// Track the native load boundary even if the game omits the next render.
struct PredictionScene {
    std::uint64_t room{}, level{};
    bool loading{};
    constexpr bool Continues(PredictionScene next) const noexcept {
        return !loading && !next.loading && room == next.room && level == next.level;
    }
};
// Protect the last rendered player, never a position sampled mid-update.
struct PredictionFocus {
    float x{}, y{};
    bool valid{};
    static constexpr PredictionFocus FromScreen(float px, float py, float w, float h) noexcept {
        if (!(w > 0 && h > 0 && px >= 0 && px <= w && py >= 0 && py <= h)) return {};
        return {px/w, py/h, true};
    }
    constexpr bool AllowsTurn(bool combat, bool beforeScene, bool second,
                              std::uint64_t age, bool crowded = false) const noexcept {
        if (!valid || !combat) return false;
        // At scene start a missed render is already confirmed by the caller.
        // Preserve input response when updates still fit one refresh. Only
        // fill a late first slot in dense combat, never queue a second here.
        if (beforeScene) return crowded && !second && age >= 18*19200 && age <= 22*19200;
        return age <= (second ? 40u : 22u)*19200;
    }
};
// Never extrapolate the old direction across a start, stop or reversal.
struct PredictionInput {
    unsigned previous{};
    bool changed{};
    void Observe(unsigned directions) noexcept {
        changed |= directions != previous;
        previous = directions;
    }
    bool Consume() noexcept {
        const bool interrupt = changed;
        changed = false;
        return interrupt;
    }
};
// Source render intervals only. Generated frames must not feed this estimate.
struct FrameCadence {
    static constexpr std::uint64_t frequency = 19200000;
    std::uint64_t last{}, elapsed{};
    unsigned samples{}, lateSubmits{};
    bool enabled{}, fighting{}, crowded{};

    bool Advance(std::uint64_t now, bool combat = false, unsigned live = 0,
                 bool sustain = true) noexcept {
        // Two submissions can cap source rendering at 30 Hz even after all
        // work disappears. Re-sample without generation once at load exit.
        const bool released = !combat && (fighting || (crowded && live <= 16));
        fighting = combat;
        crowded = live >= 64 || (crowded && live > 16);
        if (released || !last || now <= last || now - last >= frequency / 10) {
            *this = {};
            fighting = combat;
            crowded = live >= 64;
            last = now;
            return false;
        }
        elapsed += now - last;
        last = now;
        if (++samples >= (combat ? 12u : 24u)) {
            const auto span = frequency * samples;
            // Bursts of two updates can pull a crowded combat window just
            // below 21 Hz. Keep its history until load drops or progress stalls.
            const auto low = sustain && combat && live>=64 ? (enabled ? 18u : 21u)
                                                            : (enabled ? 21u : 24u);
            // During combat a missed refresh often leaves the original rate
            // above 40 Hz. Allow these intervals without enabling at 60 Hz.
            const auto high = combat ? (enabled ? 59u : 58u) : (enabled ? 46u : 39u);
            // At the display limit, two presents can throttle the source to
            // 30 Hz. Release it when updates regularly leave no submit slot.
            // Combat can use both slots even if the real frame is submitted
            // at scene start. Restore the display-limit guard after combat.
            enabled = (combat || lateSubmits < 6) && span >= elapsed * low && span <= elapsed * high;
            samples = 0;
            lateSubmits = 0;
            elapsed = 0;
        }
        return enabled;
    }
};
}
