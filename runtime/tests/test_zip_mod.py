import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path

RUNTIME = Path(__file__).resolve().parents[1]


def build(exe):
    subprocess.run(['c++', '-std=c++20', '-O2', '-I', RUNTIME / 'source', '-I', RUNTIME / 'src',
                    RUNTIME / 'tests/zip_mod_harness.cpp',
                    RUNTIME / 'src/infrastructure/content/zip_mod_archive.cpp', '-lz', '-o', exe], check=True)


class ZipModTest(unittest.TestCase):
    def test_mixed_sources_and_member_reads(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build(root / 'check')
            (root / 'Loose').mkdir()
            (root / 'Loose/main.lua').write_bytes(b'original')
            with zipfile.ZipFile(root / 'example.zip', 'w', zipfile.ZIP_DEFLATED) as f:
                f.comment = b'comment'
                f.writestr('release/Wrapped/main.lua', bytes(range(256)) * 1000)
                f.writestr('release/Wrapped/metadata.xml', b'<metadata/>')
                f.writestr('release/Wrapped/content/items.xml', b'<items/>')
                f.writestr('release/Wrapped/content-repentogon/items.xml', b'<items version="2"/>')
                for name in ['one.lua', 'nested/main.lua', 'nested/two.lua']:
                    f.writestr('release/Wrapped/Scripts/' + name, b'return 42')
            for name, member in [('Flat', 'resources/gfx/test.png'), ('second', 'Wrapped/main.lua'),
                                 ('shadow', 'loose/main.lua'), ('Corrupt', 'main.lua')]:
                with zipfile.ZipFile(root / (name + '.zip'), 'w') as f:
                    f.writestr(member, b'png')
            corrupt = root / 'Corrupt.zip'
            corrupt.write_bytes(corrupt.read_bytes().replace(b'png', b'bad', 1))
            for i, extra in enumerate(['../escape', '/absolute', 'C:/drive', 'MAIN.lua']):
                with zipfile.ZipFile(root / f'bad{i}.zip', 'w') as f:
                    f.writestr('main.lua', b'valid')
                    f.writestr(extra, b'invalid')
            (root / 'truncated.zip').write_bytes(corrupt.read_bytes()[:-1])
            subprocess.run([root / 'check'], cwd=root, check=True)


if __name__ == '__main__':
    unittest.main()
