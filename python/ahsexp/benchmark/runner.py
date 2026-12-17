"""Benchmark runner using REAL AHS-RTOS engine via subprocess."""

import os
import time
from typing import Dict, Any, List, Optional

from .config import BenchmarkConfig
from .generator import generate_for_profile, generate_text, workload_hash, workload_id
from ..config import RunConfig
from ..runner import find_binary, run as run_binary
from .. import parser, validate

def _normalize_scheduler(s):
    # Map internal phase ids to public ids, keep public ids unchanged
    mapping = {
        "phase13": "hybrid", "phase14": "hybrid", "phase15": "balanced-hybrid",
        "phase16": "gedf", "phase17": "gedf",
        "g-edf": "gedf", "global-edf": "gedf",
    }
    return mapping.get(s, s)

DISPLAY_MAP = {
    "lowestid": "Lowest-ID",
    "fcfs": "FCFS",
    "sjf": "SJF",
    "priority": "Priority",
    "rr": "Round Robin",
    "rr4": "Round Robin (Q=4)",
    "dqrr": "Dynamic Quantum Round Robin",
    "balanced-hybrid": "Hybrid (Balanced)",
    "edf": "EDF",
    "rm": "Rate Monotonic",
    "gedf": "G-EDF",
    "adaptive": "Adaptive",
    "hybrid": "Hybrid",
}

def _display(s):
    return DISPLAY_MAP.get(s, s)

def _metrics_from_document(doc: Dict[str, Any]):
    # Use parser validation to ensure document is correct
    execution = doc["execution"]
    if execution.get("skipped"):
        return {
            "total_time": 0, "busy":0,"idle":0,"util":0,"completed":0,"missed":0,"met":0,"all_met":False,
            "migrations":0,"steals":0,"switches":0,"preemptions":0,"queue_mode":"NOT_AVAILABLE","max_ready":0,"enqueues":0,
            "edf_status":"NOT_AVAILABLE","rm_status":"NOT_AVAILABLE","gedf_status":"NOT_AVAILABLE","feasibility":"NOT_AVAILABLE",
            "skipped":True, "skip_reason": execution.get("reason","")
        }
    totals = execution.get("totals",{})
    deadlines = execution.get("deadlines",{})
    latency = execution.get("latency", {})
    analysis = doc.get("analysis",{})
    # derived metrics computed from authoritative values only
    total_time = execution["total_time"]
    busy = execution["cpu_busy_time"]
    completed = len(execution["completions"])
    missed = deadlines.get("missed",0)
    met = deadlines.get("met_count",0)
    return {
        "total_time": execution["total_time"],
        "busy": busy,
        "idle": execution["cpu_idle_time"],
        "util": execution["capacity_utilization"],
        "all_completed": execution["all_completed"],
        "completed": completed,
        "missed": missed,
        "met": met,
        "assessed_count": deadlines.get("assessed_count", met + missed),
        "turnaround_sum": latency.get("turnaround_sum"),
        "waiting_sum": latency.get("waiting_sum"),
        "response_sum": latency.get("response_sum"),
        "latency_count": latency.get("task_count"),
        "response_count": latency.get("response_count"),
        "all_met": deadlines.get("all_met", False),
        "migrations": totals.get("migrations",0),
        "steals": totals.get("steals",0),
        "switches": totals.get("context_switches",0),
        "preemptions": totals.get("preemptions",0),
        "queue_mode": execution["queue"]["mode"],
        "core_policies": [core.get("policy") for core in execution["per_core"]],
        "max_ready": execution["queue"]["max_ready"],
        "enqueues": execution["queue"]["successful_enqueues"],
        "edf_status": analysis.get("edf",{}).get("status","NOT_AVAILABLE"),
        "rm_status": analysis.get("rm",{}).get("status","NOT_AVAILABLE"),
        "gedf_status": analysis.get("gedf",{}).get("status","NOT_AVAILABLE"),
        "feasibility": doc.get("feasibility",{}).get("verdict","NOT_AVAILABLE"),
        "skipped": False,
        "derived_throughput_DERIVED": (completed/total_time) if total_time>0 else None,
        "derived_success_rate_DERIVED": (met / (met+missed)) if (met+missed)>0 else None,
    }

def run_one(config: BenchmarkConfig, profile: str, scheduler: str, cores: int, seed: int, repetition: int, benchmark_id: str, binary: Optional[str]=None) -> Dict[str,Any]:
    scheduler = _normalize_scheduler(scheduler)
    tasks = generate_for_profile(profile, config.task_count, seed, config.utilization_target if config.utilization_target else None)
    text = generate_text(tasks)
    w_hash = workload_hash(text)
    w_id = workload_id(tasks, seed)
    # Write workload to temp file for binary execution
    workload_dir = os.path.join(config.output_dir, benchmark_id, "workloads")
    os.makedirs(workload_dir, exist_ok=True)
    wl_path = os.path.join(workload_dir, f"{w_id}_{scheduler}_c{cores}.txt")
    with open(wl_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    phase_modes = {"gedf": "phase17", "balanced-hybrid": "phase15"}
    if scheduler in phase_modes:
        rc = RunConfig(mode=phase_modes[scheduler], cores=cores, workload_file=wl_path)
    elif cores > 1:
        rc = RunConfig(mode="multicore", cores=cores, scheduler=scheduler, workload_file=wl_path)
    else:
        rc = RunConfig(mode=scheduler, workload_file=wl_path)
    expected_scheduler = {"adaptive": None, "balanced-hybrid": "hybrid"}.get(scheduler, scheduler)
    # Find binary
    if binary is None:
        binary = find_binary()
    outcome = run_binary(binary, rc.cli_args(), timeout_s=30)
    # Parse
    result = {
        "benchmark_id": benchmark_id,
        "workload_id": w_id,
        "workload_hash": w_hash,
        "profile": profile,
        "scheduler": scheduler,
        "scheduler_display": _display(scheduler),
        "cores": cores,
        "seed": seed,
        "repetition": repetition,
        "task_count": len(tasks),
        "workload_text": text,
        "workload_path": wl_path,
        "exit_code": outcome.exit_code,
        "stdout": outcome.stdout,
        "stderr": outcome.stderr,
        "valid": False,
        "stale": False,
        "issues": [],
        "metrics": {},
        "software_version": "1.0.0",
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
    }
    if outcome.exit_code !=0 or outcome.timed_out:
        result["issues"] = [f"binary exit {outcome.exit_code}: {outcome.stderr[:200]}"]
        result["metrics"] = {"skipped": True, "skip_reason": "binary failure"}
        return result
    try:
        doc, = parser.parse_documents(outcome.stdout)
        issues = validate.validate_document(doc, expected_scheduler=expected_scheduler,
                                            expected_cores=cores, workload_tasks=tasks)
        if doc["execution"].get("skipped"):
            issues.append("engine skipped the benchmark workload")
        else:
            expected_queue = ("global" if scheduler == "gedf" else
                              "per_core" if scheduler == "balanced-hybrid" and cores > 1 else
                              "single" if cores == 1 else "shared")
            if doc["execution"]["queue"]["mode"] != expected_queue:
                issues.append(f"queue mode does not match requested scheduler {scheduler}")
            if not doc["execution"]["all_completed"]:
                issues.append("engine did not complete the benchmark workload")
        if scheduler in phase_modes and doc["mode"] != phase_modes[scheduler]:
            issues.append(f"engine mode does not match requested scheduler {scheduler}")
        if scheduler == "adaptive":
            recommendation = doc.get("adaptive", {}).get("recommendation", {})
            if recommendation.get("scheduler") != doc["scheduler"]:
                issues.append("engine did not execute the adaptive recommendation")
        result["valid"] = not issues
        result["issues"] = issues
        result["metrics"] = _metrics_from_document(doc)
        result["document"] = doc
    except Exception as e:
        result["issues"] = [str(e)]
        result["metrics"] = {"skipped": True, "skip_reason": str(e)}
    return result

def run_matrix(config: BenchmarkConfig, binary: Optional[str]=None) -> Dict[str,Any]:
    config.validate()
    bench_id = config.benchmark_id or f"BM-{int(time.time()*1000)}"
    all_results = []
    for profile in config.effective_profiles():
        for scheduler in config.effective_schedulers():
            for cores in config.effective_cores():
                for seed in config.effective_seeds():
                    for rep in range(config.repetitions):
                        r = run_one(config, profile, scheduler, cores, seed, rep, bench_id, binary=binary)
                        all_results.append(r)
    return {"benchmark_id": bench_id, "config": config, "results": all_results, "generated_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())}
