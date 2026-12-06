"""Optional latejoin handshake and native-boundary-only packet delivery."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_online_cluster_client import DRIVER

ROOT = Path(__file__).resolve().parents[1]
PREFIX = DRIVER[:DRIVER.index('int main()')]
HARNESS = r'''
namespace lj = isaac::runtime::online_latejoin_client;
namespace codec = isaac::runtime::online_latejoin_codec;
std::int64_t Clock() noexcept { return 100; }
bool Transition(const online::Session::RosterTransition&, void*) noexcept { return true; }
struct Native {
    unsigned begins{}, stages{}, captures{}, commits{}, clears{};
    bool rejectStage{}, fatalCommit{};
    std::vector<std::uint8_t> packet;
};
std::vector<std::uint8_t> Packet() {
    codec::Frame frame{};
    frame.flags = codec::kFlagNativeSnapshot;
    frame.payload.assign(1024, 0x41);
    std::vector<std::uint8_t> packet;
    assert(codec::Encode(frame, packet) == codec::Result::Ok);
    return packet;
}
bool Begin(const lj::Request&, void* ctx) noexcept {
    ++static_cast<Native*>(ctx)->begins; return true;
}
bool Stage(const std::uint8_t*, std::size_t, void* ctx) noexcept {
    auto& n = *static_cast<Native*>(ctx); ++n.stages; return !n.rejectStage;
}
lj::BoundaryResult Capture(const lj::Boundary&, std::vector<std::uint8_t>& packet, void* ctx) noexcept {
    auto& n = *static_cast<Native*>(ctx); ++n.captures; packet = Packet();
    return lj::BoundaryResult::Complete;
}
lj::BoundaryResult Commit(const lj::Boundary&, void* ctx) noexcept {
    auto& n = *static_cast<Native*>(ctx); ++n.commits;
    return n.fatalCommit ? lj::BoundaryResult::Fatal : lj::BoundaryResult::Complete;
}
void Clear(void* ctx) noexcept { ++static_cast<Native*>(ctx)->clears; }
lj::Port Port(Native& n) { return {Begin, Stage, Capture, Commit, Clear, &n}; }
void Connect(online::Client& client, Backend& backend, std::string_view build = online::Client::kTransitionBuild) {
    assert(client.SetRosterTransitionPort(Transition, nullptr));
    assert(client.Connect({1,47810}, build, 0));
    backend.streams[backend.count-1].incoming = "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n";
    client.Poll(10);
    assert(client.Room().Status().state == online::Session::State::Lobby);
}
void Negotiate(online::Client& client, Backend& backend) {
    if (!client.Room().NicknameCapabilityKnown()) {
        assert(client.Room().RequestNicknameCapability());
        backend.streams[backend.count-1].incoming="NICKCAPS 1\n";client.Poll(11);
    }
    assert(client.RequestLateJoinCapability());
    client.Poll(11);
    assert(backend.streams[backend.count-1].sent.ends_with("IJOINCAPS\n"));
    backend.streams[backend.count-1].incoming = "CAPS LATEJOIN1\n";
    client.Poll(12);
    assert(client.LateJoinAvailable());
}
void Room(online::Client& client, Backend& backend) {
    backend.streams[backend.count-1].incoming = "ROOM ABC123 0\n";
    client.Poll(13);
    assert(client.Room().Status().state == online::Session::State::Room);
}
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::string mode = argv[1];
    Backend backend;
    online::Client client(backend, Clock);
    Native native;
    assert(client.SetLateJoinPort(Port(native)));
    Connect(client, backend);
    if (mode != "legacy" && mode != "nickname" && mode != "daily") {
        assert(!client.RequestLateJoinCapability());
        assert(client.Room().RequestNicknameCapability());
        backend.streams[0].incoming="NICKCAPS 1\n";client.Poll(11);
    }
    if (mode == "legacy") {
        assert(backend.streams[0].sent.find("IJOINCAPS") == std::string::npos);
        backend.streams[0].incoming = "CAPS LATEJOIN1\n";
        client.Poll(11);
        assert(!client.LateJoinAvailable());
        assert(client.Room().Config().input_cadence_hz == 30);
        Room(client, backend);
        assert(!client.BeginLateJoin({1,7,100,true,123,2}));
        auto packet = Packet();
        assert(!client.StageLateJoinPacket(1,packet.data(),packet.size()));
        assert(native.begins == 0 && native.stages == 0);
    } else if (mode == "capability") {
        assert(client.RequestLateJoinCapability());
        assert(client.RequestLateJoinCapability());
        client.Poll(11);
        const auto first = backend.streams[0].sent.find("IJOINCAPS\n");
        assert(first != std::string::npos);
        assert(backend.streams[0].sent.find("IJOINCAPS\n",first+1)==std::string::npos);
        for (const auto malformed : {"CAPS LATEJOIN1 \n", "CAPS  LATEJOIN1\n", "CAPS LATEJOIN10\n"}) {
            backend.streams[0].incoming = malformed; client.Poll(12);
            assert(!client.LateJoinAvailable());
        }
        backend.streams[0].incoming = "CAPS LATEJOIN1\n"; client.Poll(13);
        assert(client.LateJoinAvailable());
        client.Close();
        assert(!client.LateJoinAvailable());
    } else if (mode == "malformed_close") {
        assert(client.RequestLateJoinCapability()); client.Poll(11);
        backend.streams[0].incoming="CAPS LATEJOIN1 extra\n"; client.Poll(12);
        assert(!client.LateJoinAvailable());
        assert(client.Room().LateJoinCapabilityRequested());
        client.Close();
        assert(!client.Room().LateJoinCapabilityRequested());
        assert(native.begins==0 && native.stages==0 && native.commits==0);
    } else if (mode == "fallback") {
        client.Close();
        constexpr tcp::Endpoint endpoints[]{{1,47810},{2,47810}};
        assert(client.ConnectNodes(endpoints,2,online::Client::kTransitionBuild,0));
        const auto cleared=native.clears;
        client.Poll(1500);
        assert(native.clears>cleared);
        assert(!client.LateJoinAvailable());
        assert(client.LateJoinState()==lj::State::Idle);
        backend.streams[backend.count-1].incoming="CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n";
        client.Poll(1520);
        assert(client.Room().Status().state==online::Session::State::Lobby);
    } else if (mode == "unsupported") {
        assert(client.RequestLateJoinCapability()); client.Poll(11);
        backend.streams[0].incoming = "ERR BAD_REQUEST\n"; client.Poll(12);
        assert(!client.LateJoinAvailable());
        assert(client.Room().Status().state == online::Session::State::Lobby);
        assert(client.Room().Status().error.empty());
        assert(!client.RequestLateJoinCapability()); // one probe per connection
        assert(client.Room().Config().input_cadence_hz == 30);
        Room(client, backend);
    } else if (mode == "nickname_after") {
        assert(client.RequestLateJoinCapability());
        assert(client.Room().RequestNicknameCapability()); // cached, no second probe
        backend.streams[0].incoming="ERR BAD_REQUEST\n"; client.Poll(12);
        assert(!client.Room().LateJoinCapabilityRequested());
        assert(!client.LateJoinAvailable());
        assert(client.Room().RequestNicknameCapability());
    } else if (mode == "nickname") {
        assert(client.Room().RequestNicknameCapability());
        assert(!client.RequestLateJoinCapability());
        backend.streams[0].incoming="ERR BAD_REQUEST\n"; client.Poll(11);
        assert(client.Room().NicknameCapabilityKnown());
        assert(client.RequestLateJoinCapability());
        assert(!client.Room().RequestNicknameCapability() || client.Room().NicknameCapabilityKnown());
        backend.streams[0].incoming="ERR BAD_REQUEST\n"; client.Poll(12);
        assert(!client.LateJoinAvailable());
        assert(!client.Room().LateJoinCapabilityRequested());
        assert(client.Room().Status().state == online::Session::State::Lobby);
    } else if (mode == "crossroom") {
        Negotiate(client,backend); Room(client,backend);
        assert(client.BeginLateJoin({9,7,100,true,123,2}));
        auto packet=Packet();
        backend.streams[0].incoming="ROOM XYZ123 0\n"; client.Poll(14);
        assert(!client.StageLateJoinPacket(9,packet.data(),packet.size()));
        assert(native.stages==0 && native.commits==0);
    } else if (mode == "leaving") {
        Negotiate(client,backend); Room(client,backend);
        assert(client.BeginLateJoin({9,7,100,true,123,2}));
        auto packet=Packet();
        assert(client.StageLateJoinPacket(9,packet.data(),packet.size()));
        assert(client.Room().SendLobby("LEAVE"));
        assert(!client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::GameUpdate}));
        assert(native.commits==0);
    } else if (mode == "guest" || mode == "corrupt" || mode == "fatal") {
        Negotiate(client, backend); Room(client, backend);
        const lj::Request request{9,7,100,true,123,2};
        assert(client.BeginLateJoin(request));
        assert(!client.BeginLateJoin(request));
        assert(native.begins == 1);
        auto packet = Packet();
        assert(!client.StageLateJoinPacket(8,packet.data(),packet.size()));
        assert(!client.StageLateJoinPacket(9,nullptr,packet.size()));
        assert(!client.StageLateJoinPacket(9,packet.data(),codec::kMaxWireBytes+1));
        if (mode == "corrupt") {
            packet.back() ^= 1;
            assert(!client.StageLateJoinPacket(9,packet.data(),packet.size()));
            assert(native.stages == 0 && native.commits == 0);
            packet.back() ^= 1;
            native.rejectStage = true;
            assert(!client.StageLateJoinPacket(9,packet.data(),packet.size()));
            assert(native.stages == 1 && native.commits == 0);
            return 0;
        }
        assert(client.StageLateJoinPacket(9,packet.data(),packet.size()));
        assert(!client.StageLateJoinPacket(9,packet.data(),packet.size()));
        assert(native.stages == 1 && native.commits == 0);
        assert(!client.SetLateJoinPort(Port(native)));
        client.Poll(14);
        assert(native.commits == 0 && !client.Attached());
        assert(!client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::NativeTransitionComplete}));
        assert(!client.VisitLateJoinBoundary({8,100,lj::BoundaryOrigin::GameUpdate}));
        assert(!client.VisitLateJoinBoundary({7,101,lj::BoundaryOrigin::GameUpdate}));
        assert(native.commits == 0);
        native.fatalCommit = mode == "fatal";
        const bool committed = client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::GameUpdate});
        assert(committed == !native.fatalCommit && native.commits == 1);
        assert(!client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::GameUpdate}));
        assert(native.commits == 1 && !client.Attached()); // no new run was started
        if (native.fatalCommit) assert(client.Room().Status().state==online::Session::State::Failed);
    } else if (mode == "host") {
        Negotiate(client, backend); Room(client, backend);
        backend.streams[0].incoming = "PEER 1 1\nRUN 7 123 2 relay_ticket\n";
        client.Poll(20);
        const auto run=client.Room().TakeRun(); assert(run);
        assert(isaac::runtime::online_engine_input::BindEngineImage(0));
        isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
        assert(client.AttachRun(*run,20));
        assert(client.BeginLateJoin({9,7,100,false,123,2}));
        assert(client.TakeLateJoinHostPacket().empty());
        assert(!client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::GameUpdate}));
        assert(!client.VisitLateJoinBoundary({8,100,lj::BoundaryOrigin::NativeTransitionComplete}));
        assert(native.captures == 0);
        assert(client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::NativeTransitionComplete}));
        assert(native.captures == 1);
        assert(client.TakeLateJoinHostPacket() == Packet());
        assert(client.TakeLateJoinHostPacket().empty());
        assert(!client.VisitLateJoinBoundary({7,100,lj::BoundaryOrigin::NativeTransitionComplete}));
        assert(native.captures == 1);
        assert(client.RequestLeaveRun(21));
        assert(client.LateJoinState()==lj::State::Idle);
        assert(!client.LateJoinAvailable());
        client.Close();
    } else if (mode == "reset") {
        Negotiate(client, backend); Room(client, backend);
        assert(client.BeginLateJoin({9,7,100,true,123,2}));
        client.Close();
        assert(native.clears > 0);
        Connect(client,backend);
        auto packet = Packet();
        assert(!client.StageLateJoinPacket(9,packet.data(),packet.size()));
        assert(!client.LateJoinAvailable());
    } else if (mode == "daily") {
        client.Close();
        Connect(client,backend,online::Client::kTransitionDailyBuild);
        assert(!client.RequestLateJoinCapability());
        assert(backend.streams[backend.count-1].sent.find("IJOINCAPS")==std::string::npos);
    } else assert(false);
}
'''


class OnlineLateJoinClientTests(unittest.TestCase):
    def test_optional_capability_and_boundary_delivery(self):
        with tempfile.TemporaryDirectory(prefix="latejoin-client-") as temp:
            source, binary = Path(temp) / "test.cpp", Path(temp) / "test"
            source.write_text(PREFIX + HARNESS)
            build = subprocess.run([
                "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-fno-exceptions", "-fno-rtti", "-DISAAC_RUNTIME_ONLINE_INPUT=1",
                f"-I{ROOT / 'runtime/source'}", f"-I{ROOT / 'runtime/src'}",
                str(source), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            for case in ("legacy", "capability", "malformed_close", "fallback", "unsupported", "nickname", "nickname_after", "crossroom", "leaving", "guest", "corrupt", "fatal", "host", "reset", "daily"):
                with self.subTest(case=case):
                    ran = subprocess.run([str(binary), case], capture_output=True, text=True)
                    self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
