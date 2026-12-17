"""
Binary discovery and process execution for AHS-RTOS experiments.

Every run goes through subprocess with output captured in full; a missing
or non-executable binary raises MissingExecutableError instead of being
silently ignored, and a non-zero exit code is reported in the outcome
(never auto-converted into a valid experiment).
"""

from __future__ import annotations

import os
import subprocess
from dataclasses import dataclass
from typing import List, Optional

_ENV_BINARY = "AHS_RTOS_BINARY"


class MissingExecutableError(FileNotFoundError):
    """Raised when the AHS-RTOS binary cannot be located."""


class BinaryFailureError(RuntimeError):
    """Raised when a command cannot be started (not merely non-zero exit)."""


@dataclass
class RunOutcome:
    """Captured result of one AHS-RTOS invocation."""

    command: str
    exit_code: int
    stdout: str
    stderr: str
    timed_out: bool = False

    @property
    def succeeded(self) -> bool:
        return self.exit_code == 0 and not self.timed_out


def _repo_root() -> str:
    """Repository root: the parent of the `python` package directory."""
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.dirname(os.path.dirname(here))


def find_binary(explicit: Optional[str] = None) -> str:
    """Resolve the AHS-RTOS executable.

    Precedence: explicit argument, ``AHS_RTOS_BINARY`` environment variable,
    then common build locations relative to the repository root. An explicit
    argument that does not exist is a hard error, never a silent fallback.
    """
    if explicit is not None and not os.path.isfile(explicit):
        raise MissingExecutableError(
            "explicit binary not found: %s" % explicit)
    candidates: List[Optional[str]] = [explicit, os.environ.get(_ENV_BINARY)]
    root = _repo_root()
    for name in ("AHS-RTOS.exe", "AHS-RTOS"):
        for build in ("build-audit", "build"):
            candidates.append(os.path.join(root, build, name))
        candidates.append(os.path.join(root, name))
    for candidate in candidates:
        if candidate and os.path.isfile(candidate):
            return candidate
    raise MissingExecutableError(
        "AHS-RTOS binary not found. Pass --binary, set %s, or build the "
        "project first (a missing binary is a hard error, never a silent "
        "experiment)" % _ENV_BINARY)


def run(binary: str, args: List[str], timeout_s: float = 120.0) -> RunOutcome:
    """Run one AHS-RTOS invocation and capture stdout/stderr/exit status."""
    command = [binary] + args
    try:
        completed = subprocess.run(
            command,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            timeout=timeout_s,
        )
    except FileNotFoundError as exc:
        raise MissingExecutableError(
            "binary not found: %s" % binary) from exc
    except subprocess.TimeoutExpired as exc:
        return RunOutcome(
            command=" ".join(command),
            exit_code=-1,
            stdout=exc.stdout or "",
            stderr=exc.stderr or "",
            timed_out=True,
        )
    except OSError as exc:
        raise BinaryFailureError(
            "failed to start %s: %s" % (binary, exc)) from exc
    return RunOutcome(
        command=" ".join(command),
        exit_code=completed.returncode,
        stdout=completed.stdout or "",
        stderr=completed.stderr or "",
        timed_out=False,
    )