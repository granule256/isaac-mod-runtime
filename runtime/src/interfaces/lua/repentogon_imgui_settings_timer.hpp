#pragma once
#include <cstdint>
#include <limits>

namespace isaac::runtime::imgui_settings {
// Pinned IO.IniSavingRate=5 seconds; MarkIniSettingsDirty only starts an idle
// timer. Continued movement never extends that first dirty deadline.
class DirtyTimer {
    std::uint64_t now_{},deadline_{};bool pending_{};
    static constexpr std::uint64_t kDelay=5000;
    static std::uint64_t Add(std::uint64_t a,std::uint64_t b) noexcept {
        const auto maximum=std::numeric_limits<std::uint64_t>::max();return b>maximum-a?maximum:a+b;
    }
public:
    void Reset() noexcept {*this=DirtyTimer{};}
    void Mark() noexcept {if(!pending_){pending_=true;deadline_=Add(now_,kDelay);}}
    void Advance(std::uint64_t milliseconds) noexcept {now_=Add(now_,milliseconds);}
    bool Pending() const noexcept {return pending_;}
    bool Due() const noexcept {return pending_&&now_>=deadline_;}
    void Completed(bool success) noexcept {
        if(success){pending_=false;deadline_=0;}
        else if(pending_)deadline_=Add(now_,kDelay); // bounded failure retry
    }
};
// Same already-validated Horizon physical counter used by RuntimePerfTick.
// Settings time must also work when optional performance instrumentation is off.
inline std::uint64_t MonotonicMilliseconds() noexcept {
#if defined(__SWITCH__)
    std::uint64_t tick{};__asm__ __volatile__("mrs %0, cntpct_el0" : "=r"(tick));return tick/19200;
#else
    return 0;
#endif
}
} // namespace isaac::runtime::imgui_settings
