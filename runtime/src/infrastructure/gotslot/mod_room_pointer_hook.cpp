#include "mod_room_hook.hpp"
#include "mod_room_guards.hpp"
#include "native_room_events.hpp"
#include "mod_menu_native.hpp"
#include "runtime_constants.hpp"
#include "infrastructure/memory/engine_field_access.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "lib/util/sys/rw_pages.hpp"
#include <atomic>
#include <cstring>
namespace isaac::runtime {
namespace {
std::atomic<std::uintptr_t> s_ModRoomBase{};
std::atomic<std::uintptr_t> s_LevelRoomBase{};
std::atomic<std::uintptr_t> s_LevelInitBase{};
std::atomic<std::uintptr_t> s_ControlsBase{};
bool Window(const HookTarget& t,std::uintptr_t offset,std::size_t size) {
    const auto limit=t.imageSize?t.imageSize:t.codeSize;
    return t.base && offset<=limit && size<=limit-offset && t.base<=UINTPTR_MAX-offset-size &&
        engine_memory::EngineMemoryReadable(t.base+offset,size);
}
template<std::size_t N> bool Guard(const HookTarget& t,std::uintptr_t offset,const std::array<std::uint8_t,N>& bytes) {
    return Window(t,offset,N)&&!std::memcmp(engine_memory::AsObject(t.base+offset),bytes.data(),N);
}
}
extern "C" bool IsaacModRuntime_ModRoomPointerIntercept(void* config,int stage,int mode) {
    const auto base=s_ModRoomBase.load(std::memory_order_acquire);
    if(!base)__builtin_trap();
    const ModRoomLoadBindings native{
        engine_call::AsFunction<ModRoomLoadBindings::Load>(base+mod_rooms::kLoadOffset),
        &modmenu::LoadEngineModRoomsAfterStage};
    return LoadStageRoomsWithMods(native,config,stage,mode);
}
Status InstallModRoomPointerHook(const HookTarget& t) noexcept {
    if(t.buildId!=kTargetBuildId || !Guard(t,mod_rooms::kLoadOffset,mod_rooms::kLoadBytes) ||
       !Guard(t,mod_rooms::kUpdateOffset,mod_rooms::kUpdateBytes) ||
       !Guard(t,mod_rooms::kPltOffset,mod_rooms::kPltBytes) ||
       !Window(t,mod_rooms::kGotOffset,8) || ((t.base+mod_rooms::kGotOffset)&7))return Status{StatusCode::Rejected};
    const auto address=t.base+mod_rooms::kGotOffset;
    auto expected=__atomic_load_n(static_cast<const std::uintptr_t*>(engine_memory::AsObject(address)),__ATOMIC_ACQUIRE);
    if(expected!=t.base+mod_rooms::kLoadOffset&&expected!=t.base+kPltResolverOffset)return Status{StatusCode::Rejected};
    const auto previous=s_ModRoomBase.load(std::memory_order_acquire);
    if(previous&&previous!=t.base)return Status{StatusCode::Rejected};
    s_ModRoomBase.store(t.base,std::memory_order_release);
    const auto replacement=engine_call::AddressOfFunction(&IsaacModRuntime_ModRoomPointerIntercept);
    bool changed=false;
    if(engine_memory::EngineMemoryWritable(address,8))
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(address)),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    else {
        exl::util::RwPages pages(address,8);
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(pages.GetRw())),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);pages.Flush();
    }
    return changed?Status::Ok():Status{StatusCode::Rejected};
}
extern "C" void IsaacModRuntime_LevelRoomPointerIntercept(void* level) {
    const auto base=s_LevelRoomBase.load(std::memory_order_acquire);
    if(!base)__builtin_trap();
    CompleteNativeRoomLoad(engine_call::AsFunction<void(*)(void*)>(base+native_room::kLoadOffset),level);
}
Status InstallLevelRoomPointerHook(const HookTarget& t) noexcept {
    if(t.buildId!=kTargetBuildId || !Guard(t,native_room::kLoadOffset,native_room::kLoadBytes) ||
       !Guard(t,native_room::kTailOffset,native_room::kTailBytes) ||
       !Guard(t,native_room::kPltOffset,native_room::kPltBytes) ||
       !Window(t,native_room::kGotOffset,8) || ((t.base+native_room::kGotOffset)&7))return Status{StatusCode::Rejected};
    const auto address=t.base+native_room::kGotOffset;
    auto expected=__atomic_load_n(static_cast<const std::uintptr_t*>(engine_memory::AsObject(address)),__ATOMIC_ACQUIRE);
    if(expected!=t.base+native_room::kLoadOffset&&expected!=t.base+kPltResolverOffset)return Status{StatusCode::Rejected};
    const auto previous=s_LevelRoomBase.load(std::memory_order_acquire);
    if(previous&&previous!=t.base)return Status{StatusCode::Rejected};
    s_LevelRoomBase.store(t.base,std::memory_order_release);
    const auto replacement=engine_call::AddressOfFunction(&IsaacModRuntime_LevelRoomPointerIntercept);
    bool changed=false;
    if(engine_memory::EngineMemoryWritable(address,8))
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(address)),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    else {
        exl::util::RwPages pages(address,8);
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(pages.GetRw())),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);pages.Flush();
    }
    return changed?Status::Ok():Status{StatusCode::Rejected};
}
extern "C" void IsaacModRuntime_LevelInitPointerIntercept(void* level) {
    const auto base=s_LevelInitBase.load(std::memory_order_acquire);
    if(!base)__builtin_trap();
    CompleteNativeLevelInit(engine_call::AsFunction<void(*)(void*)>(base+native_level::kInitOffset),level);
}
static Status InstallRoomSlot(const HookTarget& t, std::atomic<std::uintptr_t>& published,
                              std::uintptr_t offset, std::uintptr_t original,
                              std::uintptr_t replacement) noexcept {
    if(!Window(t,offset,8) || ((t.base+offset)&7))return Status{StatusCode::Rejected};
    const auto address=t.base+offset;
    auto expected=__atomic_load_n(static_cast<const std::uintptr_t*>(engine_memory::AsObject(address)),__ATOMIC_ACQUIRE);
    if(expected!=t.base+original&&expected!=t.base+kPltResolverOffset)return Status{StatusCode::Rejected};
    const auto previous=published.load(std::memory_order_acquire);
    if(previous&&previous!=t.base)return Status{StatusCode::Rejected};
    published.store(t.base,std::memory_order_release);
    bool changed=false;
    if(engine_memory::EngineMemoryWritable(address,8))
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(address)),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
    else {
        exl::util::RwPages pages(address,8);
        changed=__atomic_compare_exchange_n(static_cast<std::uintptr_t*>(engine_memory::AsObject(pages.GetRw())),
            &expected,replacement,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);pages.Flush();
    }
    return changed?Status::Ok():Status{StatusCode::Rejected};
}
Status InstallLevelInitPointerHook(const HookTarget& t) noexcept {
    if(t.buildId!=kTargetBuildId || !Guard(t,native_level::kInitOffset,native_level::kInitBytes) ||
       !Guard(t,native_level::kPltOffset,native_level::kPltBytes))return Status{StatusCode::Rejected};
    return InstallRoomSlot(t,s_LevelInitBase,native_level::kGotOffset,native_level::kInitOffset,
        engine_call::AddressOfFunction(&IsaacModRuntime_LevelInitPointerIntercept));
}

// The console backdrop substitutes Isaac's controls for every extra player.
// Use the animation bound by LoadPlayers, including deliberately empty frames.
static void RenderStartingControls(void* backdrop) {
    const auto base=s_ControlsBase.load(std::memory_order_acquire);
    if(!base)__builtin_trap();
    const auto original=engine_call::AsFunction<void(*)(void*)>(base+starting_controls::kOriginalOffset);
    const auto readable=engine_memory::EngineMemoryReadable;
    std::uintptr_t slot{},manager{};
    std::int32_t type{};
    struct Vector { float x,y; };
    struct Bounds { float left,top,right; } bounds{};
    if(!engine_memory::ReadAt(base+kGameManagerGlobalSlotOffset,&slot,readable) ||
       !engine_memory::ReadAt(slot,&manager,readable) ||
       !engine_memory::ReadField(manager,0x1d730c,&type,readable) || type<=40 ||
       !engine_memory::ReadField(engine_memory::AddressOf(backdrop),0x5000,&bounds,readable))
        return original(backdrop);
    const auto lookup=engine_call::AsFunction<void*(*)(void*,int)>(base+starting_controls::kLookupOffset);
    auto* sprite=lookup(engine_memory::AsObject(manager+kManagerToModManagerOffset),type);
    if(!sprite)return original(backdrop);
    const Vector center{(bounds.left+bounds.right)*0.5f,bounds.top+91.f},zero{};
    using Render=void(*)(void*,const Vector*,const Vector*,const Vector*);
    engine_call::AsFunction<Render>(base+kSpriteRenderOffset)(sprite,&center,&zero,&zero);
}
Status InstallStartingRoomControls(const HookTarget& t) noexcept {
    using namespace starting_controls;
    if(t.buildId!=kTargetBuildId || !Guard(t,kOriginalOffset,kOriginalBytes) ||
       !Guard(t,kLookupOffset,kLookupBytes) || !Guard(t,kPltOffset,kPltBytes) ||
       !Guard(t,kSpriteRenderOffset,kSpriteRenderExpectedBytes))return Status{StatusCode::Rejected};
    return InstallRoomSlot(t,s_ControlsBase,kGotOffset,kOriginalOffset,
        engine_call::AddressOfFunction(&RenderStartingControls));
}
}
