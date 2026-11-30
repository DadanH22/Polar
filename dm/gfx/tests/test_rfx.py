"""Remedy's RFX shader archives, without game data: NVN graphics programs whose code area ends
right at the control section that names its length (vertex / pixel alternating)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import shader_split


def program(code_len, stage):
    """One code area immediately followed by its control section; no RFX table points at it"""
    ctl = bytearray(0x880)
    struct.pack_into('<I', ctl, 0, 0x98761234)
    struct.pack_into('<I', ctl, 0x20, 0x880)
    struct.pack_into('<I', ctl, 0x704, code_len)
    code = bytearray(code_len)
    struct.pack_into('<I', code, 0, 0x12345678)
    struct.pack_into('<I', code, 0x30, (1 if stage == 'vs' else 5) << 10)
    return bytes(code) + bytes(ctl)


def archive():
    return (b'RFX ' + struct.pack('<I', 9) + b'Clear.rfx\0' +
            program(0x100, 'vs') + program(0x200, 'ps'))


class RfxTests(unittest.TestCase):
    def test_alternating_stages_and_pairs(self):
        found = shader_split.rfx_shaders(archive(), '/Clear.shaderbin')
        self.assertEqual([x[1] for x in found], ['vs', 'ps'])
        self.assertEqual([len(x[3]) for x in found], [0x100, 0x200])
        pairs = shader_split.var_pairs(found)
        self.assertEqual(len(pairs), 1)
        self.assertEqual([shader_split.skey(x[2], x[3]) for x in found], list(next(iter(pairs))))

    def test_bad_lengths_are_left_out(self):
        d = bytearray(archive())
        c = len(b'RFX ' + struct.pack('<I', 9) + b'Clear.rfx\0') + 0x100   # the first control section
        struct.pack_into('<I', d, c + 0x20, 0x100)   # control shorter than a section
        struct.pack_into('<I', d, c + 0x704, 0x2000)   # code length before the file start
        self.assertEqual([x[1] for x in shader_split.rfx_shaders(bytes(d), '/Clear.shaderbin')], ['ps'])

    def test_scan_file_dispatches_by_header(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'Clear.shaderbin'
            path.write_bytes(archive())
            rel, keys, pairs, extra = shader_split.scan_file_in((str(path), 'Clear.shaderbin'))
            self.assertEqual(len(keys), 2)
            self.assertEqual(len(pairs), 1)
            self.assertEqual(extra, {})


if __name__ == '__main__':
    unittest.main()
