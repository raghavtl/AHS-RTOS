import unittest

from ahsexp import analysis


def make_row(scheduler, cores, total_time, missed, migrations,
             valid=True, **extra):
    row = {
        "mode": "phase16", "scheduler": scheduler, "cores": str(cores),
        "valid": str(valid), "total_time": str(total_time),
        "missed_deadlines": str(missed),
        "total_migrations": str(migrations),
        "total_steals": "0", "context_switches": "10",
        "preemptions": "2", "capacity_utilization": "0.5",
        "all_completed": "True", "edf_status": "SCHEDULABLE",
        "rm_status": "SCHEDULABLE", "feasibility_verdict": "VERIFIED",
        "cpu_busy_time": "10", "cpu_idle_time": "10",
        "completed_count": "2", "met_count": "2", "max_ready": "1",
        "successful_enqueues": "4", "actual_utilization": "0.5",
    }
    row.update(extra)
    return row


class AnalysisTest(unittest.TestCase):

    def test_group_rows_by_keys(self):
        rows = [make_row("edf", 1, 10, 0, 0), make_row("edf", 2, 8, 0, 0),
                make_row("rm", 1, 12, 1, 0)]
        groups = analysis.group_rows(rows, ("scheduler",))
        self.assertEqual(len(groups[("edf",)]), 2)
        self.assertEqual(len(groups[("rm",)]), 1)

    def test_aggregate_mean_median_std(self):
        rows = [make_row("edf", 1, 10, 0, 0, seed="1"),
                make_row("edf", 1, 20, 0, 0, seed="2"),
                make_row("edf", 1, 30, 0, 0, seed="3")]
        summary = analysis.aggregate(rows, ("scheduler", "cores"))
        self.assertEqual(len(summary), 1)
        entry = summary[0]
        self.assertEqual(entry["runs"], 3)
        self.assertEqual(entry["valid_runs"], 3)
        self.assertEqual(entry["failures"], 0)
        self.assertAlmostEqual(float(entry["total_time"]), 20.0)
        self.assertAlmostEqual(float(entry["total_time_median"]), 20.0)
        self.assertAlmostEqual(float(entry["total_time_std"]), 10.0)

    def test_failed_runs_counted_separately(self):
        rows = [make_row("edf", 1, 10, 0, 0, valid=True),
                make_row("edf", 1, 10, 0, 0, valid=False)]
        summary = analysis.aggregate(rows, ("scheduler",))
        entry = summary[0]
        self.assertEqual(entry["runs"], 2)
        self.assertEqual(entry["valid_runs"], 1)
        self.assertEqual(entry["failures"], 1)

    def test_skipped_runs_do_not_become_zero_metric_samples(self):
        executed = make_row("adaptive", 1, 10, 0, 0)
        skipped = make_row("adaptive", 1, 0, 0, 0, skipped="True")
        skipped.update({
            "total_time": "",
            "missed_deadlines": "",
            "total_migrations": "",
            "total_steals": "",
            "context_switches": "",
            "all_completed": "",
        })
        summary = analysis.aggregate([executed, skipped], ("scheduler",))
        entry = summary[0]
        self.assertEqual(entry["runs"], 2)
        self.assertEqual(entry["valid_runs"], 2)
        self.assertEqual(entry["total_time"], "10.000000")
        self.assertEqual(entry["all_met_ratio"], "1.0000")

    def test_compare_ranks_by_metric(self):
        rows = [make_row("edf", 1, 30, 0, 0), make_row("rm", 1, 10, 0, 0),
                make_row("sjf", 1, 20, 0, 0)]
        ranked = analysis.compare(rows, "total_time")
        self.assertEqual([entry["scheduler"] for entry in ranked],
                         ["rm", "sjf", "edf"])

    def test_compare_ratios(self):
        rows = [make_row("edf", 1, 10, 0, 0, all_completed="True"),
                make_row("edf", 2, 10, 1, 0, all_completed="False")]
        summary = analysis.aggregate(rows, ("scheduler",))
        entry = summary[0]
        self.assertAlmostEqual(float(entry["all_met_ratio"]), 0.5)

    def test_format_table_contains_rows(self):
        rows = [make_row("edf", 1, 10, 0, 0)]
        summary = analysis.aggregate(rows, ("scheduler",))
        text = analysis.format_table(summary, ("scheduler", "total_time"))
        self.assertIn("edf", text)
        self.assertIn("10.000000", text)


if __name__ == "__main__":
    unittest.main()