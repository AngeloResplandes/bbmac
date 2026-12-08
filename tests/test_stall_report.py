"""tools/stall_report.py: spike classification and the report (run: PYTHONPATH=tests python3 -m unittest test_stall_report)."""
import importlib.util
import unittest

from paths import ROOT

_spec = importlib.util.spec_from_file_location('stall_report', ROOT / 'tools' / 'stall_report.py')
stall_report = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(stall_report)

FAULT = ("Spike #2246 (1 frames after #2245), ms apart: game 26.0!, flip 16.6, present 16.7, display 0.0 | "
         "game->host 0.07, host->flip packet 0.7, frame prep 5.1, queued 0.0, flip->presented 32.6 (acquire 16.7, "
         "submit 0.0, vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 0.8 ms, 0 preempted, 77 draws; "
         "recording busy 20.9 idle 10.4, frames-ahead wait 0.0, recorder waits 15.4, host copies 0.3; 1 GPU frames "
         "done; 0 compiles (0.0 ms waited) | game: 9 GPU page faults, 20.0 ms waited; on CPU: main thread 5.5 ms, "
         "flip thread 0.7 ms, all threads 3.7 ms, busiest GXRenderThread 0.7 ms")
MAIN = ("Spike #3 (1 frames after #2), ms apart: game 53.7!, flip 49.3!, present 38.5!, display 0.0 | game->host "
        "0.06, host->flip packet 1.7, frame prep 0.1, queued 0.0, flip->presented 0.3 (acquire 0.1, submit 0.2, "
        "vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 1.5 ms, 0 preempted, 3 draws; recording "
        "busy 2.3 idle 47.0, frames-ahead wait 0.0, recorder waits 7.3, host copies 1.5; 1 GPU frames done; 0 "
        "compiles (0.0 ms waited) | game: 1 GPU page faults, 0.1 ms waited; on CPU: main thread 45.0 ms, flip "
        "thread 6.5 ms, all threads 10.9 ms, busiest GXRenderThread 6.4 ms")
DRAWABLE = ("Spike #4 (1 frames after #3), ms apart: game 16.0, flip 14.7, present 26.3!, display 0.0 | game->host "
            "0.11, host->flip packet 0.4, frame prep 0.1, queued 0.0, flip->presented 11.8 (acquire 11.7, submit 0.1, "
            "vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 0.4 ms, 0 preempted, 3 draws; recording "
            "busy 0.5 idle 14.2, frames-ahead wait 0.0, recorder waits 1.1, host copies 0.2; 1 GPU frames done; 0 "
            "compiles (0.0 ms waited) | game: 1 GPU page faults, 0.1 ms waited; on CPU: main thread 13.6 ms, flip "
            "thread 0.6 ms, all threads 2.7 ms, busiest GXRenderThread 0.7 ms")
OTHER_THREAD = ("Spike #2264 (1 frames after #2263), ms apart: game 25.2!, flip 29.1!, present 29.1!, display 0.0 | "
                "game->host 0.08, host->flip packet 5.4, frame prep 0.1, queued 0.0, flip->presented 0.2 (acquire 0.0, "
                "submit 0.1, vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 1.2 ms, 0 preempted, 96 "
                "draws; recording busy 7.0 idle 22.0, frames-ahead wait 0.0, recorder waits 6.0, host copies 0.4; 1 GPU "
                "frames done; 0 compiles (0.0 ms waited) | game: 6 GPU page faults, 2.2 ms waited; on CPU: main thread "
                "16.0 ms, flip thread 1.2 ms, all threads 70.4 ms, busiest Core.Res.PostProcessor_0 23.5 ms")
SPLIT = FAULT.replace("20.0 ms waited;", "20.0 ms waited (host pickup 1.0, locks+work 12.0, protect relay 5.0);")
WINDOW = ("Frame stats: 60.0 FPS, worst frame 20.3 ms (vblank 60 Hz); 0 shader/pipeline compiles, 0.0 ms; 0 recorder "
          "syncs; 30 write faults/s, 0 hot pages; GPU thread 26.54 us/draw, 7 draws/frame, idle 97.9%")
PREFIX = "2026-12-07T20:32:41.454-03:00 INFO   "


class StallReportTest(unittest.TestCase):
    def test_parse_fields(self):
        s = stall_report.parse_spike(FAULT)
        self.assertEqual(s['game'], 26.0)
        self.assertEqual(s['acquire'], 16.7)
        self.assertEqual(s['faults'], 9)
        self.assertEqual(s['fault_wait'], 20.0)
        self.assertEqual(s['main_cpu'], 5.5)
        self.assertEqual(s['busiest_ms'], 0.7)
        self.assertNotIn('pickup', s)

    def test_not_a_spike(self):
        self.assertIsNone(stall_report.parse_spike(WINDOW))

    def test_causes(self):
        self.assertEqual(stall_report.parse_spike(FAULT)['cause'], 'fault')
        self.assertEqual(stall_report.parse_spike(MAIN)['cause'], 'main_thread')
        self.assertEqual(stall_report.parse_spike(DRAWABLE)['cause'], 'drawable')
        self.assertEqual(stall_report.parse_spike(OTHER_THREAD)['cause'], 'other_thread')

    def test_session_log_prefix(self):
        self.assertEqual(stall_report.parse_spike(PREFIX + MAIN)['cause'], 'main_thread')

    def test_split(self):
        s = stall_report.parse_spike(SPLIT)
        self.assertEqual((s['pickup'], s['work'], s['protect']), (1.0, 12.0, 5.0))
        text = stall_report.report([SPLIT])
        self.assertIn('host pickup 1.0 ms, locks+work 12.0 ms, protect relay 5.0 ms, reply and game side 2.0 ms', text)

    def test_report(self):
        text = stall_report.report([PREFIX + WINDOW, FAULT, MAIN, DRAWABLE, OTHER_THREAD,
                                    WINDOW.replace('60.0 FPS', '48.5 FPS')])
        self.assertIn('Frame stats windows: 2, FPS median 54.2, lowest 48.5, under 57: 1, under 50: 1', text)
        self.assertIn('Spikes printed: 4, over 50 ms: 1', text)
        self.assertRegex(text, r'fault\s+1\s+25%')
        self.assertRegex(text, r'main_thread\s+1\s+25%')
        self.assertIn('Fault wait in spikes: median 1.2 ms', text)


if __name__ == '__main__':
    unittest.main()
