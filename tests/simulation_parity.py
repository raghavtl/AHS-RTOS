"""Record comparable simulation cases against a running AHS-RTOS API."""

import argparse
from collections import Counter
import concurrent.futures
from contextlib import contextmanager
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import time
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


def request(base, route, payload=None):
    body = json.dumps(payload).encode() if payload is not None else None
    message = Request(base.rstrip("/") + route, body, headers={"Content-Type": "application/json"})
    with urlopen(message, timeout=35) as reply:
        return json.load(reply)


def verify_measurements(result, tasks, cores):
    trace = result["execution"]
    completions = {int(key): tick for key, tick in trace["completions"].items()}
    assert set(completions) == {task["id"] for task in tasks}
    elapsed = max(completions.values())
    assert trace["total_time"] == elapsed
    demand = Counter()
    for task in tasks:
        for phase in task["phases"]:
            demand[phase["type"]] += phase["duration"]
    cpu, io = demand["CPU"], demand["IO"]
    assert trace["cpu_busy_time"] == cpu
    assert trace["cpu_idle_time"] == cores * elapsed - cpu
    assert abs(trace["capacity_utilization"] - cpu / (cores * elapsed)) <= 5.1e-7
    first_cpu = {}
    for event in trace["events"]:
        if event["type"] == "CPU":
            first_cpu.setdefault(event["task"], event["time"])
    assessed, hard, soft, turnaround, missed, responses = 0, 0, 0, 0, 0, []
    for task in tasks:
        identity = task["id"]
        arrival = task["arrival"]
        turnaround += completions[identity] - arrival
        if identity in first_cpu:
            responses.append(first_cpu[identity] - arrival)
        if task.get("deadline", 0):
            assessed += 1
            lateness = max(0, completions[identity] - arrival - task["deadline"])
            missed += bool(lateness)
            hard += bool(lateness and task.get("criticality") == "hard")
            if task.get("criticality") == "soft":
                soft += lateness
    assert trace["latency"]["turnaround_sum"] == turnaround
    assert trace["latency"]["waiting_sum"] == turnaround - cpu - io
    assert trace["latency"]["response_sum"] == sum(responses)
    assert trace["latency"]["response_count"] == len(responses)
    assert trace["deadlines"]["assessed_count"] == assessed
    assert trace["deadlines"]["met_count"] == assessed - missed
    profile = "IO_BOUND" if io and 2 * cpu <= io else "CPU_BOUND" if cpu >= 2 * io else "MIXED"
    assert result["workload"]["classification"]["compute_mix"] == profile
    response_pair = [max(responses, default=0), sum(responses)]
    ordering = [*response_pair, turnaround] if profile == "IO_BOUND" else [turnaround, *response_pair]
    assert trace["selection_key"] == [hard, missed, soft, *ordering, elapsed, len([
        event for event in trace["events"] if event["type"] == "CPU"
    ])]
    counts = Counter(event["type"] for event in trace["events"])
    assert trace["totals"]["migrations"] == counts["MIGRATED"]
    assert trace["totals"]["steals"] == counts["STOLEN"]


def compare_case(base, catalog, case):
    spec = {"workload": {"tasks": case["tasks"]}, "cores": case["cores"]}
    trials = {}
    for policy in catalog:
        run = dict(spec, scheduler=policy)
        if policy == "rr":
            run["quantum"] = case.get("trial_quantum") or 2
        try:
            result = request(base, "/comparisons/run", run)
        except HTTPError as error:
            raise AssertionError((case["name"], policy, error.read().decode())) from error
        execution = result["execution"]
        assert result["core_count"] == case["cores"] and execution["all_completed"], (case["name"], policy)
        assert [core["core"] for core in execution["per_core"]] == list(range(case["cores"]))
        verify_measurements(result, case["tasks"], case["cores"])
        if policy in {"rr", "rr4", "dqrr"}:
            assert result["quantum"] == {"rr": run.get("quantum"), "rr4": 4, "dqrr": 0}[policy]
        trials[policy] = {key: result.get(key) for key in (
            "mode", "core_count", "quantum", "workload", "execution", "analysis", "schedulability",
        )}
    def rank(policy):
        value = trials[policy]["execution"]
        return (value["selection_key"], not value["applicable_analytic_proof"],
                value["tie_break_priority"], policy)
    winner = min(catalog, key=rank)
    if case["mode"] == "auto":
        assert winner == case["expected"], (case["name"], winner, case["expected"])
    return case["name"], dict(winner=winner, trials=trials)


@contextmanager
def server(endpoint):
    if endpoint.startswith("http://"):
        yield endpoint
        return
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    base = f"http://127.0.0.1:{port}"
    with tempfile.TemporaryDirectory(prefix="ahs-parity-") as scratch:
        process = subprocess.Popen([str(Path(endpoint).resolve()), str(port)], cwd=scratch,
                                   stdout=subprocess.DEVNULL)
        try:
            for _ in range(100):
                try:
                    request(base, "/health")
                    break
                except URLError:
                    if process.poll() is not None:
                        raise RuntimeError(f"API exited with {process.returncode}")
                    time.sleep(0.05)
            else:
                raise RuntimeError("API did not start")
            yield base
        finally:
            process.terminate()
            process.wait(timeout=8)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", help="Initial API address or local AHS-RTOS-API executable")
    parser.add_argument("output", type=Path)
    parser.add_argument("--fixtures", type=Path,
                        default=Path(__file__).with_name("phase1_faculty_workloads.json"))
    args = parser.parse_args()
    cases = json.loads(args.fixtures.read_text(encoding="utf-8-sig"))
    with server(args.base) as base:
        payload = request(base, "/schedulers")
        catalog = [s["id"] for s in payload["schedulers"] + payload["advanced"]]
        with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
            records = dict(pool.map(lambda case: compare_case(base, catalog, case), cases))
    args.output.write_text(json.dumps(records, sort_keys=True, separators=(",", ":")), encoding="utf-8")
    print(f"Recorded {len(records)} workloads × {len(catalog)} policies")


if __name__ == "__main__":
    main()
