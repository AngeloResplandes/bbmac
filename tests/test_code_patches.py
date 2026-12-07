# SPDX-License-Identifier: GPL-2.0-or-later
import contextlib
import io
import os
import struct
import sys
import unittest
from unittest import mock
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

    def test_writes_lie_in_caves_data_tail_or_call_sites(self):
        import cloth
        import cloth_time
        self.assertLessEqual(cave.CAVE, cloth_time.CAVE)
        self.assertLessEqual(cloth_time.CAVE_END, cloth_time.MORE)
        self.assertLessEqual(cloth_time.MORE_END, cave.CAVE_END)
        self.assertLessEqual(cave.CAVE, cloth.CAVE)
        self.assertLessEqual(cloth.CODE_END, cave.CAVE_END)
        self.assertLessEqual(cloth_time.CAVE_END, cloth.CAVE)
        sites = [(cloth_time.SITE, len(cloth_time.SITE_BYTES)), (cloth.SITE, len(cloth.SITE_BYTES)),
                 (cloth.BEND, len(cloth.BEND_BYTES)), (cloth.BATCH, len(cloth.BATCH_BYTES))]
        caves = [(cave.CAVE, cave.CAVE_END)]
        data = [(cloth.STATE, cloth.STATE + 16), (cloth_time.STEADY, cloth_time.STEADY + 8)]
        sites = [(at, at + size) for at, size in sites]
        for module in (cloth_time, cloth):
            for at, blob in module.code_writes():
                end = at + len(blob)
                self.assertTrue(any(lo <= at and end <= hi for lo, hi in caves + data + sites),
                                f'{module.__name__} write {at:#x}..{end:#x} is outside the caves, data tail and sites')
        self.assertFalse(any(lo < cave.CAVE_END and cave.CAVE < hi for lo, hi in sites))

    def test_code_patch_writes_is_wired(self):
        self.assertTrue(callable(patches.code_patch_writes))

    def test_cloth_writes_avoid_mac_runtime_hooks(self):
        # Mirrors hooks[] and the timed-wait call in src/runtime_hooks.c: (offset, size, name).
        # It must be updated whenever a hook is added there. runtime_patch_conflict refuses a
        # patch set that changes these bytes; this check is stricter than the runtime, which
        # only refuses writes that change the prologue bytes.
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


def stub_eboot(code_end=None):
    """An ELF whose one code segment ends at cave.CODE_END and holds the original bytes at the
    sites the cloth patches check (hard-coded from the 1.09 eboot; CI has no game files)."""
    image = bytearray(0x774000)
    image[0x76E384:0x76E389] = bytes.fromhex('c5fa114588')
    image[0x773E77:0x773E80] = bytes.fromhex('c4c27918850c010000')
    image[0x7387F4:0x7387FE] = bytes.fromhex('c4e2791841f2c5b859c0')
    image[0x738645:0x73864F] = bytes.fromhex('c5fa1071f2c4c14a5930')
    return tiny_elf([(0, bytes(image), code_end or cave.CODE_END)])


class CodePatchWritesTest(unittest.TestCase):
    def run_writes(self, elf=None, settings=None, env=None):
        env = {'BB_CLOTH_TIME': '', 'BB_STEADY_CLOTH': '', **(env or {})}
        names, stderr = [], io.StringIO()
        with mock.patch.dict(os.environ, env), contextlib.redirect_stderr(stderr), \
                contextlib.redirect_stdout(io.StringIO()):
            writes = patches.code_patch_writes(elf or stub_eboot(), names, settings or {}, patches.PatchAudit())
        return writes, names, stderr.getvalue()

    def test_default_applies_both_in_order(self):
        writes, names, log = self.run_writes()
        self.assertEqual(names, ['Steady cloth time', 'Steady cloth'])
        self.assertTrue(writes)
        self.assertEqual(log, '')

    def test_steady_cloth_switches_drop_only_cloth(self):
        for settings, env in (({'steady_cloth': '0'}, None), ({}, {'BB_STEADY_CLOTH': '0'})):
            writes, names, _ = self.run_writes(settings=settings, env=env)
            self.assertEqual(names, ['Steady cloth time'])
            self.assertTrue(writes)

    def test_cloth_time_off_drops_both(self):
        writes, names, _ = self.run_writes(env={'BB_CLOTH_TIME': '0'})
        self.assertEqual((writes, names), ([], []))

    def test_wrong_bytes_skip_both_with_a_log_line(self):
        elf = bytearray(stub_eboot())
        at = elf.index(bytes.fromhex('c5fa114588'))
        elf[at] ^= 0xFF
        writes, names, log = self.run_writes(elf=bytes(elf))
        self.assertEqual((writes, names), ([], []))
        self.assertIn('Patches: Steady cloth time: unexpected code', log)
        self.assertIn('steady cloth time skipped', log)

    def test_wrong_cloth_bytes_skip_only_cloth(self):
        elf = bytearray(stub_eboot())
        elf[elf.index(bytes.fromhex('c4c27918850c010000'))] ^= 0xFF
        writes, names, log = self.run_writes(elf=bytes(elf))
        self.assertEqual(names, ['Steady cloth time'])
        self.assertIn('steady cloth skipped', log)

    def test_unexpected_segment_layout_returns_nothing(self):
        writes, names, log = self.run_writes(elf=stub_eboot(cave.CODE_END + 0x10))
        self.assertEqual((writes, names), ([], []))
        self.assertIn('Patches: Code caves: unexpected code segment layout; code patches skipped', log)


if __name__ == '__main__':
    unittest.main()
