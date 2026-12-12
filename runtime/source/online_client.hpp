#pragma once

#include "online_engine_input.hpp"
#include "online_latejoin_client.hpp"
#include "online_session.hpp"
#include "online_tcp_transport.hpp"

namespace isaac::runtime::online {

// The wire format contains the native actions, raw buttons and four signed
// stick axes. Five bits per axis preserve neutral and both full deflections.
[[nodiscard]] constexpr online_frame_sync::Pad EncodeController(
    const online_engine_input::ControllerFrame& controller) noexcept {
    using namespace online_engine_input;
    const auto axis = [](std::int16_t value) {
        const int scaled = static_cast<int>(value) * 15;
        const int rounded = (scaled + (scaled < 0 ? -16383 : 16383)) / 32767;
        return static_cast<std::uint64_t>(rounded & 31);
    };
    return (controller.buttons & kButtonMask) |
           (static_cast<std::uint64_t>(controller.actions & kActionMask) << 18) |
           (axis(controller.left_x) << 42) |
           (axis(controller.left_y) << 47) |
           (axis(controller.right_x) << 52) |
           (axis(controller.right_y) << 57);
}

[[nodiscard]] constexpr online_engine_input::ControllerFrame DecodeController(
    online_frame_sync::Pad pad) noexcept {
    using namespace online_engine_input;
    const auto axis = [pad](unsigned shift) {
        const int encoded = static_cast<int>((pad >> shift) & 31);
        const int value = encoded > 16 ? encoded - 32 : encoded;
        return static_cast<std::int16_t>(value == 16 ? -32767 : value * 32767 / 15);
    };
    return {static_cast<std::uint32_t>(pad) & kButtonMask,
            static_cast<std::uint32_t>(pad >> 18) & kActionMask,
            axis(42), axis(47), axis(52), axis(57)};
}

class Client {
public:
    static constexpr std::size_t kMaxNodes = 5;
    static constexpr std::string_view kClusterBuild = "switch-179b-input-v3";
    static constexpr std::string_view kConfiguredBuild = "switch-179b-input-v4";
    static constexpr std::string_view kConfiguredDailyBuild = "switch-179b-input-v4-daily";
    static constexpr std::string_view kDailyBuild = "switch-179b-input-v3-daily";
    static constexpr std::string_view kTransitionBuild = "switch-179b-input-v5";
    static constexpr std::string_view kTransitionDailyBuild =
        "switch-179b-input-v5-daily";
    static constexpr std::string_view kInput60Build =
        "switch-179b-input-v6";
    static constexpr std::string_view kInput60DailyBuild =
        "switch-179b-input-v6-daily";
#ifdef ISAAC_RUNTIME_ONLINE_INPUT60_TEST
    static constexpr bool kInput60TestBuild = true;
#else
    static constexpr bool kInput60TestBuild = false;
#endif
    static constexpr std::int64_t kRunLeaveTimeoutMilliseconds =
        2000;

    enum class RunLeaveState : std::uint8_t {
        Idle,
        Sending,
        Acknowledged,
        TimedOut,
        Failed,
    };

    using Clock = std::int64_t (*)() noexcept;

    explicit Client(online_tcp::SocketBackend& backend,
                    Clock clock = &EngineMillisecondsNow) noexcept
        : backend_(backend), clock_(clock) {}

    bool SetRosterTransitionPort(Session::RosterTransitionHandler handler,
                                 void* context) noexcept {
        transitionPort_ = handler;
        transitionPortContext_ = context;
        return session_.SetRosterTransitionHandler(
            handler == nullptr ? nullptr : &Client::HandleRosterTransition,
            handler == nullptr ? nullptr : this);
    }

    bool SetInputCadencePort(
        Session::InputCadenceHandler handler) noexcept {
        return session_.SetInputCadenceHandler(handler);
    }

    bool SetLateJoinPort(const online_latejoin_client::Port& port) noexcept {
        if (lateJoinState_ != online_latejoin_client::State::Idle ||
            lateJoinProbed_ || !port.Ready()) return false;
        if (lateJoinPort_.clear) lateJoinPort_.clear(lateJoinPort_.context);
        lateJoinPort_ = port;
        return true;
    }

    // Explicit opt-in only; installing a native port never sends a probe.
    bool RequestLateJoinCapability() noexcept {
        // The old server uses the same untagged BAD_REQUEST for both probes.
        // Finish the existing nickname probe first; subsequent nickname calls
        // are cached and cannot consume a latejoin rejection by mistake.
        if (!lateJoinPort_.Ready() || daily_ || !session_.NicknameCapabilityKnown() ||
            std::string_view(build_.data()) != kTransitionBuild ||
            !session_.LobbyRequestReady()) return false;
        if (lateJoinProbed_)
            return session_.LateJoinCapabilityRequested() || LateJoinAvailable();
        lateJoinProbed_ = session_.RequestLateJoinCapability();
        return lateJoinProbed_;
    }

    [[nodiscard]] bool LateJoinAvailable() const noexcept {
        return lateJoinProbed_ && lateJoinAccepted_ && lateJoinPort_.Ready() &&
            session_.LateJoinCapabilityAvailable() &&
            session_.Status().state != Session::State::Closed &&
            session_.Status().state != Session::State::Failed;
    }

    bool BeginLateJoin(const online_latejoin_client::Request& request) noexcept {
        const auto state = session_.Status().state;
        // Standby capability negotiation and snapshot failover are not part
        // of the current service contract; do not borrow the primary's grant.
        if (!LateJoinAvailable() || nodeCount_ != 1 || leaveRequested_ ||
            lateJoinState_ != online_latejoin_client::State::Idle ||
            request.id == 0 || request.source_generation == 0 ||
            request.seed == 0 || request.source_player_count == 0 ||
            request.source_player_count >= online_engine_input::kPlayerSlotCount ||
            request.effective_frame > Session::kMaximumServerFrame ||
            (state != Session::State::Room && state != Session::State::Playing) ||
            (request.joining_client ? attached_ :
                (!attached_ || session_.LocalSlot() != 0 ||
                 request.source_generation != runGeneration_ ||
                 request.seed != runContract_.start_seed ||
                 request.source_player_count != runContract_.player_count ||
                 request.effective_frame < session_.CurrentFrame())) ||
            !lateJoinPort_.begin(request, lateJoinPort_.context)) return false;
        lateJoinRequest_ = request;
        lateJoinSessionState_ = state;
        lateJoinRoom_ = {};
        session_.Status().room_code.copy(lateJoinRoom_.data(), lateJoinRoom_.size() - 1);
        lateJoinLocalSlot_ = session_.LocalSlot();
        lateJoinState_ = online_latejoin_client::State::Pending;
        return true;
    }

    // Complete, reassembled envelopes only. No blob wire command is invented
    // here: the current relay implements a capability reply, not blob routing.
    bool StageLateJoinPacket(std::uint64_t request_id,
                             const std::uint8_t* packet, std::size_t size) noexcept {
        if (!PendingLateJoinMatchesSession() ||
            lateJoinState_ != online_latejoin_client::State::Pending ||
            !lateJoinRequest_.joining_client || request_id != lateJoinRequest_.id ||
            packet == nullptr || size < online_latejoin_codec::kFixedHeaderBytes ||
            size > online_latejoin_codec::kMaxWireBytes) return false;
        {
            online_latejoin_codec::Frame envelope;
            if (online_latejoin_codec::Decode(packet, size, envelope) !=
                    online_latejoin_codec::Result::Ok ||
                envelope.flags != online_latejoin_codec::kFlagNativeSnapshot) return false;
        }
        if (!lateJoinPort_.stage(packet, size, lateJoinPort_.context)) return false;
        lateJoinState_ = online_latejoin_client::State::GuestStaged;
        return true;
    }

    bool VisitLateJoinBoundary(const online_latejoin_client::Boundary& boundary) noexcept {
        using namespace online_latejoin_client;
        if (!PendingLateJoinMatchesSession() ||
            boundary.generation != lateJoinRequest_.source_generation ||
            boundary.frame != lateJoinRequest_.effective_frame) return false;
        BoundaryResult result{BoundaryResult::Waiting};
        if (lateJoinState_ == State::Pending && !lateJoinRequest_.joining_client &&
            boundary.origin == BoundaryOrigin::NativeTransitionComplete) {
            std::vector<std::uint8_t> packet;
            result = lateJoinPort_.capture(boundary, packet, lateJoinPort_.context);
            if (result == BoundaryResult::Complete) {
                online_latejoin_codec::Frame envelope;
                if (online_latejoin_codec::Decode(packet.data(), packet.size(), envelope) !=
                        online_latejoin_codec::Result::Ok ||
                    envelope.flags != online_latejoin_codec::kFlagNativeSnapshot) {
                    result = BoundaryResult::Fatal;
                } else {
                    lateJoinHostPacket_ = std::move(packet);
                    lateJoinState_ = State::HostCaptured;
                }
            }
        } else if (lateJoinState_ == State::GuestStaged && lateJoinRequest_.joining_client &&
                   boundary.origin == BoundaryOrigin::GameUpdate) {
            result = lateJoinPort_.commit(boundary, lateJoinPort_.context);
            if (result == BoundaryResult::Complete) lateJoinState_ = State::NativeCommitted;
        }
        if (result == BoundaryResult::Fatal) {
            lateJoinState_ = State::Failed;
            Fail();
        }
        return result == BoundaryResult::Complete;
    }

    [[nodiscard]] std::vector<std::uint8_t> TakeLateJoinHostPacket() noexcept {
        std::vector<std::uint8_t> packet;
        packet.swap(lateJoinHostPacket_);
        if (!PendingLateJoinMatchesSession() ||
            lateJoinState_ != online_latejoin_client::State::HostCaptured) return {};
        return packet;
    }

    [[nodiscard]] online_latejoin_client::State LateJoinState() const noexcept {
        return lateJoinState_;
    }

    [[nodiscard]] std::string_view ConfiguredBuild(
        bool daily = false) const noexcept {
        if (transitionPort_ == nullptr)
            return daily ? kConfiguredDailyBuild : kConfiguredBuild;
        if (!session_.InputCadenceHandlerAvailable())
            return daily ? kTransitionDailyBuild : kTransitionBuild;
        if (kInput60TestBuild)
            return daily ? kInput60DailyBuild : kInput60Build;
        return daily ? kTransitionDailyBuild : kTransitionBuild;
    }

    bool Connect(online_tcp::Endpoint endpoint, std::string_view build,
                 std::int64_t now,
                 bool friend_rooms = false) noexcept {
        return ConnectNodes(
            &endpoint, 1, build, now, friend_rooms);
    }

    // Nodes are ordered by provider preference. An unsuccessful greeting
    // advances to the next candidate without opening another lobby in parallel.
    bool ConnectNodes(const online_tcp::Endpoint* endpoints, std::size_t count,
                      std::string_view build, std::int64_t now,
                      bool friend_rooms = false) noexcept {
        Close();
        if (!endpoints || count == 0 || count > kMaxNodes ||
            build.empty() || build.size() >= build_.size()) return false;
        build_.fill(0);
        build.copy(build_.data(), build.size());
        daily_ = build == kDailyBuild ||
                 build == kConfiguredDailyBuild ||
                 build == kTransitionDailyBuild ||
                 build == kInput60DailyBuild;
        const bool configured =
            build == kConfiguredBuild ||
            build == kConfiguredDailyBuild ||
            build == kTransitionBuild ||
            build == kTransitionDailyBuild ||
            build == kInput60Build ||
            build == kInput60DailyBuild;
        const bool transition =
            build == kTransitionBuild ||
            build == kTransitionDailyBuild ||
            build == kInput60Build ||
            build == kInput60DailyBuild;
        const bool input60 =
            build == kInput60Build ||
            build == kInput60DailyBuild;
        if ((transition && transitionPort_ == nullptr) ||
            (input60 && !session_.InputCadenceHandlerAvailable()) ||
            (friend_rooms && !configured))
            return false;
        friendRoomsRequested_ = friend_rooms;
        for (auto& rtt : peerRtt_) rtt.Reset();
        rttReports_ = transition;
        for (std::size_t i = 0; i < count; ++i) {
            nodes_[i].emplace(backend_, endpoints[i]);
            nodes_[i]->pipe.UseConfiguredProtocol(configured);
        }
        nodeCount_ = count;
        return OpenLobby(0, now);
    }

    void Close() noexcept {
        ClearLateJoinPending();
        lateJoinProbed_ = lateJoinAccepted_ = false;
        runGeneration_ = 0;
        if (attached_) {
            online_engine_input::ClearFrameSource();
            online_engine_input::ClearRunStartContract();
        }
        attached_ = false;
        clusteredRun_ = false;
        sourceFrame_ = online_engine_input::kNoFrame;
        lastSentPad_ = {};
        samplePending_ = false;
        waitedForInput_ = false;
        session_.Close();
        for (auto& node : nodes_) node.reset();
        nodeCount_ = 0;
        ticket_.fill(0);
        recent_ = {};
        nextRecent_ = 0;
        localController_ = {};
        runContract_ = {};
        inputContractReady_ = false;
        for (auto& rtt : peerRtt_) rtt.Reset();
        rttReports_ = false;
        friendRoomsRequested_ = false;
        leaveRequested_ = false;
        leaveFailed_ = false;
        leaveRequestedAt_ = 0;
        leaveNodeMask_ = 0;
        leaveAckMask_ = 0;
    }

    void Poll(std::int64_t now) noexcept {
        const auto state = session_.Status().state;
        if (state == Session::State::Closed || state == Session::State::Failed) return;
        if (clusteredRun_) {
            for (std::size_t i = 0; i < nodeCount_; ++i) PollRunNode(*nodes_[i], now);
            if (now - lastInput_ >= kRunTimeout) Fail();
            return;
        }
        auto& node = *nodes_[primary_];
        std::int64_t idle = 0;
        const auto deadline =
            state == Session::State::Greeting && nodeCount_ > 1
                ? kGreetingTimeout
                : kRunTimeout;
        if (!PollTransport(node) ||
            !online_tcp::ElapsedMilliseconds(
                now, node.lastActivity, idle) ||
            idle >= deadline) {
            if (state == Session::State::Greeting && primary_ + 1 < nodeCount_) {
                node.pipe.Close();
                OpenLobby(primary_ + 1, now);
            } else {
                Fail();
            }
            return;
        }
        if (!ReadLines(node, [this, &node, now](std::string_view line) {
            return HandleSessionLine(node, line, now);
        })) {
            node.pipe.Close();
            if (state == Session::State::Greeting && primary_ + 1 < nodeCount_)
                OpenLobby(primary_ + 1, now);
            else if (session_.Status().state != Session::State::Failed)
                Fail();
        } else if (state != Session::State::Greeting) {
            KeepAlive(node, now);
        }
    }

    bool AttachRun(const Session::Run& run, std::int64_t now,
                   std::array<std::int32_t, 4> playerTypes = {}) noexcept {
        using namespace online_engine_input;
        const auto playerMask =
            run.players > 0 && run.players <= 4
                ? (1U << run.players) - 1U
                : 0U;
        const RunStartContract contract{
            run.seed, playerMask, playerTypes,
            session_.LocalSlot()};
        if (attached_ || !EngineReady() ||
            session_.Status().state != Session::State::Playing ||
            (nodeCount_ > 1 && run.Ticket().empty()) ||
            playerMask == 0 || !SetRunStartContract(contract))
            return false;
        runContract_ = online_engine_input::
            CurrentRunStartContract();
        inputContractReady_ = true;
        attached_ = true;
        runGeneration_ = run.generation;
        clusteredRun_ = !run.Ticket().empty() && nodeCount_ > 1;
        if (clusteredRun_) {
            ticket_ = run.relay_ticket;
            lastInput_ = now;
            nodes_[primary_]->phase = Phase::Primary;
            for (std::size_t i = 0; i < nodeCount_; ++i)
                if (i != primary_) OpenStandby(*nodes_[i], now);
        }
        SetFrameSource(&Frame, this);
        return true;
    }

    [[nodiscard]] Session& Room() noexcept { return session_; }
    [[nodiscard]] const Session& Room() const noexcept { return session_; }
    [[nodiscard]] bool Attached() const noexcept { return attached_; }
    [[nodiscard]] bool LobbyRequestReady() const noexcept {
        return session_.LobbyRequestReady();
    }
    [[nodiscard]] bool FriendRoomsAvailable() const noexcept {
        return session_.FriendRoomsAvailable();
    }
    [[nodiscard]] bool LobbyAuthenticated() const noexcept {
        return session_.LobbyAuthenticated();
    }
    bool AuthenticateFriendRooms(
        std::string_view host_grant) noexcept {
        return session_.AuthenticateFriendRooms(host_grant);
    }
    bool RequestFriendRooms(
        std::string_view proof) noexcept {
        return session_.RequestFriendRooms(proof);
    }
    [[nodiscard]] const online_engine_input::ControllerFrame& LocalController() const noexcept {
        return localController_;
    }
    [[nodiscard]] std::uint32_t LastSourceFrame() const noexcept {
        return sourceFrame_;
    }
    bool RequestLeaveRun(std::int64_t now) noexcept {
        const auto build = std::string_view(build_.data());
        if (!attached_ ||
            session_.Status().state != Session::State::Playing ||
            (build != kTransitionBuild &&
             build != kTransitionDailyBuild &&
             build != kInput60Build &&
             build != kInput60DailyBuild))
            return false;
        if (leaveRequested_)
            return !leaveFailed_;

        const auto nodeMask = ActiveRunNodeMask();
        if (nodeMask == 0)
            return false;
        ClearLateJoinPending();
        for (std::size_t index = 0; index < nodes_.size(); ++index) {
            const auto bit = static_cast<std::uint8_t>(1U << index);
            if ((nodeMask & bit) == 0 || !nodes_[index])
                continue;
            if (!Send(*nodes_[index], "LEAVE")) {
                leaveRequested_ = true;
                leaveFailed_ = true;
                leaveRequestedAt_ = now;
                leaveNodeMask_ = nodeMask;
                return false;
            }
        }
        leaveRequested_ = true;
        leaveFailed_ = false;
        leaveRequestedAt_ = now;
        leaveNodeMask_ = nodeMask;
        leaveAckMask_ = 0;
        return true;
    }
    [[nodiscard]] RunLeaveState LeaveRunState(
        std::int64_t now) const noexcept {
        if (!leaveRequested_)
            return RunLeaveState::Idle;
        if (leaveFailed_)
            return RunLeaveState::Failed;

        std::int64_t elapsed = 0;
        if (!online_tcp::ElapsedMilliseconds(
                now, leaveRequestedAt_, elapsed))
            return RunLeaveState::Failed;

        bool drained = true;
        for (std::size_t index = 0; index < nodes_.size(); ++index) {
            const auto bit = static_cast<std::uint8_t>(1U << index);
            if ((leaveNodeMask_ & bit) == 0)
                continue;
            if (!nodes_[index] ||
                nodes_[index]->pipe.PendingSendBytes() != 0) {
                drained = false;
                break;
            }
        }
        if (leaveAckMask_ != 0 && drained)
            return RunLeaveState::Acknowledged;
        if (elapsed >= kRunLeaveTimeoutMilliseconds)
            return RunLeaveState::TimedOut;
        return RunLeaveState::Sending;
    }
    [[nodiscard]] online_tcp::RttSnapshot NetworkRtt(
        std::int64_t now, std::size_t canonical_slot) const noexcept {
        if (canonical_slot >= peerRtt_.size())
            return {};
        return peerRtt_[canonical_slot].Snapshot(now);
    }

private:
    void ClearLateJoinPending() noexcept {
        lateJoinAccepted_ = false;
        if (lateJoinPort_.clear) lateJoinPort_.clear(lateJoinPort_.context);
        lateJoinState_ = online_latejoin_client::State::Idle;
        lateJoinRequest_ = {};
        lateJoinSessionState_ = Session::State::Closed;
        lateJoinRoom_ = {};
        lateJoinLocalSlot_ = 0;
        std::vector<std::uint8_t>().swap(lateJoinHostPacket_);
    }

    [[nodiscard]] bool PendingLateJoinMatchesSession() const noexcept {
        const auto status = session_.Status();
        return LateJoinAvailable() && !leaveRequested_ &&
            status.state == lateJoinSessionState_ &&
            status.room_code == std::string_view(lateJoinRoom_.data()) &&
            session_.LocalSlot() == lateJoinLocalSlot_ &&
            (lateJoinRequest_.joining_client ? !attached_ :
                (attached_ && runGeneration_ == lateJoinRequest_.source_generation &&
                 session_.CurrentFrame() <= lateJoinRequest_.effective_frame));
    }

    static constexpr std::int64_t kGreetingTimeout = 1500;
    static constexpr std::int64_t kRetryInterval = 3000;
    static constexpr std::int64_t kRunTimeout = 12000;
    static constexpr std::size_t kRecentInputs = online_frame_sync::kMaxRemoteLeadTicks + 1;

    enum class Phase { Idle, Greeting, Resuming, Standby, Primary };

    struct Node {
        Node(online_tcp::SocketBackend& backend, online_tcp::Endpoint target) noexcept
            : pipe(backend), endpoint(target) {}
        online_tcp::TcpTransport pipe;
        online_tcp::Endpoint endpoint;
        Phase phase{Phase::Idle};
        std::int64_t lastActivity{};
        std::int64_t lastPing{};
        std::int64_t pingSentAt{};
        std::int64_t retryAt{};
        std::uint32_t pingToken{};
        std::uint32_t pendingPingToken{};
        online_tcp::RttTracker rtt;
        bool pingPending{};
        bool hasLobby4{};
        bool hasRunleave5{};
        bool hasInput60{};
    };

    struct FrameLine {
        std::array<char, 70> bytes{};
        std::size_t length{};
    };

    static bool Send(Node& node, std::string_view line) noexcept {
        return node.pipe.QueueLine(line) == online_tcp::QueueResult::Queued;
    }

    [[nodiscard]] std::uint8_t ActiveRunNodeMask() const noexcept {
        std::uint8_t mask = 0;
        for (std::size_t index = 0; index < nodes_.size(); ++index) {
            if (!nodes_[index])
                continue;
            const auto& node = *nodes_[index];
            const auto connection = node.pipe.State();
            const bool connected =
                connection == online_tcp::ConnectionState::Connected ||
                connection == online_tcp::ConnectionState::Connecting;
            const bool active =
                !clusteredRun_
                    ? index == primary_
                    : node.phase == Phase::Primary ||
                          node.phase == Phase::Standby;
            if (connected && active)
                mask |= static_cast<std::uint8_t>(1U << index);
        }
        return mask;
    }

    void MarkLeaveAcknowledged(Node& node) noexcept {
        for (std::size_t index = 0; index < nodes_.size(); ++index) {
            const auto bit = static_cast<std::uint8_t>(1U << index);
            if ((leaveNodeMask_ & bit) != 0 &&
                nodes_[index] &&
                &*nodes_[index] == &node) {
                leaveAckMask_ |= bit;
                return;
            }
        }
    }

    bool OpenLobby(std::size_t index, std::int64_t now) noexcept {
        ClearLateJoinPending();
        for (; index < nodeCount_; ++index) {
            lateJoinProbed_ = lateJoinAccepted_ = false;
            primary_ = index;
            auto& node = *nodes_[index];
            const auto build = std::string_view(build_.data());
            const bool configured =
                build == kConfiguredBuild ||
                build == kConfiguredDailyBuild ||
                build == kTransitionBuild ||
                build == kTransitionDailyBuild ||
                build == kInput60Build ||
                build == kInput60DailyBuild;
            const unsigned protocol =
                configured && friendRoomsRequested_
                ? Session::kFriendRoomsProtocol
                : daily_ ? 2 : 1;
            if (Start(node, now) &&
                session_.Handshake(build, protocol))
                return true;
            node.pipe.Close();
        }
        Fail();
        return false;
    }

    static bool Start(Node& node, std::int64_t now) noexcept {
        const auto result = node.pipe.Start(node.endpoint);
        node.hasLobby4 = false;
        node.hasRunleave5 = false;
        node.hasInput60 = false;
        node.lastActivity = node.lastPing = now;
        node.pingSentAt = 0;
        node.pingToken = 0;
        node.pendingPingToken = 0;
        node.pingPending = false;
        node.rtt.Reset();
        return result == online_tcp::StartResult::Connecting ||
               result == online_tcp::StartResult::Connected;
    }

    static void Retire(Node& node, std::int64_t now) noexcept {
        node.pipe.Close();
        node.phase = Phase::Idle;
        constexpr auto maximum =
            std::numeric_limits<std::int64_t>::max();
        node.retryAt =
            now > maximum - kRetryInterval ? maximum
                                           : now + kRetryInterval;
        node.pingPending = false;
        node.rtt.MarkInvalid();
    }

    void OpenStandby(Node& node, std::int64_t now) noexcept {
        std::array<char, 80> greeting{};
        std::snprintf(greeting.data(), greeting.size(), "HELLO %u %s", daily_ ? 2 : 1, build_.data());
        const auto hello = greeting.data();
        if (!Start(node, now) || !Send(node, hello)) {
            Retire(node, now);
            return;
        }
        node.phase = Phase::Greeting;
    }

    static bool PollTransport(Node& node) noexcept {
        const auto result = node.pipe.Poll();
        return result == online_tcp::PollResult::Connected ||
               result == online_tcp::PollResult::Connecting;
    }

    template<class OnLine>
    static bool ReadLines(Node& node, const OnLine& onLine) noexcept {
        std::array<char, online_tcp::kMaximumConfiguredLineBytes + 1> line{};
        for (unsigned count = 0; count < 16; ++count) {
            std::size_t length{};
            const auto result = node.pipe.PopLine(line.data(), line.size(), length);
            if (result == online_tcp::PopResult::NoLine) return true;
            if (result != online_tcp::PopResult::Line ||
                !onLine({line.data(), length})) return false;
        }
        return true;
    }

    static bool ParseUint32(std::string_view text,
                            std::uint32_t& value) noexcept {
        if (text.empty())
            return false;
        std::uint64_t parsed = 0;
        for (const char character : text) {
            if (character < '0' || character > '9')
                return false;
            const auto digit =
                static_cast<std::uint64_t>(character - '0');
            if (parsed >
                (std::numeric_limits<std::uint32_t>::max() - digit) /
                    10U)
                return false;
            parsed = parsed * 10U + digit;
        }
        value = static_cast<std::uint32_t>(parsed);
        return true;
    }

    static bool SplitTwoFields(
        std::string_view text,
        std::string_view& first,
        std::string_view& second) noexcept {
        const auto separator = text.find(' ');
        if (separator == std::string_view::npos ||
            separator == 0 ||
            separator + 1U >= text.size() ||
            text.find(' ', separator + 1U) != std::string_view::npos)
            return false;
        first = text.substr(0, separator);
        second = text.substr(separator + 1U);
        return !first.empty() && !second.empty();
    }

    void MarkLocalRttInvalid() noexcept {
        const auto slot = session_.LocalSlot();
        if ((session_.Status().state == Session::State::Room ||
             session_.Status().state == Session::State::Playing) &&
            slot < peerRtt_.size())
            peerRtt_[slot].MarkInvalid();
    }

    bool HandleRttLine(Node& node, std::string_view line,
                       std::int64_t now) noexcept {
        if (line.starts_with("RTT ")) {
            std::string_view slot_text;
            std::string_view milliseconds_text;
            std::uint32_t slot = 0;
            std::uint32_t milliseconds = 0;
            if (!SplitTwoFields(
                    line.substr(4), slot_text, milliseconds_text) ||
                !ParseUint32(slot_text, slot) ||
                !ParseUint32(milliseconds_text, milliseconds) ||
                slot >= peerRtt_.size() ||
                milliseconds >
                    online_tcp::kMaximumCompletedRttMilliseconds) {
                for (auto& rtt : peerRtt_) rtt.MarkInvalid();
                return true;
            }
            peerRtt_[slot].Record(milliseconds, now);
            return true;
        }
        if (line != "PONG" && !line.starts_with("PONG "))
            return false;

        std::uint32_t token = 0;
        std::int64_t elapsed = 0;
        const bool valid =
            line.starts_with("PONG ") &&
            ParseUint32(line.substr(5), token) &&
            token != 0 &&
            node.pingPending &&
            token == node.pendingPingToken &&
            online_tcp::ElapsedMilliseconds(
                now, node.pingSentAt, elapsed) &&
            elapsed <= static_cast<std::int64_t>(
                           online_tcp::kMaximumCompletedRttMilliseconds);
        node.pingPending = false;
        if (!valid) {
            node.rtt.MarkInvalid();
            MarkLocalRttInvalid();
            return true;
        }

        const auto milliseconds = static_cast<std::uint32_t>(elapsed);
        node.rtt.Record(milliseconds, now);
        const auto slot = session_.LocalSlot();
        if ((session_.Status().state != Session::State::Room &&
             session_.Status().state != Session::State::Playing) ||
            slot >= peerRtt_.size())
            return true;
        peerRtt_[slot].Record(milliseconds, now);
        if (rttReports_) {
            std::array<char, 48> report{};
            const int length = std::snprintf(
                report.data(), report.size(), "RTTREPORT %u %u",
                token, milliseconds);
            if (length <= 0 ||
                static_cast<std::size_t>(length) >= report.size() ||
                !Send(node, {report.data(),
                             static_cast<std::size_t>(length)}))
                peerRtt_[slot].MarkInvalid();
        }
        return true;
    }

    static void KeepAlive(Node& node, std::int64_t now) noexcept {
        std::int64_t elapsed = 0;
        if (!online_tcp::ElapsedMilliseconds(
                now, node.lastPing, elapsed)) {
            node.rtt.MarkInvalid();
            node.pingPending = false;
            node.lastPing = now;
            return;
        }
        if (elapsed < online_tcp::kRttPingIntervalMilliseconds)
            return;

        ++node.pingToken;
        if (node.pingToken == 0)
            ++node.pingToken;
        std::array<char, 32> command{};
        const int length = std::snprintf(
            command.data(), command.size(), "PING %u",
            node.pingToken);
        if (length <= 0 ||
            static_cast<std::size_t>(length) >= command.size() ||
            !Send(node, {command.data(),
                         static_cast<std::size_t>(length)})) {
            node.rtt.MarkInvalid();
            node.pingPending = false;
            return;
        }
        node.lastPing = now;
        node.pingSentAt = now;
        node.pendingPingToken = node.pingToken;
        node.pingPending = true;
    }

    void PollRunNode(Node& node, std::int64_t now) noexcept {
        if (node.phase == Phase::Idle) {
            if (now >= node.retryAt) OpenStandby(node, now);
            return;
        }
        const auto deadline = node.phase == Phase::Greeting || node.phase == Phase::Resuming
                              ? kGreetingTimeout : kRunTimeout;
        std::int64_t idle = 0;
        if (!PollTransport(node) ||
            !online_tcp::ElapsedMilliseconds(
                now, node.lastActivity, idle) ||
            idle >= deadline ||
            !ReadLines(node, [this, &node, now](std::string_view line) {
                node.lastActivity = now;
                return ReadRunLine(node, line, now);
            })) {
            Retire(node, now);
            return;
        }
        if (node.phase == Phase::Standby || node.phase == Phase::Primary)
            KeepAlive(node, now);
    }

    bool ReadRunLine(Node& node, std::string_view line, std::int64_t now) noexcept {
        if (node.phase == Phase::Greeting) {
            const auto build = std::string_view(build_.data());
            if (build == kConfiguredBuild ||
                build == kConfiguredDailyBuild ||
                build == kTransitionBuild ||
                build == kTransitionDailyBuild ||
                build == kInput60Build ||
                build == kInput60DailyBuild) {
                if (line == "CAPS LOBBY4") {
                    node.hasLobby4 = true;
                    return true;
                }
                if (line == "CAPS RUNLEAVE5") {
                    node.hasRunleave5 = true;
                    return true;
                }
                if (line == "CAPS INPUT60" &&
                    (build == kInput60Build ||
                     build == kInput60DailyBuild)) {
                    node.hasInput60 = true;
                    return true;
                }
            }
            if (line != "OK") return false;
            if ((build == kTransitionBuild ||
                 build == kTransitionDailyBuild ||
                 build == kInput60Build ||
                 build == kInput60DailyBuild) &&
                (!node.hasLobby4 || !node.hasRunleave5))
                return false;
            if ((build == kInput60Build ||
                 build == kInput60DailyBuild) &&
                !node.hasInput60)
                return false;
            std::array<char, 400> command{};
            const int length = std::snprintf(command.data(), command.size(),
                                             "RESUME %s", ticket_.data());
            if (length <= 0 || static_cast<std::size_t>(length) >= command.size() ||
                !Send(node, {command.data(), static_cast<std::size_t>(length)})) return false;
            node.phase = Phase::Resuming;
            return true;
        }
        if (node.phase == Phase::Resuming) {
            if (line != "RESUMED") return false;
            node.phase = Phase::Standby;
            for (std::size_t i = 0; i < recent_.size(); ++i) {
                const auto& old = recent_[(nextRecent_ + i) % recent_.size()];
                if (old.length && !Send(node, {old.bytes.data(), old.length})) return false;
            }
            return true;
        }
        if (leaveRequested_ && line == "OK") {
            MarkLeaveAcknowledged(node);
            return session_.Status().state == Session::State::Playing;
        }
        if (HandleRttLine(node, line, now))
            return session_.Status().state == Session::State::Playing;
        if (line.starts_with("INPUT ")) {
            session_.Receive(line);
            lastInput_ = now;
            return session_.Status().state == Session::State::Playing;
        }
        if (line.starts_with("CHAT ") || line.starts_with("DROPINFO ")) {
            session_.Receive(line);
            return session_.Status().state == Session::State::Playing;
        }
        if (line.starts_with("REFORM ") || line.starts_with("DESYNC ")) {
            session_.Receive(line);
            return session_.Status().state == Session::State::Playing;
        }
        // A closed upstream route does not end the shared engine session.
        return !line.starts_with("LEFT ") && !line.starts_with("ERR ");
    }

    static bool Queue(void* context, std::string_view line) noexcept {
        auto& client = *static_cast<Client*>(context);
        if (line == "LEAVE" && client.lateJoinProbed_) {
            // Cancel at the user's leave intent, not after its network ACK:
            // a staged snapshot must not restore a world while leaving.
            client.ClearLateJoinPending();
        }
        const auto sendInput = [line](Node& node) noexcept {
            if (!Send(node, line)) return false;
            // Input is sampled after the normal network poll. Do not hold it
            // until the next display frame; EAGAIN stays queued for that poll.
            const auto result = node.pipe.FlushQueuedSend();
            return result == online_tcp::PollResult::Connected ||
                   result == online_tcp::PollResult::Connecting;
        };
        if (!client.clusteredRun_)
            return sendInput(*client.nodes_[client.primary_]);
        if (line.size() > client.recent_[0].bytes.size()) return false;
        auto& history = client.recent_[client.nextRecent_];
        line.copy(history.bytes.data(), line.size());
        history.length = line.size();
        client.nextRecent_ = (client.nextRecent_ + 1) % client.recent_.size();
        for (std::size_t i = 0; i < client.nodeCount_; ++i) {
            auto& node = *client.nodes_[i];
            if ((node.phase == Phase::Standby || node.phase == Phase::Primary) &&
                !sendInput(node)) Retire(node, node.lastActivity);
        }
        // The frame is retained for replay if all routes are reconnecting.
        return true;
    }

    bool HandleSessionLine(Node& node, std::string_view line,
                           std::int64_t now) noexcept {
        node.lastActivity = now;
        const bool capability = line == online_latejoin_codec::kCapabilityLine;
        if (session_.LateJoinCapabilityRequested() && capability)
            lateJoinAccepted_ = true;
        // Session tokenizes normal commands; this opt-in requires the exact
        // full capability line, not a space-normalized or extended token.
        if (session_.LateJoinCapabilityRequested() && line.starts_with("CAPS") &&
            line.find("LATEJOIN") != std::string_view::npos && !capability) return true;
        if (leaveRequested_ && line == "OK") {
            MarkLeaveAcknowledged(node);
            return true;
        }
        if (!HandleRttLine(node, line, now)) session_.Receive(line);
        return session_.Status().state != Session::State::Failed;
    }

    void ReceiveFrameInputs() noexcept {
        const auto now = clock_();
        if (!clusteredRun_) {
            auto& node = *nodes_[primary_];
            if (!PollTransport(node) ||
                !ReadLines(node, [this, &node, now](std::string_view line) {
                    return HandleSessionLine(node, line, now);
                })) Fail();
            return;
        }
        for (std::size_t index = 0; index < nodeCount_; ++index) {
            auto& node = *nodes_[index];
            if (node.phase != Phase::Primary && node.phase != Phase::Standby)
                continue;
            if (!PollTransport(node) ||
                !ReadLines(node, [this, &node, now](std::string_view line) {
                    node.lastActivity = now;
                    return ReadRunLine(node, line, now);
                })) Retire(node, now);
        }
    }

    // All live routes share one small deadline. Only spend it on a logic
    // update that would otherwise lose a full 30 Hz tick.
    void ReceiveLateInput() noexcept {
        std::array<online_tcp::PollDescriptor, kMaxNodes> descriptors{};
        const auto active = ActiveRunNodeMask();
        std::size_t count{};
        for (std::size_t i = 0; i < nodeCount_; ++i) {
            if (!(active & (1U << i))) continue;
            const auto descriptor = nodes_[i]->pipe.ReadDescriptor();
            if (descriptor.fd >= 0) descriptors[count++] = descriptor;
        }
        if (count && backend_.Poll(descriptors.data(), count, 2) > 0)
            ReceiveFrameInputs();
    }

    static bool Frame(std::uint32_t expected, online_engine_input::InputFrame* result,
                      void* context) noexcept {
        auto& client = *static_cast<Client*>(context);
        auto& session = client.session_;
        if (session.Status().state != Session::State::Playing) return false;
        const bool new_frame = client.sourceFrame_ != expected;
        if (new_frame) {
            if (client.sourceFrame_ != online_engine_input::kNoFrame && !session.Advance()) {
                if (session.Status().state != Session::State::Failed)
                    client.Fail();
                return false;
            }
            client.sourceFrame_ = expected;
            client.waitedForInput_ = false;
        }
        // The 30 Hz world polls twice per tick. Preserve any early edge, but
        // leave a held input open for a release or turn just before Update.
        // Idle pads, tight buffers and late peers keep their full send lead.
        using Tick = online_engine_input::detail::GameTick;
        const auto tick = online_engine_input::CurrentGameTick();
        client.localController_ = online_engine_input::ReadLocalController();
        if (new_frame || client.samplePending_) {
            const auto pad = EncodeController(client.localController_);
            client.samplePending_ = new_frame && expected != 0 &&
                tick == Tick::Interpolate && !session.InputCadence60Protocol() &&
                session.Config().input_delay >= 2 && pad && pad == client.lastSentPad_ &&
                session.CanAdvance();
            if (!client.samplePending_) {
                if (!session.SubmitPad(pad)) return false;
                client.lastSentPad_ = pad;
            }
        }
        // A packet can arrive between the menu poll and this readiness check.
        // Drain established routes without advancing retry or timeout timers.
        if (!session.CanAdvance()) {
            client.ReceiveFrameInputs();
            if (tick == Tick::Update && !client.waitedForInput_ &&
                !session.InputCadence60Protocol() &&
                session.Status().state == Session::State::Playing &&
                !session.CanAdvance()) {
                client.waitedForInput_ = true;
                client.ReceiveLateInput();
            }
        }
        if (session.Status().state != Session::State::Playing ||
            !session.CanAdvance()) return false;
        const auto pads = session.Pads();
        result->frame = expected;
        for (std::size_t slot = 0; slot < result->controllers.size(); ++slot)
            result->controllers[slot] = DecodeController(pads[slot]);
        return true;
    }

    void Fail() noexcept {
        session_.Fail();
        for (auto& node : nodes_)
            if (node) node->pipe.Close();
    }

    static bool HandleRosterTransition(
        const Session::RosterTransition& transition,
        void* context) noexcept {
        auto& client = *static_cast<Client*>(context);
        if (!client.inputContractReady_ ||
            transition.player_count == 0 ||
            transition.player_count > online_frame_sync::kMaxPlayers)
            return false;

        auto contract = client.runContract_;
        contract.player_mask =
            (1U << transition.player_count) - 1U;
        contract.player_count =
            static_cast<std::uint8_t>(transition.player_count);
        contract.local_player =
            static_cast<std::uint8_t>(transition.local_slot);
        contract.player_types.fill(0);
        for (std::size_t old_slot = 0;
             old_slot < transition.old_to_new.size();
             ++old_slot) {
            const auto new_slot =
                transition.old_to_new[old_slot];
            if (new_slot < transition.player_count)
                contract.player_types[new_slot] =
                    client.runContract_.player_types[old_slot];
        }
        if (!online_engine_input::UpdateRunRosterContract(
                contract, transition.old_to_new))
            return false;
        client.runContract_ = online_engine_input::
            CurrentRunStartContract();

        client.ticket_ = transition.relay_ticket;
        client.runGeneration_ = transition.new_generation;
        std::array<online_tcp::RttTracker,
                   online_frame_sync::kMaxPlayers>
            remapped{};
        for (std::size_t old_slot = 0;
             old_slot < transition.old_to_new.size();
             ++old_slot) {
            const auto new_slot =
                transition.old_to_new[old_slot];
            if (new_slot < remapped.size())
                remapped[new_slot] =
                    client.peerRtt_[old_slot];
        }
        client.peerRtt_ = remapped;
        // sourceFrame_ and the engine's absolute expected frame continue
        // across the relay generation boundary without rewinding.
        if (client.transitionPort_ == nullptr ||
            !client.transitionPort_(
                transition, client.transitionPortContext_))
            return false;
        // Old frames and slot-indexed votes must not be replayed with the
        // replacement ticket after a successful roster-generation change.
        client.recent_ = {};
        client.nextRecent_ = 0;
        return true;
    }

    online_tcp::SocketBackend& backend_;
    Clock clock_;
    std::array<std::optional<Node>, kMaxNodes> nodes_{};
    std::size_t nodeCount_{};
    std::size_t primary_{};
    std::array<char, 65> build_{};
    Session session_{&Queue, this};
    std::array<char, 385> ticket_{};
    std::array<FrameLine, kRecentInputs> recent_{};
    std::size_t nextRecent_{};
    std::int64_t lastInput_{};
    std::uint32_t sourceFrame_{online_engine_input::kNoFrame};
    online_frame_sync::Pad lastSentPad_{};
    bool samplePending_{};
    bool waitedForInput_{};
    bool attached_{};
    bool clusteredRun_{};
    bool daily_{};
    bool friendRoomsRequested_{};
    Session::RosterTransitionHandler transitionPort_{};
    void* transitionPortContext_{};
    online_engine_input::ControllerFrame localController_{};
    online_engine_input::RunStartContract runContract_{};
    std::array<online_tcp::RttTracker,
               online_frame_sync::kMaxPlayers>
        peerRtt_{};
    bool inputContractReady_{};
    bool rttReports_{};
    online_latejoin_client::Port lateJoinPort_{};
    online_latejoin_client::State lateJoinState_{online_latejoin_client::State::Idle};
    online_latejoin_client::Request lateJoinRequest_{};
    Session::State lateJoinSessionState_{Session::State::Closed};
    std::array<char, 7> lateJoinRoom_{};
    std::size_t lateJoinLocalSlot_{};
    std::vector<std::uint8_t> lateJoinHostPacket_;
    std::uint64_t runGeneration_{};
    bool lateJoinProbed_{};
    bool lateJoinAccepted_{};
    bool leaveRequested_{};
    bool leaveFailed_{};
    std::int64_t leaveRequestedAt_{};
    std::uint8_t leaveNodeMask_{};
    std::uint8_t leaveAckMask_{};
};

} // namespace isaac::runtime::online
