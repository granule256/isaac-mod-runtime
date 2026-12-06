#pragma once

#include <cstddef>
#include "runtime_constants.hpp"

namespace isaac::runtime {

// 引擎侧的 `ColorMod`（44 字节）。
//
// 布局与尺寸的取证在 `runtime_constants.hpp` 的 `kColorModSize` 段（`tint` 在 `+0x00`、
// 2026-10-10 更正：colorize 在 +0x10，shift 在 +0x20；Reset 清零不足以定语义。
// `static_assert` 把字段数钉在编译期 —— 改错字段数当场编译红，不会等到真机上颜色不对。
//
// 为什么单独成一个头：这段结构原来只在 `game_api.cpp` 的 `GameSpawnParticles`
// 函数内（，理由见那处的长注释），而本批 `Entity:SetColor` 的第一个参数也是
// `ColorMod const&` ⇒ 再抄一份就是第三份拷贝（`sprite_api.cpp` 写 `Sprite.Color` 时还有
// 一份"同源映射"）。"颜色 → `ColorMod`"的映射从此只有这一份。
struct EngineColorMod {
    float tint[4];      // +0x00：R/G/B/A（乘）
    float colorize[4];  // +0x10：染色 RGB 与染色强度（SetColorize）
    float shift[3];     // +0x20：RO/GO/BO，加在纹理颜色上（SetOffset）
};
static_assert(sizeof(EngineColorMod) == kColorModSize,
              "ColorMod 的字段数变了（见 kColorModSize 的取证）");

static_assert(offsetof(EngineColorMod, tint) == kColorModTintOffset);
static_assert(offsetof(EngineColorMod, colorize) == kColorModColorizeOffset);
static_assert(offsetof(EngineColorMod, shift) == kColorModShiftOffset);

} // namespace isaac::runtime
