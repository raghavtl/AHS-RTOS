"""Benchmark configuration (workload x scheduler x core x seed x rep matrix)."""

from dataclasses import dataclass, field
from typing import List, Optional
from .profiles import profile_ids
from ..config import SINGLE_CORE_SCHEDULERS

DEFAULT_SCHEDULERS = ["fcfs","sjf","priority","rr","edf","rm","gedf"]
DEFAULT_CORES = [1,2,4]
DEFAULT_PROFILES = ["cpu-bound","io-bound","balanced"]

@dataclass
class BenchmarkConfig:
    benchmark_id: str = ""
    profiles: List[str] = field(default_factory=lambda: DEFAULT_PROFILES.copy())
    schedulers: List[str] = field(default_factory=lambda: DEFAULT_SCHEDULERS.copy())
    cores: List[int] = field(default_factory=lambda: DEFAULT_CORES.copy())
    seeds: List[int] = field(default_factory=lambda: [42])
    repetitions: int = 1
    task_count: int = 5
    utilization_target: Optional[float] = None
    base_seed: int = 42
    output_dir: str = "benchmark_results"

    def validate(self):
        if self.task_count <=0:
            raise ValueError("taskCount must be positive")
        if self.repetitions <1:
            raise ValueError("repetitions must be >=1")
        if not self.profiles:
            raise ValueError("profiles must not be empty")
        for p in self.profiles:
            if p not in profile_ids() and p!="all":
                raise ValueError(f"unknown profile: {p}")
        if not self.schedulers:
            raise ValueError("schedulers must not be empty")
        allowed = set(SINGLE_CORE_SCHEDULERS) | {
            "adaptive", "hybrid", "balanced-hybrid", "gedf", "g-edf", "global-edf",
            "phase13", "phase14", "phase15", "phase16", "phase17",
        }
        for s in self.schedulers:
            if s not in allowed:
                raise ValueError(f"unknown scheduler: {s}")
        for c in self.cores:
            if not 1 <= c <= 64:
                raise ValueError(f"core count must be 1..64, got {c}")
        if not self.seeds:
            raise ValueError("seeds must not be empty")
        if self.utilization_target is not None and self.utilization_target <=0:
            raise ValueError("utilization_target must be positive")
        if self.total_runs() > 10000:
            raise ValueError("matrix too large (>10000 runs)")

    def effective_profiles(self) -> List[str]:
        if self.profiles == ["all"]:
            return profile_ids()
        return self.profiles if self.profiles else ["balanced"]

    def effective_schedulers(self) -> List[str]:
        return self.schedulers if self.schedulers else DEFAULT_SCHEDULERS

    def effective_cores(self) -> List[int]:
        return self.cores if self.cores else DEFAULT_CORES

    def effective_seeds(self) -> List[int]:
        return self.seeds if self.seeds else [self.base_seed]

    def total_runs(self) -> int:
        return len(self.effective_profiles()) * len(self.effective_schedulers()) * len(self.effective_cores()) * len(self.effective_seeds()) * self.repetitions

    def canonical(self) -> str:
        return f"profiles={','.join(self.effective_profiles())}|schedulers={','.join(self.effective_schedulers())}|cores={','.join(map(str,self.effective_cores()))}|seeds={','.join(map(str,self.effective_seeds()))}|tasks={self.task_count}|reps={self.repetitions}|util={self.utilization_target}"
