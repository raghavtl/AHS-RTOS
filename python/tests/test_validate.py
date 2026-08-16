import unittest

from ahsexp.validate import (
    FEASIBILITY_MAP,
    ValidationError,
    assert_valid,
    validate_document,
)
from ahsexp.workloadgen import GenConfig, generate

from tests.test_parser import sample_document


class ValidateTest(unittest.TestCase):

    def _doc(self, **mutations):
        document = sample_document()
        document.update(mutations)
        return document

    def test_clean_document_has_no_issues(self):
        document = sample_document()
        issues = validate_document(document, expected_cores=1,
                                   expected_scheduler="edf")
        self.assertEqual(issues, [])

    def test_core_count_mismatch(self):
        issues = validate_document(self._doc(core_count=2),
                                   expected_cores=2)
        self.assertTrue(any("core_count" in issue for issue in issues))

    def test_scheduler_identity_mismatch(self):
        issues = validate_document(sample_document(),
                                   expected_scheduler="rm")
        self.assertTrue(any("scheduler" in issue for issue in issues))

    def test_per_core_sizing_mismatch(self):
        document = self._doc(core_count=2)
        issues = validate_document(document)
        self.assertTrue(any("per_core" in issue for issue in issues))

    def test_busy_idle_conservation(self):
        document = sample_document()
        document["execution"]["per_core"][0]["busy"] = 14
        issues = validate_document(document)
        self.assertTrue(any("busy+idle" in issue for issue in issues))

    def test_capacity_utilization_consistency(self):
        document = sample_document()
        document["execution"]["capacity_utilization"] = 0.5
        issues = validate_document(document)
        self.assertTrue(any("capacity_utilization" in issue
                            for issue in issues))

    def test_totals_match_per_core_sums(self):
        document = sample_document()
        document["execution"]["totals"]["preemptions"] = 5
        issues = validate_document(document)
        self.assertTrue(any("preemptions" in issue for issue in issues))

    def test_context_switches_match_events(self):
        document = sample_document()
        document["execution"]["event_counts"]["CPU"] = 9
        issues = validate_document(document)
        self.assertTrue(any("context_switches" in issue
                            for issue in issues))

    def test_arrived_matches_task_count(self):
        document = sample_document()
        document["execution"]["event_counts"]["ARRIVED"] = 1
        issues = validate_document(document)
        self.assertTrue(any("ARRIVED" in issue for issue in issues))

    def test_completed_matches_completions(self):
        document = sample_document()
        document["execution"]["event_counts"]["COMPLETED"] = 1
        issues = validate_document(document)
        self.assertTrue(any("COMPLETED" in issue for issue in issues))

    def test_deadline_completion_agreement(self):
        document = sample_document()
        document["execution"]["deadlines"]["tasks"][0]["completion"] = 12
        issues = validate_document(document)
        self.assertTrue(any("disagrees" in issue for issue in issues))

    def test_missed_count_consistency(self):
        document = sample_document()
        document["execution"]["deadlines"]["missed"] = 1
        issues = validate_document(document)
        self.assertTrue(any("missed" in issue for issue in issues))

    def test_all_met_consistency(self):
        document = sample_document()
        document["execution"]["deadlines"]["all_met"] = False
        issues = validate_document(document)
        self.assertTrue(any("all_met" in issue for issue in issues))

    def test_io_event_consistency_on_full_completion(self):
        document = sample_document()
        document["execution"]["event_counts"]["IO"] = 2
        issues = validate_document(document)
        self.assertTrue(any("I/O" in issue for issue in issues))

    def test_workload_identity(self):
        tasks = generate(GenConfig(task_count=1, total_cpu=20,
                                   real_time=True, utilization=0.3, seed=1))
        # Build a doc whose workload tasks disagree with the generated ones.
        document = sample_document()
        document["workload"]["tasks"][0]["period"] = 999
        issues = validate_document(document, workload_tasks=tasks)
        self.assertTrue(any("period" in issue for issue in issues))

    def test_feasibility_map_complete(self):
        # Every analysis-status/deadline-outcome pair maps to a verdict.
        for status in ("SCHEDULABLE", "NOT_SCHEDULABLE", "NOT_PROVEN"):
            for met in (True, False):
                self.assertIn((status, met), FEASIBILITY_MAP)

    def test_phase17_feasibility_verified(self):
        document = sample_document()
        document["mode"] = "phase17"
        document["analysis"]["gedf"] = {
            "valid": True, "status": "SCHEDULABLE", "utilization": 0.6,
            "bound": 0.3, "reason": "capacity bound"}
        document["feasibility"] = {"verdict": "VERIFIED"}
        issues = validate_document(document)
        self.assertEqual(issues, [])

    def test_phase17_feasibility_contradiction(self):
        document = sample_document()
        document["mode"] = "phase17"
        document["analysis"]["gedf"] = {
            "valid": True, "status": "SCHEDULABLE", "utilization": 0.6,
            "bound": 0.3, "reason": "capacity bound"}
        document["feasibility"] = {"verdict": "CONSISTENT"}
        issues = validate_document(document)
        self.assertTrue(any("verdict" in issue for issue in issues))

    def test_skipped_requires_reason(self):
        document = sample_document()
        document["execution"] = {"skipped": True, "reason": ""}
        issues = validate_document(document)
        self.assertTrue(any("reason" in issue for issue in issues))

    def test_assert_valid_raises_with_issues(self):
        document = sample_document()
        document["workload"]["task_count"] = 3
        with self.assertRaises(ValidationError) as context:
            assert_valid(document)
        self.assertTrue(context.exception.issues)


if __name__ == "__main__":
    unittest.main()