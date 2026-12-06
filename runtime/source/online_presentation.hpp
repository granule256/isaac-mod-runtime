#pragma once

#include <array>
#include <cstdint>

namespace isaac::runtime::online_presentation {

inline bool active{};
inline unsigned local_slot{};
inline std::array<unsigned, 14> options{0,1,0,0,0,0,0,1,6,10,0,3,0,0};

} // namespace isaac::runtime::online_presentation
