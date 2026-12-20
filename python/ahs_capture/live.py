"""Local application-level worker scheduling using the verified C++ policy API."""

import copy
import gzip
import hashlib
import http.client
import json
import multiprocessing
import os
import re
import secrets
import threading
import time
import zlib
from collections import deque
from multiprocessing.connection import wait
from pathlib import Path

from .capture import CaptureError, atomic_json, convert, integer
from .live_work import BLOCK, OPERATIONS, prepare, worker

TICK_NS = 1_000_000
MAX_JOBS = 24
POLICIES = ("fcfs", "sjf", "priority", "rr", "rr4", "dqrr", "rm", "edf", "gedf",
            "adaptive", "hybrid", "balanced-hybrid", "lowestid")
DEFAULT_JOBS = [
    {"operation": "compute", "steps": 10, "home_worker": 0},
    {"operation": "mixed", "steps": 6, "home_worker": 0},
    {"operation": "compress", "steps": 5, "home_worker": 0},
    {"operation": "parse", "steps": 5, "home_worker": 0, "period_ms": 150,
     "deadline_ms": 110, "releases": 2, "criticality": "soft"},
]


def api(port, path, body=None):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=4)
    try:
        connection.request("POST" if body is not None else "GET", path,
                           json.dumps(body) if body is not None else None,
                           {"Content-Type": "application/json"})
        response = connection.getresponse()
        result = json.load(response)
    except (OSError, ValueError, http.client.HTTPException) as error:
        raise CaptureError(f"C++ policy API unavailable: {error}") from error
    finally:
        connection.close()
    if response.status != 200:
        message = result.get("error", result)
        raise CaptureError(f"C++ policy API rejected {path}: {message}")
    return result


def normalise(value):
    mode = value.get("mode", "live")
    scheduler = value.get("scheduler", "auto")
    balance = value.get("balance", "both")
    if mode not in ("standard", "live") or scheduler not in ("auto", *POLICIES):
        raise CaptureError("Invalid execution mode or policy")
    if balance not in ("off", "migration", "stealing", "both"):
        raise CaptureError("Invalid queue-balancing mode")
    workers = integer({"workers": value.get("workers", 2)}, "workers", 1, 8)
    quantum = integer({"quantum": value.get("quantum", 2)}, "quantum", 1, 100)
    timeout = integer({"timeout": value.get("timeout", 20)}, "timeout", 1, 45)
    required = value.get("require_deadlines", False)
    if type(required) is not bool:
        raise CaptureError("require_deadlines must be a boolean")
    if required and mode == "standard":
        raise CaptureError("The predicted deadline filter requires cooperative scheduling")
    rows = value.get("jobs", DEFAULT_JOBS)
    if not isinstance(rows, list) or not 1 <= len(rows) <= MAX_JOBS:
        raise CaptureError("Supply between 1 and 24 job definitions")
    jobs = []
    for index, row in enumerate(rows):
        if not isinstance(row, dict) or row.get("operation") not in OPERATIONS:
            raise CaptureError("Unknown cooperative application")
        timing = {}
        for key, default, low, high in (
            ("steps", 5, 1, 16), ("priority", 0, 0, 10000), ("deadline_ms", 0, 0, 30000),
            ("period_ms", 0, 0, 5000), ("offset_ms", 0, 0, 5000),
            ("home_worker", index % workers, 0, workers - 1), ("releases", 1, 1, 8),
        ):
            timing[key] = integer({key: row.get(key, default)}, key, low, high)
        criticality = row.get("criticality", "unspecified")
        if criticality not in ("unspecified", "soft", "hard") or (
            criticality != "unspecified" and not timing["deadline_ms"]
        ):
            raise CaptureError("Explicit hard or soft criticality requires a positive deadline")
        if timing["releases"] > 1 and not timing["period_ms"]:
            raise CaptureError("Multiple releases require a positive period")
        last = timing["offset_ms"] + (timing["releases"] - 1) * timing["period_ms"]
        if last >= timeout * 1000:
            raise CaptureError("A planned release is outside the execution timeout")
        jobs.append({"operation": row["operation"], "criticality": criticality, **timing})
    if sum(row["releases"] for row in jobs) > MAX_JOBS:
        raise CaptureError("A run may release at most 24 jobs")
    return {"mode": mode, "scheduler": scheduler, "workers": workers, "quantum": quantum,
            "balance": balance, "timeout": timeout, "require_deadlines": required, "jobs": jobs}


def simulation_request(config, tasks, policy):
    body = {"scheduler": policy, "cores": config["workers"], "workload": {"tasks": tasks}}
    if policy == "rr":
        body["quantum"] = config["quantum"]
    return body


def compare_policies(port, config, tasks, cancel):
    workload = simulation_request(config, tasks, "fcfs")
    classification = api(port, "/workloads/classify", workload)["workload"]["classification"]
    evaluated, ranks = {}, {}
    if classification["selection_objective"] == "RESPONSE_FIRST":
        names = ("worst response", "total response", "turnaround")
    else:
        names = ("turnaround", "worst response", "total response")
    criteria = ("hard misses", "all misses", "soft tardiness", *names, "elapsed ticks", "CPU starts",
                "analytical proof applicability", "policy tie-break tier", "policy ID")
    for policy in POLICIES:
        if cancel.is_set():
            raise InterruptedError("Cancelled during policy comparison")
        try:
            result = api(port, "/comparisons/run", simulation_request(config, tasks, policy))
            execution = result["execution"]
            key = execution.get("selection_key")
            if not execution.get("success") or not execution.get("all_completed") or not isinstance(key, list):
                evaluated[policy] = {"eligible": False, "reason": "Simulation did not complete"}
                continue
            eligible = not config["require_deadlines"] or key[1] == 0
            evaluated[policy] = {
                "eligible": eligible, "key": key,
                "applicable_analytical_proof": execution["applicable_analytic_proof"],
                "tie_break_priority": execution["tie_break_priority"],
                "analytical_results": result.get("analysis"),
                "projected_utilization": execution["capacity_utilization"],
                "reason": "Predicted deadline misses violate the constraint" if not eligible else "",
            }
            if eligible:
                ranks[policy] = (*key, not execution["applicable_analytic_proof"],
                                 execution["tie_break_priority"], policy)
        except CaptureError as error:
            evaluated[policy] = {"eligible": False, "reason": str(error)}
    # A partial comparison cannot justify an automatic winner.
    complete = all("key" in row for row in evaluated.values())
    winner = min(ranks, key=ranks.get) if complete and ranks else None
    for policy, rank in ranks.items():
        if not winner:
            evaluated[policy]["reason"] = "The comparison was incomplete"
        elif policy == winner:
            evaluated[policy]["reason"] = "Best complete predicted rank under the configured criteria"
        else:
            index = next(i for i, (a, b) in enumerate(zip(rank, ranks[winner])) if a != b)
            evaluated[policy]["reason"] = f"{criteria[index]}: {rank[index]} vs {ranks[winner][index]}"
    return {"model": "deterministic simulation from measured calibration checkpoints",
            "classification": classification, "criteria": criteria, "policies": evaluated,
            "complete": complete, "recommended": winner}


def wait_for_worker(channel, deadline, cancelled, stage):
    while not cancelled.is_set():
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise InterruptedError(f"{stage} timed out")
        if channel.poll(min(0.1, remaining)):
            return channel.recv()
    raise InterruptedError(f"Cancelled during {stage.lower()}")


class Workers:
    def __init__(self):
        self.processes = []
        self.channels = []
        self.pids = []

    def start(self, count, deadline, cancelled):
        context = multiprocessing.get_context("spawn")
        for _ in range(count):
            parent, child = context.Pipe()
            process = context.Process(target=worker, args=(child, os.getpid()), daemon=True)
            process.start()
            child.close()
            self.processes.append(process)
            self.channels.append(parent)
        for channel in self.channels:
            self.pids.append(wait_for_worker(channel, deadline, cancelled, "Worker startup"))

    def close(self, abort):
        for process, channel in zip(self.processes, self.channels):
            if process.is_alive():
                if abort:
                    process.terminate()
                else:
                    try:
                        channel.send(None)
                    except (OSError, EOFError):
                        pass
            channel.close()
        for process in self.processes:
            process.join(1)
            if process.is_alive():
                process.kill()
                process.join(1)
            process.close()


def calibrate(workers, config, directory, cancelled, deadline):
    samples, phases, cpu_ticks = {}, {}, {}
    for index, operation in enumerate(dict.fromkeys(row["operation"] for row in config["jobs"])):
        if cancelled.is_set():
            raise InterruptedError("Cancelled during workload calibration")
        path = directory / f"sample-{index}"
        prepare(path)
        channel = workers.channels[0]
        channel.send((str(path), operation, 0))
        sample = wait_for_worker(channel, deadline, cancelled, "Workload calibration")
        if "error" in sample:
            raise CaptureError(sample["error"])
        release = sample["start_ns"]
        artifact = convert({"capture_id": "calibration", "opened_ns": release, "jobs": [{
            "id": 1, "status": "completed", "release_ns": release, "measurements": sample,
            "configuration": {"priority": 0, "deadline_ms": 0, "period_ms": 0,
                              "criticality": "unspecified"},
        }]}, TICK_NS // 1000)
        phases[operation] = artifact["tasks"][0]["phases"]
        cpu_ticks[operation] = sum(phase["duration"] for phase in phases[operation] if phase["type"] == "CPU")
        samples[operation] = {"measurement": sample, "modeled_phases": phases[operation],
                              "conversion": artifact["conversion"][0]}
    tasks, specifications = [], []
    for row in config["jobs"]:
        for release in range(row["releases"]):
            identifier = len(tasks) + 1
            arrival = row["offset_ms"] + release * row["period_ms"]
            path = directory / f"job-{identifier}"
            prepare(path)
            tasks.append({"id": identifier, "arrival": arrival, "period": row["period_ms"],
                          "deadline": row["deadline_ms"], "priority": row["priority"],
                          "criticality": row["criticality"], "wcet": 0,
                          "phases": phases[row["operation"]] * row["steps"]})
            specifications.append({"id": identifier, "arrival": arrival, "path": str(path),
                                   "estimated_ticks_per_step": max(1, cpu_ticks[row["operation"]]),
                                   "estimated_io_ticks_per_step": sum(
                                       phase["duration"] for phase in phases[row["operation"]] if phase["type"] == "IO"),
                                   **row})
    return samples, tasks, specifications


class Run:
    def __init__(self, record, port, workers, cancelled, publish):
        self.record, self.config = record, record["config"]
        self.port, self.workers, self.cancelled, self.publish = port, workers, cancelled, publish
        self.slots = [None] * self.config["workers"]
        self.queues = [deque() for _ in self.slots]
        self.ready = deque()
        self.last_update = 0

    def event(self, kind, job, stamp=None, **fields):
        self.record["events"].append({"type": kind, "job": job["id"] if job else None,
                                      "time_ns": time.monotonic_ns() if stamp is None else stamp, **fields})

    def enqueue(self, job, worker_index, stamp):
        job.update(status="ready", ready_since_ns=stamp)
        job.pop("worker", None)
        job.pop("worker_pid", None)
        (self.queues[worker_index] if self.local_queues else self.ready).append(job)

    def queue_for(self, index):
        if not self.local_queues:
            return self.ready, index, None
        own = self.queues[index]
        if own or self.config["balance"] == "off":
            return own, index, None
        donor, queue = max(enumerate(self.queues), key=lambda entry: len(entry[1]))
        options = self.config["balance"]
        if len(queue) > 1 and options in ("migration", "both"):
            return queue, donor, "MIGRATED"
        if queue and self.slots[donor] is not None and options in ("stealing", "both"):
            return queue, donor, "STOLEN"
        return own, index, None

    def choose(self, index, candidates, running=None):
        if self.config["mode"] == "standard":
            return candidates[0], {"quantum": 0, "effective_policy": "Linux default",
                                   "checkpoint_preemption": False}
        ready = [{"id": job["id"], "ready_time": max(job["arrival"],
                  (job["ready_since_ns"] - self.record["started_ns"]) // TICK_NS),
                  "remaining": max(1, job["estimated_ticks_per_step"] * (job["steps"] - job["step"])),
                  "io_remaining": job["estimated_io_ticks_per_step"] * (job["steps"] - job["step"])}
                 for job in candidates]
        start = time.monotonic_ns()
        body = {
            "request": self.request, "worker": index, "ready": ready,
        }
        if running is not None:
            body["running"] = running["id"]
        decision = api(self.port, "/schedulers/dispatch", body)
        decision["dispatch_api_ns"] = time.monotonic_ns() - start
        self.record["dispatch_api_ns"] = self.record.get("dispatch_api_ns", 0) + decision["dispatch_api_ns"]
        decision["ready"] = ready
        return next(job for job in candidates if job["id"] == decision["task"]), decision

    def dispatch(self, index):
        slot = self.slots[index]
        if slot is not None and slot["pending"]:
            return
        queue, donor, transfer = self.queue_for(index)
        choice = None
        if slot is not None and queue:
            quantum = slot["decision"]["quantum"]
            if quantum and slot["slice_cpu_ns"] >= quantum * TICK_NS:
                self.event("PREEMPTED", slot["job"], worker=index, reason="cooperative quantum expiry",
                           budget_ns=quantum * TICK_NS, consumed_cpu_ns=slot["slice_cpu_ns"])
                self.enqueue(slot["job"], index, time.monotonic_ns())
                slot = self.slots[index] = None
            elif slot["decision"]["checkpoint_preemption"] and not quantum:
                preferred, decision = self.choose(index, [slot["job"], *queue], slot["job"])
                if preferred is not slot["job"]:
                    self.event("PREEMPTED", slot["job"], worker=index, reason="policy at checkpoint")
                    self.enqueue(slot["job"], index, time.monotonic_ns())
                    slot = self.slots[index] = None
                    choice = preferred, decision
        if slot is None:
            if not queue:
                return
            job, decision = choice or self.choose(index, list(queue))
            queue.remove(job)
            if transfer:
                self.event(transfer, job, source_worker=donor, worker=index)
            now = time.monotonic_ns()
            job["ready_wait_ns"] += now - job["ready_since_ns"]
            if job["first_dispatch_ns"] is None:
                job["first_dispatch_ns"] = now
            slot = self.slots[index] = {"job": job, "slice_cpu_ns": 0, "decision": decision}
            self.event("DISPATCH", job, now, worker=index, worker_pid=self.workers.pids[index], **decision)
        job = slot["job"]
        self.workers.channels[index].send((job["path"], job["operation"], job["step"]))
        job.update(status="running", worker=index, worker_pid=self.workers.pids[index])
        slot["pending"] = True

    def collect(self, index):
        slot = self.slots[index]
        result = self.workers.channels[index].recv()
        job = slot["job"]
        slot["pending"] = False
        if "error" in result:
            job.update(status="failed", error=result["error"])
            self.event("FAILED", job, worker=index)
            self.slots[index] = None
            return
        job["samples"].append(result)
        job["step"] += 1
        slot["slice_cpu_ns"] += result["process_cpu_ns"]
        self.event("CHECKPOINT", job, result["completion_ns"], worker=index, step=job["step"])
        deadline = job["deadline_ns"]
        if job["step"] == job["steps"]:
            job.update(status="completed", completion_ns=result["completion_ns"], exit_status=0,
                       deadline_met=result["completion_ns"] <= deadline if deadline is not None else None)
            self.event("COMPLETED", job, result["completion_ns"], worker=index)
            self.slots[index] = None

    def run(self, directory, setup_deadline):
        measured, tasks, jobs = calibrate(self.workers, self.config, directory, self.cancelled, setup_deadline)
        self.record.update(calibration=measured, simulation_tasks=tasks, tick_ns=TICK_NS)
        comparison = compare_policies(self.port, self.config, tasks, self.cancelled)
        policy = self.record.get("replay_policy") or self.config["scheduler"]
        if self.config["mode"] == "standard":
            policy = "linux-default"
        elif policy == "auto":
            policy = comparison["recommended"]
        self.record.update(comparison=comparison, selected_policy=policy)
        if policy is None:
            raise CaptureError("No eligible policy met the requested constraints in a complete comparison")
        if self.config["require_deadlines"] and (
            not comparison["complete"] or not comparison["policies"][policy]["eligible"]
        ):
            raise CaptureError("The selected policy did not pass the predicted deadline filter")
        self.local_queues = policy == "balanced-hybrid"
        if policy != "linux-default":
            self.request = simulation_request(self.config, tasks, policy)
        self.record["topology"] = "per-worker queues" if self.local_queues else "shared ready queue"
        self.record["jobs"] = jobs
        origin = time.monotonic_ns()
        limit = origin + self.config["timeout"] * 1_000_000_000
        self.record.update(state="running", started_ns=origin, worker_pids=self.workers.pids)
        for job in jobs:
            scheduled = origin + job["arrival"] * TICK_NS
            job.update(status="unreleased", scheduled_ns=scheduled, release_ns=None, first_dispatch_ns=None,
                       deadline_ns=scheduled + job["deadline_ms"] * TICK_NS if job["deadline_ms"] else None,
                       samples=[], ready_wait_ns=0, step=0)
        unreleased = deque(sorted(jobs, key=lambda job: (job["scheduled_ns"], job["id"])))
        while unreleased or any(self.slots) or self.ready or any(self.queues):
            now = time.monotonic_ns()
            if self.cancelled.is_set() or now >= limit:
                raise InterruptedError("Cancelled by operator" if self.cancelled.is_set() else "Run timed out")
            while unreleased and unreleased[0]["scheduled_ns"] <= now:
                job = unreleased.popleft()
                job.update(status="ready", release_ns=now)
                self.enqueue(job, job["home_worker"], now)
                self.event("RELEASED", job, now)
            for index in range(len(self.slots)):
                self.dispatch(index)
            if now - self.last_update >= 100_000_000:
                self.publish()
                self.last_update = now
            active = [channel for index, channel in enumerate(self.workers.channels)
                      if self.slots[index] is not None and self.slots[index]["pending"]]
            delay = min(0.025, max(0, (unreleased[0]["scheduled_ns"] - time.monotonic_ns()) / 1e9)
                        if unreleased else 0.025)
            for channel in wait(active, timeout=delay):
                self.collect(self.workers.channels.index(channel))


def finish(record):
    jobs = record["jobs"]
    for job in jobs:
        directory = Path(job.pop("path"))
        if job["status"] in ("running", "ready", "unreleased"):
            job["status"] = "cancelled" if record["state"] == "cancelled" else "failed"
        service = sum(sample["process_cpu_ns"] for sample in job["samples"])
        job["cpu_ns"] = service
        if job["status"] == "completed":
            job["turnaround_ns"] = job["completion_ns"] - job["release_ns"]
            job["response_ns"] = job["samples"][0]["start_ns"] - job["release_ns"]
            output = directory / "output.bin"
            if job["operation"] in ("write", "copy", "mixed", "compress"):
                try:
                    data = output.read_bytes()
                    decoded = gzip.decompress(data) if job["operation"] == "compress" else data
                    job["output"] = {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                                     "verified_contents": decoded == BLOCK * job["steps"]}
                    if not job["output"]["verified_contents"]:
                        job.update(status="failed", error="File output did not match the execution input")
                except (OSError, EOFError, zlib.error) as error:
                    job.update(status="failed", error=str(error))
    completed = [job for job in jobs if job["status"] == "completed"]
    assessed = [job for job in completed if job["deadline_ns"] is not None]
    runtime = record["finished_ns"] - record["started_ns"] if record.get("started_ns") else None
    record["metrics"] = {
        "completed": len(completed), "jobs": len(jobs), "elapsed_ns": runtime,
        "cpu_ns": sum(job["cpu_ns"] for job in jobs),
        "deadline_assessed": len(assessed), "deadline_met": sum(job["deadline_met"] for job in assessed),
        "mean_turnaround_ns": sum(job["turnaround_ns"] for job in completed) / len(completed) if completed else None,
        "mean_response_ns": sum(job["response_ns"] for job in completed) / len(completed) if completed else None,
        "mean_ready_wait_ns": sum(job["ready_wait_ns"] for job in completed) / len(completed) if completed else None,
        "dispatch_api_ns": record.get("dispatch_api_ns", 0),
        "migrations": sum(event["type"] == "MIGRATED" for event in record["events"]),
        "steals": sum(event["type"] == "STOLEN" for event in record["events"]),
        "preemptions": sum(event["type"] == "PREEMPTED" for event in record["events"]),
    }
    if runtime:
        record["metrics"]["worker_capacity_cpu_fraction"] = record["metrics"]["cpu_ns"] / (
            runtime * record["config"]["workers"])
    if record["state"] == "completed" and len(completed) != len(jobs):
        record["state"] = "failed"
    record["events"].sort(key=lambda item: item["time_ns"])


def outputs(record):
    return [([sample["value"] for sample in job["samples"]], job.get("output")) for job in record["jobs"]]


def measured_workload(record):
    jobs = []
    for job in record["jobs"]:
        if job["status"] != "completed":
            continue
        jobs.append({
            "id": job["id"], "status": "completed", "release_ns": job["release_ns"],
            "configuration": {key: job[key] for key in ("priority", "deadline_ms", "period_ms", "criticality")},
            "measurements": {
                "process_cpu_ns": job["cpu_ns"],
                "start_ns": job["samples"][0]["start_ns"],
                "completion_ns": job["completion_ns"],
                "stages": [stage for sample in job["samples"] for stage in sample["stages"]],
            },
        })
    artifact = convert({"capture_id": record["id"], "opened_ns": record["started_ns"],
                        "jobs": jobs}, TICK_NS // 1000)
    # Complete measurements remain available in the saved worker run and its samples.
    return {key: artifact[key] for key in ("version", "capture_id", "tick_ns", "tasks", "conversion", "rules")}


class LiveStore:
    def __init__(self, directory, port):
        self.directory = Path(directory) / "worker-runs"
        self.port = port
        self.lock = threading.Lock()
        self.thread = None
        self.current = None
        self.cancel = threading.Event()

    def start(self, value, replay_of=None, replay_policy=None):
        config = normalise(value)
        with self.lock:
            if self.thread is not None and self.thread.is_alive():
                raise CaptureError("A worker experiment is already active")
            self.directory.mkdir(mode=0o700, exist_ok=True)
            if len(list(self.directory.glob("*.json"))) >= 100:
                raise CaptureError("Worker experiment storage is full")
            record = {"id": secrets.token_hex(12), "version": 1, "state": "calibrating", "config": config,
                      "replay_of": replay_of, "replay_policy": replay_policy, "jobs": [], "events": []}
            self.current = copy.deepcopy(record)
            self.cancel.clear()
            self.thread = threading.Thread(target=self.execute, args=(record,), daemon=True)
            self.thread.start()
            return copy.deepcopy(self.current)

    def execute(self, record):
        import shutil
        import tempfile

        workers = Workers()
        temporary = None

        def publish(final=False):
            with self.lock:
                self.current = copy.deepcopy(record)
                for job in self.current["jobs"]:
                    job.pop("path", None)
                    job.pop("samples", None)
                if final:
                    self.thread = None

        try:
            temporary = Path(tempfile.mkdtemp(prefix="work-", dir=self.directory))
            setup_deadline = time.monotonic() + record["config"]["timeout"]
            workers.start(record["config"]["workers"], setup_deadline, self.cancel)
            Run(record, self.port, workers, self.cancel, publish).run(temporary, setup_deadline)
            record["state"] = "completed"
        except InterruptedError as error:
            record.update(state="cancelled" if self.cancel.is_set() else "timed_out", error=str(error))
        except (CaptureError, OSError, EOFError, KeyError, ValueError, StopIteration) as error:
            record.update(state="failed", error=str(error))
        finally:
            record["finished_ns"] = time.monotonic_ns()
            try:
                workers.close(record["state"] != "completed")
                finish(record)
                if temporary is not None:
                    shutil.rmtree(temporary)
                if record["metrics"]["completed"]:
                    try:
                        observed = measured_workload(record)
                        record["observed_workload"] = observed
                        request = simulation_request(record["config"], observed["tasks"], "fcfs")
                        record["observed_classification"] = api(
                            self.port, "/workloads/classify", request)["workload"]["classification"]
                    except CaptureError as error:
                        record["observed_conversion_error"] = str(error)
                if record["replay_of"] and record["state"] == "completed":
                    before = self.read(record["replay_of"])
                    record["replay"] = {"same_output": outputs(before) == outputs(record),
                                        "original_policy": before["selected_policy"],
                                        "observed_policy": record["selected_policy"]}
                atomic_json(self.directory / (record["id"] + ".json"), record)
            except (OSError, ValueError) as error:
                record.update(state="failed", error=f"Could not finalize worker experiment: {error}")
            finally:
                publish(final=True)

    def read(self, identifier):
        if not isinstance(identifier, str) or not re.fullmatch(r"[0-9a-f]{24}", identifier):
            raise CaptureError("Invalid worker experiment ID")
        try:
            return json.loads((self.directory / (identifier + ".json")).read_text(encoding="utf-8"))
        except FileNotFoundError as error:
            raise CaptureError("Worker experiment was not found") from error

    def action(self, operation, value):
        if operation == "start":
            return self.start(value)
        if operation == "status":
            with self.lock:
                return copy.deepcopy(self.current) if self.current else {"state": "idle"}
        if operation == "list":
            paths = sorted(self.directory.glob("*.json"), key=lambda path: path.stat().st_mtime_ns,
                           reverse=True)
            results = [self.read(path.stem) for path in paths]
            return {"runs": [{key: row.get(key) for key in ("id", "state", "selected_policy", "finished_ns")}
                             | {"mode": row["config"]["mode"]} for row in results]}
        if operation == "cancel":
            with self.lock:
                if self.thread is None or not self.thread.is_alive():
                    raise CaptureError("No worker experiment is active")
                self.cancel.set()
                return {"cancelling": True}
        if operation == "result":
            return self.read(value.get("id"))
        if operation == "replay":
            saved = self.read(value.get("id"))
            if saved["state"] != "completed":
                raise CaptureError("Replay requires a completed worker experiment")
            return self.start(saved["config"], saved["id"], saved["selected_policy"])
        if operation == "compare":
            runs = []
            for key, mode, label in (("baseline", "standard", "Standard Linux"), ("live", "live", "Cooperative")):
                identifier = value.get(key)
                if not identifier:
                    raise CaptureError(f"The {label} run ID is required")
                try:
                    run = self.read(identifier)
                except CaptureError as error:
                    raise CaptureError(f"{label} run: {error}") from error
                if run["config"]["mode"] != mode:
                    raise CaptureError(f"The {label} run ID belongs to a different execution mode")
                if run["state"] != "completed":
                    raise CaptureError(f"The {label} run must be completed before comparing")
                runs.append(run)
            baseline, live = runs
            if baseline["config"]["workers"] != live["config"]["workers"]:
                raise CaptureError("The two runs must use the same worker count")
            if baseline["config"]["jobs"] != live["config"]["jobs"]:
                raise CaptureError("The two runs must use the same workload definitions")
            standard_elapsed = baseline["metrics"]["elapsed_ns"]
            difference = live["metrics"]["elapsed_ns"] - standard_elapsed
            return {"standard": baseline["metrics"], "live": live["metrics"],
                    "standard_id": baseline["id"], "live_id": live["id"],
                    "same_output": outputs(baseline) == outputs(live),
                    "elapsed_difference_ns": difference,
                    "elapsed_reduction_percent": -100 * difference / standard_elapsed}
        raise CaptureError("Unknown worker experiment action")

    def close(self):
        self.cancel.set()
        with self.lock:
            active = self.thread
        if active is not None:
            active.join(12)
