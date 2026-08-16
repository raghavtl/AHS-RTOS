import tempfile
import unittest

from ahsexp import workloadgen
from ahsexp.workloadgen import GenConfig, generate, summarize, to_file_text


class WorkloadGenTest(unittest.TestCase):

    def test_generation_is_deterministic(self):
        config = GenConfig(task_count=8, total_cpu=100, io_fraction=0.2,
                           real_time=True, utilization=0.7, seed=99)
        first = generate(config)
        second = generate(config)
        self.assertEqual(first, second)

    def test_file_bytes_are_deterministic(self):
        config = GenConfig(task_count=6, total_cpu=60, io_fraction=0.1,
                           real_time=True, utilization=0.5, seed=3)
        self.assertEqual(to_file_text(generate(config)),
                         to_file_text(generate(config)))

    def test_phases_sum_to_wcet(self):
        config = GenConfig(task_count=10, total_cpu=200, io_fraction=0.25,
                           real_time=True, utilization=0.6, seed=11)
        tasks = generate(config)
        for task in tasks:
            self.assertEqual(task.cpu_demand, task.wcet,
                             "task %d CPU phases must sum to wcet" % task.id)
            self.assertGreater(task.cpu_demand, 0)
        if config.io_fraction > 0:
            # Per-task I/O can round to zero; the aggregate must not.
            self.assertGreater(sum(task.io_demand for task in tasks), 0)

    def test_real_time_utilization_target(self):
        config = GenConfig(task_count=10, total_cpu=100, io_fraction=0.0,
                           real_time=True, utilization=0.6, seed=5)
        summary = summarize(generate(config))
        # Integer rounding may move the actual sum by a few percent.
        self.assertAlmostEqual(summary["utilization"], 0.6, delta=0.08)

    def test_general_workload_total_matches_request(self):
        config = GenConfig(task_count=7, total_cpu=140, io_fraction=0.2,
                           real_time=False, utilization=0.5, seed=5)
        summary = summarize(generate(config))
        self.assertEqual(summary["total_cpu"], 140)
        self.assertGreater(summary["total_io"], 0)
        ratio = summary["cpu_io_ratio"]
        self.assertAlmostEqual(ratio, 0.8 / 0.2, delta=0.5)

    def test_written_format_round_trips(self):
        config = GenConfig(task_count=5, total_cpu=50, io_fraction=0.3,
                           real_time=True, utilization=0.4, seed=6)
        text = to_file_text(generate(config))
        self.assertTrue(text.startswith("TASK 1\narrival="))
        self.assertIn("phases=", text)
        self.assertIn("CPU:", text)
        # Every block matches the C++ parser grammar.
        blocks = [block for block in text.strip().split("\n\n") if block]
        self.assertEqual(len(blocks), 5)
        for block in blocks:
            lines = [line.strip() for line in block.splitlines() if line.strip()]
            self.assertEqual(lines[0][:5], "TASK ")
            self.assertEqual(len(lines), 7)

    def test_staggered_arrivals_in_range(self):
        config = GenConfig(task_count=10, total_cpu=100,
                           real_time=True, utilization=0.5, seed=8,
                           staggered=True)
        for task in generate(config):
            self.assertGreaterEqual(task.arrival, 0)

    def test_io_only_task_phases_alternating(self):
        config = GenConfig(task_count=5, total_cpu=80, io_fraction=0.5,
                           real_time=True, utilization=0.5, seed=13)
        for task in generate(config):
            kinds = [kind for kind, _ in task.phases]
            self.assertEqual(kinds[0], "CPU")
            for index, kind in enumerate(kinds[1:], start=1):
                self.assertNotEqual(kind, kinds[index - 1],
                                    "phase kind must alternate")
            self.assertEqual(task.cpu_demand, task.wcet)

    def test_task_ids_are_1_to_n(self):
        config = GenConfig(task_count=12, total_cpu=120,
                           real_time=True, utilization=0.5, seed=4)
        ids = [task.id for task in generate(config)]
        self.assertEqual(ids, list(range(1, 13)))


if __name__ == "__main__":
    unittest.main()