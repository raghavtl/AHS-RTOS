"""Registered experiments and application-side measurement."""

import os
import tempfile
import time
from pathlib import Path


# These values describe the demo application contracts. They never come from trace inference.
PROFILES = {
    "cpu": {"priority": 1, "deadline_ms": 0, "period_ms": 0, "criticality": "unspecified"},
    "io": {"priority": 2, "deadline_ms": 0, "period_ms": 0, "criticality": "unspecified"},
    "mixed": {"priority": 3, "deadline_ms": 0, "period_ms": 0, "criticality": "unspecified"},
    "periodic": {"priority": 4, "deadline_ms": 160, "period_ms": 200, "criticality": "unspecified"},
    "soft": {"priority": 5, "deadline_ms": 100, "period_ms": 160, "criticality": "soft"},
    "hard": {"priority": 6, "deadline_ms": 60, "period_ms": 120, "criticality": "hard"},
}


def optional_counter(path, index):
    try:
        return int(Path(path).read_text(encoding="ascii").split()[index])
    except (OSError, ValueError, IndexError):
        return None


def io_counters():
    try:
        values = Path("/proc/thread-self/io").read_text(encoding="ascii").splitlines()
        return {key: int(value) for key, value in (line.split(":", 1) for line in values)}
    except (OSError, ValueError):
        return None


class Measurements:
    def __init__(self):
        self.stages = []
        self.has_schedstats = optional_counter("/proc/sys/kernel/sched_schedstats", 0) == 1

    def stage(self, name, kind, action):
        wait_before = self.runnable_wait()
        io_before = io_counters() if kind == "IO" else None
        wall_start = time.monotonic_ns()
        cpu_start = time.thread_time_ns()
        transferred = action()
        cpu_end = time.thread_time_ns()
        wall_end = time.monotonic_ns()
        wait_after = self.runnable_wait()
        io_after = io_counters() if kind == "IO" else None
        self.stages.append({
            "name": name, "kind": kind, "start_ns": wall_start, "end_ns": wall_end,
            "thread_cpu_ns": cpu_end - cpu_start,
            "runnable_wait_ns": (wait_after - wait_before
                                 if wait_after is not None and wait_before is not None
                                 and wait_after >= wait_before else None),
            "transferred_bytes": transferred if kind == "IO" else None,
            "proc_io_delta": ({k: io_after[k] - io_before[k] for k in io_after.keys() & io_before.keys()}
                              if io_before is not None and io_after is not None else None),
        })

    def runnable_wait(self):
        return optional_counter("/proc/thread-self/schedstat", 1) if self.has_schedstats else None


def cpu_work(milliseconds):
    stop = time.thread_time_ns() + milliseconds * 1_000_000
    value = 17
    while time.thread_time_ns() < stop:
        for _ in range(2048):
            value = (value * 1664525 + 1013904223) & 0xFFFFFFFF
    return value


def io_work(measure, data_dir, blocks):
    # Fresh temporary file, explicit OS writes plus a durable-sync request.
    # A read can hit the page cache, which is visible in the raw byte counters.
    buffer = bytes(range(256)) * 256
    with tempfile.TemporaryFile(dir=data_dir) as handle:
        fd = handle.fileno()

        def write_blocks():
            total = 0
            for _ in range(blocks):
                remaining = memoryview(buffer)
                while remaining:
                    count = os.write(fd, remaining)
                    if count <= 0:
                        raise OSError("write made no progress")
                    remaining = remaining[count:]
                    total += count
                os.fsync(fd)
            if total != blocks * len(buffer):
                raise OSError("short workload write")
            return total

        def read_blocks():
            os.lseek(fd, 0, os.SEEK_SET)
            total = 0
            while chunk := os.read(fd, len(buffer)):
                total += len(chunk)
            if total != blocks * len(buffer):
                raise OSError("short workload read")
            return total

        measure.stage("write and fsync", "IO", write_blocks)
        measure.stage("read file", "IO", read_blocks)


def execute(profile, data_dir):
    import resource

    measured = Measurements()
    start = time.monotonic_ns()
    cpu_start = time.process_time_ns()
    if profile == "io":
        io_work(measured, data_dir, 48)
    elif profile in {"mixed", "soft"}:
        cpu_ms = 100 if profile == "mixed" else 8
        measured.stage("CPU before I/O", "CPU", lambda: cpu_work(cpu_ms))
        io_work(measured, data_dir, 12)
        measured.stage("CPU after I/O", "CPU", lambda: cpu_work(cpu_ms))
    else:
        duration = {"cpu": 55, "periodic": 12, "hard": 8}[profile]
        measured.stage("CPU work", "CPU", lambda: cpu_work(duration))
    cpu_end = time.process_time_ns()
    return {
        "start_ns": start, "completion_ns": time.monotonic_ns(),
        "process_cpu_ns": cpu_end - cpu_start, "stages": measured.stages,
        "peak_rss_kib": resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
    }
