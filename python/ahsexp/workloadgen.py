"""
Deterministic workload generation for AHS-RTOS.

Generates workload files in the exact format accepted by the C++
WorkloadParser (TASK headers, key=value fields, phases=CPU:8,IO:4,...).
The same seed always produces byte-identical files, and requested values
are recorded separately from the actual generated values so that analysis
never confuses requested parameters with measured results.
"""

from __future__ import annotations

import os
import random
from dataclasses import dataclass, field
from typing import List, Optional, Tuple

Phase = Tuple[str, int]  # ("CPU" | "IO", duration)

_PERIOD_POOL = (10, 15, 20, 25, 30, 40, 50)


@dataclass
class TaskSpec:
    """One generated task, mirroring the C++ Task model."""

    id: int
    arrival: int
    priority: int
    deadline: int
    period: int
    wcet: int
    phases: List[Phase] = field(default_factory=list)

    @property
    def cpu_demand(self) -> int:
        return sum(duration for kind, duration in self.phases
                   if kind == "CPU")

    @property
    def io_demand(self) -> int:
        return sum(duration for kind, duration in self.phases
                   if kind == "IO")

    def utilization(self) -> float:
        return self.cpu_demand / float(self.period) if self.period > 0 else 0.0


@dataclass
class GenConfig:
    """Requested workload parameters (recorded separately from the result)."""

    task_count: int = 5
    total_cpu: int = 60
    io_fraction: float = 0.0        # share of total work spent in I/O
    real_time: bool = False         # periodic tasks with deadlines
    utilization: float = 0.6        # requested U = sum(C/T) when real_time
    staggered: bool = False         # non-zero arrival offsets
    seed: int = 42


def _round_fair(value: float, rng: random.Random) -> int:
    """Randomized rounding keeps aggregate sums stable and deterministic."""
    whole = int(value)
    return whole + (1 if rng.random() < value - whole else 0)


def generate(cfg: GenConfig) -> List[TaskSpec]:
    """Deterministically build a workload for the given configuration."""
    if cfg.task_count <= 0:
        raise ValueError("task_count must be positive")
    if cfg.total_cpu <= 0:
        raise ValueError("total_cpu must be positive")
    if not 0.0 <= cfg.io_fraction < 1.0:
        raise ValueError("io_fraction must be in [0, 1)")
    if not 0.0 < cfg.utilization:
        raise ValueError("utilization must be positive")
    rng = random.Random(cfg.seed)

    tasks: List[TaskSpec] = []
    if cfg.real_time:
        tasks = _generate_real_time(cfg, rng)
    else:
        tasks = _generate_general(cfg, rng)
    return tasks


def _generate_general(cfg: GenConfig, rng: random.Random) -> List[TaskSpec]:
    """Non-real-time tasks: CPU/IO phase structure, no period semantics."""
    total_io = _round_fair(cfg.total_cpu * cfg.io_fraction / (1.0 - cfg.io_fraction),
                           rng)
    weights = [rng.uniform(0.5, 1.5) for _ in range(cfg.task_count)]
    weight_sum = sum(weights)
    cpu_so_far = 0
    io_so_far = 0
    tasks: List[TaskSpec] = []
    for index in range(cfg.task_count):
        task_id = index + 1
        cpu_work = _round_fair(cfg.total_cpu * weights[index] / weight_sum, rng)
        io_work = _round_fair(total_io * weights[index] / weight_sum, rng)
        if index == cfg.task_count - 1:
            cpu_work = max(1, cfg.total_cpu - cpu_so_far)
            io_work = max(0, total_io - io_so_far)
        cpu_so_far += cpu_work
        io_so_far += io_work
        tasks.append(_build_task(task_id, cpu_work, io_work, rng,
                                 staggered=cfg.staggered))
    return tasks


def _generate_real_time(cfg: GenConfig, rng: random.Random) -> List[TaskSpec]:
    """Periodic real-time tasks summing to the requested utilization.

    Per-task utilization u_i is drawn deterministically and normalized so
    that sum(u_i) == utilization (the REQUESTED value); the ACTUAL
    utilization of the generated file is reported separately by
    summarize() because integer rounding moves it slightly.
    """
    u_weights = [rng.uniform(0.5, 1.5) for _ in range(cfg.task_count)]
    u_sum = sum(u_weights)
    tasks: List[TaskSpec] = []
    for index in range(cfg.task_count):
        task_id = index + 1
        target_u = cfg.utilization * u_weights[index] / u_sum
        period = _PERIOD_POOL[rng.randrange(len(_PERIOD_POOL))]
        wcet = max(1, int(round(target_u * period)))
        cpu_work = wcet
        io_work = _round_fair(
            cpu_work * cfg.io_fraction / (1.0 - cfg.io_fraction), rng)
        deadline = period
        priority = rng.randrange(1, 11)
        arrival = 0
        if cfg.staggered:
            arrival = rng.randrange(0, max(1, period // 4))
        tasks.append(_build_task(task_id, cpu_work, io_work, rng,
                                 staggered=False, forced=dict(
                                     deadline=deadline, period=period,
                                     priority=priority, arrival=arrival)))
    return tasks


def _build_task(task_id: int, cpu_work: int, io_work: int,
                rng: random.Random, staggered: bool,
                forced: Optional[dict] = None) -> TaskSpec:
    """Assemble one task with a CPU/IO alternating phase structure."""
    forced = forced or {}
    deadline = forced.get("deadline", max(1, cpu_work * 2))
    period = forced.get("period", deadline)
    priority = forced.get("priority", rng.randrange(1, 11))
    arrival = forced.get("arrival", 0)
    if staggered and arrival == 0:
        arrival = rng.randrange(0, max(1, period // 4))

    # Split CPU work into 1-3 CPU phases and I/O work into 1-2 IO phases,
    # alternating CPU, IO, CPU, IO, ending with CPU when I/O exists.
    cpu_splits = rng.randrange(1, 4)
    io_splits = 0
    if io_work > 0:
        io_splits = rng.randrange(1, 3)
    cpu_parts = _split(cpu_work, cpu_splits, rng)
    io_parts = _split(io_work, io_splits, rng) if io_work > 0 else []
    phases: List[Phase] = []
    cpu_index = 0
    io_index = 0
    phases.append(("CPU", cpu_parts[cpu_index]))
    cpu_index += 1
    if io_parts:
        phases.append(("IO", io_parts[io_index]))
        io_index += 1
    while cpu_index < len(cpu_parts) or io_index < len(io_parts):
        if cpu_index < len(cpu_parts):
            phases.append(("CPU", cpu_parts[cpu_index]))
            cpu_index += 1
        if io_index < len(io_parts):
            phases.append(("IO", io_parts[io_index]))
            io_index += 1
    return TaskSpec(id=task_id, arrival=arrival, priority=priority,
                    deadline=deadline, period=period, wcet=cpu_work,
                    phases=phases)


def _split(total: int, parts: int, rng: random.Random) -> List[int]:
    """Split `total` into `parts` positive integers that sum to `total`."""
    if total <= 0:
        return [1]
    parts = max(1, min(parts, total))
    if parts == 1:
        return [total]
    boundaries = sorted(rng.sample(range(1, total), parts - 1))
    result = []
    previous = 0
    for boundary in boundaries:
        result.append(boundary - previous)
        previous = boundary
    result.append(total - previous)
    return result


def to_file_text(tasks: List[TaskSpec]) -> str:
    """Render tasks in the exact WorkloadParser file format."""
    blocks = []
    for task in tasks:
        if not task.phases:
            raise ValueError("task %d has no phases" % task.id)
        lines = [
            "TASK %d" % task.id,
            "arrival=%d" % task.arrival,
            "priority=%d" % task.priority,
            "deadline=%d" % task.deadline,
            "period=%d" % task.period,
            "wcet=%d" % task.wcet,
            "phases=" + ",".join("%s:%d" % phase for phase in task.phases),
        ]
        blocks.append("\n".join(lines))
    return "\n\n".join(blocks) + "\n"


def write_file(tasks: List[TaskSpec], path: str) -> str:
    """Write the workload file; returns the path."""
    directory = os.path.dirname(os.path.abspath(path))
    os.makedirs(directory, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(to_file_text(tasks))
    return path


def summarize(tasks: List[TaskSpec]) -> dict:
    """ACTUAL parameters of the generated file (not the requested ones)."""
    total_cpu = sum(task.cpu_demand for task in tasks)
    total_io = sum(task.io_demand for task in tasks)
    utilization = sum(task.utilization() for task in tasks)
    return {
        "task_count": len(tasks),
        "total_cpu": total_cpu,
        "total_io": total_io,
        "cpu_io_ratio": (total_cpu / float(total_io))
            if total_io else None,
        "utilization": utilization,
        "ids": [task.id for task in tasks],
    }