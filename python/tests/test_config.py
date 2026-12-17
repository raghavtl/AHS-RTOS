import tempfile
import unittest

from ahsexp.config import RunConfig


class RunConfigTest(unittest.TestCase):

    def test_cli_args_single_core_mode(self):
        config = RunConfig(mode="edf")
        self.assertEqual(config.cli_args(), ["edf", "--json"])

    def test_cli_args_core_mode(self):
        config = RunConfig(mode="phase16", cores=4)
        self.assertEqual(config.cli_args(), ["phase16", "4", "--json"])

    def test_cli_args_multicore_with_scheduler(self):
        config = RunConfig(mode="multicore", cores=2, scheduler="edf")
        self.assertEqual(config.cli_args(),
                         ["multicore", "2", "edf", "--json"])

    def test_cli_args_workload_file(self):
        config = RunConfig(mode="phase17", cores=2,
                           workload_file="wl.txt")
        self.assertEqual(config.cli_args(),
                         ["phase17", "2", "wl.txt", "--json"])

    def test_core_count_range_validation(self):
        for cores in (0, 65, -1):
            with self.assertRaises(ValueError):
                RunConfig(mode="phase16", cores=cores).validate()

    def test_unknown_mode_rejected(self):
        with self.assertRaises(ValueError):
            RunConfig(mode="bogus").validate()

    def test_canonical_key_is_deterministic(self):
        first = RunConfig(mode="phase16", cores=4, seed=7).canonical_key()
        second = RunConfig(mode="phase16", cores=4, seed=7).canonical_key()
        self.assertEqual(first, second)

    def test_canonical_key_differs_by_parameter(self):
        a = RunConfig(mode="phase16", cores=4).canonical_key()
        b = RunConfig(mode="phase16", cores=2).canonical_key()
        self.assertNotEqual(a, b)


if __name__ == "__main__":
    unittest.main()