"""Lightweight checks for four-player capture statistics; no game process is launched."""
import tempfile
import unittest
from pathlib import Path

from ride import Session, profile_statistics, read_profile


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

    def test_metadata_values_can_overlap_frame_time(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "capture.csv"
            path.write_text("EVENTS,GPUTime,FrameTime\n,3,8\nEVENTS,GPUTime,FrameTime\n"
                            "[HasHeaderRowAtEnd],1,[EventTimestamps],1,[platform],Linux\n")
            self.assertEqual(read_profile(path)[0], [8])

    def test_rejects_missing_invalid_and_nonpositive_frames(self):
        for value in ("", "bad", "0", "-1", "nan", "inf", "-inf"):
            with self.subTest(value=value), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "capture.csv"
                path.write_text(f"EVENTS,FrameTime\n,8\n,{value}\n,8\n")
                with self.assertRaisesRegex(RuntimeError, "FrameTime"):
                    read_profile(path)

    def test_rejects_incomplete_or_followed_footer(self):
        for suffix in ("EVENTS,FrameTime\n",
                       "EVENTS,FrameTime\n[HasHeaderRowAtEnd],\n,8\n"):
            with self.subTest(suffix=suffix), tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "capture.csv"
                path.write_text("EVENTS,FrameTime\n,8\n" + suffix)
                with self.assertRaisesRegex(RuntimeError, "footer"):
                    read_profile(path)

    def test_event_named_events_is_not_a_footer(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "capture.csv"
            path.write_text("EVENTS,FrameTime\nEVENTS,8\n")
            frames, _ = read_profile(path)
            self.assertEqual(frames, [8])

    def test_interior_window_uses_corresponding_thread_timings(self):
        frames = [1.0] * 80 + [20.0] * 80 + [1.0] * 80
        timings = ([{"GameThreadTime": 0.0}] * 80 +
                   [{"GameThreadTime": 17.0}] * 80 +
                   [{"GameThreadTime": 0.0}] * 80)
        worst, _, _, means = profile_statistics(frames, timings)
        self.assertEqual(worst, 1600.0)
        self.assertEqual(means, {"GameThreadTime": 17.0})

    def test_exact_80_fps_window_passes_and_slower_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "capture.csv"
            session = Session.__new__(Session)
            session.text = {"1": f"Writing CSV to file : {path}\n"}
            session.note = lambda message: None
            path.write_text("EVENTS,FrameTime\n" + ",12.5\n" * 1600)
            session.profile()
            path.write_text("EVENTS,FrameTime\n" + ",12.5\n" * 1599 + ",12.501\n")
            with self.assertRaisesRegex(RuntimeError, "below 80 FPS"):
                session.profile()


if __name__ == "__main__":
    unittest.main()
