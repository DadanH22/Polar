"""shader_split: a profile whose game has no NVN shaders (Vulkan / GL layer) has no shader_groups row. pack_android.py lets its split be empty, so the split has to start
and write empty tables instead of raising KeyError on the missing key (Super Mario Galaxy's pack: dm/games/010099C022B96000). No game files needed."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
GAME = '0100F00DF00D0000'   # a profile only this test has (DM_GAMES_DIR)
BUILD = bytes(range(0x10, 0x20))
TABLES = ('pkg', 'shader_map.tsv', 'shader_facts.tsv', 'shader_pairs.tsv', 'pso_pairs.tsv')


class NoNvnShaders(unittest.TestCase):
    def test_split_without_shader_groups(self):
        tmp = Path(tempfile.mkdtemp()); self.addCleanup(lambda: shutil.rmtree(tmp))
        prof = tmp / 'profiles' / GAME; prof.mkdir(parents=True)
        (prof / 'game.tsv').write_text(f'title_id\t{GAME}\nbuild\tv0\t1.0.0\tmain={BUILD.hex()}\n'
                                       'shader_note\tTest Game has no NVN shaders (its SPIR-V shaders go through the Vulkan layer)\n')
        rom = tmp / 'romfs'; rom.mkdir()
        main = tmp / 'main'; main.write_bytes(b'NSO0' + bytes(0x3c) + BUILD + bytes(0x100 - 0x50))
        out = [tmp / n for n in TABLES]
        r = subprocess.run([sys.executable, REPO / 'dm/gfx/tools/shader_split.py', rom, main, *out],
                           capture_output=True, text=True,
                           env=dict(os.environ, DM_GAME=GAME, DM_GAMES_DIR=str(tmp / 'profiles'), J='1'))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn('KeyError', r.stderr)
        self.assertIn('shaders: 0 (', r.stdout)
        self.assertTrue((out[1]).is_file())
        lines = (out[1]).read_text(encoding='utf-8').splitlines()
        self.assertIn('Test Game has no NVN shaders', lines[0])
        self.assertEqual(lines[-1], 'package\tindex\tstage\tdm_ctl_sha16\tsource')


if __name__ == '__main__': unittest.main()
