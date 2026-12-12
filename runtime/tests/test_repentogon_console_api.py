"""Console extension methods validate arguments and expose native history."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_support
from .test_repentogon_in_game import PREFIX

SOURCE = Path(__file__).resolve().parents[1] / "source"
DRIVER = PREFIX + r'''
#include "infrastructure/console/console_panel.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

static std::string errorText;
static std::string warningText;
static int errorCalls;
static int warningCalls;
static unsigned popped;
static bool Pop(unsigned count){popped+=count;return true;}

static bool Error(const char* text, std::size_t length) {
    ++errorCalls;
    errorText.assign(text, length);
    return true;
}

static bool Warning(const char* text, std::size_t length) {
    ++warningCalls;
    warningText.assign(text, length);
    return true;
}

static bool Commands(isaac::runtime::console::ConsoleHistoryVisitor visitor,void* user) {
 visitor(user,"newest",6);visitor(user,"oldest",6);return true;
}
static bool History(isaac::runtime::console::ConsoleHistoryVisitor visitor,
                    void* user) {
    visitor(user, "first", 5);
    visitor(user, "second", 6);
    return true;
}

int main() {
    Files files(true);
    SetSessionSaveFilePort(&files);
    LuaRuntime::ObserveGameThread();
    const isaac::runtime::repentogon::NativePort port{Ready, Ready};
    isaac::runtime::repentogon::SetNativePort(&port);
    isaac::runtime::console::ConsolePanelHostBindings bindings{};
    bindings.printError = &Error;
    bindings.printWarning = &Warning;
    bindings.visitHistory = &History;
    bindings.visitCommandHistory = &Commands;
    bindings.popHistory = &Pop;
    isaac::runtime::console::SetConsolePanelHostBindings(bindings);

    const char* script = R"lua(
assert(type(Console) == 'table')
Console.PopHistory();Console.PopHistory(0);Console.PopHistory(3);Console.PopHistory(-1)
assert(not pcall(Console.PopHistory,'bad'))
Console.PrintError('bad')
Console.PrintWarning('careful')
local commandHistory = Console.GetCommandHistory()
assert(#commandHistory==2 and commandHistory[1]=='newest' and commandHistory[2]=='oldest')
local history = Console.GetHistory()
assert(#history == 2 and history[1] == 'first' and history[2] == 'second')
assert(not pcall(function() Console.PrintError() end))
assert(not pcall(function() Console.PrintWarning() end))
assert(not pcall(function() Console.PrintError('x', 'y') end))
assert(not pcall(function() Console.GetHistory(1) end))
)lua";
    if (LuaRuntime::InitializeFromBuffer(script, std::strlen(script),
                                         "@console-api.lua") !=
        LuaRuntime::LuaInitResult::Success) {
        char error[2048]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
    assert(popped==7);
    assert(errorCalls == 1 && errorText == "bad");
    assert(warningCalls == 1 && warningText == "careful\n");
    assert(LuaRuntime::ShutdownForModReload());
    isaac::runtime::console::SetConsolePanelHostBindings({});
    isaac::runtime::repentogon::SetNativePort(nullptr);
    SetSessionSaveFilePort(nullptr);
}
'''


class RepentogonConsoleApiTests(unittest.TestCase):
    def test_print_error_entry_matches_the_pinned_switch_prologue(self):
        guards = (
            Path(__file__).resolve().parents[1]
            / "src/infrastructure/console/console_panel_guards.hpp"
        ).read_text(encoding="utf-8")
        self.assertIn("kPrintErrorOffset=0x4D00C", guards)
        self.assertIn(
            "kPrintErrorBytes={0xFF,0x43,0x02,0xD1,0xFD,0x7B,0x05,0xA9,"
            "0xFD,0x43,0x01,0x91,0xF8,0x5F,0x06,0xA9}",
            guards,
        )

    def test_print_and_history(self):
        with tempfile.TemporaryDirectory(prefix="repentogon-console-") as folder:
            binary = test_support.build_lua_harness(
                source_root=SOURCE, workdir=Path(folder), harness_source=DRIVER)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
