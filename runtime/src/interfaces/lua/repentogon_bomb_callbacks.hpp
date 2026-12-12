#pragma once
#include "interfaces/lua/bitset128_api.hpp"
#include "interfaces/lua/repentogon_callbacks.hpp"
namespace isaac::runtime::repentogon {
struct BombCallbackParams {
 Vector position{};
 float damage{},radius{},radiusMult{};
 std::uintptr_t source{};
 BitSet128Value tearFlags{};
 std::uint64_t damageFlags{};
 bool lineCheck{},damageSource{};
};
}
