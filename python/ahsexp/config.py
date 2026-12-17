"""
Experiment configuration: every AHS-RTOS invocation is described by a
RunConfig, and the CLI arguments are derived from it deterministically.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import List, Optional

# Modes that accept a core count (phase13/14 optionally, the rest required).
_CORE_MODES = ("phase13", "phase14", "phase15", "phase16", "phase17", "multicore")

SINGLE_CORE_SCHEDULERS = (
    "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm", "dqrr"
)

# Modes that accept an optional workload file (the argument after cores).
_FILE_MODES = SINGLE_CORE_SCHEDULERS + (
    "adaptive", "hybrid", "phase15", "phase16", "phase17", "multicore")
# Multicore accepts an optional per-core scheduler name.
_SCHEDULER_MODES = ("multicore",)

KNOWN_MODES = SINGLE_CORE_SCHEDULERS + (
    "all", "adaptive", "hybrid", "phase13", "phase14", "phase15", "phase16",
    "phase17", "multicore",
)


@dataclass(frozen=True)
class RunConfig:
    """One AHS-RTOS experiment invocation."""

    mode: str
    cores: int = 1
    scheduler: Optional[str] = None  # multicore sub-scheduler only
    workload_file: Optional[str] = None  # phase15/16/17 workload file
    seed: Optional[int] = None  # workload-generation seed (informational)
    requested_utilization: Optional[float] = None  # requested (informational)

    def validate(self) -> None:
        if self.mode not in KNOWN_MODES:
            raise ValueError("unknown mode: %s" % self.mode)
        if self.mode in _CORE_MODES and not (1 <= self.cores <= 64):
            raise ValueError("core count must be between 1 and 64")
        if self.mode in _FILE_MODES and self.workload_file:
            if self.mode != "multicore" and self.scheduler:
                raise ValueError(
                    "scheduler is only valid for the multicore mode")

    def cli_args(self) -> List[str]:
        """The exact command-line arguments for the AHS-RTOS binary."""
        args = [self.mode]
        if self.mode in _CORE_MODES:
            args.append(str(self.cores))
        if self.mode in _SCHEDULER_MODES and self.scheduler:
            args.append(self.scheduler)
        if self.mode in _FILE_MODES and self.workload_file:
            args.append(self.workload_file)
        args.append("--json")
        return args

    def canonical_key(self) -> str:
        """Deterministic identity of the configuration."""
        parts = [self.mode, str(self.cores)]
        if self.scheduler:
            parts.append(self.scheduler)
        if self.workload_file:
            parts.append(self.workload_file)
        if self.seed is not None:
            parts.append("seed=%d" % self.seed)
        if self.requested_utilization is not None:
            parts.append("util=%.6f" % self.requested_utilization)
        return "|".join(parts)


@dataclass(frozen=True)
class ExperimentConfig:
    """A full experiment: configs to run, seeds to repeat, workload spec."""

    name: str
    configs: List[RunConfig] = field(default_factory=list)
    seeds: List[int] = field(default_factory=lambda: [42])
