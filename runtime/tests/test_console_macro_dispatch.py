"""Registered console macros execute nested commands in PC order."""

import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_lua_entity_query as fixture
from .test_support import build_lua_harness

MAIN = r'''
#include "console_callback_hook.hpp"
#include "infrastructure/console/console_bridge.hpp"
#include "domain/console/console_commands.hpp"

#include <cassert>
#include <array>
#include <cstring>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace LuaRuntime {
void SetConsoleMacroRunnerForHostTesting(
    bool (*runner)(const char*, std::size_t, void*), void* user) noexcept;
}

static std::string output;
static unsigned runnerCalls{};

static void Print(void*, const void* head, std::uint32_t, std::uint32_t) {
    const auto* string = static_cast<const unsigned char*>(head);
    output.append(
        isaac::runtime::console::EngineStringData(string),
        isaac::runtime::console::EngineStringSize(string));
}

static void DispatchLine(std::string_view line) {
    std::istringstream input{std::string(line)};
    std::vector<std::string> words;
    std::string word;
    while (input >> word) words.push_back(word);
    assert(!words.empty());

    std::vector<std::array<unsigned char, 24>> tokens(words.size());
    for (std::size_t index = 0; index < words.size(); ++index) {
        assert(isaac::runtime::console::BuildBorrowedCommandString(
            words[index].data(), words[index].size(), tokens[index].data()));
    }
    isaac::runtime::ConsoleCommandView view{
        tokens.data(), tokens.size(), nullptr, Print};
    LuaRuntime::DispatchExecuteCommand(view);
}

static bool RunNested(const char* command, std::size_t length, void*) {
    ++runnerCalls;
    auto& depth = isaac::runtime::console::Storage().executionDepth;
    ++depth;
    DispatchLine(std::string_view(command, length));
    --depth;
    return true;
}

int main() {
    static_cast<void>(kScriptTemplate);
    static_cast<void>(&HarnessHasCollectible);
    static_cast<void>(&BuildPrelude);
    static_cast<void>(&ExpectNumber);
    CreateBlocks();
    FillEntities();
    PublishLists();
    PublishGame();
    PublishEntityList(g_RoomBytes, true);
    LuaRuntime::SetEngineModuleBase(g_EngineBase);
    LuaRuntime::SetGameBindings(AddressOf(g_OwnerSlotBytes), 0x2222);
    LuaRuntime::ObserveGameThread();

    const char* script = R"lua(
_macro_order = 0
local mod = RegisterMod('console-macro-dispatch', 1)
mod:AddCallback(22, function(_, command, arguments)
    local sequence = {first=1, second=2, last=3}
    _macro_order = _macro_order * 4 + assert(sequence[command])
end)
)lua";
    assert(LuaRuntime::InitializeFromBuffer(
        script, std::strlen(script), "@console-macro.lua") ==
        LuaRuntime::LuaInitResult::Success);

    auto& macros = isaac::runtime::console::ConsoleRegisteredMacros();
    macros.clear();
    macros.push_back({"inner", {"second nested"}});
    macros.push_back({"outer", {"first one", "macro inner", "last three"}});
    macros.push_back({"self", {"macro self"}});

    LuaRuntime::SetConsoleMacroRunnerForHostTesting(&RunNested, nullptr);

    auto& depth = isaac::runtime::console::Storage().executionDepth;
    depth = 1;
    DispatchLine("macro outer");
    assert(depth == 1);
    double order{};
    assert(LuaRuntime::ReadLuaGlobalNumber("_macro_order", &order));
    assert(order == 27);
    assert(runnerCalls == 4);
    assert(output == "Macro finished.\nMacro finished.\n");

    depth = 0;
    output.clear();
    runnerCalls = 0;
    depth = 1;
    DispatchLine("m self");
    assert(depth == 1);
    assert(runnerCalls == 32);
    const auto finished = output.find("Macro finished.\n");
    assert(finished != std::string::npos);
    assert(output.find("Console command recursion limit reached.\n") !=
           std::string::npos);

    depth = 0;
    runnerCalls = 0;
    isaac::runtime::console::SetRegisteredMacroDispatcher(
        &LuaRuntime::DispatchRegisteredConsoleMacro);
    unsigned nativeCalls{};
    static unsigned* nativeCounter;
    nativeCounter = &nativeCalls;
    isaac::runtime::console::EngineEntries entries{};
    entries.consoleCtor = +[](void*) {};
    entries.consoleInit = +[](void*) {};
    entries.runCommand = +[](void*, const void*, void*, void*) { ++*nativeCounter; };
    const auto result = isaac::runtime::console::ExecuteCommand(
        entries, LuaRuntime::EngineModuleBase(), "macro outer", 11);
    assert(result.status == isaac::runtime::console::ExecStatus::kOk);
    assert(nativeCalls == 0 && runnerCalls == 4);
    assert(depth == 0);
    LuaRuntime::SetConsoleMacroRunnerForHostTesting(nullptr, nullptr);
    assert(!LuaRuntime::TakeCallbackError());
    isaac::runtime::console::SetRegisteredMacroDispatcher(nullptr);
    return 0;
}
'''


class ConsoleMacroDispatchTests(unittest.TestCase):
    def test_nested_macros_execute_in_order_and_recursion_is_bounded(self):
        with tempfile.TemporaryDirectory(prefix="isaac-console-macro-") as folder:
            source = fixture.HARNESS[:fixture.HARNESS.index("int main(")] + MAIN
            source = re.sub(
                r"namespace GameFileReader \{\nTextReadResult[\s\S]*?\n\}\n\}",
                "",
                source,
                count=1,
            )
            binary = build_lua_harness(
                source_root=fixture.SOURCE,
                workdir=Path(folder),
                harness_source=source,
            )
            result = subprocess.run(
                [str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
