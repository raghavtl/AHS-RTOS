"""Exercise the live workers with actual Linux processes and the C++ API."""

import json
import os
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

from ahs_capture.__main__ import Gateway, request
from ahs_capture.capture import CaptureError, CaptureStore

pytestmark = pytest.mark.skipif(sys.platform != "linux", reason="live workers require Linux")


def eventually(predicate, seconds=25):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        value = predicate()
        if value:
            return value
        time.sleep(0.04)
    pytest.fail("Timed out waiting for the application")


@pytest.fixture
def system(tmp_path):
    from ahs_capture.live import api
    binary = os.environ.get("AHS_API_BINARY")
    if not binary:
        pytest.skip("Set AHS_API_BINARY to a built AHS-RTOS-API")
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    with subprocess.Popen([str(Path(binary).resolve()), str(port)], cwd=tmp_path,
                          stdout=subprocess.DEVNULL) as process:
        def ready():
            try:
                return api(port, "/health")
            except CaptureError:
                if process.poll() is not None:
                    pytest.fail("C++ API exited before becoming ready")
                return None
        try:
            eventually(ready, 8)
            with Gateway(0, port, CaptureStore(tmp_path / "capture"), worker_control=True) as gateway:
                serving = threading.Thread(target=gateway.serve_forever, daemon=True)
                serving.start()
                try:
                    yield port, gateway
                finally:
                    gateway.shutdown()
                    serving.join()
                    gateway.controls.close()
        finally:
            process.terminate()
            process.wait(timeout=5)


def operator(gateway, command, body=None):
    return request(gateway.server_port, f"operator/{command}", body or {}, gateway.controls.token)


def _slow_worker(channel, parent_pid):
    from ahs_capture.live_work import worker
    time.sleep(4.1)
    worker(channel, parent_pid)


def test_worker_startup_within_configured_budget(system, monkeypatch):
    from ahs_capture import live
    _, gateway = system
    monkeypatch.setattr(live, "worker", _slow_worker)
    run = work(gateway, scheduler="fcfs", workers=1, timeout=12,
               jobs=[{"operation": "compute", "steps": 1}])
    assert run["metrics"]["completed"] == 1
    config = {"scheduler": "fcfs", "workers": 1, "timeout": 12,
              "jobs": [{"operation": "compute", "steps": 1}]}
    pending = operator(gateway, "start", config)
    operator(gateway, "cancel")
    assert not completed(gateway, pending["id"], "cancelled")["jobs"]


def completed(gateway, identifier, expected="completed"):
    status = eventually(lambda: state if (state := operator(gateway, "status"))["state"]
                        not in ("idle", "calibrating", "running") else None)
    result = operator(gateway, "result", {"id": identifier})
    assert result["state"] == expected, (status["state"], result.get("error"))
    return result


def work(gateway, **config):
    job = operator(gateway, "start", config)
    return completed(gateway, job["id"])


def test_worker_comparison_errors_and_full_saved_history(tmp_path):
    from ahs_capture.live import LiveStore

    store = LiveStore(tmp_path, 0)
    store.directory.mkdir()
    standard, live = (f"{number:024x}" for number in (1, 2))

    def save(identifier, mode, *, workers=2, steps=1, state="completed"):
        (store.directory / (identifier + ".json")).write_text(json.dumps({
            "id": identifier, "state": state, "config": {"mode": mode, "workers": workers,
                "jobs": [{"operation": "compute", "steps": steps}]},
            "metrics": {"elapsed_ns": 10}, "jobs": [],
        }), encoding="utf-8")

    save(standard, "standard")
    save(live, "live")
    for number in range(3, 29):
        save(f"{number:024x}", "live")
    assert len(store.action("list", {})["runs"]) == 28
    assert store.action("compare", {"baseline": standard, "live": live})["same_output"]

    with pytest.raises(CaptureError, match="Standard Linux run ID is required"):
        store.action("compare", {"live": live})
    with pytest.raises(CaptureError, match="Cooperative run: Invalid worker experiment ID"):
        store.action("compare", {"baseline": standard, "live": "invalid"})
    with pytest.raises(CaptureError, match="Cooperative run: Worker experiment was not found"):
        store.action("compare", {"baseline": standard, "live": "f" * 24})
    with pytest.raises(CaptureError, match="different execution mode"):
        store.action("compare", {"baseline": live, "live": standard})
    for options, error in (({"state": "failed"}, "must be completed"),
                           ({"workers": 1}, "same worker count"),
                           ({"steps": 2}, "same workload definitions")):
        save(live, "live", **options)
        with pytest.raises(CaptureError, match=error):
            store.action("compare", {"baseline": standard, "live": live})


def test_dispatch_api_reuses_quantum_and_deadline_tie_rules(system):
    from ahs_capture.live import POLICIES, api
    port, _ = system
    tasks = [{"id": task, "arrival": 0, "priority": task, "period": task + 10, "deadline": 10,
              "phases": [{"type": "CPU", "duration": remaining}]}
             for task, remaining in [(1, 7), (2, 2), (3, 4), (4, 9)]]
    queue = [{"id": task, "ready_time": 0, "remaining": amount}
             for task, amount in [(3, 4), (1, 7), (2, 2), (4, 9)]]
    for policy in POLICIES:
        config = {"scheduler": policy, "cores": 2, "workload": {"tasks": tasks}}
        if policy == "rr":
            config["quantum"] = 3
        result = api(port, "/schedulers/dispatch", {"request": config, "ready": queue, "worker": 0})
        assert result["task"] in {1, 2, 3, 4}
        if policy in {"rr", "rr4", "dqrr"}:
            assert result["task"] == 3
            assert result["quantum"] == {"rr": 3, "rr4": 4, "dqrr": 4}[policy]
        if policy == "edf":
            same_deadline = api(port, "/schedulers/dispatch", {
                "request": config, "ready": queue, "worker": 0, "running": 4,
            })
            assert same_deadline["task"] == 4
    with pytest.raises(CaptureError, match="unique released tasks"):
        api(port, "/schedulers/dispatch", {"request": config, "ready": [queue[0], queue[0]], "worker": 0})


def test_matched_real_outputs_policy_selection_and_replay(system):
    from ahs_capture.live_work import BLOCK, OPERATIONS
    _, gateway = system
    jobs = [{"operation": operation, "steps": 2, "home_worker": 0} for operation in OPERATIONS]
    jobs.append({"operation": "compute", "steps": 2, "deadline_ms": 40, "period_ms": 100,
                 "releases": 2, "criticality": "soft"})
    baseline = work(gateway, mode="standard", jobs=jobs)
    run = work(gateway, scheduler="auto", jobs=jobs)
    assert run["selected_policy"] == run["comparison"]["recommended"]
    rankings = {name: (*row["key"], not row["applicable_analytical_proof"], row["tie_break_priority"], name)
                for name, row in run["comparison"]["policies"].items()}
    assert run["selected_policy"] == min(rankings, key=rankings.get) and len(rankings) == 13
    assert run["metrics"]["completed"] == len(OPERATIONS) + 2
    assert len(run["observed_workload"]["tasks"]) == len(OPERATIONS) + 2
    assert run["observed_classification"]["valid"]
    for task, job in zip(run["observed_workload"]["tasks"],
                         sorted(run["jobs"], key=lambda row: (row["release_ns"], row["id"])), strict=True):
        assert task["id"] == job["id"]
        assert task["arrival"] == (job["release_ns"] - run["started_ns"]) // run["tick_ns"]
    assert len(set(run["worker_pids"])) == 2
    assert run["metrics"]["cpu_ns"] == sum(sample["process_cpu_ns"] for job in run["jobs"]
                                          for sample in job["samples"])
    assert run["metrics"]["dispatch_api_ns"] >= sum(event.get("dispatch_api_ns", 0) for event in run["events"])
    for job in run["jobs"]:
        assert job["response_ns"] >= 0 and job["turnaround_ns"] >= job["response_ns"]
        assert len(job["samples"]) == 2
        assert all(sample["worker_pid"] in run["worker_pids"] and sample["process_cpu_ns"] > 0
                   and sample["completion_ns"] > sample["start_ns"] for sample in job["samples"])
        if job["operation"] in {"copy", "write", "mixed"}:
            assert job["output"]["bytes"] == 2 * len(BLOCK)
            assert job["output"]["verified_contents"]
        if job["operation"] == "compress":
            assert 0 < job["output"]["bytes"] < 2 * len(BLOCK)
            assert job["output"]["verified_contents"]
        if job["operation"] == "compute":
            assert job["samples"][0]["value"] == 35999 * 36000 * 71999 // 6
        if job["deadline_ns"] is not None:
            assert job["deadline_met"] == (job["completion_ns"] <= job["deadline_ns"])
    med = operator(gateway, "compare", {"baseline": baseline["id"], "live": run["id"]})
    assert med["same_output"]
    assert med["elapsed_difference_ns"] == run["metrics"]["elapsed_ns"] - baseline["metrics"]["elapsed_ns"]
    previous = operator(gateway, "replay", {"id": run["id"]})
    replay = completed(gateway, previous["id"])
    assert replay["replay"]["same_output"] and replay["selected_policy"] == run["selected_policy"]


@pytest.mark.parametrize("balance,kind", [("migration", "MIGRATED"), ("stealing", "STOLEN")])
def test_real_per_worker_transfers(system, balance, kind):
    _, gateway = system
    run = work(gateway, scheduler="balanced-hybrid", balance=balance, workers=3,
               jobs=[{"operation": "compute", "steps": 5, "home_worker": 0} for _ in range(5)])
    transfers = [event for event in run["events"] if event["type"] == kind]
    assert transfers
    for event in transfers:
        assert event["source_worker"] != event["worker"]
        matching = [record for record in run["events"] if record["type"] == "DISPATCH"
                    and record["job"] == event["job"] and record["time_ns"] >= event["time_ns"]]
        assert matching[0]["worker_pid"] == run["worker_pids"][event["worker"]]
    assert len([event for event in run["events"] if event["type"] == "COMPLETED"]) == 5


def test_explicit_dqrr_round_robin_and_deadline_filter(system):
    _, gateway = system
    jobs = [{"operation": "compute", "steps": steps} for steps in (10, 4, 7)]
    run = work(gateway, scheduler="dqrr", workers=1, jobs=jobs)
    for event in (event for event in run["events"] if event["type"] == "DISPATCH"):
        remaining = sorted(row["remaining"] for row in event["ready"])
        assert event["quantum"] == remaining[(len(remaining) - 1) // 2]
    rr = work(gateway, scheduler="rr", workers=1, quantum=1, jobs=jobs)
    assert rr["metrics"]["preemptions"] > 0
    assert all(event["quantum"] == 1 for event in rr["events"] if event["type"] == "DISPATCH")
    for scheduler in ("auto", "dqrr"):
        blocked = operator(gateway, "start", {"scheduler": scheduler, "workers": 1, "require_deadlines": True,
                                              "jobs": [{"operation": "compute", "steps": 16, "deadline_ms": 1}]})
        report = completed(gateway, blocked["id"], "failed")
        assert report["comparison"]["recommended"] is None and not report["jobs"]
        assert not [event for event in report["events"] if event["type"] == "DISPATCH"]
    with pytest.raises(CaptureError, match="requires cooperative scheduling"):
        operator(gateway, "start", {"mode": "standard", "require_deadlines": True})
    admitted = work(gateway, scheduler="dqrr", workers=1, require_deadlines=True,
                    jobs=[{"operation": "compute", "steps": 1, "deadline_ms": 5000}])
    assert admitted["comparison"]["policies"]["dqrr"]["eligible"]


def test_operator_permissions_attachment_and_shutdown(system):
    from ahs_capture.controls import observe
    _, gateway = system
    port = gateway.server_port
    with pytest.raises(CaptureError, match="operator key"):
        request(port, "operator/start", {})
    request(port, "start", {})
    for body in ({"program": "bash", "file": "sample.csv"},
                 {"program": "gzip", "file": "../sample.csv"},
                 {"program": "gzip", "file": ["sample.csv"]}):
        with pytest.raises(CaptureError):
            operator(gateway, "launch", body)
    operator(gateway, "launch", {"program": "gzip", "file": "sample.csv"})
    gateway.registry.register({"id": "faculty-checksum", "executable": "/usr/bin/sha256sum",
                               "arguments": ["sample.csv"], "priority": 4})
    operator(gateway, "launch", {"application": "faculty-checksum"})
    operator(gateway, "launch-profile", {"profile": "cpu"})
    eventually(lambda: len([job for job in request(port, "status")["jobs"]
                            if job["status"] == "completed"]) == 3)
    stopped = request(port, "stop", {})
    assert all(job["measurements"]["peak_rss_kib"] > 0 for job in stopped["jobs"])
    assert any(job.get("application", {}).get("id") == "faculty-checksum" for job in stopped["jobs"])
    assert len(request(port, "convert", {"tick_us": 1000})["tasks"]) == 3

    with subprocess.Popen(["sleep", "3"]) as child:
        try:
            record = observe(child.pid, .2)
        finally:
            child.terminate()
    assert all(row["pid"] == child.pid and row["resident_bytes"] >= 0 for row in record["samples"])
    assert record["release_ns"] is None and record["exit_status"] is None

    running = operator(gateway, "start", {"jobs": [{"operation": "compute", "offset_ms": 2500}]})
    eventually(lambda: operator(gateway, "status")["state"] == "running")
    operator(gateway, "cancel")
    cancelled = completed(gateway, running["id"], "cancelled")
    assert not any(Path(f"/proc/{pid}").exists() for pid in cancelled["worker_pids"])
    assert not any(event["type"] == "DISPATCH" for event in cancelled["events"])


def test_worker_timeout_drains_processes(system):
    _, gateway = system
    response = operator(gateway, "start", {
        "mode": "standard", "workers": 1, "timeout": 1,
        "jobs": [{"operation": "compute", "steps": 16, "offset_ms": 995} for _ in range(4)],
    })
    result = completed(gateway, response["id"], "timed_out")
    assert result["metrics"]["completed"] < 4
    assert not any(Path(f"/proc/{pid}").exists() for pid in result["worker_pids"])


def test_preempted_job_is_reported_ready_before_redispatch():
    from ahs_capture.live import Run
    run = Run({"config": {"workers": 2}}, None, None, None, None)
    run.local_queues = True
    job = {"status": "running", "worker": 0, "worker_pid": 123}
    run.enqueue(job, 0, 100)
    assert list(run.queues[0]) == [{"status": "ready", "ready_since_ns": 100}]
