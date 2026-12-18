"""SD storage must leave the game's RomFS mod tree alone."""
import unittest
from pathlib import Path


class SdModPathTests(unittest.TestCase):
    def test_sd_storage_does_not_probe_or_redirect_mods(self):
        runtime = Path(__file__).resolve().parents[1]
        source = (runtime / 'src/infrastructure/persistence/sd_storage.cpp').read_text()
        self.assertNotIn('isaac_mods', source, 'SD storage must not select a mod tree')
        self.assertNotIn('PatchSlot(', source, 'SD storage must not replace game file operations')
