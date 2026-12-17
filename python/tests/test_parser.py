import unittest

from ahsexp.parser import ParsingError, parse_document, parse_documents


def sample_document():
    return {
        "schema": 1,
        "program": "AHS-RTOS",
        "mode": "edf",
        "scheduler": "edf",
        "quantum": 0,
        "core_count": 1,
        "workload_source": "examples/workloads/basic_workload.txt",
        "workload": {
            "task_count": 2,
            "cpu_demand": 10,
            "io_demand": 4,
            "cpu_io_ratio": 2.5,
            "utilization": 0.5,
            "tasks": [
                {"id": 1, "arrival": 0, "priority": 2, "deadline": 20,
                 "period": 20, "wcet": 10, "cpu_demand": 10,
                 "io_demand": 4, "phases": [
                     {"type": "CPU", "duration": 6},
                     {"type": "IO", "duration": 4},
                     {"type": "CPU", "duration": 4}]},
                {"id": 2, "arrival": 0, "priority": 1, "deadline": 10,
                 "period": 10, "wcet": 5, "cpu_demand": 5,
                 "io_demand": 0, "phases": [{"type": "CPU",
                                             "duration": 5}]},
            ],
        },
        "analysis": {
            "edf": {"valid": True, "status": "SCHEDULABLE",
                    "utilization": 0.75, "bound": 0.0,
                    "reason": "implicit-deadline periodic tasks"},
            "rm": {"valid": True, "status": "SCHEDULABLE",
                   "utilization": 0.75, "bound": 0.828,
                   "reason": "RM utilization bound"},
        },
        "execution": {
            "skipped": False,
            "success": True,
            "total_time": 15,
            "cpu_busy_time": 15,
            "cpu_idle_time": 0,
            "capacity_utilization": 1.0,
            "all_completed": True,
            "completions": {"1": 11, "2": 9},
            "deadlines": {
                "tasks": [
                    {"task_id": 1, "completion": 11, "deadline": 20,
                     "met": True},
                    {"task_id": 2, "completion": 9, "deadline": 10,
                     "met": True},
                ],
                "all_met": True,
                "met_count": 2,
                "missed": 0,
            },
            "per_core": [
                {"core": 0, "busy": 15, "idle": 0, "utilization": 1.0,
                 "tasks": 2, "context_switches": 3, "preemptions": 0,
                 "migrations": 0, "steals": 0},
            ],
            "totals": {"migrations": 0, "steals": 0,
                       "context_switches": 3, "preemptions": 0},
            "event_counts": {"ARRIVED": 2, "COMPLETED": 2, "CPU": 3,
                             "CPU_COMPLETED": 3, "IO": 1,
                             "IO_COMPLETED": 1, "CPU_IDLE": 0,
                             "PREEMPTED": 0},
            "queue": {"mode": "single", "max_ready": 1,
                      "successful_enqueues": 3},
        },
    }


def sample_document_text():
    import json
    return json.dumps(sample_document())


class ParserTest(unittest.TestCase):

    def test_valid_document_parses(self):
        document = parse_document(sample_document_text())
        self.assertEqual(document["mode"], "edf")

    def test_garbage_rejected(self):
        with self.assertRaises(ParsingError):
            parse_document("not json at all")

    def test_empty_output_rejected(self):
        with self.assertRaises(ParsingError):
            parse_document("   \n  ")

    def test_missing_top_level_field_rejected(self):
        document = sample_document()
        del document["analysis"]
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))

    def test_wrong_schema_rejected(self):
        document = sample_document()
        document["schema"] = 2
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))

    def test_wrong_program_rejected(self):
        document = sample_document()
        document["program"] = "other"
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))

    def test_missing_task_field_rejected(self):
        document = sample_document()
        del document["workload"]["tasks"][0]["wcet"]
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))

    def test_empty_phases_rejected(self):
        document = sample_document()
        document["workload"]["tasks"][1]["phases"] = []
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))

    def test_skipped_execution_requires_reason(self):
        document = sample_document()
        document["execution"] = {"skipped": True}
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))

    def test_skipped_without_reason_rejected(self):
        document = sample_document()
        document["execution"] = {"skipped": True, "reason": ""}
        import json
        parsed = parse_document(json.dumps(document))
        self.assertEqual(parsed["execution"]["reason"], "")

    def test_ndjson_parses_documents(self):
        import json
        text = "\n".join([json.dumps(sample_document()),
                          json.dumps(sample_document())]) + "\n"
        documents = parse_documents(text)
        self.assertEqual(len(documents), 2)

    def test_ndjson_empty_rejected(self):
        with self.assertRaises(ParsingError):
            parse_documents("")

    def test_ndjson_malformed_line_rejected(self):
        import json
        with self.assertRaises(ParsingError):
            parse_documents(json.dumps(sample_document()) + "\n{bad")

    def test_non_numeric_completion_rejected(self):
        document = sample_document()
        document["execution"]["completions"] = {"1": "eleven"}
        import json
        with self.assertRaises(ParsingError):
            parse_document(json.dumps(document))


if __name__ == "__main__":
    unittest.main()