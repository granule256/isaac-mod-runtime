#pragma once

extern "C" {
#include <lua.h>
}

namespace isaac::runtime {
int RepentogonLayerGetWrapS(lua_State*);
int RepentogonLayerSetWrapS(lua_State*);
int RepentogonLayerGetWrapT(lua_State*);
int RepentogonLayerSetWrapT(lua_State*);
int RepentogonIsaacGetCursorSprite(lua_State* state);
int RepentogonIsCollectibleCostumeVisible(lua_State* state);
namespace xml_data {struct XmlChildGroup;}
void ApplyRepentogonXmlLayerTints(lua_State*, int spriteIndex, const xml_data::XmlChildGroup&);

int RepentogonSpriteGetLayerFrameData(lua_State* state);
int RepentogonSpriteGetRenderFlags(lua_State* state);
int RepentogonIsaacSetIcon(lua_State* state);
int RepentogonSpriteSetCustomShader(lua_State* state);
int RepentogonSpriteHasCustomShader(lua_State* state);
int RepentogonSpriteClearCustomShader(lua_State* state);
int RepentogonLayerStateSetCustomShader(lua_State* state);
int RepentogonLayerStateHasCustomShader(lua_State* state);
int RepentogonLayerStateClearCustomShader(lua_State* state);
int RepentogonSpriteSetRenderFlags(lua_State* state);
int RepentogonSpriteGetAllAnimationData(lua_State* state);
int RepentogonSpriteGetNullFrame(lua_State* state);
int RepentogonSpriteGetCurrentAnimationData(lua_State* state);
int RepentogonSpriteGetAnimationData(lua_State* state);
int RepentogonSpriteGetOverlayAnimationData(lua_State* state);
int RepentogonSpriteGetOverlayLayerFrameData(lua_State* state);
int RepentogonSpriteGetLayer(lua_State* state);
int RepentogonSpriteGetAllLayers(lua_State* state);

int RepentogonAnimationFrameGetStartFrame(lua_State* state);
int RepentogonAnimationFrameGetEndFrame(lua_State* state);
int RepentogonAnimationFrameGetCrop(lua_State* state);
int RepentogonAnimationFrameGetPivot(lua_State* state);
int RepentogonAnimationFrameGetPos(lua_State* state);
int RepentogonAnimationFrameGetWidth(lua_State* state);
int RepentogonAnimationFrameGetHeight(lua_State* state);
int RepentogonAnimationFrameGetScale(lua_State* state);
int RepentogonAnimationFrameGetRotation(lua_State* state);
int RepentogonAnimationFrameIsVisible(lua_State* state);
int RepentogonAnimationFrameIsInterpolated(lua_State* state);
int RepentogonAnimationFrameGetColor(lua_State* state);

int RepentogonNullFrameGetPos(lua_State* state);
int RepentogonNullFrameGetScale(lua_State* state);
int RepentogonNullFrameGetColor(lua_State* state);
int RepentogonNullFrameGetRotation(lua_State* state);
int RepentogonNullFrameIsVisible(lua_State* state);

int RepentogonAnimationDataGetLength(lua_State* state);
int RepentogonAnimationDataGetLayer(lua_State* state);
int RepentogonAnimationDataGetAllLayers(lua_State* state);
int RepentogonAnimationDataGetName(lua_State* state);
int RepentogonAnimationDataIsLoopingAnimation(lua_State* state);

int RepentogonAnimationLayerGetFrame(lua_State* state);
int RepentogonAnimationLayerGetLayerID(lua_State* state);
int RepentogonAnimationLayerIsVisible(lua_State* state);

int RepentogonLayerStateSetVisible(lua_State* state);
int RepentogonLayerStateSetPos(lua_State* state);
int RepentogonLayerStateSetSize(lua_State* state);
int RepentogonLayerStateSetCropOffset(lua_State* state);
int RepentogonLayerStateSetColor(lua_State* state);
int RepentogonLayerStateGetPos(lua_State* state);
int RepentogonLayerStateGetRotation(lua_State* state);
int RepentogonLayerStateGetColor(lua_State* state);
int RepentogonLayerStateGetCropOffset(lua_State* state);
int RepentogonLayerStateGetFlipX(lua_State* state);
int RepentogonLayerStateGetFlipY(lua_State* state);
int RepentogonLayerStateIsVisible(lua_State* state);
int RepentogonLayerStateGetSpritesheetPath(lua_State* state);
int RepentogonLayerStateGetDefaultSpritesheetPath(lua_State* state);
int RepentogonLayerStateGetBlendMode(lua_State* state);

int RepentogonBlendModeGetFlag1(lua_State* state);
int RepentogonBlendModeGetFlag2(lua_State* state);
int RepentogonBlendModeGetFlag3(lua_State* state);
int RepentogonBlendModeGetFlag4(lua_State* state);

// Publishes the complete connected Sprite/AnimationData/AnimationLayer/
// AnimationFrame/NullFrame/LayerState/BlendMode view family.
int RegisterRepentogonSpriteViews(lua_State* state);

#if !defined(__SWITCH__)
struct RepentogonSpriteNativeTestBindings {
    const void* (*getAnimationData)(const void*, const char*) noexcept{};
    void* (*getLayerInt)(void*, int) noexcept{};
    void* (*getLayerName)(void*, const char*) noexcept{};
    const void* (*getNullFrame)(const void*, const char*) noexcept{};
};
void SetRepentogonSpriteNativeTestBindings(
    RepentogonSpriteNativeTestBindings bindings) noexcept;
#endif

} // namespace isaac::runtime
