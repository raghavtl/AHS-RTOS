import os
import tempfile
import unittest

from ahsexp import dataset
from ahsexp.config import RunConfig
from tests.test_parser import sample_document


class DatasetTest(unittest.TestCase):

    def test_experiment_id_deterministic(self):
        config = RunConfig(mode="phase16", cores=2, seed=7)
        first = dataset.experiment_id(config, 7, "hash")
        second = dataset.experiment_id(config, 7, "hash")
        self.assertEqual(first, second)
        different = dataset.experiment_id(config, 8, "hash")
        self.assertNotEqual(first, different)

    def test_row_for_success(self):
        document = sample_document()
        row = dataset.row_for(document, RunConfig(mode="edf"), 42,
                              "wlhash", {"task_count": 2, "total_cpu": 15,
                                         "total_io": 4, "utilization": 0.75},
                              exit_code=0, issues=[])
        self.assertEqual(row["valid"], "True")
        self.assertEqual(row["mode"], "edf")
        self.assertEqual(row["missed_deadlines"], "0")
        self.assertEqual(row["task_count"], "2")
        self.assertEqual(row["seed"], "42")

    def test_row_for_failure_is_explicit(self):
        row = dataset.row_for(None, RunConfig(mode="edf"), 42, "h",
                              {"task_count": "", "total_cpu": "",
                               "total_io": "", "utilization": None},
                              exit_code=1, issues=["command failure"])
        self.assertEqual(row["valid"], "False")
        self.assertEqual(row["exit_code"], "1")
        self.assertTrue("command failure" in row["validation_issues"])

    def test_document_with_issues_is_invalid(self):
        document = sample_document()
        row = dataset.row_for(document, RunConfig(mode="edf"), 42, "h",
                              {"task_count": 2, "total_cpu": 15,
                               "total_io": 4, "utilization": 0.75},
                              exit_code=0, issues=["core_count mismatch"])
        self.assertEqual(row["valid"], "False")

    def test_document_skipped_execution_is_preserved(self):
        document = sample_document()
        document["execution"] = {
            "skipped": True,
            "reason": "no work was required",
        }
        row = dataset.row_for(document, RunConfig(mode="adaptive"), 42, "h",
                              {"task_count": 0, "total_cpu": 0,
                               "total_io": 0, "utilization": 0.0},
                              exit_code=0, issues=[])
        self.assertEqual(row["skipped"], "True")
        self.assertEqual(row["skip_reason"], "no work was required")
        self.assertEqual(row["total_time"], "")

    def test_write_and_read_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "dataset.csv")
            rows = [
                dataset.row_for(sample_document(), RunConfig(mode="edf"),
                                1, "a", {"task_count": 2, "total_cpu": 15,
                                         "total_io": 4,
                                         "utilization": 0.75}, 0, []),
                dataset.row_for(None, RunConfig(mode="edf"), 1, "a",
                                {"task_count": "", "total_cpu": "",
                                 "total_io": "", "utilization": None},
                                2, ["failed"]),
            ]
            dataset.write_dataset(path, rows, {"experiment": "unit",
                                               "binary": "x"})
            loaded = dataset.read_rows(path)
            self.assertEqual(len(loaded), 2)
            self.assertEqual([row["valid"] for row in loaded],
                             ["True", "False"])
            self.assertTrue(os.path.isfile(os.path.join(
                tmp, "dataset.meta.json")))

    def test_jsonl_documents_stored(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "dataset.csv")
            dataset.write_dataset(path, [], {"documents":
                                             [sample_document()]})
            jsonl = os.path.join(tmp, "dataset.jsonl")
            self.assertTrue(os.path.isfile(jsonl))
            with open(jsonl, "r", encoding="utf-8") as handle:
                self.assertTrue(handle.read().strip())

    def test_numeric_reader(self):
        self.assertEqual(dataset.numeric({"a": "5"}, "a"), 5.0)
        self.assertEqual(dataset.numeric({"a": ""}, "a"), 0.0)
        self.assertEqual(dataset.numeric({}, "missing"), 0.0)

    def test_all_columns_present(self):
        row = dataset.row_for(sample_document(), RunConfig(mode="edf"), 1,
                              "h", {"task_count": 2, "total_cpu": 15,
                                    "total_io": 4, "utilization": 0.75},
                              0, [])
        for column in dataset.COLUMNS:
            self.assertIn(column, row, "missing column %s" % column)


if __name__ == "__main__":
    unittest.main()