"""Replay the loop decisions using the instructions in the generated IPS."""
import importlib
import math
import os
from pathlib import Path
import unittest

from tools.nro_ips import apply_records, decode_ips
from tools import build_patches

ROOT = Path(__file__).resolve().parents[2]
SOURCE_ROOT = Path(os.environ.get('ISAAC_SOURCE_ROOT', ROOT))
SITE = 0x4C08F4
SKIP_SITE = 0x4C0A18
FMOV = 0x4EAA1D49
FMAX = 0x1E6A4929  # Independently assembled by clang and decoded by llvm-objdump.


def replay(policy, duration=60, workload=None, pause=None, scene=2, stall=None):
    """4C0948..4C0A64: sample, add 1/60, update, skip decision, render, anchor."""
    word, limit = policy
    assert word in (FMOV, FMAX)
    now = anchor = 0.0
    steps = renders = skipped = max_skipped = world = 0
    while now < duration:
        if stall and steps == stall[0]:
            now += stall[1]
        sample = now
        anchor += 1 / 60
        update, render = workload(steps) if workload else (.001, 1 / 60 - .001)
        if steps % 2 == 0 and not (pause and pause[0] <= sample < pause[1]):
            world += 1
        now += update
        steps += 1
        if skipped > limit or sample - anchor < .002 or scene == 3:
            now += render
            renders += 1
            max_skipped = max(max_skipped, skipped)
            skipped = 0
            anchor = sample if word == FMOV else max(anchor, sample)
        else:
            skipped += 1
    return dict(speed=steps / 60 / now, steps=steps, seconds=now,
                world_seconds=world / 30, renders=renders, max_skipped=max_skipped)


class LoopTimeCarryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = next(SOURCE_ROOT.glob('The Binding*Afterbirth*/*/1/.nro/Repentance.nro')).read_bytes()

    def patch_module(self):
        self.assertIsNotNone(importlib.util.find_spec('runtime.game_patches'),
                             'original-game patches need their own source package')
        return importlib.import_module('runtime.game_patches.loop_time_carry')

    def patched_policy(self):
        module = self.patch_module()
        patch = module.build_loop_time_carry_patch(self.source)
        image = apply_records(self.source, decode_ips(patch))
        cmp = int.from_bytes(image[SKIP_SITE:SKIP_SITE + 4], 'little')
        self.assertEqual(cmp & ~(0xfff << 10), 0x7100013f)  # CMP W9, #imm12
        return int.from_bytes(image[SITE:SITE + 4], 'little'), (cmp >> 10) & 0xfff

    def test_expensive_updates_return_to_render_within_three_cycles(self):
        workload = lambda step: (.090 if step % 2 == 0 else .001, .010)
        before = replay((FMAX, 3), workload=workload)
        after = replay(self.patched_policy(), workload=workload)
        self.assertEqual(before['max_skipped'], 4)
        self.assertEqual(after['max_skipped'], 2)
        self.assertGreater(after['renders'], before['renders'])
        self.assertGreater(after['steps'], .95 * before['steps'])

    def test_render_bound_catch_up_still_reaches_three_cycles(self):
        workload = lambda _: (.002, .040)
        self.assertEqual(replay((FMAX, 3), workload=workload),
                         replay(self.patched_policy(), workload=workload))

    def test_normal_sixty_step_cadence_is_preserved(self):
        before = replay((FMOV, 3))
        after = replay(self.patched_policy())
        self.assertEqual(before, after)
        self.assertAlmostEqual(after['speed'], 1, places=9)

    def test_sustained_overload_does_not_compound_early_updates(self):
        workload = lambda _: (.003, .017)
        before = replay((FMOV, 3), workload=workload)
        after = replay(self.patched_policy(), workload=workload)
        self.assertGreater(before['speed'], 1.3, 'original acceleration no longer reproduced')
        self.assertLess(after['speed'], 1.001)
        self.assertGreater(after['speed'], .98)

    def test_intermittent_load_and_render_tolerance(self):
        def workload(step):
            return (.003, .017) if step % 200 < 80 else (.001, 1 / 60 - .001)
        before = replay((FMOV, 3), duration=180, workload=workload)
        after = replay(self.patched_policy(), duration=180, workload=workload)
        self.assertGreater(before['speed'], 1.05)
        self.assertLess(after['speed'], 1.001)
        self.assertGreater(after['speed'], .98)

    def test_long_suspend_keeps_original_bounded_recovery(self):
        result = replay(self.patched_policy(), duration=65, stall=(200, 30))
        self.assertLessEqual(result['max_skipped'], 2)
        # The original policy discards remaining late time at a render; no 1800-step catch-up.
        self.assertLess(result['steps'], 36 * 60)

    def test_pause_stops_world_and_cutscene_keeps_rendering(self):
        result = replay(self.patched_policy(), duration=10, pause=(3, 7))
        self.assertAlmostEqual(result['world_seconds'], 6, delta=1 / 30)
        workload = lambda _: (.003, .017)
        before = replay((FMOV, 3), scene=3, workload=workload)
        after = replay(self.patched_policy(), scene=3, workload=workload)
        self.assertEqual(before, after)
        self.assertEqual(after['steps'], after['renders'])

    def test_exact_two_instructions_and_all_other_bytes_preserved(self):
        module = self.patch_module()
        blob = module.build_loop_time_carry_patch(self.source)
        records = decode_ips(blob)
        self.assertEqual(records, [(SITE, FMAX.to_bytes(4, 'little')),
                                   (SKIP_SITE, bytes.fromhex('3f050071'))])
        patched = apply_records(self.source, records)
        self.assertEqual(patched[:SITE], self.source[:SITE])
        self.assertEqual(patched[SITE + 4:SKIP_SITE], self.source[SITE + 4:SKIP_SITE])
        self.assertEqual(patched[SKIP_SITE + 4:], self.source[SKIP_SITE + 4:])

    def test_wrong_build_and_modified_source_are_rejected(self):
        module = self.patch_module()
        for offset in (0x40, 0x4C08B8, SITE, SKIP_SITE, 0x4C09E4, 0x4C0A64, 0x500):
            with self.subTest(offset=hex(offset)):
                image = bytearray(self.source)
                image[offset] ^= 1
                with self.assertRaises(ValueError):
                    module.build_loop_time_carry_patch(bytes(image))

    def test_lifecycle_output_contains_only_compatibility_relays(self):
        records = decode_ips(build_patches.build_game_start_lifecycle_relay_patch(self.source))
        original = build_patches.GAME_START_LIFECYCLE_RELAY_RECORDS
        self.assertEqual(records, original,
                         'an independent game optimization leaked into a compatibility relay')


if __name__ == '__main__':
    unittest.main()
