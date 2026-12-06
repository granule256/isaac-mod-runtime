#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

namespace isaac::runtime::online_tcp {

inline constexpr std::size_t kMaximumLineBytes = 256;
inline constexpr std::size_t kMaximumConfiguredLineBytes = 512;
inline constexpr std::size_t kReceiveCapacity = 4096;
inline constexpr std::size_t kSendCapacity = 4096;
inline constexpr std::size_t kMaximumPollOperations = 8;
inline constexpr std::int64_t kRttPingIntervalMilliseconds = 4000;
inline constexpr std::int64_t kRttFreshnessMilliseconds = 8000;
inline constexpr std::uint32_t kMaximumCompletedRttMilliseconds = 60000;

enum class RttStatus : std::uint8_t {
    Missing,
    Fresh,
    Expired,
    Invalid,
};

enum class RttQuality : std::uint8_t {
    Green,
    Yellow,
    Red,
};

struct RttSnapshot {
    std::uint32_t milliseconds{};
    RttStatus status{RttStatus::Missing};
    RttQuality quality{RttQuality::Red};
    std::int64_t measured_at{};
};

[[nodiscard]] constexpr RttQuality ClassifyRtt(
    std::uint32_t milliseconds) noexcept {
    if (milliseconds < 64)
        return RttQuality::Green;
    if (milliseconds < 128)
        return RttQuality::Yellow;
    return RttQuality::Red;
}

[[nodiscard]] constexpr bool ElapsedMilliseconds(
    std::int64_t now,
    std::int64_t earlier,
    std::int64_t& elapsed) noexcept {
    if (now < earlier)
        return false;
    const auto distance =
        static_cast<std::uint64_t>(now) -
        static_cast<std::uint64_t>(earlier);
    if (distance > static_cast<std::uint64_t>(
                       std::numeric_limits<std::int64_t>::max()))
        return false;
    elapsed = static_cast<std::int64_t>(distance);
    return true;
}

class RttTracker {
public:
    void Reset() noexcept {
        *this = {};
    }

    void Record(std::uint32_t milliseconds,
                std::int64_t measured_at) noexcept {
        if (milliseconds > kMaximumCompletedRttMilliseconds) {
            MarkInvalid();
            return;
        }
        milliseconds_ = milliseconds;
        measured_at_ = measured_at;
        has_sample_ = true;
        invalid_ = false;
    }

    void MarkInvalid() noexcept {
        milliseconds_ = 0;
        has_sample_ = false;
        invalid_ = true;
    }

    [[nodiscard]] RttSnapshot Snapshot(std::int64_t now) const noexcept {
        if (invalid_)
            return {0, RttStatus::Invalid, RttQuality::Red,
                    measured_at_};
        if (!has_sample_)
            return {};

        std::int64_t age = 0;
        if (!ElapsedMilliseconds(now, measured_at_, age))
            return {0, RttStatus::Invalid, RttQuality::Red, measured_at_};
        if (age >= kRttFreshnessMilliseconds)
            return {milliseconds_, RttStatus::Expired, RttQuality::Red,
                    measured_at_};
        return {milliseconds_, RttStatus::Fresh,
                ClassifyRtt(milliseconds_), measured_at_};
    }

private:
    std::uint32_t milliseconds_{};
    std::int64_t measured_at_{};
    bool has_sample_{};
    bool invalid_{};
};

inline constexpr int kAddressFamilyIpv4 = 2;
inline constexpr int kSocketStream = 1;
inline constexpr int kIpProtocolTcp = 6;
inline constexpr int kGetFlags = 3;
inline constexpr int kSetFlags = 4;
inline constexpr int kOpenNonBlocking = 0x800;
inline constexpr int kTcpNoDelay = 1;
inline constexpr int kOptionEnabled = 1;
inline constexpr int kPollIn = 0x1;
inline constexpr int kPollOut = 0x4;
inline constexpr int kPollError = 0x8;
inline constexpr int kPollHangup = 0x10;
inline constexpr int kPollInvalid = 0x20;
inline constexpr int kErrnoInterrupted = 4;
inline constexpr int kErrnoAgain = 11;
inline constexpr int kErrnoIsConnected = 106;
inline constexpr int kErrnoNotConnected = 107;
inline constexpr int kErrnoAlreadyInProgress = 114;
inline constexpr int kErrnoInProgress = 115;

struct Endpoint {
    std::uint32_t ipv4_host_order{};
    std::uint16_t port{};
};

// libnx/NintendoSDK sockaddr layout. The address-specific fields live in
// `data` so the same type is suitable for connect() and getpeername().
struct SockAddr {
    std::uint8_t length{};
    std::uint8_t family{};
    std::array<std::uint8_t, 14> data{};
};

static_assert(sizeof(SockAddr) == 16);
static_assert(offsetof(SockAddr, length) == 0);
static_assert(offsetof(SockAddr, family) == 1);
static_assert(offsetof(SockAddr, data) == 2);

struct PollDescriptor {
    int fd{};
    std::int16_t events{};
    std::int16_t returned_events{};
};

static_assert(sizeof(PollDescriptor) == 8);

[[nodiscard]] constexpr SockAddr MakeIpv4SockAddr(Endpoint endpoint) noexcept {
    SockAddr result{};
    result.length = sizeof(SockAddr);
    result.family = kAddressFamilyIpv4;
    result.data[0] = static_cast<std::uint8_t>(endpoint.port >> 8U);
    result.data[1] = static_cast<std::uint8_t>(endpoint.port);
    result.data[2] =
        static_cast<std::uint8_t>(endpoint.ipv4_host_order >> 24U);
    result.data[3] =
        static_cast<std::uint8_t>(endpoint.ipv4_host_order >> 16U);
    result.data[4] =
        static_cast<std::uint8_t>(endpoint.ipv4_host_order >> 8U);
    result.data[5] = static_cast<std::uint8_t>(endpoint.ipv4_host_order);
    return result;
}

enum class ConnectionState : std::uint8_t {
    Idle,
    Connecting,
    Connected,
    PeerClosed,
    Failed,
    ProtocolError,
};

enum class StartResult : std::uint8_t {
    Connecting,
    Connected,
    InvalidEndpoint,
    SocketFailed,
    SocketOptionFailed,
    NonBlockingFailed,
    ConnectFailed,
};

enum class PollResult : std::uint8_t {
    Idle,
    Connecting,
    Connected,
    PeerClosed,
    Failed,
    ProtocolError,
};

enum class QueueResult : std::uint8_t {
    Queued,
    Empty,
    TooLong,
    InvalidCharacter,
    Backpressure,
    NotConnected,
};

enum class PopResult : std::uint8_t {
    NoLine,
    Line,
    BufferTooSmall,
    ProtocolError,
};

class SocketBackend {
public:
    virtual ~SocketBackend() = default;

    virtual int Socket(int domain, int type, int protocol) noexcept = 0;
    virtual int Fcntl(int fd, int command, int value) noexcept = 0;
    virtual int SetSockOpt(int fd, int level, int option,
                           const void* value,
                           std::uint32_t value_length) noexcept = 0;
    virtual int Connect(int fd, const SockAddr* address,
                        std::uint32_t address_length) noexcept = 0;
    virtual int GetPeerName(int fd, SockAddr* address,
                            std::uint32_t* address_length) noexcept = 0;
    virtual int Poll(PollDescriptor* descriptors, std::size_t count,
                     int timeout) noexcept = 0;
    virtual std::intptr_t Send(int fd, const void* data, std::size_t size,
                               int flags) noexcept = 0;
    virtual std::intptr_t Recv(int fd, void* data, std::size_t size,
                               int flags) noexcept = 0;
    virtual int Close(int fd) noexcept = 0;
    virtual int LastError() noexcept = 0;
};

class TcpTransport {
public:
    explicit TcpTransport(SocketBackend& backend) noexcept : backend_(backend) {}

    TcpTransport(const TcpTransport&) = delete;
    TcpTransport& operator=(const TcpTransport&) = delete;

    ~TcpTransport() noexcept {
        Close();
    }

    // The game-owned nn::socket service must already be initialized.
    void UseConfiguredProtocol(bool enabled) noexcept {
        line_limit_ = enabled ? kMaximumConfiguredLineBytes : kMaximumLineBytes;
    }

    [[nodiscard]] StartResult Start(Endpoint endpoint) noexcept {
        if (endpoint.port == 0)
            return StartResult::InvalidEndpoint;

        Close();
        fd_ = backend_.Socket(
            kAddressFamilyIpv4, kSocketStream, kIpProtocolTcp);
        if (fd_ < 0) {
            last_error_ = backend_.LastError();
            state_ = ConnectionState::Failed;
            return StartResult::SocketFailed;
        }

        const int enabled = kOptionEnabled;
        if (backend_.SetSockOpt(
                fd_,
                kIpProtocolTcp,
                kTcpNoDelay,
                &enabled,
                static_cast<std::uint32_t>(sizeof(enabled))) != 0) {
            return FailStart(StartResult::SocketOptionFailed);
        }

        const int flags = backend_.Fcntl(fd_, kGetFlags, 0);
        if (flags < 0 ||
            backend_.Fcntl(fd_, kSetFlags, flags | kOpenNonBlocking) < 0) {
            return FailStart(StartResult::NonBlockingFailed);
        }

        const auto address = MakeIpv4SockAddr(endpoint);
        const int result = backend_.Connect(
            fd_, &address, static_cast<std::uint32_t>(sizeof(address)));
        if (result == 0) {
            state_ = ConnectionState::Connected;
            return StartResult::Connected;
        }

        const int error = backend_.LastError();
        if (error == kErrnoInProgress ||
            error == kErrnoAlreadyInProgress) {
            state_ = ConnectionState::Connecting;
            return StartResult::Connecting;
        }
        if (error == kErrnoIsConnected) {
            state_ = ConnectionState::Connected;
            return StartResult::Connected;
        }
        return FailStart(StartResult::ConnectFailed);
    }

    [[nodiscard]] PollResult Poll() noexcept {
        switch (state_) {
        case ConnectionState::Idle:
            return PollResult::Idle;
        case ConnectionState::Connecting:
            PollConnecting();
            break;
        case ConnectionState::Connected:
            FlushOutbound();
            if (state_ == ConnectionState::Connected)
                ReceiveAvailable();
            break;
        case ConnectionState::PeerClosed:
            return PollResult::PeerClosed;
        case ConnectionState::Failed:
            return PollResult::Failed;
        case ConnectionState::ProtocolError:
            return PollResult::ProtocolError;
        }
        return PollResultFor(state_);
    }

    [[nodiscard]] PollResult FlushQueuedSend() noexcept {
        if (state_ == ConnectionState::Connected)
            FlushOutbound();
        return PollResultFor(state_);
    }

    [[nodiscard]] QueueResult QueueLine(std::string_view line) noexcept {
        if (state_ != ConnectionState::Connecting &&
            state_ != ConnectionState::Connected)
            return QueueResult::NotConnected;
        if (line.empty())
            return QueueResult::Empty;
        if (line.size() > line_limit_)
            return QueueResult::TooLong;
        for (const char character : line) {
            const auto byte = static_cast<std::uint8_t>(character);
            if (byte == 0 || byte == '\r' || byte == '\n' || byte > 0x7FU)
                return QueueResult::InvalidCharacter;
        }
        if (SendAvailable() < line.size() + 1U)
            return QueueResult::Backpressure;

        for (const char character : line)
            PushSend(static_cast<std::uint8_t>(character));
        PushSend(static_cast<std::uint8_t>('\n'));
        return QueueResult::Queued;
    }

    [[nodiscard]] PopResult PopLine(char* output, std::size_t output_capacity,
                                    std::size_t& output_length) noexcept {
        if (state_ == ConnectionState::ProtocolError)
            return PopResult::ProtocolError;

        std::size_t framed_bytes = 0;
        while (framed_bytes < receive_size_ &&
               ReceiveAt(framed_bytes) != '\n')
            ++framed_bytes;
        if (framed_bytes == receive_size_)
            return PopResult::NoLine;
        if (framed_bytes > line_limit_)
            return ProtocolFail();

        const bool trim_carriage_return =
            framed_bytes != 0 &&
            ReceiveAt(framed_bytes - 1U) == '\r';
        const std::size_t line_length =
            framed_bytes - (trim_carriage_return ? 1U : 0U);
        if (line_length > output_capacity) {
            output_length = line_length;
            return PopResult::BufferTooSmall;
        }
        if (line_length != 0 && output == nullptr)
            return PopResult::BufferTooSmall;

        for (std::size_t index = 0; index < line_length; ++index)
            output[index] = static_cast<char>(ReceiveAt(index));
        ConsumeReceive(framed_bytes + 1U);
        output_length = line_length;
        return PopResult::Line;
    }

    void Close() noexcept {
        DropSocket();
        state_ = ConnectionState::Idle;
        last_error_ = 0;
        send_head_ = 0;
        send_size_ = 0;
        receive_head_ = 0;
        receive_size_ = 0;
    }

    [[nodiscard]] ConnectionState State() const noexcept {
        return state_;
    }

    [[nodiscard]] int LastError() const noexcept {
        return last_error_;
    }

    [[nodiscard]] std::size_t PendingSendBytes() const noexcept {
        return send_size_;
    }

    [[nodiscard]] std::size_t PendingReceiveBytes() const noexcept {
        return receive_size_;
    }

private:
    [[nodiscard]] StartResult FailStart(StartResult result) noexcept {
        last_error_ = backend_.LastError();
        DropSocket();
        state_ = ConnectionState::Failed;
        return result;
    }

    void FailConnection() noexcept {
        last_error_ = backend_.LastError();
        DropSocket();
        state_ = ConnectionState::Failed;
        send_head_ = 0;
        send_size_ = 0;
    }

    void PeerClosed() noexcept {
        last_error_ = 0;
        DropSocket();
        state_ = ConnectionState::PeerClosed;
        send_head_ = 0;
        send_size_ = 0;
    }

    [[nodiscard]] PopResult ProtocolFail() noexcept {
        last_error_ = 0;
        DropSocket();
        state_ = ConnectionState::ProtocolError;
        send_head_ = 0;
        send_size_ = 0;
        return PopResult::ProtocolError;
    }

    void DropSocket() noexcept {
        if (fd_ >= 0)
            backend_.Close(fd_);
        fd_ = -1;
    }

    void PollConnecting() noexcept {
        PollDescriptor descriptor{fd_, kPollOut, 0};
        const int polled = backend_.Poll(&descriptor, 1U, 0);
        if (polled < 0) {
            if (backend_.LastError() == kErrnoInterrupted)
                return;
            FailConnection();
            return;
        }
        if (polled == 0)
            return;
        constexpr int kFailureEvents =
            kPollError | kPollHangup | kPollInvalid;
        if ((descriptor.returned_events & kFailureEvents) != 0 ||
            (descriptor.returned_events & kPollOut) == 0)
            return;

        SockAddr address{};
        std::uint32_t address_length =
            static_cast<std::uint32_t>(sizeof(address));
        if (backend_.GetPeerName(fd_, &address, &address_length) != 0) {
            if (backend_.LastError() == kErrnoNotConnected)
                return;
            FailConnection();
            return;
        }
        state_ = ConnectionState::Connected;
    }

    void FlushOutbound() noexcept {
        std::size_t operations = 0;
        while (send_size_ != 0 && operations < kMaximumPollOperations) {
            ++operations;
            const std::size_t contiguous = SendContiguous();
            const auto sent = backend_.Send(
                fd_, send_storage_.data() + send_head_, contiguous, 0);
            if (sent > 0) {
                ConsumeSend(static_cast<std::size_t>(sent));
                continue;
            }
            if (sent == 0) {
                FailConnection();
                return;
            }
            const int error = backend_.LastError();
            if (error == kErrnoAgain)
                return;
            if (error == kErrnoInterrupted)
                continue;
            FailConnection();
            return;
        }
    }

    void ReceiveAvailable() noexcept {
        std::size_t operations = 0;
        while (receive_size_ < kReceiveCapacity &&
               operations < kMaximumPollOperations) {
            ++operations;
            const std::size_t contiguous = ReceiveContiguous();
            const auto received = backend_.Recv(
                fd_, receive_storage_.data() + ReceiveTail(), contiguous, 0);
            if (received > 0) {
                receive_size_ += static_cast<std::size_t>(received);
                if (!ValidateIncoming()) {
                    (void)ProtocolFail();
                    return;
                }
                continue;
            }
            if (received == 0) {
                PeerClosed();
                return;
            }
            const int error = backend_.LastError();
            if (error == kErrnoAgain)
                return;
            if (error == kErrnoInterrupted)
                continue;
            FailConnection();
            return;
        }
    }

    [[nodiscard]] bool ValidateIncoming() const noexcept {
        std::size_t line_bytes = 0;
        for (std::size_t index = 0; index < receive_size_; ++index) {
            const auto byte = ReceiveAt(index);
            if (byte == '\n') {
                line_bytes = 0;
                continue;
            }
            if (byte == '\r') {
                if (index + 1U < receive_size_ &&
                    ReceiveAt(index + 1U) != '\n')
                    return false;
            } else if (byte == 0 || byte > 0x7FU) {
                return false;
            }
            ++line_bytes;
            if (line_bytes > line_limit_)
                return false;
        }
        return true;
    }

    [[nodiscard]] static PollResult PollResultFor(
        ConnectionState state) noexcept {
        switch (state) {
        case ConnectionState::Idle:
            return PollResult::Idle;
        case ConnectionState::Connecting:
            return PollResult::Connecting;
        case ConnectionState::Connected:
            return PollResult::Connected;
        case ConnectionState::PeerClosed:
            return PollResult::PeerClosed;
        case ConnectionState::Failed:
            return PollResult::Failed;
        case ConnectionState::ProtocolError:
            return PollResult::ProtocolError;
        }
        return PollResult::Idle;
    }

    [[nodiscard]] std::size_t SendAvailable() const noexcept {
        return kSendCapacity - send_size_;
    }

    void PushSend(std::uint8_t byte) noexcept {
        send_storage_[(send_head_ + send_size_) % kSendCapacity] = byte;
        ++send_size_;
    }

    void ConsumeSend(std::size_t count) noexcept {
        send_head_ = (send_head_ + count) % kSendCapacity;
        send_size_ -= count;
    }

    [[nodiscard]] std::size_t SendContiguous() const noexcept {
        const std::size_t to_end = kSendCapacity - send_head_;
        return send_size_ < to_end ? send_size_ : to_end;
    }

    [[nodiscard]] std::size_t ReceiveTail() const noexcept {
        return (receive_head_ + receive_size_) % kReceiveCapacity;
    }

    [[nodiscard]] std::size_t ReceiveContiguous() const noexcept {
        const std::size_t tail = ReceiveTail();
        const std::size_t to_end = kReceiveCapacity - tail;
        const std::size_t free = kReceiveCapacity - receive_size_;
        return free < to_end ? free : to_end;
    }

    [[nodiscard]] std::uint8_t ReceiveAt(std::size_t offset) const noexcept {
        return receive_storage_[(receive_head_ + offset) % kReceiveCapacity];
    }

    void ConsumeReceive(std::size_t count) noexcept {
        receive_head_ = (receive_head_ + count) % kReceiveCapacity;
        receive_size_ -= count;
    }

    SocketBackend& backend_;
    std::array<std::uint8_t, kSendCapacity> send_storage_{};
    std::array<std::uint8_t, kReceiveCapacity> receive_storage_{};
    std::size_t line_limit_{kMaximumLineBytes};
    std::size_t send_head_{};
    std::size_t send_size_{};
    std::size_t receive_head_{};
    std::size_t receive_size_{};
    int fd_{-1};
    int last_error_{};
    ConnectionState state_{ConnectionState::Idle};
};

// The supported 1.7.9b image imports these symbols from nnSdk. Its KAGE
// network initializer owns the socket pool and calls Initialize before network
// use, so this transport only looks up the per-call functions.
inline constexpr char kSymbolSocket[] = "_ZN2nn6socket6SocketEiii";
inline constexpr char kSymbolFcntl[] = "_ZN2nn6socket5FcntlEiiz";
inline constexpr char kSymbolSetSockOpt[] =
    "_ZN2nn6socket10SetSockOptEiiiPKvj";
inline constexpr char kSymbolConnect[] =
    "_ZN2nn6socket7ConnectEiPK8sockaddrj";
inline constexpr char kSymbolGetPeerName[] =
    "_ZN2nn6socket11GetPeerNameEiP8sockaddrPj";
inline constexpr char kSymbolPoll[] = "_ZN2nn6socket4PollEP6pollfdmi";
inline constexpr char kSymbolSend[] = "_ZN2nn6socket4SendEiPKvmi";
inline constexpr char kSymbolRecv[] = "_ZN2nn6socket4RecvEiPvmi";
inline constexpr char kSymbolClose[] = "_ZN2nn6socket5CloseEi";
inline constexpr char kSymbolGetLastErrno[] =
    "_ZN2nn6socket12GetLastErrnoEv";

struct SymbolResolver {
    void* context{};
    std::uintptr_t (*lookup)(void* context, const char* name){};
};

struct NativeSocketApi {
    using SocketFn = int (*)(int, int, int);
    using FcntlFn = int (*)(int, int, int, ...);
    using SetSockOptFn =
        int (*)(int, int, int, const void*, std::uint32_t);
    using ConnectFn = int (*)(int, const SockAddr*, std::uint32_t);
    using GetPeerNameFn =
        int (*)(int, SockAddr*, std::uint32_t*);
    using PollFn = int (*)(PollDescriptor*, std::size_t, int);
    using SendFn =
        std::intptr_t (*)(int, const void*, std::size_t, int);
    using RecvFn = std::intptr_t (*)(int, void*, std::size_t, int);
    using CloseFn = int (*)(int);
    using GetLastErrnoFn = int (*)();

    SocketFn socket{};
    FcntlFn fcntl{};
    SetSockOptFn set_sock_opt{};
    ConnectFn connect{};
    GetPeerNameFn get_peer_name{};
    PollFn poll{};
    SendFn send{};
    RecvFn recv{};
    CloseFn close{};
    GetLastErrnoFn get_last_errno{};

    [[nodiscard]] bool Complete() const noexcept {
        return socket != nullptr && fcntl != nullptr &&
               set_sock_opt != nullptr && connect != nullptr &&
               get_peer_name != nullptr && poll != nullptr &&
               send != nullptr && recv != nullptr && close != nullptr &&
               get_last_errno != nullptr;
    }
};

template <typename Function>
[[nodiscard]] Function LookupFunction(const SymbolResolver& resolver,
                                      const char* name) noexcept {
    if (resolver.lookup == nullptr)
        return nullptr;
    return reinterpret_cast<Function>(
        resolver.lookup(resolver.context, name));
}

[[nodiscard]] inline bool ResolveNativeSocketApi(
    SymbolResolver resolver, NativeSocketApi* api) noexcept {
    if (api == nullptr)
        return false;
    *api = NativeSocketApi{};
    api->socket = LookupFunction<NativeSocketApi::SocketFn>(
        resolver, kSymbolSocket);
    api->fcntl =
        LookupFunction<NativeSocketApi::FcntlFn>(resolver, kSymbolFcntl);
    api->set_sock_opt = LookupFunction<NativeSocketApi::SetSockOptFn>(
        resolver, kSymbolSetSockOpt);
    api->connect = LookupFunction<NativeSocketApi::ConnectFn>(
        resolver, kSymbolConnect);
    api->get_peer_name = LookupFunction<NativeSocketApi::GetPeerNameFn>(
        resolver, kSymbolGetPeerName);
    api->poll =
        LookupFunction<NativeSocketApi::PollFn>(resolver, kSymbolPoll);
    api->send =
        LookupFunction<NativeSocketApi::SendFn>(resolver, kSymbolSend);
    api->recv =
        LookupFunction<NativeSocketApi::RecvFn>(resolver, kSymbolRecv);
    api->close =
        LookupFunction<NativeSocketApi::CloseFn>(resolver, kSymbolClose);
    api->get_last_errno = LookupFunction<NativeSocketApi::GetLastErrnoFn>(
        resolver, kSymbolGetLastErrno);
    return api->Complete();
}

class SwitchSocketBackend final : public SocketBackend {
public:
    SwitchSocketBackend() noexcept = default;

    [[nodiscard]] bool Resolve(SymbolResolver resolver) noexcept {
        return ResolveNativeSocketApi(resolver, &api_);
    }

    // Symbol lookup only. It does not prove nn::socket::Initialize succeeded.
    [[nodiscard]] bool Ready() const noexcept {
        return api_.Complete();
    }

    int Socket(int domain, int type, int protocol) noexcept override {
        return api_.socket != nullptr
                   ? api_.socket(domain, type, protocol)
                   : MissingApi();
    }

    int Fcntl(int fd, int command, int value) noexcept override {
        return api_.fcntl != nullptr
                   ? api_.fcntl(fd, command, value)
                   : MissingApi();
    }

    int SetSockOpt(int fd, int level, int option, const void* value,
                   std::uint32_t value_length) noexcept override {
        return api_.set_sock_opt != nullptr
                   ? api_.set_sock_opt(fd, level, option, value, value_length)
                   : MissingApi();
    }

    int Connect(int fd, const SockAddr* address,
                std::uint32_t address_length) noexcept override {
        return api_.connect != nullptr
                   ? api_.connect(fd, address, address_length)
                   : MissingApi();
    }

    int GetPeerName(int fd, SockAddr* address,
                    std::uint32_t* address_length) noexcept override {
        return api_.get_peer_name != nullptr
                   ? api_.get_peer_name(fd, address, address_length)
                   : MissingApi();
    }

    int Poll(PollDescriptor* descriptors, std::size_t count,
             int timeout) noexcept override {
        return api_.poll != nullptr
                   ? api_.poll(descriptors, count, timeout)
                   : MissingApi();
    }

    std::intptr_t Send(int fd, const void* data, std::size_t size,
                       int flags) noexcept override {
        return api_.send != nullptr ? api_.send(fd, data, size, flags)
                                    : MissingApi();
    }

    std::intptr_t Recv(int fd, void* data, std::size_t size,
                       int flags) noexcept override {
        return api_.recv != nullptr ? api_.recv(fd, data, size, flags)
                                    : MissingApi();
    }

    int Close(int fd) noexcept override {
        return api_.close != nullptr ? api_.close(fd) : MissingApi();
    }

    int LastError() noexcept override {
        return api_.get_last_errno != nullptr ? api_.get_last_errno() : 22;
    }

private:
    [[nodiscard]] int MissingApi() noexcept {
        return -1;
    }

    NativeSocketApi api_{};
};

} // namespace isaac::runtime::online_tcp
