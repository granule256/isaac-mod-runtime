"""Bounded explicit LEAVE for v5 runs."""

from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "online_client.hpp"

#include <cassert>
#include <cstring>
#include <string>

namespace online = isaac::runtime::online;
namespace tcp = isaac::runtime::online_tcp;

struct Backend : tcp::SocketBackend {
    std::string incoming;
    std::string sent;
    std::size_t send_chunk_limit{4096};
    bool pause_after_next_send{};
    bool paused{};
    int close_calls{};

    int Socket(int, int, int) noexcept override { return 0; }
    int Fcntl(int, int, int) noexcept override { return 0; }
    int SetSockOpt(int, int, int, const void*, std::uint32_t) noexcept override { return 0; }
    int Connect(int, const tcp::SockAddr*, std::uint32_t) noexcept override { return 0; }
    int GetPeerName(int, tcp::SockAddr*, std::uint32_t*) noexcept override { return 0; }
    int Poll(tcp::PollDescriptor*, std::size_t, int) noexcept override { return 0; }
    std::intptr_t Send(int, const void* bytes, std::size_t size, int) noexcept override {
        if (paused) {
            paused = false;
            return -1;
        }
        const auto count = std::min(size, send_chunk_limit);
        sent.append(static_cast<const char*>(bytes), count);
        if (pause_after_next_send) {
            pause_after_next_send = false;
            paused = true;
        }
        return static_cast<std::intptr_t>(count);
    }
    std::intptr_t Recv(int, void* bytes, std::size_t size, int) noexcept override {
        if (incoming.empty()) return -1;
        const auto count = std::min(size, incoming.size());
        std::memcpy(bytes, incoming.data(), count);
        incoming.erase(0, count);
        return static_cast<std::intptr_t>(count);
    }
    int Close(int) noexcept override {
        ++close_calls;
        return 0;
    }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

struct ClusterBackend : tcp::SocketBackend {
    struct Stream {
        std::string incoming;
        std::string sent;
        int close_calls{};
    };
    std::array<Stream, 8> streams{};
    std::size_t count{};

    int Socket(int, int, int) noexcept override {
        return static_cast<int>(count++);
    }
    int Fcntl(int, int, int) noexcept override { return 0; }
    int SetSockOpt(int, int, int, const void*, std::uint32_t) noexcept override { return 0; }
    int Connect(int, const tcp::SockAddr*, std::uint32_t) noexcept override { return 0; }
    int GetPeerName(int, tcp::SockAddr*, std::uint32_t*) noexcept override { return 0; }
    int Poll(tcp::PollDescriptor*, std::size_t, int) noexcept override { return 0; }
    std::intptr_t Send(int fd, const void* bytes, std::size_t size, int) noexcept override {
        streams[fd].sent.append(static_cast<const char*>(bytes), size);
        return static_cast<std::intptr_t>(size);
    }
    std::intptr_t Recv(int fd, void* bytes, std::size_t size, int) noexcept override {
        auto& incoming = streams[fd].incoming;
        if (incoming.empty()) return -1;
        const auto count = std::min(size, incoming.size());
        std::memcpy(bytes, incoming.data(), count);
        incoming.erase(0, count);
        return static_cast<std::intptr_t>(count);
    }
    int Close(int fd) noexcept override {
        ++streams[fd].close_calls;
        return 0;
    }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

bool Transition(const online::Session::RosterTransition&, void*) noexcept {
    return true;
}

void EnterPlaying(online::Client& client, Backend& backend) {
    client.Poll(0);
    backend.incoming =
        "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n"
        "ROOM ABC123 0\nROOMCFG 0 2 0 123 0 0\n"
        "PEER 1 1\nRUN 1 123 2 ticket\n";
    client.Poll(1);
    const auto run = client.Room().TakeRun();
    assert(run);
    assert(client.AttachRun(*run, 1));
}

int main() {
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    constexpr tcp::Endpoint endpoint{1, 47810};

    {
        Backend backend;
        online::Client client(backend);
        assert(client.SetRosterTransitionPort(&Transition, nullptr));
        assert(client.Connect(endpoint, online::Client::kTransitionBuild, 0));
        EnterPlaying(client, backend);
        backend.sent.clear();
        backend.send_chunk_limit = 2;
        backend.pause_after_next_send = true;

        assert(client.RequestLeaveRun(10));
        assert(client.LeaveRunState(10) ==
               online::Client::RunLeaveState::Sending);
        client.Poll(11);
        assert(backend.sent == "LE");
        assert(client.LeaveRunState(11) ==
               online::Client::RunLeaveState::Sending);
        assert(backend.close_calls == 0);

        client.Poll(12);
        assert(backend.sent == "LEAVE\n");
        assert(client.LeaveRunState(12) ==
               online::Client::RunLeaveState::Sending);
        backend.incoming = "OK\n";
        client.Poll(13);
        assert(client.LeaveRunState(13) ==
               online::Client::RunLeaveState::Acknowledged);
        assert(backend.close_calls == 0);
        client.Close();
        assert(backend.close_calls == 1);
    }

    {
        ClusterBackend backend;
        online::Client client(backend);
        assert(client.SetRosterTransitionPort(&Transition, nullptr));
        constexpr tcp::Endpoint endpoints[]{{1, 47810}, {2, 47810}};
        assert(client.ConnectNodes(
            endpoints, 2, online::Client::kTransitionBuild, 0));
        client.Poll(0);
        backend.streams[0].incoming =
            "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n"
            "ROOM ABC123 0\nROOMCFG 0 2 0 123 0 0\n"
            "PEER 1 1\nRUN 1 123 2 ticket\n";
        client.Poll(1);
        const auto run = client.Room().TakeRun();
        assert(run);
        assert(client.AttachRun(*run, 1));
        backend.streams[1].incoming =
            "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\nRESUMED\n";
        client.Poll(2);
        client.Poll(3);
        backend.streams[0].sent.clear();
        backend.streams[1].sent.clear();

        assert(client.RequestLeaveRun(10));
        client.Poll(11);
        assert(backend.streams[0].sent == "LEAVE\n");
        assert(backend.streams[1].sent == "LEAVE\n");
        backend.streams[0].incoming = "OK\n";
        backend.streams[1].incoming = "OK\n";
        client.Poll(12);
        assert(client.LeaveRunState(12) ==
               online::Client::RunLeaveState::Acknowledged);
        assert(backend.streams[0].close_calls == 0);
        assert(backend.streams[1].close_calls == 0);
    }

    {
        Backend backend;
        online::Client client(backend);
        assert(client.Connect(
            endpoint, online::Client::kConfiguredBuild, 0));
        EnterPlaying(client, backend);
        backend.sent.clear();
        assert(!client.RequestLeaveRun(20));
        assert(client.LeaveRunState(20) ==
               online::Client::RunLeaveState::Idle);
        client.Poll(21);
        assert(backend.sent.find("LEAVE") == std::string::npos);
    }

    {
        Backend backend;
        online::Client client(backend);
        assert(client.SetRosterTransitionPort(&Transition, nullptr));
        assert(client.Connect(endpoint, online::Client::kTransitionBuild, 0));
        EnterPlaying(client, backend);
        backend.sent.clear();
        assert(client.RequestLeaveRun(100));
        client.Poll(101);
        assert(backend.sent == "LEAVE\n");
        assert(client.LeaveRunState(2099) ==
               online::Client::RunLeaveState::Sending);
        assert(client.LeaveRunState(2100) ==
               online::Client::RunLeaveState::TimedOut);
        client.Close();
    }
    return 0;
}
'''


class RunLeaveClientTest(unittest.TestCase):
    def test_v5_partial_send_waits_for_ack_and_v4_keeps_whole_run(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "run-leave.cpp"
            binary = Path(temp) / "run-leave"
            source.write_text(DRIVER)
            subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fno-rtti",
                    "-fno-exceptions",
                    "-DISAAC_RUNTIME_ONLINE_INPUT=1",
                    "-I",
                    str(ROOT / "runtime/source"),
                    "-I",
                    str(ROOT / "runtime/src"),
                    str(source),
                    "-o",
                    str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
