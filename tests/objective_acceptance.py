
"""Run independent acceptance cases against the API from this build.

Run with the API and AHS-CTL executable paths. All generated state is temporary.
"""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import socket
import subprocess
import sys
from threading import Barrier
import tempfile
import time
from urllib.error import HTTPError
from urllib.request import Request, urlopen


def task(task_id, *phases, arrival=0, deadline=0, period=0, priority=0,
         criticality=None, wcet=0):
    spec = {
        "id": task_id, "arrival": arrival, "priority": priority,
        "deadline": deadline, "period": period, "wcet": wcet,
        "phases": [{"type": kind, "duration": duration} for kind, duration in phases],
    }
    if criticality is not None:
        spec["criticality"] = criticality
    return spec


def accept(api, cli):
    with tempfile.TemporaryDirectory(prefix="ahs-acceptance-") as scratch:
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        base = f"http://127.0.0.1:{port}"
        process = subprocess.Popen([api, str(port)], cwd=scratch)

        def request(route, body=None, status=200, address=base):
            payload = None if body is None else json.dumps(body).encode()
            request = Request(address + route, payload, {"Content-Type": "application/json"})
            try:
                response = urlopen(request, timeout=15)
            except HTTPError as error:
                response = error
            with response:
                data = json.load(response)
                assert response.status == status, (route, response.status, data)
                return data

        def trial(tasks, mode="fcfs", cores=1, route="/comparisons/run", status=200, **settings):
            return request(route, {"workload": {"tasks": tasks}, "scheduler": mode,
                                   "cores": cores, **settings}, status)

        try:
            for _ in range(50):
                try:
                    request("/health")
                    break
                except OSError:
                    time.sleep(0.1)
            else:
                raise RuntimeError("Test API did not start")

            cpu = ("CPU", 4)
            io = ("IO", 2)
            for phases, expected in [((cpu, io), "CPU_BOUND"),
                                     ((io, ("CPU", 1)), "IO_BOUND"),
                                     ((io, ("CPU", 2)), "MIXED"),
                                     ((io,), "IO_BOUND")]:
                profile = trial([task(1, *phases)], route="/workloads/classify")["workload"]["classification"]
                assert profile["compute_mix"] == expected, profile

            explicit = [task(1, cpu, deadline=9, period=5, criticality="hard"),
                        task(2, cpu, deadline=7, period=7, criticality="soft"),
                        task(3, cpu, deadline=6, period=6)]
            profile = trial(explicit, route="/workloads/classify")["workload"]["classification"]
            assert profile["type"] == "PERIODIC_REAL_TIME"
            assert [x["deadline_class"] for x in profile["tasks"]] == [
                "HARD_REAL_TIME", "SOFT_REAL_TIME", "UNSPECIFIED"]
            trial([task(1, cpu, criticality="hard")], status=400)
            print("PASS independent compute boundaries and declared criticality")

            measured = [task(1, ("CPU", 3), deadline=3, criticality="hard"),
                        task(2, ("CPU", 1), deadline=1, criticality="soft")]
            for hard, expected in [(1, "fcfs"), (2, "sjf")]:
                for job in measured:
                    job["criticality"] = "hard" if job["id"] == hard else "soft"
                first, second = [trial(measured, name)["execution"] for name in ("fcfs", "sjf")]
                assert (first["hard_deadline_misses"], second["hard_deadline_misses"]) == (
                    (0, 1) if hard == 1 else (1, 0))
                assert ("fcfs" if first["selection_key"] < second["selection_key"] else "sjf") == expected
            print("PASS declared criticality changes measured prioritization")

            changing = [task(1, ("CPU", 8)),
                        task(2, ("CPU", 1), arrival=2, deadline=2, criticality="hard")]
            execution = trial(changing, "hybrid")["execution"]
            assert execution["completions"] == {"1": 9, "2": 3}, execution
            starts = [(e["time"], e["task"], e["dispatch_policy"]) for e in execution["events"]
                      if e["type"] == "CPU"]
            assert starts == [(0, 1, "SJF"), (2, 2, "EDF"), (3, 1, "SJF")], starts
            print("PASS in-run Hybrid switches SJF to EDF and back")

            jobs = [task(i, ("CPU", burst)) for i, burst in enumerate((8, 3, 5), 1)]
            quantum_cases = [
                ("rr", {"quantum": 3}, [(0, 1, 3), (3, 2, 3), (6, 3, 3), (9, 1, 3), (12, 3, 3), (14, 1, 3)],
                 {"1": 16, "2": 6, "3": 14}),
                ("rr4", {}, [(0, 1, 4), (4, 2, 4), (7, 3, 4), (11, 1, 4), (15, 3, 4)],
                 {"1": 15, "2": 7, "3": 16}),
                ("dqrr", {}, [(0, 1, 5), (5, 2, 3), (8, 3, 3), (11, 1, 2), (13, 3, 1), (14, 1, 1), (15, 3, 1)],
                 {"1": 15, "2": 8, "3": 16}),
            ]
            for mode, options, expected_starts, expected_finish in quantum_cases:
                document = trial(jobs, mode, **options)
                run = document["execution"]
                assert run["completions"] == expected_finish
                measured_starts = [
                    (e["time"], e["task"], e["slice_budget"] if mode == "dqrr" else document["quantum"])
                    for e in run["events"] if e["type"] == "CPU"
                ]
                assert measured_starts == expected_starts, (mode, measured_starts)
            trial(jobs, "rr4", status=400, quantum=3)
            trial(jobs, "dqrr", status=400, quantum=3)
            print("PASS configurable RR, fixed RR4 and per-dispatch DQRR budgets")

            for cores in (1, 2, 3, 4, 64):
                run = trial([task(1, ("CPU", 3))], cores=cores)["execution"]
                assert [core["core"] for core in run["per_core"]] == list(range(cores))
                assert (run["cpu_busy_time"], run["cpu_idle_time"]) == (3, (cores - 1) * 3)
                assert run["queue"]["max_ready"] == 1 and run["queue"]["successful_enqueues"] == 1
            for cores in (0, 65):
                trial([task(1, cpu)], cores=cores, status=400)
            moves = trial([task(i, ("CPU", 10)) for i in (4, 8, 12)], "balanced-hybrid", 4)["execution"]
            assert [(e["task"], e["core"], e["target_core"], e["time"]) for e in moves["events"]
                    if e["type"] == "MIGRATED"] == [(4, 0, 1, 0), (8, 0, 2, 0)]
            assert (moves["queue"]["max_ready"], moves["queue"]["successful_enqueues"]) == (3, 5)
            steal = trial([task(2, ("CPU", 3)), task(4, ("CPU", 9), arrival=1)],
                          "balanced-hybrid", 2)["execution"]
            assert [(e["task"], e["core"], e["target_core"], e["time"]) for e in steal["events"]
                    if e["type"] == "STOLEN"] == [(4, 0, 1, 1)]
            alternate_source = [task(3, ("CPU", 20)), task(1, ("CPU", 8)),
                                task(2, ("CPU", 2)), task(4, ("CPU", 3), arrival=1)]
            result = trial(alternate_source, "balanced-hybrid", 3)["execution"]
            movements = [(e["type"], e["task"], e["core"], e["target_core"], e["time"])
                         for e in result["events"] if e["type"] in ("MIGRATED", "STOLEN")]
            assert movements == [("MIGRATED", 4, 1, 2, 1)]
            assert result["completions"] == {"1": 8, "2": 2, "3": 20, "4": 5}
            print("PASS core limits, migration including a busy core with no queued work, and stealing")

            job = task(1, ("CPU", 1), deadline=4, period=4, wcet=9)
            impossible = trial([job], "gedf", 2)
            for policy in ("edf", "rm", "gedf"):
                assert impossible["analysis"][policy]["status"] == "NOT_SCHEDULABLE"
            assert impossible["execution"]["deadlines"]["met_count"] == 1
            assert impossible["analysis"]["gedf"]["utilization"] == 9 / 4
            constrained = trial([task(1, ("CPU", 3), deadline=2, period=10)])
            assert all(constrained["analysis"][p]["status"] == "NOT_SCHEDULABLE" for p in ("edf", "rm"))
            suspended = trial([task(1, ("CPU", 1), ("IO", 1), deadline=4, period=4)], "gedf", 2)
            assert suspended["analysis"]["gedf"]["status"] == "NOT_PROVEN"
            print("PASS analytical budgets and observed deadlines remain independent")

            saved = trial(explicit, "edf", route="/experiments")
            eid = saved["experiment_id"]
            restored = request(f"/experiments/{eid}/result")
            assert restored == saved
            assert request(f"/experiments/{eid}/replay", {})["orderedTraceVerified"]
            print("PASS explicit criticality survives persistence and ordered replay")

            with socket.socket() as listener:
                listener.bind(("127.0.0.1", 0))
                another_port = listener.getsockname()[1]
            peer_address = f"http://127.0.0.1:{another_port}"
            peer = subprocess.Popen([api, str(another_port)], cwd=scratch)
            try:
                for _ in range(50):
                    try:
                        request("/health", address=peer_address)
                        break
                    except OSError:
                        time.sleep(0.1)
                else:
                    raise RuntimeError("Second API did not start")

                barrier = Barrier(2)

                def concurrent_save(address, duration):
                    barrier.wait(timeout=15)
                    return request("/experiments", {"scheduler": "fcfs", "cores": 1,
                                   "workload": {"tasks": [task(1, ("CPU", duration))]}}, address=address)

                with ThreadPoolExecutor(max_workers=2) as pool:
                    a = pool.submit(concurrent_save, base, 3)
                    b = pool.submit(concurrent_save, peer_address, 5)
                    saved_runs = (a.result(), b.result())
                assert saved_runs[0]["experiment_id"] != saved_runs[1]["experiment_id"]
                for record in saved_runs:
                    assert request(f"/experiments/{record['experiment_id']}/result") == record
                print("PASS concurrent experiment storage reserves separate identifiers")
            finally:
                peer.terminate()
                peer.wait()

            command = [cli, "--api-url", base, "--state-dir", str(Path(scratch) / "operator")]
            subprocess.run(command + ["task", "create", "--id", "1", "--arrival", "0",
                                      "--deadline", "4", "--period", "8", "--priority", "0",
                                      "--criticality", "hard", "--phases", "cpu:1"],
                           cwd=scratch, check=True, stdout=subprocess.DEVNULL)
            classified = subprocess.check_output(command + ["workload", "classify"], cwd=scratch, text=True)
            assert "HARD_REAL_TIME" in classified or "1 hard" in classified, classified
            invalid = subprocess.run(command + ["task", "create", "--id", "2", "--arrival", "0",
                                      "--deadline", "4", "--period", "invalid", "--priority", "0",
                                      "--phases", "cpu:1"], cwd=scratch, capture_output=True)
            assert invalid.returncode != 0
            print("PASS terminal criticality and malformed optional value rejection")
        finally:
            process.terminate()
            process.wait()


if __name__ == "__main__":
    accept(*(str(Path(arg).resolve(strict=True)) for arg in sys.argv[1:]))
