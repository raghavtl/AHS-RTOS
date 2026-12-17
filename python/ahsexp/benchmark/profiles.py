"""Benchmark workload profiles (deterministic, research-grade)."""

from dataclasses import dataclass
from typing import Dict, List

@dataclass(frozen=True)
class Profile:
    id: str
    display: str
    description: str

ALL_PROFILES = [
    Profile("cpu-bound", "CPU-bound", "CPU-heavy tasks, no I/O, moderate utilization"),
    Profile("io-bound", "I/O-bound", "I/O-heavy tasks (~60% I/O share)"),
    Profile("balanced", "Balanced", "Balanced CPU/I/O mix (~30% I/O)"),
    Profile("deadline-sensitive", "Deadline-sensitive", "Tight deadlines, high utilization, short periods"),
    Profile("low-utilization", "Low utilization", "Real-time tasks U~0.25"),
    Profile("medium-utilization", "Medium utilization", "Real-time tasks U~0.60"),
    Profile("high-utilization", "High utilization", "Real-time tasks U~0.85"),
    Profile("overloaded", "Overloaded", "Over-utilized U~1.40 (unschedulable)"),
    Profile("staggered-arrival", "Staggered-arrival", "Non-zero arrival offsets"),
    Profile("bursty", "Bursty", "Clustered arrivals in bursts"),
    Profile("multicore-balanced", "Multicore-balanced", "Balanced load across cores"),
    Profile("multicore-imbalanced", "Multicore-imbalanced", "One heavy task, rest light"),
    Profile("mixed", "Mixed", "Mix of real-time and best-effort tasks"),
]

_ID_MAP: Dict[str, Profile] = {p.id: p for p in ALL_PROFILES}

def profile_ids() -> List[str]:
    return [p.id for p in ALL_PROFILES]

def get_profile(pid: str) -> Profile:
    if pid not in _ID_MAP:
        raise ValueError(f"unknown profile: {pid}")
    return _ID_MAP[pid]

def is_valid_profile(pid: str) -> bool:
    return pid in _ID_MAP

# Profile -> GeneratorConfig preset (mirrors C++ WorkloadGenerator::configForProfile)
PROFILE_PRESETS = {
    "cpu-bound": dict(total_cpu=80, io_fraction=0.0, real_time=False),
    "io-bound": dict(total_cpu=40, io_fraction=0.6, real_time=False),
    "balanced": dict(total_cpu=60, io_fraction=0.3, real_time=False),
    "deadline-sensitive": dict(total_cpu=50, io_fraction=0.1, real_time=True, utilization=0.8, deadline_sensitive=True),
    "low-utilization": dict(total_cpu=30, io_fraction=0.2, real_time=True, utilization=0.25),
    "medium-utilization": dict(io_fraction=0.2, real_time=True, utilization=0.6),
    "high-utilization": dict(io_fraction=0.2, real_time=True, utilization=0.85),
    "overloaded": dict(total_cpu=60, io_fraction=0.2, real_time=True, utilization=1.4),
    "staggered-arrival": dict(io_fraction=0.2, staggered=True, real_time=False),
    "bursty": dict(io_fraction=0.2, bursty=True, real_time=False),
    "multicore-balanced": dict(total_cpu=80, io_fraction=0.2, real_time=False),
    "multicore-imbalanced": dict(total_cpu=80, io_fraction=0.2, real_time=False, multicore_imbalanced=True),
    "mixed": dict(io_fraction=0.3, mixed=True, utilization=0.6),
}
