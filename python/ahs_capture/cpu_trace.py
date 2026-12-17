"""Optional task-scoped Linux context-switch measurements."""

import os
import re
import shutil
import subprocess
import sys
import uuid

from .capture import CaptureError, atomic_json


def switch_intervals(output):
    switches = []
    intervals = []
    started = None
    unmatched = 0
    for line in output.splitlines():
        match = re.search(r"\s(\d+)\s+\[(-?\d+)\]\s+(\d+)\.(\d{9}):\s+"
                          r"PERF_RECORD_SWITCH\s+(IN|OUT)\b", line)
        if not match:
            continue
        pid, cpu, sec, nsec = map(int, match.groups()[:4])
        stamp = sec * 1_000_000_000 + nsec
        direction = match[5]
        if switches and (pid != switches[0]["pid"] or stamp < switches[-1]["time_ns"]):
            raise CaptureError("The CPU trace contains multiple tasks or out-of-order timestamps")
        sample = dict(pid=pid, cpu=cpu if cpu >= 0 else None, time_ns=stamp, direction=direction)
        switches.append(sample)
        if direction == "IN":
            unmatched += started is not None
            started = sample
        elif started is None:
            unmatched += 1
        else:
            intervals.append(dict(start_ns=started["time_ns"], end_ns=stamp, cpu=started["cpu"]))
            started = None
    if not switches or "PERF_RECORD_LOST" in output:
        raise CaptureError("No complete switch stream was recorded by perf")
    return dict(pid=switches[0]["pid"], clock="CLOCK_MONOTONIC", switches=switches,
                intervals=intervals, unmatched_switches=unmatched + (started is not None))


def trace_cpu(args):
    perf = shutil.which(os.environ.get("AHS_CAPTURE_PERF", "perf"))
    if perf is None:
        raise CaptureError("Optional CPU residency tracing requires Linux perf")
    if not (args.data_dir / "worker-token").is_file():
        raise CaptureError("Start the capture gateway before launching traced workloads")
    stem = f"cpu-{uuid.uuid4().hex}"
    data = args.data_dir / f"{stem}.perf.data"
    sidecar = args.data_dir / f"{stem}.json"
    descriptor = os.open(data, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    os.close(descriptor)
    environment = {**os.environ, "LC_ALL": "C", "AHS_CAPTURE_CPU_TRACE": sidecar.name}
    code = subprocess.run([
        perf, "record", "--no-buildid", "--no-inherit", "--switch-events", "--sample-cpu",
        "--clockid", "mono", "-e", "dummy:u", "-o", str(data), "--",
        sys.executable, "-m", "ahs_capture", "run", args.profile,
        "--port", str(args.port), "--data-dir", str(args.data_dir), "--releases", str(args.releases),
    ], env=environment).returncode
    try:
        if code:
            raise CaptureError(f"perf or the workload exited with status {code}")
        output = subprocess.check_output([
            perf, "script", "--show-switch-events", "--show-lost-events", "--ns", "-i", str(data),
        ], env=environment, text=True)
        atomic_json(sidecar, dict(status="recorded", **switch_intervals(output)))
    except (CaptureError, subprocess.CalledProcessError) as error:
        atomic_json(sidecar, dict(status="unavailable", reason=str(error)))
        raise CaptureError(f"CPU tracing unavailable. See {sidecar}: {error}") from error
    print(f"CPU switch trace: {sidecar}", flush=True)
    return 0
