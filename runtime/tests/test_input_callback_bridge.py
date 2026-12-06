"""MC_INPUT_ACTION uses a three-value bridge without changing runner semantics."""

from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

from . import test_support


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"


PROBE = r'''
namespace LuaRuntime {

int ReenterInputAction(lua_State* state) {
    const auto outcome = DispatchLogicalInputAction(18, 0, 0);
    lua_pushboolean(state, outcome.overridden ? 1 : 0);
    return 1;
}

extern "C" bool ProbeLeanInputArguments() {
    const auto invoker = LuaCallbackInvoker::ForInputAction(0x1234U, 18);
    return invoker.argumentPacking == LuaCallbackInvoker::ArgumentPacking::InputAction &&
        invoker.inputActionEntity == 0x1234U && invoker.inputActionValue == 18;
}

extern "C" void InstallInputCallbackProbe() {
    lua_pushcfunction(g_LuaState, ReenterInputAction);
    lua_setglobal(g_LuaState, "reenter_input");
}

}  // namespace LuaRuntime
'''

CALLBACK_CACHE_PROBE = r'''
namespace isaac::runtime {

extern "C" unsigned InputActionMatchCacheCount(int hook) {
    if (hook < 0 || hook >= 3) return 0;
    return static_cast<unsigned>(g_InputMatches[hook].count);
}

}  // namespace isaac::runtime
'''


DRIVER = r'''
#include "lua_runtime.hpp"

#include <cstdio>
#include <cstring>
#include <string>

extern "C" bool ProbeLeanInputArguments();
extern "C" void InstallInputCallbackProbe();
extern "C" unsigned InputActionMatchCacheCount(int hook);

int Run(unsigned hook, std::uintptr_t entity, LuaRuntime::InputActionOutcome* outcome) {
    *outcome = LuaRuntime::DispatchLogicalInputAction(
        18, static_cast<std::int32_t>(hook), entity);
    if (LuaRuntime::TakeCallbackError()) {
        char error[1024]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::fprintf(stderr, "%s\n", error);
        return 2;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 2) return 90;
    const std::string mode = argv[1];
    std::string script;
    if (mode == "override") {
        script = R"lua(
local m=RegisterMod('input-bridge-override',1)
_order=''
m:AddCallback(13,function(self,entity,hook,action)
  assert(self==m and entity==nil and hook==0 and action==18)
  _order='A'
end,0)
m:AddCallback(13,function(_,entity,hook,action)
  assert(entity==nil and hook==0 and action==18 and _order=='A')
  _order='AB'
  return false
end,false)
m:AddCallback(13,function() error('false did not short-circuit') end,0)
)lua";
    } else if (mode == "dynamic") {
        script = R"lua(
local m=RegisterMod('input-bridge-dynamic',1)
_order=''
_pass=0
local added=false
local function tail()
  local expected=_pass==1 and 'DF' or 'DFEDF'
  assert(_order==expected)
  _order=_order..'E'
end
m:AddCallback(13,function(self,entity,hook,action)
  _pass=_pass+1
  local expected=_pass==1 and '' or 'DFE'
  assert(entity==nil and hook==1 and action==18 and _order==expected)
  assert(reenter_input()==false)
  _order=_order..'D'
  if not added then
    added=true
    self:AddCallback(13,tail,1)
  end
end,1)
m:AddCallback(13,function(_,entity,hook,action)
  local expected=_pass==1 and 'D' or 'DFED'
  assert(entity==nil and hook==1 and action==18 and _order==expected)
  _order=_order..'F'
end,1)
)lua";
    } else if (mode == "custom") {
        script = R"lua(
local m=RegisterMod('input-bridge-custom',1)
_order=''
_matcher=''
m:AddCallback(13,function(_,entity,hook,action)
  assert(entity==nil and hook==0 and action==18 and _order=='')
  _order='X'
end,1)
m:AddCallback(13,function() error('custom matcher selected the wrong entry') end,2)
setmetatable(Isaac.GetCallbacks(13),{__matchParams=function(sent,declared)
  _matcher=_matcher..sent..':'..declared..';'
  return declared==1
end})
)lua";
    } else if (mode == "entity") {
        script = R"lua(
local m=RegisterMod('input-bridge-entity',1)
_calls=0
m:AddCallback(13,function(_,entity,hook,action)
  assert(entity==nil and hook==0 and action==18)
  _calls=_calls+1
end,0)
m:AddCallback(13,function(_,entity,hook,action)
  assert(type(entity)=='userdata' and hook==1 and action==18)
  _calls=_calls+1
end,1)
)lua";
    } else {
        return 91;
    }

    if (LuaRuntime::InitializeFromBuffer(
            script.data(), script.size(), "@input-callback-bridge.lua") !=
        LuaRuntime::LuaInitResult::Success) {
        char error[1024]{};
        static_cast<void>(LuaRuntime::CopyLastLuaErrorText(error, sizeof(error)));
        std::fprintf(stderr, "%s\n", error);
        return 1;
    }
    InstallInputCallbackProbe();
    if (!ProbeLeanInputArguments()) {
        std::fprintf(stderr, "input bridge did not use lean argument packing\n");
        return 3;
    }

    LuaRuntime::InputActionOutcome outcome{};
    if (mode == "override") {
        if (Run(0, 0, &outcome) ||
            !outcome.overridden || outcome.boolean ||
            InputActionMatchCacheCount(0) != 3) return 4;
        std::printf("ok\n");
        return 0;
    }
    if (mode == "dynamic") {
        if (Run(1, 0, &outcome) || outcome.overridden ||
            InputActionMatchCacheCount(1) != 2) return 4;
        if (Run(1, 0, &outcome) || outcome.overridden ||
            InputActionMatchCacheCount(1) != 3) return 5;
        std::printf("ok\n");
        return 0;
    }
    if (mode == "custom") {
        if (Run(0, 0, &outcome) || outcome.overridden ||
            InputActionMatchCacheCount(0) != 0) return 5;
        std::printf("ok\n");
        return 0;
    }
    if (mode == "entity") {
        if (Run(0, 0, &outcome)) return 6;
        if (Run(1, reinterpret_cast<std::uintptr_t>(&outcome), &outcome) ||
            InputActionMatchCacheCount(0) != 1 ||
            InputActionMatchCacheCount(1) != 1) return 7;
        double calls = 0;
        if (!LuaRuntime::ReadLuaGlobalNumber("_calls", &calls) || calls != 2) return 8;
        std::printf("ok\n");
        return 0;
    }
    return 9;
}
'''


class InputCallbackBridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="input-callback-bridge-")
        workdir = Path(cls.temporary.name)
        instrumented = workdir / "instrumented_runtime.cpp"
        instrumented.write_text(
            (SOURCE / "lua_runtime.cpp").read_text(encoding="utf-8") + PROBE,
            encoding="utf-8",
        )
        callback_source = (
            SOURCE.parent / "src" / "interfaces" / "lua" / "callback_table_api.cpp"
        )
        instrumented_callbacks = workdir / "instrumented_callback_table_api.cpp"
        instrumented_callbacks.write_text(
            callback_source.read_text(encoding="utf-8") + CALLBACK_CACHE_PROBE,
            encoding="utf-8",
        )
        original_sources = test_support.layered_lua_runtime_sources(SOURCE)
        replacements = {
            SOURCE / "lua_runtime.cpp": instrumented,
            callback_source: instrumented_callbacks,
        }
        sources = tuple(replacements.get(path, path) for path in original_sources)
        with mock.patch.object(
            test_support, "layered_lua_runtime_sources", return_value=sources
        ):
            cls.binary = test_support.build_lua_harness(
                source_root=SOURCE,
                workdir=workdir,
                harness_source=DRIVER,
            )

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def run_mode(self, mode):
        result = subprocess.run(
            [str(self.binary), mode],
            capture_output=True,
            text=True,
            timeout=20,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_input_dispatch_uses_lean_argument_packing(self):
        self.run_mode("override")

    def test_dynamic_listeners_reentry_and_order_are_unchanged(self):
        self.run_mode("dynamic")

    def test_custom_matcher_still_owns_matching(self):
        self.run_mode("custom")

    def test_nil_entity_and_non_null_entity_keep_their_types(self):
        self.run_mode("entity")

    def test_hot_call_site_uses_specialized_invoker(self):
        source = (SOURCE / "lua_runtime.cpp").read_text(encoding="utf-8")
        callbacks = (
            SOURCE.parent / "src" / "interfaces" / "lua" / "callback_table_api.cpp"
        ).read_text(encoding="utf-8")
        self.assertIn("LuaCallbackInvoker::ForInputAction(entity, luaAction)", source)
        self.assertIn("InputActionMatchCache", callbacks)


if __name__ == "__main__":
    unittest.main()
