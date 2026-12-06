#pragma once

#include "netplay_account_store.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string_view>

namespace isaac::runtime::netplay_account {

// These public models contain no production hostname, database path, token,
// certificate, or TLS pin. The matching public HTTP adapter is
// tools/netplay_accounts_http.py; deployment configuration stays private.
inline constexpr char kRegisterPath[] = "/v1/netplay/register";
inline constexpr char kLoginPath[] = "/v1/netplay/login";
inline constexpr char kMePath[] = "/v1/netplay/me";
inline constexpr char kLogoutPath[] = "/v1/netplay/logout";
inline constexpr char kSearchPath[] = "/v1/netplay/search?username=";
inline constexpr char kInvitesPath[] = "/v1/netplay/invites";
inline constexpr char kIncomingInvitesPath[] =
    "/v1/netplay/invites?direction=incoming";
inline constexpr char kInviteAcceptPrefix[] = "/v1/netplay/invites/";
inline constexpr char kInviteAcceptSuffix[] = "/accept";
inline constexpr char kFriendsPath[] = "/v1/netplay/friends";
inline constexpr char kGameInvitesPath[] = "/v1/netplay/game-invites";
inline constexpr char kGameInviteAcceptPrefix[] =
    "/v1/netplay/game-invites/";
inline constexpr char kGameInviteAcceptSuffix[] = "/accept";
inline constexpr char kHostLobbyGrantPath[] =
    "/v1/netplay/lobby-grant?host=true";
inline constexpr char kFriendRoomGrantPath[] =
    "/v1/netplay/friend-rooms";

inline constexpr std::size_t kMinimumPasswordCharacters = 8;
inline constexpr std::size_t kMaximumPasswordCharacters = 256;
inline constexpr std::size_t kMaximumPasswordBytes = 1024;
inline constexpr std::size_t kMaximumRequestBytes = 8 * 1024;
inline constexpr std::size_t kMaximumRequestTargetBytes = 256;
inline constexpr std::size_t kMaximumResponseBytes = 4 * 1024;
inline constexpr std::size_t kMaximumAuthorizationBytes =
    kMaximumTokenBytes + sizeof("Bearer ") - 1 + 1;
inline constexpr std::size_t kMaximumErrorCodeBytes = 64;
inline constexpr std::size_t kMaximumErrorMessageBytes = 256;
inline constexpr std::size_t kMaximumSocialItems = 32;
inline constexpr std::size_t kMaximumLobbyGrantBytes = 480;

enum class Operation : std::uint8_t {
    Register,
    Login,
    Me,
    Logout,
    Search,
    SendInvite,
    ListIncomingInvites,
    AcceptInvite,
    ListFriends,
    SendGameInvite,
    ListGameInvites,
    AcceptGameInvite,
    RequestHostLobbyGrant,
    RequestFriendRoomGrant,
};

enum class Method : std::uint8_t {
    Get,
    Post,
};

enum class BuildResult : std::uint8_t {
    Ok,
    InvalidOperation,
    InvalidUsername,
    InvalidPassword,
    InvalidToken,
    InvalidInviteId,
    InvalidRoomCode,
    BodyTooLarge,
};

enum class ParseResult : std::uint8_t {
    Success,
    RemoteError,
    Malformed,
    UnexpectedStatus,
};

enum class ErrorCode : std::uint8_t {
    None,
    InvalidRequest,
    AccountExists,
    InvalidCredentials,
    InvalidToken,
    AuthenticationRequired,
    AccountNotFound,
    SelfInvite,
    InviteAlreadyPending,
    InviteNotFound,
    FriendshipExists,
    ServerBusy,
    InternalError,
    LobbyUnavailable,
    Unknown,
};

struct Request {
    Operation operation{Operation::Register};
    Method method{Method::Post};
    bool authenticated{};
    std::array<char, kMaximumAuthorizationBytes> authorization{};
    std::array<char, kMaximumRequestTargetBytes> target{};
    std::array<char, kMaximumRequestBytes> body{};
    std::size_t body_size{};

    [[nodiscard]] std::string_view Body() const noexcept {
        return {body.data(), body_size};
    }

    [[nodiscard]] const char* Path() const noexcept {
        return target.data();
    }
};

struct InviteSummary {
    std::uint64_t id{};
    Account peer{};
};

struct FriendSummary {
    Account account{};
    std::int64_t since{};
};

struct GameInvite {
    std::uint64_t id{};
    Account sender{};
    std::array<char, 7> room_code{};
    std::int64_t expires_at{};
};

struct LobbyGrant {
    std::array<char, kMaximumLobbyGrantBytes + 1> token{};
    std::int64_t expires_at{};
};

struct ResponseEnvelope {
    unsigned http_status{};
    std::array<char, kMaximumResponseBytes> body{};
    std::size_t body_size{};

    [[nodiscard]] bool Assign(
        unsigned status, std::string_view value) noexcept {
        if (status < 100 || status > 599 ||
            value.size() > body.size()) {
            return false;
        }
        http_status = status;
        body_size = value.size();
        if (value.data() == body.data()) {
            if (body_size < body.size())
                std::memset(body.data() + body_size, 0,
                            body.size() - body_size);
            return true;
        }
        body.fill(0);
        if (body_size)
            std::memcpy(body.data(), value.data(), body_size);
        return true;
    }

    [[nodiscard]] std::string_view Body() const noexcept {
        return {body.data(), body_size};
    }
};

struct Response {
    unsigned http_status{};
    bool has_account{};
    bool has_token{};
    Session session{};
    std::uint64_t invite_count{};
    std::array<InviteSummary, kMaximumSocialItems> invites{};
    bool has_friend{};
    Account friend_account{};
    std::int64_t friend_since{};
    std::uint64_t friend_count{};
    std::array<FriendSummary, kMaximumSocialItems> friends{};
    bool has_game_invite{};
    GameInvite game_invite{};
    std::uint64_t game_invite_count{};
    std::array<GameInvite, kMaximumSocialItems> game_invites{};
    bool has_lobby_grant{};
    LobbyGrant lobby_grant{};
    ErrorCode error{ErrorCode::None};
    std::array<char, kMaximumErrorCodeBytes> error_code{};
    std::array<char, kMaximumErrorMessageBytes> error_message{};
};

namespace detail {

[[nodiscard]] inline bool RoomCodeValid(
    std::string_view roomCode) noexcept {
    if (roomCode.size() != 6) return false;
    for (const char value : roomCode) {
        if (!IsAsciiAlpha(value) && !IsAsciiDigit(value))
            return false;
        if (value >= 'a' && value <= 'z')
            return false;
    }
    return true;
}

[[nodiscard]] inline bool LobbyGrantValid(
    std::string_view grant) noexcept {
    if (grant.empty() ||
        grant.size() > kMaximumLobbyGrantBytes) {
        return false;
    }
    bool separator = false;
    for (const char value : grant) {
        if (value == '.') {
            if (separator) return false;
            separator = true;
            continue;
        }
        if (!IsAsciiAlpha(value) && !IsAsciiDigit(value) &&
            value != '-' && value != '_') {
            return false;
        }
    }
    return separator && grant.front() != '.' &&
           grant.back() != '.';
}

[[nodiscard]] inline bool PasswordValid(
    std::string_view password) noexcept {
    if (password.size() < kMinimumPasswordCharacters ||
        password.size() > kMaximumPasswordBytes) {
        return false;
    }
    std::size_t characters = 0;
    for (std::size_t index = 0; index < password.size();) {
        const auto first =
            static_cast<unsigned char>(password[index++]);
        std::uint32_t code = first;
        std::size_t continuation = 0;
        std::uint32_t minimum = 0;
        if (first < 0x80) {
            ++characters;
        } else {
            if (first >= 0xC2 && first <= 0xDF) {
                continuation = 1;
                code = first & 0x1F;
                minimum = 0x80;
            } else if (first >= 0xE0 && first <= 0xEF) {
                continuation = 2;
                code = first & 0x0F;
                minimum = 0x800;
            } else if (first >= 0xF0 && first <= 0xF4) {
                continuation = 3;
                code = first & 0x07;
                minimum = 0x10000;
            } else {
                return false;
            }
            if (continuation > password.size() - index)
                return false;
            for (std::size_t part = 0; part < continuation; ++part) {
                const auto next =
                    static_cast<unsigned char>(password[index++]);
                if ((next & 0xC0) != 0x80)
                    return false;
                code = (code << 6) | (next & 0x3F);
            }
            if (code < minimum || code > 0x10FFFF ||
                (code >= 0xD800 && code <= 0xDFFF)) {
                return false;
            }
            ++characters;
        }
        if (characters > kMaximumPasswordCharacters)
            return false;
    }
    return characters >= kMinimumPasswordCharacters;
}

class JsonCursor {
public:
    explicit JsonCursor(std::string_view input) noexcept : input_(input) {}

    void Space() noexcept {
        while (position_ < input_.size()) {
            const char value = input_[position_];
            if (value != ' ' && value != '\t' &&
                value != '\r' && value != '\n') {
                break;
            }
            ++position_;
        }
    }

    [[nodiscard]] bool Done() noexcept {
        Space();
        return position_ == input_.size();
    }

    [[nodiscard]] bool Take(char expected) noexcept {
        Space();
        if (position_ >= input_.size() ||
            input_[position_] != expected) {
            return false;
        }
        ++position_;
        return true;
    }

    [[nodiscard]] bool Peek(char expected) noexcept {
        Space();
        return position_ < input_.size() &&
               input_[position_] == expected;
    }

    template <std::size_t Size>
    [[nodiscard]] bool String(
        std::array<char, Size>& output) noexcept {
        Space();
        output.fill(0);
        if (position_ >= input_.size() || input_[position_++] != '"')
            return false;

        std::size_t used = 0;
        while (position_ < input_.size()) {
            char value = input_[position_++];
            if (value == '"') {
                if (used == output.size())
                    return false;
                output[used] = 0;
                return true;
            }
            if (value == '\\') {
                if (position_ >= input_.size())
                    return false;
                const char escape = input_[position_++];
                switch (escape) {
                case '"': value = '"'; break;
                case '\\': value = '\\'; break;
                case '/': value = '/'; break;
                case 'b': value = '\b'; break;
                case 'f': value = '\f'; break;
                case 'n': value = '\n'; break;
                case 'r': value = '\r'; break;
                case 't': value = '\t'; break;
                case 'u': {
                    if (position_ > input_.size() - 4)
                        return false;
                    unsigned code = 0;
                    for (unsigned digit = 0; digit < 4; ++digit) {
                        const char hex = input_[position_++];
                        code <<= 4;
                        if (hex >= '0' && hex <= '9')
                            code |= static_cast<unsigned>(hex - '0');
                        else if (hex >= 'a' && hex <= 'f')
                            code |= static_cast<unsigned>(hex - 'a' + 10);
                        else if (hex >= 'A' && hex <= 'F')
                            code |= static_cast<unsigned>(hex - 'A' + 10);
                        else
                            return false;
                    }
                    if (code == 0 || code > 0x7F)
                        return false;
                    value = static_cast<char>(code);
                    break;
                }
                default:
                    return false;
                }
            }
            const auto byte = static_cast<unsigned char>(value);
            if (byte < 0x20 || byte >= 0x7F ||
                used + 1 >= output.size()) {
                return false;
            }
            output[used++] = value;
        }
        return false;
    }

    [[nodiscard]] bool Unsigned(std::uint64_t& output) noexcept {
        Space();
        if (position_ >= input_.size() ||
            input_[position_] < '0' ||
            input_[position_] > '9') {
            return false;
        }
        std::uint64_t value = 0;
        while (position_ < input_.size() &&
               input_[position_] >= '0' &&
               input_[position_] <= '9') {
            const unsigned digit =
                static_cast<unsigned>(input_[position_] - '0');
            if (value > (UINT64_MAX - digit) / 10)
                return false;
            value = value * 10 + digit;
            ++position_;
        }
        output = value;
        return true;
    }

private:
    std::string_view input_;
    std::size_t position_{};
};

[[nodiscard]] inline bool ParseAccount(
    JsonCursor& cursor, Account& account) noexcept {
    if (!cursor.Take('{')) return false;
    bool has_id = false;
    bool has_username = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) == "id") {
            if (has_id || !cursor.Unsigned(account.id) ||
                account.id == 0) {
                return false;
            }
            has_id = true;
        } else if (std::string_view(key.data()) == "username") {
            if (has_username ||
                !cursor.String(account.username)) {
                return false;
            }
            has_username = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return has_id && has_username &&
           ValidUsername(std::string_view(account.username.data()));
}

[[nodiscard]] inline bool ParseAuth(
    std::string_view body, Session& session) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_account = false;
    bool has_token = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) == "account") {
            if (has_account ||
                !ParseAccount(cursor, session.account)) {
                return false;
            }
            has_account = true;
        } else if (std::string_view(key.data()) == "token") {
            if (has_token ||
                !cursor.String(session.token)) {
                return false;
            }
            has_token = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return cursor.Done() && has_account && has_token &&
           ValidToken(std::string_view(session.token.data()));
}

[[nodiscard]] inline bool ParseMe(
    std::string_view body, Account& account) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_account = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "account" ||
            has_account || !ParseAccount(cursor, account)) {
            return false;
        }
        has_account = true;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return cursor.Done() && has_account;
}

[[nodiscard]] inline bool ParseInviteObject(
    JsonCursor& cursor, bool incoming,
    InviteSummary& invite) noexcept {
    if (!cursor.Take('{')) return false;
    Account sender{};
    Account recipient{};
    std::array<char, 16> direction{};
    std::array<char, 16> status{};
    bool has_id = false;
    bool has_sender = false;
    bool has_recipient = false;
    bool has_direction = false;
    bool has_status = false;
    bool has_created_at = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 24> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        const std::string_view name(key.data());
        if (name == "id") {
            if (has_id || !cursor.Unsigned(invite.id) ||
                invite.id == 0) {
                return false;
            }
            has_id = true;
        } else if (name == "sender") {
            if (has_sender || !ParseAccount(cursor, sender))
                return false;
            has_sender = true;
        } else if (name == "recipient") {
            if (has_recipient || !ParseAccount(cursor, recipient))
                return false;
            has_recipient = true;
        } else if (name == "direction") {
            if (has_direction || !cursor.String(direction))
                return false;
            has_direction = true;
        } else if (name == "status") {
            if (has_status || !cursor.String(status))
                return false;
            has_status = true;
        } else if (name == "created_at") {
            std::uint64_t createdAt = 0;
            if (has_created_at || !cursor.Unsigned(createdAt))
                return false;
            has_created_at = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    if (!has_id || !has_sender || !has_recipient ||
        !has_direction || !has_status || !has_created_at) {
        return false;
    }
    const std::string_view directionText(direction.data());
    if ((incoming && directionText != "incoming") ||
        (!incoming && directionText != "outgoing") ||
        std::string_view(status.data()) != "pending") {
        return false;
    }
    invite.peer = incoming ? sender : recipient;
    return invite.peer.id != 0 &&
           ValidUsername(std::string_view(invite.peer.username.data()));
}

[[nodiscard]] inline bool ParseFriendObject(
    JsonCursor& cursor, Account& account,
    std::int64_t& since) noexcept {
    if (!cursor.Take('{')) return false;
    bool has_account = false;
    bool has_since = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) == "account") {
            if (has_account || !ParseAccount(cursor, account))
                return false;
            has_account = true;
        } else if (std::string_view(key.data()) == "since") {
            std::uint64_t value = 0;
            if (has_since || !cursor.Unsigned(value) ||
                value > static_cast<std::uint64_t>(INT64_MAX)) {
                return false;
            }
            since = static_cast<std::int64_t>(value);
            has_since = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return has_account && has_since;
}

[[nodiscard]] inline bool ParseSendInvite(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_invite = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "invite" ||
            has_invite ||
            !ParseInviteObject(cursor, false, response.invites[0])) {
            return false;
        }
        has_invite = true;
        response.invite_count = 1;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return cursor.Done() && has_invite;
}

[[nodiscard]] inline bool ParseIncomingInvites(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_invites = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "invites" || has_invites ||
            !cursor.Take('[')) {
            return false;
        }
        has_invites = true;
        bool array_closed = false;
        while (!cursor.Peek(']')) {
            if (response.invite_count >= response.invites.size() ||
                !ParseInviteObject(
                    cursor, true,
                    response.invites[response.invite_count])) {
                return false;
            }
            ++response.invite_count;
            if (cursor.Take(',')) {
                if (cursor.Peek(']')) return false;
                continue;
            }
            if (!cursor.Take(']'))
                return false;
            array_closed = true;
            break;
        }
        if (!array_closed && !cursor.Take(']')) return false;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return cursor.Done() && has_invites;
}

[[nodiscard]] inline bool ParseAcceptInvite(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_friend = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "friend" ||
            has_friend ||
            !ParseFriendObject(
                cursor, response.friend_account,
                response.friend_since)) {
            return false;
        }
        has_friend = true;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    response.has_friend = cursor.Done() && has_friend;
    return response.has_friend;
}

[[nodiscard]] inline bool ParseFriends(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_friends = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "friends" || has_friends ||
            !cursor.Take('[')) {
            return false;
        }
        has_friends = true;
        bool array_closed = false;
        while (!cursor.Peek(']')) {
            if (response.friend_count >= response.friends.size())
                return false;
            auto& friendEntry =
                response.friends[response.friend_count];
            if (!ParseFriendObject(
                    cursor, friendEntry.account,
                    friendEntry.since)) {
                return false;
            }
            ++response.friend_count;
            if (cursor.Take(',')) {
                if (cursor.Peek(']')) return false;
                continue;
            }
            if (!cursor.Take(']'))
                return false;
            array_closed = true;
            break;
        }
        if (!array_closed && !cursor.Take(']')) return false;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return cursor.Done() && has_friends;
}

[[nodiscard]] inline bool ParseGameInviteObject(
    JsonCursor& cursor, GameInvite& invite) noexcept {
    if (!cursor.Take('{')) return false;
    bool has_id = false;
    bool has_sender = false;
    bool has_room_code = false;
    bool has_expires_at = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 24> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        const std::string_view name(key.data());
        if (name == "id") {
            if (has_id || !cursor.Unsigned(invite.id) ||
                invite.id == 0) {
                return false;
            }
            has_id = true;
        } else if (name == "sender") {
            if (has_sender || !ParseAccount(cursor, invite.sender))
                return false;
            has_sender = true;
        } else if (name == "room_code") {
            if (has_room_code ||
                !cursor.String(invite.room_code) ||
                !RoomCodeValid(invite.room_code.data())) {
                return false;
            }
            has_room_code = true;
        } else if (name == "expires_at") {
            std::uint64_t value = 0;
            if (has_expires_at || !cursor.Unsigned(value) ||
                value > static_cast<std::uint64_t>(INT64_MAX)) {
                return false;
            }
            invite.expires_at = static_cast<std::int64_t>(value);
            has_expires_at = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return has_id && has_sender && has_room_code &&
           has_expires_at;
}

[[nodiscard]] inline bool ParseGameInvite(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_invitation = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 24> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "invitation" ||
            has_invitation ||
            !ParseGameInviteObject(cursor, response.game_invite)) {
            return false;
        }
        has_invitation = true;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    response.has_game_invite = cursor.Done() && has_invitation;
    return response.has_game_invite;
}

[[nodiscard]] inline bool ParseGameInvites(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_invitations = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 24> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "invitations" ||
            has_invitations || !cursor.Take('[')) {
            return false;
        }
        has_invitations = true;
        bool array_closed = false;
        while (!cursor.Peek(']')) {
            if (response.game_invite_count >=
                    response.game_invites.size() ||
                !ParseGameInviteObject(
                    cursor,
                    response.game_invites[response.game_invite_count])) {
                return false;
            }
            ++response.game_invite_count;
            if (cursor.Take(',')) {
                if (cursor.Peek(']')) return false;
                continue;
            }
            if (!cursor.Take(']'))
                return false;
            array_closed = true;
            break;
        }
        if (!array_closed && !cursor.Take(']')) return false;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return cursor.Done() && has_invitations;
}

[[nodiscard]] inline bool ParseLobbyGrant(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_grant = false;
    bool has_expires_at = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 24> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        const std::string_view name(key.data());
        if (name == "grant") {
            if (has_grant ||
                !cursor.String(response.lobby_grant.token) ||
                !LobbyGrantValid(
                    response.lobby_grant.token.data())) {
                return false;
            }
            has_grant = true;
        } else if (name == "expires_at") {
            std::uint64_t value = 0;
            if (has_expires_at || !cursor.Unsigned(value) ||
                value == 0 ||
                value > static_cast<std::uint64_t>(INT64_MAX)) {
                return false;
            }
            response.lobby_grant.expires_at =
                static_cast<std::int64_t>(value);
            has_expires_at = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    response.has_lobby_grant =
        cursor.Done() && has_grant && has_expires_at;
    return response.has_lobby_grant;
}

[[nodiscard]] inline ErrorCode MapError(std::string_view code) noexcept {
    if (code == "invalid_request") return ErrorCode::InvalidRequest;
    if (code == "invalid_query") return ErrorCode::InvalidRequest;
    if (code == "account_exists") return ErrorCode::AccountExists;
    if (code == "invalid_credentials") return ErrorCode::InvalidCredentials;
    if (code == "invalid_token") return ErrorCode::InvalidToken;
    if (code == "authentication_required")
        return ErrorCode::AuthenticationRequired;
    if (code == "account_not_found") return ErrorCode::AccountNotFound;
    if (code == "self_invite") return ErrorCode::SelfInvite;
    if (code == "invite_already_pending")
        return ErrorCode::InviteAlreadyPending;
    if (code == "invite_not_found") return ErrorCode::InviteNotFound;
    if (code == "friendship_exists") return ErrorCode::FriendshipExists;
    if (code == "server_busy") return ErrorCode::ServerBusy;
    if (code == "internal_error") return ErrorCode::InternalError;
    if (code == "lobby_discovery_unavailable")
        return ErrorCode::LobbyUnavailable;
    return ErrorCode::Unknown;
}

[[nodiscard]] inline bool ParseErrorObject(
    JsonCursor& cursor, Response& response) noexcept {
    if (!cursor.Take('{')) return false;
    bool has_code = false;
    bool has_message = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) == "code") {
            if (has_code || !cursor.String(response.error_code))
                return false;
            has_code = true;
        } else if (std::string_view(key.data()) == "message") {
            if (has_message || !cursor.String(response.error_message))
                return false;
            has_message = true;
        } else {
            return false;
        }
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    return has_code && has_message &&
           response.error_code[0] != 0 &&
           response.error_message[0] != 0;
}

[[nodiscard]] inline bool ParseError(
    std::string_view body, Response& response) noexcept {
    JsonCursor cursor(body);
    if (!cursor.Take('{')) return false;
    bool has_error = false;
    bool closed = false;
    while (!cursor.Peek('}')) {
        std::array<char, 16> key{};
        if (!cursor.String(key) || !cursor.Take(':'))
            return false;
        if (std::string_view(key.data()) != "error" ||
            has_error || !ParseErrorObject(cursor, response)) {
            return false;
        }
        has_error = true;
        if (cursor.Take(',')) {
            if (cursor.Peek('}')) return false;
            continue;
        }
        if (!cursor.Take('}'))
            return false;
        closed = true;
        break;
    }
    if (!closed && !cursor.Take('}')) return false;
    if (!cursor.Done() || !has_error)
        return false;
    response.error = MapError(
        std::string_view(response.error_code.data()));
    return true;
}

template <std::size_t Size>
[[nodiscard]] inline bool Append(
    std::array<char, Size>& output, std::size_t& size,
    std::string_view value) noexcept {
    if (value.size() > output.size() - size)
        return false;
    if (value.size())
        std::memcpy(output.data() + size, value.data(), value.size());
    size += value.size();
    return true;
}

template <std::size_t Size>
[[nodiscard]] inline bool AppendEscaped(
    std::array<char, Size>& output, std::size_t& size,
    std::string_view value) noexcept {
    constexpr char hex[] = "0123456789abcdef";
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            const char escaped[2] = {'\\', character};
            if (!Append(output, size, std::string_view(escaped, 2)))
                return false;
        } else if (character == '\b') {
            if (!Append(output, size, "\\b")) return false;
        } else if (character == '\f') {
            if (!Append(output, size, "\\f")) return false;
        } else if (character == '\n') {
            if (!Append(output, size, "\\n")) return false;
        } else if (character == '\r') {
            if (!Append(output, size, "\\r")) return false;
        } else if (character == '\t') {
            if (!Append(output, size, "\\t")) return false;
        } else if (byte < 0x20) {
            const char escaped[6] = {
                '\\', 'u', '0', '0',
                hex[byte >> 4], hex[byte & 0x0F]};
            if (!Append(output, size, std::string_view(escaped, 6)))
                return false;
        } else {
            if (!Append(output, size, std::string_view(&character, 1)))
                return false;
        }
    }
    return true;
}

[[nodiscard]] inline bool SetTarget(
    Request& request, std::string_view value) noexcept {
    if (value.size() >= request.target.size() || value.empty())
        return false;
    std::memcpy(request.target.data(), value.data(), value.size());
    request.target[value.size()] = 0;
    return true;
}

[[nodiscard]] inline bool SetAuthorization(
    Request& request, std::string_view token) noexcept {
    if (!ValidToken(token)) return false;
    std::size_t size = 0;
    if (!Append(request.authorization, size, "Bearer ") ||
        !Append(request.authorization, size, token)) {
        return false;
    }
    request.authenticated = true;
    return true;
}

[[nodiscard]] inline unsigned ExpectedStatus(
    Operation operation) noexcept {
    switch (operation) {
    case Operation::Register: return 201;
    case Operation::Login: return 200;
    case Operation::Me: return 200;
    case Operation::Logout: return 204;
    case Operation::Search: return 200;
    case Operation::SendInvite: return 201;
    case Operation::ListIncomingInvites: return 200;
    case Operation::AcceptInvite: return 200;
    case Operation::ListFriends: return 200;
    case Operation::SendGameInvite: return 201;
    case Operation::ListGameInvites: return 200;
    case Operation::AcceptGameInvite: return 200;
    case Operation::RequestHostLobbyGrant: return 200;
    case Operation::RequestFriendRoomGrant: return 200;
    }
    return 0;
}

} // namespace detail

[[nodiscard]] inline BuildResult BuildRequest(
    Request* request, Operation operation,
    std::string_view username = {},
    std::string_view password = {},
    std::string_view token = {},
    std::uint64_t invite_id = 0,
    std::string_view room_code = {}) noexcept {
    if (!request) return BuildResult::InvalidOperation;
    *request = Request{};
    request->operation = operation;
    if (operation != Operation::SendGameInvite &&
        !room_code.empty()) {
        *request = Request{};
        return BuildResult::InvalidRoomCode;
    }

    switch (operation) {
    case Operation::Register:
    case Operation::Login:
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        request->method = Method::Post;
        if (!ValidUsername(username)) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!detail::PasswordValid(password)) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!token.empty()) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        if (!detail::SetTarget(
                *request,
                operation == Operation::Register
                    ? std::string_view(kRegisterPath)
                    : std::string_view(kLoginPath))) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        if (!detail::Append(
                request->body, request->body_size,
                "{\"username\":\"") ||
            !detail::AppendEscaped(
                request->body, request->body_size, username) ||
            !detail::Append(
                request->body, request->body_size,
                "\",\"password\":\"") ||
            !detail::AppendEscaped(
                request->body, request->body_size, password) ||
            !detail::Append(
                request->body, request->body_size, "\"}")) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        break;
    case Operation::Me:
    case Operation::Logout:
    case Operation::ListIncomingInvites:
    case Operation::ListFriends:
    case Operation::ListGameInvites: {
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        request->method =
            (operation == Operation::Me ||
             operation == Operation::ListIncomingInvites ||
             operation == Operation::ListFriends ||
             operation == Operation::ListGameInvites)
                ? Method::Get
                : Method::Post;
        if (!username.empty()) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!detail::SetAuthorization(*request, token)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        const char* target = "";
        if (operation == Operation::Me) target = kMePath;
        if (operation == Operation::Logout) target = kLogoutPath;
        if (operation == Operation::ListIncomingInvites)
            target = kIncomingInvitesPath;
        if (operation == Operation::ListFriends)
            target = kFriendsPath;
        if (operation == Operation::ListGameInvites)
            target = kGameInvitesPath;
        if (!detail::SetTarget(*request, target)) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        request->body_size = 0;
        break;
    }
    case Operation::RequestFriendRoomGrant: {
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!username.empty()) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!detail::SetAuthorization(*request, token) ||
            !detail::SetTarget(*request, kFriendRoomGrantPath)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        request->method = Method::Get;
        break;
    }
    case Operation::RequestHostLobbyGrant:
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!username.empty()) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!detail::SetAuthorization(*request, token) ||
            !detail::SetTarget(*request, kHostLobbyGrantPath)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        request->method = Method::Post;
        if (!detail::Append(
                request->body, request->body_size, "{}")) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        break;
    case Operation::Search: {
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!ValidUsername(username)) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!detail::SetAuthorization(*request, token)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        request->method = Method::Get;
        std::size_t targetSize = 0;
        if (!detail::Append(
                request->target, targetSize, kSearchPath) ||
            !detail::Append(request->target, targetSize, username)) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        request->target[targetSize] = 0;
        break;
    }
    case Operation::SendInvite:
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!ValidUsername(username)) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!detail::SetAuthorization(*request, token) ||
            !detail::SetTarget(*request, kInvitesPath)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        request->method = Method::Post;
        if (!detail::Append(
                request->body, request->body_size,
                "{\"username\":\"") ||
            !detail::AppendEscaped(
                request->body, request->body_size, username) ||
            !detail::Append(
                request->body, request->body_size, "\"}")) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        break;
    case Operation::SendGameInvite:
        if (invite_id != 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!ValidUsername(username)) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (!detail::RoomCodeValid(room_code)) {
            *request = Request{};
            return BuildResult::InvalidRoomCode;
        }
        if (!detail::SetAuthorization(*request, token)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        if (!detail::SetTarget(*request, kGameInvitesPath)) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        request->method = Method::Post;
        if (!detail::Append(
                request->body, request->body_size,
                "{\"username\":\"") ||
            !detail::AppendEscaped(
                request->body, request->body_size, username) ||
            !detail::Append(
                request->body, request->body_size,
                "\",\"room_code\":\"") ||
            !detail::Append(
                request->body, request->body_size, room_code) ||
            !detail::Append(
                request->body, request->body_size, "\"}")) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        break;
    case Operation::AcceptInvite: {
        if (!username.empty()) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (invite_id == 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!detail::SetAuthorization(*request, token)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        request->method = Method::Post;
        const int written = std::snprintf(
            request->target.data(), request->target.size(),
            "%s%llu%s", kInviteAcceptPrefix,
            static_cast<unsigned long long>(invite_id),
            kInviteAcceptSuffix);
        if (written <= 0 ||
            static_cast<std::size_t>(written) >=
                request->target.size()) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        break;
    }
    case Operation::AcceptGameInvite: {
        if (!username.empty()) {
            *request = Request{};
            return BuildResult::InvalidUsername;
        }
        if (!password.empty()) {
            *request = Request{};
            return BuildResult::InvalidPassword;
        }
        if (invite_id == 0) {
            *request = Request{};
            return BuildResult::InvalidInviteId;
        }
        if (!detail::SetAuthorization(*request, token)) {
            *request = Request{};
            return BuildResult::InvalidToken;
        }
        request->method = Method::Post;
        const int written = std::snprintf(
            request->target.data(), request->target.size(),
            "%s%llu%s", kGameInviteAcceptPrefix,
            static_cast<unsigned long long>(invite_id),
            kGameInviteAcceptSuffix);
        if (written <= 0 ||
            static_cast<std::size_t>(written) >=
                request->target.size()) {
            *request = Request{};
            return BuildResult::BodyTooLarge;
        }
        break;
    }
    default:
        *request = Request{};
        return BuildResult::InvalidOperation;
    }

    if (request->body_size < request->body.size())
        request->body[request->body_size] = 0;
    return BuildResult::Ok;
}

[[nodiscard]] inline ParseResult ParseResponse(
    Operation operation, const ResponseEnvelope& envelope,
    Response* response) noexcept {
    if (!response) return ParseResult::Malformed;
    *response = Response{};
    response->http_status = envelope.http_status;
    response->error = ErrorCode::None;
    const auto body = envelope.Body();

    if (envelope.http_status >= 400) {
        if (!detail::ParseError(body, *response))
            return ParseResult::Malformed;
        return ParseResult::RemoteError;
    }
    if (envelope.http_status != detail::ExpectedStatus(operation))
        return ParseResult::UnexpectedStatus;

    switch (operation) {
    case Operation::Register:
    case Operation::Login:
        if (!detail::ParseAuth(body, response->session))
            return ParseResult::Malformed;
        response->has_account = true;
        response->has_token = true;
        break;
    case Operation::Me:
    case Operation::Search:
        if (!detail::ParseMe(body, response->session.account))
            return ParseResult::Malformed;
        response->has_account = true;
        break;
    case Operation::Logout:
        if (!body.empty())
            return ParseResult::Malformed;
        break;
    case Operation::SendInvite:
        if (!detail::ParseSendInvite(body, *response))
            return ParseResult::Malformed;
        break;
    case Operation::ListIncomingInvites:
        if (!detail::ParseIncomingInvites(body, *response))
            return ParseResult::Malformed;
        break;
    case Operation::AcceptInvite:
        if (!detail::ParseAcceptInvite(body, *response))
            return ParseResult::Malformed;
        break;
    case Operation::ListFriends:
        if (!detail::ParseFriends(body, *response))
            return ParseResult::Malformed;
        break;
    case Operation::SendGameInvite:
    case Operation::AcceptGameInvite:
        if (!detail::ParseGameInvite(body, *response))
            return ParseResult::Malformed;
        break;
    case Operation::ListGameInvites:
        if (!detail::ParseGameInvites(body, *response))
            return ParseResult::Malformed;
        break;
    case Operation::RequestHostLobbyGrant:
    case Operation::RequestFriendRoomGrant:
        if (!detail::ParseLobbyGrant(body, *response))
            return ParseResult::Malformed;
        break;
    default:
        return ParseResult::UnexpectedStatus;
    }
    return ParseResult::Success;
}

} // namespace isaac::runtime::netplay_account
