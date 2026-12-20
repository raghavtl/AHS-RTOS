import csv
import os
import tempfile
import unittest
from unittest.mock import patch

from ahsexp import plots


class PlotsTest(unittest.TestCase):

    def test_grouped_means_excludes_skipped_and_missing_measurements(self):
        rows = [
            {"valid": "True", "skipped": "False", "scheduler": "EDF",
             "cores": "1", "total_time": "12"},
            {"valid": "True", "skipped": "True", "scheduler": "EDF",
             "cores": "2", "total_time": ""},
            {"valid": "True", "skipped": "False", "scheduler": "EDF",
             "cores": "3", "total_time": "invalid"},
        ]
        self.assertEqual(
            plots._grouped_means(rows, "cores", "scheduler", "total_time"),
            {"EDF": {"1": 12.0}},
        )

    def test_numeric_x_values_are_sorted_numerically(self):
        self.assertEqual(
            plots._x_values({"EDF": {"10": 10.0, "2": 2.0, "1": 1.0}}),
            ["1", "2", "10"],
        )

    def test_csv_is_written_before_matplotlib_is_required(self):
        rows = [{
            "valid": "True",
            "skipped": "False",
            "scheduler": "EDF",
            "cores": "1",
            "total_time": "12",
        }]
        with tempfile.TemporaryDirectory() as output_dir:
            with patch.object(plots, "_pyplot",
                              side_effect=plots.PlotUnavailable("missing")):
                with self.assertRaises(plots.PlotUnavailable):
                    plots.total_time_vs_cores(rows, output_dir)
            csv_path = os.path.join(output_dir,
                                    "total_time_vs_cores.csv")
            with open(csv_path, newline="", encoding="utf-8") as handle:
                exported = list(csv.DictReader(handle))
            self.assertEqual(len(exported), 1)
            self.assertEqual(exported[0]["Cores"], "1")
            self.assertEqual(exported[0]["Mean total time"], "12.000000")


if __name__ == "__main__":
    unittest.main()
