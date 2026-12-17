"""Capture sessions, validated measurements, and deterministic task conversion."""

import copy
import json
import os
import re
import secrets
import tempfile
import threading
import time
from pathlib import Path

from .workloads import PROFILES

MAX_JOBS = 128
LEASE_NS = 120_000_000_000
MODEL_VERSION = 1


class CaptureError(ValueError):
    """An invalid capture operation or measurement."""


def atomic_json(path, record):
    out = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False)
    temporary = Path(out.name)
    try:
        with out:
            json.dump(record, out, indent=2, allow_nan=False)
            out.write("\n")
            out.flush()
            os.fsync(out.fileno())
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def integer(record, name, low=0, high=2**63-1):
    value = record.get(name)
    if type(value) is not int or not low <= value <= high:
        raise CaptureError(f"Invalid {name}")
    return value


def validate_measurement(record, release, now):
    start = integer(record, "start_ns", release, now)
    end = integer(record, "completion_ns", start + 1, now)
    integer(record, "process_cpu_ns", 0, LEASE_NS)
    stages = record.get("stages")
    if not isinstance(stages, list) or not 1 <= len(stages) <= 32:
        raise CaptureError("An execution requires 1 to 32 measurements")
    previous = start
    for stage in stages:
        if not isinstance(stage, dict) or stage.get("kind") not in ("CPU", "IO"):
            raise CaptureError("Invalid measurement stage")
        if not isinstance(stage.get("name"), str) or not 1 <= len(stage["name"]) <= 100:
            raise CaptureError("A measurement stage must name its operation")
        first = integer(stage, "start_ns", previous, end)
        last = integer(stage, "end_ns", first + 1, end)
        integer(stage, "thread_cpu_ns", 0, LEASE_NS)
        if stage.get("runnable_wait_ns") is not None:
            integer(stage, "runnable_wait_ns")
        if stage["kind"] == "IO":
            integer(stage, "transferred_bytes", 1)
        previous = last


def convert(snapshot, tick_us):
    if type(tick_us) is not int or not 1 <= tick_us <= 100_000:
        raise CaptureError("Tick duration must be an integer from 1 to 100000 microseconds")
    tick_ns = tick_us * 1_000
    finished = [job for job in snapshot["jobs"] if job["status"] == "completed"]
    if not finished:
        raise CaptureError("There are no completed registered jobs to import")
    tasks, conversions = [], []
    for job in sorted(finished, key=lambda row: (row["release_ns"], row["id"])):
        phases, detail = [], []
        measurement = job["measurements"]
        stage_cpu = 0
        thread_over_wall = 0
        for stage in measurement["stages"]:
            span = stage["end_ns"] - stage["start_ns"]
            cpu = stage["thread_cpu_ns"]
            stage_cpu += cpu
            thread_over_wall += max(0, cpu - span)
            amounts = [("CPU", cpu)]
            if stage["kind"] == "IO":
                # Off-CPU time is considered only inside a verified synchronous I/O operation.
                # Samples of runnable wait bracket the stage and can include timing skew.
                wait = stage.get("runnable_wait_ns")
                amounts.append(("IO", max(0, span - cpu - (wait or 0))))
            for kind, ns in amounts:
                if ns == 0:
                    continue
                if not detail or detail[-1]["type"] != kind:
                    detail.append({"type": kind, "source_ns": 0, "operations": []})
                detail[-1]["source_ns"] += ns
                detail[-1]["operations"].append({
                    "operation": stage["name"], "source_ns": ns,
                    "runnable_wait_available": stage.get("runnable_wait_ns") is not None,
                })
        for phase in detail:
            duration = (phase["source_ns"] + tick_ns - 1) // tick_ns
            phase.update(ticks=duration, rounding_ns=duration * tick_ns - phase["source_ns"])
            phases.append({"type": phase["type"], "duration": duration})
        if not phases:
            raise CaptureError(f"Job {job['id']} has no quantifiable phases")
        config = job["configuration"]
        deadline = config["deadline_ms"] * 1_000_000 // tick_ns
        period = config["period_ms"] * 1_000_000 // tick_ns
        if (config["deadline_ms"] and not deadline) or (config["period_ms"] and not period):
            raise CaptureError("Tick duration is too coarse for a configured deadline or period")
        arrival_ns = job["release_ns"] - snapshot["opened_ns"]
        arrival = arrival_ns // tick_ns
        if arrival + sum(phase["duration"] for phase in phases) + deadline + period > 2**31 - 1:
            raise CaptureError("The converted timeline exceeds the engine's integer range")
        tasks.append({
            "id": job["id"], "arrival": arrival, "deadline": deadline, "period": period,
            "priority": config["priority"], "criticality": config["criticality"],
            "wcet": 0, "phases": phases,
        })
        conversions.append({
            "task_id": job["id"], "arrival_ns": arrival_ns,
            "unmodeled_process_cpu_ns": max(0, measurement["process_cpu_ns"] - stage_cpu),
            "clock_discrepancy_ns": {
                "thread_cpu_over_stage_wall": thread_over_wall,
                "stages_cpu_over_process_cpu": max(0, stage_cpu - measurement["process_cpu_ns"]),
                "process_cpu_over_execution_wall": max(
                    0, measurement["process_cpu_ns"] -
                    (measurement["completion_ns"] - measurement["start_ns"])),
            },
            "observed_elapsed_ns": measurement["completion_ns"] - job["release_ns"],
            "observed_deadline_met": (
                measurement["completion_ns"] - job["release_ns"] <= config["deadline_ms"] * 1_000_000
                if deadline else None
            ),
            "arrival_rounding_ns": arrival * tick_ns - arrival_ns,
            "deadline_rounding_ns": deadline * tick_ns - config["deadline_ms"] * 1_000_000,
            "period_rounding_ns": period * tick_ns - config["period_ms"] * 1_000_000,
            "phases": detail,
        })
    export = {
        "version": MODEL_VERSION, "capture_id": snapshot["capture_id"],
        "tick_ns": tick_ns, "tasks": tasks, "conversion": conversions,
        "original": snapshot,
        "rules": {
            "arrival": "floor relative to capture start",
            "deadline_and_period": "floor configured duration to ticks",
            "positive_phases": "combine adjacent amounts of the same type, then ceil each positive phase to ticks",
            "io": "off-CPU estimate inside a successful instrumented synchronous file operation, "
                  "minus observed runnable wait when available; may include other OS delay",
            "cpu_clocks": "preserve observed CPU and monotonic clocks and report disagreement; "
                          "a nonpositive wall-minus-CPU remainder contributes no I/O wait",
            "phase_order": "stage order, with measured CPU before estimated wait within a file stage",
            "unavailable": "unattributed gaps and traces outside registered stages are excluded",
            "analytical_budget": "observed CPU phases with no declared WCET; no hard-real-time guarantee",
            "release_model": "one simulated release per observed job, even in periodic captures",
        },
    }
    return export


class CaptureStore:
    def __init__(self, directory):
        self.directory = Path(directory)
        self.directory.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.path = self.directory / "capture.json"
        self.lock = threading.Lock()
        # Only the local worker user can authenticate job measurements.
        descriptor = os.open(self.directory / "worker-token", os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600)
        self.token = secrets.token_urlsafe(32)
        with os.fdopen(descriptor, "w", encoding="ascii") as file:
            file.write(self.token + "\n")
        if self.path.exists():
            state = self.read()
            if state["state"] in {"capturing", "stopping"}:
                for job in state["jobs"]:
                    if job["status"] == "running":
                        job.update(status="failed", error="capture service restarted")
                state["state"] = "stopped"
                atomic_json(self.path, state)

    def read(self):
        if not self.path.exists():
            return {"state": "idle", "jobs": []}
        return json.loads(self.path.read_text(encoding="utf-8"))

    def expire(self, state, now):
        changed = False
        for job in state["jobs"]:
            if job["status"] == "running" and now - job["registered_ns"] > LEASE_NS:
                job.update(status="failed", error="registered worker did not finish before lease expiry")
                changed = True
        if state["state"] == "stopping" and not any(j["status"] == "running" for j in state["jobs"]):
            state["state"] = "stopped"
            changed = True
        if changed:
            atomic_json(self.path, state)

    def action(self, operation, body):
        with self.lock:
            state = self.read()
            now = time.monotonic_ns()
            self.expire(state, now)
            if operation == "status":
                return self.public(state)
            if operation == "start":
                if state["state"] in {"capturing", "stopping"}:
                    raise CaptureError("A capture is already active")
                state = {"state": "capturing", "capture_id": secrets.token_hex(12),
                         "opened_ns": now, "jobs": []}
            elif operation == "stop":
                if state["state"] != "capturing":
                    raise CaptureError("There is no active capture to stop")
                state["state"] = ("stopping" if any(j["status"] == "running" for j in state["jobs"])
                                  else "stopped")
                state["stop_requested_ns"] = now
            elif operation == "begin":
                return self.begin(state, body, now)
            elif operation == "finish":
                return self.finish(state, body, now)
            elif operation == "convert":
                if state["state"] != "stopped":
                    raise CaptureError("Stop capture and wait for registered jobs to finish before converting")
                export = convert(self.public(state), body.get("tick_us"))
                name = f"{state['capture_id']}-{export['tick_ns']}ns.json"
                path = self.directory / name
                if path.is_file():
                    export = json.loads(path.read_text(encoding="utf-8"))
                else:
                    atomic_json(path, export)
                return {**export, "artifact": name}
            else:
                raise CaptureError("Unknown capture action")
            atomic_json(self.path, state)
            return self.public(state)

    def begin(self, state, body, now):
        profile = body.get("profile")
        if type(profile) is not str or profile not in PROFILES:
            raise CaptureError("The worker must use a registered workload profile")
        if state["state"] != "capturing":
            raise CaptureError("Start capture before launching registered workloads")
        expected_capture = body.get("expected_capture_id")
        if expected_capture is not None and expected_capture != state["capture_id"]:
            raise CaptureError("The capture session changed before this workload could register")
        if len(state["jobs"]) >= MAX_JOBS:
            raise CaptureError(f"Capture is limited to {MAX_JOBS} jobs")
        launch = integer(body, "launch_ns", state["opened_ns"], now)
        trace = body.get("io_trace", "")
        if type(trace) is not str or (trace and not re.fullmatch(r"io-[0-9a-f]{32}\.log", trace)):
            raise CaptureError("Invalid syscall trace reference")
        cpu_trace = body.get("cpu_trace", "")
        if type(cpu_trace) is not str or (cpu_trace and not re.fullmatch(r"cpu-[0-9a-f]{32}\.json", cpu_trace)):
            raise CaptureError("Invalid CPU trace reference")
        job = {"id": len(state["jobs"]) + 1, "profile": profile, "configuration": PROFILES[profile],
               "launch_ns": launch, "registered_ns": now, "pid": integer(body, "pid", 1),
               "io_trace": trace or None, "cpu_trace": cpu_trace or None,
               "status": "running", "lease": secrets.token_urlsafe(24)}
        state["jobs"].append(job)
        atomic_json(self.path, state)
        return {"capture_id": state["capture_id"], "id": job["id"], "lease": job["lease"]}

    def finish(self, state, body, now):
        if state.get("capture_id") != body.get("capture_id"):
            raise CaptureError("The capture session changed")
        index = integer(body, "id", 1, len(state["jobs"])) - 1
        job = state["jobs"][index]
        lease = body.get("lease")
        if type(lease) is not str or not lease.isascii() or not secrets.compare_digest(lease, job["lease"]):
            raise CaptureError("The job lease is invalid")
        if job["status"] != "running":
            raise CaptureError("The job has already ended")
        if "error" in body:
            job.update(status="failed", error=str(body["error"])[:200])
        else:
            result = body.get("measurements")
            if not isinstance(result, dict):
                raise CaptureError("Measurements are required")
            release = integer(body, "release_ns", job["registered_ns"], now)
            validate_measurement(result, release, now)
            job.update(status="completed", release_ns=release, measurements=result)
        atomic_json(self.path, state)
        self.expire(state, now)
        return {"id": job["id"], "status": job["status"]}

    @staticmethod
    def public(state):
        visible = copy.deepcopy(state)
        for job in visible["jobs"]:
            job.pop("lease", None)
        return visible
