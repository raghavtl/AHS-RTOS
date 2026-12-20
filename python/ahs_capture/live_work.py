"""Bounded cooperative applications. Only operation names cross the dashboard API."""

import gzip
import hashlib
import ctypes
import os
import resource
import signal
import time
from pathlib import Path

from .workloads import Measurements, io_counters

OPERATIONS = ("compute", "read", "write", "copy", "parse", "compress", "hash", "mixed")
BLOCK = b"17,39,42,61\n" * 2048


def prepare(directory):
    directory.mkdir(mode=0o700)
    (directory / "input.csv").write_bytes(BLOCK)


def checkpoint(root, operation, step):
    measured = Measurements()
    before = io_counters()
    start, cpu_start = time.monotonic_ns(), time.process_time_ns()
    data, value = BLOCK, None

    def read():
        nonlocal data, value
        data = (root / "input.csv").read_bytes()
        value = len(data)
        return len(data)

    def write():
        with (root / "output.bin").open("ab") as output:
            size = output.write(data)
            output.flush()
            os.fsync(output.fileno())
        return size

    def compute():
        nonlocal value
        value = sum((i + step) ** 2 for i in range(36_000))

    def parse():
        nonlocal value
        value = sum(int(number) for line in data.splitlines() for number in line.split(b","))

    def digest():
        nonlocal value
        value = hashlib.sha256(data).hexdigest()

    def compress():
        nonlocal data, value
        data = gzip.compress(data, mtime=0)
        value = len(data)

    if operation in {"read", "copy", "parse", "compress", "hash", "mixed"}:
        measured.stage("read local input", "IO", read)
    if operation == "compute":
        measured.stage("sum of squares", "CPU", compute)
    if operation in {"parse", "mixed"}:
        measured.stage("parse CSV", "CPU", parse)
    if operation == "hash":
        measured.stage("hash file bytes", "CPU", digest)
    if operation == "compress":
        measured.stage("compress file bytes", "CPU", compress)
    if operation in {"write", "copy", "compress", "mixed"}:
        measured.stage("write and synchronize", "IO", write)
    cpu_used, completion = time.process_time_ns() - cpu_start, time.monotonic_ns()
    after = io_counters()
    return {
        "start_ns": start, "completion_ns": completion, "process_cpu_ns": cpu_used,
        "stages": measured.stages, "value": value,
        "io_counters": ({key: after[key] - before[key] for key in after.keys() & before.keys()}
                        if before is not None and after is not None else None),
        "worker_pid": os.getpid(),
        "worker_peak_rss_kib": resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
    }


def worker(connection, owner):
    """Process boundary for CPU parallelism and bounded cooperative shutdown."""
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.prctl(1, signal.SIGKILL, 0, 0, 0) != 0 or os.getppid() != owner:
        return
    resource.setrlimit(resource.RLIMIT_CPU, (45, 46))
    resource.setrlimit(resource.RLIMIT_FSIZE, (8 << 20, 8 << 20))
    resource.setrlimit(resource.RLIMIT_AS, (256 << 20, 256 << 20))
    connection.send(os.getpid())
    try:
        while (work := connection.recv()) is not None:
            directory, operation, step = work
            try:
                result = checkpoint(Path(directory), operation, step)
            except (OSError, ValueError) as error:
                result = {"error": str(error)}
            connection.send(result)
    except (EOFError, BrokenPipeError):
        return
    finally:
        connection.close()
