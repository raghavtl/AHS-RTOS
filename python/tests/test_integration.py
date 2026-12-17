"""
Integration tests against the real AHS-RTOS binary (Phase 18 --json).

These tests skip when the binary is unavailable (e.g. a plain unit-test
run without the C++ build) but run for real in CTest, where
AHS_RTOS_BINARY points at the freshly built executable.
"""

import json
import os
import unittest

from ahsexp import runner, validate
from ahsexp.config import RunConfig
from ahsexp.experiments import run_experiment
from ahsexp.workloadgen import GenConfig, generate, to_file_text


def binary_or_skip():
    try:
        return runner.find_binary()
    except runner.MissingExecutableError as exc:
        raise unittest.SkipTest(str(exc))


class Phase18IntegrationTest(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.binary = binary_or_skip()

    def test_edf_run_parses_and_validates(self):
        document, outcome = run_experiment(self.binary,
                                           RunConfig(mode="edf"))
        self.assertEqual(outcome.exit_code, 0)
        self.assertEqual(validate.validate_document(
            document, expected_cores=1, expected_scheduler="edf"), [])

    def test_generated_workload_round_trip_and_run(self):
        tasks = generate(GenConfig(task_count=6, total_cpu=40,
                                   real_time=True, utilization=0.5,
                                   seed=21))
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "wl.txt")
            with open(path, "w", encoding="utf-8") as handle:
                handle.write(to_file_text(tasks))
            document, _ = run_experiment(
                self.binary, RunConfig(mode="phase17", cores=2,
                                       workload_file=path))
        issues = validate.validate_document(document, expected_cores=2,
                                            expected_scheduler="gedf",
                                            workload_tasks=tasks)
        self.assertEqual(issues, [])

    def test_hybrid_documents_decision(self):
        document, _ = run_experiment(self.binary, RunConfig(mode="hybrid"))
        self.assertTrue(document["hybrid"]["valid"])
        self.assertIn("selected_policy", document["hybrid"])
        self.assertEqual(validate.validate_document(document), [])

    def test_adaptive_documents_recommendation(self):
        document, _ = run_experiment(self.binary, RunConfig(mode="adaptive"))
        self.assertIn("recommendation", document["adaptive"])
        self.assertEqual(validate.validate_document(document), [])

    def test_phase17_feasibility_verdict(self):
        document, _ = run_experiment(self.binary,
                                     RunConfig(mode="phase17", cores=2))
        self.assertIn("gedf", document["analysis"])
        self.assertIn(document["feasibility"]["verdict"],
                      ("VERIFIED", "CONSISTENT", "DISCREPANCY",
                       "NOT_APPLICABLE"))
        self.assertEqual(validate.validate_document(
            document, expected_cores=2, expected_scheduler="gedf"), [])

    def test_determinism_byte_identical(self):
        first, _ = run_experiment(self.binary, RunConfig(mode="hybrid"))
        second, _ = run_experiment(self.binary, RunConfig(mode="hybrid"))
        self.assertEqual(json.dumps(first, sort_keys=True),
                         json.dumps(second, sort_keys=True))

    def test_all_mode_ndjson_parses(self):
        outcome = runner.run(self.binary, ["all", "--json"])
        self.assertTrue(outcome.succeeded)
        from ahsexp import parser
        documents = parser.parse_documents(outcome.stdout)
        self.assertEqual(len(documents), 9)
        schedulers = {document["scheduler"] for document in documents}
        self.assertEqual(schedulers, {"lowestid", "fcfs", "sjf", "priority",
                                      "rr", "rr4", "dqrr", "edf", "rm"})
        for document in documents:
            self.assertEqual(validate.validate_document(document), [])

    def test_multicore_hybrid_scheduler_field(self):
        document, _ = run_experiment(
            self.binary, RunConfig(mode="multicore", cores=2,
                                   scheduler="hybrid"))
        self.assertEqual(document["scheduler"], "hybrid")
        self.assertEqual(document["mode"], "multicore-hybrid")

    def test_invalid_core_count_fails_cleanly(self):
        from ahsexp.runner import run
        outcome = run(self.binary, ["phase17", "0", "--json"])
        self.assertFalse(outcome.succeeded)
        self.assertEqual(outcome.stdout, "")

    def test_unknown_mode_fails_cleanly(self):
        from ahsexp.runner import run
        outcome = run(self.binary, ["nosuchmode", "--json"])
        self.assertFalse(outcome.succeeded)


if __name__ == "__main__":
    unittest.main()
