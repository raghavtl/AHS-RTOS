import unittest

from ahsexp.runner import (
    BinaryFailureError,
    MissingExecutableError,
    find_binary,
    run,
)


class RunnerTest(unittest.TestCase):

    def test_missing_binary_raises_hard_error(self):
        with self.assertRaises(MissingExecutableError):
            find_binary("definitely/not/here/AHS-RTOS.exe")

    def test_find_binary_honors_explicit_path(self):
        import sys
        import tempfile
        import os
        with tempfile.TemporaryDirectory() as tmp:
            candidate = os.path.join(tmp, "fake.exe")
            with open(candidate, "w", encoding="utf-8") as handle:
                handle.write("")
            self.assertEqual(find_binary(candidate), candidate)

    def test_missing_executable_raises_not_silent(self):
        with self.assertRaises(MissingExecutableError):
            run("no/such/binary.exe", ["--help"])

    def test_exit_code_and_output_captured(self):
        import subprocess
        import sys
        outcome = run(sys.executable, ["-c", "import sys; print('hello');"
                                       " sys.exit(3)"])
        self.assertFalse(outcome.succeeded)
        self.assertEqual(outcome.exit_code, 3)
        self.assertIn("hello", outcome.stdout)

    def test_success_outcome(self):
        import sys
        outcome = run(sys.executable, ["-c", "print('ok')"])
        self.assertTrue(outcome.succeeded)
        self.assertEqual(outcome.stdout.strip(), "ok")


if __name__ == "__main__":
    unittest.main()