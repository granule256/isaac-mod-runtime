#if defined(ISAAC_PRESENT_TRIAL)
namespace isaac::runtime { void SubmitPendingFrame(bool) noexcept; bool NoteFrameInput() noexcept; }
#endif
#include "console_lifecycle_hook.hpp"
#include "infrastructure/console/console_panel_guards.hpp"
#include "infrastructure/console/console_panel_storage.hpp"
#include "lua_runtime_state.hpp"
#include "online_engine_input.hpp"
#include "online_game_random.hpp"
#include "runtime_constants.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "lib/util/sys/rw_pages.hpp"
#include <cstdlib>
#include <cstring>

#if __has_include("online_pause_native.hpp")
#define ISAAC_RUNTIME_HAS_ONLINE_PAUSE_NATIVE 1
#include "online_pause_native.hpp"
#endif

namespace isaac::runtime {
namespace {
namespace native = console::native_panel;
using console::GameFrameFunction;
std::atomic<std::uintptr_t> s_ConsoleBase{};
console::FontDrawPredecessor s_FontDrawPredecessor{};
std::atomic<LuaRuntime::FontDrawStringFn> s_OriginalFontDraw{};
std::atomic<LuaRuntime::FontDrawStringScaledFn> s_OriginalScaledFontDraw{};
std::atomic<std::uintptr_t> s_ModNameReturnAddress{};
bool Window(const HookTarget& t,std::uintptr_t offset,std::size_t size) noexcept {
    const auto limit=t.imageSize?t.imageSize:t.codeSize;
    return t.base && offset<=limit && size<=limit-offset && t.base<=UINTPTR_MAX-offset-size &&
        engine_memory::EngineMemoryReadable(t.base+offset,size);
}
template<std::size_t N> bool Guard(const HookTarget& t,std::uintptr_t offset,const std::array<std::uint8_t,N>& bytes) noexcept {
    return offset<=t.codeSize && N<=t.codeSize-offset && Window(t,offset,N) &&
        !std::memcmp(engine_memory::AsObject(t.base+offset),bytes.data(),N);
}
constexpr std::uintptr_t kGameUpdateBodyAnchorOffset=0x3518C8;
constexpr std::array<std::uint8_t,16> kGameUpdateBodyAnchor={
    0xF3,0x03,0x00,0xAA,0xE0,0x03,0x14,0xAA,
    0x15,0xCB,0x8B,0x52,0x95,0x06,0xA0,0x72};
constexpr std::array<std::uint8_t,8> kOwnerRelayPrologue={
    0x50,0x00,0x00,0x58,0x00,0x02,0x1F,0xD6};
bool GuardGameUpdateEntry(const HookTarget& t) noexcept {
    namespace n=console::native_panel;
    if(!Guard(t,kGameUpdateBodyAnchorOffset,kGameUpdateBodyAnchor))return false;
    if(Guard(t,n::kGameUpdateOffset,n::kGameUpdateBytes))return true;
    if(!Guard(t,n::kGameUpdateOffset,kOwnerRelayPrologue))return false;
    std::uintptr_t target{};
    std::memcpy(&target,engine_memory::AsObject(
        t.base+n::kGameUpdateOffset+kOwnerRelayPrologue.size()),sizeof(target));
    return target!=0u&&(target&3u)==0u&&
        engine_memory::EngineMemoryReadable(target,sizeof(std::uint32_t));
}
bool Exchange(std::uintptr_t address,std::uintptr_t expected,std::uintptr_t replacement) noexcept {
    bool changed{};
    if(engine_memory::EngineMemoryWritable(address,8))
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(address)),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    else {
        exl::util::RwPages pages(address,8);
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(pages.GetRw())),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);pages.Flush();
    }
    const auto value=__atomic_load_n(static_cast<const std::uintptr_t*>(engine_memory::AsObject(address)),__ATOMIC_ACQUIRE);
    return changed && value==replacement;
}
template<std::size_t N>
bool RestorePublishedSlots(std::uintptr_t base,const std::uintptr_t(&offsets)[N],
                           const std::uintptr_t(&published)[N],
                           const std::uintptr_t(&originals)[N],std::size_t count) noexcept {
    bool allRestored=true;
    for(std::size_t i=0;i<count&&i<N;++i)
        allRestored=Exchange(base+offsets[i],published[i],originals[i])&&allRestored;
    return allRestored;
}
GameFrameFunction Original(std::uintptr_t offset) noexcept {
    const auto base=s_ConsoleBase.load(std::memory_order_acquire);
    if(!base)__builtin_trap();
    return engine_call::AsFunction<GameFrameFunction>(base+offset);
}

void ContinueGameInput(void* game) noexcept {
    console::RunConsoleGameInput(
        game, Original(console::native_panel::kGameInputOffset));
}

void ContinueGameUpdate(void* game) noexcept {
    console::RunConsoleGameUpdate(
        game, Original(console::native_panel::kGameUpdateOffset));
}

void ContinueGameInterpolate(void* game) noexcept {
    console::RunConsoleGameUpdate(
        game, Original(console::native_panel::kGameInterpolateOffset));
}

bool HasMultibyteUtf8(const char* text, const char** truncatedTail = nullptr) noexcept {
    if (!text) return false;
    bool multibyte = false;
    const auto* bytes = reinterpret_cast<const unsigned char*>(text);
    while (*bytes) {
        const auto* start = bytes;
        const auto lead = *bytes++;
        if (lead < 0x80) continue;
        if (lead < 0xC2 || lead > 0xF4) return false;
        const unsigned length = lead < 0xE0 ? 1 : lead < 0xF0 ? 2 : 3;
        const auto first = *bytes;
        if ((lead == 0xE0 && first < 0xA0) || (lead == 0xED && first >= 0xA0) ||
            (lead == 0xF0 && first < 0x90) || (lead == 0xF4 && first >= 0x90))
            return false;
        for (unsigned i = 0; i < length; ++i) {
            if ((*bytes & 0xC0) != 0x80) {
                // Menu_Mods formats the row into a 64-byte buffer with snprintf.
                if (truncatedTail && *bytes == 0 &&
                    bytes - reinterpret_cast<const unsigned char*>(text) == 63) {
                    *truncatedTail = reinterpret_cast<const char*>(start);
                    return true;
                }
                return false;
            }
            ++bytes;
        }
        multibyte = true;
    }
    return multibyte;
}

bool LoadCjkFont(void*& font, const char* path) noexcept {
    const auto construct = LuaRuntime::FontCtorThunk();
    const auto destroy = LuaRuntime::FontDestructorThunk();
    const auto load = LuaRuntime::FontLoadThunk();
    if (!construct || !destroy || !load) return false;
    void* allocation = std::malloc(kFontObjectSize + 15);
    if (!allocation) return true;
    const auto address = (engine_memory::AddressOf(allocation) + 15) & ~std::uintptr_t{15};
    auto* object = engine_memory::AsObject(address);
    construct(object);
    if (!load(object, path, nullptr)) {
        destroy(object);
        std::free(allocation);
        return true;
    }
    font = object;
    return true;
}

void* ConsoleCjkFont() noexcept {
    static void* font{};
    static bool attempted{};
    if (!attempted) attempted = LoadCjkFont(font, "font/cjk/lanapixel.fnt");
    return font;
}

void* ModMenuCjkFont() noexcept {
    static void* font{};
    static bool attempted{};
    if (!attempted) {
        // TeamMeat has transparent glyph backgrounds for the menu's dark text.
        attempted = LoadCjkFont(font, "font/teammeatfontextended12.fnt");
        if (attempted && !font) {
            (void)LoadCjkFont(font, "rom:/rp_patch/resources.zh/font/teammeatfontextended12.fnt");
        }
    }
    return font;
}

bool TryDrawConsoleUtf8(std::uintptr_t returnOffset, const char* text, float x, float y,
                       const void* color, int width, bool center) noexcept {
    bool consoleCall = false;
    for (const auto site : native::kConsoleFontDrawSites)
        consoleCall |= returnOffset == site + 4;
    if (!consoleCall || !HasMultibyteUtf8(text)) return false;
    const auto draw = LuaRuntime::FontDrawStringUTF8Thunk();
    if (!draw) return false;
    auto* font = ConsoleCjkFont();
    if (!font) return false;
    draw(font, text, x, y, color, width, center);
    return true;
}

bool TryDrawModNameUtf8(const char* text, float x, float y,
                        float scaleX, float scaleY, const void* color, int width,
                        bool center) noexcept {
    const char* truncatedTail = nullptr;
    if (!HasMultibyteUtf8(text, &truncatedTail)) return false;
    const auto draw = LuaRuntime::FontDrawStringScaledUTF8Thunk();
    if (!draw) return false;
    auto* font = ModMenuCjkFont();
    if (!font) return false;

    char repaired[64];
    if (truncatedTail) {
        const auto size = static_cast<std::size_t>(truncatedTail - text);
        std::memcpy(repaired, text, size);
        repaired[size] = '\0';
        text = repaired;
    }
    draw(font, text, x, y, scaleX, scaleY, color, width, center);
    return true;
}
}
extern "C" void IsaacModRuntime_ConsoleGameInput(void* game) {
#if defined(ISAAC_PRESENT_TRIAL)
    const bool inputFirst=isaac::runtime::NoteFrameInput();
#endif
    const online_game_random::Scope randomScope(online_engine_input::UsesVirtualControllers());
    const bool allowWorldInput=online_engine_input::AllowGameInput(game);
#if defined(ISAAC_RUNTIME_HAS_ONLINE_PAUSE_NATIVE)
    if(!console::ConsoleCapturesInput())
        static_cast<void>(online_pause_native::RunEngineGameInput(
            game,allowWorldInput?&ContinueGameInput:nullptr,allowWorldInput));
#else
    if(allowWorldInput)ContinueGameInput(game);
#endif
#if defined(ISAAC_PRESENT_TRIAL)
    if(inputFirst && allowWorldInput)isaac::runtime::SubmitPendingFrame(false);
#endif
}
extern "C" void IsaacModRuntime_ConsoleGameUpdate(void* game) {
    if(console::ConsolePaused()) {
        ++console::Panel().pausedUpdates;
        online_engine_input::CancelGameUpdate();
        return;
    }
    const online_game_random::Scope randomScope(online_engine_input::UsesVirtualControllers());
    if(!online_engine_input::BeginGameUpdate(game))return;
#if defined(ISAAC_RUNTIME_HAS_ONLINE_PAUSE_NATIVE)
    static_cast<void>(online_pause_native::RunEngineGameUpdate(
        game,online_pause_native::InstalledBase(),&ContinueGameUpdate));
#else
    ContinueGameUpdate(game);
#endif
    online_engine_input::EndGameUpdate();
#if defined(ISAAC_PRESENT_TRIAL)
    isaac::runtime::SubmitPendingFrame(false);
#endif
}
extern "C" void IsaacModRuntime_ConsoleGameRender(void* game) {
    console::RunConsoleGameRender(game,Original(console::native_panel::kGameRenderOffset));
}
extern "C" void IsaacModRuntime_ConsoleGameInterpolate(void* game) {
    // Manager在正常Game::Update之外调用；Room::Interpolate还会执行玩家Update。
    if(!online_engine_input::AllowGameInterpolate())return;
    const online_game_random::Scope randomScope(online_engine_input::UsesVirtualControllers());
#if defined(ISAAC_RUNTIME_HAS_ONLINE_PAUSE_NATIVE)
    static_cast<void>(online_pause_native::RunEngineGameInterpolate(
        game,online_pause_native::InstalledBase(),&ContinueGameInterpolate));
#else
    ContinueGameInterpolate(game);
#endif
    online_engine_input::EndGameInterpolate();
#if defined(ISAAC_PRESENT_TRIAL)
    isaac::runtime::SubmitPendingFrame(false);
#endif
}
extern "C" void IsaacModRuntime_ConsoleFontDraw(void* font, const char* text, float x, float y,
                                               const void* color, int width, bool center) {
    const auto base = s_ConsoleBase.load(std::memory_order_acquire);
    if (!base) __builtin_trap();
    const auto caller = engine_memory::AddressOf(__builtin_return_address(0));
    if (TryDrawConsoleUtf8(caller - base, text, x, y, color, width, center)) return;
    const auto draw = s_OriginalFontDraw.load(std::memory_order_acquire);
    draw(font, text, x, y, color, width, center);
}

extern "C" void IsaacModRuntime_ModMenuFontDraw(void* font, const char* text, float x, float y,
                                                float scaleX, float scaleY, const void* color,
                                                int width, bool center) {
    const auto caller = engine_memory::AddressOf(__builtin_return_address(0));
    const auto returnAddress = s_ModNameReturnAddress.load(std::memory_order_acquire);
    if (caller == returnAddress &&
        TryDrawModNameUtf8(text, x, y, scaleX, scaleY,
                           color, width, center)) return;
    const auto draw = s_OriginalScaledFontDraw.load(std::memory_order_acquire);
    draw(font, text, x, y, scaleX, scaleY, color, width, center);
}

bool InstallModMenuFontDraw(const HookTarget& target,
                            const ModMenuFontDrawBinding& binding) noexcept {
    if (target.buildId != kTargetBuildId ||
        !Guard(target, binding.callSite, binding.callBytes) ||
        !Guard(target, binding.plt, binding.pltBytes) ||
        !Guard(target, binding.original, binding.originalBytes) ||
        !Window(target, binding.got, sizeof(std::uintptr_t))) return false;

    const auto slot = target.base + binding.got;
    const auto previous = __atomic_load_n(
        static_cast<const std::uintptr_t*>(engine_memory::AsObject(slot)), __ATOMIC_ACQUIRE);
    const auto original = target.base + binding.original;
    const auto replacement = engine_call::AddressOfFunction(&IsaacModRuntime_ModMenuFontDraw);
    if (previous == replacement) return true;
    if (previous != original && previous != target.base + kPltResolverOffset) return false;
    s_OriginalScaledFontDraw.store(
        engine_call::AsFunction<LuaRuntime::FontDrawStringScaledFn>(original),
        std::memory_order_release);
    s_ModNameReturnAddress.store(target.base + binding.callSite + 4, std::memory_order_release);
    return Exchange(slot, previous, replacement);
}

bool InstallConsoleFontDraw(const HookTarget& t, LuaRuntime::FontDrawStringFn original) noexcept {
    namespace n=console::native_panel;
    if (!original || !Guard(t,n::kFontDrawPltOffset,n::kFontDrawPltBytes) ||
        !Window(t,n::kFontDrawGot,sizeof(std::uintptr_t))) return false;
    for (const auto site : n::kConsoleFontDrawSites) {
        const auto branch = 0x94000000U | static_cast<std::uint32_t>((n::kFontDrawPltOffset-site)/4);
        const std::array<std::uint8_t,4> bytes{
            static_cast<std::uint8_t>(branch),static_cast<std::uint8_t>(branch>>8),
            static_cast<std::uint8_t>(branch>>16),static_cast<std::uint8_t>(branch>>24)};
        if (!Guard(t,site,bytes)) return false;
    }
    const auto slot = t.base + n::kFontDrawGot;
    const auto previous=__atomic_load_n(static_cast<const std::uintptr_t*>(engine_memory::AsObject(slot)),__ATOMIC_ACQUIRE);
    auto fallback = original;
    if (s_FontDrawPredecessor && previous == engine_call::AddressOfFunction(s_FontDrawPredecessor))
        fallback = s_FontDrawPredecessor;
    else if (previous != engine_call::AddressOfFunction(original) && previous != t.base+kPltResolverOffset)
        return false;
    s_OriginalFontDraw.store(fallback,std::memory_order_release);
    return Exchange(slot,previous,engine_call::AddressOfFunction(&IsaacModRuntime_ConsoleFontDraw));
}

void console::RegisterFontDrawPredecessor(FontDrawPredecessor draw) noexcept {
    s_FontDrawPredecessor = draw;
}

void console::PrepareConsoleFontRendering() noexcept {
    static bool attempted{};
    if (attempted || !Panel().hooksReady) return;
    const auto base = s_ConsoleBase.load(std::memory_order_acquire);
    const auto draw = LuaRuntime::FontDrawStringThunk();
    if (!base || !draw) return;
    attempted = true;
    // The lifecycle installer has already checked the module build ID.
    static_cast<void>(InstallConsoleFontDraw(
        {base,kGameModuleRangeCheckSize,kGameModuleRangeCheckSize,kTargetBuildId}, draw));
}

Status InstallConsoleLifecycleHook(const HookTarget& t) noexcept {
    namespace n=console::native_panel;
    if(t.buildId!=kTargetBuildId || console::Panel().hooksReady ||
       !Guard(t,n::kGameInputOffset,n::kGameInputBytes) || !Guard(t,n::kGameInputPltOffset,n::kGameInputPltBytes) ||
       !GuardGameUpdateEntry(t) || !Guard(t,n::kGameUpdatePltOffset,n::kGameUpdatePltBytes) ||
       !Guard(t,n::kGameRenderOffset,n::kGameRenderBytes) || !Guard(t,n::kGameRenderPltOffset,n::kGameRenderPltBytes) ||
       !Guard(t,n::kGameInterpolateOffset,n::kGameInterpolateBytes) || !Guard(t,n::kGameInterpolatePltOffset,n::kGameInterpolatePltBytes))
        return Status{StatusCode::Rejected};
    const std::uintptr_t slots[]={n::kGameInputGot,n::kGameUpdateGot,n::kGameRenderGot,n::kGameInterpolateGot};
    const std::uintptr_t targets[]={n::kGameInputOffset,n::kGameUpdateOffset,n::kGameRenderOffset,n::kGameInterpolateOffset};
    const std::uintptr_t replacements[]={engine_call::AddressOfFunction(&IsaacModRuntime_ConsoleGameInput),
        engine_call::AddressOfFunction(&IsaacModRuntime_ConsoleGameUpdate),engine_call::AddressOfFunction(&IsaacModRuntime_ConsoleGameRender),
        engine_call::AddressOfFunction(&IsaacModRuntime_ConsoleGameInterpolate)};
    constexpr std::size_t slotCount=sizeof(slots)/sizeof(slots[0]);
    static_assert(sizeof(slots)==sizeof(targets) && sizeof(slots)==sizeof(replacements));
    std::uintptr_t previous[slotCount]{};
    for(unsigned i=0;i<slotCount;++i){
        if(!Window(t,slots[i],8) || ((t.base+slots[i])&7))return Status{StatusCode::Rejected};
        previous[i]=__atomic_load_n(static_cast<const std::uintptr_t*>(engine_memory::AsObject(t.base+slots[i])),__ATOMIC_ACQUIRE);
        if(previous[i]!=t.base+targets[i] && previous[i]!=t.base+kPltResolverOffset)return Status{StatusCode::Rejected};
    }
    const auto old=s_ConsoleBase.load(std::memory_order_acquire);
    if(old && old!=t.base)return Status{StatusCode::Rejected};
    s_ConsoleBase.store(t.base,std::memory_order_release);
    for(unsigned i=0;i<slotCount;++i){
        if(Exchange(t.base+slots[i],previous[i],replacements[i]))continue;
        // 只恢复本安装器发布的槽；失败状态下不开放控制台，包装仍安全转发。
        if(RestorePublishedSlots(t.base,slots,replacements,previous,i+1))
            s_ConsoleBase.store(0,std::memory_order_release);
        return Status{StatusCode::Rejected};
    }
#if defined(ISAAC_RUNTIME_HAS_ONLINE_PAUSE_NATIVE)
    if(!online_pause_native::Install(t.base)){
        if(RestorePublishedSlots(
               t.base,slots,replacements,previous,slotCount))
            s_ConsoleBase.store(0,std::memory_order_release);
        return Status{StatusCode::Rejected};
    }
#endif
    console::Panel().hooksReady=true;
    return Status::Ok();
}
}
