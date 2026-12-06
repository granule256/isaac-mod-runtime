"""Public Session support for extended lobby status and two-phase quick match."""

import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class OnlineLobbyStatusTests(unittest.TestCase):
    def run_cpp(self, code):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "lobby-status.cpp"
            binary = Path(temp) / "lobby-status"
            source.write_text(
                textwrap.dedent(
                    f"""
                    #include "online_session.hpp"
                    #include <cassert>
                    #include <cstring>
                    #include <string>
                    #include <vector>
                    using namespace isaac::runtime::online;

                    static std::vector<std::string>* sent;
                    static bool Send(void*, std::string_view line) noexcept {{
                        sent->emplace_back(line);
                        return true;
                    }}

                    static bool Transition(
                        const Session::RosterTransition&, void*) noexcept {{
                        return true;
                    }}

                    int main() {{
                    {textwrap.indent(textwrap.dedent(code), "    ")}
                    }}
                    """
                )
            )
            result = subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I",
                    str(ROOT / "runtime/source"),
                    str(source),
                    "-o",
                    str(binary),
                ],
                cwd=ROOT,
                text=True,
                capture_output=True,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run(
                [str(binary)],
                cwd=ROOT,
                text=True,
                capture_output=True,
            )
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_explicit_capability_quick_result_and_create_consumption(self):
        self.run_cpp(
            """
            std::vector<std::string> lines;
            sent = &lines;
            Session session(&Send, nullptr);
            assert(session.SetRosterTransitionHandler(&Transition, nullptr));
            assert(session.Handshake("switch-179b-input-v5", 1));
            session.Receive("CAPS LOBBY4");
            session.Receive("CAPS RUNLEAVE5");
            session.Receive("OK");
            assert(!session.LobbyStatusAvailable());

            assert(session.RequestQuickSearch());
            assert(lines.back() == "STATUSCAPS");
            session.Receive("CAPS LOBBYSTATUS1");
            assert(session.LobbyStatusAvailable());
            assert(lines.back() == "QUICK SEARCH");

            session.Receive("QUICK STATUS RUNNING ABC123 default");
            session.Receive(
                "QUICK RESULT SearchToken_123456 region=default "
                "open=0 full=2 running=1 joinable=0");
            const QuickSearchResult* result = session.QuickSearchResult();
            assert(result != nullptr);
            assert(result->open == 0);
            assert(result->running == 1);

            assert(session.RequestQuickCreate());
            assert(lines.back() == "QUICK CREATE SearchToken_123456");
            session.Receive("OK");
            assert(session.QuickSearchResult() != nullptr);
            session.Receive("ROOM XYZ789 0");
            assert(session.QuickSearchResult() == nullptr);
            """
        )

    def test_legacy_roominfo_defaults_remain_joinable_and_unknown(self):
        self.run_cpp(
            """
            std::vector<std::string> lines;
            sent = &lines;
            Session session(&Send, nullptr);
            assert(session.SetRosterTransitionHandler(&Transition, nullptr));
            assert(session.Handshake("switch-179b-input-v5", 1));
            session.Receive("CAPS LOBBY4");
            session.Receive("CAPS RUNLEAVE5");
            session.Receive("OK");
            session.Receive(
                "ROOMINFO ABC123 0 4 1 1 0 777 0 Host");
            session.Receive("ROOMINFOEND");
            assert(session.PublicRoomCount() == 1);
            const LobbyListing& room = session.Listing(0);
            assert(room.state == LobbyState::Open);
            assert(room.joinable);
            assert(!room.rtt_known);
            assert(room.region[0] == 0);
            """
        )

    def test_old_service_bad_request_falls_back_to_legacy_quick(self):
        self.run_cpp(
            """
            std::vector<std::string> lines;
            sent = &lines;
            Session session(&Send, nullptr);
            assert(session.SetRosterTransitionHandler(&Transition, nullptr));
            assert(session.Handshake("switch-179b-input-v5", 1));
            session.Receive("CAPS LOBBY4");
            session.Receive("CAPS RUNLEAVE5");
            session.Receive("OK");
            assert(!session.LobbyStatusCapabilityKnown());
            assert(session.RequestQuickSearch());
            assert(lines.back() == "STATUSCAPS");
            session.Receive("ERR BAD_REQUEST");
            assert(session.LobbyStatusCapabilityKnown());
            assert(!session.LobbyStatusAvailable());
            assert(lines.back() == "QUICK");
            """
        )

    def test_extended_roominfo_carries_state_region_and_fresh_rtt(self):
        self.run_cpp(
            """
            std::vector<std::string> lines;
            sent = &lines;
            Session session(&Send, nullptr);
            assert(session.SetRosterTransitionHandler(&Transition, nullptr));
            assert(session.Handshake("switch-179b-input-v5", 1));
            session.Receive("CAPS LOBBY4");
            session.Receive("CAPS RUNLEAVE5");
            session.Receive("OK");
            assert(session.RequestLobbyStatusCapability());
            assert(lines.back() == "STATUSCAPS");
            session.Receive("CAPS LOBBYSTATUS1");
            session.Receive(
                "ROOMINFO ABC123 0 4 1 4 0 777 0 Host "
                "state=full joinable=1 region=cn-east "
                "rtt_ms=42 rtt_age_ms=0");
            session.Receive("ROOMINFOEND");
            const LobbyListing& full = session.Listing(0);
            assert(full.state == LobbyState::Full);
            assert(full.joinable);
            assert(full.rtt_known);
            assert(full.rtt_ms == 42);
            assert(std::strcmp(full.region.data(), "cn-east") == 0);

            session.Receive(
                "ROOMINFO DEF456 0 2 0 2 0 888 0 Host "
                "state=running joinable=0 region=cn-east "
                "rtt_ms=90 rtt_age_ms=31000");
            session.Receive("ROOMINFOEND");
            const LobbyListing& running = session.Listing(0);
            assert(running.state == LobbyState::Running);
            assert(!running.joinable);
            assert(!running.rtt_known);
            assert(running.rtt_age_ms == 31000);
            """
        )


if __name__ == "__main__":
    unittest.main()
