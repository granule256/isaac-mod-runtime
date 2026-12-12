#pragma once

#include <array>
#include <cstdint>

namespace isaac::runtime { struct EngineColorMod; struct RepentogonBatch; struct ExtendedCallbackState; struct Api600MultiShotParams; struct Api600TearParams; }

namespace isaac::runtime::repentogon {
struct BombCallbackParams;
struct SpriteSheetCallbackChange;
inline constexpr std::uint32_t kPreRenderCallbackId = 1135;
inline constexpr std::uint32_t kPreMusicPlayJingleCallbackId = 1094;

constexpr bool UsesItemConfigCallbackFilter(std::uint32_t id) noexcept {
    return id == 1268 || id == 1269 || id == 1273 || id == 1274 ||
           (id >= 1281 && id <= 1284);
}
struct Vector { float x{}, y{}; };
struct Sound {
    std::int32_t id{};
    float volume{};
    std::int32_t delay{};
    bool loop{};
    float pitch{}, pan{};
};
enum class EventKind {
    Global, Entity, EntityRender, Grid, GridRender, Collision, Sound, IntegerPair, AddCollectible,
    SaveSlot, RoomDescriptor, Number, LevelGenerator, LevelGeneratorRoom, BossPool, CollectibleRemoved,
    Boolean, FiredEntity, PlayerActiveMinUsableCharge, PlayerHudActive,
    PlayerAddHearts, ShopItemPrice, ItemText, PlayerLifecycle, NpcTarget,
    UseCard, MusicPlay, PickupMorph, WeaponFired, CustomCache, PickupVoid,
    PlayerHudHearts, LegacyMultiShot, PlayerGridCollision, ActiveMaxCharge,
    PlayerHeartLimit, PlayerHealthType, TrinketAdded, PickupLootList, SlotPrize, BackdropColor,
    NativeBatch2, PostUseItem, RoomDescriptorPair, BackwardsRoom, TearHitParams, BombDamage, BombTearflagEffects, TearflagEffects
};
enum class NativeCallbackArgumentKind : std::uint8_t {
    Integer, Boolean, Float, Entity, Grid, ItemConfig, Color, Vector, EngineString, RoomConfig, GridDesc, IntegerList, HistoryHud
};
struct NativeCallbackArgument {
    NativeCallbackArgumentKind kind{NativeCallbackArgumentKind::Integer};
    std::uintptr_t object{};
    std::int64_t integer{};
    float number{};
};
struct NativeCallbackArguments {
    static constexpr std::size_t kMaximum = 8;
    std::array<NativeCallbackArgument, kMaximum> items{};
    std::uint8_t count{};
    bool filterByFirst{};
    bool hasTextFilter{};
    std::uintptr_t textFilterObject{};

    void AddInteger(std::int64_t value) noexcept {
        Push({NativeCallbackArgumentKind::Integer, 0, value, 0});
    }
    void AddBoolean(bool value) noexcept {
        Push({NativeCallbackArgumentKind::Boolean, 0, value ? 1 : 0, 0});
    }
    void AddFloat(float value) noexcept {
        Push({NativeCallbackArgumentKind::Float, 0, 0, value});
    }
    void AddEntity(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::Entity, value, 0, 0});
    }
    void AddGrid(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::Grid, value, 0, 0});
    }
    void AddItemConfig(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::ItemConfig, value, 0, 0});
    }
    void AddColor(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::Color, value, 0, 0});
    }
    void AddVector(const Vector* value) noexcept {
        Push({NativeCallbackArgumentKind::Vector,
              reinterpret_cast<std::uintptr_t>(value), 0, 0});
    }
    void AddEngineString(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::EngineString, value, 0, 0});
    }
    void AddRoomConfig(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::RoomConfig, value, 0, 0});
    }
    void AddGridDesc(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::GridDesc, value, 0, 0});
    }
    void AddHistoryHud(std::uintptr_t value) noexcept {
        Push({NativeCallbackArgumentKind::HistoryHud,value,0,0});
    }
    void AddIntegerList(std::uintptr_t values,std::uint8_t length) noexcept {
        Push({NativeCallbackArgumentKind::IntegerList,values,length,0});
    }

private:
    void Push(NativeCallbackArgument value) noexcept {
        if (count < kMaximum) items[count++] = value;
    }
};
struct HistoryHudHideSink {
    void* user{};
    void (*add)(void*,std::int64_t,bool) noexcept{};
};
struct Event {
    std::uint32_t id{};
    EventKind kind{EventKind::Global};
    std::uintptr_t object{}, collider{};
    const Vector* offset{};
    bool low{};
    Sound* sound{};
    std::int32_t first{}, second{}, third{}, fourth{};
    float number{};
    const Vector* chargeBar{};
    float scale{};
    const char* title{};
    const char* subtitle{};
    std::uint64_t damageFlags{};
    Api600MultiShotParams* multiShot{};
    Api600TearParams* tearParams{};
    BombCallbackParams* bomb{};
    SpriteSheetCallbackChange* sheetChange{};
    const char* customCacheTag{};
    double customCacheValue{};
    std::uintptr_t lootList{}, lootRng{};
    EngineColorMod* color{};
    const NativeCallbackArguments* nativeArguments{};
    Vector* outputVector{};
    std::uintptr_t otherDescriptor{};
    const HistoryHudHideSink* historyHudHide{};
};
struct Result {
    bool hasBoolean{}, boolean{}, hasOffset{}; Vector offset{};
    bool hasIntegerPair{};std::int32_t first{},second{};
    bool hasNumber{};float number{};
    bool hasObject{};std::uintptr_t object{};
    bool hasInteger{};std::int32_t integer{};
    bool failed{},hasTable{};
    std::int32_t tableLength{},third{},fourth{};
    bool firstFlag{},secondFlag{},thirdFlag{};
    bool hasCustomCacheValue{};
    double customCacheValue{};
    bool hasColor{};
    std::array<std::int8_t,8> craftingPickups{};
};
Result Dispatch(const Event&) noexcept;
inline void DispatchAchievementUnlocked(std::int32_t achievement) noexcept {
    NativeCallbackArguments arguments{};
    arguments.AddInteger(achievement);
    arguments.filterByFirst = true;
    Event event{};
    event.id = 1476;
    event.kind = EventKind::NativeBatch2;
    event.first = achievement;
    event.nativeArguments = &arguments;
    static_cast<void>(Dispatch(event));
}
const ExtendedCallbackState* FindCallbackState(std::uint32_t id) noexcept;
bool Listening(std::uint32_t id) noexcept;
struct NativePort {
    bool (*ready)() noexcept;
    bool (*install)() noexcept;
    bool (*spriteAlive)(std::uintptr_t) noexcept{};
    bool (*updatePaused)() noexcept{};
    void (*resetCustomCacheRun)() noexcept{};
    std::uintptr_t (*achievementTryUnlockOriginal)() noexcept{};
    bool (*queryEntityLootList)(std::uintptr_t,bool,std::uintptr_t) noexcept{};
    void (*entityRemoved)() noexcept{};
    bool (*addSmeltedTrinket)(std::uintptr_t,int,bool){};
};
bool HasSmeltedTrinketPort() noexcept;
bool AddSmeltedTrinket(std::uintptr_t,int,bool);
void NotifyEntityRemoved() noexcept;
std::uintptr_t OriginalAchievementTryUnlockEntry() noexcept;
bool UpdatePaused() noexcept;
bool HasSpriteValidator() noexcept;
bool CallbackSpriteAlive(std::uintptr_t) noexcept;
void SetNativePort(const NativePort*) noexcept;
extern const RepentogonBatch kCallbackBatch;
const RepentogonBatch& CallbackBatch() noexcept;
bool HasNativePort() noexcept;
bool HasNativePortAvailable() noexcept;
} // namespace isaac::runtime::repentogon
