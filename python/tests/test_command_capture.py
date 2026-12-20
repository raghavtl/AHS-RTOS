"""Acceptance checks for locally launched applications and their conversion."""

import gzip
import json
import os
import shutil
import signal
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from types import SimpleNamespace

import pytest

from ahs_capture.__main__ import Gateway, Handler, request, run_jobs
from ahs_capture.capture import CaptureError, CaptureStore, IO_COUNTERS, convert
from ahs_capture.workloads import PROFILES


def application_config():
    return {"priority": 7, "deadline_ms": 50, "period_ms": 100, "criticality": "soft"}


@pytest.mark.parametrize("wait,io_ticks", [(None, 0), (0, 0), (2_000_001, 3)])
def test_convert_command_uses_only_measured_service(wait, io_ticks):
    snapshot = {"capture_id": "sample", "opened_ns": 100, "jobs": [{
        "id": 1, "profile": "command", "status": "completed", "configuration": application_config(),
        "release_ns": 2_003_200,
        "measurements": {"start_ns": 2_003_200, "completion_ns": 40_000_000,
                         "process_cpu_ns": 1_900_000, "block_io_wait_ns": wait,
                         "io_counters": {"read_bytes": 1_048_576}},
    }]}
    export = convert(snapshot, 1000)
    task, = export["tasks"]
    assert task == {"id": 1, "arrival": 2, "deadline": 50, "period": 100, "priority": 7,
                    "criticality": "soft", "wcet": 0,
                    "phases": [{"type": "CPU", "duration": 2}] +
                    ([{"type": "IO", "duration": io_ticks}] if io_ticks else [])}
    conversion, = export["conversion"]
    assert conversion["measurement_model"] == "command_aggregate"
    assert conversion["block_io_wait_ns"] == wait
    assert conversion["observed_deadline_met"] is True
    assert conversion["unmodeled_process_cpu_ns"] == 0


@pytest.mark.skipif(not sys.platform.startswith("linux"), reason="Linux process accounting")
class TestApplications:
    @pytest.fixture
    def gateway(self, tmp_path):
        with Gateway(0, 1, CaptureStore(tmp_path)) as server:
            worker = threading.Thread(target=server.serve_forever, daemon=True)
            worker.start()
            try:
                yield server.server_port
            finally:
                server.shutdown()
                worker.join()

    def launcher(self, gateway, tmp_path, *args):
        return self.cli(gateway, tmp_path, "launch", *args)

    def cli(self, gateway, tmp_path, verb, *args):
        env = {**os.environ, "HTTP_PROXY": "http://127.0.0.1:1", "NO_PROXY": ""}
        return [sys.executable, "-m", "ahs_capture", verb,
                "--port", str(gateway), "--data-dir", str(tmp_path), *args], env

    def run_application(self, gateway, tmp_path, *args):
        command, env = self.launcher(gateway, tmp_path, *args)
        return subprocess.run(command, env=env, capture_output=True, check=True, timeout=10)

    def test_registered_application_terminal_workflow(self, gateway, tmp_path):
        def cli(verb, *args, check=True):
            command, env = self.cli(gateway, tmp_path, verb, *args)
            return subprocess.run(command, env=env, capture_output=True, text=True, check=check, timeout=15)

        work = tmp_path / "work"
        work.mkdir()
        script = ("import os, pathlib; "
                  "print(os.getpid(), pathlib.Path.cwd(), "
                  "sum(1 for n in range(2,12000) if all(n%d for d in range(2,int(n**.5)+1))))")
        manifest = tmp_path / "primes.json"
        record = {"id": "primes", "executable": sys.executable,
                  "arguments": ["-c", script], "cwd": str(work), "releases": 2, **application_config()}
        manifest.write_text(json.dumps(record), encoding="utf-8")
        assert cli("run-app", "primes", check=False).returncode == 1
        assert json.loads(cli("register", str(manifest)).stdout)["id"] == "primes"
        assert cli("register", str(manifest), check=False).returncode == 1
        listed = json.loads(cli("list-apps").stdout)
        assert listed == request(gateway, "applications")["applications"]
        assert set(listed[0]).isdisjoint({"executable", "arguments", "cwd"})
        assert cli("run-app", "primes", check=False).stdout == ""
        with pytest.raises(CaptureError, match="Unknown capture operation"):
            request(gateway, "applications", record)

        assert json.loads(cli("start").stdout)["state"] == "capturing"
        output = [line.split() for line in cli("run-app", "primes").stdout.splitlines()]
        assert len(output) == 2 and all(parts[1:] == [str(work), "1438"] for parts in output)
        jobs = json.loads(cli("stop").stdout)["jobs"]
        assert [job["pid"] for job in jobs] == [int(parts[0]) for parts in output]
        assert [job["release_index"] for job in jobs] == [1, 2]
        assert jobs[0]["invocation"] == jobs[1]["invocation"]
        assert jobs[0]["release_ns"] + 100_000_000 == jobs[1]["scheduled_ns"] <= jobs[1]["release_ns"]
        for job in jobs:
            assert job["application"]["id"] == "primes"
            assert job["configuration"] == application_config()
            assert job["measurements"]["process_cpu_ns"] > 0
            assert job["measurements"]["voluntary_context_switches"] >= 0
            assert job["measurements"]["involuntary_context_switches"] >= 0
        converted = json.loads(cli("convert", "--tick-us", "1000").stdout)
        assert len(converted["tasks"]) == 2
        assert script not in json.dumps(converted)

    def test_invalid_registration_rejects_non_executable_and_bad_paths(self, gateway, tmp_path):
        program = tmp_path / "plain.txt"
        program.write_text("not executable")
        manifest = tmp_path / "invalid.json"
        for fields in ({"id": "../escape"}, {"executable": str(program)}, {"cwd": str(program)},
                       {"arguments": "not an array"}, {"criticality": "hard", "deadline_ms": 0}):
            manifest.write_text(json.dumps({"id": "test-app", "executable": sys.executable, **fields}))
            command, env = self.cli(gateway, tmp_path, "register", str(manifest))
            result = subprocess.run(command, env=env, capture_output=True, timeout=5)
            assert result.returncode == 1 and result.stderr.startswith(b"Capture:")
        assert request(gateway, "applications") == {"applications": []}

    def test_stopping_a_periodic_profile_prevents_future_release(self, gateway, tmp_path, monkeypatch):
        monkeypatch.setitem(PROFILES["periodic"], "period_ms", 1500)
        request(gateway, "start", {})
        args = SimpleNamespace(profile="periodic", releases=2, data_dir=tmp_path, port=gateway)
        with ThreadPoolExecutor() as pool:
            worker = pool.submit(run_jobs, args)
            deadline = time.monotonic() + 4
            while time.monotonic() < deadline:
                jobs = request(gateway, "status")["jobs"]
                if jobs and jobs[0]["status"] == "completed":
                    break
                time.sleep(0.02)
            else:
                pytest.fail("The first periodic release did not complete")
            time.sleep(0.10)
            stopped = request(gateway, "stop", {})
            assert stopped["state"] == "stopped" and len(stopped["jobs"]) == 1
            with pytest.raises(CaptureError, match="Start capture"):
                worker.result(timeout=4)
        assert request(gateway, "status")["jobs"] == stopped["jobs"]

    def test_command_runs_after_registration_and_records_cpu(self, gateway, tmp_path):
        program = (
            "import json, os, time, urllib.request; "
            "opener = urllib.request.build_opener(urllib.request.ProxyHandler({})); "
            f"s = json.load(opener.open('http://127.0.0.1:{gateway}/capture/status')); "
            "assert any(x['pid'] == os.getpid() and x['status'] == 'running' for x in s['jobs']); "
            "start = time.process_time_ns(); "
            "value = sum(i * i for i in range(500000)); "
            "print(os.getpid(), time.process_time_ns() - start)"
        )
        denied = self.launcher(gateway, tmp_path, "--", sys.executable, "-c", "print('executed')")
        result = subprocess.run(denied[0], env=denied[1], capture_output=True, timeout=10)
        assert result.returncode == 1 and result.stdout == b""
        with pytest.raises(CaptureError, match="Unknown capture operation"):
            request(gateway, "launch", {"argv": [sys.executable]})
        state = request(gateway, "start", {})
        with pytest.raises(CaptureError, match="local workload runner"):
            request(gateway, "jobs/begin", {"profile": "command"})
        result = self.run_application(gateway, tmp_path, "--name", "sum-of-squares", "--", sys.executable,
                                      "-c", program)
        pid, independent_cpu_ns = map(int, result.stdout.split())
        job, = request(gateway, "stop", {})["jobs"]
        assert job["pid"] == pid
        assert job["application"] == {"name": "sum-of-squares", "program": os.path.basename(sys.executable)}
        assert program not in str(job)
        measurement = job["measurements"]
        assert state["opened_ns"] <= job["launch_ns"] <= job["registered_ns"] <= job["release_ns"]
        assert measurement["completion_ns"] > job["release_ns"]
        assert independent_cpu_ns <= measurement["process_cpu_ns"]
        assert measurement["exit_status"] == 0

    @pytest.mark.parametrize("options,message", [
        (["--criticality", "hard"], "require a positive deadline"),
        (["--releases", "2"], "require --period-ms"),
    ])
    def test_invalid_command_configuration_cannot_execute(self, gateway, tmp_path, options, message):
        request(gateway, "start", {})
        command, env = self.launcher(gateway, tmp_path, *options, "--", sys.executable, "-c", "print('executed')")
        result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=10)
        assert result.returncode == 1 and result.stdout == "" and message in result.stderr
        assert request(gateway, "stop", {})["jobs"] == []

    @pytest.mark.skipif(not shutil.which("dd") or not shutil.which("gzip"), reason="dd and gzip required")
    def test_real_file_io_compression_and_periodic_configuration(self, gateway, tmp_path):
        source = tmp_path / "file.bin"
        request(gateway, "start", {})
        self.run_application(gateway, tmp_path, "--", "dd", "if=/dev/zero", f"of={source}",
                             "bs=1M", "count=2", "conv=fsync", "status=none")
        result = self.run_application(gateway, tmp_path, "--", "gzip", "-c", str(source))
        assert gzip.decompress(result.stdout) == source.read_bytes()
        self.run_application(gateway, tmp_path, "--name", "periodic", "--priority", "7", "--deadline-ms",
                             "50", "--period-ms", "100", "--criticality", "soft", "--releases", "2",
                             "--", sys.executable, "-c", "import time; time.sleep(0.03)")
        jobs = request(gateway, "stop", {})["jobs"]
        assert all(job["status"] == "completed" for job in jobs)
        assert all(set(job["measurements"]["io_counters"]) == set(IO_COUNTERS) for job in jobs)
        assert jobs[0]["measurements"]["io_counters"]["wchar"] >= source.stat().st_size
        assert jobs[1]["measurements"]["io_counters"]["rchar"] >= source.stat().st_size
        assert jobs[1]["measurements"]["io_counters"]["wchar"] == len(result.stdout)
        assert jobs[3]["release_ns"] - jobs[2]["release_ns"] >= 100_000_000
        assert jobs[2]["configuration"] == jobs[3]["configuration"] == application_config()
        artifact = request(gateway, "convert", {"tick_us": 1000})
        assert artifact["tasks"][2]["criticality"] == "soft"
        assert artifact["tasks"][2]["deadline"] == 50
        assert all(phase["type"] == "CPU" for phase in artifact["tasks"][2]["phases"])
        assert artifact == request(gateway, "convert", {"tick_us": 1000})

    def test_interrupt_during_registration_closes_job_without_releasing_application(
        self, gateway, tmp_path, monkeypatch
    ):
        accepted, send_reply = threading.Event(), threading.Event()
        original = Handler.send_json

        def delay_registration(handler, status, payload):
            if handler.path == "/capture/jobs/begin" and status == 200:
                accepted.set()
                send_reply.wait(timeout=10)
            original(handler, status, payload)

        monkeypatch.setattr(Handler, "send_json", delay_registration)
        request(gateway, "start", {})
        command, env = self.launcher(gateway, tmp_path, "--", sys.executable, "-c", "print('executed')")
        process = subprocess.Popen(command, env=env, stdout=subprocess.PIPE, start_new_session=True)
        try:
            assert accepted.wait(timeout=15)
            assert request(gateway, "stop", {})["state"] == "stopping"
            process.send_signal(signal.SIGTERM)
            # Let the signal arrive before the launcher can read the job lease.
            time.sleep(0.1)
            send_reply.set()
            assert process.communicate(timeout=10)[0] == b""
            assert process.returncode == 130
            state = request(gateway, "status")
            job, = state["jobs"]
            assert job["status"] == "failed" and state["state"] == "stopped"
            assert not os.path.exists(f"/proc/{job['pid']}")
        finally:
            send_reply.set()
            if process.poll() is None:
                process.kill()
                process.communicate(timeout=5)

    @pytest.mark.parametrize("failure", ["exit", "timeout", "interrupt", "not-found"])
    def test_failed_applications_are_preserved_but_not_imported(self, gateway, tmp_path, failure):
        request(gateway, "start", {})
        timeout = "15" if failure == "interrupt" else "1"
        args = ["--timeout", timeout, "--", sys.executable, "-c",
                "raise SystemExit(6)" if failure == "exit" else "import time; time.sleep(20)"]
        if failure == "not-found":
            args = ["--", str(tmp_path / "unknown-program")]
        command, env = self.launcher(gateway, tmp_path, *args)
        with subprocess.Popen(command, env=env, start_new_session=True) as process:
            if failure == "interrupt":
                registration_deadline = time.monotonic() + 15
                while time.monotonic() < registration_deadline:
                    if request(gateway, "status")["jobs"]:
                        break
                    time.sleep(0.01)
                else:
                    pytest.fail("The application did not register")
                assert request(gateway, "stop", {})["state"] == "stopping"
                process.send_signal(signal.SIGTERM)
            assert process.wait(timeout=5) == {"exit": 6, "timeout": 1, "interrupt": 130, "not-found": 127}[failure]
        state = request(gateway, "status") if failure == "interrupt" else request(gateway, "stop", {})
        job, = state["jobs"]
        assert state["state"] == "stopped" and job["status"] == "failed"
        assert not os.path.exists(f"/proc/{job['pid']}")
        if failure == "exit":
            assert job["measurements"]["exit_status"] == 6
        if failure == "not-found":
            assert job["measurements"]["exit_status"] == 127
        if failure == "timeout":
            assert job["measurements"]["exit_status"] == -signal.SIGKILL
            assert job["measurements"]["completion_ns"] - job["release_ns"] >= 1_000_000_000
        with pytest.raises(CaptureError, match="no completed registered jobs"):
            request(gateway, "convert", {"tick_us": 1000})
