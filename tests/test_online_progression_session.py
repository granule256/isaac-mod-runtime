from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
DRIVER = r'''
#include "online_progression.hpp"
#include "online_session.hpp"

#include <cassert>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace online = isaac::runtime::online;
namespace progression = isaac::runtime::online_progression;

bool Send(void* out, std::string_view line) noexcept {
    static_cast<std::vector<std::string>*>(out)->emplace_back(line);
    return true;
}

progression::Snapshot MakeSnapshot() {
    progression::Snapshot snapshot{};
    snapshot.achievements[4] = 1;
    snapshot.events[30] = 7;
    snapshot.collection[10] = 1;
    return snapshot;
}

void EnterLobby(online::Session& session,
                const char* fingerprint = "switch-179b-input-v4",
                unsigned protocol = 1) {
    assert(session.Handshake(fingerprint, protocol));
    session.Receive("CAPS LOBBY4");
    session.Receive("OK");
    assert(session.Status().state == online::Session::State::Lobby);
}

void EnableProgression(online::Session& session) {
    assert(session.RequestProgressionCapability());
    session.Receive("CAPS PROGRESS1");
    assert(session.ProgressionCapabilityKnown());
    assert(session.ProgressionAvailable());
}

void EnterRoom(online::Session& session, const char* generation = "0") {
    session.Receive("ROOM ABC123 0");
    session.Receive("ROOMCFG 0 2 0 123456 0 0");
    session.Receive("PEER 1 1");
    (void)generation;
    assert(session.Status().state == online::Session::State::Room);
}

void PumpUpload(online::Session& session,
                std::vector<std::string>& sent) {
    while (!session.ProgressionUploaded()) {
        const auto before = sent.size();
        assert(session.PumpProgression());
        assert(sent.size() == before + 1);
        assert(sent.back().size() <= 4096);
        if (sent.back().starts_with("PROGEND ")) {
            session.Receive("PROGOK " + sent.back().substr(8));
        }
    }
}

void Upload(online::Session& session,
            std::vector<std::string>& sent,
            const progression::Snapshot& snapshot) {
    assert(session.SetProgression(snapshot));
    PumpUpload(session, sent);
}

void PrepareRoom(online::Session& session,
                 std::vector<std::string>& sent) {
    EnterLobby(session);
    EnableProgression(session);
    Upload(session, sent, MakeSnapshot());
    EnterRoom(session);
}

std::string Decimal(std::uint64_t value) {
    return std::to_string(value);
}

std::string ChecksumHex(std::uint32_t value) {
    std::array<char, 9> out{};
    std::snprintf(out.data(), out.size(), "%08x", value);
    return out.data();
}

std::uint32_t ParseRevision(std::string_view text) {
    std::uint32_t revision = 0;
    const auto parsed = std::from_chars(
        text.data(), text.data() + text.size(), revision);
    assert(parsed.ec == std::errc{});
    assert(parsed.ptr == text.data() + text.size());
    return revision;
}

std::string SharedChunk(std::uint64_t generation, std::size_t index,
                        const progression::Wire& wire) {
    return "SHAREDCHUNK " + Decimal(generation) + " " +
        Decimal(index) + " " + progression::ChunkHex(wire, index);
}

void SendShared(online::Session& session, std::uint64_t generation,
                const progression::Wire& wire, unsigned eligible = 0) {
    session.Receive(
        "SHAREDBEGIN 1 " + Decimal(generation) + " " +
        Decimal(wire.size()) + " " +
        ChecksumHex(progression::Checksum(wire)) + " " +
        Decimal(eligible));
    for (std::size_t index = 0;
         index < progression::kChunkCount; ++index) {
        session.Receive(SharedChunk(generation, index, wire));
    }
    session.Receive("SHAREDEND " + Decimal(generation));
}

void TestCapabilityProbeOrdering() {
    std::vector<std::string> sent;
    online::Session session(&Send, &sent);
    assert(!session.RequestProgressionCapability());
    EnterLobby(session);

    assert(session.RequestNicknameCapability());
    assert(sent.back() == "NICKCAPS");
    const auto count = sent.size();
    assert(!session.RequestProgressionCapability());
    assert(sent.size() == count);
    session.Receive("ERR BAD_REQUEST");
    assert(session.NicknameCapabilityKnown());
    assert(!session.NicknameAvailable());
    assert(!session.ProgressionCapabilityKnown());
    assert(session.LastError().empty());

    assert(session.RequestProgressionCapability());
    assert(sent.back() == "PROGCAPS");
    session.Receive("CAPS PROGRESS1");
    assert(session.ProgressionCapabilityKnown());
    assert(session.ProgressionAvailable());

    std::vector<std::string> reverseSent;
    online::Session reverse(&Send, &reverseSent);
    EnterLobby(reverse);
    assert(reverse.RequestProgressionCapability());
    assert(reverseSent.back() == "PROGCAPS");
    assert(!reverse.RequestNicknameCapability());
    reverse.Receive("CAPS PROGRESS1");
    assert(reverse.ProgressionAvailable());

    std::vector<std::string> unsupportedSent;
    online::Session unsupported(&Send, &unsupportedSent);
    EnterLobby(unsupported);
    assert(unsupported.RequestProgressionCapability());
    assert(!unsupported.SendLobby("READY 1"));
    assert(!unsupported.SendLobby("START"));
    unsupported.Receive("ERR BAD_REQUEST");
    assert(unsupported.ProgressionCapabilityKnown());
    assert(!unsupported.ProgressionAvailable());
    assert(unsupported.LastError().empty());
    assert(unsupported.SendLobby("START"));
}

void TestUploadProtocol() {
    {
        std::vector<std::string> sent;
        online::Session closed(&Send, &sent);
        assert(!closed.SetProgression(MakeSnapshot()));
        assert(!closed.PumpProgression());
        assert(!closed.ProgressionUploaded());
    }

    std::vector<std::string> sent;
    online::Session session(&Send, &sent);
    EnterLobby(session);
    EnableProgression(session);
    const auto snapshot = MakeSnapshot();
    auto changed = snapshot;
    changed.achievements[5] = 1;
    const auto wire = progression::Encode(snapshot);

    assert(!session.ProgressionUploaded());
    assert(!session.SendLobby("READY 1"));
    assert(!session.SendLobby("START"));
    assert(session.SetProgression(snapshot));
    assert(!session.SendLobby("READY 1"));
    assert(!session.SendLobby("START"));

    assert(session.PumpProgression());
    assert(sent.back().starts_with("PROGBEGIN 1 "));
    const auto begin = sent.back();
    const auto revisionEnd = begin.find(' ', 12);
    assert(revisionEnd != std::string::npos);
    const auto revision =
        begin.substr(12, revisionEnd - 12);
    assert(begin ==
           "PROGBEGIN 1 " + revision + " " +
           Decimal(wire.size()) + " " +
           ChecksumHex(progression::Checksum(wire)));
    assert(!session.SetProgression(changed));

    for (std::size_t index = 0;
         index < progression::kChunkCount; ++index) {
        assert(session.PumpProgression());
        assert(sent.back() ==
               "PROGCHUNK " + revision + " " +
               Decimal(index) + " " +
               progression::ChunkHex(wire, index));
        assert(sent.back().size() <= 4096);
    }
    assert(session.PumpProgression());
    assert(sent.back() == "PROGEND " + revision);
    assert(!session.ProgressionUploaded());

    session.Receive(
        "PROGOK " + Decimal(ParseRevision(revision) + 1));
    assert(!session.ProgressionUploaded());
    session.Receive("PROGOK " + revision);
    assert(session.ProgressionUploaded());
    assert(session.SendLobby("READY 1"));
    assert(session.SendLobby("START"));
    assert(!session.PumpProgression());

    assert(session.SetProgression(changed));
    assert(!session.ProgressionUploaded());
    assert(session.PumpProgression());
    const auto nextBegin = sent.back();
    assert(nextBegin.starts_with("PROGBEGIN 1 "));
    const auto nextRevisionEnd = nextBegin.find(' ', 12);
    assert(nextRevisionEnd != std::string::npos);
    const auto nextRevision =
        nextBegin.substr(12, nextRevisionEnd - 12);
    assert(ParseRevision(nextRevision) > ParseRevision(revision));

    session.Close();
    assert(!session.ProgressionCapabilityKnown());
    assert(!session.ProgressionAvailable());
    assert(!session.ProgressionUploaded());
}

void TestSharedTransferAndRun() {
    std::vector<std::string> sent;
    online::Session session(&Send, &sent);
    const auto snapshot = MakeSnapshot();
    const auto wire = progression::Encode(snapshot);
    PrepareRoom(session, sent);
    assert(session.ProgressionUploaded());
    session.Receive("ROOM ABC123 0");
    assert(session.ProgressionUploaded());
    session.Receive("ROOM ABC123 1");
    assert(session.ProgressionUploaded());

    session.Receive(
        "SHAREDBEGIN 1 7 " + Decimal(wire.size()) + " " +
        ChecksumHex(progression::Checksum(wire)) + " 0");
    session.Receive(SharedChunk(7, 0, wire));
    auto damaged = progression::ChunkHex(wire, 0);
    damaged[0] = damaged[0] == '0' ? '1' : '0';
    session.Receive("SHAREDCHUNK 7 0 " + damaged);
    assert(session.Status().state == online::Session::State::Room);
    session.Receive("SHAREDCHUNK 8 1 " +
                    progression::ChunkHex(wire, 1));
    assert(session.Status().state == online::Session::State::Room);
    for (std::size_t index = 1;
         index < progression::kChunkCount; ++index) {
        session.Receive(SharedChunk(7, index, wire));
    }
    session.Receive("SHAREDEND 7");
    assert(session.Status().state == online::Session::State::Room);

    session.Receive("RUN 7 123456 2 token");
    auto run = session.TakeRun();
    assert(run);
    assert(run->progression);
    assert(!run->progression_eligible);
    assert(progression::Encode(*run->progression) == wire);
}

void TestEligibilityIsCopiedFromSharedGeneration() {
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        const auto wire = progression::Encode(MakeSnapshot());
        PrepareRoom(session, sent);
        SendShared(session, 7, wire, 1);
        session.Receive("RUN 7 123456 2 token");
        const auto run = session.TakeRun();
        assert(run);
        assert(run->progression);
        assert(run->progression_eligible);
    }
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        const auto wire = progression::Encode(MakeSnapshot());
        PrepareRoom(session, sent);
        SendShared(session, 8, wire, 0);
        session.Receive("RUN 8 123456 2 token");
        const auto run = session.TakeRun();
        assert(run);
        assert(run->progression);
        assert(!run->progression_eligible);
    }
}

void TestMalformedEligibilityClearsStaleSharedState() {
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        const auto wire = progression::Encode(MakeSnapshot());
        PrepareRoom(session, sent);
        SendShared(session, 7, wire, 1);
        session.Receive(
            "SHAREDBEGIN 1 7 " + Decimal(wire.size()) + " " +
            ChecksumHex(progression::Checksum(wire)) + " 2");
        session.Receive("RUN 7 123456 2 token");
        assert(!session.TakeRun());
        assert(session.LastError() == "PROGRESSION_REQUIRED");
    }
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        const auto wire = progression::Encode(MakeSnapshot());
        PrepareRoom(session, sent);
        session.Receive(
            "SHAREDBEGIN 1 7 " + Decimal(wire.size()) + " " +
            ChecksumHex(progression::Checksum(wire)) + " true");
        SendShared(session, 7, wire, 1);
        session.Receive("RUN 7 123456 2 token");
        const auto run = session.TakeRun();
        assert(run);
        assert(run->progression_eligible);
    }
}

void TestNeedsProgressionSnapshotCaptureBoundary() {
    std::vector<std::string> sent;
    online::Session session(&Send, &sent);
    assert(!session.NeedsProgressionSnapshot());
    EnterLobby(session);
    assert(session.NeedsProgressionSnapshot());
    EnableProgression(session);
    assert(session.NeedsProgressionSnapshot());
    const auto snapshot = MakeSnapshot();
    assert(session.SetProgression(snapshot));
    assert(!session.NeedsProgressionSnapshot());
    PumpUpload(session, sent);
    assert(!session.NeedsProgressionSnapshot());
}

void TestMissingAndWrongGenerationAreRejected() {
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        PrepareRoom(session, sent);
        session.Receive("RUN 7 123456 2 token");
        assert(!session.TakeRun());
        assert(session.LastError() == "PROGRESSION_REQUIRED");
        assert(session.Status().state == online::Session::State::Failed);
    }
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        const auto wire = progression::Encode(MakeSnapshot());
        PrepareRoom(session, sent);
        SendShared(session, 8, wire);
        session.Receive("RUN 7 123456 2 token");
        assert(!session.TakeRun());
        assert(session.LastError() == "PROGRESSION_REQUIRED");
    }
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        EnterLobby(session);
        assert(session.RequestProgressionCapability());
        EnterRoom(session);
        session.Receive("RUN 7 123456 2 token");
        assert(!session.TakeRun());
        assert(session.LastError() == "PROGRESSION_REQUIRED");
    }
}

void TestLegacyAndDailyCompatibility() {
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        assert(session.Handshake("1.7.9b.test"));
        session.Receive("OK");
        session.Receive("ROOM LEGACY 0");
        assert(session.SendLobby("READY 1"));
        assert(session.SendLobby("START"));
        session.Receive("RUN 9 123456 2 token");
        const auto run = session.TakeRun();
        assert(run);
        assert(!run->progression);
    }
    {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        EnterLobby(session, "switch-179b-input-v4-daily", 2);
        EnableProgression(session);
        Upload(session, sent, MakeSnapshot());
        EnterRoom(session);
        session.Receive("DAILYINFO 2026-12-05 0");
        session.Receive(
            "RUN 8 123456 2 token DAILY 2026-12-05");
        const auto run = session.TakeRun();
        assert(run);
        assert(!run->progression);
    }
}

void TestReturnToLobbyRequiresANewUpload() {
    std::vector<std::string> sent;
    online::Session session(&Send, &sent);
    PrepareRoom(session, sent);
    assert(session.SendLobby("LEAVE"));
    session.Receive("OK");
    assert(session.Status().state == online::Session::State::Lobby);
    assert(session.ProgressionCapabilityKnown());
    assert(session.ProgressionAvailable());
    assert(!session.ProgressionUploaded());
    assert(!session.SendLobby("START"));
}

void TestNegativeUploadAckCanRetry() {
    for (const auto error : {"BAD_PROGRESSION", "PROGRESSION_INCOMPLETE", "PROGRESSION_MISMATCH", "PROGRESSION_CONFLICT"}) {
        std::vector<std::string> sent;
        online::Session session(&Send, &sent);
        EnterLobby(session); EnableProgression(session);
        assert(session.SetProgression(MakeSnapshot()));
        for (std::size_t i = 0; i < progression::kChunkCount + 2; ++i)
            assert(session.PumpProgression());
        session.Receive(std::string("ERR ") + error);
        assert(session.NeedsProgressionSnapshot());
        assert(session.SetProgression(MakeSnapshot()));
        PumpUpload(session, sent);
        assert(session.ProgressionUploaded());
    }
}

int main() {
    TestNegativeUploadAckCanRetry();
    TestCapabilityProbeOrdering();
    TestUploadProtocol();
    TestSharedTransferAndRun();
    TestEligibilityIsCopiedFromSharedGeneration();
    TestMalformedEligibilityClearsStaleSharedState();
    TestNeedsProgressionSnapshotCaptureBoundary();
    TestMissingAndWrongGenerationAreRejected();
    TestLegacyAndDailyCompatibility();
    TestReturnToLobbyRequiresANewUpload();
}
'''


class OnlineProgressionSessionTests(unittest.TestCase):
    def test_opt_in_upload_shared_transfer_and_compatibility(self):
        session_header = ROOT / "runtime/source/online_session.hpp"
        progression_header = (
            ROOT / "runtime/source/online_progression.hpp"
        )
        self.assertTrue(
            session_header.exists(),
            "online session implementation is missing",
        )
        self.assertTrue(
            progression_header.exists(),
            "shared progression implementation is missing",
        )
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "online-progression-session.cpp"
            binary = Path(temp) / "online-progression-session"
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


if __name__ == "__main__":
    unittest.main()
