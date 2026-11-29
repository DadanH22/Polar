#!/usr/bin/env python3
"""dm/third_party/lizard's lz5unoodle, the PC/Linux builder's LZ5 decoder worker: it builds from the pinned
LZ5 v2.0 sources, speaks the DM_OODLE_SERVE pipe protocol, and fails closed. No game data: a valid stream
here is the block-stored-whole form that can be written by hand from the block format (level byte, 0x80,
3-byte length, raw bytes). Entropy-coded levels are checked per game by the shader keys of the profile.
Skipped where the worker cannot be built (Windows or no C compiler)."""
import os, platform, shutil, struct, subprocess, sys, tempfile, unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
LIZARD = REPO / 'dm' / 'third_party' / 'lizard'


def cc():
    return os.environ.get('CC') or next((c for c in ('cc', 'gcc', 'clang') if shutil.which(c)), None)


def block(body, level=0x2d):
    """One uncompressed LZ5 v2 block: the level byte, the uncompressed flag and a 3-byte length"""
    return bytes([level, 0x80]) + len(body).to_bytes(3, 'little') + body


class Lz5Unoodle(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if sys.platform == 'win32' or platform.machine().lower() not in ('x86_64', 'amd64', 'aarch64', 'arm64'):
            raise unittest.SkipTest('lz5unoodle is built on x86-64 and arm64 Linux/macOS only')
        if not cc() or not shutil.which('sh'): raise unittest.SkipTest('no C compiler or no shell')
        cls.dir = tempfile.TemporaryDirectory()
        cls.exe = os.path.join(cls.dir.name, 'lz5unoodle')
        r = subprocess.run(['sh', str(LIZARD / 'build.sh'), cls.exe, cc()], capture_output=True, text=True)
        if r.returncode: cls.dir.cleanup(); raise AssertionError(f'build.sh failed ({r.returncode}): {r.stdout}{r.stderr}')

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def ask(self, *reqs):
        """Each (compressed, raw length) in one run → the answers (bytes, or None for 'failed')"""
        data = b''.join(struct.pack('<QQ', len(c), n) + c for c, n in reqs)
        p = subprocess.run([self.exe], input=data, capture_output=True)
        self.assertEqual(p.returncode, 0, p.stderr.decode(errors='replace'))
        got, o = [], 0
        for _ in reqs:
            n = struct.unpack_from('<Q', p.stdout, o)[0]; o += 8
            got.append(p.stdout[o:o + n] if n else None); o += n
        self.assertEqual(o, len(p.stdout))
        return got

    def test_pinned_files(self):
        """The copied decoder files are byte for byte the pinned upstream ones (build.sh checks these hashes)"""
        import hashlib
        lines = (LIZARD / 'sha256.tsv').read_text().splitlines()
        self.assertTrue(lines)
        for line in lines:
            h, f = line.split()
            self.assertEqual(hashlib.sha256((LIZARD / f).read_bytes()).hexdigest(), h, f)

    def test_known_answers(self):
        body = bytes((i * 7 + (i >> 9)) & 0xFF for i in range(4096))
        self.assertEqual(self.ask((block(body), len(body)),
                                  (block(b'hello', 0x14), 5),
                                  (block(b'', 0x0a), 0)), [body, b'hello', None])

    def test_fails_closed(self):
        body = b'0123456789' * 20
        good = (block(body), len(body))
        bad = [(block(body), len(body) + 1), (block(body), len(body) - 1),
               (block(body) + b'\0', len(body)), (block(body)[:-1], len(body)),
               (bytes([0x2d, 0]) + body, len(body)), (b'', 100), (b'x', 0)]
        for k, req in enumerate(bad):
            with self.subTest(case=k): self.assertEqual(self.ask(req, good), [None, body])

    def test_input_ends(self):
        for data in (struct.pack('<QQ', 100, 100) + b'abc',
                     struct.pack('<QQ', 5, (1 << 30) + 1) + b'abcde',
                     struct.pack('<QQ', (1 << 30) + 1, 5)):
            p = subprocess.run([self.exe], input=data, capture_output=True)
            self.assertEqual((p.returncode, p.stdout), (2, b''))
            self.assertIn(b'lz5unoodle: stream 1', p.stderr)
        self.assertEqual(subprocess.run([self.exe], input=b'', capture_output=True).returncode, 0)


if __name__ == '__main__':
    unittest.main()
