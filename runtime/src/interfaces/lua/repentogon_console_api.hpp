#pragma once

#include <cstddef>

struct lua_State;

namespace isaac::runtime {

int RegisterRepentogonConsoleApi(lua_State* state);
int RepentogonConsolePrintError(lua_State* state);
int RepentogonConsolePrintWarning(lua_State* state);
bool PrintRepentogonConsoleWarning(const char* text, std::size_t length) noexcept;
int RepentogonConsoleGetHistory(lua_State* state);
int RepentogonConsoleGetCommandHistory(lua_State* state);
int RepentogonConsolePopHistory(lua_State* state);
int RepentogonConsoleRegisterCommand(lua_State* state);
int RepentogonConsoleRegisterMacro(lua_State* state);

}
