"""Lightweight checks for four-player capture statistics; no game process is launched."""
import tempfile
import unittest
from pathlib import Path

from ride import profile_statistics, read_profile


class ProfileStatisticsTest(unittest.TestCase):
    def test_slowest_frames_and_window_are_different_measures(self):
        frames = [10.0] * 99 + [40.0]
        timings = [{"GameThreadTime": 3.0} for _ in frames]
        worst, p99, low, means = profile_statistics(frames, timings)
        self.assertEqual(worst, 830.0)
        self.assertEqual(p99, 10.0)
        self.assertEqual(low, 25.0)
        self.assertEqual(means, {"GameThreadTime": 3.0})

    def test_rounds_tail_up_and_requires_complete_thread_samples(self):
        frames = [10.0] * 99 + [20.0, 40.0]
        timings = [{"GPUTime": 4.0, "RHIThreadTime": 1.0} for _ in frames]
        del timings[-1]["GPUTime"]
        worst, _, low, means = profile_statistics(frames, timings)
        self.assertEqual(worst, 840.0)
        self.assertAlmostEqual(low, 100 / 3)
        self.assertEqual(means, {"RHIThreadTime": 1.0})

    def test_reads_footer_and_optional_timings(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "capture.csv"
            path.write_text("EVENTS,FrameTime,GameThreadTime,GPUTime\n"
                            ",8,2,\n,12,4,3\nEVENTS,FrameTime,GameThreadTime,GPUTime\n"
                            "[HasHeaderRowAtEnd],,,\n")
            frames, timings = read_profile(path)
        self.assertEqual(frames, [8, 12])
        self.assertEqual(timings, [{"GameThreadTime": 2}, {"GameThreadTime": 4, "GPUTime": 3}])

    def test_nonfinite_frame_is_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "capture.csv"
            path.write_text("EVENTS,FrameTime\n,nan\n")
            with self.assertRaisesRegex(RuntimeError, "non-finite"):
                read_profile(path)


if __name__ == "__main__":
    unittest.main()
