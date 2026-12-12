"""Check that a relay disconnect leaves the engine session attached."""
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "online_client.hpp"

#include <cassert>
#include <string>

namespace online = isaac::runtime::online;
namespace tcp = isaac::runtime::online_tcp;

struct Backend : tcp::SocketBackend {
    struct Stream {
        std::string incoming;
        std::string sent;
        bool blocked{};
        bool disconnected{};
    };
    std::array<Stream, 10> streams{};
    std::size_t count{};

    int Socket(int, int, int) noexcept override { return static_cast<int>(count++); }
    int Fcntl(int, int, int) noexcept override { return 0; }
    int SetSockOpt(int, int, int, const void*, std::uint32_t) noexcept override { return 0; }
    int Connect(int, const tcp::SockAddr*, std::uint32_t) noexcept override { return 0; }
    int GetPeerName(int, tcp::SockAddr*, std::uint32_t*) noexcept override { return 0; }
    std::string lateInput;
    unsigned waits{};
    int Poll(tcp::PollDescriptor* fds, std::size_t count, int timeout) noexcept override {
        if (!timeout) return 0;
        assert(timeout == 2 && count > 0);
        ++waits;
        if (lateInput.empty()) return 0;
        streams[fds[0].fd].incoming.swap(lateInput);
        fds[0].returned_events = tcp::kPollIn;
        return 1;
    }
    std::intptr_t Send(int fd, const void* bytes, std::size_t size, int) noexcept override {
        streams[fd].sent.append(static_cast<const char*>(bytes), size);
        return static_cast<std::intptr_t>(size);
    }
    std::intptr_t Recv(int fd, void* bytes, std::size_t size, int) noexcept override {
        auto& stream = streams[fd];
        if (stream.disconnected) return 0;
        if (stream.incoming.empty()) return -1;
        const auto length = std::min(size, stream.incoming.size());
        std::memcpy(bytes, stream.incoming.data(), length);
        stream.incoming.erase(0, length);
        return static_cast<std::intptr_t>(length);
    }
    int Close(int fd) noexcept override { streams[fd].disconnected = true; return 0; }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

int main() {
    using State = online::Session::State;
    Backend backend;
    online::Client client(backend);
    constexpr tcp::Endpoint endpoints[]{{1, 47810}, {2, 47810}};
    assert(client.ConnectNodes(endpoints, 2, online::Client::kClusterBuild, 0));
    backend.streams[0].incoming = "OK\n";
    client.Poll(10);
    assert(client.Room().Status().state == State::Lobby);
    client.Room().SendLobby("QUICK");
    backend.streams[0].incoming = "OK\nROOM AAAAAA 0\nRUN 7 123 2 relay_ticket\n";
    client.Poll(20);
    const auto run = client.Room().TakeRun();
    assert(run && run->Ticket() == "relay_ticket");
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run, 20));
    assert(client.Room().SubmitPad(0x42));
    backend.streams[1].incoming = "OK\n";
    client.Poll(30);
    client.Poll(40);
    assert(backend.streams[1].sent == "HELLO 1 switch-179b-input-v3\nRESUME relay_ticket\n");
    backend.streams[1].incoming = "RESUMED\n";
    client.Poll(50);
    client.Poll(60);
    assert(backend.streams[1].sent.ends_with("FRAME 7 3 0000000000000042\n"));
    backend.streams[0].incoming = "LEFT 1\n";
    backend.streams[1].incoming = "INPUT 7 3 1 0000000000000043\n";
    client.Poll(70);
    assert(client.Attached());
    assert(client.Room().Status().state == State::Playing);
    for (int i = 0; i < 3; ++i) assert(client.Room().Advance());
    assert(client.Room().CanAdvance());
    assert(client.Room().Pads()[0] == 0x42 && client.Room().Pads()[1] == 0x43);
    assert(client.Room().SubmitPad(0x44));
    assert(backend.streams[1].sent.ends_with("FRAME 7 6 0000000000000044\n"));
    client.Poll(80);
    assert(backend.streams[1].sent.ends_with("FRAME 7 6 0000000000000044\n"));

    Backend fallback;
    online::Client second(fallback);
    assert(second.ConnectNodes(endpoints, 2, online::Client::kClusterBuild, 0));
    second.Poll(1500);
    assert(fallback.streams[0].disconnected && fallback.count == 2);
    fallback.streams[1].incoming = "OK\n";
    second.Poll(1520);
    assert(second.Room().Status().state == State::Lobby);
}
'''


class ClusterClientTest(unittest.TestCase):
    def test_dns_wait_failure_and_timeout_preserve_lobby_failover(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
struct DnsBackend : Backend {
    bool pending = true;
    unsigned cancelled{};
    tcp::ResolveResult ResolveHostname(std::string_view host,
                                      std::uint64_t& request,
                                      std::uint32_t& address) noexcept override {
        request = 1;
        if (host == "missing.example.test") return tcp::ResolveResult::Failed;
        if (pending) return tcp::ResolveResult::Pending;
        address = 0xc0000204;
        request = 0;
        return tcp::ResolveResult::Resolved;
    }
    void CancelResolve(std::uint64_t request) noexcept override {
        if (request) ++cancelled;
    }
};
int main() {
    using State = online::Session::State;
    tcp::Endpoint endpoints[2]{{0, 47810}, {0, 47810}};
    std::strcpy(endpoints[0].hostname.data(), "missing.example.test");
    std::strcpy(endpoints[1].hostname.data(), "relay.example.test");
    DnsBackend backend;
    online::Client client(backend);
    assert(client.ConnectNodes(endpoints, 2, online::Client::kClusterBuild, 0));
    assert(backend.count == 0);
    client.Poll(10);
    client.Poll(20);
    assert(backend.count == 0 && backend.cancelled == 1);
    assert(client.Room().Status().state == State::Greeting);
    backend.pending = false;
    client.Poll(30);
    assert(backend.count == 1 && backend.streams[0].sent.empty());
    backend.streams[0].incoming = "OK\n";
    client.Poll(40);
    assert(client.Room().Status().state == State::Lobby);
    assert(backend.streams[0].sent == "HELLO 1 switch-179b-input-v3\n");

    endpoints[0] = endpoints[1];
    DnsBackend slow;
    online::Client timeout(slow);
    assert(timeout.ConnectNodes(endpoints, 2, online::Client::kClusterBuild, 0));
    timeout.Poll(10);
    timeout.Poll(1500);
    assert(slow.count == 0 && slow.cancelled == 1);
    timeout.Poll(1510);
    slow.pending = false;
    timeout.Poll(1520);
    slow.streams[0].incoming = "OK\n";
    timeout.Poll(1530);
    assert(timeout.Room().Status().state == State::Lobby && slow.count == 1);
    assert(slow.streams[0].sent == "HELLO 1 switch-179b-input-v3\n");
}
'''
        with tempfile.TemporaryDirectory(prefix="online-dns-client-") as tmp:
            source, binary = Path(tmp) / "client.cpp", Path(tmp) / "client"
            source.write_text(driver)
            subprocess.run([
                "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-DISAAC_RUNTIME_ONLINE_INPUT=1",
                "-I", str(ROOT / "runtime/source"),
                "-I", str(ROOT / "runtime/src"),
                str(source), "-o", str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True, timeout=3)

    def test_frame_retry_refreshes_live_routes_and_consumes_leave_ack(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
std::int64_t now{};
std::int64_t Clock() noexcept { return now; }
bool Transition(const online::Session::RosterTransition&, void*) noexcept {
    return true;
}
int main() {
    namespace input = isaac::runtime::online_engine_input;
    constexpr tcp::Endpoint endpoints[]{{1, 47810}, {2, 47810}};
    for (const unsigned count : {1u, 2u}) {
        Backend backend;
        online::Client client(backend, &Clock);
        assert(client.SetRosterTransitionPort(&Transition, nullptr));
        now = 0;
        assert(client.ConnectNodes(endpoints, count, online::Client::kTransitionBuild, now));
        backend.streams[0].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n";
        client.Poll(now = 10);
        backend.streams[0].incoming =
            "ROOM ABC123 0\nROOMCFG 0 2 0 123 0 0\n"
            "PEER 1 1\nRUN 7 123 2 relay_ticket\n";
        client.Poll(now = 20);
        const auto run = client.Room().TakeRun();
        assert(run);
        assert(input::BindEngineImage(0));
        input::SetOnlineInputLifecycleReady(true);
        assert(client.AttachRun(*run, now));
        if (count == 2) {
            backend.streams[1].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n";
            client.Poll(now = 30);
            backend.streams[1].incoming = "RESUMED\n";
            client.Poll(now = 40);
        }
        client.Poll(now = 50);
        const auto read_frame = [&](unsigned frame) {
            input::InputFrame result{};
            return input::detail::g_source(frame, &result, input::detail::g_source_context);
        };
        for (unsigned frame = 0; frame < 3; ++frame) assert(read_frame(frame));
        assert(!read_frame(3));

        // A live route receives input after a long game-thread interruption.
        // This receipt must get its current time before the next timeout poll.
        now = 13050;
        const auto live = count - 1;
        backend.streams[live].incoming = "INPUT 7 3 1 0000000000000001\n";
        assert(read_frame(3));
        client.Poll(++now);
        assert(client.Attached());
        assert(client.Room().Status().state == online::Session::State::Playing);

        if (count == 2) backend.streams[0].disconnected = true;
        backend.streams[live].incoming = "INPUT 7 4 1 0000000000000001\n";
        assert(read_frame(4));
        assert(client.RequestLeaveRun(++now));
        backend.streams[live].incoming = "OK\n";
        assert(!read_frame(5));
        assert(client.LeaveRunState(++now) == online::Client::RunLeaveState::Acknowledged);
        assert(client.Room().Status().state == online::Session::State::Playing);
        client.Close();
    }
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'frame_routes.cpp'
            binary = Path(tmp) / 'frame_routes'
            source.write_text(driver)
            subprocess.run([
                'c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-DISAAC_RUNTIME_ONLINE_INPUT=1',
                '-I', str(ROOT / 'runtime/source'),
                '-I', str(ROOT / 'runtime/src'),
                str(source), '-o', str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)

    def test_frame_rechecks_packets_arriving_after_the_regular_poll(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
isaac::runtime::online_engine_input::ControllerFrame local;
isaac::runtime::online_engine_input::ControllerFrame SampleLocal(
    isaac::runtime::online_engine_input::ControllerFrame, void*) noexcept {
    return local;
}
int main() {
    namespace input = isaac::runtime::online_engine_input;
    Backend backend;
    online::Client client(backend);
    assert(client.Connect({1, 47810}, online::Client::kClusterBuild, 0));
    backend.streams[0].incoming = "OK\n";
    client.Poll(10);
    backend.streams[0].incoming = "ROOM AAAAAA 0\nRUN 7 123 2 relay_ticket\n";
    client.Poll(20);
    const auto run = client.Room().TakeRun();
    assert(run);
    assert(input::BindEngineImage(0));
    input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run, 20));
    input::SetLocalControllerTransform(&SampleLocal, nullptr);
    const auto read_frame = [&](unsigned frame) {
        input::InputFrame result{};
        return input::detail::g_source(
            frame, &result, input::detail::g_source_context);
    };

    using Tick = input::detail::GameTick;
    auto& tick = input::detail::g_game_tick;
    auto& wire = backend.streams[0];
    tick = Tick::Update;
    local.buttons = 2;
    assert(read_frame(0));
    // A steady interpolation sample leaves room for a newer edge at Update.
    const auto first = wire.sent;
    tick = Tick::Interpolate;
    assert(read_frame(1) && wire.sent == first);
    tick = Tick::Update;
    local.buttons = 0;
    assert(read_frame(1) && wire.sent.ends_with("FRAME 7 4 0000000000000000\n"));
    // Idle pads keep their full lead, including the first tick after release.
    tick = Tick::Interpolate;
    assert(read_frame(2) && wire.sent.ends_with("FRAME 7 5 0000000000000000\n"));
    tick = Tick::Update;
    assert(read_frame(2));
    // A short tap at interpolation is retained even when released by Update.
    local.buttons = 1;
    tick = Tick::Interpolate;
    client.Poll(30);
    assert(!read_frame(3));
    assert(wire.sent.ends_with("FRAME 7 6 0000000000000001\n") && backend.waits == 0);
    const auto sent = backend.streams[0].sent;
    local.buttons = 0;
    local.left_x = 10000;
    tick = Tick::Update;
    assert(!read_frame(3));
    assert(backend.waits == 1);
    assert(!read_frame(3) && backend.waits == 1);
    assert(client.LocalController().left_x == 10000);
    assert(backend.streams[0].sent == sent);

    // No menu poll runs between this arrival and the engine readiness check.
    backend.streams[0].incoming = "INPUT 7 3 1 0000000000000001\n";
    assert(read_frame(3));
    assert(backend.streams[0].sent == sent);
    assert(client.Room().Status().current_frame == 3);
    assert(client.Room().Pads()[0] == 2);
    assert(client.Room().Status().state == online::Session::State::Playing);

    // A peer that arrives just after the regular drain can still make this tick.
    backend.lateInput = "INPUT 7 4 1 0000000000000002\n";
    assert(read_frame(4) && backend.waits == 2);
    assert(client.Room().Pads()[0] == 0 && client.Room().Pads()[1] == 2);
    // A disconnect received at this boundary must keep the world waiting.
    backend.streams[0].disconnected = true;
    assert(!read_frame(5));
    assert(client.Room().Status().state == online::Session::State::Failed);
    client.Close();
    input::SetLocalControllerTransform(nullptr, nullptr);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'frame_receive.cpp'
            binary = Path(tmp) / 'frame_receive'
            source.write_text(driver)
            subprocess.run([
                'c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-DISAAC_RUNTIME_ONLINE_INPUT=1',
                '-I', str(ROOT / 'runtime/source'),
                '-I', str(ROOT / 'runtime/src'),
                str(source), '-o', str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)

    def test_input_is_sent_without_waiting_for_the_next_game_poll(self):
        driver = DRIVER[:DRIVER.index('int main()')].replace(
            'streams[fd].sent.append',
            'if (streams[fd].blocked) return -1;\n        streams[fd].sent.append',
        ) + r'''
int main() {
    constexpr tcp::Endpoint endpoints[]{{1, 47810}};
    {
        constexpr std::size_t count = 1;
        Backend backend;
        online::Client client(backend);
        assert(client.ConnectNodes(endpoints, count, online::Client::kClusterBuild, 0));
        backend.streams[0].incoming = "OK\n";
        client.Poll(10);
        backend.streams[0].incoming = "ROOM AAAAAA 0\nRUN 7 123 2 relay_ticket\n";
        client.Poll(20);
        const auto run = client.Room().TakeRun();
        assert(run);
        for (std::size_t i = 0; i < count; ++i) backend.streams[i].sent.clear();
        assert(client.Room().SubmitPad(0x42));
        for (std::size_t i = 0; i < count; ++i)
            assert(backend.streams[i].sent == "FRAME 7 3 0000000000000042\n");
        assert(client.Room().Status().current_frame == 0);

        // A blocked nonblocking socket retains the packet for the usual poll.
        for (unsigned i = 0; i < 3; ++i) assert(client.Room().Advance());
        for (std::size_t i = 0; i < count; ++i) {
            backend.streams[i].sent.clear();
            backend.streams[i].blocked = true;
        }
        assert(client.Room().SubmitPad(0x43));
        for (std::size_t i = 0; i < count; ++i) {
            assert(backend.streams[i].sent.empty());
            backend.streams[i].blocked = false;
        }
        client.Poll(50);
        for (std::size_t i = 0; i < count; ++i)
            assert(backend.streams[i].sent == "FRAME 7 6 0000000000000043\n");
        client.Poll(60);
        for (std::size_t i = 0; i < count; ++i)
            assert(backend.streams[i].sent == "FRAME 7 6 0000000000000043\n");
    }
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'latency.cpp'
            binary = Path(tmp) / 'latency'
            source.write_text(driver)
            subprocess.run([
                'c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-DISAAC_RUNTIME_ONLINE_INPUT=1',
                '-I', str(ROOT / 'runtime/source'),
                '-I', str(ROOT / 'runtime/src'),
                str(source), '-o', str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)

    def test_reconnect_after_roster_change_does_not_replay_old_generation(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
bool Transition(const online::Session::RosterTransition&, void*) noexcept {
    return true;
}
int main() {
    Backend backend;
    online::Client client(backend);
    constexpr tcp::Endpoint endpoints[]{{1, 47810}, {2, 47810}};
    assert(client.SetRosterTransitionPort(&Transition, nullptr));
    assert(client.ConnectNodes(endpoints, 2, online::Client::kTransitionBuild, 0));
    backend.streams[0].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n";
    client.Poll(10);
    backend.streams[0].incoming =
        "ROOM AAAAAA 0\nROOMCFG 0 4 0 123 0 0\n"
        "PEER 1 1\nPEER 2 1\nPEER 3 1\nRUN 7 123 4 old_ticket\n";
    client.Poll(20);
    const auto run = client.Room().TakeRun();
    assert(run);
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run, 20));
    backend.streams[1].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\nRESUMED\n";
    client.Poll(30);
    assert(client.Room().SubmitPad(0x42));
    assert(client.Room().SendDropVote(1, true));
    client.Room().Receive("REFORM 7 8 3 3 0:0,2:1,3:2 new_ticket");
    for (unsigned i=0; i<3; ++i) assert(client.Room().Advance());
    assert(client.Room().SubmitPad(0x43));
    backend.streams[1].disconnected = true;
    client.Poll(40);
    client.Poll(3100);
    assert(backend.count == 3);
    backend.streams[2].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\nRESUMED\n";
    client.Poll(3110);
    client.Poll(3120);
    const auto& replay = backend.streams[2].sent;
    assert(replay.find("RESUME new_ticket\n") != std::string::npos);
    assert(replay.find("FRAME 8 6 ") != std::string::npos);
    assert(replay.find("FRAME 7 ") == std::string::npos);
    assert(replay.find("DROP 1 ON") == std::string::npos);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'roster.cpp'
            binary = Path(tmp) / 'roster'
            source.write_text(driver)
            subprocess.run([
                'c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-DISAAC_RUNTIME_ONLINE_INPUT=1',
                '-I', str(ROOT / 'runtime/source'),
                '-I', str(ROOT / 'runtime/src'),
                str(source), '-o', str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)

    def test_cluster_run_routes_vote_updates_to_session(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
int main() {
    using State = online::Session::State;
    Backend backend;
    online::Client client(backend);
    constexpr tcp::Endpoint endpoints[]{{1, 47810}, {2, 47810}};
    assert(client.ConnectNodes(endpoints, 2, online::Client::kConfiguredBuild, 0));
    backend.streams[0].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n";
    client.Poll(10);
    client.Room().SendLobby("QUICK");
    backend.streams[0].incoming =
        "OK\nROOM AAAAAA 0\nROOMCFG 0 4 0 123 0 0\n"
        "PEER 1 1\nPEER 2 1\nPEER 3 1\n"
        "RUN 7 123 4 relay_ticket\n";
    client.Poll(20);
    const auto run = client.Room().TakeRun();
    assert(run);
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run, 20));
    backend.streams[0].incoming = "DROPINFO 1 1 3 1\n";
    client.Poll(30);
    assert(client.Room().DropCount(1) == 1);
    assert(client.Room().DropRequired(1) == 3);
    assert(client.Room().DropVote(1, 0));
    backend.streams[0].incoming = "DROPINFO 1 0 3 0\n";
    client.Poll(40);
    assert(client.Room().DropCount(1) == 0);
    assert(!client.Room().DropVote(1, 0));
    assert(client.Room().Status().state == State::Playing && client.Attached());
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'vote.cpp'
            binary = Path(tmp) / 'vote'
            source.write_text(driver)
            subprocess.run([
                'c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-DISAAC_RUNTIME_ONLINE_INPUT=1',
                '-I', str(ROOT / 'runtime/source'),
                '-I', str(ROOT / 'runtime/src'),
                str(source), '-o', str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)

    def test_unicode_names_survive_real_client_standby_takeover(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
int main() {
    using State = online::Session::State;
    Backend backend;
    online::Client client(backend);
    constexpr tcp::Endpoint endpoints[]{{1,47810},{2,47810}};
    assert(client.ConnectNodes(endpoints,2,online::Client::kConfiguredBuild,0));
    backend.streams[0].incoming="CAPS LOBBY4\nOK\n";
    client.Poll(10);
    backend.streams[0].incoming=
        "ROOM AAAAAA 0\nROOMCFG 0 2 0 123 0 0\n"
        "MEMBER 0 0 ~e69bb2e584bf\nMEMBER 1 0 ~e4b8ade69687\n"
        "PEER 1 1\nRUN 7 123 2 relay_ticket\n";
    client.Poll(20);
    const auto run=client.Room().TakeRun(); assert(run);
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run,20));
    const std::string host=client.Room().Member(0).name.data();
    const std::string guest=client.Room().Member(1).name.data();
    assert(host=="\xe6\x9b\xb2\xe5\x84\xbf");
    assert(guest=="\xe4\xb8\xad\xe6\x96\x87");
    backend.streams[1].incoming="CAPS LOBBY4\nOK\n";
    client.Poll(30); client.Poll(40);
    assert(backend.streams[1].sent.find("RESUME relay_ticket")!=std::string::npos);
    backend.streams[0].disconnected=true;
    backend.streams[1].incoming="RESUMED\nMEMBER 0 0 LoginId\nMEMBER 1 0 Player2\n";
    client.Poll(50); client.Poll(60);
    assert(client.Attached() && client.Room().Status().state==State::Playing);
    assert(std::string(client.Room().Member(0).name.data())==host);
    assert(std::string(client.Room().Member(1).name.data())==guest);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source, binary = Path(tmp) / 'names.cpp', Path(tmp) / 'names'
            source.write_text(driver)
            subprocess.run(['c++','-std=c++20','-Wall','-Wextra','-Werror',
                            '-DISAAC_RUNTIME_ONLINE_INPUT=1',
                            '-I',str(ROOT/'runtime/source'),'-I',str(ROOT/'runtime/src'),
                            str(source),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

    def test_primary_disconnect_preserves_run_and_replays_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            driver = Path(tmp) / "client.cpp"
            binary = Path(tmp) / "client"
            driver.write_text(DRIVER)
            subprocess.run([
                "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-DISAAC_RUNTIME_ONLINE_INPUT=1",
                "-I", str(ROOT / "runtime/source"),
                "-I", str(ROOT / "runtime/src"),
                str(driver), "-o", str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)
