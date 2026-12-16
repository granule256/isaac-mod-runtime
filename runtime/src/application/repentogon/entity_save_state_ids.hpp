#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace isaac::runtime::save_state_ids {
inline constexpr std::int32_t kWritten=0x5246,kHijacked=0x5247,kRead=0x5248,kCleared=0x5249;
enum class Kind : std::uint8_t {Entity=1,Player=2,Familiar=3};
enum class Status : std::uint8_t {Ok,Untracked,NotLive,InvalidId,WrongKind,InvalidKind,InvalidMarker,AlreadyTracked,InUse,Capacity,Changed,AliasMismatch,FileError};
struct Words {
    std::uint32_t id{};
    std::int32_t marker{};
    bool operator==(const Words&) const = default;
};
struct Result {
    Status status{Status::Untracked};
    std::uint32_t id{},sourceId{};
    Words words{};
};
Status ValidateOriginal(Kind,Words) noexcept;

// Zero is a valid ESSM ID. The marker distinguishes IDs from the original field.
class Store {
public:
    Store()=default;
    Store(const Store&)=delete;
    Store& operator=(const Store&)=delete;
    Result Hijack(Kind,Words&);
    // For newly produced native fields or validated sidecar metadata only.
    Result HijackFresh(Kind,Words&);
    Result Copy(Kind,Words&);
    Result Clear(Kind,Words&);
    Result Original(Kind,const Words&) const noexcept;
    Result UpdateOriginal(Kind,const Words&,Words) noexcept;
    Result Unwrap(Kind,Words&) noexcept;
    Result Rewrap(Kind,Words&,std::uint32_t) noexcept;
    std::size_t ActiveCount() const noexcept {return active_;}
    std::size_t SlotCount() const noexcept {return slots_.size();}
    bool CanAllocate(std::size_t count) const noexcept;
private:
    // Process-local handles. File IDs are assigned separately by Encoder.
    // An old copy must never be able to release the next occupant of a slot.
    static constexpr std::uint32_t kSlotCount = 1u << 18;
    static constexpr std::uint32_t Index(std::uint32_t id) {return id & (kSlotCount-1);}
    struct Slot {Words original{};std::uint32_t id{};Kind kind{};bool active{},exposed{};};
    Result Find(Kind,const Words&) const noexcept;
    Result FindId(Kind,std::uint32_t) const noexcept;
    Result Allocate(Kind,Words);
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_;
    std::size_t active_{};
};
}
