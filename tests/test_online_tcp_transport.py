import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "runtime/source/online_tcp_transport.hpp"


DRIVER = r"""
#include "online_tcp_transport.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace tcp = isaac::runtime::online_tcp;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::cerr << __FILE__ << ':' << __LINE__                            \
                      << ": CHECK failed: " #condition << '\n';                \
            return 1;                                                           \
        }                                                                       \
    } while (false)

class FakeBackend final : public tcp::SocketBackend {
public:
    tcp::ResolveResult ResolveHostname(std::string_view host,
                                      std::uint64_t& request,
                                      std::uint32_t& address) noexcept override {
        ++resolve_calls;
        resolved_host = host;
        request = 42;
        address = resolved_address;
        return resolve_result;
    }
    void CancelResolve(std::uint64_t request) noexcept override {
        cancelled_request = request;
    }
    int Socket(int domain, int type, int protocol) noexcept override {
        socket_domain = domain;
        socket_type = type;
        socket_protocol = protocol;
        socket_calls += 1;
        return fd;
    }

    int Fcntl(int opened_fd, int command, int value) noexcept override {
        last_fcntl_fd = opened_fd;
        last_fcntl_command = command;
        last_fcntl_value = value;
        fcntl_calls += 1;
        if (command == tcp::kGetFlags)
            return initial_flags;
        return 0;
    }

    int SetSockOpt(int opened_fd, int level, int option,
                   const void* value, std::uint32_t length) noexcept override {
        set_sockopt_fd = opened_fd;
        set_sockopt_level = level;
        set_sockopt_option = option;
        set_sockopt_length = length;
        set_sockopt_calls += 1;
        if (value != nullptr && length == sizeof(set_sockopt_value))
            std::memcpy(&set_sockopt_value, value, sizeof(set_sockopt_value));
        if (set_sockopt_result < 0)
            last_error = set_sockopt_errno;
        return set_sockopt_result;
    }

    int Connect(int opened_fd, const tcp::SockAddr* address,
                std::uint32_t address_length) noexcept override {
        connect_calls += 1;
        connect_fd = opened_fd;
        connect_address_length = address_length;
        if (address != nullptr)
            std::memcpy(&connect_address, address, sizeof(connect_address));
        if (connect_result < 0)
            last_error = connect_errno;
        return connect_result;
    }

    int GetPeerName(int opened_fd, tcp::SockAddr* address,
                    std::uint32_t* address_length) noexcept override {
        peer_name_fd = opened_fd;
        if (peer_name_result != 0) {
            last_error = peer_name_errno;
            return peer_name_result;
        }
        if (address != nullptr && address_length != nullptr) {
            *address_length = static_cast<std::uint32_t>(sizeof(tcp::SockAddr));
            std::memset(address, 0, sizeof(*address));
            address->length = static_cast<std::uint8_t>(sizeof(tcp::SockAddr));
            address->family = tcp::kAddressFamilyIpv4;
        }
        return 0;
    }

    int Poll(tcp::PollDescriptor* descriptors, std::size_t count,
             int timeout) noexcept override {
        last_poll_timeout = timeout;
        if (descriptors == nullptr || count != 1)
            return -1;
        if (!poll_ready) {
            descriptors[0].returned_events = 0;
            return 0;
        }
        descriptors[0].returned_events = poll_revents;
        return 1;
    }

    std::intptr_t Send(int opened_fd, const void* data, std::size_t size,
                       int flags) noexcept override {
        send_fd = opened_fd;
        send_flags = flags;
        if (send_would_block) {
            last_error = tcp::kErrnoAgain;
            return -1;
        }
        const auto count = std::min(size, send_chunk_limit);
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        sent.insert(sent.end(), bytes, bytes + count);
        return static_cast<std::intptr_t>(count);
    }

    std::intptr_t Recv(int opened_fd, void* data, std::size_t size,
                       int flags) noexcept override {
        recv_fd = opened_fd;
        recv_flags = flags;
        if (recv_returns_zero)
            return 0;
        if (recv_offset >= received.size()) {
            last_error = tcp::kErrnoAgain;
            return -1;
        }
        const auto available = received.size() - recv_offset;
        const auto count = std::min({size, available, recv_chunk_limit});
        std::memcpy(data, received.data() + recv_offset, count);
        recv_offset += count;
        return static_cast<std::intptr_t>(count);
    }

    int Close(int opened_fd) noexcept override {
        close_fd = opened_fd;
        close_calls += 1;
        return 0;
    }

    int LastError() noexcept override {
        return last_error;
    }

    int fd = 7;
    tcp::ResolveResult resolve_result = tcp::ResolveResult::Failed;
    std::uint32_t resolved_address = 0xc0000204;
    unsigned resolve_calls{};
    std::uint64_t cancelled_request{};
    std::string resolved_host;
    int last_error = 0;
    int initial_flags = 0;
    int socket_domain = 0;
    int socket_type = 0;
    int socket_protocol = -1;
    int socket_calls = 0;
    int fcntl_calls = 0;
    int last_fcntl_fd = -1;
    int last_fcntl_command = 0;
    int last_fcntl_value = 0;
    int set_sockopt_fd = -1;
    int set_sockopt_level = -1;
    int set_sockopt_option = -1;
    int set_sockopt_value = -1;
    std::uint32_t set_sockopt_length = 0;
    int set_sockopt_result = 0;
    int set_sockopt_errno = 0;
    int set_sockopt_calls = 0;
    int connect_fd = -1;
    int connect_result = -1;
    int connect_errno = tcp::kErrnoInProgress;
    int connect_calls = 0;
    std::uint32_t connect_address_length = 0;
    tcp::SockAddr connect_address{};
    int peer_name_fd = -1;
    int peer_name_result = 0;
    int peer_name_errno = 0;
    int poll_ready = 0;
    int poll_revents = tcp::kPollOut;
    int last_poll_timeout = -1;
    int send_fd = -1;
    int send_flags = -1;
    int send_would_block = 0;
    std::size_t send_chunk_limit = 4096;
    std::vector<std::uint8_t> sent;
    int recv_fd = -1;
    int recv_flags = -1;
    int recv_returns_zero = 0;
    std::size_t recv_chunk_limit = 4096;
    std::vector<std::uint8_t> received;
    std::size_t recv_offset = 0;
    int close_fd = -1;
    int close_calls = 0;
};

static int ConnectTransport(FakeBackend& fake, tcp::TcpTransport& transport) {
    fake.connect_result = 0;
    CHECK(transport.Start({0xC0A80102U, 0x1234}) ==
          tcp::StartResult::Connected);
    CHECK(transport.State() == tcp::ConnectionState::Connected);
    return 0;
}

static int LayoutAndValidation() {
    static_assert(tcp::kMaximumLineBytes == 256);
    static_assert(tcp::kReceiveCapacity == 4096);
    static_assert(tcp::kSendCapacity == 4096);
    static_assert(sizeof(tcp::SockAddr) == 16);
    static_assert(offsetof(tcp::SockAddr, length) == 0);
    static_assert(offsetof(tcp::SockAddr, family) == 1);
    static_assert(offsetof(tcp::SockAddr, data) == 2);
    static_assert(sizeof(tcp::PollDescriptor) == 8);
    static_assert(tcp::kAddressFamilyIpv4 == 2);
    static_assert(tcp::kSocketStream == 1);
    static_assert(tcp::kIpProtocolTcp == 6);
    static_assert(tcp::kGetFlags == 3);
    static_assert(tcp::kSetFlags == 4);
    static_assert(tcp::kOpenNonBlocking == 0x800);
    static_assert(tcp::kTcpNoDelay == 1);
    static_assert(tcp::kOptionEnabled == 1);
    static_assert(tcp::kPollIn == 0x1);
    static_assert(tcp::kPollOut == 0x4);
    static_assert(tcp::kErrnoInterrupted == 4);
    static_assert(tcp::kErrnoAgain == 11);
    static_assert(tcp::kErrnoIsConnected == 106);
    static_assert(tcp::kErrnoNotConnected == 107);
    static_assert(tcp::kErrnoAlreadyInProgress == 114);
    static_assert(tcp::kErrnoInProgress == 115);

    constexpr std::uint32_t kAddress = 0xC0A80102U;
    constexpr std::uint16_t kPort = 0x1234U;
    const auto address = tcp::MakeIpv4SockAddr({kAddress, kPort});
    const std::array<std::uint8_t, 16> expected = {
        16, 2, 0x12, 0x34, 0xC0, 0xA8, 0x01, 0x02,
        0, 0, 0, 0, 0, 0, 0, 0,
    };
    CHECK(std::memcmp(&address, expected.data(), expected.size()) == 0);

    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    CHECK(transport.QueueLine("HELLO 1 test") ==
          tcp::QueueResult::NotConnected);
    CHECK(transport.Start({kAddress, 0}) ==
          tcp::StartResult::InvalidEndpoint);

    std::array<char, 256> maximum{};
    maximum.fill('A');
    CHECK(transport.QueueLine(std::string_view(maximum.data(), maximum.size())) ==
          tcp::QueueResult::NotConnected);

    CHECK(ConnectTransport(fake, transport) == 0);
    CHECK(transport.QueueLine("HELLO\t1 test") == tcp::QueueResult::Queued);
    CHECK(transport.QueueLine(std::string_view(maximum.data(), maximum.size())) ==
          tcp::QueueResult::Queued);
    CHECK(transport.QueueLine("") == tcp::QueueResult::Empty);
    CHECK(transport.QueueLine(std::string(maximum.begin(), maximum.end()) +
                              std::string("A")) == tcp::QueueResult::TooLong);
    CHECK(transport.QueueLine("bad\nline") ==
          tcp::QueueResult::InvalidCharacter);
    CHECK(transport.QueueLine("bad\rline") ==
          tcp::QueueResult::InvalidCharacter);
    const char embedded_nul[] = {'A', '\0', 'B'};
    CHECK(transport.QueueLine(
              std::string_view(embedded_nul, sizeof(embedded_nul))) ==
          tcp::QueueResult::InvalidCharacter);
    const char non_ascii[] = {'A', static_cast<char>(0x80), 'B'};
    CHECK(transport.QueueLine(std::string_view(non_ascii, sizeof(non_ascii))) ==
          tcp::QueueResult::InvalidCharacter);
    return 0;
}

static int NonblockingConnectionStateMachine() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    CHECK(transport.Start({0xC0A80102U, 0x1234}) ==
          tcp::StartResult::Connecting);
    CHECK(transport.State() == tcp::ConnectionState::Connecting);
    CHECK(fake.socket_calls == 1);
    CHECK(fake.socket_domain == tcp::kAddressFamilyIpv4);
    CHECK(fake.socket_type == tcp::kSocketStream);
    CHECK(fake.socket_protocol == tcp::kIpProtocolTcp);
    CHECK(fake.set_sockopt_calls == 1);
    CHECK(fake.set_sockopt_fd == fake.fd);
    CHECK(fake.set_sockopt_level == tcp::kIpProtocolTcp);
    CHECK(fake.set_sockopt_option == tcp::kTcpNoDelay);
    CHECK(fake.set_sockopt_value == tcp::kOptionEnabled);
    CHECK(fake.set_sockopt_length == sizeof(fake.set_sockopt_value));
    CHECK(fake.fcntl_calls == 2);
    CHECK(fake.last_fcntl_command == tcp::kSetFlags);
    CHECK((fake.last_fcntl_value & tcp::kOpenNonBlocking) != 0);
    CHECK(fake.connect_fd == fake.fd);
    CHECK(fake.connect_address_length == sizeof(tcp::SockAddr));
    CHECK(fake.connect_address.length == sizeof(tcp::SockAddr));
    CHECK(fake.connect_address.family == tcp::kAddressFamilyIpv4);

    CHECK(transport.Poll() == tcp::PollResult::Connecting);
    CHECK(fake.last_poll_timeout == 0);
    fake.poll_ready = 1;
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(transport.State() == tcp::ConnectionState::Connected);
    CHECK(fake.peer_name_fd == fake.fd);
    CHECK(fake.last_poll_timeout == 0);
    return 0;
}

static int StartupFailuresAndErrnoMapping() {
    {
        FakeBackend fake;
        fake.set_sockopt_result = -1;
        fake.set_sockopt_errno = 22;
        tcp::TcpTransport transport(fake);
        CHECK(transport.Start({0xC0A80102U, 0x1234}) ==
              tcp::StartResult::SocketOptionFailed);
        CHECK(transport.State() == tcp::ConnectionState::Failed);
        CHECK(transport.LastError() == 22);
        CHECK(fake.close_calls == 1);
        CHECK(fake.fcntl_calls == 0);
        CHECK(fake.connect_calls == 0);
    }
    {
        FakeBackend fake;
        fake.connect_result = -1;
        fake.connect_errno = tcp::kErrnoIsConnected;
        tcp::TcpTransport transport(fake);
        CHECK(transport.Start({0xC0A80102U, 0x1234}) ==
              tcp::StartResult::Connected);
        CHECK(transport.State() == tcp::ConnectionState::Connected);
    }
    {
        FakeBackend fake;
        fake.connect_result = -1;
        fake.connect_errno = tcp::kErrnoAlreadyInProgress;
        tcp::TcpTransport transport(fake);
        CHECK(transport.Start({0xC0A80102U, 0x1234}) ==
              tcp::StartResult::Connecting);
        CHECK(transport.State() == tcp::ConnectionState::Connecting);
    }
    return 0;
}

static int OutboundFramingAndBackpressure() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    CHECK(ConnectTransport(fake, transport) == 0);

    CHECK(transport.QueueLine("HELLO 1 abc") == tcp::QueueResult::Queued);
    CHECK(transport.QueueLine("PING 1") == tcp::QueueResult::Queued);
    fake.send_chunk_limit = 2;
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(transport.PendingSendBytes() > 0);

    fake.send_would_block = 1;
    const auto before = fake.sent.size();
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(fake.sent.size() == before);

    fake.send_would_block = 0;
    fake.send_chunk_limit = 4096;
    while (transport.PendingSendBytes() != 0)
        CHECK(transport.Poll() == tcp::PollResult::Connected);

    const std::string expected = "HELLO 1 abc\nPING 1\n";
    CHECK(fake.sent.size() == expected.size());
    CHECK(std::memcmp(fake.sent.data(), expected.data(), expected.size()) == 0);
    CHECK(fake.send_fd == fake.fd);
    CHECK(fake.send_flags == 0);
    return 0;
}

static int OutboundFramingAcrossRingWrap() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    CHECK(ConnectTransport(fake, transport) == 0);
    const std::string padding(255, 'x');
    for (unsigned index = 0; index < 15; ++index) {
        CHECK(transport.QueueLine(padding) == tcp::QueueResult::Queued);
        CHECK(transport.Poll() == tcp::PollResult::Connected);
    }
    CHECK(transport.QueueLine(std::string(251, 'x')) == tcp::QueueResult::Queued);
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    fake.sent.clear();
    constexpr std::string_view frame = "FRAME 7 145 0000000000000000";
    CHECK(transport.QueueLine(frame) == tcp::QueueResult::Queued);
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(transport.PendingSendBytes() == 0);
    CHECK(std::string(fake.sent.begin(), fake.sent.end()) == std::string(frame) + "\n");
    return 0;
}

static int ImmediateSendIsBoundedAndDoesNotReceive() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    CHECK(transport.FlushQueuedSend() == tcp::PollResult::Idle);
    CHECK(ConnectTransport(fake, transport) == 0);
    fake.recv_returns_zero = 1;
    CHECK(transport.QueueLine("FRAME 1 3 0000000000000042") == tcp::QueueResult::Queued);
    fake.send_would_block = true;
    CHECK(transport.FlushQueuedSend() == tcp::PollResult::Connected);
    CHECK(fake.sent.empty());
    const auto pending = transport.PendingSendBytes();
    fake.send_would_block = false;
    fake.send_chunk_limit = 1;
    CHECK(transport.FlushQueuedSend() == tcp::PollResult::Connected);
    CHECK(fake.sent.size() == tcp::kMaximumPollOperations);
    CHECK(transport.PendingSendBytes() == pending - tcp::kMaximumPollOperations);
    fake.send_chunk_limit = 4096;
    CHECK(transport.FlushQueuedSend() == tcp::PollResult::Connected);
    CHECK(transport.PendingSendBytes() == 0);
    CHECK(std::string(fake.sent.begin(), fake.sent.end()) == "FRAME 1 3 0000000000000042\n");
    CHECK(transport.FlushQueuedSend() == tcp::PollResult::Connected);
    CHECK(fake.sent.size() == pending);
    CHECK(transport.Poll() == tcp::PollResult::PeerClosed);
    CHECK(transport.FlushQueuedSend() == tcp::PollResult::PeerClosed);
    return 0;
}

static int InboundFramingAcrossReads() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    CHECK(ConnectTransport(fake, transport) == 0);

    const std::string first = "OK\nPING 1\r\npart";
    fake.received.assign(first.begin(), first.end());
    fake.recv_chunk_limit = 5;
    CHECK(transport.Poll() == tcp::PollResult::Connected);

    std::array<char, tcp::kMaximumLineBytes> output{};
    std::size_t length = 999;
    CHECK(transport.PopLine(output.data(), output.size(), length) ==
          tcp::PopResult::Line);
    CHECK(length == 2);
    CHECK(std::memcmp(output.data(), "OK", 2) == 0);

    CHECK(transport.PopLine(output.data(), output.size(), length) ==
          tcp::PopResult::Line);
    CHECK(length == 6);
    CHECK(std::memcmp(output.data(), "PING 1", 6) == 0);
    CHECK(transport.PopLine(output.data(), output.size(), length) ==
          tcp::PopResult::NoLine);

    const std::string rest = "ial\n";
    fake.received.insert(fake.received.end(), rest.begin(), rest.end());
    fake.recv_chunk_limit = 4096;
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(transport.PopLine(output.data(), output.size(), length) ==
          tcp::PopResult::Line);
    CHECK(length == 7);
    CHECK(std::memcmp(output.data(), "partial", 7) == 0);
    CHECK(fake.recv_fd == fake.fd);
    CHECK(fake.recv_flags == 0);
    return 0;
}

static int ConfiguredTicketLinesKeepLegacyLimit() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    transport.UseConfiguredProtocol(true);
    CHECK(ConnectTransport(fake, transport) == 0);
    const std::string line(tcp::kMaximumConfiguredLineBytes, 'T');
    CHECK(transport.QueueLine(line) == tcp::QueueResult::Queued);
    const std::string incoming = line + "\n";
    fake.received.assign(incoming.begin(), incoming.end());
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    std::array<char, 513> output{};
    std::size_t length{};
    CHECK(transport.PopLine(output.data(), output.size(), length) == tcp::PopResult::Line);
    CHECK(length == incoming.size() - 1);
    CHECK(transport.QueueLine(std::string(513, 'T')) == tcp::QueueResult::TooLong);
    transport.UseConfiguredProtocol(false);
    CHECK(transport.QueueLine(line) == tcp::QueueResult::TooLong);
    return 0;
}

static int ProtocolErrorsAndPeerClose() {
    {
        FakeBackend fake;
        tcp::TcpTransport transport(fake);
        CHECK(ConnectTransport(fake, transport) == 0);
        const std::string overlong(tcp::kMaximumLineBytes + 1, 'A');
        fake.received.assign(overlong.begin(), overlong.end());
        CHECK(transport.Poll() == tcp::PollResult::ProtocolError);
        CHECK(transport.State() == tcp::ConnectionState::ProtocolError);
        CHECK(fake.close_calls == 1);
    }
    {
        FakeBackend fake;
        tcp::TcpTransport transport(fake);
        CHECK(ConnectTransport(fake, transport) == 0);
        fake.recv_returns_zero = 1;
        CHECK(transport.Poll() == tcp::PollResult::PeerClosed);
        CHECK(transport.State() == tcp::ConnectionState::PeerClosed);
        CHECK(fake.close_calls == 1);
    }
    {
        FakeBackend fake;
        tcp::TcpTransport transport(fake);
        CHECK(ConnectTransport(fake, transport) == 0);
        transport.Close();
        CHECK(transport.State() == tcp::ConnectionState::Idle);
        CHECK(fake.close_calls == 1);
        CHECK(transport.Poll() == tcp::PollResult::Idle);
    }
    return 0;
}

static int HostnameEndpoints() {
    FakeBackend fake;
    tcp::TcpTransport transport(fake);
    tcp::Endpoint endpoint{0, 47810};
    constexpr std::string_view host = "relay.example.test";
    std::copy(host.begin(), host.end(), endpoint.hostname.begin());
    CHECK(transport.Start(endpoint) == tcp::StartResult::Connecting);
    CHECK(fake.socket_calls == 0);
    CHECK(transport.QueueLine("HELLO 1 test") == tcp::QueueResult::Queued);
    // A backend without DNS support must fail without opening a socket.
    CHECK(transport.Poll() == tcp::PollResult::Failed);
    CHECK(fake.socket_calls == 0);
    CHECK(transport.PendingSendBytes() == 0);
    endpoint.hostname.fill('x');
    CHECK(transport.Start(endpoint) == tcp::StartResult::InvalidEndpoint);
    endpoint.hostname.fill(0);
    std::copy(host.begin(), host.end(), endpoint.hostname.begin());
    endpoint.hostname[2] = '/';
    CHECK(transport.Start(endpoint) == tcp::StartResult::InvalidEndpoint);
    endpoint.hostname[2] = 'l';
    fake.resolve_result = tcp::ResolveResult::Pending;
    CHECK(transport.Start(endpoint) == tcp::StartResult::Connecting);
    CHECK(transport.QueueLine("HELLO 1 test") == tcp::QueueResult::Queued);
    CHECK(transport.Poll() == tcp::PollResult::Connecting);
    CHECK(fake.socket_calls == 0);
    CHECK(fake.resolved_host == host);
    CHECK(transport.Poll() == tcp::PollResult::Connecting);
    fake.resolve_result = tcp::ResolveResult::Resolved;
    CHECK(transport.Poll() == tcp::PollResult::Connecting);
    CHECK(fake.connect_address.data[2] == 192);
    CHECK(fake.connect_address.data[3] == 0);
    CHECK(fake.connect_address.data[4] == 2);
    CHECK(fake.connect_address.data[5] == 4);
    CHECK(fake.connect_address.data[0] == (47810 >> 8));
    CHECK(fake.socket_calls == 1);
    fake.poll_ready = 1;
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(std::string(fake.sent.begin(), fake.sent.end()) == "HELLO 1 test\n");
    const auto resolutions = fake.resolve_calls;
    CHECK(transport.Poll() == tcp::PollResult::Connected);
    CHECK(fake.resolve_calls == resolutions);
    fake.resolve_result = tcp::ResolveResult::Pending;
    CHECK(transport.Start(endpoint) == tcp::StartResult::Connecting);
    CHECK(transport.Poll() == tcp::PollResult::Connecting);
    transport.Close();
    CHECK(fake.cancelled_request == 42);
    CHECK(transport.PendingSendBytes() == 0);
    CHECK(transport.Poll() == tcp::PollResult::Idle);
    CHECK(transport.Start({0xc0000204, 47810}) == tcp::StartResult::Connecting);
    CHECK(fake.resolve_calls == resolutions + 1);
    return 0;
}

namespace dns {
void (*entry)(void*){};
void* argument{};
unsigned queries{}, frees{}, destroys{}, starts{}, creates{};
bool joinable{}, create_fails{}, query_fails{}, no_ipv4{};
tcp::SockAddr address = tcp::MakeIpv4SockAddr({0xc0000209, 0});
tcp::AddrInfo result{};
tcp::AddrInfo skipped{};
int Get(const char* host, const char* service, const tcp::AddrInfo* hints,
        tcp::AddrInfo** out) {
    ++queries;
    if (std::string_view(host) != "relay.example.test" || service ||
        hints->family != tcp::kAddressFamilyIpv4 ||
        hints->socket_type != tcp::kSocketStream ||
        hints->protocol != tcp::kIpProtocolTcp)
        return 123;
    result = {};
    result.family = no_ipv4 ? 28 : tcp::kAddressFamilyIpv4;
    result.socket_type = tcp::kSocketStream;
    result.address_length = sizeof(address);
    result.address = &address;
    skipped = {};
    skipped.family = 28;
    skipped.next = &result;
    *out = &skipped;
    return query_fails ? 8 : 0;
}
void Free(tcp::AddrInfo* value) { if (value == &skipped) ++frees; }
std::uint32_t Create(void*, void (*fn)(void*), void* arg,
                     void* stack, std::size_t size, int, int) {
    ++creates;
    if (!stack || size < 65536 || reinterpret_cast<std::uintptr_t>(stack) % 4096)
        return 1;
    entry = fn;
    argument = arg;
    joinable = false;
    return create_fails ? 1 : 0;
}
void Start(void*) { ++starts; }
bool TryWait(void*) { return joinable; }
void Destroy(void*) { ++destroys; }
std::uintptr_t Lookup(void*, const char* name) {
    if (!std::strcmp(name, tcp::kSymbolGetAddrInfo))
        return reinterpret_cast<std::uintptr_t>(&Get);
    if (!std::strcmp(name, tcp::kSymbolFreeAddrInfo))
        return reinterpret_cast<std::uintptr_t>(&Free);
    if (!std::strcmp(name, tcp::kSymbolCreateThread))
        return reinterpret_cast<std::uintptr_t>(&Create);
    if (!std::strcmp(name, tcp::kSymbolStartThread))
        return reinterpret_cast<std::uintptr_t>(&Start);
    if (!std::strcmp(name, tcp::kSymbolTryWaitThread))
        return reinterpret_cast<std::uintptr_t>(&TryWait);
    if (!std::strcmp(name, tcp::kSymbolDestroyThread))
        return reinterpret_cast<std::uintptr_t>(&Destroy);
    return 1; // The socket functions are resolved but never called in this test.
}
void Finish() { entry(argument); joinable = true; }
} // namespace dns

static int NativeDnsWorker() {
    static_assert(sizeof(tcp::AddrInfo) == 48);
    static_assert(offsetof(tcp::AddrInfo, address) == 24);
    static_assert(offsetof(tcp::AddrInfo, canonical_name) == 32);
    static_assert(offsetof(tcp::AddrInfo, next) == 40);
    CHECK(std::string_view(tcp::kSymbolGetAddrInfo) ==
          "_ZN2nn6socket11GetAddrInfoEPKcS2_PKNS0_8AddrInfoEPPS3_");
    CHECK(std::string_view(tcp::kSymbolFreeAddrInfo) ==
          "_ZN2nn6socket12FreeAddrInfoEPNS0_8AddrInfoE");
    tcp::SwitchSocketBackend backend;
    CHECK(backend.Resolve({nullptr, &dns::Lookup}));
    std::uint64_t request{}, other{};
    std::uint32_t address{};
    constexpr auto pending = tcp::ResolveResult::Pending;
    CHECK(backend.ResolveHostname("relay.example.test", request, address) == pending);
    CHECK(request != 0 && dns::creates == 1 && dns::starts == 1);
    CHECK(dns::queries == 0); // DNS is never called by Start/Poll on the game thread.
    CHECK(backend.ResolveHostname("other.example.test", other, address) == pending);
    CHECK(other == 0 && dns::creates == 1);
    dns::entry(dns::argument);
    CHECK(dns::queries == 1 && dns::frees == 1);
    CHECK(backend.ResolveHostname("relay.example.test", request, address) == pending);
    CHECK(dns::destroys == 0); // Completion publication precedes thread exit.
    dns::joinable = true;
    CHECK(backend.ResolveHostname("relay.example.test", request, address) ==
          tcp::ResolveResult::Resolved);
    CHECK(address == 0xc0000209 && dns::destroys == 1 && request == 0);

    CHECK(backend.ResolveHostname("relay.example.test", request, address) == pending);
    const auto stale = request;
    backend.CancelResolve(request);
    request = 0;
    CHECK(backend.ResolveHostname("relay.example.test", other, address) == pending);
    CHECK(other == 0 && dns::creates == 2);
    dns::Finish();
    CHECK(backend.ResolveHostname("relay.example.test", other, address) == pending);
    CHECK(other != 0 && other != stale && dns::creates == 3);
    dns::Finish();
    CHECK(backend.ResolveHostname("relay.example.test", other, address) ==
          tcp::ResolveResult::Resolved);

    for (int scenario = 0; scenario < 3; ++scenario) {
        dns::query_fails = scenario == 0;
        dns::no_ipv4 = scenario == 1;
        dns::address.data[2] = scenario == 2 ? 0 : 192;
        if (scenario == 2) dns::address.data.fill(0);
        CHECK(backend.ResolveHostname("relay.example.test", request, address) == pending);
        const auto frees = dns::frees;
        dns::Finish();
        CHECK(backend.ResolveHostname("relay.example.test", request, address) ==
              tcp::ResolveResult::Failed);
        CHECK(dns::frees == frees + 1 && request == 0);
    }
    dns::create_fails = true;
    CHECK(backend.ResolveHostname("relay.example.test", request, address) ==
          tcp::ResolveResult::Failed);
    CHECK(request == 0);
    tcp::SwitchSocketBackend missing;
    CHECK(missing.ResolveHostname("relay.example.test", request, address) ==
          tcp::ResolveResult::Failed);
    return 0;
}

static int ExactNativeSymbolResolution() {
    CHECK(std::strcmp(tcp::kSymbolSocket, "_ZN2nn6socket6SocketEiii") == 0);
    CHECK(std::strcmp(tcp::kSymbolFcntl, "_ZN2nn6socket5FcntlEiiz") == 0);
    CHECK(std::strcmp(
              tcp::kSymbolSetSockOpt,
              "_ZN2nn6socket10SetSockOptEiiiPKvj") == 0);
    CHECK(std::strcmp(
              tcp::kSymbolGetLastErrno,
              "_ZN2nn6socket12GetLastErrnoEv") == 0);

    std::array<std::pair<const char*, std::uintptr_t>, 10> symbols = {{
        {tcp::kSymbolSocket, 1},
        {tcp::kSymbolFcntl, 2},
        {tcp::kSymbolConnect, 3},
        {tcp::kSymbolGetPeerName, 4},
        {tcp::kSymbolPoll, 5},
        {tcp::kSymbolSend, 6},
        {tcp::kSymbolRecv, 7},
        {tcp::kSymbolClose, 8},
        {tcp::kSymbolGetLastErrno, 9},
        {tcp::kSymbolSetSockOpt, 10},
    }};
    const tcp::SymbolResolver resolver{
        &symbols,
        [](void* context, const char* name) -> std::uintptr_t {
            const auto* table =
                static_cast<const std::array<
                    std::pair<const char*, std::uintptr_t>, 10>*>(context);
            for (const auto& entry : *table) {
                if (std::strcmp(entry.first, name) == 0)
                    return entry.second;
            }
            return 0;
        },
    };

    tcp::NativeSocketApi api;
    CHECK(tcp::ResolveNativeSocketApi(resolver, &api));
    CHECK(api.Complete());

    tcp::SymbolResolver incomplete{
        nullptr,
        [](void*, const char*) -> std::uintptr_t { return 0; },
    };
    tcp::NativeSocketApi missing;
    CHECK(!tcp::ResolveNativeSocketApi(incomplete, &missing));
    CHECK(!missing.Complete());
    return 0;
}

int main() {
    if (HostnameEndpoints() != 0) return 1;
    if (NativeDnsWorker() != 0) return 1;
    if (LayoutAndValidation() != 0)
        return 1;
    if (NonblockingConnectionStateMachine() != 0)
        return 1;
    if (StartupFailuresAndErrnoMapping() != 0)
        return 1;
    if (OutboundFramingAndBackpressure() != 0)
        return 1;
    if (OutboundFramingAcrossRingWrap() != 0)
        return 1;
    if (ImmediateSendIsBoundedAndDoesNotReceive() != 0)
        return 1;
    if (InboundFramingAcrossReads() != 0)
        return 1;
    if (ConfiguredTicketLinesKeepLegacyLimit() != 0) return 1;
    if (ProtocolErrorsAndPeerClose() != 0)
        return 1;
    if (ExactNativeSymbolResolution() != 0)
        return 1;
    return 0;
}
"""


class OnlineTcpTransportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp_dir = tempfile.TemporaryDirectory(prefix="online-tcp-")
        work = Path(cls.temp_dir.name)
        source = work / "driver.cpp"
        source.write_text(textwrap.dedent(DRIVER))
        cls.binary = work / "driver"
        result = subprocess.run(
            [
                "c++",
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-pedantic",
                "-fno-rtti",
                "-fno-exceptions",
                "-I" + str(HEADER.parent),
                str(source),
                "-o",
                str(cls.binary),
            ],
            capture_output=True,
            text=True,
        )
        if result.returncode != 0:
            raise AssertionError(result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temp_dir.cleanup()

    def test_online_tcp_transport(self):
        result = subprocess.run(
            [str(self.binary)],
            capture_output=True,
            text=True,
            timeout=3,
        )
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
