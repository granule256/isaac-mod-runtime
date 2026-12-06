#pragma once

#include "online_engine_input.hpp"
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
    static constexpr std::string_view kDailyBuild = "switch-179b-input-v3-daily";

    explicit Client(online_tcp::SocketBackend& backend) noexcept : backend_(backend) {}

    bool Connect(online_tcp::Endpoint endpoint, std::string_view build,
                 std::int64_t now) noexcept {
        return ConnectNodes(&endpoint, 1, build, now);
    }

    // Nodes are ordered by provider preference. An unsuccessful greeting
    // advances to the next candidate without opening another lobby in parallel.
    bool ConnectNodes(const online_tcp::Endpoint* endpoints, std::size_t count,
                      std::string_view build, std::int64_t now) noexcept {
        Close();
        if (!endpoints || count == 0 || count > kMaxNodes ||
            build.empty() || build.size() >= build_.size()) return false;
        build_.fill(0);
        build.copy(build_.data(), build.size());
        daily_ = build == kDailyBuild;
        for (std::size_t i = 0; i < count; ++i) nodes_[i].emplace(backend_, endpoints[i]);
        nodeCount_ = count;
        return OpenLobby(0, now);
    }

    void Close() noexcept {
        if (attached_) {
            online_engine_input::ClearFrameSource();
            online_engine_input::ClearRunStartContract();
        }
        attached_ = false;
        clusteredRun_ = false;
        sourceFrame_ = online_engine_input::kNoFrame;
        session_.Close();
        for (auto& node : nodes_) node.reset();
        nodeCount_ = 0;
        ticket_.fill(0);
        recent_ = {};
        nextRecent_ = 0;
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
        if (!PollTransport(node) ||
            now - node.lastActivity >= (state == Session::State::Greeting && nodeCount_ > 1
                                        ? kGreetingTimeout : kRunTimeout)) {
            if (state == Session::State::Greeting && primary_ + 1 < nodeCount_) {
                node.pipe.Close();
                OpenLobby(primary_ + 1, now);
            } else {
                Fail();
            }
            return;
        }
        if (!ReadLines(node, [this, &node, now](std::string_view line) {
            session_.Receive(line);
            node.lastActivity = now;
            return session_.Status().state != Session::State::Failed;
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
                   std::array<std::int32_t, 2> playerTypes = {0, 0}) noexcept {
        using namespace online_engine_input;
        if (attached_ || !EngineReady() || session_.Status().state != Session::State::Playing ||
            (nodeCount_ > 1 && run.Ticket().empty()) ||
            !SetRunStartContract({run.seed, 3, playerTypes})) return false;
        attached_ = true;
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

private:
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
        std::int64_t retryAt{};
    };

    struct FrameLine {
        std::array<char, 70> bytes{};
        std::size_t length{};
    };

    static bool Send(Node& node, std::string_view line) noexcept {
        return node.pipe.QueueLine(line) == online_tcp::QueueResult::Queued;
    }

    bool OpenLobby(std::size_t index, std::int64_t now) noexcept {
        for (; index < nodeCount_; ++index) {
            primary_ = index;
            auto& node = *nodes_[index];
            if (Start(node, now) && session_.Handshake(build_.data(), daily_ ? 2 : 1))
                return true;
            node.pipe.Close();
        }
        Fail();
        return false;
    }

    static bool Start(Node& node, std::int64_t now) noexcept {
        const auto result = node.pipe.Start(node.endpoint);
        node.lastActivity = node.lastPing = now;
        return result == online_tcp::StartResult::Connecting ||
               result == online_tcp::StartResult::Connected;
    }

    static void Retire(Node& node, std::int64_t now) noexcept {
        node.pipe.Close();
        node.phase = Phase::Idle;
        node.retryAt = now + kRetryInterval;
    }

    void OpenStandby(Node& node, std::int64_t now) noexcept {
        const auto hello = daily_ ? "HELLO 2 switch-179b-input-v3-daily"
                                  : "HELLO 1 switch-179b-input-v3";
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
        std::array<char, online_tcp::kMaximumLineBytes> line{};
        for (unsigned count = 0; count < 16; ++count) {
            std::size_t length{};
            const auto result = node.pipe.PopLine(line.data(), line.size(), length);
            if (result == online_tcp::PopResult::NoLine) return true;
            if (result != online_tcp::PopResult::Line ||
                !onLine({line.data(), length})) return false;
        }
        return true;
    }

    static void KeepAlive(Node& node, std::int64_t now) noexcept {
        if (now - node.lastPing >= 4000 && Send(node, "PING 1"))
            node.lastPing = now;
    }

    void PollRunNode(Node& node, std::int64_t now) noexcept {
        if (node.phase == Phase::Idle) {
            if (now >= node.retryAt) OpenStandby(node, now);
            return;
        }
        const auto deadline = node.phase == Phase::Greeting || node.phase == Phase::Resuming
                              ? kGreetingTimeout : kRunTimeout;
        if (!PollTransport(node) || now - node.lastActivity >= deadline ||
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
            if (line != "OK") return false;
            std::array<char, 200> command{};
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
        if (line.starts_with("INPUT ")) {
            session_.Receive(line);
            lastInput_ = now;
            return session_.Status().state == Session::State::Playing;
        }
        if (line.starts_with("DESYNC ")) {
            session_.Receive(line);
            return session_.Status().state == Session::State::Playing;
        }
        // A closed upstream route does not end the shared engine session.
        return !line.starts_with("LEFT ") && !line.starts_with("ERR ");
    }

    static bool Queue(void* context, std::string_view line) noexcept {
        auto& client = *static_cast<Client*>(context);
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

    static bool Frame(std::uint32_t expected, online_engine_input::InputFrame* result,
                      void* context) noexcept {
        auto& client = *static_cast<Client*>(context);
        auto& session = client.session_;
        if (session.Status().state != Session::State::Playing) return false;
        if (client.sourceFrame_ != expected) {
            if (client.sourceFrame_ != online_engine_input::kNoFrame && !session.Advance()) {
                client.Fail();
                return false;
            }
            client.sourceFrame_ = expected;
            if (!session.SubmitPad(EncodeController(online_engine_input::ReadLocalController())))
                return false;
        }
        if (!session.CanAdvance()) return false;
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

    online_tcp::SocketBackend& backend_;
    std::array<std::optional<Node>, kMaxNodes> nodes_{};
    std::size_t nodeCount_{};
    std::size_t primary_{};
    std::array<char, 65> build_{};
    Session session_{&Queue, this};
    std::array<char, 193> ticket_{};
    std::array<FrameLine, kRecentInputs> recent_{};
    std::size_t nextRecent_{};
    std::int64_t lastInput_{};
    std::uint32_t sourceFrame_{online_engine_input::kNoFrame};
    bool attached_{};
    bool clusteredRun_{};
    bool daily_{};
};

} // namespace isaac::runtime::online
