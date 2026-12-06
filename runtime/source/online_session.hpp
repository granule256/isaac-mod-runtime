#pragma once

#include "online_frame_sync.hpp"
#include "online_latejoin_codec.hpp"
#include "online_lobby_contract.hpp"
#include "online_progression.hpp"

#include <array>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <limits>
#include <optional>
#include <string_view>

namespace isaac::runtime::online {

inline constexpr std::uint32_t
    kOnlineLocalInputDiagnosticMagic = 0x4C495001u;

extern "C" {
// Persists until a subsequent run starts. Word layout:
// 0 magic, 1 SubmitResult, 2 current frame, 3 target frame,
// 4 generation, 5 flags(slot/count/submitted/playing/pending),
// 6 pad low, 7 pad high.
[[gnu::used]] inline std::array<std::uint32_t, 8>
    g_OnlineLocalInputDiagnostics{};
}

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
        std::array<char, 385> relay_ticket{};
        std::uint32_t daily_day{};
        LobbyConfig config{};
        std::array<std::int32_t, 4> characters{};
        std::optional<online_progression::Snapshot> progression{};
        bool progression_eligible{};

        [[nodiscard]] std::string_view Ticket() const noexcept {
            return relay_ticket.data();
        }
    };

    struct RosterTransition {
        std::uint64_t old_generation{};
        std::uint64_t new_generation{};
        std::uint64_t effective_frame{};
        std::size_t player_count{};
        std::size_t local_slot{};
        std::array<std::uint8_t, online_frame_sync::kMaxPlayers>
            old_to_new{};
        std::array<char, 385> relay_ticket{};
    };

    using RosterTransitionHandler =
        bool (*)(const RosterTransition&, void*) noexcept;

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
    using InputCadenceHandler = bool (*)(bool) noexcept;

    static constexpr unsigned kCurrentServerPlayers = 2;
    static constexpr unsigned kFriendRoomsProtocol = 3;
    static constexpr std::size_t kMaximumLobbyProofBytes = 480;
    static constexpr std::uint64_t kMaximumServerFrame =
        std::numeric_limits<std::uint32_t>::max();

    Session(Send send, void* context) noexcept : send_(send), context_(context) {}

    bool SetRosterTransitionHandler(RosterTransitionHandler handler,
                                    void* context) noexcept {
        transitionHandler_ = handler;
        transitionContext_ = context;
        return true;
    }

    bool SetInputCadenceHandler(InputCadenceHandler handler) noexcept {
        if (cadenceActive_)
            return inputCadenceHandler_ == handler;
        inputCadenceHandler_ = handler;
        return true;
    }

    [[nodiscard]] bool InputCadenceHandlerAvailable() const noexcept {
        return inputCadenceHandler_ != nullptr;
    }

    bool Handshake(std::string_view fingerprint, unsigned protocol = 1) noexcept {
        Close();
        if ((protocol != 1 && protocol != 2 &&
             protocol != kFriendRoomsProtocol) ||
            fingerprint.empty() || fingerprint.size() > 64 ||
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
        const bool v5 =
            fingerprint == "switch-179b-input-v5" ||
            fingerprint == "switch-179b-input-v5-daily";
        const bool v6 =
            fingerprint == "switch-179b-input-v6" ||
            fingerprint == "switch-179b-input-v6-daily";
        const bool configured =
            fingerprint == "switch-179b-input-v4" ||
            fingerprint == "switch-179b-input-v4-daily" ||
            v5 || v6;
        if (protocol >= kFriendRoomsProtocol && !configured)
            return false;
        if ((v5 || v6) &&
            transitionHandler_ == nullptr)
            return false;
        state_ = State::Greeting;
        friendRoomsProtocol_ = protocol == kFriendRoomsProtocol;
        // The friends protocol carries both regular and Daily rooms.
        dailyProtocol_ = protocol == 2 ||
            (friendRoomsProtocol_ &&
             (fingerprint == "switch-179b-input-v4-daily" ||
              fingerprint == "switch-179b-input-v5-daily" ||
              fingerprint == "switch-179b-input-v6-daily"));
        transitionProtocol_ = v5 || v6;
        input60Protocol_ = v6;
        configuredProtocol_ = configured;
        return Write({line.data(), static_cast<std::size_t>(length)});
    }

    void Close() noexcept {
        (void)DeactivateInputCadence();
        sync_.Stop();
        run_.reset();
        currentFrame_ = 0;
        ready_.fill(false);
        occupied_.fill(false);
        room_.fill(0);
        publicRoomCount_ = 0;
        listingCount_ = 0;
        config_ = {};
        members_ = {};
        chat_ = {};
        chatNonces_ = {};
        chatSeenNext_ = {};
        chatCount_ = chatNext_ = chatVersion_ = outgoingChatNonce_ = 0;
        dropMasks_ = {};
        dropRequired_ = {};
        configuredProtocol_ = false;
        configuredAvailable_ = false;
        nicknameKnown_ = nicknamePending_ = nicknameAvailable_ = false;
        resetProgressionState();
        lateJoinPending_ = lateJoinAvailable_ = false;
        transitionProtocol_ = false;
        transitionAvailable_ = false;
        input60Protocol_ = false;
        input60Available_ = false;
        friendRoomsProtocol_ = false;
        friendRoomsAvailable_ = false;
        lobbyStatusQueryPending_ = false;
        lobbyStatusKnown_ = false;
        lobbyStatusAvailable_ = false;
        quickSearchAfterStatus_ = false;
        quickSearchResult_.reset();
        authPending_ = false;
        lobbyAuthenticated_ = false;
        lastReform_.reset();
        lastReformTicket_.fill(0);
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
        if ((command == "READY 1" || command == "START") &&
            (progressionCapabilityQueryPending_ ||
             progressionAvailable_) &&
            !progressionUploaded_)
            return false;
        if (!Write(command))
            return false;
        if (state_ == State::Room && command == "LEAVE")
            leaving_ = true;
        return true;
    }

    [[nodiscard]] bool FriendRoomsAvailable() const noexcept {
        return state_ == State::Lobby &&
            friendRoomsProtocol_ &&
            configuredAvailable_ &&
            friendRoomsAvailable_;
    }

    [[nodiscard]] bool LobbyAuthenticated() const noexcept {
        return state_ == State::Lobby && lobbyAuthenticated_;
    }

    bool AuthenticateFriendRooms(
        std::string_view host_grant) noexcept {
        if (!FriendRoomsAvailable() ||
            !ValidLobbyProof(host_grant)) {
            return false;
        }
        std::array<char, kMaximumLobbyProofBytes + 6> command{};
        constexpr std::string_view prefix{"AUTH "};
        prefix.copy(command.data(), prefix.size());
        host_grant.copy(
            command.data() + prefix.size(),
            host_grant.size());
        authPending_ = false;
        lobbyAuthenticated_ = false;
        if (!Write({
                command.data(),
                prefix.size() + host_grant.size()})) {
            return false;
        }
        authPending_ = true;
        return true;
    }

    bool RequestFriendRooms(
        std::string_view proof) noexcept {
        if (!LobbyAuthenticated() ||
            !ValidLobbyProof(proof)) {
            return false;
        }
        std::array<char, kMaximumLobbyProofBytes + 13> command{};
        constexpr std::string_view prefix{"LISTFRIENDS "};
        prefix.copy(command.data(), prefix.size());
        proof.copy(
            command.data() + prefix.size(),
            proof.size());
        return Write({
            command.data(),
            prefix.size() + proof.size()});
    }

    [[nodiscard]] bool LobbyStatusAvailable() const noexcept {
        return lobbyStatusAvailable_;
    }

    [[nodiscard]] bool LobbyStatusCapabilityKnown() const noexcept {
        return lobbyStatusKnown_;
    }

    bool RequestLobbyStatusCapability() noexcept {
        if (lobbyStatusKnown_)
            return true;
        if (state_ != State::Lobby || !configuredProtocol_)
            return false;
        if (lobbyStatusQueryPending_)
            return true;
        lobbyStatusQueryPending_ = Write("STATUSCAPS");
        return lobbyStatusQueryPending_;
    }

    bool RequestQuickSearch() noexcept {
        if (state_ != State::Lobby)
            return false;
        if (lobbyStatusKnown_ && !lobbyStatusAvailable_)
            return Write("QUICK");
        if (!LobbyStatusAvailable()) {
            if (!RequestLobbyStatusCapability())
                return false;
            quickSearchAfterStatus_ = true;
            quickSearchResult_.reset();
            return true;
        }
        quickSearchAfterStatus_ = false;
        quickSearchResult_.reset();
        return Write("QUICK SEARCH");
    }

    bool RequestQuickCreate() noexcept {
        if (!LobbyStatusAvailable() || state_ != State::Lobby ||
            !quickSearchResult_ ||
            quickSearchResult_->token[0] == '\0')
            return false;
        std::array<char, 96> command{};
        const int length = std::snprintf(
            command.data(), command.size(),
            "QUICK CREATE %s",
            quickSearchResult_->token.data());
        return length > 0 &&
            static_cast<std::size_t>(length) < command.size() &&
            Write({
                command.data(),
                static_cast<std::size_t>(length)});
    }

    [[nodiscard]] const ::isaac::runtime::online::QuickSearchResult*
    QuickSearchResult() const noexcept {
        return quickSearchResult_
            ? &*quickSearchResult_
            : nullptr;
    }

    bool RequestNicknameCapability() noexcept {
        if (state_ != State::Lobby || !configuredAvailable_) return false;
        if (nicknameKnown_ || nicknamePending_) return true;
        if (progressionCapabilityQueryPending_) return false;
        nicknamePending_ = Write("NICKCAPS");
        return nicknamePending_;
    }

    [[nodiscard]] bool ProgressionCapabilityKnown() const noexcept {
        return progressionCapabilityKnown_;
    }

    [[nodiscard]] bool ProgressionAvailable() const noexcept {
        return progressionAvailable_;
    }

    [[nodiscard]] bool ProgressionUploaded() const noexcept {
        return progressionUploaded_;
    }

    [[nodiscard]] bool NeedsProgressionSnapshot() const noexcept {
        return state_ == State::Lobby &&
            !progressionPrepared_ &&
            !progressionUploaded_;
    }

    bool RequestProgressionCapability() noexcept {
        if (state_ != State::Lobby || !configuredProtocol_ ||
            !configuredAvailable_)
            return false;
        if (progressionCapabilityKnown_ ||
            progressionCapabilityQueryPending_)
            return true;
        if (nicknamePending_ || lateJoinPending_) return false;
        progressionRequested_ = true;
        progressionCapabilityQueryPending_ = Write("PROGCAPS");
        return progressionCapabilityQueryPending_;
    }

    bool SetProgression(
        const online_progression::Snapshot& snapshot) noexcept {
        if (state_ != State::Lobby || progressionPending())
            return false;
        ++progressionRevision_;
        if (progressionRevision_ == 0) ++progressionRevision_;
        progressionWire_ = online_progression::Encode(snapshot);
        progressionPrepared_ = true;
        progressionBeginSent_ = false;
        progressionChunksSent_ = 0;
        progressionEndSent_ = false;
        progressionUploaded_ = false;
        return true;
    }

    bool PumpProgression() noexcept {
        if (state_ != State::Lobby || !progressionPrepared_ ||
            !progressionCapabilityKnown_ || !progressionAvailable_ ||
            progressionEndSent_)
            return false;

        if (!progressionBeginSent_) {
            std::array<char, 128> command{};
            const int length = std::snprintf(
                command.data(), command.size(),
                "PROGBEGIN 1 %u %llu %08x",
                progressionRevision_,
                static_cast<unsigned long long>(progressionWire_.size()),
                online_progression::Checksum(progressionWire_));
            if (length <= 0 ||
                static_cast<std::size_t>(length) >= command.size())
                return false;
            if (!Write({command.data(), static_cast<std::size_t>(length)}))
                return false;
            progressionBeginSent_ = true;
            return true;
        }

        if (progressionChunksSent_ <
            online_progression::kChunkCount) {
            const auto index = progressionChunksSent_;
            const auto hex = online_progression::ChunkHex(
                progressionWire_, index);
            std::array<char, 128> prefix{};
            const int length = std::snprintf(
                prefix.data(), prefix.size(), "PROGCHUNK %u %llu ",
                progressionRevision_,
                static_cast<unsigned long long>(index));
            if (length <= 0 ||
                static_cast<std::size_t>(length) + hex.size() >= 4096)
                return false;
            std::array<char, 4096> command{};
            std::copy_n(prefix.begin(), length, command.begin());
            std::copy(hex.begin(), hex.end(),
                      command.begin() + length);
            if (!Write({
                    command.data(),
                    static_cast<std::size_t>(length) + hex.size()}))
                return false;
            ++progressionChunksSent_;
            return true;
        }

        std::array<char, 64> command{};
        const int length = std::snprintf(
            command.data(), command.size(), "PROGEND %u",
            progressionRevision_);
        if (length <= 0 ||
            static_cast<std::size_t>(length) >= command.size())
            return false;
        if (!Write({command.data(), static_cast<std::size_t>(length)}))
            return false;
        progressionEndSent_ = true;
        return true;
    }

    // Optional. Servers without LATEJOIN1 answer ERR BAD_REQUEST and this
    // request is handled below as a normal unsupported capability.
    bool RequestLateJoinCapability() noexcept {
        if (state_ != State::Lobby || !configuredAvailable_) return false;
        if (lateJoinAvailable_ || lateJoinPending_) return true;
        lateJoinPending_ =
            Write(online_latejoin_codec::kCapabilityRequest);
        return lateJoinPending_;
    }

    bool SendDropVote(unsigned target_slot, bool on) noexcept {
        if (!configuredAvailable_ ||
            (state_ != State::Room && state_ != State::Playing) ||
            target_slot >= MaximumPlayers() || target_slot == localSlot_ ||
            !PeerPresent(target_slot)) return false;
        std::array<char, 16> command{};
        const int length = std::snprintf(
            command.data(), command.size(), "DROP %u %s",
            target_slot, on ? "ON" : "OFF");
        if (length <= 0 || static_cast<std::size_t>(length) >= command.size())
            return false;
        return Write({command.data(), static_cast<std::size_t>(length)});
    }

    bool SendChat(std::string_view text) noexcept {
        if (!configuredAvailable_ || (state_ != State::Room && state_ != State::Playing) ||
            !ValidChatText(text)) return false;
        if (++outgoingChatNonce_ == 0) ++outgoingChatNonce_;
        std::array<char, 512> command{};
        const int prefix = std::snprintf(command.data(), command.size(), "CHAT %u ", outgoingChatNonce_);
        if (prefix <= 0 || static_cast<std::size_t>(prefix) + text.size() * 2 >= command.size()) return false;
        constexpr char hex[]{"0123456789abcdef"};
        auto length = static_cast<std::size_t>(prefix);
        for (const auto byte : text) {
            const auto value = static_cast<unsigned char>(byte);
            command[length++] = hex[value >> 4];
            command[length++] = hex[value & 15];
        }
        return Write({command.data(), length});
    }

    void Receive(std::string_view line) noexcept {
        std::array<std::string_view, 20> args{};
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
        if (command == "ERR" && count == 2 && progressionPending() &&
            (args[1] == "BAD_PROGRESSION" || args[1] == "PROGRESSION_INCOMPLETE" ||
             args[1] == "PROGRESSION_MISMATCH" || args[1] == "PROGRESSION_CONFLICT")) {
            resetProgressionUpload();
            if (++progressionRetries_ > 1) FailWith(args[1]);
            return;
        }
        if (progressionCapabilityQueryPending_ && count == 2 &&
            ((command == "CAPS" && args[1] == "PROGRESS1") ||
             (command == "ERR" &&
              (args[1] == "BAD_REQUEST" || args[1] == "PROGRESSION_UNAVAILABLE")))) {
            progressionCapabilityQueryPending_ = false;
            progressionCapabilityKnown_ = true;
            progressionAvailable_ = command == "CAPS";
            ClearError();
            return;
        }
        if (nicknamePending_ && count == 2 &&
            ((command == "NICKCAPS" && args[1] == "1") ||
             (command == "ERR" && args[1] == "BAD_REQUEST"))) {
            nicknamePending_ = false;
            nicknameKnown_ = true;
            nicknameAvailable_ = command == "NICKCAPS";
            return;
        }
        if (configuredProtocol_ && command == "CHAT") {
            unsigned slot{};
            std::uint32_t nonce{};
            if ((state_ != State::Room && state_ != State::Playing) || count != 4 ||
                !Read(args[1], nonce) || !nonce || !Read(args[2], slot) || slot >= members_.size() ||
                args[3].empty() || args[3].size() > 480 || (args[3].size() & 1)) return;
            for (const auto seen : chatNonces_[slot]) if (seen == nonce) return;
            ChatMessage next{};
            const auto length = args[3].size() / 2;
            for (std::size_t n = 0; n < length; ++n) {
                unsigned value{};
                if (!Read(args[3].substr(n * 2, 2), value, 16)) return;
                next.text[n] = static_cast<char>(value);
            }
            if (!ValidChatText({next.text.data(), length})) return;
            next.slot = slot;
            next.nonce = nonce;
            next.name = members_[slot].name;
            chat_[chatNext_] = next;
            chatNext_ = (chatNext_ + 1) % chat_.size();
            chatCount_ = std::min<unsigned>(chatCount_ + 1, chat_.size());
            chatNonces_[slot][chatSeenNext_[slot]++ % chatNonces_[slot].size()] = nonce;
            ++chatVersion_;
            return;
        }
        if (configuredProtocol_ && command == "CAPS" && count == 2 && args[1] == "LOBBY4") {
            configuredAvailable_ = true;
            return;
        }
        if (lateJoinPending_ && command == "CAPS" &&
            count == 2 &&
            online_latejoin_codec::ObserveCapabilityToken(args[1]) ==
                online_latejoin_codec::CapabilityObservation::Available) {
            lateJoinPending_ = false;
            lateJoinAvailable_ = true;
            return;
        }
        if (lateJoinPending_ && command == "ERR" &&
            count == 2 && args[1] == "BAD_REQUEST") {
            lateJoinPending_ = false;
            lateJoinAvailable_ = false;
            ClearError();
            return;
        }
        if (transitionProtocol_ && command == "CAPS" && count == 2 &&
            args[1] == "RUNLEAVE5") {
            transitionAvailable_ = true;
            return;
        }
        if (input60Protocol_ && command == "CAPS" && count == 2 &&
            args[1] == "INPUT60") {
            input60Available_ = true;
            return;
        }
        if (friendRoomsProtocol_ && command == "CAPS" && count == 2 &&
            args[1] == "FRIENDROOMS1") {
            friendRoomsAvailable_ = true;
            return;
        }
        if (command == "CAPS" && count == 2 &&
            args[1] == "LOBBYSTATUS1" &&
            lobbyStatusQueryPending_) {
            lobbyStatusQueryPending_ = false;
            lobbyStatusAvailable_ = state_ == State::Lobby;
            lobbyStatusKnown_ = true;
            if (quickSearchAfterStatus_) {
                quickSearchAfterStatus_ = false;
                if (!Write("QUICK SEARCH"))
                    return;
            }
            return;
        }
        // Capabilities are additive. New clients tolerate relay additions,
        // while older protocol versions are never sent this capability.
        if (command == "CAPS")
            return;
        if (command == "PROGOK") {
            std::uint32_t revision = 0;
            if (count == 2 &&
                Read(args[1], revision) &&
                progressionEndSent_ &&
                revision == progressionRevision_) {
                progressionPrepared_ = false;
                progressionEndSent_ = false;
                progressionUploaded_ = true;
                progressionRetries_ = 0;
            }
            return;
        }
        if (command == "OK") {
            ClearError();
            if (authPending_) {
                authPending_ = false;
                lobbyAuthenticated_ = state_ == State::Lobby;
                return;
            }
            if (state_ == State::Greeting) {
                if (transitionProtocol_ &&
                    (!configuredAvailable_ || !transitionAvailable_)) {
                    FailWith("V5_CAPS_REQUIRED");
                    return;
                }
                if (input60Protocol_ && !input60Available_) {
                    FailWith("INPUT60_CAP_REQUIRED");
                    return;
                }
                if (input60Protocol_)
                    config_.input_cadence_hz = kInputCadence60Hz;
                state_ = State::Lobby;
            } else if (state_ == State::Room && leaving_) {
                ReturnToLobby();
            }
            return;
        }
        if (transitionProtocol_ && command == "REFORM") {
            HandleReform(args, count);
            return;
        }
        if (configuredProtocol_ && command == "ROOMCFG") {
            unsigned locked{};
            LobbyConfig next{};
            if (state_ == State::Room && count == 7 &&
                Read(args[1], next.mode) && Read(args[2], next.capacity) &&
                Read(args[3], next.tag) && Read(args[4], next.seed) &&
                Read(args[5], locked) && locked <= 1 && Read(args[6], next.challenge)) {
                next.password = locked ? 0 : -1;
                if (next.Valid()) {
                    next.input_cadence_hz = input60Protocol_
                        ? kInputCadence60Hz
                        : kLegacyInputCadenceHz;
                    config_ = next;
                }
            }
            return;
        }
        if (input60Protocol_ && command == "ROOMCADENCE") {
            unsigned cadence{};
            if ((state_ == State::Room || state_ == State::Playing) &&
                count == 2 && Read(args[1], cadence) &&
                cadence == kInputCadence60Hz)
                config_.input_cadence_hz = cadence;
            return;
        }
        if (configuredProtocol_ && command == "ROOMDELAY") {
            unsigned delay{};
            if (state_ == State::Room && count == 2 &&
                Read(args[1], delay) &&
                ((config_.input_cadence_hz == kInputCadence60Hz &&
                  delay >= 3 && delay <= 4) ||
                 (config_.input_cadence_hz == kLegacyInputCadenceHz &&
                  delay >= 1 && delay <= 5)))
                config_.input_delay = delay;
            return;
        }
        if (configuredProtocol_ && command == "DROPINFO") {
            unsigned target{}, votes{}, required{}, mask{};
            const auto occupants = static_cast<unsigned>(OccupantCount());
            if ((state_ != State::Room && state_ != State::Playing) ||
                count != 5 || !Read(args[1], target) ||
                !Read(args[2], votes) || !Read(args[3], required) ||
                !Read(args[4], mask) ||
                target >= MaximumPlayers() || !PeerPresent(target) ||
                (mask & (1U << target)) != 0 ||
                (mask >> MaximumPlayers()) != 0 ||
                votes != BitCount(mask) ||
                required != (occupants ? occupants - 1 : 0))
                return;
            dropMasks_[target] = mask;
            dropRequired_[target] = required;
            return;
        }
        if (configuredProtocol_ && command == "MEMBER") {
            unsigned slot{}, character{};
            std::array<char, 33> name{};
            if ((state_ == State::Room || state_ == State::Playing) && count == 4 &&
                Read(args[1], slot) && slot < members_.size() &&
                Read(args[2], character) && character <= 40 && DecodeDisplayName(args[3], &name)) {
                members_[slot] = {};
                members_[slot].character = character;
                members_[slot].name = name;
            }
            return;
        }
        if (configuredProtocol_ && command == "ROOMINFO") {
            LobbyListing next{};
            unsigned locked{};
            bool has_state = false;
            bool has_joinable = false;
            bool has_region = false;
            bool has_rtt_ms = false;
            bool has_rtt_age = false;
            next.config.input_cadence_hz =
                input60Protocol_ ? kInputCadence60Hz
                                 : kLegacyInputCadenceHz;
            if (state_ != State::Lobby || count < 10 || !ValidRoomCode(args[1]) ||
                !Read(args[2], next.config.mode) || !Read(args[3], next.config.capacity) ||
                !Read(args[4], next.config.tag) || !Read(args[5], next.occupants) ||
                !Read(args[6], locked) || locked > 1 || !Read(args[7], next.config.seed) ||
                !Read(args[8], next.config.challenge) || !DecodeDisplayName(args[9], &next.host)) return;
            for (std::size_t index = 10; index < count; ++index) {
                const auto field = args[index];
                if (field == "state=open") {
                    next.state = LobbyState::Open;
                    has_state = true;
                } else if (field == "state=full") {
                    next.state = LobbyState::Full;
                    has_state = true;
                } else if (field == "state=running") {
                    next.state = LobbyState::Running;
                    has_state = true;
                } else if (field == "joinable=0") {
                    next.joinable = false;
                    has_joinable = true;
                } else if (field == "joinable=1") {
                    next.joinable = true;
                    has_joinable = true;
                } else if (field.starts_with("region=") &&
                           field.size() > 7 && field.size() <= 7 + next.region.size() - 1 &&
                           field.substr(7).find_first_not_of(
                               "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") ==
                               std::string_view::npos) {
                    next.region.fill(0);
                    field.substr(7).copy(next.region.data(), field.size() - 7);
                    has_region = true;
                } else if (field.starts_with("rtt_ms=")) {
                    const auto value = field.substr(7);
                    if (value == "-1") {
                        next.rtt_ms = 0;
                        next.rtt_known = false;
                        has_rtt_ms = true;
                    } else if (Read(value, next.rtt_ms) &&
                               next.rtt_ms <= kMaximumLobbyRttMs) {
                        next.rtt_known = true;
                        has_rtt_ms = true;
                    }
                } else if (field.starts_with("rtt_age_ms=")) {
                    const auto value = field.substr(11);
                    if (value == "-1") {
                        next.rtt_age_ms = 0;
                        has_rtt_age = true;
                    } else if (Read(value, next.rtt_age_ms) &&
                               next.rtt_age_ms <= kMaximumLobbyRttMs * 60U) {
                        has_rtt_age = true;
                    }
                }
            }
            if (lobbyStatusAvailable_ &&
                (!has_state || !has_joinable || !has_region ||
                 !has_rtt_ms || !has_rtt_age)) return;
            next.config.password = locked ? 0 : -1;
            if (!next.config.Valid() || next.occupants > next.config.capacity) return;
            if (next.rtt_known &&
                next.rtt_age_ms > kMaximumFreshLobbyRttAgeMs)
                next.rtt_known = false;
            if (!listingPending_) { listingPending_ = true; listingCount_ = 0; }
            if (listingCount_ >= listings_.size()) return;
            args[1].copy(next.code.data(), 6);
            next.locked = locked != 0;
            listings_[listingCount_++] = next;
            return;
        }
        if (command == "QUICK" && count == 5 && args[1] == "STATUS" &&
            lobbyStatusAvailable_) {
            return;
        }
        if (command == "QUICK" && count == 8 && args[1] == "RESULT" &&
            lobbyStatusAvailable_) {
            ::isaac::runtime::online::QuickSearchResult next{};
            unsigned full{};
            unsigned joinable{};
            if (args[2].size() < 16 || args[2].size() >= next.token.size() ||
                args[2].find_first_not_of(
                    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") !=
                    std::string_view::npos ||
                !args[3].starts_with("region=") ||
                !Read(args[4].starts_with("open=") ? args[4].substr(5) : std::string_view{}, next.open) ||
                !Read(args[5].starts_with("full=") ? args[5].substr(5) : std::string_view{}, full) ||
                !Read(args[6].starts_with("running=") ? args[6].substr(8) : std::string_view{}, next.running) ||
                !Read(args[7].starts_with("joinable=") ? args[7].substr(9) : std::string_view{}, joinable) ||
                joinable > 1) return;
            args[2].copy(next.token.data(), args[2].size());
            quickSearchResult_ = next;
            quickSearchAfterStatus_ = false;
            return;
        }
        if (configuredProtocol_ && command == "ROOMOWNER") {
            std::array<char, 33> account{};
            if (state_ != State::Lobby || !listingPending_ || count != 3 ||
                !ValidRoomCode(args[1]) || args[2].empty() || args[2].front() == '~' ||
                !DecodeDisplayName(args[2], &account)) return;
            for (unsigned i = 0; i < listingCount_; ++i)
                if (args[1] == std::string_view(listings_[i].code.data()))
                    listings_[i].host_account = account;
            return;
        }
        if (configuredProtocol_ && command == "ROOMINFOEND") {
            publicRoomCount_ = listingPending_ ? listingCount_ : 0;
            for (unsigned index = 0; index < publicRoomCount_; ++index)
                std::copy_n(listings_[index].code.begin(), 6, publicRooms_[index].begin());
            listingPending_ = false;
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
        if (command == "SHAREDBEGIN") {
            HandleSharedBegin(args, count);
            return;
        }
        if (command == "SHAREDCHUNK") {
            HandleSharedChunk(args, count);
            return;
        }
        if (command == "SHAREDEND") {
            HandleSharedEnd(args, count);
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
        const auto submit_result = sync_.SubmitLocalInput(pad);
        if (submit_result !=
            online_frame_sync::SubmitResult::Accepted) {
            std::uint32_t flags = 0;
            if (submitted_) flags |= 1U << 0U;
            if (state_ == State::Playing) flags |= 1U << 1U;
            if (sync_.HasPendingRosterTransition()) flags |= 1U << 2U;
            flags |= (localSlot_ & 0xFFU) << 8U;
            flags |= (static_cast<unsigned>(sync_.PlayerCount()) &
                      0xFFU)
                     << 16U;
            g_OnlineLocalInputDiagnostics = {
                kOnlineLocalInputDiagnosticMagic,
                static_cast<std::uint32_t>(submit_result),
                static_cast<std::uint32_t>(sync_.CurrentFrame()),
                static_cast<std::uint32_t>(sync_.LocalTargetFrame()),
                static_cast<std::uint32_t>(sync_.Generation()),
                flags,
                static_cast<std::uint32_t>(pad),
                static_cast<std::uint32_t>(pad >> 32U),
            };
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
        if (!ApplyCommittedTransition())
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
    [[nodiscard]] bool ConfiguredProtocol() const noexcept { return configuredProtocol_; }
    [[nodiscard]] bool InputCadence60Protocol() const noexcept {
        return input60Protocol_;
    }
    [[nodiscard]] bool LobbyRequestReady() const noexcept {
        return state_ == State::Lobby && configuredAvailable_;
    }
    [[nodiscard]] bool LateJoinCapabilityRequested() const noexcept {
        return lateJoinPending_;
    }
    [[nodiscard]] bool LateJoinCapabilityAvailable() const noexcept {
        return lateJoinAvailable_;
    }
    [[nodiscard]] unsigned ChatCount() const noexcept { return chatCount_; }
    [[nodiscard]] unsigned ChatVersion() const noexcept { return chatVersion_; }
    [[nodiscard]] const ChatMessage& Chat(unsigned index) const noexcept {
        return chat_[(chatNext_ + chat_.size() - chatCount_ + (index < chatCount_ ? index : 0)) % chat_.size()];
    }
    [[nodiscard]] bool ConfiguredAvailable() const noexcept { return configuredAvailable_; }
    [[nodiscard]] bool NicknameCapabilityKnown() const noexcept { return nicknameKnown_; }
    [[nodiscard]] bool NicknameAvailable() const noexcept { return nicknameAvailable_; }
    [[nodiscard]] bool RosterTransitionAvailable() const noexcept {
        return transitionAvailable_;
    }
    [[nodiscard]] unsigned DropCount(unsigned target_slot) const noexcept {
        return target_slot < dropMasks_.size() ? BitCount(dropMasks_[target_slot]) : 0;
    }
    [[nodiscard]] unsigned DropRequired(unsigned target_slot) const noexcept {
        return target_slot < dropRequired_.size() ? dropRequired_[target_slot] : 0;
    }
    [[nodiscard]] bool DropVote(unsigned target_slot, unsigned voter_slot) const noexcept {
        return target_slot < dropMasks_.size() && voter_slot < MaximumPlayers() &&
            (dropMasks_[target_slot] & (1U << voter_slot)) != 0;
    }
    [[nodiscard]] const LobbyConfig& Config() const noexcept { return config_; }
    [[nodiscard]] const LobbyMember& Member(unsigned slot) const noexcept {
        return members_[slot < members_.size() ? slot : 0];
    }
    [[nodiscard]] const LobbyListing& Listing(unsigned index) const noexcept {
        return listings_[index < listings_.size() ? index : 0];
    }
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
    [[nodiscard]] bool progressionPending() const noexcept {
        return progressionPrepared_ || progressionEndSent_;
    }

    void resetProgressionUpload() noexcept {
        progressionWire_.fill(0);
        progressionPrepared_ = false;
        progressionBeginSent_ = false;
        progressionChunksSent_ = 0;
        progressionEndSent_ = false;
        progressionUploaded_ = false;
        sharedProgressionTransfer_.Reset();
        sharedProgression_.reset();
        sharedProgressionGeneration_ = 0;
        sharedProgressionEligible_ = false;
    }

    void resetProgressionState() noexcept {
        progressionRequested_ = false;
        progressionCapabilityQueryPending_ = false;
        progressionCapabilityKnown_ = false;
        progressionAvailable_ = false;
        progressionRevision_ = 0;
        progressionRetries_ = 0;
        resetProgressionUpload();
    }

    static unsigned BitCount(unsigned value) noexcept {
        unsigned count = 0;
        while (value != 0) {
            value &= value - 1;
            ++count;
        }
        return count;
    }
    unsigned MaximumPlayers() const noexcept { return configuredProtocol_ ? 4 : kCurrentServerPlayers; }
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

    static bool ValidLobbyProof(std::string_view proof) noexcept {
        if (proof.empty() ||
            proof.size() > kMaximumLobbyProofBytes)
            return false;
        unsigned dots = 0;
        for (const char value : proof) {
            if (value == '.') {
                ++dots;
                continue;
            }
            if (!((value >= 'A' && value <= 'Z') ||
                  (value >= 'a' && value <= 'z') ||
                  (value >= '0' && value <= '9') ||
                  value == '_' || value == '-')) {
                return false;
            }
        }
        return dots == 1 &&
            proof.front() != '.' &&
            proof.back() != '.';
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
            !Read(slot_text, slot) || slot >= MaximumPlayers()) {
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
        dropMasks_.fill(0);
        dropRequired_.fill(0);
        localSlot_ = slot;
        occupied_[localSlot_] = true;
        state_ = State::Room;
        quickSearchResult_.reset();
        quickSearchAfterStatus_ = false;
        ClearError();
    }

    void HandlePeer(std::string_view slot_text, std::string_view ready_text,
                    std::size_t count) noexcept {
        unsigned slot = 0;
        unsigned ready = 0;
        if (state_ != State::Room || count != 3 ||
            !Read(slot_text, slot) || slot >= MaximumPlayers() ||
            !Read(ready_text, ready) || ready > 1) {
            FailWith("MALFORMED_PEER");
            return;
        }
        occupied_[slot] = true;
        ready_[slot] = ready != 0;
    }

    [[nodiscard]] bool CanReceiveSharedProgression() const noexcept {
        return state_ == State::Room &&
            progressionCapabilityKnown_ &&
            progressionAvailable_ &&
            progressionUploaded_;
    }

    void HandleSharedBegin(
        const std::array<std::string_view, 20>& args,
        std::size_t count) noexcept {
        unsigned version = 0;
        std::uint64_t generation = 0;
        std::size_t bytes = 0;
        std::uint32_t checksum = 0;
        unsigned eligible = 0;
        if (!CanReceiveSharedProgression() || count != 6 ||
            !Read(args[1], version) || version != 1 ||
            !Read(args[2], generation) || generation == 0 ||
            !Read(args[3], bytes) ||
            args[4].size() != 8 || !Read(args[4], checksum, 16))
            return;

        sharedProgression_.reset();
        sharedProgressionGeneration_ = 0;
        sharedProgressionEligible_ = false;
        sharedProgressionTransfer_.Reset();
        if (!Read(args[5], eligible) || eligible > 1)
            return;
        if (sharedProgressionTransfer_.Begin(
                generation, bytes, checksum)) {
            sharedProgressionGeneration_ = generation;
            sharedProgressionEligible_ = eligible != 0;
        }
    }

    void HandleSharedChunk(
        const std::array<std::string_view, 20>& args,
        std::size_t count) noexcept {
        std::uint64_t generation = 0;
        std::size_t index = 0;
        if (!CanReceiveSharedProgression() || count != 4 ||
            !Read(args[1], generation) || generation == 0 ||
            !Read(args[2], index))
            return;
        (void)sharedProgressionTransfer_.Chunk(
            generation, index, args[3]);
    }

    void HandleSharedEnd(
        const std::array<std::string_view, 20>& args,
        std::size_t count) noexcept {
        std::uint64_t generation = 0;
        if (!CanReceiveSharedProgression() || count != 2 ||
            !Read(args[1], generation) || generation == 0 ||
            generation != sharedProgressionGeneration_)
            return;
        online_progression::Snapshot snapshot{};
        if (sharedProgressionTransfer_.Finish(
                generation, snapshot)) {
            sharedProgression_ = snapshot;
            sharedProgressionGeneration_ = generation;
        }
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
        if (count == 5 && (ticket.empty() || ticket.size() > (configuredProtocol_ ? 384U : 192U) ||
            ticket.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") !=
                std::string_view::npos)) {
            FailWith("MALFORMED_RELAY_TICKET");
            return;
        }
        if ((configuredProtocol_ ? players < 2 || players > config_.capacity : players != kCurrentServerPlayers)) {
            FailWith("UNSUPPORTED_PLAYERS");
            return;
        }
        if (!dailyProtocol_ && progressionRequested_ &&
            (progressionCapabilityQueryPending_ ||
             (progressionCapabilityKnown_ &&
              progressionAvailable_))) {
            if (!progressionUploaded_ || !sharedProgression_ ||
                sharedProgressionGeneration_ != start.generation) {
                FailWith("PROGRESSION_REQUIRED");
                return;
            }
            start.progression = sharedProgression_;
            start.progression_eligible =
                sharedProgressionEligible_;
        }
        if (sync_.BeginGeneration(
                start.generation, players, localSlot_, config_.input_delay,
                0, config_.input_cadence_hz) !=
            online_frame_sync::BeginResult::Started) {
            FailWith("FRAME_SYNC_START");
            return;
        }
        if (config_.input_cadence_hz == kInputCadence60Hz) {
            if (inputCadenceHandler_ == nullptr) {
                FailWith("INPUT_CADENCE_REQUIRED");
                return;
            }
            if (!inputCadenceHandler_(true)) {
                FailWith("INPUT_CADENCE_START");
                return;
            }
            cadenceActive_ = true;
        }
        g_OnlineLocalInputDiagnostics.fill(0);
        run_.emplace(static_cast<std::uint64_t>(start.generation),
                     static_cast<std::uint32_t>(start.seed), players);
        run_->progression = start.progression;
        run_->progression_eligible = start.progression_eligible;
        if (!ticket.empty()) ticket.copy(run_->relay_ticket.data(), ticket.size());
        run_->daily_day = dailyDay_;
        run_->config = config_;
        for (unsigned i = 0; i < members_.size(); ++i) run_->characters[i] = members_[i].character;
        currentFrame_ = sync_.CurrentFrame();
        submitted_ = false;
        state_ = State::Playing;
        ClearError();
    }

    void HandleReform(const std::array<std::string_view, 20>& args,
                      std::size_t count) noexcept {
        if (state_ != State::Playing || !transitionProtocol_ ||
            count != 7) {
            FailWith("MALFORMED_REFORM");
            return;
        }
        online_frame_sync::RosterTransition transition{};
        std::uint64_t old_generation = 0;
        std::uint64_t new_generation = 0;
        std::uint64_t effective_frame = 0;
        std::uint32_t player_count = 0;
        if (!Read(args[1], old_generation) ||
            !Read(args[2], new_generation) ||
            !Read(args[3], effective_frame) ||
            !Read(args[4], player_count) ||
            player_count == 0 ||
            player_count > online_frame_sync::kMaxPlayers ||
            args[6].empty() ||
            args[6].size() > 384) {
            FailWith("MALFORMED_REFORM");
            return;
        }
        transition.old_generation = old_generation;
        transition.new_generation = new_generation;
        transition.effective_frame = effective_frame;
        transition.player_count = player_count;
        transition.old_to_new.fill(online_frame_sync::kNoRosterSlot);

        std::array<bool, online_frame_sync::kMaxPlayers> new_seen{};
        auto mappings = args[5];
        std::size_t mapping_count = 0;
        while (!mappings.empty()) {
            const auto comma = mappings.find(',');
            const auto entry = mappings.substr(0, comma);
            const auto colon = entry.find(':');
            unsigned old_slot = 0;
            unsigned new_slot = 0;
            if (colon == std::string_view::npos ||
                !Read(entry.substr(0, colon), old_slot) ||
                !Read(entry.substr(colon + 1), new_slot) ||
                old_slot >= online_frame_sync::kMaxPlayers ||
                new_slot >= player_count ||
                new_seen[new_slot] ||
                transition.old_to_new[old_slot] !=
                    online_frame_sync::kNoRosterSlot) {
                FailWith("MALFORMED_REFORM");
                return;
            }
            transition.old_to_new[old_slot] =
                static_cast<std::uint8_t>(new_slot);
            new_seen[new_slot] = true;
            ++mapping_count;
            if (comma == std::string_view::npos)
                break;
            mappings.remove_prefix(comma + 1);
        }
        if (lastReform_ &&
            lastReform_->old_generation == transition.old_generation &&
            lastReform_->new_generation == transition.new_generation &&
            lastReform_->effective_frame == transition.effective_frame &&
            lastReform_->player_count == transition.player_count &&
            lastReform_->old_to_new == transition.old_to_new) {
            if (args[6] == std::string_view(lastReformTicket_.data()))
                return;
            FailWith("MALFORMED_REFORM");
            return;
        }
        if (lastReform_ &&
            lastReform_->old_generation == transition.old_generation &&
            lastReform_->new_generation == transition.new_generation &&
            lastReform_->effective_frame == transition.effective_frame) {
            FailWith("MALFORMED_REFORM");
            return;
        }
        if (mapping_count != player_count ||
            transition.old_to_new[localSlot_] ==
                online_frame_sync::kNoRosterSlot) {
            FailWith("MALFORMED_REFORM");
            return;
        }
        transition.local_player =
            transition.old_to_new[localSlot_];

        const auto result = sync_.QueueRosterTransition(transition);
        if (result == online_frame_sync::TransitionResult::
                          ConflictingDuplicate ||
            result == online_frame_sync::TransitionResult::
                          TransitionPending ||
            result == online_frame_sync::TransitionResult::
                          WrongGeneration ||
            result == online_frame_sync::TransitionResult::
                          InvalidMapping ||
            result == online_frame_sync::TransitionResult::
                          StaleFrame ||
            result == online_frame_sync::TransitionResult::
                          FarFutureFrame) {
            FailWith("MALFORMED_REFORM");
            return;
        }
        if (result == online_frame_sync::TransitionResult::Duplicate)
            return;
        lastReform_ = transition;
        lastReformTicket_.fill(0);
        args[6].copy(lastReformTicket_.data(), args[6].size());
        pendingTicket_.fill(0);
        args[6].copy(pendingTicket_.data(), args[6].size());
        (void)ApplyCommittedTransition();
    }

    bool ApplyCommittedTransition() noexcept {
        auto transition = sync_.TakeCommittedRosterTransition();
        if (!transition)
            return true;
        RosterTransition visible{};
        visible.old_generation = transition->old_generation;
        visible.new_generation = transition->new_generation;
        visible.effective_frame = transition->effective_frame;
        visible.player_count = transition->player_count;
        visible.local_slot = transition->local_player;
        visible.old_to_new = transition->old_to_new;
        visible.relay_ticket = pendingTicket_;

        std::array<LobbyMember, 4> members{};
        std::array<bool, 4> occupied{};
        std::array<bool, 4> ready{};
        std::array<unsigned, 4> dropMasks{};
        std::array<unsigned, 4> dropRequired{};
        for (std::size_t new_slot = 0;
             new_slot < transition->player_count;
             ++new_slot) {
            for (std::size_t old_slot = 0;
                 old_slot < transition->old_to_new.size();
                 ++old_slot) {
                if (transition->old_to_new[old_slot] != new_slot)
                    continue;
                members[new_slot] = members_[old_slot];
                occupied[new_slot] = occupied_[old_slot];
                ready[new_slot] = ready_[old_slot];
                dropRequired[new_slot] = transition->player_count - 1u;
                for (std::size_t old_voter = 0;
                     old_voter < transition->old_to_new.size(); ++old_voter) {
                    const auto voter = transition->old_to_new[old_voter];
                    if (voter < transition->player_count && voter != new_slot &&
                        (dropMasks_[old_slot] & (1u << old_voter)))
                        dropMasks[new_slot] |= 1u << voter;
                }
                break;
            }
        }
        members_ = members;
        occupied_ = occupied;
        ready_ = ready;
        dropMasks_ = dropMasks;
        dropRequired_ = dropRequired;
        localSlot_ = transition->local_player;
        currentFrame_ = sync_.CurrentFrame();
        pendingTicket_.fill(0);
        if (transitionHandler_ == nullptr ||
            !transitionHandler_(visible, transitionContext_)) {
            FailWith("ROSTER_TRANSITION_FAILED");
            return false;
        }
        return true;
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
            slot >= online_frame_sync::kMaxPlayers ||
            pad_text.size() != 16 ||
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
        } else if (result == online_frame_sync::SubmitResult::InvalidPlayer) {
            FailWith("MALFORMED_INPUT");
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
            slot >= MaximumPlayers()) {
            FailWith("MALFORMED_LEFT");
            return;
        }
        occupied_[slot] = false;
        ready_[slot] = false;
        dropMasks_[slot] = 0;
        dropRequired_[slot] = 0;
        const auto required = OccupantCount() ? OccupantCount() - 1 : 0;
        for (std::size_t target = 0; target < dropMasks_.size(); ++target) {
            dropMasks_[target] &= ~(1U << slot);
            if (dropMasks_[target] != 0 || dropRequired_[target] != 0)
                dropRequired_[target] = required;
        }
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
        if (lobbyStatusQueryPending_ && (error == "BAD_REQUEST" ||
            error == "LOBBYSTATUS_UNAVAILABLE")) {
            lobbyStatusKnown_ = true;
            lobbyStatusQueryPending_ = false;
            if (quickSearchAfterStatus_) {
                quickSearchAfterStatus_ = false;
                (void)Write("QUICK");
            }
            return;
        }
        if (error == "AUTH_INVALID" ||
            error == "AUTH_REQUIRED") {
            authPending_ = false;
            lobbyAuthenticated_ = false;
        }
        if (error == "LOBBYSTATUS_UNAVAILABLE" ||
            error == "LOBBYSTATUS_REQUIRED") {
            lobbyStatusQueryPending_ = false;
            lobbyStatusAvailable_ = false;
            quickSearchAfterStatus_ = false;
            quickSearchResult_.reset();
        }
        if (error == "QUICK_SEARCH_EXPIRED") {
            quickSearchResult_.reset();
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
        (void)DeactivateInputCadence();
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
        (void)DeactivateInputCadence();
        sync_.Stop();
        run_.reset();
        resetProgressionUpload();
        currentFrame_ = 0;
        ready_.fill(false);
        occupied_.fill(false);
        dropMasks_.fill(0);
        dropRequired_.fill(0);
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

    bool DeactivateInputCadence() noexcept {
        if (!cadenceActive_)
            return true;
        cadenceActive_ = false;
        return inputCadenceHandler_ == nullptr ||
               inputCadenceHandler_(false);
    }

    template <std::size_t Size>
    static std::string_view BoundedText(
        const std::array<char, Size>& text) noexcept {
        std::size_t length = 0;
        while (length < text.size() && text[length] != '\0')
            ++length;
        return {text.data(), length};
    }

    unsigned progressionRetries_{};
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
    bool configuredProtocol_{};
    bool transitionProtocol_{};
    bool transitionAvailable_{};
    bool input60Protocol_{};
    bool input60Available_{};
    bool cadenceActive_{};
    InputCadenceHandler inputCadenceHandler_{};
    std::array<ChatMessage, 8> chat_{};
    std::array<std::array<std::uint32_t, 32>, 4> chatNonces_{};
    std::array<unsigned, 4> chatSeenNext_{};
    unsigned chatCount_{}, chatNext_{}, chatVersion_{};
    std::uint32_t outgoingChatNonce_{};
    bool configuredAvailable_{};
    bool friendRoomsProtocol_{};
    bool friendRoomsAvailable_{};
    bool lobbyStatusQueryPending_{};
    bool lobbyStatusKnown_{};
    bool lobbyStatusAvailable_{};
    bool quickSearchAfterStatus_{};
    std::optional<::isaac::runtime::online::QuickSearchResult>
        quickSearchResult_{};
    bool authPending_{};
    bool lobbyAuthenticated_{};
    bool nicknameKnown_{};
    bool nicknamePending_{};
    bool nicknameAvailable_{};
    bool progressionRequested_{};
    bool progressionCapabilityQueryPending_{};
    bool progressionCapabilityKnown_{};
    bool progressionAvailable_{};
    bool progressionPrepared_{};
    bool progressionBeginSent_{};
    bool progressionEndSent_{};
    bool progressionUploaded_{};
    std::uint32_t progressionRevision_{};
    std::size_t progressionChunksSent_{};
    online_progression::Wire progressionWire_{};
    online_progression::Transfer sharedProgressionTransfer_{};
    std::optional<online_progression::Snapshot> sharedProgression_{};
    std::uint64_t sharedProgressionGeneration_{};
    bool sharedProgressionEligible_{};
    bool lateJoinPending_{};
    bool lateJoinAvailable_{};
    RosterTransitionHandler transitionHandler_{};
    void* transitionContext_{};
    std::array<char, 385> pendingTicket_{};
    std::optional<online_frame_sync::RosterTransition> lastReform_{};
    std::array<char, 385> lastReformTicket_{};
    std::array<unsigned, 4> dropMasks_{};
    std::array<unsigned, 4> dropRequired_{};
    LobbyConfig config_{};
    std::array<LobbyMember, 4> members_{};
    std::array<LobbyListing, 32> listings_{};
    unsigned listingCount_{};
    bool listingPending_{};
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
