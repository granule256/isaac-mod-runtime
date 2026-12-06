#include "input_poll_hook.hpp"
#include "input_poll_guards.hpp"
#include "runtime_constants.hpp"
#include "application/callback/callback_dispatcher.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "online_engine_input.hpp"
#include "lib/util/sys/rw_pages.hpp"

#include <atomic>
#include <cstring>

namespace isaac::runtime {
extern "C" void IsaacModRuntime_NativeInputPollIntercept(void* manager);
namespace {
std::atomic<std::uintptr_t> s_InputPollOriginal{};
std::atomic<std::uintptr_t> s_ControllerDisconnectOriginal{};

NativeInputPollFn CurrentInputPollOriginal() noexcept {
    const auto original = s_InputPollOriginal.load(std::memory_order_acquire);
    if (!original) __builtin_trap();
    return engine_call::AsFunction<NativeInputPollFn>(original);
}

bool Window(const HookTarget& target, std::uintptr_t offset, std::size_t size) {
    const auto limit = target.imageSize ? target.imageSize : target.codeSize;
    return target.base && offset <= limit && size <= limit - offset &&
           target.base <= UINTPTR_MAX - offset - size &&
           engine_memory::EngineMemoryReadable(target.base + offset, size);
}

template<std::size_t N>
bool Guard(const HookTarget& target, std::uintptr_t offset,
           const std::array<std::uint8_t, N>& bytes) {
    return Window(target, offset, N) &&
           !std::memcmp(engine_memory::AsObject(target.base + offset), bytes.data(), N);
}

bool ExchangePointer(std::uintptr_t address, std::uintptr_t expected,
                     std::uintptr_t replacement) {
    const auto exchange = [&](std::uintptr_t writable) {
        return __atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(writable)),
            &expected, replacement, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
    };
    if (engine_memory::EngineMemoryWritable(address, sizeof(std::uintptr_t)))
        return exchange(address);
    exl::util::RwPages pages(address, sizeof(std::uintptr_t));
    const bool changed = exchange(pages.GetRw());
    pages.Flush();
    return changed;
}

struct PointerPatch {
    std::uintptr_t address{};
    std::uintptr_t expected{};
    std::uintptr_t replacement{};
    bool owned{};
};

bool RollbackInputPoll(const PointerPatch& patch) {
    if (!patch.owned) return true;
    if (!ExchangePointer(
            patch.address,patch.replacement,patch.expected)) return false;
    s_InputPollOriginal.store(0,std::memory_order_release);
    return true;
}

[[maybe_unused]] bool HandleControllerDisconnect(
    void* pause, std::uint32_t controllerId, std::uint32_t player) {
    if (online_engine_input::UsesVirtualControllers()) return false;
    const auto original = s_ControllerDisconnectOriginal.load(std::memory_order_acquire);
    return engine_call::AsFunction<bool (*)(void*, std::uint32_t, std::uint32_t)>(original)(
        pause, controllerId, player);
}

[[maybe_unused]] bool InstallControllerDisconnect(
    const HookTarget& target,PointerPatch& patch) {
    constexpr std::uintptr_t entry = 0x432024;
    constexpr std::uintptr_t plt = 0x67E1A0;
    constexpr std::uintptr_t got = 0xAA5038;
    constexpr std::array<std::uint8_t, 16> entryBytes{
        0xff,0x83,0x02,0xd1,0xfd,0x7b,0x04,0xa9,0xfd,0x03,0x01,0x91,0xfc,0x6f,0x05,0xa9};
    constexpr std::array<std::uint8_t, 16> pltBytes{
        0x30,0x21,0x00,0xf0,0x11,0x1e,0x40,0xf9,0x10,0xe2,0x00,0x91,0x20,0x02,0x1f,0xd6};
    if (!Guard(target, entry, entryBytes) || !Guard(target, plt, pltBytes) ||
        !Window(target, got, sizeof(std::uintptr_t))) return false;
    const auto address = target.base + got;
    const auto old = __atomic_load_n(static_cast<const std::uintptr_t*>(
        engine_memory::AsObject(address)), __ATOMIC_ACQUIRE);
    const auto replacement = engine_call::AddressOfFunction(&HandleControllerDisconnect);
    const auto original = target.base + entry;
    patch={address,old,replacement,false};
    if (old == replacement) {
        const auto previous=s_ControllerDisconnectOriginal.load(std::memory_order_acquire);
        return previous==original;
    }
    if (old != original && old != target.base + kPltResolverOffset) return false;
    const auto previous=s_ControllerDisconnectOriginal.load(std::memory_order_acquire);
    if (previous && previous != original) return false;
    s_ControllerDisconnectOriginal.store(original, std::memory_order_release);
    if (!ExchangePointer(address, old, replacement)) {
        s_ControllerDisconnectOriginal.store(previous,std::memory_order_release);
        return false;
    }
    patch.owned=true;
    return true;
}

[[maybe_unused]] bool RollbackControllerDisconnect(const PointerPatch& patch) {
    if (!patch.owned) return true;
    if (!ExchangePointer(
            patch.address,patch.replacement,patch.expected)) return false;
    s_ControllerDisconnectOriginal.store(0,std::memory_order_release);
    return true;
}
template<typename InstallDisconnectFn,typename BindEngineImageFn,
         typename RollbackPollFn,typename RollbackDisconnectFn>
Status InstallNativeInputPollHookWith(
    const HookTarget& target,InstallDisconnectFn installDisconnect,
    BindEngineImageFn bindEngineImage,RollbackPollFn rollbackPoll,
    RollbackDisconnectFn rollbackDisconnect) noexcept {
    if (target.buildId != kTargetBuildId ||
        !Guard(target, input_poll::kPollOffset, input_poll::kPollBytes) ||
        !Guard(target, input_poll::kPltOffset, input_poll::kPltBytes) ||
        !Window(target, input_poll::kGotOffset, sizeof(std::uintptr_t)) ||
        ((target.base + input_poll::kGotOffset) & 7)) return Status{StatusCode::Rejected};

    const auto address = target.base + input_poll::kGotOffset;
    const auto expected = __atomic_load_n(static_cast<const std::uintptr_t*>(
        engine_memory::AsObject(address)), __ATOMIC_ACQUIRE);
    const auto original = target.base + input_poll::kPollOffset;
    const auto replacement =
        engine_call::AddressOfFunction(&IsaacModRuntime_NativeInputPollIntercept);
    const auto previous = s_InputPollOriginal.load(std::memory_order_acquire);
    PointerPatch pollPatch{address,expected,replacement,false};

    if (expected == replacement) {
        // A failed rollback may deliberately leave our wrapper published. A
        // retry can reuse it only when the matching original is still valid.
        if constexpr (online_engine_input::kCompiledIn) {
            if (previous != original)
                return Status{StatusCode::Rejected};
        } else {
            return Status{StatusCode::Rejected};
        }
    } else {
        if (expected != original && expected != target.base + kPltResolverOffset)
            return Status{StatusCode::Rejected};
        if (previous && previous != original)
            return Status{StatusCode::Rejected};
        // Publish the callable target before exposing the intercept through
        // the GOT. Restore this exact slot if any later child step fails.
        s_InputPollOriginal.store(original, std::memory_order_release);
        if (!ExchangePointer(address, expected, replacement)) {
            s_InputPollOriginal.store(previous,std::memory_order_release);
            return Status{StatusCode::Rejected};
        }
        pollPatch.owned=true;
    }

    PointerPatch disconnectPatch{};
    if (!installDisconnect(target,disconnectPatch)) {
        static_cast<void>(rollbackPoll(pollPatch));
        return Status{StatusCode::Rejected};
    }
    if (!bindEngineImage(target.base)) {
        static_cast<void>(rollbackDisconnect(disconnectPatch));
        static_cast<void>(rollbackPoll(pollPatch));
        return Status{StatusCode::Rejected};
    }
    return Status::Ok();
}
} // namespace

extern "C" void IsaacModRuntime_NativeInputPollIntercept(void* manager) {
    online_engine_input::BeforeNativePoll(manager);
    CurrentInputPollOriginal()(manager);
    online_engine_input::AfterNativePoll(manager);
    NativeFrameClock::CompleteInputPoll();
}

Status InstallNativeInputPollHook(const HookTarget& target) noexcept {
    if constexpr (online_engine_input::kCompiledIn) {
        return InstallNativeInputPollHookWith(
            target,InstallControllerDisconnect,
            +[](std::uintptr_t base){return online_engine_input::BindEngineImage(base);},
            RollbackInputPoll,RollbackControllerDisconnect);
    }
    return InstallNativeInputPollHookWith(
        target,
        +[](const HookTarget&,PointerPatch& patch){patch={};return true;},
        +[](std::uintptr_t){return true;},RollbackInputPoll,
        +[](const PointerPatch&){return true;});
}
} // namespace isaac::runtime
