#pragma once
#include <cstdint>
namespace isaac::runtime {
// GridEntity::Desc copied by GridEntity::Init(Desc const&) on the pinned NRO.
struct NativeGridDesc {
    std::int32_t type{};
    std::uint32_t variant{};
    std::int32_t state{},spawnCount{};
    std::uint32_t seed{};
    std::int32_t varData{};
    std::uint8_t initialized{},padding[3]{};
    std::uint32_t variableSeed{};
};
static_assert(sizeof(NativeGridDesc)==32);
}
