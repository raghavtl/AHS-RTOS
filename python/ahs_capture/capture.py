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
IO_COUNTERS = ("rchar", "wchar", "syscr", "syscw", "read_bytes", "write_bytes", "cancelled_write_bytes")


class CaptureError(ValueError):
    """An invalid capture operation or measurement."""


def atomic_json(path, record, *, create_only=False):
    out = tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent, delete=False)
    temporary = Path(out.name)
    try:
        with out:
            json.dump(record, out, indent=2, allow_nan=False)
            out.write("\n")
            out.flush()
            os.fsync(out.fileno())
        if create_only:
            os.link(temporary, path)
        else:
            temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def integer(record, name, low=0, high=2**63-1):
    value = record.get(name)
    if type(value) is not int or not low <= value <= high:
        raise CaptureError(f"Invalid {name}")
    return value


def application_id(value):
    if not isinstance(value, str) or not re.fullmatch(r"[a-z0-9][a-z0-9_-]{0,39}", value):
        raise CaptureError("Application ID must contain 1–40 lower-case letters, digits, hyphens or underscores")
    return value


def process_stat(pid):
    try:
        return Path(f"/proc/{pid}/stat").read_bytes().rsplit(b")", 1)[1].split()
    except (OSError, IndexError):
        return []


def validate_measurement(record, release, now):
    start = integer(record, "start_ns", release, now)
    end = integer(record, "completion_ns", start + 1, now)
    integer(record, "process_cpu_ns", 0, LEASE_NS)
    if record.get("peak_rss_kib") is not None:
        integer(record, "peak_rss_kib")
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


def command_registration(record):
    config = record.get("configuration")
    application = record.get("application")
    if not isinstance(config, dict) or not isinstance(application, dict):
        raise CaptureError("Register the application and its timing configuration")
    values = {key: integer(config, key, high=2**31 - 1)
              for key in ("priority", "deadline_ms", "period_ms")}
    criticality = config.get("criticality")
    if criticality not in ("unspecified", "soft", "hard"):
        raise CaptureError("Invalid criticality")
    if criticality != "unspecified" and not values["deadline_ms"]:
        raise CaptureError("Hard and soft criticality require a positive deadline")
    labels = {}
    for key in ("name", "program"):
        value = application.get(key)
        if not isinstance(value, str) or not value.strip() or len(value) > 100 or not value.isprintable():
            raise CaptureError(f"Invalid application {key}")
        labels[key] = value
    if "id" in application:
        labels["id"] = application_id(application["id"])
    return {**values, "criticality": criticality}, labels


def validate_command_measurement(record, release, now):
    integer(record, "start_ns", release, release)
    integer(record, "completion_ns", release + 1, now)
    total = integer(record, "user_cpu_ns") + integer(record, "system_cpu_ns")
    baseline = integer(record, "pre_release_cpu_ns")
    cpu = integer(record, "process_cpu_ns")
    if cpu != max(0, total - baseline):
        raise CaptureError("Reported CPU service does not match the process counters")
    wait = record.get("block_io_wait_ns")
    if wait is not None:
        integer(record, "block_io_wait_ns")
    for key in ("runnable_wait_ns", "voluntary_context_switches", "involuntary_context_switches", "peak_rss_kib"):
        if record.get(key) is not None:
            integer(record, key)
    io = record.get("io_counters")
    if io is not None:
        if not isinstance(io, dict) or io.keys() != set(IO_COUNTERS):
            raise CaptureError("Invalid process I/O counters")
        for name in IO_COUNTERS:
            integer(io, name, low=-(2**63) if name == "cancelled_write_bytes" else 0)
    code = integer(record, "exit_status", -64, 255)
    if code:
        return f"Application exited with status {code}"
    if not cpu and not wait:
        return "No measurable CPU service or block I/O wait"
    return None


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
        is_command = job.get("profile") == "command"
        if is_command:
            stage_cpu = measurement["process_cpu_ns"]
            wait = measurement.get("block_io_wait_ns")
            detail = [
                {"type": kind, "source_ns": ns,
                 "operations": [{"operation": source, "source_ns": ns}]}
                for kind, ns, source in (
                    ("CPU", stage_cpu, "wait4 CPU service since release"),
                    ("IO", wait, "kernel synchronous block I/O delay"),
                ) if ns
            ]
        for stage in (() if is_command else measurement["stages"]):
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
        if is_command:
            elapsed = conversions[-1]["observed_elapsed_ns"]
            conversions[-1].update(
                measurement_model="command_aggregate", block_io_wait_ns=wait,
                observed_average_cpu_percent=100 * stage_cpu / elapsed,
            )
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
    if any(job.get("profile") == "command" for job in finished):
        export["rules"]["command_aggregate"] = (
            "Aggregate CPU service since release followed by kernel synchronous block I/O delay if measured. "
            "This order is a modelling convention. File and storage counters record activity without timing. "
            "Unavailable block I/O delay and other off-CPU time are excluded."
        )
    return export


class CaptureStore:
    def __init__(self, directory):
        self.directory = Path(directory)
        self.directory.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.path = self.directory / "capture.json"
        self.lock = threading.Lock()
        # Only the local worker user can authenticate job measurements.
        self.token = secrets.token_urlsafe(32)
        with tempfile.NamedTemporaryFile(mode="w", encoding="ascii", dir=self.directory, delete=False) as file:
            temporary = Path(file.name)
            file.write(self.token + "\n")
        try:
            temporary.replace(self.directory / "worker-token")
        finally:
            temporary.unlink(missing_ok=True)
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
        if type(profile) is not str or (profile != "command" and profile not in PROFILES):
            raise CaptureError("The worker must use a registered workload profile")
        if state["state"] != "capturing":
            raise CaptureError("Start capture before launching registered workloads")
        expected_capture = body.get("expected_capture_id")
        if (profile == "command" or expected_capture is not None) and expected_capture != state["capture_id"]:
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
        config, application = command_registration(body) if profile == "command" else (PROFILES[profile], None)
        job = {"id": len(state["jobs"]) + 1, "profile": profile, "configuration": config,
               "launch_ns": launch, "registered_ns": now, "pid": integer(body, "pid", 1),
               "io_trace": trace or None, "cpu_trace": cpu_trace or None,
               "status": "running", "lease": secrets.token_urlsafe(24)}
        if application is not None:
            job["application"] = application
        if body.get("pid_start_ticks") is not None:
            job["pid_start_ticks"] = integer(body, "pid_start_ticks")
        if "invocation" in body:
            invocation = body["invocation"]
            if not isinstance(invocation, str) or not re.fullmatch(r"[0-9a-f]{32}", invocation):
                raise CaptureError("Invalid application invocation")
            count = integer(body, "release_count", 1, 20)
            index = integer(body, "release_index", 1, count)
            if any(entry.get("invocation") == invocation and entry.get("release_index") == index
                   for entry in state["jobs"]):
                raise CaptureError("Application release is already registered")
            scheduled = body.get("scheduled_ns")
            if scheduled is not None:
                scheduled = integer(body, "scheduled_ns", state["opened_ns"], now)
            job.update(invocation=invocation, release_index=index, release_count=count, scheduled_ns=scheduled)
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
        if "error" in body and body.get("measurements") is None:
            job.update(status="failed", error=str(body["error"])[:200])
        else:
            result = body.get("measurements")
            if not isinstance(result, dict):
                raise CaptureError("Measurements are required")
            release = integer(body, "release_ns", job["registered_ns"], now)
            failure = None
            if job["profile"] == "command":
                failure = validate_command_measurement(result, release, now)
            else:
                validate_measurement(result, release, now)
            if "error" in body:
                failure = str(body["error"])[:200] or failure
            job.update(status="failed" if failure else "completed", release_ns=release, measurements=result)
            if failure:
                job["error"] = failure
        atomic_json(self.path, state)
        self.expire(state, now)
        return {"id": job["id"], "status": job["status"]}

    @staticmethod
    def public(state):
        visible = copy.deepcopy(state)
        for job in visible["jobs"]:
            job.pop("lease", None)
        return visible
