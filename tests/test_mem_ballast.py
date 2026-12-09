"""tools/mem_ballast.c and m5_pass.sh's BALLAST_GB (run: PYTHONPATH=tests python3 -m unittest test_mem_ballast;
build_macos.sh builds out/mem_ballast first)."""
import os
import signal
import subprocess
import time
import unittest

from paths import ROOT

BALLAST = ROOT / 'out' / 'mem_ballast'
MiB = 1 << 20


def rss_bytes(pid):
    out = subprocess.run(['ps', '-o', 'rss=', '-p', str(pid)], capture_output=True, text=True).stdout.strip()
    return int(out) * 1024 if out else 0


def alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    return True


@unittest.skipUnless(BALLAST.exists(), 'out/mem_ballast not built (bash build_macos.sh)')
class MemBallast(unittest.TestCase):
    def test_fills_and_stops_on_sigterm(self):
        p = subprocess.Popen([str(BALLAST), '0.25'], stdout=subprocess.PIPE, text=True)
        try:
            line = p.stdout.readline()
            self.assertEqual(line, f'ready {256 * MiB}\n')
            rss = rss_bytes(p.pid)
            self.assertGreater(rss, 200 * MiB)
            self.assertLess(rss, 320 * MiB)
            p.send_signal(signal.SIGTERM)
            self.assertEqual(p.wait(timeout=5), 0)
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()

    def test_exits_when_its_parent_does(self):
        parent = subprocess.Popen(['/bin/bash', '-c', f'"{BALLAST}" 0.0625 & echo $!; wait'],
                                  stdout=subprocess.PIPE, text=True)
        pid = int(parent.stdout.readline())
        try:
            self.assertTrue(parent.stdout.readline().startswith('ready '))
            parent.kill()
            parent.wait()
            deadline = time.monotonic() + 5
            while alive(pid) and time.monotonic() < deadline:
                time.sleep(0.1)
            self.assertFalse(alive(pid))
        finally:
            if alive(pid):
                os.kill(pid, signal.SIGKILL)

    def test_lock_wires_its_pages(self):
        p = subprocess.Popen([str(BALLAST), '--lock', '0.25'], stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(p.stdout.readline(), f'ready {256 * MiB} locked\n')
            self.assertGreater(rss_bytes(p.pid), 200 * MiB)
            p.send_signal(signal.SIGTERM)
            self.assertEqual(p.wait(timeout=5), 0)
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()

    def test_rejects_bad_lock_arguments(self):
        for args in (['--lock'], ['--lock', '0'], ['--lock', '1', '2'], ['--lok', '1']):
            with self.subTest(args=args):
                r = subprocess.run([str(BALLAST), *args], capture_output=True, text=True)
                self.assertEqual(r.returncode, 2)
                self.assertIn('usage: mem_ballast [--lock] <GB>', r.stderr)

    def test_rejects_bad_sizes(self):
        for args in ([], ['0'], ['-1'], ['abc'], ['65'], ['1', '2']):
            with self.subTest(args=args):
                r = subprocess.run([str(BALLAST), *args], capture_output=True, text=True)
                self.assertEqual(r.returncode, 2)
                self.assertIn('usage: mem_ballast [--lock] <GB>', r.stderr)


class M5PassBallast(unittest.TestCase):
    def test_rejects_a_bad_size(self):
        env = dict(os.environ, BALLAST_GB='1.5x')
        env.pop('BB_GAME_DIR', None)
        r = subprocess.run(['/bin/bash', str(ROOT / 'tools' / 'm5_pass.sh'), 'x', 'route'],
                           capture_output=True, text=True, env=env)
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad BALLAST_GB '1.5x' (a number of GB)", r.stderr)

    def run_pass(self, **extra):
        env = dict(os.environ, **extra)
        env.pop('BB_GAME_DIR', None)
        return subprocess.run(['/bin/bash', str(ROOT / 'tools' / 'm5_pass.sh'), 'x', 'route'],
                              capture_output=True, text=True, env=env)

    def test_rejects_an_unsupported_small_mac(self):
        r = self.run_pass(SMALL_MAC='4')
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad SMALL_MAC '4' (only 8 is supported)", r.stderr)

    def test_rejects_a_bad_output(self):
        r = self.run_pass(OUTPUT='720p')
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad OUTPUT '720p' (WIDTHxHEIGHT)", r.stderr)

    def test_small_mac_needs_the_wired_limit(self):
        limit = subprocess.run(['sysctl', '-n', 'iogpu.wired_limit_mb'], capture_output=True,
                               text=True).stdout.strip()
        if limit == '5461':
            self.skipTest('the wired limit is already set for the simulation')
        r = self.run_pass(SMALL_MAC='8')
        self.assertEqual(r.returncode, 2)
        self.assertIn('sudo sysctl iogpu.wired_limit_mb=5461', r.stderr)


if __name__ == '__main__':
    unittest.main()
