#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace isaac::runtime::online_frame_sync {

using Pad = std::uint64_t;

inline constexpr std::uint32_t kTickRateHz = 30;
inline constexpr std::uint32_t kInputCadence60Hz = 60;
inline constexpr std::size_t kMaxPlayers = 4;
inline constexpr std::size_t kInitialPlayerCount = 2;
inline constexpr std::uint8_t kMinInputDelayTicks = 1;
inline constexpr std::uint8_t kMaxInputDelayTicks = 5;
inline constexpr std::uint8_t kMinSixtyHzInputDelayHalfSteps = 3;
inline constexpr std::uint8_t kMaxSixtyHzInputDelayHalfSteps = 4;
inline constexpr std::uint8_t kDefaultInputDelayTicks = 3;
inline constexpr std::size_t kMaxRemoteLeadTicks =
    2U * static_cast<std::size_t>(kMaxInputDelayTicks) + 1U;
inline constexpr Pad kZeroInput = 0;
inline constexpr std::uint8_t kNoRosterSlot = 0xFF;

struct RosterTransition {
    std::uint64_t old_generation{};
    std::uint64_t new_generation{};
    std::uint64_t effective_frame{};
    std::size_t player_count{};
    std::size_t local_player{};
    std::array<std::uint8_t, kMaxPlayers> old_to_new{
        kNoRosterSlot, kNoRosterSlot, kNoRosterSlot, kNoRosterSlot};

    [[nodiscard]] bool SameAs(const RosterTransition& other) const noexcept {
        return old_generation == other.old_generation &&
               new_generation == other.new_generation &&
               effective_frame == other.effective_frame &&
               player_count == other.player_count &&
               local_player == other.local_player &&
               old_to_new == other.old_to_new;
    }
};

[[nodiscard]] constexpr Pad PackPad(std::uint32_t buttons,
                                    std::int8_t left_x = 0,
                                    std::int8_t left_y = 0,
                                    std::int8_t right_x = 0,
                                    std::int8_t right_y = 0) noexcept {
    return static_cast<Pad>(buttons) |
           (static_cast<Pad>(static_cast<std::uint8_t>(left_x)) << 32U) |
           (static_cast<Pad>(static_cast<std::uint8_t>(left_y)) << 40U) |
           (static_cast<Pad>(static_cast<std::uint8_t>(right_x)) << 48U) |
           (static_cast<Pad>(static_cast<std::uint8_t>(right_y)) << 56U);
}

[[nodiscard]] constexpr std::uint32_t PadButtons(Pad pad) noexcept {
    return static_cast<std::uint32_t>(pad);
}

namespace detail {

[[nodiscard]] constexpr std::int8_t AxisAt(Pad pad,
                                           unsigned int shift) noexcept {
    const auto raw = static_cast<std::uint8_t>((pad >> shift) & 0xFFU);
    return raw < 0x80U
               ? static_cast<std::int8_t>(raw)
               : static_cast<std::int8_t>(static_cast<int>(raw) - 0x100);
}

} // namespace detail

[[nodiscard]] constexpr std::int8_t PadLeftX(Pad pad) noexcept {
    return detail::AxisAt(pad, 32U);
}

[[nodiscard]] constexpr std::int8_t PadLeftY(Pad pad) noexcept {
    return detail::AxisAt(pad, 40U);
}

[[nodiscard]] constexpr std::int8_t PadRightX(Pad pad) noexcept {
    return detail::AxisAt(pad, 48U);
}

[[nodiscard]] constexpr std::int8_t PadRightY(Pad pad) noexcept {
    return detail::AxisAt(pad, 56U);
}

struct InputPacket {
    std::uint64_t generation{};
    std::uint64_t frame{};
    std::uint8_t player{};
    Pad pad{};
};

enum class BeginResult : std::uint8_t {
    Started,
    InvalidPlayerCount,
    InvalidLocalPlayer,
    InvalidDelay,
    FrameOverflow,
};

enum class SubmitResult : std::uint8_t {
    Accepted,
    Duplicate,
    NotActive,
    WrongGeneration,
    InvalidPlayer,
    StaleFrame,
    FarFutureFrame,
    ConflictingDuplicate,
};

enum class TransitionResult : std::uint8_t {
    Queued,
    Duplicate,
    NotActive,
    WrongGeneration,
    StaleFrame,
    FarFutureFrame,
    InvalidMapping,
    TransitionPending,
    ConflictingDuplicate,
};

class FrameSync {
public:
    FrameSync() noexcept = default;

    [[nodiscard]] BeginResult BeginGeneration(
        std::uint64_t generation,
        std::size_t player_count = kInitialPlayerCount,
        std::size_t local_player = 0,
        std::uint8_t input_delay_ticks = kDefaultInputDelayTicks,
        std::uint64_t first_frame = 0,
        std::uint32_t input_cadence_hz = kTickRateHz) noexcept {
        if (player_count == 0 || player_count > kMaxPlayers)
            return BeginResult::InvalidPlayerCount;
        if (local_player >= player_count)
            return BeginResult::InvalidLocalPlayer;
        if (input_cadence_hz != kTickRateHz &&
            input_cadence_hz != kInputCadence60Hz)
            return BeginResult::InvalidDelay;
        if ((input_cadence_hz == kTickRateHz &&
             (input_delay_ticks < kMinInputDelayTicks ||
              input_delay_ticks > kMaxInputDelayTicks)) ||
            (input_cadence_hz == kInputCadence60Hz &&
             (input_delay_ticks < kMinSixtyHzInputDelayHalfSteps ||
              input_delay_ticks > kMaxSixtyHzInputDelayHalfSteps)))
            return BeginResult::InvalidDelay;
        const auto maximum_remote_lead =
            static_cast<std::uint64_t>(2U * input_delay_ticks);
        if (first_frame >
            std::numeric_limits<std::uint64_t>::max() - maximum_remote_lead)
            return BeginResult::FrameOverflow;

        Stop();
        active_ = true;
        generation_ = generation;
        player_count_ = player_count;
        local_player_ = local_player;
        input_delay_ticks_ = input_delay_ticks;
        input_cadence_hz_ = input_cadence_hz;
        current_frame_ = first_frame;
        first_frame_ = first_frame;
        ClearPending();
        committed_transition_.reset();
        last_transition_.reset();

        // Frames before the first delayed input are conceptually zero. They
        // let the simulation start without requiring inputs for ticks that
        // predate the first local sample.
        for (std::size_t offset = 0; offset < input_delay_ticks; ++offset) {
            auto& slot = SlotFor(first_frame + offset);
            for (std::size_t player = 0; player < player_count_; ++player)
                slot.present[player] = true;
        }

        return BeginResult::Started;
    }

    void Stop() noexcept {
        active_ = false;
        generation_ = 0;
        player_count_ = 0;
        local_player_ = 0;
        input_delay_ticks_ = kDefaultInputDelayTicks;
        input_cadence_hz_ = kTickRateHz;
        current_frame_ = 0;
        first_frame_ = 0;
        ClearSlots();
    }

    [[nodiscard]] SubmitResult SubmitLocalInput(Pad pad) noexcept {
        if (!active_)
            return SubmitResult::NotActive;
        return StoreInput(LocalTargetFrame(), local_player_, pad);
    }

    [[nodiscard]] SubmitResult SubmitRemoteInput(
        const InputPacket& packet) noexcept {
        if (!active_)
            return SubmitResult::NotActive;
        if (pending_initialized_ &&
            packet.generation == pending_generation_) {
            return StoreInputIn(
                pending_slots_,
                packet.frame,
                packet.player,
                packet.pad,
                pending_player_count_,
                pending_first_frame_);
        }
        if (packet.generation != generation_)
            return SubmitResult::WrongGeneration;
        if (packet.player >= player_count_)
            return SubmitResult::InvalidPlayer;
        if (packet.frame < current_frame_)
            return SubmitResult::StaleFrame;
        if (pending_initialized_ &&
            packet.frame >= pending_transition_.effective_frame)
            return SubmitResult::StaleFrame;
        if (packet.frame > LatestAcceptedFrame())
            return SubmitResult::FarFutureFrame;
        return StoreInput(packet.frame, packet.player, packet.pad);
    }

    [[nodiscard]] bool CanAdvance() const noexcept {
        if (!active_ ||
            current_frame_ == std::numeric_limits<std::uint64_t>::max())
            return false;

        const auto* slot = FindSlot(current_frame_);
        if (slot == nullptr)
            return false;
        for (std::size_t player = 0; player < player_count_; ++player) {
            if (!slot->present[player])
                return false;
        }
        return true;
    }

    bool TryAdvance() noexcept {
        if (!CanAdvance())
            return false;
        ++current_frame_;
        CommitPendingIfDue();
        return true;
    }

    [[nodiscard]] bool Active() const noexcept {
        return active_;
    }

    [[nodiscard]] std::uint64_t Generation() const noexcept {
        return generation_;
    }

    [[nodiscard]] std::size_t PlayerCount() const noexcept {
        return player_count_;
    }

    [[nodiscard]] std::size_t LocalPlayer() const noexcept {
        return local_player_;
    }

    [[nodiscard]] std::uint8_t InputDelayTicks() const noexcept {
        return input_delay_ticks_;
    }

    [[nodiscard]] std::uint32_t InputCadenceHz() const noexcept {
        return input_cadence_hz_;
    }

    [[nodiscard]] std::uint8_t InputDelayHalfSteps() const noexcept {
        return input_delay_ticks_;
    }

    [[nodiscard]] std::uint32_t InputDelayMilliseconds() const noexcept {
        return static_cast<std::uint32_t>(
            input_delay_ticks_ * 1000U / input_cadence_hz_);
    }

    [[nodiscard]] std::uint64_t CurrentFrame() const noexcept {
        return current_frame_;
    }

    [[nodiscard]] std::uint64_t LocalTargetFrame() const noexcept {
        if (!active_)
            return current_frame_;
        const auto maximum = std::numeric_limits<std::uint64_t>::max();
        return current_frame_ > maximum - input_delay_ticks_
                   ? maximum
                   : current_frame_ + input_delay_ticks_;
    }

    [[nodiscard]] std::uint64_t RemoteHorizonFrame() const noexcept {
        if (!active_)
            return current_frame_;
        const auto maximum = std::numeric_limits<std::uint64_t>::max();
        // The peer can consume the input for this frame's delayed sample
        // before this client commits the frame, then send one more sample.
        const auto lead = static_cast<std::uint64_t>(2U * input_delay_ticks_ + 1U);
        return current_frame_ > maximum - lead
                   ? maximum
                   : current_frame_ + lead;
    }

    [[nodiscard]] std::array<Pad, kMaxPlayers>
    CurrentInputs() const noexcept {
        std::array<Pad, kMaxPlayers> inputs{};
        const auto* slot = FindSlot(current_frame_);
        if (slot != nullptr)
            inputs = slot->pads;
        return inputs;
    }

    [[nodiscard]] TransitionResult
    QueueRosterTransition(const RosterTransition& transition) noexcept;

    [[nodiscard]] std::optional<RosterTransition>
    TakeCommittedRosterTransition() noexcept {
        auto result = committed_transition_;
        committed_transition_.reset();
        return result;
    }

    [[nodiscard]] bool HasPendingRosterTransition() const noexcept {
        return pending_initialized_;
    }

private:
    static constexpr std::size_t kBufferedFrameCount =
        kMaxRemoteLeadTicks + 1U;

    struct FrameSlot {
        std::uint64_t frame{};
        bool initialized{};
        std::array<Pad, kMaxPlayers> pads{};
        std::array<bool, kMaxPlayers> present{};
    };

    [[nodiscard]] std::uint64_t LatestAcceptedFrame() const noexcept {
        return RemoteHorizonFrame();
    }

    [[nodiscard]] SubmitResult StoreInput(std::uint64_t frame,
                                          std::size_t player,
                                          Pad pad) noexcept {
        return StoreInputIn(
            slots_, frame, player, pad, player_count_, current_frame_);
    }

    [[nodiscard]] SubmitResult StoreInputIn(
        std::array<FrameSlot, kBufferedFrameCount>& slots,
        std::uint64_t frame,
        std::size_t player,
        Pad pad,
        std::size_t player_count,
        std::uint64_t earliest_frame) noexcept {
        if (player >= player_count ||
            frame < earliest_frame ||
            frame - earliest_frame > kMaxRemoteLeadTicks)
            return SubmitResult::FarFutureFrame;
        auto& slot = SlotFor(slots, frame);
        if (slot.present[player])
            return slot.pads[player] == pad ? SubmitResult::Duplicate
                                            : SubmitResult::ConflictingDuplicate;
        slot.pads[player] = pad;
        slot.present[player] = true;
        return SubmitResult::Accepted;
    }

    FrameSlot& SlotFor(std::uint64_t frame) noexcept {
        return SlotFor(slots_, frame);
    }

    static FrameSlot& SlotFor(
        std::array<FrameSlot, kBufferedFrameCount>& slots,
        std::uint64_t frame) noexcept {
        auto& slot = slots[frame % kBufferedFrameCount];
        if (!slot.initialized || slot.frame != frame) {
            slot.frame = frame;
            slot.initialized = true;
            slot.pads.fill(kZeroInput);
            slot.present.fill(false);
        }
        return slot;
    }

    [[nodiscard]] const FrameSlot* FindSlot(
        std::uint64_t frame) const noexcept {
        return FindSlot(slots_, frame);
    }

    [[nodiscard]] static const FrameSlot* FindSlot(
        const std::array<FrameSlot, kBufferedFrameCount>& slots,
        std::uint64_t frame) noexcept {
        const auto& slot = slots[frame % kBufferedFrameCount];
        return slot.initialized && slot.frame == frame ? &slot : nullptr;
    }

    void ClearSlots() noexcept {
        ClearSlots(slots_);
    }

    static void ClearSlots(
        std::array<FrameSlot, kBufferedFrameCount>& slots) noexcept {
        for (auto& slot : slots) {
            slot.frame = 0;
            slot.initialized = false;
            slot.pads.fill(kZeroInput);
            slot.present.fill(false);
        }
    }

    static bool ValidTransition(const RosterTransition& transition,
                                std::uint64_t generation,
                                std::uint64_t current_frame) noexcept {
        if (transition.new_generation == 0 ||
            transition.new_generation == transition.old_generation ||
            transition.player_count == 0 ||
            transition.player_count > kMaxPlayers ||
            transition.local_player >= transition.player_count ||
            transition.effective_frame < current_frame ||
            transition.effective_frame >
                static_cast<std::uint64_t>(current_frame) +
                    kMaxRemoteLeadTicks)
            return false;

        std::array<bool, kMaxPlayers> used{};
        for (std::size_t slot = 0; slot < kMaxPlayers; ++slot) {
            const auto mapped = transition.old_to_new[slot];
            if (mapped == kNoRosterSlot)
                continue;
            if (mapped >= transition.player_count || used[mapped])
                return false;
            used[mapped] = true;
        }
        for (std::size_t slot = 0; slot < transition.player_count; ++slot)
            if (!used[slot])
                return false;
        return transition.old_generation == generation;
    }

    void InitializePending(
        const RosterTransition& transition) noexcept {
        pending_transition_ = transition;
        pending_generation_ = transition.new_generation;
        pending_player_count_ = transition.player_count;
        pending_local_player_ = transition.local_player;
        pending_first_frame_ = transition.effective_frame;
        ClearSlots(pending_slots_);
        for (std::size_t offset = 0; offset < input_delay_ticks_; ++offset) {
            auto& slot = SlotFor(
                pending_slots_,
                pending_first_frame_ + offset);
            for (std::size_t player = 0;
                 player < pending_player_count_;
                 ++player)
                slot.present[player] = true;
        }
        pending_initialized_ = true;
    }

    void CommitPendingIfDue() noexcept {
        if (!pending_initialized_ ||
            current_frame_ != pending_transition_.effective_frame)
            return;
        slots_ = pending_slots_;
        generation_ = pending_generation_;
        player_count_ = pending_player_count_;
        local_player_ = pending_local_player_;
        committed_transition_ = pending_transition_;
        last_transition_ = pending_transition_;
        ClearPending();
    }

    void ClearPending() noexcept {
        pending_initialized_ = false;
        pending_transition_ = {};
        pending_generation_ = 0;
        pending_player_count_ = 0;
        pending_local_player_ = 0;
        pending_first_frame_ = 0;
        ClearSlots(pending_slots_);
    }

    std::array<FrameSlot, kBufferedFrameCount> slots_{};
    std::array<FrameSlot, kBufferedFrameCount> pending_slots_{};
    std::uint64_t generation_{};
    std::uint64_t current_frame_{};
    std::uint64_t first_frame_{};
    std::size_t player_count_{};
    std::size_t local_player_{};
    std::uint8_t input_delay_ticks_{kDefaultInputDelayTicks};
    std::uint32_t input_cadence_hz_{kTickRateHz};
    RosterTransition pending_transition_{};
    std::uint64_t pending_generation_{};
    std::size_t pending_player_count_{};
    std::size_t pending_local_player_{};
    std::uint64_t pending_first_frame_{};
    std::optional<RosterTransition> committed_transition_{};
    std::optional<RosterTransition> last_transition_{};
    bool pending_initialized_{};
    bool active_{};

};

inline TransitionResult FrameSync::QueueRosterTransition(
    const RosterTransition& transition) noexcept {
    if (!active_)
        return TransitionResult::NotActive;
    if (last_transition_ && last_transition_->SameAs(transition))
        return TransitionResult::Duplicate;
    if (pending_initialized_) {
        if (pending_transition_.SameAs(transition))
            return TransitionResult::Duplicate;
        if (pending_transition_.old_generation ==
                transition.old_generation &&
            pending_transition_.new_generation ==
                transition.new_generation)
            return TransitionResult::ConflictingDuplicate;
        return TransitionResult::TransitionPending;
    }
    if (!ValidTransition(transition, generation_, current_frame_))
        return transition.old_generation != generation_
                   ? TransitionResult::WrongGeneration
                   : TransitionResult::InvalidMapping;
    InitializePending(transition);
    CommitPendingIfDue();
    return TransitionResult::Queued;
}

} // namespace isaac::runtime::online_frame_sync
