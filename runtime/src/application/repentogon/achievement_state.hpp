#pragma once

#include "ports/save_file_port.hpp"
#include <array>
#include <string>
#include <unordered_set>

namespace isaac::runtime {

// Only compatibility-layer achievement state. The port owns account isolation;
// filenames select the native save slot. Numeric XML IDs are never persisted.
class AchievementState {
public:
    void Reset() noexcept;
    [[nodiscard]] Status Unlocked(ISaveFilePort*, std::string_view name,
                                  std::string_view source, bool* value) noexcept;
    [[nodiscard]] Status Unlock(ISaveFilePort*, std::string_view name,
                                std::string_view source, bool* changed) noexcept;
private:
    Status Load(ISaveFilePort*) noexcept;
    ISaveFilePort* files_{};
    unsigned slot_{};
    bool loaded_{};
    Status status_{};
    std::unordered_set<std::string> unlocked_;
};

enum class OnlineEndingKind { Ordinary, FormalDaily };
inline constexpr int kFirstOnlineSecret = 638;
inline constexpr std::array<const char*, 3> kOnlineSecretNames{
    "Play Online", "Win Online", "Win Online Daily"};

[[nodiscard]] AchievementState& SessionAchievementState() noexcept;
[[nodiscard]] bool BindOnlineAchievementSlot(unsigned slot) noexcept;
void ReleaseOnlineAchievementSlot() noexcept;
[[nodiscard]] unsigned OnlineSecretRevision() noexcept;
[[nodiscard]] Status ReadOnlineSecret(int id, bool* unlocked) noexcept;
[[nodiscard]] Status RecordOnlineEnding(unsigned slot, OnlineEndingKind kind, int ending) noexcept;

} // namespace isaac::runtime
