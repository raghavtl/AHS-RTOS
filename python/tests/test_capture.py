"""Independent arithmetic and registered lifecycle checks for Linux captures."""

import subprocess
import signal
import sys
import threading
import time
from types import SimpleNamespace

import pytest

from ahs_capture import capture
from ahs_capture.capture import CaptureError, CaptureStore, convert, validate_measurement
from ahs_capture.__main__ import Gateway, request
from ahs_capture.cpu_trace import switch_intervals
from ahs_capture.workloads import PROFILES


def stage(name, kind, start, end, cpu, runnable=None, transferred=None):
    return dict(name=name, kind=kind, start_ns=start, end_ns=end, thread_cpu_ns=cpu,
                runnable_wait_ns=runnable, transferred_bytes=transferred)


def test_conversion_from_nanoseconds():
    measured = dict(start_ns=2_000_000, completion_ns=10_000_000, process_cpu_ns=900_000,
                    stages=[stage("compute", "CPU", 2_000_000, 3_000_000, 600_001),
                            stage("fsync", "IO", 6_000_000, 8_700_000, 200_000, 400_000, 4096)])
    validate_measurement(measured, 1_700_000, 10_000_000)
    snapshot = dict(capture_id="test", opened_ns=0, jobs=[
        dict(id=1, status="completed", configuration=PROFILES["hard"],
             release_ns=1_700_000, measurements=measured),
        dict(id=2, status="failed"),
    ])
    export = convert(snapshot, 1000)
    assert export["tick_ns"] == 1_000_000
    assert export["tasks"] == [dict(
        id=1, arrival=1, deadline=60, period=120, priority=6, criticality="hard", wcet=0,
        phases=[dict(type="CPU", duration=1), dict(type="IO", duration=3)])]
    detail = export["conversion"][0]
    assert detail["arrival_rounding_ns"] == -700_000
    assert detail["unmodeled_process_cpu_ns"] == 99_999
    assert detail["observed_elapsed_ns"] == 8_300_000
    assert detail["observed_deadline_met"] is True
    assert [p["source_ns"] for p in detail["phases"]] == [800_001, 2_100_000]
    assert [p["rounding_ns"] for p in detail["phases"]] == [199_999, 900_000]
    assert [p["source_ns"] for p in detail["phases"][0]["operations"]] == [600_001, 200_000]
    assert export["original"] == snapshot
    with pytest.raises(CaptureError, match="too coarse"):
        convert(snapshot, 100_000)
    for invalid_tick in (0, True, 100_001, 1.5):
        with pytest.raises(CaptureError, match="Tick duration"):
            convert(snapshot, invalid_tick)


def test_measurement_validation():
    good = stage("read", "IO", 2, 6, 2, transferred=4096)
    record = dict(start_ns=1, completion_ns=8, process_cpu_ns=3, stages=[good])
    validate_measurement(record, 0, 10)
    for bad in (dict(good, start_ns=0), dict(good, thread_cpu_ns=-1),
                dict(good, transferred_bytes=0), dict(good, name=None)):
        with pytest.raises(CaptureError):
            validate_measurement(dict(record, stages=[bad]), 0, 10)
    with pytest.raises(CaptureError, match="process_cpu_ns"):
        validate_measurement(dict(record, process_cpu_ns=capture.LEASE_NS + 1), 0, 10)


def test_independent_clock_disagreement_is_reported_without_inventing_io():
    values = dict(start_ns=1, completion_ns=8, process_cpu_ns=8,
                  stages=[stage("sync", "IO", 2, 4, 9, transferred=4096)])
    validate_measurement(values, 0, 10)
    job = dict(id=1, status="completed", release_ns=0,
               configuration=PROFILES["io"], measurements=values)
    record = convert(dict(capture_id="test", opened_ns=0, jobs=[job]), 1000)
    assert record["tasks"][0]["phases"] == [{"type": "CPU", "duration": 1}]
    assert record["conversion"][0]["clock_discrepancy_ns"] == {
        "thread_cpu_over_stage_wall": 7,
        "stages_cpu_over_process_cpu": 1,
        "process_cpu_over_execution_wall": 1,
    }
    assert record["original"]["jobs"][0]["measurements"] == values


def test_perf_switch_pairing_preserves_boundaries_and_loss():
    output = (
        "python3 219 [001] 30.100000000: PERF_RECORD_SWITCH OUT\n"
        "python3 219 [002] 30.120000000: PERF_RECORD_SWITCH IN\n"
        "python3 219 [002] 30.130000000: PERF_RECORD_SWITCH OUT\n"
        "python3 219 [001] 30.140000000: PERF_RECORD_SWITCH IN\n"
    )
    record = switch_intervals(output)
    assert record["pid"] == 219 and record["unmatched_switches"] == 2
    assert record["intervals"] == [{"cpu": 2, "start_ns": 30_120_000_000,
                                   "end_ns": 30_130_000_000}]
    with pytest.raises(CaptureError, match="No complete switch stream"):
        switch_intervals(output + "PERF_RECORD_LOST")
    with pytest.raises(CaptureError, match="multiple tasks"):
        switch_intervals(output + "python3 220 [001] 30.150000000: PERF_RECORD_SWITCH OUT")


def test_registered_session_drain_and_conversion(tmp_path, monkeypatch):
    now_ns = 1_000_000_000
    monkeypatch.setattr(capture, "time", SimpleNamespace(monotonic_ns=lambda: now_ns))
    store = CaptureStore(tmp_path)
    begin = dict(profile="cpu", pid=1)
    with pytest.raises(CaptureError, match="Start capture"):
        store.action("begin", dict(begin, launch_ns=now_ns))
    opened = store.action("start", {})
    with pytest.raises(CaptureError, match="registered"):
        store.action("begin", dict(begin, profile="unregistered"))
    with pytest.raises(CaptureError, match="launch_ns"):
        store.action("begin", dict(begin, launch_ns=opened["opened_ns"] - 1))
    now_ns += 1_000
    lease = store.action("begin", dict(begin, launch_ns=now_ns))
    assert store.action("stop", {})["state"] == "stopping"
    with pytest.raises(CaptureError, match="Stop capture"):
        store.action("convert", dict(tick_us=1000))
    with pytest.raises(CaptureError, match="Start capture"):
        store.action("begin", dict(begin, launch_ns=now_ns))
    with pytest.raises(CaptureError, match="lease"):
        store.action("finish", dict(lease, lease="incorrect"))
    with pytest.raises(CaptureError, match="lease"):
        store.action("finish", dict(lease, lease="é"))
    with pytest.raises(CaptureError, match="Measurements are required"):
        store.action("finish", lease)
    release = now_ns + 1_000
    measured = dict(start_ns=release, completion_ns=release + 300,
                    process_cpu_ns=100, stages=[stage("work", "CPU", release + 10, release + 200, 80)])
    now_ns = release + 500
    with pytest.raises(CaptureError, match="release_ns"):
        store.action("finish", dict(lease, release_ns=opened["opened_ns"], measurements=measured))
    store.action("finish", dict(lease, release_ns=release, measurements=measured))
    with pytest.raises(CaptureError, match="already ended"):
        store.action("finish", dict(lease, measurements=measured))
    export = store.action("convert", dict(tick_us=1000))
    assert "lease" not in export["original"]["jobs"][0]
    assert export["original"]["state"] == "stopped"
    assert (tmp_path / export["artifact"]).is_file()
    assert len(export["tasks"]) == 1
    assert export == store.action("convert", dict(tick_us=1000))
    store.action("start", {})
    with pytest.raises(CaptureError, match="session changed"):
        store.action("begin", dict(begin, launch_ns=now_ns, expected_capture_id=opened["capture_id"]))
    assert store.action("status", {})["jobs"] == []
    assert (tmp_path / export["artifact"]).is_file()


@pytest.mark.parametrize("restart", [False, True])
def test_abandoned_job_does_not_block_next_capture(tmp_path, monkeypatch, restart):
    now_ns = 1_000_000_000
    monkeypatch.setattr(capture, "time", SimpleNamespace(monotonic_ns=lambda: now_ns))
    store = CaptureStore(tmp_path)
    started = store.action("start", {})
    store.action("begin", dict(profile="hard", pid=1, launch_ns=now_ns))
    assert store.action("stop", {})["state"] == "stopping"
    if restart:
        store = CaptureStore(tmp_path)
    else:
        now_ns += capture.LEASE_NS + 1
    stopped = store.action("status", {})
    assert stopped["state"] == "stopped"
    assert stopped["jobs"][0]["status"] == "failed"
    assert ("restarted" if restart else "expiry") in stopped["jobs"][0]["error"]
    with pytest.raises(CaptureError, match="no completed"):
        store.action("convert", dict(tick_us=1000))
    assert store.action("start", {})["capture_id"] != started["capture_id"]


@pytest.mark.skipif(sys.platform != "linux", reason="Requires Linux application clocks and /proc")
def test_linux_workers_register_measure_and_convert(tmp_path):
    with Gateway(0, 1, CaptureStore(tmp_path)) as gateway:
        server = threading.Thread(target=gateway.serve_forever, daemon=True)
        server.start()
        port = gateway.server_port
        try:
            with pytest.raises(CaptureError, match="local workload runner"):
                request(port, "jobs/begin", {"profile": "cpu"})
            request(port, "start", {})
            for profile in ("cpu", "io", "mixed", "hard", "soft", "periodic"):
                subprocess.run([sys.executable, "-B", "-m", "ahs_capture", "run", profile,
                                "--port", str(port), "--data-dir", str(tmp_path)],
                               check=True, timeout=30, capture_output=True)
            assert request(port, "stop", {})["state"] == "stopped"
            export = request(port, "convert", {"tick_us": 1000})
            assert len(export["tasks"]) == 6
            assert [task["criticality"] for task in export["tasks"]] == [
                "unspecified", "unspecified", "unspecified", "hard", "soft", "unspecified",
            ]
            for job in export["original"]["jobs"]:
                assert job["status"] == "completed"
                assert job["registered_ns"] <= job["release_ns"]
                values = job["measurements"]
                validate_measurement(values, job["release_ns"], time.monotonic_ns())
            assert [p["transferred_bytes"] for p in
                    export["original"]["jobs"][1]["measurements"]["stages"]] == [48 * 65_536] * 2
            request(port, "start", {})
            options = ["--port", str(port), "--data-dir", str(tmp_path)]
            subprocess.run([sys.executable, "-B", "-m", "ahs_capture", "run", "cpu", *options],
                           check=True, timeout=30, capture_output=True)
            ready = tmp_path / "interrupt-ready"
            # Block deliberately inside the second worker, after the actual
            # HTTP registration and before it can publish any measurement.
            held_worker = """
import sys, time
from pathlib import Path
from ahs_capture import __main__ as worker
ready = Path(sys.argv.pop(1))
def hold(_profile, _directory):
    ready.touch()
    time.sleep(30)
worker.execute = hold
sys.exit(worker.main())
"""
            process = subprocess.Popen([sys.executable, "-B", "-c", held_worker, str(ready),
                                        "run", "periodic", *options])
            try:
                for _ in range(500):
                    if ready.is_file():
                        break
                    time.sleep(.01)
                else:
                    pytest.fail("Worker did not reach its held stage")
                process.send_signal(signal.SIGTERM)
                assert process.wait(timeout=5) == 130
                assert request(port, "stop", {})["state"] == "stopped"
                repeated = request(port, "convert", {"tick_us": 1000})
                assert len(repeated["tasks"]) < len(repeated["original"]["jobs"])
                assert any(job.get("error") == "worker interrupted"
                           for job in repeated["original"]["jobs"])
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait(timeout=5)
        finally:
            gateway.shutdown()
            server.join(timeout=5)
