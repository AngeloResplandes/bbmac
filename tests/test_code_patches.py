# SPDX-License-Identifier: GPL-2.0-or-later
import contextlib
import io
import os
import struct
import subprocess
import sys
import tempfile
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
    def all_modules_writes(self):
        import air_drag, cloth, cloth_time, crash_guards, effect_time, foliage_time
        return [(cloth_time, cloth_time.code_writes()), (cloth, cloth.code_writes()),
                (foliage_time, foliage_time.code_writes()), (air_drag, air_drag.code_writes()),
                (effect_time, effect_time.code_writes(measured=True)),
                (effect_time, effect_time.code_writes(measured=False)),
                (crash_guards, crash_guards.code_writes())]

    def test_all_code_patch_writes_are_disjoint(self):
        for measured in (True, False):
            import air_drag, cloth, cloth_time, crash_guards, effect_time, foliage_time
            writes = (cloth_time.code_writes() + cloth.code_writes() + foliage_time.code_writes() +
                      air_drag.code_writes() + effect_time.code_writes(measured=measured) +
                      crash_guards.code_writes())
            spans = sorted((at, at + len(data)) for at, data in writes)
            for (a0, a1), (b0, b1) in zip(spans, spans[1:]):
                self.assertLessEqual(a1, b0, f'{a0:#x}..{a1:#x} overlaps {b0:#x}..{b1:#x}')

    def test_effect_time_only_with_fast_presets(self):
        self.assertEqual(patches.EFFECT_TIME_PRESETS, ('Uncap FPS++', '90 FPS++'))

    def test_writes_lie_in_caves_data_tail_or_call_sites(self):
        import air_drag
        import cloth
        import cloth_time
        import crash_guards
        import effect_time
        import foliage_time
        self.assertLessEqual(cave.CAVE, cloth_time.CAVE)
        self.assertLessEqual(cloth_time.CAVE_END, cloth_time.MORE)
        self.assertLessEqual(cloth_time.MORE_END, cave.CAVE_END)
        self.assertLessEqual(cave.CAVE, cloth.CAVE)
        self.assertLessEqual(cloth.CODE_END, cave.CAVE_END)
        self.assertLessEqual(cloth_time.CAVE_END, cloth.CAVE)
        # The new caves lie inside the Mac cave and do not overlap each other or the cloth caves.
        own = {'cloth_time': [(cloth_time.CAVE, cloth_time.CAVE_END), (cloth_time.MORE, cloth_time.MORE_END)],
               'cloth': [(cloth.CAVE, cloth.CODE_END)],
               'foliage_time': [(foliage_time.CAVE, foliage_time.CAVE_END)],
               'air_drag': [(air_drag.CAVE, air_drag.CAVE_END)],
               'effect_time': [(effect_time.CAVE, effect_time.CAVE_END)],
               'crash_guards': [(crash_guards.CAVE, crash_guards.CAVE_END)]}
        for name in ('foliage_time', 'air_drag', 'effect_time', 'crash_guards'):
            for lo, hi in own[name]:
                self.assertLessEqual(cave.CAVE, lo, name)
                self.assertLessEqual(hi, cave.CAVE_END, name)
        ranges = sorted((lo, hi, name) for name, spans in own.items() for lo, hi in spans)
        for (a0, a1, an), (b0, b1, bn) in zip(ranges, ranges[1:]):
            self.assertLessEqual(a1, b0, f'{an} {a0:#x}..{a1:#x} overlaps {bn} {b0:#x}..{b1:#x}')
        sites = [(cloth_time.SITE, len(cloth_time.SITE_BYTES)), (cloth.SITE, len(cloth.SITE_BYTES)),
                 (cloth.BEND, len(cloth.BEND_BYTES)), (cloth.BATCH, len(cloth.BATCH_BYTES)),
                 (foliage_time.STORE, len(foliage_time.STORE_BYTES)), (foliage_time.KEPT, len(foliage_time.KEPT_BYTES)),
                 (air_drag.SITE, len(air_drag.SITE_BYTES)),
                 (effect_time.SITE, effect_time.SITE_END - effect_time.SITE),
                 (effect_time.BRANCH, effect_time.CALL - effect_time.BRANCH),
                 (crash_guards.EVENT_CASE, len(crash_guards.EVENT_CASE_BYTES))]
        caves = [(cave.CAVE, cave.CAVE_END)]
        data = [(cloth.STATE, cloth.STATE + 16), (cloth_time.STEADY, cloth_time.STEADY + 8)]
        sites = [(at, at + size) for at, size in sites]
        for module, writes in self.all_modules_writes():
            for at, blob in writes:
                end = at + len(blob)
                self.assertTrue(any(lo <= at and end <= hi for lo, hi in caves + data + sites),
                                f'{module.__name__} write {at:#x}..{end:#x} is outside the caves, data tail and sites')
        self.assertFalse(any(lo < cave.CAVE_END and cave.CAVE < hi for lo, hi in sites))
        # effect_time keeps its accumulator in the data segment's unused tail, past cloth_time's.
        self.assertGreaterEqual(effect_time.ACCUMULATED, cloth_time.STEADY + 8)

    def test_code_patch_writes_is_wired(self):
        self.assertTrue(callable(patches.code_patch_writes))

    def test_code_writes_avoid_mac_runtime_hooks(self):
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
        for module, writes in self.all_modules_writes():
            for at, data in writes:
                for offset, size, name in protected:
                    self.assertFalse(at < offset + size and offset < at + len(data),
                                     f'{module.__name__} write {at:#x}+{len(data)} overlaps hook {name} at {offset:#x}')


_STUB_IMAGE = None


def stub_image():
    """The 1.09 eboot image with the original bytes at the sites the code patches check
    (hard-coded; CI has no game files). Built once."""
    global _STUB_IMAGE
    if _STUB_IMAGE is None:
        image = bytearray(0x2316000)
        image[0x76E384:0x76E389] = bytes.fromhex('c5fa114588')
        image[0x773E77:0x773E80] = bytes.fromhex('c4c27918850c010000')
        image[0x7387F4:0x7387FE] = bytes.fromhex('c4e2791841f2c5b859c0')
        image[0x738645:0x73864F] = bytes.fromhex('c5fa1071f2c4c14a5930')
        # foliage_time: STORE and KEPT
        image[0x2313DBF:0x2313DC7] = bytes.fromhex('c5f8298590feffff')
        image[0x2315D79:0x2315D81] = bytes.fromhex('c57a102deb406102')
        # air_drag: SITE
        image[0x1A4ABCA:0x1A4ABD2] = bytes.fromhex('c5f85905de09ec02')
        # effect_time: SITE..SITE_END and BRANCH..CALL
        image[0x1F77CEA:0x1F77D10] = bytes.fromhex(
            '7524488d3d76369c02488d15c3369c02488d0de0349c02beb100000031c0e8a3d81300498b07')
        image[0x1F77D48:0x1F77D52] = bytes.fromhex('7508c5fa10051e149b02')
        # crash_guards: EVENT_CASE
        image[0x1EB3DE8:0x1EB3DF3] = bytes.fromhex('4983ec80488dbd60ffffff')
        _STUB_IMAGE = bytes(image)
    return _STUB_IMAGE


def stub_eboot(code_end=None, image=None):
    """An ELF whose one code segment ends at cave.CODE_END."""
    return tiny_elf([(0, image or stub_image(), code_end or cave.CODE_END)])


class CodePatchWritesTest(unittest.TestCase):
    def run_writes(self, elf=None, settings=None, env=None, names=None, audit=None):
        env = {'BB_CLOTH_TIME': '', 'BB_STEADY_CLOTH': '', 'BB_FOLIAGE_TIME': '', 'BB_AIR_DRAG': '',
               'BB_EFFECT_TIME': '', 'BB_CRASH_GUARDS': '', **(env or {})}
        names, stderr = list(names or []), io.StringIO()
        with mock.patch.dict(os.environ, env), contextlib.redirect_stderr(stderr), \
                contextlib.redirect_stdout(io.StringIO()):
            # Steady cloth is opt-in (bbport.ini steady_cloth=1); the tests below cover it switched on.
            settings = {'steady_cloth': '1'} if settings is None else settings
            writes = patches.code_patch_writes(elf or stub_eboot(), names, settings, audit or patches.PatchAudit())
        return writes, names, stderr.getvalue()

    def test_default_applies_all_in_order(self):
        writes, names, log = self.run_writes()
        self.assertEqual(names, ['Steady cloth time', 'Steady cloth', 'Plant sway time', 'Jumps as at 30 FPS',
                                 'Crash guards'])
        self.assertTrue(writes)
        self.assertEqual(log, '')

    def test_code_patch_names_document_the_order(self):
        # With a fast preset in names, effect time is included: every patch runs, in CODE_PATCH_NAMES order.
        writes, names, log = self.run_writes(names=['Uncap FPS++'])
        self.assertEqual(names, ['Uncap FPS++'] + list(patches.CODE_PATCH_NAMES))
        self.assertEqual(log, '')

    def test_steady_cloth_switches_drop_only_cloth(self):
        # Off by default (no key), with steady_cloth=0, and with BB_STEADY_CLOTH=0 over steady_cloth=1.
        for settings, env in (({}, None), ({'steady_cloth': '0'}, None),
                              ({'steady_cloth': '1'}, {'BB_STEADY_CLOTH': '0'})):
            writes, names, _ = self.run_writes(settings=settings, env=env)
            self.assertEqual(names, ['Steady cloth time', 'Plant sway time', 'Jumps as at 30 FPS', 'Crash guards'])
            self.assertTrue(writes)

    def test_steady_cloth_opt_in(self):
        for settings, env in (({'steady_cloth': '1'}, None), ({}, {'BB_STEADY_CLOTH': '1'})):
            _, names, _ = self.run_writes(settings=settings, env=env)
            self.assertIn('Steady cloth', names)

    def test_cloth_time_off_drops_only_the_cloth_pair(self):
        _, names, _ = self.run_writes(env={'BB_CLOTH_TIME': '0'})
        self.assertEqual(names, ['Plant sway time', 'Jumps as at 30 FPS', 'Crash guards'])

    def test_foliage_time_off(self):
        _, names, _ = self.run_writes(env={'BB_FOLIAGE_TIME': '0'})
        self.assertEqual(names, ['Steady cloth time', 'Steady cloth', 'Jumps as at 30 FPS', 'Crash guards'])

    def test_air_drag_off(self):
        _, names, _ = self.run_writes(env={'BB_AIR_DRAG': '0'})
        self.assertEqual(names, ['Steady cloth time', 'Steady cloth', 'Plant sway time', 'Crash guards'])

    def test_crash_guards_off(self):
        writes, names, _ = self.run_writes(env={'BB_CRASH_GUARDS': '0'})
        self.assertEqual(names, ['Steady cloth time', 'Steady cloth', 'Plant sway time', 'Jumps as at 30 FPS'])
        self.assertTrue(writes)

    def test_all_switches_off_gives_nothing(self):
        writes, names, _ = self.run_writes(env={'BB_CLOTH_TIME': '0', 'BB_FOLIAGE_TIME': '0', 'BB_AIR_DRAG': '0',
                                                'BB_EFFECT_TIME': '0', 'BB_CRASH_GUARDS': '0'}, names=['Uncap FPS++'])
        self.assertEqual((writes, names), ([], ['Uncap FPS++']))

    def test_effect_time_follows_the_fast_presets(self):
        full = list(patches.CODE_PATCH_NAMES)
        for preset in ('Uncap FPS++', '90 FPS++'):
            writes, names, log = self.run_writes(names=[preset, 'Sprint Fix (High FPS)'])
            self.assertEqual(names, [preset, 'Sprint Fix (High FPS)'] + full)
            self.assertEqual(log, '')
        for given in ([], ['60 FPS++'], ['Sprint Fix (High FPS)']):
            _, names, _ = self.run_writes(names=given)
            self.assertNotIn('Effects in 1/60 s steps', names)

    def test_effect_time_may_replace_uncap_fps_bytes_but_nothing_else(self):
        import effect_time
        # Uncap FPS++ writes its own bytes into the block effect_time rewrites: allowed.
        audit = patches.PatchAudit()
        audit.add('Uncap FPS++', [(effect_time.SITE + 2, b'\x00\x00'), (effect_time.BRANCH, b'\xeb')])
        _, names, log = self.run_writes(names=['Uncap FPS++'], audit=audit)
        self.assertIn('Effects in 1/60 s steps', names)
        self.assertEqual(log, '')
        # Any other patch writing different bytes there is still a conflict.
        audit = patches.PatchAudit()
        audit.add('Other patch', [(effect_time.SITE + 2, b'\x00\x00')])
        _, names, log = self.run_writes(names=['Uncap FPS++'], audit=audit)
        self.assertNotIn('Effects in 1/60 s steps', names)
        self.assertIn('conflicts with Other patch', log)

    def test_effect_time_off(self):
        _, names, _ = self.run_writes(names=['90 FPS++'], env={'BB_EFFECT_TIME': '0'})
        self.assertEqual(names, ['90 FPS++', 'Steady cloth time', 'Steady cloth', 'Plant sway time',
                                 'Jumps as at 30 FPS', 'Crash guards'])

    def test_effect_time_is_measured_only_with_uncap(self):
        import effect_time
        for preset, measured in (('Uncap FPS++', True), ('90 FPS++', False)):
            with mock.patch.object(effect_time, 'code_writes', wraps=effect_time.code_writes) as spy:
                self.run_writes(names=[preset])
            spy.assert_called_once_with(measured=measured)
        # Both variants stay on the original bytes the stub carries.
        self.assertNotEqual(effect_time.code_writes(measured=True), effect_time.code_writes(measured=False))

    def test_wrong_bytes_skip_both_with_a_log_line(self):
        elf = bytearray(stub_eboot())
        at = elf.index(bytes.fromhex('c5fa114588'))
        elf[at] ^= 0xFF
        writes, names, log = self.run_writes(elf=bytes(elf))
        self.assertEqual(names, ['Plant sway time', 'Jumps as at 30 FPS', 'Crash guards'])
        self.assertIn('Patches: Steady cloth time: unexpected code', log)
        self.assertIn('steady cloth time skipped', log)

    def test_wrong_cloth_bytes_skip_only_cloth(self):
        elf = bytearray(stub_eboot())
        elf[elf.index(bytes.fromhex('c4c27918850c010000'))] ^= 0xFF
        writes, names, log = self.run_writes(elf=bytes(elf))
        self.assertEqual(names, ['Steady cloth time', 'Plant sway time', 'Jumps as at 30 FPS', 'Crash guards'])
        self.assertIn('steady cloth skipped', log)

    def test_wrong_bytes_skip_each_new_patch_alone(self):
        for original, label, expected in (
                ('c5f8298590feffff', 'plant sway time',
                 ['Steady cloth time', 'Steady cloth', 'Jumps as at 30 FPS', 'Crash guards']),
                ('c5f85905de09ec02', 'jumps as at 30 fps',
                 ['Steady cloth time', 'Steady cloth', 'Plant sway time', 'Crash guards']),
                ('4983ec80488dbd60ffffff', 'crash guards',
                 ['Steady cloth time', 'Steady cloth', 'Plant sway time', 'Jumps as at 30 FPS'])):
            elf = bytearray(stub_eboot())
            elf[elf.index(bytes.fromhex(original))] ^= 0xFF
            _, names, log = self.run_writes(elf=bytes(elf))
            self.assertEqual(names, expected)
            self.assertIn(f'{label} skipped', log)
        elf = bytearray(stub_eboot())
        elf[elf.index(bytes.fromhex('7508c5fa10051e149b02'))] ^= 0xFF
        _, names, log = self.run_writes(elf=bytes(elf), names=['90 FPS++'])
        self.assertNotIn('Effects in 1/60 s steps', names)
        self.assertIn('effects in 1/60 s steps skipped', log)

    def test_unexpected_segment_layout_returns_nothing(self):
        writes, names, log = self.run_writes(elf=stub_eboot(cave.CODE_END + 0x10), names=['90 FPS++'])
        self.assertEqual((writes, names), ([], ['90 FPS++']))
        self.assertIn('Patches: Code caves: unexpected code segment layout; code patches skipped', log)


ROOT = Path(__file__).resolve().parents[1]
# boot.bin segments of the 1.09 eboot, as bb-probe sees them: (image offset, p_memsz, ELF flags).
# The code segment is RX and ends at cave.CODE_END; the data segment is RW.
LAYOUT_109 = [(0x0, 0x50D96DC, 5), (0x50DC000, 0x5F70F4, 6)]
LOADER_BOUNDS_TEST = ROOT / 'out' / 'loader-bounds-test'


def loader_accepts(offset, length, segments=LAYOUT_109, code_tail=True):
    """Mirror of patchable() in src/loader_bounds.h (code_tail=False: the old p_memsz-only rule)."""
    for start, size, flags in segments:
        if start <= offset and offset + length <= start + size:
            return True
    if code_tail:
        for start, size, flags in segments:
            end = start + size
            if flags & 1 and end <= offset and offset + length <= (end + 0xFFF) & ~0xFFF:
                return True
    return False


def read_patch_file(blob):
    magic, base, count = struct.unpack_from('<8sQQ', blob)
    assert (magic, base) == (b'BBPATCH2', patches.EBOOT_BASE)
    writes, cursor = [], 24
    for _ in range(count):
        offset, size = struct.unpack_from('<QQ', blob, cursor)
        cursor += 16
        writes.append((offset, blob[cursor:cursor + size]))
        cursor += size
    assert cursor == len(blob)
    return writes


class LoaderAdmissionTest(unittest.TestCase):
    """Every write of the default patches.bin must pass bb-probe's apply_patches bounds check.
    Without the code-page tail rule every default launch stopped with "bad patch entry"."""

    def test_layout_matches_cave_constants(self):
        self.assertEqual(LAYOUT_109[0][0] + LAYOUT_109[0][1], cave.CODE_END)
        self.assertEqual(LAYOUT_109[1][0] % 0x1000, 0)
        self.assertGreaterEqual(LAYOUT_109[1][0], cave.CAVE_END)

    def test_layout_matches_a_prepared_boot_image(self):
        """When a prepared 1.09 image is around (not in CI), its segments are LAYOUT_109."""
        for path in (ROOT / 'out/boot.bin', ROOT / 'out/patchcheck/boot.bin'):
            try:
                with path.open('rb') as f:
                    header = f.read(56)
                    if len(header) < 56 or header[:8] != b'BBPROBE2':
                        continue
                    count = struct.unpack_from('<Q', header, 24)[0]
                    segments = [struct.unpack('<QQQ', f.read(24)) for _ in range(count)]
            except OSError:
                continue
            self.assertEqual(segments, LAYOUT_109, path)
            return
        self.skipTest('no prepared BBPROBE2 boot.bin (needs the game)')

    PRESETS = ('30', '60', '90', 'uncap')

    @classmethod
    def setUpClass(cls):
        """patches.py's real main() for each frame rate preset, default settings, no BB_* switches,
        on a stub eboot with the 1.09 segment layout: out/<preset>/patches.bin."""
        cls.directory = tempfile.TemporaryDirectory()
        root = Path(cls.directory.name)
        elf = tiny_elf([(0, stub_image(), cave.CODE_END), (LAYOUT_109[1][0], b'', LAYOUT_109[1][1])])
        clean = {k: v for k, v in os.environ.items() if not k.startswith('BB_')}
        cls.files, cls.logs = {}, {}
        for fps in cls.PRESETS:
            out = root / fps
            out.mkdir()
            (out / 'eboot.elf').write_bytes(elf)
            args = ['patches.py', '--fps', fps, '--out', str(out), '--settings', str(out / 'none.ini'),
                    '--game-dir', str(out)]
            with mock.patch.dict(os.environ, clean, clear=True), mock.patch.object(sys, 'argv', args), \
                    contextlib.redirect_stdout(io.StringIO()) as log, contextlib.redirect_stderr(io.StringIO()):
                patches.main()
            cls.files[fps], cls.logs[fps] = out / 'patches.bin', log.getvalue()
        # Steady cloth is opt-in: one uncapped build with steady_cloth=1 checks its cave too.
        out = root / 'uncap-cloth'
        out.mkdir()
        (out / 'eboot.elf').write_bytes(elf)
        (out / 'cloth.ini').write_text('steady_cloth=1\n')
        args = ['patches.py', '--fps', 'uncap', '--out', str(out), '--settings', str(out / 'cloth.ini'),
                '--game-dir', str(out)]
        with mock.patch.dict(os.environ, clean, clear=True), mock.patch.object(sys, 'argv', args), \
                contextlib.redirect_stdout(io.StringIO()) as log, contextlib.redirect_stderr(io.StringIO()):
            patches.main()
        cls.files['uncap-cloth'], cls.logs['uncap-cloth'] = out / 'patches.bin', log.getvalue()

    def test_opt_in_steady_cloth_passes_the_loader_rule(self):
        self.assertIn("'Steady cloth'", self.logs['uncap-cloth'])
        for offset, data in read_patch_file(self.files['uncap-cloth'].read_bytes()):
            self.assertTrue(loader_accepts(offset, len(data)), f'write {offset:#x}+{len(data)}')

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def test_default_patch_file_has_the_code_patches(self):
        for fps in self.PRESETS:
            with self.subTest(fps=fps):
                self.assertNotIn("'Steady cloth'", self.logs[fps])   # opt-in on the Mac
                for name in ('Steady cloth time', 'Plant sway time', 'Jumps as at 30 FPS',
                             'Crash guards'):
                    self.assertIn(name, self.logs[fps])

    def test_default_patch_file_passes_the_loader_rule(self):
        for fps in self.PRESETS:
            with self.subTest(fps=fps):
                writes = read_patch_file(self.files[fps].read_bytes())
                for offset, data in writes:
                    self.assertTrue(loader_accepts(offset, len(data)),
                                    f'{fps}: write {offset:#x}+{len(data)} would stop bb-probe ("bad patch entry")')
                # The code caves are what needs the tail rule: the p_memsz rule refuses every one.
                in_caves = [(o, d) for o, d in writes if cave.CAVE <= o < cave.CAVE_END]
                self.assertTrue(in_caves)
                self.assertFalse(any(loader_accepts(o, len(d), code_tail=False) for o, d in in_caves))

    @unittest.skipUnless(LOADER_BOUNDS_TEST.exists(), 'build out/loader-bounds-test (bash build_macos.sh --test)')
    def test_default_patch_file_passes_the_c_rule(self):
        """src/loader_bounds.h itself, through tests/test_loader_bounds.c."""
        for fps in self.PRESETS:
            with self.subTest(fps=fps):
                path = str(self.files[fps])
                run = subprocess.run([str(LOADER_BOUNDS_TEST), path], capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                old = subprocess.run([str(LOADER_BOUNDS_TEST), '--memsz', path], capture_output=True, text=True,
                                     timeout=30)
                self.assertEqual(old.returncode, 1, old.stdout + old.stderr)



class FixesSwitchTest(unittest.TestCase):
    """BB_FIXES=0 drops exactly the five XML fixes (patches.FIXES) and keeps the rest; it is the
    way out if one of them misbehaves in game."""

    def build(self, env):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / 'eboot.elf').write_bytes(
                tiny_elf([(0, stub_image(), cave.CODE_END), (LAYOUT_109[1][0], b'', LAYOUT_109[1][1])]))
            args = ['patches.py', '--fps', '60', '--out', str(out), '--settings', str(out / 'none.ini'),
                    '--game-dir', str(out)]
            clean = {k: v for k, v in os.environ.items() if not k.startswith('BB_')}
            clean.update(env)
            with mock.patch.dict(os.environ, clean, clear=True), mock.patch.object(sys, 'argv', args), \
                    contextlib.redirect_stdout(io.StringIO()) as log, contextlib.redirect_stderr(io.StringIO()):
                patches.main()
            return log.getvalue(), read_patch_file((out / 'patches.bin').read_bytes())

    def test_bb_fixes_0_drops_only_the_fixes(self):
        default_log, default_writes = self.build({})
        off_log, off_writes = self.build({'BB_FIXES': '0'})
        for name in patches.FIXES:
            self.assertIn(name, default_log)
            self.assertNotIn(name, off_log)
        for name in patches.FPS_PRESETS['60'] + ['Steady cloth time', 'Crash guards']:
            self.assertIn(name, default_log)
            self.assertIn(name, off_log)
        self.assertLess(len(off_writes), len(default_writes))


if __name__ == '__main__':
    unittest.main()
