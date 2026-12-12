#pragma once

#include <array>
#include <cstdint>

namespace isaac::runtime::completion_marks {

inline constexpr std::uint32_t kPre = 1047;
inline constexpr std::uint32_t kPost = 1048;
using Marks = std::array<std::int32_t, 15>;
inline constexpr std::array<int, 12> kNativeMarks = {
    0, 1, 2, 3, 4, 5, 6, 7, 9, 12, 13, 14};
// PC SetCompletionMarks uses actualmarks rather than the ascending Fill/Clear
// loop. Callback order is observable (including reentry and hard-pair state).
inline constexpr std::array<int, 12> kNativeSetOrder = {
    0, 2, 6, 9, 1, 4, 13, 12, 14, 7, 3, 5};

enum class Outcome { Applied, Vetoed, Unchanged, Invalid, Unavailable,
                     PersistenceFailed };
struct Decision { bool failed{}, hasBoolean{}, boolean{}; };
struct Callbacks {
    void* context{};
    bool (*listening)(void*, std::uint32_t) noexcept{};
    // Lua ABI: filter=player, arguments=(mark, player). Only false vetoes.
    Decision (*dispatch)(void*, std::uint32_t, int mark, int player) noexcept{};
    void (*track)(void*, int mark, int player) noexcept{};
};
struct CustomStore {
    void* context{};
    // The owner resolves completionparent/name/tainted identity and save slot.
    // Read must yield zero marks for a valid character with no stored entry.
    bool (*read)(void*, int player, Marks&) noexcept{};
    bool (*write)(void*, int player, const Marks&) noexcept{};
    bool (*persist)(void*) noexcept{};
};
struct NativeStore {
    void* context{};
    std::int32_t (*read)(void*, int mark, int player) noexcept{};
    // MUST call the hooked IncreaseEventCounter, not a raw memory write or
    // original trampoline: PC native setters also enter the counter producer.
    void (*increase)(void*, int mark, int player, std::int32_t delta) noexcept{};
};

// Game-thread-only producer context, restored across recursive setters/records.
// This describes the outer request ONLY. The native counter callback must use
// the fixed PC inverse map, including its shared Greed counter alias; PC does
// not use producer context or difficulty to choose its callback mark.
struct NativeCompletionContext { int mark{-1}, player{-1}; };
inline NativeCompletionContext g_NativeCompletionContext;
class NativeCompletionScope {
public:
    explicit NativeCompletionScope(int mark, int player = -1) noexcept
        : previous_(g_NativeCompletionContext) { g_NativeCompletionContext = {mark, player}; }
    ~NativeCompletionScope() { g_NativeCompletionContext = previous_; }
    NativeCompletionScope(const NativeCompletionScope&) = delete;
    NativeCompletionScope& operator=(const NativeCompletionScope&) = delete;
private:
    NativeCompletionContext previous_;
};

constexpr bool ValidMark(int mark) noexcept { return mark >= 0 && mark < 15; }
constexpr bool NativeMark(int mark) noexcept {
    return ValidMark(mark) && mark != 8 && mark != 10;
}
inline bool Pre(int mark, int player, const Callbacks& callbacks) noexcept {
    if (!callbacks.listening || !callbacks.dispatch ||
        !callbacks.listening(callbacks.context, kPre)) return true;
    const auto result = callbacks.dispatch(callbacks.context, kPre, mark, player);
    return result.failed || !result.hasBoolean || result.boolean;
}
inline void Post(int mark, int player, const Callbacks& callbacks,
                 bool track = true) noexcept {
    if (track && callbacks.track)
        callbacks.track(callbacks.context, mark, player);
    if (callbacks.listening && callbacks.dispatch &&
        callbacks.listening(callbacks.context, kPost))
        static_cast<void>(callbacks.dispatch(callbacks.context, kPost, mark, player));
}
inline bool Ready(const CustomStore& store, bool persist = true) noexcept {
    return store.read && store.write && (!persist || store.persist);
}
inline Outcome Persist(const CustomStore& store) noexcept {
    return store.persist && store.persist(store.context)
        ? Outcome::Applied : Outcome::PersistenceFailed;
}
inline void NormalizeGreed(Marks& marks) noexcept {
    if (marks[7] == 2) marks[11] = 2;
    if (marks[11] > 0) marks[7] = marks[11] = 2;
}

// CompletionTracker.cpp @03e04726f37a: custom RecordPlayerCompletion stores
// before trackers/post, then persists ONCE after the entire player loop.
// The caller applies achievement-disallowed/PGD-readonly gates first.
inline Outcome RecordCustomMark(int player, int mark, int value,
                               const CustomStore& store,
                               const Callbacks& callbacks) noexcept {
    if (player <= 40 || !ValidMark(mark) || value < 1 || value > 2)
        return Outcome::Invalid;
    if (!Ready(store, false)) return Outcome::Unavailable;
    Marks marks{};
    if (!store.read(store.context, player, marks)) return Outcome::Unavailable;
    if (marks[mark] >= value) return Outcome::Unchanged;
    if (!Pre(mark, player, callbacks)) return Outcome::Vetoed;
    // A pre listener may have written a different mark recursively.
    if (!store.read(store.context, player, marks)) return Outcome::Unavailable;
    marks[mark] = value;
    if (!store.write(store.context, player, marks)) return Outcome::Unavailable;
    Post(mark, player, callbacks);
    return Outcome::Applied;
}

inline Outcome SetCustomMark(int player, int mark, int value,
                            const CustomStore& store,
                            const Callbacks& callbacks) noexcept {
    if (player <= 40 || !ValidMark(mark) || value < 0 || value > 2)
        return Outcome::Invalid;
    if (!Ready(store)) return Outcome::Unavailable;
    if (value && !Pre(mark, player, callbacks)) return Outcome::Vetoed;
    Marks marks{};
    if (!store.read(store.context, player, marks)) return Outcome::Unavailable;
    // GetMarksForPlayer normalizes the existing snapshot; the requested
    // single mark is assigned afterwards (it is not normalized again).
    NormalizeGreed(marks);
    marks[mark] = value;
    if (!store.write(store.context, player, marks)) return Outcome::Unavailable;
    const auto result = Persist(store);
    if (result == Outcome::Applied && value) Post(mark, player, callbacks);
    return result;
}

inline Outcome SetCustomMarks(int player, Marks marks, const CustomStore& store,
                             const Callbacks& callbacks) noexcept {
    if (player <= 40) return Outcome::Invalid;
    for (auto value : marks) if (value < 0 || value > 2) return Outcome::Invalid;
    if (!Ready(store)) return Outcome::Unavailable;
    NormalizeGreed(marks);
    // PC table setter notifies before committing the complete table. Do not
    // silently change this to single-set ordering: Lua can observe the store.
    for (int mark = 0; mark < 15; ++mark) {
        if (!marks[mark]) continue;
        if (Pre(mark, player, callbacks)) {
            Post(mark, player, callbacks);
        } else {
            Marks live{};
            if (!store.read(store.context, player, live)) return Outcome::Unavailable;
            marks[mark] = live[mark];
        }
    }
    if (!store.write(store.context, player, marks)) return Outcome::Unavailable;
    return Persist(store);
}

inline Outcome FillCustomMarks(int player, const CustomStore& store,
                              const Callbacks& callbacks) noexcept {
    if (player <= 40) return Outcome::Invalid;
    if (!Ready(store)) return Outcome::Unavailable;
    // Unlike native Fill, pinned PC custom Fill visits all 15 array slots.
    for (int mark = 0; mark < 15; ++mark) {
        if (!Pre(mark, player, callbacks)) continue;
        Marks live{};
        if (!store.read(store.context, player, live)) return Outcome::Unavailable;
        live[mark] = 2;
        if (!store.write(store.context, player, live)) return Outcome::Unavailable;
        Post(mark, player, callbacks);
    }
    return Persist(store);
}
inline Outcome ClearCustomMarks(int player, const CustomStore& store) noexcept {
    if (player <= 40) return Outcome::Invalid;
    if (!Ready(store)) return Outcome::Unavailable;
    if (!store.write(store.context, player, Marks{})) return Outcome::Unavailable;
    return Persist(store);
}

inline Outcome SetNativeMark(int player, int mark, int value,
                            const NativeStore& store, const Callbacks& callbacks,
                            bool track = true) noexcept {
    if (player < 0 || player > 40 || !NativeMark(mark) || value < 0 || value > 2)
        return Outcome::Invalid;
    if (!store.read || !store.increase) return Outcome::Unavailable;
    if (value && !Pre(mark, player, callbacks)) return Outcome::Vetoed;
    const auto eventMark = mark == 11 ? 7 : mark;
    const auto previous = store.read(store.context, eventMark, player);
    const auto replacement = (static_cast<std::uint32_t>(previous) & ~3U) |
                             static_cast<std::uint32_t>(value);
    // Native counters are nonnegative. Refuse malformed values rather than
    // introducing signed overflow in the two PC-compatible delta calls.
    if (previous < 0 || replacement > 0x7fffffffU) return Outcome::Unavailable;
    NativeCompletionScope context(mark, player);
    store.increase(store.context, eventMark, player, -previous);
    store.increase(store.context, eventMark, player,
                   static_cast<std::int32_t>(replacement));
    if (value) Post(mark, player, callbacks, track);
    return Outcome::Applied;
}
inline Outcome SetNativeMarks(int player, Marks marks, const NativeStore& store,
                             const Callbacks& callbacks) noexcept {
    if (player < 0 || player > 40) return Outcome::Invalid;
    for (auto value : marks) if (value < 0 || value > 2) return Outcome::Invalid;
    if (!store.read || !store.increase) return Outcome::Unavailable;
    NormalizeGreed(marks);
    for (auto mark : kNativeSetOrder) {
        const auto result = SetNativeMark(player, mark, marks[mark], store, callbacks, false);
        if (result != Outcome::Applied && result != Outcome::Vetoed) return result;
    }
    return Outcome::Applied;
}
inline Outcome FillNativeMarks(int player, const NativeStore& store,
                              const Callbacks& callbacks) noexcept {
    if (player < 0 || player > 40) return Outcome::Invalid;
    if (!store.read || !store.increase) return Outcome::Unavailable;
    for (auto mark : kNativeMarks) {
        if (store.read(store.context, mark, player) < 2 && Pre(mark, player, callbacks)) {
            NativeCompletionScope context(mark, player);
            store.increase(store.context, mark, player, 2);
            Post(mark, player, callbacks, false);
        }
    }
    return Outcome::Applied;
}
inline Outcome ClearNativeMarks(int player, const NativeStore& store) noexcept {
    if (player < 0 || player > 40) return Outcome::Invalid;
    if (!store.read || !store.increase) return Outcome::Unavailable;
    for (auto mark : kNativeMarks) {
        const auto previous = store.read(store.context, mark, player);
        if (previous < 0) return Outcome::Unavailable;
        store.increase(store.context, mark, player, -previous);
    }
    return Outcome::Applied;
}

} // namespace isaac::runtime::completion_marks
