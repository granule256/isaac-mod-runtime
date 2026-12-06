"""Focused host coverage for the public fields used by Epiphany Descent."""

from __future__ import annotations

import subprocess
import tempfile
import unittest
from pathlib import Path

from . import test_lua_batch330_familiar_view as familiar_fixture


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "runtime" / "source"
ISAAC_API = ROOT / "runtime" / "src" / "interfaces" / "lua" / "isaac_api.cpp"
CONSTANTS = ROOT / "runtime" / "source" / "runtime_constants.hpp"


def focused_harness() -> str:
    harness = familiar_fixture.HARNESS
    harness = harness.replace(
        '#include "runtime_constants.hpp"',
        '#include "runtime_constants.hpp"\n'
        '#include "interfaces/lua/rplus_extended_fields_guards.hpp"',
        1,
    )
    harness = harness.replace(
        "    PublishFakeGame();\n    LuaRuntime::SetGameBindings",
        """    PublishFakeGame();
    namespace E=isaac::runtime::extended_fields;
    std::memcpy(g_ModuleBytes.data()+E::kEntity0Entry,E::kEntity0Guard.data(),E::kEntity0Guard.size());
    std::memcpy(g_ModuleBytes.data()+E::kEntity1Entry,E::kEntity1Guard.data(),E::kEntity1Guard.size());
    std::memcpy(g_ModuleBytes.data()+E::kEntity2Entry,E::kEntity2Guard.data(),E::kEntity2Guard.size());
    WriteAt<float>(g_PlayerBytes,kEntityPositionOffset,10.0F);
    WriteAt<float>(g_PlayerBytes,kEntityPositionOffset+4,20.0F);
    WriteAt<float>(g_PlayerBytes,kEntityPositionOffsetOffset,1.0F);
    WriteAt<float>(g_PlayerBytes,kEntityPositionOffsetOffset+4,2.0F);
    WriteAt<float>(g_FamiliarBytes,kEntityPositionOffset,12.5F);
    WriteAt<float>(g_FamiliarBytes,kEntityPositionOffset+4,-3.25F);
    WriteAt<float>(g_FamiliarBytes,kEntityPositionOffsetOffset,2.0F);
    WriteAt<float>(g_FamiliarBytes,kEntityPositionOffsetOffset+4,5.0F);
    LuaRuntime::SetGameBindings""",
        1,
    )
    needle = (
        "        \" print('B330 field=' .. tostring(pcall(function() return fam.Player end)))\"\n"
    )
    focused = """        \" local po=fam.PositionOffset\"\n\
        \" assert(type(po)=='userdata' and po.X==2 and po.Y==5,'familiar PositionOffset readback')\"\n\
        \" assert(getmetatable(Vector(1,2)).__type=='Vector','owned Vector __type')\"\n\
        \" assert(getmetatable(po).__type=='Vector','live Vector __type')\"\n\
        \" assert(not pcall(function() po.X=99 end),'PositionOffset reference must be const')\"\n\
        \" local sum=fam.Position + fam.PositionOffset\"\n\
        \" assert(sum.X==14.5 and sum.Y==1.75,'familiar PositionOffset arithmetic')\"\n\
        \" fam.PositionOffset=Vector(7,8)\"\n\
        \" local sum2=fam.Position + po\"\n\
        \" assert(sum2.X==19.5 and sum2.Y==4.75,'PositionOffset whole-field write')\"\n\
        \" assert(type(p.PositionOffset)=='userdata' and p.PositionOffset.X==1 and p.PositionOffset.Y==2,'player PositionOffset')\"\n\
        \" fam.Player=p\"\n\
        \" local owner=fam.Player\"\n\
        \" assert(type(owner)=='userdata' and owner:GetPlayerType()==p:GetPlayerType(),'familiar Player write/readback')\"\n\
        \" assert(not pcall(function() fam.Player=raw end),'familiar Player rejects non-player')\"\n\
        \" assert(not pcall(function() p.Player=p end),'Player requires EntityFamiliar receiver')\"\n\
        \" assert(GetPtrHash(fam.Player)==GetPtrHash(p),'failed writes must preserve owner')\"\n\
"""
    if needle not in harness:
        raise AssertionError("familiar host script anchor is missing")
    harness = harness.replace(needle, focused + needle, 1)
    tail = (
        "    const auto result = LuaRuntime::InitializeFromBuffer(script, std::strlen(script), \"@b330.lua\");\n"
        "    static_cast<void>(result);\n"
        "    return 0;\n"
        "}\n"
    )
    replacement = """    const auto result = LuaRuntime::InitializeFromBuffer(script, std::strlen(script), "@b330.lua");
    if(result!=LuaRuntime::LuaInitResult::Success){
        LuaRuntime::LuaErrorHistoryEntryView errors[8]{};
        const auto count=LuaRuntime::CopyLuaErrorHistory(errors,8);
        for(std::size_t i=0;i<count;++i)std::fprintf(stderr,"%s\\n",errors[i].text);
        return 1;
    }
    std::uintptr_t owner{};
    std::memcpy(&owner,g_FamiliarBytes.data()+kEntityFamiliarPlayerOffset,sizeof(owner));
    return owner==AddressOf(g_PlayerBytes)?0:2;
}"""
    if tail not in harness:
        raise AssertionError("familiar host tail anchor is missing")
    return harness.replace(tail, replacement, 1)


class FamiliarPlayerAndPositionOffsetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.temporary = tempfile.TemporaryDirectory(prefix="isaac-familiar-fields-")
        cls.binary = familiar_fixture.build_lua_harness(
            source_root=SOURCE,
            workdir=Path(cls.temporary.name) / "harness",
            harness_source=focused_harness(),
        )

    @classmethod
    def tearDownClass(cls) -> None:
        cls.temporary.cleanup()

    def test_player_is_writable_and_position_offset_is_live(self) -> None:
        result = subprocess.run(
            [str(self.binary), "run"],
            text=True,
            capture_output=True,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_layout_evidence_is_wired_to_named_offsets(self) -> None:
        api = ISAAC_API.read_text(encoding="utf-8")
        constants = CONSTANTS.read_text(encoding="utf-8")
        self.assertIn("kEntityFamiliarPlayerOffset = 0x400", constants)
        self.assertIn("kEntityPositionOffsetOffset = 0x320", constants)
        self.assertIn('std::strcmp(field, "Player") == 0', api)
        self.assertIn("kEntityFamiliarPlayerOffset", api)
        self.assertIn("kEntityPositionOffsetOffset", api)


if __name__ == "__main__":
    unittest.main()
