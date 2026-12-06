#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {

inline constexpr char kRepentogonChallengeParamMetatable[] =
    "IsaacRuntime.ChallengeParam";
inline constexpr char kRepentogonDailyChallengeOwner[] = "DailyChallenge";

namespace repentogon_batch_challenge {

// ChallengeParam is 0xF0 bytes in the pinned 1.7.9b NRO. Manager stores a
// contiguous vector of these records at Manager+0x36740 with the same stride.
inline constexpr std::size_t kChallengeParamSize = 0x00F0;
inline constexpr std::size_t kChallengeParamName = 0x0000;
inline constexpr std::size_t kChallengeParamRoomFilter = 0x0018;
inline constexpr std::size_t kChallengeParamCollectibleList = 0x0030;
inline constexpr std::size_t kChallengeParamTrinketList = 0x0048;
inline constexpr std::size_t kChallengeParamStartingPill = 0x0060;
inline constexpr std::size_t kChallengeParamStartingCard = 0x0064;
inline constexpr std::size_t kChallengeParamEndStage = 0x0068;
inline constexpr std::size_t kChallengeParamPlayerType = 0x006C;
inline constexpr std::size_t kChallengeParamAchievementList = 0x0070;
inline constexpr std::size_t kChallengeParamSoulHearts = 0x0088;
inline constexpr std::size_t kChallengeParamBlackHearts = 0x008C;
inline constexpr std::size_t kChallengeParamHearts = 0x0090;
inline constexpr std::size_t kChallengeParamMaxHearts = 0x0094;
inline constexpr std::size_t kChallengeParamCoins = 0x0098;
inline constexpr std::size_t kChallengeParamAddDamage = 0x009C;
inline constexpr std::size_t kChallengeParamCanShoot = 0x00A0;
inline constexpr std::size_t kChallengeParamMaxDamage = 0x00A1;
inline constexpr std::size_t kChallengeParamDifficulty = 0x00A4;
inline constexpr std::size_t kChallengeParamAltPath = 0x00A8;
inline constexpr std::size_t kChallengeParamMinFireRate = 0x00AC;
inline constexpr std::size_t kChallengeParamMegaSatan = 0x00B0;
inline constexpr std::size_t kChallengeParamMinShotSpeed = 0x00B1;
inline constexpr std::size_t kChallengeParamBigRange = 0x00B2;
inline constexpr std::size_t kChallengeParamGetCurse = 0x00B4;
inline constexpr std::size_t kChallengeParamCurseFilter = 0x00B8;
inline constexpr std::size_t kChallengeParamSecretPath = 0x00BC;
inline constexpr std::size_t kChallengeParamCollectibleTwinList = 0x00C0;

inline constexpr std::uintptr_t kManagerChallengeParams = 0x00036740;
inline constexpr std::uintptr_t kManagerChallengeParamStride = 0x00F0;
inline constexpr std::uintptr_t kManagerDailyChallenge = 0x001D73B0;
inline constexpr std::uintptr_t kDailyChallengeParams = 0x00000010;
inline constexpr std::uintptr_t kGameChallenge = 0x0026FA88;
inline constexpr std::uintptr_t kGameEmbeddedChallengeParamsFlag = 0x0026FB10;
inline constexpr std::uintptr_t kGameEmbeddedChallengeParams = 0x0026FB20;

// libc++ ABI slices read directly from the engine image.
struct NativeString {
    std::uintptr_t words[3]{};
};

struct NativeVector {
    void* begin{};
    void* end{};
    void* capacity{};
};

struct NativeTree {
    void* beginNode{};
    void* endNodeLeft{};
    std::size_t size{};
};

struct NativeTreeNode {
    void* left{};
    void* right{};
    void* parent{};
    std::uint32_t color{};
    std::int32_t value{};
};

static_assert(sizeof(NativeString) == 0x18);
static_assert(sizeof(NativeVector) == 0x18);
static_assert(sizeof(NativeTree) == 0x18);
static_assert(offsetof(NativeTreeNode, value) == 0x1C);

}  // namespace repentogon_batch_challenge

struct RepentogonChallengeApiRegistration {
    const char* owner;
    const char* name;
    lua_CFunction handler;
    const char* prerequisite;
};

struct RepentogonChallengeBlockedMember {
    const char* name;
    const char* reason;
};

int RepentogonGameGetChallengeParams(lua_State* state);
int RepentogonDailyChallengeGetChallengeParams(lua_State* state);
int RepentogonChallengeParamGetName(lua_State* state);
int RepentogonChallengeParamGetRoomFilter(lua_State* state);
int RepentogonChallengeParamGetCollectibleList(lua_State* state);
int RepentogonChallengeParamGetTrinketList(lua_State* state);
int RepentogonChallengeParamGetStartingPill(lua_State* state);
int RepentogonChallengeParamGetStartingCard(lua_State* state);
int RepentogonChallengeParamGetEndStage(lua_State* state);
int RepentogonChallengeParamGetPlayerType(lua_State* state);
int RepentogonChallengeParamGetAchievementList(lua_State* state);
int RepentogonChallengeParamGetSoulHearts(lua_State* state);
int RepentogonChallengeParamGetBlackHearts(lua_State* state);
int RepentogonChallengeParamGetHearts(lua_State* state);
int RepentogonChallengeParamGetMaxHearts(lua_State* state);
int RepentogonChallengeParamGetCoins(lua_State* state);
int RepentogonChallengeParamGetAddDamage(lua_State* state);
int RepentogonChallengeParamCanShoot(lua_State* state);
int RepentogonChallengeParamIsAltPath(lua_State* state);
int RepentogonChallengeParamGetDifficulty(lua_State* state);
int RepentogonChallengeParamIsMegaSatanRun(lua_State* state);
int RepentogonChallengeParamGetMinFireRate(lua_State* state);
int RepentogonChallengeParamIsMaxDamageEnabled(lua_State* state);
int RepentogonChallengeParamIsMinShotSpeedEnabled(lua_State* state);
int RepentogonChallengeParamIsBigRangeEnabled(lua_State* state);
int RepentogonChallengeParamGetCurse(lua_State* state);
int RepentogonChallengeParamGetCurseFilter(lua_State* state);
int RepentogonChallengeParamIsSecretPath(lua_State* state);
int RepentogonChallengeParamGetCollectibleTwinList(lua_State* state);

// Call once after Game/Room metatables exist, before mod chunks run. The routine
// creates ChallengeParam, publishes the dot-call DailyChallenge global, and adds
// Game:GetChallengeParams to the existing Game method upvalue.
int RegisterRepentogonBatchChallenge(lua_State* state) noexcept;

inline constexpr std::size_t kRepentogonChallengeParameterCount = 27;

inline constexpr char kChallengeParamPrerequisite[] =
    "game thread; live Game, Manager, or DailyChallenge owner";
inline constexpr char kGameChallengePrerequisite[] =
    "existing Game metatable and current managed Game owner";
inline constexpr char kDailyChallengePrerequisite[] =
    "initialized Manager; dot-call only; use from game callbacks";

inline constexpr RepentogonChallengeApiRegistration
    kRepentogonChallengeRegistrations[] = {
        {"Game", "GetChallengeParams", &RepentogonGameGetChallengeParams,
         kGameChallengePrerequisite},
        {"DailyChallenge", "GetChallengeParams",
         &RepentogonDailyChallengeGetChallengeParams,
         kDailyChallengePrerequisite},
        {"ChallengeParam", "GetName", &RepentogonChallengeParamGetName,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetRoomFilter",
         &RepentogonChallengeParamGetRoomFilter, kChallengeParamPrerequisite},
        {"ChallengeParam", "GetCollectibleList",
         &RepentogonChallengeParamGetCollectibleList,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetTrinketList",
         &RepentogonChallengeParamGetTrinketList,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetStartingPill",
         &RepentogonChallengeParamGetStartingPill,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetStartingCard",
         &RepentogonChallengeParamGetStartingCard,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetEndStage",
         &RepentogonChallengeParamGetEndStage,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetPlayerType",
         &RepentogonChallengeParamGetPlayerType,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetAchievementList",
         &RepentogonChallengeParamGetAchievementList,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetSoulHearts",
         &RepentogonChallengeParamGetSoulHearts,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetBlackHearts",
         &RepentogonChallengeParamGetBlackHearts,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetHearts", &RepentogonChallengeParamGetHearts,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetMaxHearts",
         &RepentogonChallengeParamGetMaxHearts,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetCoins", &RepentogonChallengeParamGetCoins,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetAddDamage",
         &RepentogonChallengeParamGetAddDamage,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "CanShoot", &RepentogonChallengeParamCanShoot,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "IsAltPath", &RepentogonChallengeParamIsAltPath,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetDifficulty",
         &RepentogonChallengeParamGetDifficulty,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "IsMegaSatanRun",
         &RepentogonChallengeParamIsMegaSatanRun,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetMinFireRate",
         &RepentogonChallengeParamGetMinFireRate,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "IsMaxDamageEnabled",
         &RepentogonChallengeParamIsMaxDamageEnabled,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "IsMinShotSpeedEnabled",
         &RepentogonChallengeParamIsMinShotSpeedEnabled,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "IsBigRangeEnabled",
         &RepentogonChallengeParamIsBigRangeEnabled,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetCurse", &RepentogonChallengeParamGetCurse,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetCurseFilter",
         &RepentogonChallengeParamGetCurseFilter,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "IsSecretPath",
         &RepentogonChallengeParamIsSecretPath,
         kChallengeParamPrerequisite},
        {"ChallengeParam", "GetCollectibleTwinList",
         &RepentogonChallengeParamGetCollectibleTwinList,
         kChallengeParamPrerequisite},
};

static_assert(kRepentogonChallengeParameterCount == 27);
static_assert(sizeof(kRepentogonChallengeRegistrations) /
                  sizeof(kRepentogonChallengeRegistrations[0]) ==
              29);

// Deliberately not registered in this batch.
inline constexpr RepentogonChallengeBlockedMember
    kRepentogonChallengeBlockedMembers[] = {
        {"ChallengeParam.IsBeastPath",
         "No beast-path field is established by the pinned LoadChallenges path."},
        {"Backdrop.GetWallImage",
         "No borrowed Image handle and image-lifetime contract is audited."},
        {"Backdrop.GetFloorImage",
         "No borrowed Image handle and image-lifetime contract is audited."},
        {"FXLayers.AddPoopFx",
         "The mutable FXLayers/ColorMod call boundary is outside this proof set."},
        {"FXParams mutable properties",
         "The property storage and KColor/ColorModifier conversions are not "
         "individually proved on the pinned NRO."},
};

}  // namespace isaac::runtime
