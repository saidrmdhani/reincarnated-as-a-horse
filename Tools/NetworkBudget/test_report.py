import contextlib
import csv
import io
from pathlib import Path
import tempfile
import unittest

import report


class NetworkBudgetTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "profile.csv"

    def write(self, rows, fields=("EVENTS", *report.FIELDS)):
        with self.path.open("w", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(fields)
            writer.writerows(rows)

    def test_warmup_and_duration_weighting(self):
        self.write([["", 1000, 9000, 9000], ["", 1000, 100, 200],
                    ["", 2000, 400, 100], ["[HasHeaderRowAtEnd]"]])
        data = report.report(self.path, 1.5, 2)
        self.assertEqual(data["duration_seconds"], 2.5)
        self.assertAlmostEqual(data["download"]["mean_bytes_per_second"], 340)
        self.assertAlmostEqual(data["upload"]["mean_bytes_per_second"], 120)
        self.assertEqual(data["download"]["max_sampled_bytes_per_second"], 400)

    def test_zeros_missing_short_and_invalid_are_errors(self):
        self.write([["", 1000, 0, 0]])
        with self.assertRaisesRegex(ValueError, "zero throughout"):
            report.report(self.path, 0, 1)
        self.write([["", 1000, 100, 0]])
        with self.assertRaisesRegex(ValueError, "zero throughout"):
            report.report(self.path, 0, 1)
        with self.assertRaisesRegex(ValueError, "only"):
            report.report(self.path, 0, 2)
        self.write([["", 1000, "nan", 10]])
        with self.assertRaisesRegex(ValueError, "invalid counter"):
            report.report(self.path, 0, 1)
        self.write([["", 1000, 10]], fields=("EVENTS", "FrameTime", "Replication/InRate"))
        with self.assertRaisesRegex(ValueError, "missing"):
            report.report(self.path, 0, 1)

    def test_budget_compares_maximum_separately_and_allows_no_budget(self):
        self.write([["", 1000, 100, 200], ["", 1000, 400, 100]])
        args = [str(self.path), "--players", "4", "--warmup-seconds", "0", "--min-seconds", "2"]
        down = "--download-budget-bytes-per-second"
        up = "--upload-budget-bytes-per-second"
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(report.main(args), 0)
            self.assertIn("not evaluated", output.getvalue())
            self.assertEqual(report.main(args + ["--require-budget", down, "400", up, "200"]), 0)
            self.assertEqual(report.main(args + [down, "399", up, "200"]), 1)
            self.assertEqual(report.main(args + [down, "400", up, "199"]), 1)
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as missing:
            report.main(args + ["--require-budget"])
        self.assertEqual(missing.exception.code, 2)

    def test_large_event_and_finite_rate_aggregates(self):
        self.write([["x" * 200000, 1000, "1.7976931348623157e308", 1],
                    ["", 1000, "1.7976931348623157e308", 1]])
        data = report.report(self.path, 0, 2)
        self.assertEqual(data["download"]["mean_bytes_per_second"], float("1.7976931348623157e308"))
        self.write([["", "1.7976931348623157e308", 1, 1]] * 1001)
        with self.assertRaisesRegex(ValueError, "nonfinite aggregate"):
            report.report(self.path, 0, 1)


if __name__ == "__main__":
    unittest.main()
