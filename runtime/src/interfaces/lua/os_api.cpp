#include "third_party/lua-5.3.3/src/lprefix.h"
#include "interfaces/lua/os_api.hpp"
#include "interfaces/lua/process_elapsed_clock.hpp"
#include "interfaces/lua/runtime_perf.hpp"
#if !defined(__SWITCH__)
#include <chrono>
#else
#include "interfaces/lua/api100_native.hpp"
#include "infrastructure/call/engine_call_access.hpp"
#include "lua_runtime.hpp"
#include <ctime>
#endif
// 原件不改；只复用其时间/日期/环境/locale消费者，避免另写一份近似Lua规则。
// luaopen_os本体没有注册或调用；未选中的文件/进程函数不进入公开os表。
extern "C" {
#define luaopen_os isaac_unregistered_original_os_library
#include "third_party/lua-5.3.3/src/loslib.c"
#undef luaopen_os
}
namespace isaac::runtime {
namespace {
#if defined(__SWITCH__)
// The injected runtime has no libc wall clock. Use the game's user clock
// imports, keeping UTC timestamps distinct from the console's calendar time.
std::int64_t UserTime(lua_State* state) {
    static constexpr std::uint8_t guard[] = {
        0x30,0x21,0x00,0xb0,0x11,0x4a,0x42,0xf9,0x10,0x42,0x12,0x91,0x20,0x02,0x1f,0xd6};
    static api100_native::Cache cache{};
    const auto now = engine_call::AsFunction<unsigned(*)(std::int64_t*)>(
        api100_native::Resolve(state,{0x682a50,guard},cache,0));
    std::int64_t seconds{};
    if (now(&seconds)) luaL_error(state,"Console clock is unavailable");
    return seconds;
}
int UserOffset(lua_State* state, std::int64_t seconds) {
    static constexpr std::uint8_t guard[] = {
        0x30,0x21,0x00,0xb0,0x11,0x5a,0x42,0xf9,0x10,0xc2,0x12,0x91,0x20,0x02,0x1f,0xd6};
    static api100_native::Cache cache{};
    struct Info { std::int32_t weekday, yearday; char zone[8]; std::int32_t dst, offset; };
    static std::int64_t last{};
    static Info info{};
    static bool valid{};
    if (valid && seconds == last) return info.offset;
    const auto convert = engine_call::AsFunction<unsigned(*)(void*,Info*,const std::int64_t*)>(
        api100_native::Resolve(state,{0x682a90,guard},cache,0));
    std::uint64_t calendar{};
    Info result{};
    if (convert(&calendar,&result,&seconds) || result.offset < -86400 || result.offset > 86400)
        luaL_error(state,"Console calendar is unavailable");
    info=result; last=seconds; valid=true;
    return info.offset;
}
int ConsoleTime(lua_State* state) {
    if (lua_isnoneornil(state,1)) {
        lua_pushinteger(state,UserTime(state));
    } else {
        os_time(state);
        const auto seconds=lua_tointeger(state,-1);
        lua_pushinteger(state,seconds-UserOffset(state,seconds));
    }
    return 1;
}
int ConsoleDate(lua_State* state) {
    const auto* format=luaL_optstring(state,1,"%c");
    auto seconds=lua_isnoneornil(state,2)?UserTime(state):luaL_checkinteger(state,2);
    if (*format!='!') {
        const auto delta=UserOffset(state,seconds);
        if ((delta>0 && seconds>INT64_MAX-delta)||(delta<0 && seconds<INT64_MIN-delta))
            return luaL_error(state,"Time outside calendar range");
        seconds+=delta;
    }
    lua_settop(state,1);
    lua_pushinteger(state,seconds);
    return os_date(state);
}
#else
constexpr auto ConsoleTime=os_time;
constexpr auto ConsoleDate=os_date;
#endif
ProcessElapsedClock g_ProcessClock{};
std::uint64_t ClockTick() noexcept {
#if defined(__SWITCH__)
    return RuntimePerfTick();
#else
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
int ProcessClock(lua_State* state) {
#if defined(__SWITCH__)
    constexpr auto frequency = 19200000ULL;
#else
    constexpr auto frequency = 1000000000ULL;
#endif
    lua_pushnumber(state, g_ProcessClock.Seconds(ClockTick(), frequency));
    return 1;
}
}
void InitializeOsClock() noexcept { g_ProcessClock.Start(ClockTick()); }
void RegisterOsLibrary(lua_State* state) {
    InitializeOsClock();
    static const luaL_Reg functions[]{
        {"clock",ProcessClock},{"date",ConsoleDate},{"difftime",os_difftime},
        {"getenv",os_getenv},{"setlocale",os_setlocale},{"time",ConsoleTime},{nullptr,nullptr},
    };
    luaL_newlib(state,functions);
    lua_setglobal(state,"os");
}
}
