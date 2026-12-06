"""The game-side room protocol and paired frame behavior."""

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

static void EnterRoom(Session& session, const char* slot) {
    assert(session.Handshake("1.7.9b.test"));
    session.Receive("OK");
    assert(session.SendLobby("CREATE PRIVATE"));
    session.Receive("OK");
    session.Receive(std::string("ROOM 26KABC ") + slot);
}

int main() {
    std::vector<std::string> sent;
    Session session(&Send, &sent);

    auto status = session.Status();
    assert(status.state == Session::State::Closed);
    assert(status.current_frame == 0);
    assert(status.error.empty());
    assert(status.occupant_count == 0);

    assert(session.Handshake("1.7.9b.test"));
    assert(sent.back() == "HELLO 1 1.7.9b.test");
    status = session.Status();
    assert(status.state == Session::State::Greeting);

    session.Receive("OK");
    assert(session.SendLobby("LIST"));
    session.Receive("ROOMLIST ABC123,DEF456");
    assert(session.PublicRoomCount() == 2);
    assert(session.PublicRoomCode(0) == "ABC123" && session.PublicRoomCode(1) == "DEF456");
    session.Receive("ROOMLIST BAD,ABC123");
    assert(session.PublicRoomCount() == 2);
    session.Receive("ROOMLIST -");
    assert(session.PublicRoomCount() == 0);
    std::vector<std::string> dailySent;
    Session daily(&Send, &dailySent);
    assert(daily.Handshake("switch-179b-input-v3-daily", 2));
    assert(dailySent.back() == "HELLO 2 switch-179b-input-v3-daily");
    daily.Receive("OK");
    daily.Receive("DAILYLIST 2026-11-28 0 ABC123");
    assert(daily.PublicRoomCount() == 1);
    daily.Receive("ROOM ABC123 0");
    daily.Receive("DAILYINFO 2026-11-28 0");
    assert(daily.DailyDay() == 20261128);
    daily.Receive("RUN 8 123456 2 token DAILY 2026-11-28");
    auto dailyRun = daily.TakeRun();
    assert(dailyRun && dailyRun->daily_day == 20261128 && dailyRun->seed == 123456);
    session.Receive("PONG 4");
    assert(session.Status().state == Session::State::Lobby);
    assert(session.LastError().empty());

    assert(session.SendLobby("JOIN 26KABD"));
    session.Receive("ERR ROOM_NOT_FOUND");
    status = session.Status();
    assert(status.state == Session::State::Lobby);
    assert(status.error == "ROOM_NOT_FOUND");
    assert(session.LastError() == "ROOM_NOT_FOUND");

    session.Receive("OK");
    assert(session.LastError().empty());
    session.Receive("ROOM 26KABC 1");
    status = session.Status();
    assert(status.state == Session::State::Room);
    assert(status.room_code == "26KABC");
    assert(status.local_slot == 1);
    assert(status.occupant_count == 1);
    assert(status.occupied[1] && !status.occupied[0]);
    assert(session.RoomCode() == "26KABC" && session.LocalSlot() == 1);

    session.Receive("PEER 0 0");
    assert(session.PeerPresent(0));
    assert(!session.PeerReady(0));
    assert(session.OccupantCount() == 2);
    session.Receive("PEER 0 1");
    assert(session.PeerReady(0));
    assert(session.Status().ready[0]);

    session.Receive("LEFT 0");
    assert(!session.PeerPresent(0));
    assert(!session.PeerReady(0));
    assert(session.OccupantCount() == 1);
    session.Receive("PEER 0 1");
    assert(session.PeerPresent(0) && session.PeerReady(0));

    session.Receive("ERR ALREADY_RUNNING");
    status = session.Status();
    assert(status.state == Session::State::Room);
    assert(status.error == "ALREADY_RUNNING");

    session.Receive("RUN 8 0 2");
    status = session.Status();
    assert(status.state == Session::State::Playing);
    assert(status.current_frame == 0);
    assert(status.error.empty());
    auto run = session.TakeRun();
    assert(run && run->generation == 8 && run->seed == 0 && run->players == 2);
    assert(!session.TakeRun());

    for (unsigned tick = 0; tick < 3; ++tick) {
        assert(session.SubmitPad(0x1234));
        assert(session.CanAdvance());
        assert(session.Advance());
    }
    assert(session.CurrentFrame() == 3);
    assert(sent.back() == "FRAME 8 5 0000000000001234");

    assert(session.SubmitPad(0x20));
    const auto count = sent.size();
    assert(session.SubmitPad(0x99));
    assert(sent.size() == count && !session.CanAdvance());
    session.Receive("INPUT 8 3 0 0000000000000041");
    assert(session.CanAdvance());
    auto pads = session.Pads();
    assert(pads[0] == 0x41 && pads[1] == 0x1234);
    assert(session.Advance());
    assert(session.CurrentFrame() == 4);

    session.Receive("DESYNC 7 3");
    assert(session.Status().state == Session::State::Playing);
    session.Receive("DESYNC 8 3");
    status = session.Status();
    assert(status.state == Session::State::Failed);
    assert(status.error == "DESYNC");
    assert(status.current_frame == 4);

    {
        std::vector<std::string> other_sent;
        Session other(&Send, &other_sent);
        assert(other.Handshake("1.7.9b.test"));
        other.Receive("OK");
        other.Receive("ERR TIMEOUT");
        status = other.Status();
        assert(status.state == Session::State::Failed);
        assert(status.error == "TIMEOUT");
    }

    {
        std::vector<std::string> other_sent;
        Session other(&Send, &other_sent);
        EnterRoom(other, "0");
        other.Receive("PEER 1 1");
        other.Receive("RUN 9 1 3");
        status = other.Status();
        assert(status.state == Session::State::Failed);
        assert(status.error == "UNSUPPORTED_PLAYERS");
    }

    {
        std::vector<std::string> other_sent;
        Session other(&Send, &other_sent);
        EnterRoom(other, "0");
        other.Receive("RUN 10 1 2");
        other.Receive("INPUT 10 4294967296 1 0000000000000001");
        status = other.Status();
        assert(status.state == Session::State::Failed);
        assert(status.error == "MALFORMED_INPUT");
        assert(status.current_frame == 0);
    }

    {
        std::vector<std::string> other_sent;
        Session other(&Send, &other_sent);
        EnterRoom(other, "0");
        other.Receive("PEER 1 0");
        other.Receive("RUN 11 1 2");
        other.Receive("LEFT 1");
        status = other.Status();
        assert(status.state == Session::State::Failed);
        assert(status.error == "PEER_LEFT");
        assert(!status.occupied[1]);
        assert(status.occupant_count == 1);
    }

    {
        std::vector<std::string> other_sent;
        Session other(&Send, &other_sent);
        EnterRoom(other, "1");
        other.Receive("PEER 0 0");
        other.Receive("LEFT 0");
        other.Receive("ERR ROOM_CLOSED");
        status = other.Status();
        assert(status.state == Session::State::Failed);
        assert(status.error == "ROOM_CLOSED");
        assert(!status.occupied[0]);
    }

    {
        std::vector<std::string> other_sent;
        Session other(&Send, &other_sent);
        EnterRoom(other, "1");
        other.Receive("PEER 0 0");
        assert(other.SendLobby("LEAVE"));
        other.Receive("OK");
        status = other.Status();
        assert(status.state == Session::State::Lobby);
        assert(status.room_code.empty());
        assert(status.occupant_count == 0);
        assert(status.current_frame == 0);
    }
}
'''


class OnlineSessionTest(unittest.TestCase):
    def test_current_server_protocol_and_status(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "session.cpp"
            binary = Path(temp) / "session"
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
