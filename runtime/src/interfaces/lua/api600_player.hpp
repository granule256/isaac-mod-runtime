#pragma once
#include <cstdint>
struct lua_State;
namespace isaac::runtime {
// POD与引擎返回/按值传参ABI一致；没有std::string/vector跨ABI。
struct alignas(8) Api600TearParams {unsigned char bytes[0x68];};
struct alignas(4) Api600MultiShotParams {unsigned char bytes[0x24];};
struct Api600PosVel {float positionX,positionY,velocityX,velocityY;};
inline constexpr std::uintptr_t kApi600MultiShotNumTearsOffset=0x0;
inline constexpr std::uintptr_t kApi600MultiShotNumLanesPerEyeOffset=0x2;
inline constexpr std::uintptr_t kApi600MultiShotSpreadAngleTearsOffset=0x4;
inline constexpr std::uintptr_t kApi600MultiShotSpreadAngleLaserOffset=0x8;
inline constexpr std::uintptr_t kApi600MultiShotSpreadAngleTechXOffset=0xc;
inline constexpr std::uintptr_t kApi600MultiShotSpreadAngleKnifeOffset=0x10;
inline constexpr std::uintptr_t kApi600MultiShotNumEyesActiveOffset=0x14;
inline constexpr std::uintptr_t kApi600MultiShotMultiEyeAngleOffset=0x18;
inline constexpr std::uintptr_t kApi600MultiShotIsCrossEyedOffset=0x1c;
inline constexpr std::uintptr_t kApi600MultiShotNumRandomDirTearsOffset=0x20;
static_assert(sizeof(Api600TearParams)==0x68);
static_assert(sizeof(Api600MultiShotParams)==0x24);
static_assert(alignof(Api600MultiShotParams)==4);
static_assert(sizeof(Api600PosVel)==0x10);
void RegisterApi600PlayerTypes(lua_State*);
int TryPushApi600PlayerField(lua_State*,std::uintptr_t,const char*);
bool TryWriteApi600PlayerField(lua_State*,std::uintptr_t,const char*);
int Api600EntityPlayerGetTearHitParams(lua_State*);
int Api600EntityPlayerGetActiveSubCharge(lua_State*);
int Api600EntityPlayerGetBombVariant(lua_State*);
int Api600EntityPlayerAreOpposingShootDirectionsPressed(lua_State*);
int Api600EntityPlayerHasWeaponType(lua_State*);
int Api600EntityPlayerGetWeapon(lua_State*);
int Api600WeaponGetWeaponType(lua_State*);
int Api600EntityPlayerGetActiveMinUsableCharge(lua_State*);
int Api600EntityPlayerGetMultiShotParams(lua_State*);
int Api600EntityPlayerGetMultiShotPositionVelocity(lua_State*);
int Api600MultiShotParamsGetNumTears(lua_State*);
int Api600MultiShotParamsSetNumTears(lua_State*);
int Api600MultiShotParamsGetNumEyesActive(lua_State*);
int Api600MultiShotParamsGetMultiEyeAngle(lua_State*);
int Api600MultiShotParamsGetNumRandomDirTears(lua_State*);
int Api600MultiShotParamsIsCrossEyed(lua_State*);
int Api600MultiShotParamsGetNumLanesPerEye(lua_State*);
int Api600MultiShotParamsSetNumLanesPerEye(lua_State*);
int Api600MultiShotParamsSetNumEyesActive(lua_State*);
int Api600MultiShotParamsSetMultiEyeAngle(lua_State*);
int Api600MultiShotParamsSetNumRandomDirTears(lua_State*);
int Api600MultiShotParamsSetIsCrossEyed(lua_State*);
int Api600MultiShotParamsSetIsShootingBackwards(lua_State*);
int Api600MultiShotParamsSetIsShootingSideways(lua_State*);
int Api600MultiShotParamsGetSpreadAngle(lua_State*);
int Api600MultiShotParamsSetSpreadAngle(lua_State*);
int Api600MultiShotParamsIsShootingBackwards(lua_State*);
int Api600MultiShotParamsIsShootingSideways(lua_State*);
bool PushApi600TearParamsSnapshot(lua_State*,const Api600TearParams&);
bool ReadApi600TearParamsSnapshot(lua_State*,int,Api600TearParams*);
bool PushApi600MultiShotParamsSnapshot(
    lua_State*, const Api600MultiShotParams&);
bool ReadApi600MultiShotParamsSnapshot(
    lua_State*, int index, Api600MultiShotParams*);
#if !defined(__SWITCH__)
struct Api600PlayerNativeTestBindings {std::uintptr_t methods[4];std::uintptr_t minCharge{};};
void SetApi600PlayerNativeTestBindings(Api600PlayerNativeTestBindings)noexcept;
#endif
}

namespace isaac::runtime {std::uintptr_t Api600EntityDescArgument(lua_State*,int);
int Api600EntityDescCreate(lua_State*);
int Api600EntityDescGetType(lua_State*);
int Api600EntityDescSetType(lua_State*);
int Api600EntityDescGetVariant(lua_State*);
int Api600EntityDescSetVariant(lua_State*);
int Api600EntityDescGetSubtype(lua_State*);
int Api600EntityDescSetSubtype(lua_State*);
int Api600EntityDescGetChampionId(lua_State*);
int Api600EntityDescSetChampionId(lua_State*);
int Api600EntityDescGetHealth(lua_State*);
int Api600EntityDescSetHealth(lua_State*);
int Api600EntityDescGetMaxHealth(lua_State*);
int Api600EntityDescSetMaxHealth(lua_State*);
int Api600EntityDescIsPlayerControlled(lua_State*);
int Api600EntityDescSetPlayerControlled(lua_State*);
}
