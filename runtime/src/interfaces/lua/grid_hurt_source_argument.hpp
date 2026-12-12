#pragma once
#include <cstdint>
namespace isaac::runtime {
// Null pointer is PC LuaCaller's nil; an actual EntityRef, including an empty
// native value, is a reference argument. Never turn nil into EntityRef().
template<class Arguments>
inline void AddGridHurtSourceArgument(Arguments& arguments,std::uintptr_t reference) noexcept {
    if(reference)arguments.AddReference(reference);
    else arguments.AddNil();
}
}
