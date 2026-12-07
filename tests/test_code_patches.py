# SPDX-License-Identifier: GPL-2.0-or-later
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import cave  # noqa: E402
import patches  # noqa: E402


def tiny_elf(segments):
    """A minimal ELF64 header with PT_LOADs: (vaddr, file bytes, memsz)."""
    phoff, phentsize = 0x40, 0x38
    out = bytearray(phoff + phentsize * len(segments))
    struct.pack_into('<Q', out, 0x20, phoff)
    struct.pack_into('<HH', out, 0x36, phentsize, len(segments))
    for i, (vaddr, data, memsz) in enumerate(segments):
        offset = len(out)
        out += data
        struct.pack_into('<IIQQQQQQ', out, phoff + i * phentsize,
                         1, 5, offset, vaddr, vaddr, len(data), memsz, 0x1000)
    return bytes(out)


class CaveTest(unittest.TestCase):
    def test_code_encodes_relative_jump_and_call(self):
        code = cave.Code(0x1000)
        code.jmp(0x2000)
        code.call(0x1000)
        self.assertEqual(code.data[:5], b'\xe9' + struct.pack('<i', 0x2000 - 0x1005))
        self.assertEqual(code.data[5:], b'\xe8' + struct.pack('<i', 0x1000 - 0x100A))
        self.assertEqual(code.here, 0x100A)

    def test_cave_page(self):
        self.assertEqual(cave.CAVE_END, 0x50DA000)
        self.assertLess(cave.CODE_END, cave.CAVE)

    def test_check_segments(self):
        cave.check_segments([(0x400000, cave.CODE_END), (0x5100000, 0x5200000)])
        with self.assertRaises(ValueError):
            cave.check_segments([(0x400000, cave.CODE_END + 0x10)])

    def test_eboot_bytes_reads_file_and_zero_fills(self):
        elf = tiny_elf([(0x1000, b'\x11\x22\x33', 0x10)])
        self.assertEqual(patches.eboot_bytes(elf, 0x1001, 0x1005), b'\x22\x33\x00\x00')


class CodePatchWiringTest(unittest.TestCase):
    def test_cloth_writes_stay_in_their_caves_and_do_not_overlap(self):
        import cloth
        import cloth_time
        writes = cloth_time.code_writes() + cloth.code_writes()
        spans = sorted((at, at + len(data)) for at, data in writes)
        for (a0, a1), (b0, b1) in zip(spans, spans[1:]):
            self.assertLessEqual(a1, b0, f'{a0:#x}..{a1:#x} overlaps {b0:#x}..{b1:#x}')

    def test_code_patch_writes_is_wired(self):
        self.assertTrue(callable(patches.code_patch_writes))

    def test_cloth_writes_avoid_mac_runtime_hooks(self):
        # Mirrors hooks[] and the timed-wait call in src/runtime_hooks.c: (offset, size, name).
        # runtime_patch_conflict refuses a patch set that changes these bytes.
        protected = [
            (0xebb960, 17, "main thread's GPU setup"),
            (0x2199af0, 16, 'GXRenderThread frame'),
            (0x219d220, 17, 'GXRenderThread task'),
            (0x28fe7c0, 20, "main thread's frame on the render context"),
            (0x2198fd0, 20, 'render frame flip'),
            (0xe453b0, 14, 'linear heap allocate'),
            (0x2483ec1 - 0x400000, 5, 'timed condition wait call'),
        ]
        import cloth
        import cloth_time
        for at, data in cloth_time.code_writes() + cloth.code_writes():
            for offset, size, name in protected:
                self.assertFalse(at < offset + size and offset < at + len(data),
                                 f'write {at:#x}+{len(data)} overlaps hook {name} at {offset:#x}')


if __name__ == '__main__':
    unittest.main()
