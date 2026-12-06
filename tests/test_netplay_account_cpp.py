import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


DRIVER = r'''
#include "netplay_account_http_model.hpp"
#include "netplay_account_store.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <string_view>

using namespace isaac::runtime;
namespace account = isaac::runtime::netplay_account;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            std::cerr << __FILE__ << ':' << __LINE__                            \
                      << ": CHECK failed: " #condition << '\n';                \
            return 1;                                                           \
        }                                                                       \
    } while (false)

class Files final : public ISaveFilePort {
public:
    Status Read(std::string_view name, char* output, std::size_t capacity,
                std::size_t* size) noexcept override {
        const auto found = data.find(std::string(name));
        if (found == data.end()) return Status{StatusCode::NotFound};
        *size = found->second.size();
        if (*size > capacity) return Status{StatusCode::CapacityExceeded};
        std::memcpy(output, found->second.data(), *size);
        return Status::Ok();
    }

    Status Write(std::string_view name, std::string_view value) noexcept override {
        data[std::string(name)] = std::string(value);
        return Status::Ok();
    }

    Status Remove(std::string_view name) noexcept override {
        data.erase(std::string(name));
        return Status::Ok();
    }

    Status Exists(const char*, bool*) noexcept override {
        return Status{StatusCode::Unsupported};
    }

    std::map<std::string, std::string> data;
};

template <std::size_t N>
void Copy(std::array<char, N>& output, std::string_view value) {
    value.copy(output.data(), N - 1);
    output[N - 1] = 0;
}

account::Session ExampleSession() {
    account::Session value{};
    value.account.id = 42;
    Copy(value.account.username, "Alice_Net");
    Copy(value.token, "0123456789abcdefghijklmnopqrstuvwxyzABCDE");
    return value;
}

int Persistence() {
    Files files;
    const auto original = ExampleSession();
    CHECK(account::SaveSession(&files, 1, original).ok());
    CHECK(files.data.size() == 1);
    CHECK(files.data.count("netplay_account_1.bin") == 1);
    CHECK(files.data.count("daily_online_id_1.txt") == 0);

    account::Session restored{};
    CHECK(account::LoadSession(&files, 1, &restored).ok());
    CHECK(restored.account.id == original.account.id);
    CHECK(std::strcmp(restored.account.username.data(),
                      original.account.username.data()) == 0);
    CHECK(std::strcmp(restored.token.data(), original.token.data()) == 0);
    CHECK(account::LoadSession(&files, 2, &restored).code() ==
          StatusCode::NotFound);

    files.data["netplay_account_2.bin"] = files.data["netplay_account_1.bin"];
    CHECK(account::LoadSession(&files, 2, &restored).code() ==
          StatusCode::Corrupted);

    auto damaged = files.data["netplay_account_1.bin"];
    damaged.back() ^= 1;
    files.data["netplay_account_1.bin"] = damaged;
    CHECK(account::LoadSession(&files, 1, &restored).code() ==
          StatusCode::Corrupted);

    CHECK(account::ClearSession(&files, 1).ok());
    CHECK(account::ClearSession(&files, 1).ok());
    CHECK(files.data.count("netplay_account_1.bin") == 0);
    CHECK(account::LoadSession(nullptr, 1, &restored).code() ==
          StatusCode::InvalidArgument);
    CHECK(account::LoadSession(&files, 0, &restored).code() ==
          StatusCode::InvalidArgument);
    return 0;
}

int Requests() {
    account::Request request{};
    CHECK(account::BuildRequest(
              &request, account::Operation::Register, "Alice_Net",
              "correct horse battery", {}) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kRegisterPath);
    CHECK(request.method == account::Method::Post);
    CHECK(!request.authenticated);
    CHECK(request.Body() ==
          "{\"username\":\"Alice_Net\",\"password\":\"correct horse battery\"}");

    CHECK(account::BuildRequest(
              &request, account::Operation::Login, "Alice_Net",
              "quote\"slash\\line\n", {}) == account::BuildResult::Ok);
    CHECK(request.Body() ==
          "{\"username\":\"Alice_Net\","
          "\"password\":\"quote\\\"slash\\\\line\\n\"}");

    const auto session = ExampleSession();
    CHECK(account::BuildRequest(
              &request, account::Operation::Me, {}, {}, session.token.data()) ==
          account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kMePath);
    CHECK(request.method == account::Method::Get);
    CHECK(request.authenticated);
    const std::string expected_authorization =
        std::string("Bearer ") + session.token.data();
    CHECK(std::string_view(request.authorization.data()) ==
          expected_authorization);
    CHECK(request.Body().empty());

    CHECK(account::BuildRequest(
              &request, account::Operation::Logout, {}, {}, session.token.data()) ==
          account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kLogoutPath);
    CHECK(request.method == account::Method::Post);
    CHECK(request.Body().empty());

    CHECK(account::BuildRequest(
              &request, account::Operation::Search, "Bob_Net", {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) ==
          "/v1/netplay/search?username=Bob_Net");
    CHECK(request.method == account::Method::Get);
    CHECK(request.authenticated);
    CHECK(request.Body().empty());

    CHECK(account::BuildRequest(
              &request, account::Operation::SendInvite, "Bob_Net", {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kInvitesPath);
    CHECK(request.method == account::Method::Post);
    CHECK(request.Body() == "{\"username\":\"Bob_Net\"}");

    CHECK(account::BuildRequest(
              &request, account::Operation::ListIncomingInvites, {}, {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) ==
          "/v1/netplay/invites?direction=incoming");
    CHECK(request.method == account::Method::Get);

    CHECK(account::BuildRequest(
              &request, account::Operation::AcceptInvite, {}, {},
              session.token.data(), 42) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) ==
          "/v1/netplay/invites/42/accept");
    CHECK(request.method == account::Method::Post);
    CHECK(request.Body().empty());

    CHECK(account::BuildRequest(
              &request, account::Operation::ListFriends, {}, {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kFriendsPath);
    CHECK(request.method == account::Method::Get);

    CHECK(account::BuildRequest(
              &request, account::Operation::SendGameInvite, "Bob_Net", {},
              session.token.data(), 0, "ABC234") == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kGameInvitesPath);
    CHECK(request.method == account::Method::Post);
    CHECK(request.authenticated);
    CHECK(request.Body() ==
          "{\"username\":\"Bob_Net\",\"room_code\":\"ABC234\"}");

    CHECK(account::BuildRequest(
              &request, account::Operation::ListGameInvites, {}, {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) == account::kGameInvitesPath);
    CHECK(request.method == account::Method::Get);
    CHECK(request.Body().empty());

    CHECK(account::BuildRequest(
              &request, account::Operation::AcceptGameInvite, {}, {},
              session.token.data(), 31) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) ==
          "/v1/netplay/game-invites/31/accept");
    CHECK(request.method == account::Method::Post);
    CHECK(request.Body().empty());

    for (const std::string_view code : {
             std::string_view{}, std::string_view("ABC23"),
             std::string_view("ABC2345"), std::string_view("abc234"),
             std::string_view("ABC 34"), std::string_view("ABC\n34")}) {
        CHECK(account::BuildRequest(
                  &request, account::Operation::SendGameInvite, "Bob_Net", {},
                  session.token.data(), 0, code) ==
              account::BuildResult::InvalidRoomCode);
    }

    CHECK(account::BuildRequest(
              &request, account::Operation::RequestHostLobbyGrant, {}, {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) ==
          "/v1/netplay/lobby-grant?host=true");
    CHECK(request.method == account::Method::Post);
    CHECK(request.authenticated);
    CHECK(request.Body() == "{}");

    CHECK(account::BuildRequest(
              &request, account::Operation::RequestFriendRoomGrant, {}, {},
              session.token.data()) == account::BuildResult::Ok);
    CHECK(std::string_view(request.Path()) ==
          "/v1/netplay/friend-rooms");
    CHECK(request.method == account::Method::Get);
    CHECK(request.authenticated);
    CHECK(request.Body().empty());

    CHECK(account::BuildRequest(
              &request, account::Operation::AcceptInvite, {}, {},
              session.token.data(), 0) ==
          account::BuildResult::InvalidInviteId);

    CHECK(account::BuildRequest(
              &request, account::Operation::Register, "1bad", "long enough", {}) ==
          account::BuildResult::InvalidUsername);
    CHECK(account::BuildRequest(
              &request, account::Operation::Register, "Alice", "short", {}) ==
          account::BuildResult::InvalidPassword);
    CHECK(account::BuildRequest(
              &request, account::Operation::Me, {}, {}, "bad token") ==
          account::BuildResult::InvalidToken);
    return 0;
}

int Responses() {
    account::ResponseEnvelope envelope{};
    account::Response response{};
    const auto session = ExampleSession();
    std::string auth =
        "{\"account\":{\"id\":42,\"username\":\"Alice_Net\"},"
        "\"token\":\"" + std::string(session.token.data()) + "\"}";
    CHECK(envelope.Assign(201, auth));
    CHECK(account::ParseResponse(
              account::Operation::Register, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_account && response.has_token);
    CHECK(response.session.account.id == 42);
    CHECK(std::strcmp(response.session.token.data(), session.token.data()) == 0);

    const std::string reordered =
        "{\"token\":\"" + std::string(session.token.data()) +
        "\",\"account\":{\"username\":\"Alice_Net\",\"id\":42}}";
    CHECK(envelope.Assign(200, reordered));
    CHECK(account::ParseResponse(
              account::Operation::Login, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_account && response.has_token);

    CHECK(envelope.Assign(
        200, "{\"account\":{\"id\":42,\"username\":\"Alice_Net\"}}"));
    CHECK(account::ParseResponse(
              account::Operation::Me, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_account && !response.has_token);

    CHECK(envelope.Assign(
        200, "{\"account\":{\"id\":7,\"username\":\"Bob_Net\"}}"));
    CHECK(account::ParseResponse(
              account::Operation::Search, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_account);
    CHECK(response.session.account.id == 7);
    CHECK(std::strcmp(response.session.account.username.data(), "Bob_Net") == 0);

    CHECK(envelope.Assign(
        201,
        "{\"invite\":{\"id\":11,\"sender\":{\"id\":42,\"username\":\"Alice_Net\"},"
        "\"recipient\":{\"id\":7,\"username\":\"Bob_Net\"},"
        "\"direction\":\"outgoing\",\"status\":\"pending\","
        "\"created_at\":1700000000}}"));
    CHECK(account::ParseResponse(
              account::Operation::SendInvite, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.invite_count == 1);
    CHECK(response.invites[0].id == 11);
    CHECK(response.invites[0].peer.id == 7);
    CHECK(std::strcmp(response.invites[0].peer.username.data(), "Bob_Net") == 0);

    CHECK(envelope.Assign(
        200,
        "{\"invites\":["
        "{\"id\":12,\"sender\":{\"id\":7,\"username\":\"Bob_Net\"},"
        "\"recipient\":{\"id\":42,\"username\":\"Alice_Net\"},"
        "\"direction\":\"incoming\",\"status\":\"pending\","
        "\"created_at\":1700000001}]}"));
    CHECK(account::ParseResponse(
              account::Operation::ListIncomingInvites, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.invite_count == 1);
    CHECK(response.invites[0].id == 12);
    CHECK(response.invites[0].peer.id == 7);
    CHECK(std::strcmp(response.invites[0].peer.username.data(), "Bob_Net") == 0);

    CHECK(envelope.Assign(
        200,
        "{\"friend\":{\"account\":{\"id\":7,\"username\":\"Bob_Net\"},"
        "\"since\":1700000002}}"));
    CHECK(account::ParseResponse(
              account::Operation::AcceptInvite, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_friend);
    CHECK(response.friend_account.id == 7);
    CHECK(response.friend_since == 1700000002);

    CHECK(envelope.Assign(
        200,
        "{\"friends\":["
        "{\"account\":{\"id\":9,\"username\":\"Carol\"},\"since\":1700000003},"
        "{\"account\":{\"id\":7,\"username\":\"Bob_Net\"},\"since\":1700000004}]}"));
    CHECK(account::ParseResponse(
              account::Operation::ListFriends, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.friend_count == 2);
    CHECK(response.friends[1].account.id == 7);
    CHECK(std::strcmp(response.friends[1].account.username.data(), "Bob_Net") == 0);
    CHECK(response.friends[1].since == 1700000004);

    CHECK(envelope.Assign(
        201,
        "{\"invitation\":{\"id\":31,"
        "\"sender\":{\"id\":42,\"username\":\"Alice_Net\"},"
        "\"room_code\":\"ABC234\",\"expires_at\":1700000300}}"));
    CHECK(account::ParseResponse(
              account::Operation::SendGameInvite, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_game_invite);
    CHECK(response.game_invite.id == 31);
    CHECK(response.game_invite.sender.id == 42);
    CHECK(std::strcmp(response.game_invite.room_code.data(), "ABC234") == 0);
    CHECK(response.game_invite.expires_at == 1700000300);

    CHECK(envelope.Assign(
        200,
        "{\"invitations\":["
        "{\"id\":32,\"sender\":{\"id\":7,\"username\":\"Bob_Net\"},"
        "\"room_code\":\"XYZ789\",\"expires_at\":1700000301}]}"));
    CHECK(account::ParseResponse(
              account::Operation::ListGameInvites, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.game_invite_count == 1);
    CHECK(response.game_invites[0].id == 32);
    CHECK(response.game_invites[0].sender.id == 7);
    CHECK(std::strcmp(response.game_invites[0].room_code.data(), "XYZ789") == 0);

    CHECK(envelope.Assign(
        200,
        "{\"invitation\":{\"id\":32,"
        "\"sender\":{\"id\":7,\"username\":\"Bob_Net\"},"
        "\"room_code\":\"XYZ789\",\"expires_at\":1700000301}}"));
    CHECK(account::ParseResponse(
              account::Operation::AcceptGameInvite, envelope, &response) ==
          account::ParseResult::Success);
    CHECK(response.has_game_invite);
    CHECK(response.game_invite.id == 32);
    CHECK(std::strcmp(response.game_invite.room_code.data(), "XYZ789") == 0);

    CHECK(envelope.Assign(
        200,
        "{\"grant\":\"host.payload_signature-01\","
        "\"expires_at\":1700000400}"));
    CHECK(account::ParseResponse(
              account::Operation::RequestHostLobbyGrant, envelope,
              &response) == account::ParseResult::Success);
    CHECK(response.has_lobby_grant);
    CHECK(std::strcmp(response.lobby_grant.token.data(),
                      "host.payload_signature-01") == 0);
    CHECK(response.lobby_grant.expires_at == 1700000400);

    CHECK(envelope.Assign(
        200,
        "{\"grant\":\"friends.payload_signature-02\","
        "\"expires_at\":1700000401}"));
    CHECK(account::ParseResponse(
              account::Operation::RequestFriendRoomGrant, envelope,
              &response) == account::ParseResult::Success);
    CHECK(response.has_lobby_grant);
    CHECK(std::strcmp(response.lobby_grant.token.data(),
                      "friends.payload_signature-02") == 0);
    CHECK(response.lobby_grant.expires_at == 1700000401);

    const std::string maximum_grant =
        std::string(account::kMaximumLobbyGrantBytes - 2, 'A') + ".B";
    CHECK(maximum_grant.size() == account::kMaximumLobbyGrantBytes);
    const std::string maximum_body =
        "{\"grant\":\"" + maximum_grant +
        "\",\"expires_at\":1700000401}";
    CHECK(envelope.Assign(200, maximum_body));
    CHECK(account::ParseResponse(
              account::Operation::RequestFriendRoomGrant, envelope,
              &response) == account::ParseResult::Success);
    CHECK(std::string_view(response.lobby_grant.token.data()).size() ==
          account::kMaximumLobbyGrantBytes);

    for (const std::string& grant : {
             std::string("missing-separator"),
             std::string("two.separators.bad"),
             std::string("bad@separator.a"),
             std::string(account::kMaximumLobbyGrantBytes - 1, 'A') +
                 ".B"}) {
        const std::string body =
            "{\"grant\":\"" + grant +
            "\",\"expires_at\":1700000401}";
        CHECK(envelope.Assign(200, body));
        CHECK(account::ParseResponse(
                  account::Operation::RequestFriendRoomGrant, envelope,
                  &response) == account::ParseResult::Malformed);
    }

    CHECK(envelope.Assign(
        503,
        "{\"error\":{\"code\":\"lobby_discovery_unavailable\","
        "\"message\":\"friend-room discovery is unavailable\"}}"));
    CHECK(account::ParseResponse(
              account::Operation::RequestFriendRoomGrant, envelope,
              &response) == account::ParseResult::RemoteError);
    CHECK(response.error == account::ErrorCode::LobbyUnavailable);

    CHECK(envelope.Assign(
        401,
        "{\"error\":{\"code\":\"invalid_credentials\","
        "\"message\":\"invalid username or password\"}}"));
    CHECK(account::ParseResponse(
              account::Operation::Login, envelope, &response) ==
          account::ParseResult::RemoteError);
    CHECK(response.error == account::ErrorCode::InvalidCredentials);

    CHECK(envelope.Assign(
        200,
        "{\"account\":{\"id\":42,\"username\":\"Alice_Net\"},"
        "\"token\":\"abc\"}"));
    CHECK(account::ParseResponse(
              account::Operation::Login, envelope, &response) ==
          account::ParseResult::Malformed);

    const std::string too_large(account::kMaximumResponseBytes + 1, 'x');
    CHECK(!envelope.Assign(200, too_large));
    return 0;
}

int main() {
    if (Persistence() != 0) return 1;
    if (Requests() != 0) return 1;
    if (Responses() != 0) return 1;
    return 0;
}
'''


class NetplayAccountCppTests(unittest.TestCase):
    def test_public_account_store_and_http_model(self):
        with tempfile.TemporaryDirectory(prefix="netplay-account-cpp-") as temp:
            root = pathlib.Path(temp)
            source = root / "driver.cpp"
            source.write_text(DRIVER, encoding="utf-8")
            binary = root / "driver"
            built = subprocess.run(
                [
                    "c++",
                    "-std=c++17",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-pedantic",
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
                text=True,
                capture_output=True,
            )
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run(
                [str(binary)],
                text=True,
                capture_output=True,
                timeout=5,
            )
            self.assertEqual(ran.returncode, 0, ran.stderr)


if __name__ == "__main__":
    unittest.main()
