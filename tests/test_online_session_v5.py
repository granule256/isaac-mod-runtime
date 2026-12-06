"""V5 roster transition behavior at the frame-sync boundary."""

from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "online_session.hpp"

#include <cassert>
#include <string>
#include <vector>

using isaac::runtime::online::Session;

bool Send(void* out, std::string_view line) noexcept {
    static_cast<std::vector<std::string>*>(out)->emplace_back(line);
    return true;
}

struct TransitionState {
    unsigned calls{};
    Session::RosterTransition last{};
};

bool AcceptTransition(const Session::RosterTransition& transition,
                      void* context) noexcept {
    auto& state = *static_cast<TransitionState*>(context);
    ++state.calls;
    state.last = transition;
    return true;
}

bool RejectTransition(const Session::RosterTransition&, void*) noexcept {
    return false;
}

struct CadenceState {
    unsigned calls{};
    bool enabled{};
    bool accept{true};
};

CadenceState g_cadence;
unsigned g_replacementCadenceCalls;

bool Cadence(bool enabled) noexcept {
    ++g_cadence.calls;
    g_cadence.enabled = enabled;
    return g_cadence.accept;
}

bool ReplacementCadence(bool) noexcept {
    ++g_replacementCadenceCalls;
    return true;
}

static void HandshakeV5(Session& session) {
    assert(session.Handshake("switch-179b-input-v5"));
    session.Receive("CAPS LOBBY4");
    session.Receive("CAPS RUNLEAVE5");
    session.Receive("OK");
    assert(session.RosterTransitionAvailable());
}

int main() {
    {
        std::vector<std::string> missingCapsSent;
        Session missing(&Send, &missingCapsSent);
        assert(missing.SetRosterTransitionHandler(&AcceptTransition, nullptr));
        assert(missing.Handshake("switch-179b-input-v5"));
        missing.Receive("OK");
        assert(missing.Status().state == Session::State::Failed);
        assert(missing.LastError() == "V5_CAPS_REQUIRED");
    }
    {
        std::vector<std::string> partialCapsSent;
        Session partial(&Send, &partialCapsSent);
        assert(partial.SetRosterTransitionHandler(&AcceptTransition, nullptr));
        assert(partial.Handshake("switch-179b-input-v5"));
        partial.Receive("CAPS LOBBY4");
        partial.Receive("OK");
        assert(partial.Status().state == Session::State::Failed);
        assert(partial.LastError() == "V5_CAPS_REQUIRED");
    }
    {
        std::vector<std::string> droppedSent;
        Session dropped(&Send, &droppedSent);
        assert(dropped.SetRosterTransitionHandler(
            &AcceptTransition, nullptr));
        HandshakeV5(dropped);
        dropped.Receive("ROOM ABC123 0");
        dropped.Receive("ROOMCFG 0 2 0 123 0 0");
        dropped.Receive("PEER 1 1");
        dropped.Receive("RUN 1 123 2 ticket");
        assert(dropped.TakeRun());
        dropped.Receive("LEFT 1");
        assert(dropped.Status().state == Session::State::Failed);
        assert(dropped.LastError() == "PEER_LEFT");
    }
    {
        std::vector<std::string> sent;
        g_cadence = {};
        Session session(&Send, &sent);
        assert(session.SetRosterTransitionHandler(
            &AcceptTransition, nullptr));
        assert(session.SetInputCadenceHandler(&Cadence));
        assert(session.Handshake("switch-179b-input-v6"));
        assert(sent.back() == "HELLO 1 switch-179b-input-v6");
        session.Receive("CAPS LOBBY4");
        session.Receive("CAPS RUNLEAVE5");
        session.Receive("CAPS INPUT60");
        session.Receive("OK");
        assert(session.InputCadence60Protocol());
        session.Receive("ROOM ABC123 0");
        session.Receive("ROOMCFG 0 2 0 123 0 0");
        session.Receive("ROOMCADENCE 60");
        session.Receive("ROOMDELAY 3");
        session.Receive("PEER 1 1");
        session.Receive("RUN 1 123 2 ticket");
        auto run = session.TakeRun();
        assert(run && run->config.input_cadence_hz == 60);
        assert(g_cadence.calls == 1 && g_cadence.enabled);

        // Starting a run prepares the roster again. Reinstalling the same
        // callback is idempotent and must not deactivate the active 60 Hz port.
        assert(session.SetInputCadenceHandler(&Cadence));
        assert(g_cadence.calls == 1 && g_cadence.enabled);

        // A different callback cannot replace an active cadence port.
        g_replacementCadenceCalls = 0;
        assert(!session.SetInputCadenceHandler(&ReplacementCadence));
        assert(g_replacementCadenceCalls == 0);
        assert(g_cadence.calls == 1 && g_cadence.enabled);

        session.Receive("ERR ROOM_CLOSED");
        assert(session.Status().state == Session::State::Failed);
        assert(g_cadence.calls == 2 && !g_cadence.enabled);
    }
    {
        std::vector<std::string> sent;
        g_cadence = {};
        Session session(&Send, &sent);
        assert(session.SetRosterTransitionHandler(
            &AcceptTransition, nullptr));
        assert(session.SetInputCadenceHandler(&Cadence));
        assert(session.Handshake("switch-179b-input-v6"));
        session.Receive("CAPS LOBBY4");
        session.Receive("CAPS RUNLEAVE5");
        session.Receive("OK");
        assert(session.Status().state == Session::State::Failed);
        assert(session.LastError() == "INPUT60_CAP_REQUIRED");
    }
    {
        std::vector<std::string> sent;
        g_cadence = {};
        g_cadence.accept = false;
        Session session(&Send, &sent);
        assert(session.SetRosterTransitionHandler(
            &AcceptTransition, nullptr));
        assert(session.SetInputCadenceHandler(&Cadence));
        assert(session.Handshake("switch-179b-input-v6"));
        session.Receive("CAPS LOBBY4");
        session.Receive("CAPS RUNLEAVE5");
        session.Receive("CAPS INPUT60");
        session.Receive("OK");
        session.Receive("ROOM ABC123 0");
        session.Receive("ROOMCFG 0 2 0 123 0 0");
        session.Receive("ROOMCADENCE 60");
        session.Receive("ROOMDELAY 3");
        session.Receive("PEER 1 1");
        session.Receive("RUN 1 123 2 ticket");
        assert(session.Status().state == Session::State::Failed);
        assert(session.LastError() == "INPUT_CADENCE_START");
        assert(g_cadence.calls == 1 && g_cadence.enabled);
    }

    std::vector<std::string> sent;
    TransitionState state;
    Session session(&Send, &sent);
    assert(session.SetRosterTransitionHandler(&AcceptTransition, &state));
    HandshakeV5(session);
    session.Receive("ROOM ABC123 2");
    session.Receive("ROOMCFG 0 4 0 123 0 0");
    session.Receive("PEER 0 1");
    session.Receive("PEER 1 1");
    session.Receive("RUN 1 123 3 ticket-v5");
    auto run = session.TakeRun();
    assert(run && run->generation == 1);

    // The first delay-sized window is neutral and does not require remote pads.
    assert(session.CanAdvance());
    assert(session.Advance());
    assert(session.CurrentFrame() == 1);

    session.Receive(
        "REFORM 1 2 3 2 0:0,2:1 replacement-ticket");
    assert(state.calls == 0);

    // New-generation future inputs are buffered before the boundary is reached.
    session.Receive("INPUT 2 6 0 0000000000000010");
    session.Receive("INPUT 2 6 1 0000000000000020");
    assert(session.Advance());
    assert(session.Advance());
    assert(session.CurrentFrame() == 3);
    assert(state.calls == 1);
    const auto& transition = state.last;
    assert(transition.old_generation == 1);
    assert(transition.new_generation == 2);
    assert(transition.effective_frame == 3);
    assert(transition.player_count == 2);
    assert(transition.local_slot == 1);
    assert(transition.old_to_new[0] == 0);
    assert(transition.old_to_new[1] == 0xff);
    assert(transition.old_to_new[2] == 1);
    assert(
        std::string(transition.relay_ticket.data()) ==
        "replacement-ticket");
    session.Receive(
        "REFORM 1 2 3 2 0:0,2:1 replacement-ticket");
    assert(state.calls == 1);
    assert(session.Status().state == Session::State::Playing);

    assert(session.CanAdvance());
    assert(session.Advance());
    assert(session.Advance());
    assert(session.Advance());
    assert(session.CurrentFrame() == 6);
    assert(session.CanAdvance());
    const auto pads = session.Pads();
    assert(pads[0] == 0x10 && pads[1] == 0x20);

    session.Receive(
        "REFORM 1 2 3 2 0:1,2:0 conflicting-ticket");
    assert(session.Status().state == Session::State::Failed);
    assert(session.LastError() == "MALFORMED_REFORM");

    // A callback failure is a deterministic run failure.
    std::vector<std::string> rejectedSent;
    TransitionState rejectedState;
    Session rejected(&Send, &rejectedSent);
    assert(rejected.SetRosterTransitionHandler(&RejectTransition, &rejectedState));
    HandshakeV5(rejected);
    rejected.Receive("ROOM ABC123 0");
    rejected.Receive("ROOMCFG 0 2 0 123 0 0");
    rejected.Receive("PEER 1 0");
    rejected.Receive("RUN 3 123 2 ticket");
    assert(rejected.TakeRun());
    for (unsigned frame = 0; frame < 3; ++frame) {
        assert(rejected.CanAdvance());
        assert(rejected.Advance());
    }
    rejected.Receive("REFORM 3 4 3 1 0:0 replacement");
    assert(rejected.Status().state == Session::State::Failed);
    assert(rejected.LastError() == "ROSTER_TRANSITION_FAILED");
}
'''

CLIENT_DRIVER = r'''
#include "online_client.hpp"

#include <cassert>
#include <cstring>
#include <string>

namespace online = isaac::runtime::online;
namespace tcp = isaac::runtime::online_tcp;
namespace online_engine_input =
    isaac::runtime::online_engine_input;

struct Backend : tcp::SocketBackend {
    struct Stream {
        std::string sent;
    };
    Stream stream;
    int Socket(int, int, int) noexcept override { return 0; }
    int Fcntl(int, int, int) noexcept override { return 0; }
    int SetSockOpt(int, int, int, const void*, std::uint32_t) noexcept override { return 0; }
    int Connect(int, const tcp::SockAddr*, std::uint32_t) noexcept override { return 0; }
    int GetPeerName(int, tcp::SockAddr*, std::uint32_t*) noexcept override { return 0; }
    int Poll(tcp::PollDescriptor*, std::size_t, int) noexcept override { return 0; }
    std::intptr_t Send(int, const void* bytes, std::size_t size, int) noexcept override {
        stream.sent.append(static_cast<const char*>(bytes), size);
        return static_cast<std::intptr_t>(size);
    }
    std::intptr_t Recv(int, void*, std::size_t, int) noexcept override { return -1; }
    int Close(int) noexcept override { return 0; }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

bool Transition(const online::Session::RosterTransition&, void*) noexcept {
    return true;
}

bool EngineCadence(bool enabled) noexcept {
    isaac::runtime::online_engine_input::SetInputCadence60Hz(enabled);
    return true;
}

int main() {
    Backend backend;
    online::Client client(backend);
    constexpr tcp::Endpoint endpoint{1, 47810};
    assert(client.ConfiguredBuild(false) == online::Client::kConfiguredBuild);
    assert(!client.Connect(endpoint, online::Client::kInput60Build, 0));
    assert(client.SetRosterTransitionPort(&Transition, nullptr));
    assert(client.SetInputCadencePort(&EngineCadence));
    assert(client.ConfiguredBuild(false) == online::Client::kTransitionBuild);
    assert(client.Connect(endpoint, online::Client::kTransitionBuild, 0));
    client.Poll(1);
    assert(backend.stream.sent.starts_with("HELLO 1 switch-179b-input-v5\n"));
}
'''

CLIENT_TRANSITION_DRIVER = r'''
#include "online_client.hpp"

#include <cassert>
#include <cstring>
#include <string>

namespace online = isaac::runtime::online;
namespace tcp = isaac::runtime::online_tcp;
namespace online_engine_input =
    isaac::runtime::online_engine_input;

struct Backend : tcp::SocketBackend {
    std::string incoming;
    std::string sent;
    int Socket(int, int, int) noexcept override { return 0; }
    int Fcntl(int, int, int) noexcept override { return 0; }
    int SetSockOpt(int, int, int, const void*, std::uint32_t) noexcept override { return 0; }
    int Connect(int, const tcp::SockAddr*, std::uint32_t) noexcept override { return 0; }
    int GetPeerName(int, tcp::SockAddr*, std::uint32_t*) noexcept override { return 0; }
    int Poll(tcp::PollDescriptor*, std::size_t, int) noexcept override { return 0; }
    std::intptr_t Send(int, const void* bytes, std::size_t size, int) noexcept override {
        sent.append(static_cast<const char*>(bytes), size);
        return static_cast<std::intptr_t>(size);
    }
    std::intptr_t Recv(int, void* bytes, std::size_t size, int) noexcept override {
        if (incoming.empty()) return -1;
        const auto count = std::min(size, incoming.size());
        std::memcpy(bytes, incoming.data(), count);
        incoming.erase(0, count);
        return static_cast<std::intptr_t>(count);
    }
    int Close(int) noexcept override { return 0; }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

struct PortState {
    unsigned calls{};
    std::string ticket;
    bool accept{true};
    online::Client* client{};
    online_engine_input::RunStartContract contract{};
    std::uint32_t expected_frame{};
    std::uint32_t source_frame{};
    std::array<bool, 4> attempted{};
    std::array<bool, 4> validated{};
};

bool Port(const online::Session::RosterTransition& transition,
          void* context) noexcept {
    auto& state = *static_cast<PortState*>(context);
    ++state.calls;
    state.ticket.assign(transition.relay_ticket.data());
    state.contract =
        online_engine_input::CurrentRunStartContract();
    state.expected_frame =
        online_engine_input::ExpectedFrame();
    state.source_frame = state.client->LastSourceFrame();
    state.attempted =
        online_engine_input::detail::g_coop_spawn_attempted;
    state.validated =
        online_engine_input::detail::g_coop_initial_type_validated;
    return state.accept;
}

bool Capture(std::uint32_t expected) {
    online_engine_input::InputFrame frame{};
    return online_engine_input::detail::g_source(
        expected, &frame,
        online_engine_input::detail::g_source_context);
}

void Exercise(bool accept) {
    Backend backend;
    online::Client client(backend);
    PortState port;
    port.accept = accept;
    port.client = &client;
    constexpr tcp::Endpoint endpoint{1, 47810};
    assert(client.SetRosterTransitionPort(&Port, &port));
    assert(client.Connect(endpoint, online::Client::kTransitionBuild, 0));
    client.Poll(1);
    backend.incoming =
        "CAPS LOBBY4\nCAPS RUNLEAVE5\nOK\n"
        "ROOM ABC123 2\nROOMCFG 0 4 0 123 0 0\n"
        "PEER 0 1\nPEER 1 1\nRUN 1 123 3 ticket\n";
    client.Poll(2);
    auto run = client.Room().TakeRun();
    assert(run);
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run, 2, {0, 1, 2, 0}));
    assert(online_engine_input::ExpectedFrame() == 0);
    assert(Capture(0));
    assert(client.LastSourceFrame() == 0);
    online_engine_input::detail::g_expected_frame = 1;
    assert(Capture(1));
    assert(client.LastSourceFrame() == 1);
    online_engine_input::detail::g_expected_frame = 2;
    assert(Capture(2));
    assert(client.LastSourceFrame() == 2);
    online_engine_input::detail::g_coop_spawn_attempted =
        {true, true, true, false};
    online_engine_input::detail::g_coop_initial_type_validated =
        {true, true, true, false};
    backend.incoming =
        "REFORM 1 2 3 2 0:0,2:1 replacement-ticket\n";
    client.Poll(3);
    online_engine_input::detail::g_expected_frame = 3;
    const auto transitionFrame = Capture(3);
    if (accept)
        assert(transitionFrame);
    else
        assert(!transitionFrame);
    assert(online_engine_input::ExpectedFrame() == 3);
    assert(port.calls == 1);
    assert(port.expected_frame == 3);
    assert(port.source_frame == 2);
    assert(port.contract.start_seed == 123);
    assert(port.contract.player_mask == 0x3);
    assert(port.contract.player_count == 2);
    assert(port.contract.local_player == 1);
    assert(port.contract.player_types[0] == 0);
    assert(port.contract.player_types[1] == 2);
    assert(port.contract.player_types[2] == 0);
    assert(port.contract.player_types[3] == 0);
    assert(port.attempted[0] && port.attempted[1]);
    assert(!port.attempted[2] && !port.attempted[3]);
    assert(port.validated[0] && port.validated[1]);
    assert(!port.validated[2] && !port.validated[3]);
    if (accept) {
        assert(client.LastSourceFrame() == 3);
        assert(port.ticket == "replacement-ticket");
        assert(client.Room().Status().state == online::Session::State::Playing);
        assert(client.Room().LocalSlot() == 1);
    } else {
        assert(port.ticket == "replacement-ticket");
        assert(client.Room().Status().state == online::Session::State::Failed);
        assert(client.Room().LastError() == "ROSTER_TRANSITION_FAILED");
    }
    client.Close();
}

int main() {
    Exercise(true);
    Exercise(false);
}
'''


class SessionV5TransitionTest(unittest.TestCase):
    def test_votes_follow_surviving_targets_and_voters_across_reform(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
int main() {
 std::vector<std::string> sent;
 TransitionState state;
 Session session(&Send,&sent);
 assert(session.SetRosterTransitionHandler(&AcceptTransition,&state));
 HandshakeV5(session);
 session.Receive("ROOM ABC123 0");
 session.Receive("ROOMCFG 0 4 0 123 0 0");
 for (auto line:{"PEER 1 1","PEER 2 1","PEER 3 1"}) session.Receive(line);
 session.Receive("RUN 1 123 4 ticket");
 assert(session.TakeRun());
 session.Receive("DROPINFO 1 3 3 13");
 session.Receive("DROPINFO 2 1 3 2");
 session.Receive("DROPINFO 3 2 3 5");
 session.Receive("REFORM 1 2 3 3 0:0,2:1,3:2 next_ticket");
 for (unsigned i=0;i<3;++i) assert(session.Advance());
 assert(session.DropRequired(1)==2 && session.DropCount(1)==0);
 assert(!session.DropVote(1,0));
 assert(session.DropRequired(2)==2 && session.DropCount(2)==2);
 assert(session.DropVote(2,0) && session.DropVote(2,1));
 assert(session.DropRequired(3)==0 && session.DropCount(3)==0);
 session.Receive("REFORM 2 3 6 2 0:0,2:1 last_ticket");
 for (unsigned i=0;i<3;++i) assert(session.Advance());
 assert(session.DropRequired(1)==1 && session.DropCount(1)==1);
 assert(session.DropVote(1,0) && !session.DropVote(1,1));
 assert(session.DropRequired(2)==0 && session.DropCount(2)==0);
}
'''
        with tempfile.TemporaryDirectory() as temp:
            source, binary = Path(temp) / 'votes.cpp', Path(temp) / 'votes'
            source.write_text(driver)
            subprocess.run(['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'runtime/source'),
                            str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_transition_is_applied_at_the_effective_frame(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "session-v5.cpp"
            binary = Path(temp) / "session-v5"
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
                    "-I",
                    str(ROOT / "runtime/source"),
                    str(source),
                    "-o",
                    str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_pending_expansion_accepts_new_generation_high_slots(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
int main() {
    std::vector<std::string> sent;
    TransitionState state;
    Session session(&Send, &sent);
    assert(session.SetRosterTransitionHandler(&AcceptTransition, &state));
    HandshakeV5(session);
    session.Receive("ROOM ABC123 0");
    session.Receive("ROOMCFG 0 4 0 123 0 0");
    session.Receive("PEER 1 1");
    session.Receive("RUN 1 123 2 expansion-ticket");
    assert(session.TakeRun());

    session.Receive(
        "REFORM 1 2 1 4 0:0,1:1,2:2,3:3 expansion-ticket");
    assert(session.Status().state == Session::State::Playing);
    session.Receive("INPUT 2 4 0 0000000000000010");
    session.Receive("INPUT 2 4 1 0000000000000020");
    session.Receive("INPUT 2 4 2 0000000000000030");
    session.Receive("INPUT 2 4 3 0000000000000040");
    assert(session.Status().state == Session::State::Playing);
    assert(state.calls == 0);

    for (unsigned frame = 0; frame < 4; ++frame)
        assert(session.Advance());
    assert(session.CurrentFrame() == 4);
    assert(state.calls == 1);
    assert(state.last.player_count == 4);
    const auto pads = session.Pads();
    assert(pads[2] == 0x30);
    assert(pads[3] == 0x40);
}
'''
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "pending-expansion.cpp"
            binary = Path(temp) / "pending-expansion"
            source.write_text(driver)
            subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fno-rtti",
                    "-fno-exceptions",
                    "-I",
                    str(ROOT / "runtime/source"),
                    str(source),
                    "-o",
                    str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_old_generation_high_slot_is_nonfatal_after_contraction(self):
        driver = DRIVER[:DRIVER.index('int main()')] + r'''
int main() {
    std::vector<std::string> sent;
    TransitionState state;
    Session session(&Send, &sent);
    assert(session.SetRosterTransitionHandler(&AcceptTransition, &state));
    HandshakeV5(session);
    session.Receive("ROOM ABC123 0");
    session.Receive("ROOMCFG 0 4 0 123 0 0");
    session.Receive("PEER 1 1");
    session.Receive("PEER 2 1");
    session.Receive("PEER 3 1");
    session.Receive("RUN 1 123 4 contraction-ticket");
    assert(session.TakeRun());

    session.Receive("REFORM 1 2 1 2 0:0,1:1 contraction-ticket");
    assert(session.Advance());
    assert(session.CurrentFrame() == 1);
    assert(state.calls == 1);
    assert(state.last.player_count == 2);

    // An input already in flight from the old generation must not kill the run.
    session.Receive("INPUT 1 1 2 0000000000000020");
    assert(session.Status().state == Session::State::Playing);
    assert(session.LastError() == "WRONG_GENERATION_INPUT");

    // The contraction's current generation still rejects the removed slot.
    session.Receive("INPUT 2 1 2 0000000000000020");
    assert(session.Status().state == Session::State::Failed);
    assert(session.LastError() == "MALFORMED_INPUT");
}
'''
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "old-generation-high-slot.cpp"
            binary = Path(temp) / "old-generation-high-slot"
            source.write_text(driver)
            subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fno-rtti",
                    "-fno-exceptions",
                    "-I",
                    str(ROOT / "runtime/source"),
                    str(source),
                    "-o",
                    str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_client_requires_a_registered_transition_port_for_v5(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "client-v5.cpp"
            binary = Path(temp) / "client-v5"
            source.write_text(CLIENT_DRIVER)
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

    def test_friend_room_session_protocol_and_commands(self):
        driver = r'''
#include "online_session.hpp"

#include <cassert>
#include <string>
#include <vector>

using isaac::runtime::online::Session;

bool Send(void* out, std::string_view line) noexcept {
    static_cast<std::vector<std::string>*>(out)->emplace_back(line);
    return true;
}

bool Transition(const Session::RosterTransition&, void*) noexcept {
    return true;
}

int main() {
    std::vector<std::string> sent;
    {
        std::vector<std::string> legacy_sent;
        Session legacy(&Send, &legacy_sent);
        assert(!legacy.Handshake(
            "switch-179b-input-v3", Session::kFriendRoomsProtocol));
    }
    Session session(&Send, &sent);
    assert(session.SetRosterTransitionHandler(&Transition, nullptr));
    assert(session.Handshake(
        "switch-179b-input-v5", Session::kFriendRoomsProtocol));
    assert(sent.back() == "HELLO 3 switch-179b-input-v5");
    session.Receive("CAPS LOBBY4");
    session.Receive("CAPS RUNLEAVE5");
    session.Receive("CAPS FRIENDROOMS1");
    session.Receive("CAPS FUTURE-CAP");
    session.Receive("OK");
    assert(session.FriendRoomsAvailable());
    assert(!session.LobbyAuthenticated());

    assert(session.AuthenticateFriendRooms("host_payload.signature"));
    assert(sent.back() == "AUTH host_payload.signature");
    assert(!session.LobbyAuthenticated());
    session.Receive("OK");
    assert(session.LobbyAuthenticated());

    assert(session.RequestFriendRooms("friend_payload.signature"));
    assert(sent.back() == "LISTFRIENDS friend_payload.signature");
    session.Receive("ROOMINFO ABC123 0 4 0 1 0 123 0 Host");
    session.Receive("ROOMINFOEND");
    assert(session.PublicRoomCount() == 1);
    assert(session.Listing(0).code[0] == 'A');

    session.Receive("ERR AUTH_INVALID");
    assert(!session.LobbyAuthenticated());
    assert(session.LastError() == "AUTH_INVALID");
    assert(!session.RequestFriendRooms("friend_payload.signature"));
}
'''
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "friend-session.cpp"
            binary = Path(temp) / "friend-session"
            source.write_text(driver)
            subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fno-rtti",
                    "-fno-exceptions",
                    "-I",
                    str(ROOT / "runtime/source"),
                    str(source),
                    "-o",
                    str(binary),
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True)

    def test_friend_rooms_handshake_is_explicitly_opted_in(self):
        driver = r'''
#include "online_client.hpp"

#include <cassert>
#include <string>

namespace online = isaac::runtime::online;
namespace tcp = isaac::runtime::online_tcp;

struct Backend : tcp::SocketBackend {
    std::string sent;
    int Socket(int, int, int) noexcept override { return 0; }
    int Fcntl(int, int, int) noexcept override { return 0; }
    int SetSockOpt(int, int, int, const void*, std::uint32_t) noexcept override { return 0; }
    int Connect(int, const tcp::SockAddr*, std::uint32_t) noexcept override { return 0; }
    int GetPeerName(int, tcp::SockAddr*, std::uint32_t*) noexcept override { return 0; }
    int Poll(tcp::PollDescriptor*, std::size_t, int) noexcept override { return 0; }
    std::intptr_t Send(int, const void* data, std::size_t size, int) noexcept override {
        sent.append(static_cast<const char*>(data), size);
        return static_cast<std::intptr_t>(size);
    }
    std::intptr_t Recv(int, void*, std::size_t, int) noexcept override { return -1; }
    int Close(int) noexcept override { return 0; }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

int main() {
    constexpr tcp::Endpoint endpoint{1, 47810};
    {
        Backend backend;
        online::Client client(backend);
        assert(client.Connect(
            endpoint, online::Client::kConfiguredBuild, 0, false));
        client.Poll(1);
        assert(backend.sent.starts_with(
            "HELLO 1 switch-179b-input-v4\n"));
    }
    {
        Backend backend;
        online::Client client(backend);
        assert(client.Connect(
            endpoint, online::Client::kConfiguredBuild, 0, true));
        client.Poll(1);
        assert(backend.sent.starts_with(
            "HELLO 3 switch-179b-input-v4\n"));
    }
    {
        Backend backend;
        online::Client client(backend);
        assert(client.Connect(
            endpoint, online::Client::kConfiguredDailyBuild, 0, false));
        client.Poll(1);
        assert(backend.sent.starts_with(
            "HELLO 2 switch-179b-input-v4-daily\n"));
    }
    {
        Backend backend;
        online::Client client(backend);
        assert(client.Connect(
            endpoint, online::Client::kConfiguredDailyBuild, 0, true));
        client.Poll(1);
        assert(backend.sent.starts_with(
            "HELLO 3 switch-179b-input-v4-daily\n"));
    }
    {
        Backend backend;
        online::Client client(backend);
        assert(!client.Connect(
            endpoint, online::Client::kClusterBuild, 0, true));
    }
}
'''
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "friend-transport.cpp"
            binary = Path(temp) / "friend-transport"
            source.write_text(driver)
            subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fno-rtti",
                    "-fno-exceptions",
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

    def test_input60_build_requires_and_selects_v6(self):
        driver = CLIENT_DRIVER.replace(
            "assert(client.ConfiguredBuild(false) == "
            "online::Client::kTransitionBuild);",
            "assert(client.ConfiguredBuild(false) == "
            "online::Client::kInput60Build);",
        ).replace(
            "assert(client.Connect(endpoint, "
            "online::Client::kTransitionBuild, 0));",
            "assert(client.Connect(endpoint, "
            "online::Client::kInput60Build, 0));",
        ).replace(
            '"HELLO 1 switch-179b-input-v5\\n"',
            '"HELLO 1 switch-179b-input-v6\\n"',
        )
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "client-v6.cpp"
            binary = Path(temp) / "client-v6"
            source.write_text(driver)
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
                    "-DISAAC_RUNTIME_ONLINE_INPUT60_TEST=1",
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

    def test_v6_cluster_standby_consumes_caps_and_resumes(self):
        driver = r'''
#include "online_client.hpp"

#include <cassert>
#include <cstring>
#include <string>

namespace online = isaac::runtime::online;
namespace tcp = isaac::runtime::online_tcp;

struct Backend : tcp::SocketBackend {
    struct Stream {
        std::string incoming;
        std::string sent;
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
        const auto length = std::min(size, incoming.size());
        std::memcpy(bytes, incoming.data(), length);
        incoming.erase(0, length);
        return static_cast<std::intptr_t>(length);
    }
    int Close(int) noexcept override { return 0; }
    int LastError() noexcept override { return tcp::kErrnoAgain; }
};

bool Transition(const online::Session::RosterTransition&, void*) noexcept {
    return true;
}

bool EngineCadence(bool enabled) noexcept {
    isaac::runtime::online_engine_input::SetInputCadence60Hz(enabled);
    return true;
}

void Exercise(bool includeInput60) {
    Backend backend;
    online::Client client(backend);
    constexpr tcp::Endpoint endpoints[]{{1, 47810}, {2, 47810}};
    assert(client.SetRosterTransitionPort(&Transition, nullptr));
    assert(client.SetInputCadencePort(&EngineCadence));
    assert(client.ConnectNodes(
        endpoints, 2, online::Client::kInput60Build, 0));
    backend.streams[0].incoming =
        "CAPS LOBBY4\nCAPS RUNLEAVE5\nCAPS INPUT60\nOK\n"
        "ROOM ABC123 0\nROOMCFG 0 2 0 123 0 0\n"
        "PEER 1 1\nRUN 1 123 2 relay_ticket\n";
    client.Poll(1);
    const auto run = client.Room().TakeRun();
    assert(run);
    assert(isaac::runtime::online_engine_input::BindEngineImage(0));
    isaac::runtime::online_engine_input::SetOnlineInputLifecycleReady(true);
    assert(client.AttachRun(*run, 1));
    backend.streams[1].sent.clear();
    backend.streams[1].incoming =
        std::string("CAPS LOBBY4\nCAPS RUNLEAVE5\n") +
        (includeInput60 ? "CAPS INPUT60\n" : "") + "OK\n";
    client.Poll(2);
    client.Poll(3);
    const auto resume =
        backend.streams[1].sent.find("RESUME relay_ticket\n");
    assert((resume != std::string::npos) == includeInput60);
    if (!includeInput60) return;
    backend.streams[1].incoming = "RESUMED\n";
    client.Poll(4);
    assert(client.Attached());
    assert(client.Room().Status().state ==
           online::Session::State::Playing);
}

int main() {
    Exercise(true);
    Exercise(false);
}
'''
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "client-v6-standby.cpp"
            binary = Path(temp) / "client-v6-standby"
            source.write_text(driver)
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
                    "-DISAAC_RUNTIME_ONLINE_INPUT60_TEST=1",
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

    def test_client_invokes_registered_port_and_propagates_failure(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "client-transition-v5.cpp"
            binary = Path(temp) / "client-transition-v5"
            source.write_text(CLIENT_TRANSITION_DRIVER)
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
