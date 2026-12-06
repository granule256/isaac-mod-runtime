#pragma once

#include "online_frame_sync.hpp"

#include <array>
#include <charconv>
#include <cstdio>
#include <limits>
#include <optional>
#include <string_view>

namespace isaac::runtime::online {

class Session {
public:
    enum class State {
        Closed,
        Greeting,
        Lobby,
        Room,
        Playing,
        Failed,
    };

    struct Run {
        std::uint64_t generation{};
        std::uint32_t seed{};
        unsigned players{};
        std::array<char, 193> relay_ticket{};
        std::uint32_t daily_day{};

        [[nodiscard]] std::string_view Ticket() const noexcept {
            return relay_ticket.data();
        }
    };

    struct SessionStatus {
        State state{State::Closed};
        std::uint64_t current_frame{};
        std::string_view error{};
        std::string_view room_code{};
        std::uint8_t local_slot{};
        std::uint8_t occupant_count{};
        std::array<bool, online_frame_sync::kMaxPlayers> occupied{};
        std::array<bool, online_frame_sync::kMaxPlayers> ready{};
    };

    using Send = bool (*)(void*, std::string_view) noexcept;

    static constexpr unsigned kCurrentServerPlayers = 2;
    static constexpr std::uint64_t kMaximumServerFrame =
        std::numeric_limits<std::uint32_t>::max();

    Session(Send send, void* context) noexcept : send_(send), context_(context) {}

    bool Handshake(std::string_view fingerprint, unsigned protocol = 1) noexcept {
        Close();
        if ((protocol != 1 && protocol != 2) || fingerprint.empty() || fingerprint.size() > 64 ||
            fingerprint.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._:-") !=
                std::string_view::npos)
            return false;

        std::array<char, 73> line{};
        const auto length = std::snprintf(
            line.data(), line.size(), "HELLO %u %.*s", protocol,
            static_cast<int>(fingerprint.size()), fingerprint.data());
        if (length <= 0 || static_cast<std::size_t>(length) >= line.size())
            return false;
        state_ = State::Greeting;
        dailyProtocol_ = protocol == 2;
        return Write({line.data(), static_cast<std::size_t>(length)});
    }

    void Close() noexcept {
        sync_.Stop();
        run_.reset();
        currentFrame_ = 0;
        ready_.fill(false);
        occupied_.fill(false);
        room_.fill(0);
        publicRoomCount_ = 0;
        dailyProtocol_ = false;
        dailyDay_ = 0;
        localSlot_ = 0;
        submitted_ = false;
        leaving_ = false;
        ClearError();
        state_ = State::Closed;
    }

    void Fail() noexcept {
        FailWith("LOCAL_FAILURE");
    }

    bool SendLobby(std::string_view command) noexcept {
        if (state_ != State::Lobby && state_ != State::Room)
            return false;
        if (!Write(command))
            return false;
        if (state_ == State::Room && command == "LEAVE")
            leaving_ = true;
        return true;
    }

    void Receive(std::string_view line) noexcept {
        std::array<std::string_view, 7> args{};
        std::size_t count = 0;
        while (!line.empty() && count < args.size()) {
            const auto separator = line.find(' ');
            args[count++] = line.substr(0, separator);
            if (separator == std::string_view::npos) {
                line = {};
                break;
            }
            line.remove_prefix(separator + 1);
        }
        if (count == 0 || args[0].empty() || !line.empty())
            return;

        const auto command = args[0];
        if (command == "OK") {
            ClearError();
            if (state_ == State::Greeting)
                state_ = State::Lobby;
            else if (state_ == State::Room && leaving_)
                ReturnToLobby();
            return;
        }
        if (command == "ROOMLIST") {
            if (state_ == State::Lobby && count == 2) HandlePublicRooms(args[1]);
            return;
        }
        if (dailyProtocol_ && command == "DAILYLIST") {
            if (state_ == State::Lobby && count == 4 && ParseDay(args[1]))
                HandlePublicRooms(args[3]);
            return;
        }
        if (dailyProtocol_ && command == "DAILYINFO") {
            if (state_ == State::Room && count == 3) dailyDay_ = ParseDay(args[1]);
            return;
        }
        if (dailyProtocol_ && command == "DAILYSEED") return;
        if (command == "PONG")
            return;
        if (command == "ROOM") {
            HandleRoom(args[1], args[2], count);
            return;
        }
        if (command == "PEER") {
            HandlePeer(args[1], args[2], count);
            return;
        }
        if (command == "RUN") {
            if (dailyProtocol_) {
                if (count != 7 || args[5] != "DAILY" || dailyDay_ == 0 ||
                    dailyDay_ != ParseDay(args[6])) {
                    FailWith("DAILY_IDENTITY_MISMATCH");
                    return;
                }
                count = 5;
            }
            HandleRun(args[1], args[2], args[3], args[4], count);
            return;
        }
        if (command == "INPUT") {
            HandleInput(args[1], args[2], args[3], args[4], count);
            return;
        }
        if (command == "DESYNC") {
            HandleDesync(args[1], args[2], count);
            return;
        }
        if (command == "LEFT") {
            HandleLeft(args[1], count);
            return;
        }
        if (command == "ERR") {
            HandleError(args[1], count);
            return;
        }

        SetError("UNEXPECTED_MESSAGE");
    }

    [[nodiscard]] std::optional<Run> TakeRun() noexcept {
        const auto result = run_;
        run_.reset();
        return result;
    }

    bool SubmitPad(online_frame_sync::Pad pad) noexcept {
        if (state_ != State::Playing)
            return false;
        if (submitted_)
            return true;
        if (sync_.LocalTargetFrame() > kMaximumServerFrame) {
            FailWith("FRAME_OUT_OF_RANGE");
            return false;
        }
        if (sync_.SubmitLocalInput(pad) !=
            online_frame_sync::SubmitResult::Accepted) {
            FailWith("LOCAL_INPUT_REJECTED");
            return false;
        }

        std::array<char, 70> line{};
        const int length = std::snprintf(
            line.data(), line.size(), "FRAME %llu %llu %016llx",
            static_cast<unsigned long long>(sync_.Generation()),
            static_cast<unsigned long long>(sync_.LocalTargetFrame()),
            static_cast<unsigned long long>(pad));
        if (length <= 0 || static_cast<std::size_t>(length) >= line.size()) {
            FailWith("FRAME_FORMAT");
            return false;
        }
        submitted_ = Write({line.data(), static_cast<std::size_t>(length)});
        return submitted_;
    }

    [[nodiscard]] bool CanAdvance() const noexcept {
        return sync_.CanAdvance();
    }

    [[nodiscard]] auto Pads() const noexcept {
        return sync_.CurrentInputs();
    }

    bool Advance() noexcept {
        if (sync_.CurrentFrame() >= kMaximumServerFrame) {
            FailWith("FRAME_OUT_OF_RANGE");
            return false;
        }
        if (!sync_.TryAdvance())
            return false;
        currentFrame_ = sync_.CurrentFrame();
        submitted_ = false;
        return true;
    }

    [[nodiscard]] SessionStatus Status() const noexcept {
        return {
            state_,
            currentFrame_,
            ErrorText(),
            RoomCode(),
            static_cast<std::uint8_t>(localSlot_),
            OccupantCount(),
            occupied_,
            ready_,
        };
    }

    [[nodiscard]] std::uint64_t CurrentFrame() const noexcept {
        return currentFrame_;
    }

    [[nodiscard]] std::string_view LastError() const noexcept {
        return ErrorText();
    }

    [[nodiscard]] std::string_view RoomCode() const noexcept {
        return BoundedText(room_);
    }

    [[nodiscard]] unsigned LocalSlot() const noexcept {
        return localSlot_;
    }

    [[nodiscard]] unsigned PublicRoomCount() const noexcept { return publicRoomCount_; }
    [[nodiscard]] std::uint32_t DailyDay() const noexcept { return dailyDay_; }

    [[nodiscard]] std::string_view PublicRoomCode(unsigned index) const noexcept {
        if (index >= publicRoomCount_) return {};
        return {publicRooms_[index].data(), publicRooms_[index].size()};
    }

    [[nodiscard]] bool PeerPresent(unsigned slot) const noexcept {
        return slot < occupied_.size() && occupied_[slot];
    }

    [[nodiscard]] bool PeerReady(unsigned slot) const noexcept {
        return PeerPresent(slot) && ready_[slot];
    }

    [[nodiscard]] std::uint8_t OccupantCount() const noexcept {
        std::uint8_t count = 0;
        for (const bool occupied : occupied_)
            count += occupied ? 1U : 0U;
        return count;
    }

private:
    static std::uint32_t ParseDay(std::string_view text) noexcept {
        if (text.size() != 10 || text[4] != '-' || text[7] != '-') return 0;
        std::uint32_t year{}, month{}, day{};
        if (!Read(text.substr(0, 4), year) || !Read(text.substr(5, 2), month) ||
            !Read(text.substr(8, 2), day) || year < 2000 || month < 1 ||
            month > 12 || day < 1 || day > 31) return 0;
        return year * 10000 + month * 100 + day;
    }

    template <class Integer>
    static bool Read(std::string_view text, Integer& out, int base = 10) noexcept {
        if (text.empty())
            return false;
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, out, base);
        return parsed.ec == std::errc{} && parsed.ptr == end;
    }

    static bool ValidRoomCode(std::string_view code) noexcept {
        return code.size() == 6 &&
               code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") ==
                   std::string_view::npos;
    }

    void HandlePublicRooms(std::string_view codes) noexcept {
        if (codes == "-") {
            publicRoomCount_ = 0;
            return;
        }
        decltype(publicRooms_) rooms{};
        unsigned count = 0;
        while (count < rooms.size()) {
            const auto separator = codes.find(',');
            const auto code = codes.substr(0, separator);
            if (!ValidRoomCode(code)) return;
            code.copy(rooms[count++].data(), 6);
            if (separator == std::string_view::npos) {
                publicRooms_ = rooms;
                publicRoomCount_ = count;
                return;
            }
            codes.remove_prefix(separator + 1);
        }
    }

    void HandleRoom(std::string_view code, std::string_view slot_text,
                    std::size_t count) noexcept {
        unsigned slot = 0;
        if ((state_ != State::Lobby && state_ != State::Room) ||
            count != 3 || !ValidRoomCode(code) ||
            !Read(slot_text, slot) || slot >= kCurrentServerPlayers) {
            FailWith("MALFORMED_ROOM");
            return;
        }

        sync_.Stop();
        run_.reset();
        currentFrame_ = 0;
        submitted_ = false;
        leaving_ = false;
        room_.fill(0);
        for (std::size_t index = 0; index < code.size(); ++index)
            room_[index] = code[index];
        ready_.fill(false);
        occupied_.fill(false);
        localSlot_ = slot;
        occupied_[localSlot_] = true;
        state_ = State::Room;
        ClearError();
    }

    void HandlePeer(std::string_view slot_text, std::string_view ready_text,
                    std::size_t count) noexcept {
        unsigned slot = 0;
        unsigned ready = 0;
        if (state_ != State::Room || count != 3 ||
            !Read(slot_text, slot) || slot >= kCurrentServerPlayers ||
            !Read(ready_text, ready) || ready > 1) {
            FailWith("MALFORMED_PEER");
            return;
        }
        occupied_[slot] = true;
        ready_[slot] = ready != 0;
    }

    void HandleRun(std::string_view generation_text, std::string_view seed_text,
                     std::string_view players_text, std::string_view ticket,
                     std::size_t count) noexcept {
        Run start{};
        std::uint32_t players = 0;
        if (state_ != State::Room || (count != 4 && count != 5) ||
            !Read(generation_text, start.generation) ||
            !Read(seed_text, start.seed) ||
            !Read(players_text, players) || start.generation == 0) {
            FailWith("MALFORMED_RUN");
            return;
        }
        if (count == 5 && (ticket.empty() || ticket.size() >= start.relay_ticket.size() ||
            ticket.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") !=
                std::string_view::npos)) {
            FailWith("MALFORMED_RELAY_TICKET");
            return;
        }
        if (players != kCurrentServerPlayers) {
            FailWith("UNSUPPORTED_PLAYERS");
            return;
        }
        if (sync_.BeginGeneration(
                start.generation, players, localSlot_) !=
            online_frame_sync::BeginResult::Started) {
            FailWith("FRAME_SYNC_START");
            return;
        }
        run_.emplace(static_cast<std::uint64_t>(start.generation),
                     static_cast<std::uint32_t>(start.seed), players);
        if (!ticket.empty()) ticket.copy(run_->relay_ticket.data(), ticket.size());
        run_->daily_day = dailyDay_;
        currentFrame_ = sync_.CurrentFrame();
        submitted_ = false;
        state_ = State::Playing;
        ClearError();
    }

    void HandleInput(std::string_view generation_text, std::string_view frame_text,
                     std::string_view slot_text, std::string_view pad_text,
                     std::size_t count) noexcept {
        online_frame_sync::InputPacket packet{};
        std::uint32_t frame = 0;
        std::uint32_t slot = 0;
        if (state_ != State::Playing || count != 5 ||
            !Read(generation_text, packet.generation) ||
            !Read(frame_text, frame) || !Read(slot_text, slot) ||
            slot >= sync_.PlayerCount() || pad_text.size() != 16 ||
            !Read(pad_text, packet.pad, 16)) {
            FailWith("MALFORMED_INPUT");
            return;
        }

        packet.frame = frame;
        packet.player = static_cast<std::uint8_t>(slot);
        const auto result = sync_.SubmitRemoteInput(packet);
        if (result == online_frame_sync::SubmitResult::ConflictingDuplicate) {
            FailWith("CONFLICTING_INPUT");
        } else if (result == online_frame_sync::SubmitResult::FarFutureFrame) {
            FailWith("FAR_FUTURE_INPUT");
        } else if (result == online_frame_sync::SubmitResult::WrongGeneration) {
            SetError("WRONG_GENERATION_INPUT");
        } else if (result == online_frame_sync::SubmitResult::StaleFrame) {
            SetError("STALE_INPUT");
        }
    }

    void HandleDesync(std::string_view generation_text,
                      std::string_view frame_text,
                      std::size_t count) noexcept {
        std::uint64_t generation = 0;
        std::uint32_t frame = 0;
        if (state_ != State::Playing || count != 3 ||
            !Read(generation_text, generation) ||
            !Read(frame_text, frame)) {
            FailWith("MALFORMED_DESYNC");
            return;
        }
        if (generation == sync_.Generation())
            FailWith("DESYNC");
    }

    void HandleLeft(std::string_view slot_text, std::size_t count) noexcept {
        unsigned slot = 0;
        if ((state_ != State::Room && state_ != State::Playing) ||
            count != 2 || !Read(slot_text, slot) ||
            slot >= kCurrentServerPlayers) {
            FailWith("MALFORMED_LEFT");
            return;
        }
        occupied_[slot] = false;
        ready_[slot] = false;
        if (state_ == State::Playing)
            FailWith("PEER_LEFT");
        else
            SetError("PEER_LEFT");
    }

    void HandleError(std::string_view error, std::size_t count) noexcept {
        if (count != 2 || error.empty()) {
            FailWith("MALFORMED_ERROR");
            return;
        }
        if (error == "SERVER_FULL" || error == "LINE_TOO_LONG" ||
            error == "BAD_ENCODING" || error == "TIMEOUT" ||
            error == "ROOM_CLOSED") {
            FailWith(error);
            return;
        }
        SetError(error);
    }

    bool Write(std::string_view line) noexcept {
        if (send_ != nullptr && send_(context_, line))
            return true;
        FailWith("TRANSPORT");
        return false;
    }

    void FailWith(std::string_view error) noexcept {
        currentFrame_ = sync_.CurrentFrame();
        sync_.Stop();
        run_.reset();
        submitted_ = false;
        SetError(error);
        leaving_ = false;
        state_ = State::Failed;
    }

    void SetError(std::string_view error) noexcept {
        error_.fill(0);
        if (error.empty())
            return;
        if (error.size() >= error_.size()) {
            error = "UNKNOWN_ERROR";
        }
        for (std::size_t index = 0; index < error.size(); ++index)
            error_[index] = error[index];
    }

    void ClearError() noexcept {
        error_.fill(0);
    }

    void ReturnToLobby() noexcept {
        sync_.Stop();
        run_.reset();
        currentFrame_ = 0;
        ready_.fill(false);
        occupied_.fill(false);
        room_.fill(0);
        dailyDay_ = 0;
        localSlot_ = 0;
        submitted_ = false;
        leaving_ = false;
        state_ = State::Lobby;
    }

    [[nodiscard]] std::string_view ErrorText() const noexcept {
        return BoundedText(error_);
    }

    template <std::size_t Size>
    static std::string_view BoundedText(
        const std::array<char, Size>& text) noexcept {
        std::size_t length = 0;
        while (length < text.size() && text[length] != '\0')
            ++length;
        return {text.data(), length};
    }

    Send send_;
    void* context_;
    State state_{State::Closed};
    online_frame_sync::FrameSync sync_{};
    std::optional<Run> run_{};
    std::array<char, 7> room_{};
    // The relay caps ROOMLIST to a 256-byte line, allowing at most 35 codes.
    std::array<std::array<char, 6>, 35> publicRooms_{};
    unsigned publicRoomCount_{};
    std::uint32_t dailyDay_{};
    bool dailyProtocol_{};
    std::array<bool, online_frame_sync::kMaxPlayers> occupied_{};
    std::array<bool, online_frame_sync::kMaxPlayers> ready_{};
    std::array<char, 32> error_{};
    std::uint64_t currentFrame_{};
    unsigned localSlot_{};
    bool submitted_{};
    bool leaving_{};
};

} // namespace isaac::runtime::online
