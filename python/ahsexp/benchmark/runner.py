"""Benchmark runner using REAL AHS-RTOS engine via subprocess."""

import os
import time
import json
import hashlib
from typing import Dict, Any, List, Optional
from dataclasses import dataclass

from .config import BenchmarkConfig
from .generator import generate_for_profile, generate_text, workload_hash, workload_id
from ..workloadgen import summarize as workload_summarize
from ..config import RunConfig
from ..runner import find_binary, run as run_binary
from .. import parser, validate

def _normalize_scheduler(s):
    # Map internal phase ids to public ids, keep public ids unchanged
    mapping = {
        "phase13": "hybrid", "phase14": "hybrid", "phase15": "hybrid",
        "phase16": "gedf", "phase17": "gedf",
        "g-edf": "gedf", "global-edf": "gedf",
    }
    return mapping.get(s, s)

SCHEDULER_MAP = {
    "lowestid": "lowestid",
    "fcfs": "fcfs",
    "sjf": "sjf",
    "priority": "priority",
    "rr": "rr",
    "rr4": "rr4",
    "edf": "edf",
    "rm": "rm",
    "gedf": "gedf",
    "g-edf": "gedf",
    "global-edf": "gedf",
    "hybrid": "hybrid",
    "adaptive": "adaptive",
    "phase15": "phase15",
    "phase16": "phase16",
    "phase17": "phase17",
}

DISPLAY_MAP = {
    "lowestid": "Lowest-ID",
    "fcfs": "FCFS",
    "sjf": "SJF",
    "priority": "Priority",
    "rr": "Round Robin",
    "rr4": "Round Robin (Q=4)",
    "edf": "EDF",
    "rm": "Rate Monotonic",
    "gedf": "G-EDF",
    "adaptive": "Adaptive",
    "hybrid": "Hybrid",
}

def _display(s):
    return DISPLAY_MAP.get(s, s)

def _mode_for_scheduler(scheduler: str, cores: int):
    # Map user scheduler to binary mode
    if scheduler in ("phase15","phase16","phase17","gedf","g-edf","global-edf"):
        # phase15/16/17 already modes with cores
        # gedf maps to phase17
        if scheduler in ("gedf","g-edf","global-edf"):
            return "phase17", cores
        return scheduler, cores
    if scheduler in ("fcfs","sjf","priority","rr","rr4","edf","rm","lowestid","adaptive","hybrid"):
        # single or multicore? For cores>1, use multicore wrapper if not already phase
        # For experiment runner, we use RunConfig with mode=scheduler and cores (if needed)
        return scheduler, cores
    return scheduler, cores

def _metrics_from_document(doc: Dict[str, Any], workload_tasks=None):
    # Use parser validation to ensure document is correct
    execution = doc["execution"]
    if execution.get("skipped"):
        return {
            "total_time": 0, "busy":0,"idle":0,"util":0,"completed":0,"missed":0,"met":0,"all_met":False,
            "migrations":0,"steals":0,"switches":0,"preemptions":0,"queue_mode":"NOT_AVAILABLE","max_ready":0,"enqueues":0,
            "edf_status":"NOT_AVAILABLE","rm_status":"NOT_AVAILABLE","gedf_status":"NOT_AVAILABLE","feasibility":"NOT_AVAILABLE",
            "skipped":True, "skip_reason": execution.get("reason","")
        }
    per_core = execution.get("per_core",[])
    totals = execution.get("totals",{})
    deadlines = execution.get("deadlines",{})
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
        "all_met": deadlines.get("all_met", False),
        "migrations": totals.get("migrations",0),
        "steals": totals.get("steals",0),
        "switches": totals.get("context_switches",0),
        "preemptions": totals.get("preemptions",0),
        "queue_mode": execution["queue"]["mode"],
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
    import tempfile
    workload_dir = os.path.join(config.output_dir, benchmark_id, "workloads")
    os.makedirs(workload_dir, exist_ok=True)
    wl_path = os.path.join(workload_dir, f"{w_id}_{scheduler}_c{cores}.txt")
    with open(wl_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    # Build RunConfig for binary
    # Determine mode/cores/scheduler mapping
    mode, core_count = _mode_for_scheduler(scheduler, cores)
    # For modes that support cores, we need to pass cores; for single-core schedulers, cores may be 1 default; we handle correctly
    # Use RunConfig logic: if mode in _CORE_MODES, append cores; else ignore cores
    # Simpler: we directly use the binary CLI args: "mode cores workload --json" or "mode workload --json"
    # We will use runner helper via RunConfig
    from ..config import RunConfig
    # For schedulers like gedf->phase17, we need workload_file
    # For edf/rm etc single core, we pass workload_file as second arg?
    # Check config behavior: RunConfig(mode, cores, scheduler, workload_file)
    # Let's construct args manually to ensure correctness
    if mode in ("phase15","phase16","phase17"):
        rc = RunConfig(mode=mode, cores=cores, workload_file=wl_path, seed=seed, requested_utilization=config.utilization_target)
    elif mode == "multicore":
        rc = RunConfig(mode="multicore", cores=cores, scheduler=scheduler, workload_file=wl_path)
    elif mode in ("lowestid","fcfs","sjf","priority","rr","rr4","edf","rm","adaptive","hybrid","phase13","phase14"):
        # For these, if cores>1, we need to decide: some modes support cores, others not. For edf etc single core, we still want to test multi-core via binary? But binary for edf is single core only; multicore is separate mode.
        # For benchmark core scaling with edf on multi-core, we should use phase17 for G-EDF, but for plain edf we keep single core.
        # So we just set cores but mode will ignore if not supported; to actually test edf on multiple cores, the engine supports multicore via "multicore 4 edf" mode. Let's handle that.
        if cores != 1:
            # Use multicore wrapper for scheduler experiments on multiple cores except when scheduler is already global
            rc = RunConfig(mode="multicore", cores=cores, scheduler=scheduler, workload_file=wl_path)
        else:
            rc = RunConfig(mode=mode, workload_file=wl_path)
    else:
        # fallback
        rc = RunConfig(mode=mode, workload_file=wl_path)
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
        docs = parser.parse_documents(outcome.stdout)
        doc = docs[0]
        # Validate via validate module
        issues = validate.validate_document(doc, expected_scheduler=None, expected_cores=None, workload_tasks=tasks)
        # But we want to keep analysis; for scheduler we check expected maybe not strict because multicore maps to scheduler id?
        result["valid"] = len(issues)==0
        result["issues"] = issues
        result["metrics"] = _metrics_from_document(doc, tasks)
        result["document"] = doc
        # Stale protection: recompute workload hash and compare to parsed document's workload?
        # The document workload tasks should match generated tasks; check via workload_summarize comparison
        parsed_tasks = doc["workload"]["tasks"]
        # Simple stale check: workload hash of text vs hash of parsed tasks re-serialized? For now compare taskCount
        if len(parsed_tasks) != len(tasks):
            result["stale"] = True
            result["issues"].append("stale: task count mismatch")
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
