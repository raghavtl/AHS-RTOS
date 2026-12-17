"""Export benchmark dataset to manifest, raw, summary, CSV."""

import os
import json
import csv
import time
from typing import Dict, Any, List

def _ensure_dir(path):
    os.makedirs(path, exist_ok=True)

def export_manifest(dataset: Dict[str,Any], outdir: str) -> str:
    _ensure_dir(outdir)
    manifest = {
        "benchmarkId": dataset["benchmark_id"],
        "generatedAt": dataset["generated_at"],
        "softwareVersion": "1.0.0",
        "toolVersion": "22",
        "config": {
            "profiles": dataset["config"].effective_profiles(),
            "schedulers": dataset["config"].effective_schedulers(),
            "cores": dataset["config"].effective_cores(),
            "seeds": dataset["config"].effective_seeds(),
            "taskCount": dataset["config"].task_count,
            "repetitions": dataset["config"].repetitions,
            "baseSeed": dataset["config"].base_seed,
            "totalRuns": dataset["config"].total_runs(),
            "canonical": dataset["config"].canonical(),
        },
        "summary": {
            "totalRuns": len(dataset["results"]),
            "validRuns": sum(1 for r in dataset["results"] if r["valid"]),
            "failedRuns": sum(1 for r in dataset["results"] if not r["valid"]),
        },
        "runs": [
            {
                "workloadId": r["workload_id"],
                "workloadHash": r["workload_hash"],
                "profile": r["profile"],
                "scheduler": r["scheduler"],
                "schedulerDisplay": r["scheduler_display"],
                "cores": r["cores"],
                "seed": r["seed"],
                "repetition": r["repetition"],
                "taskCount": r["task_count"],
                "valid": r["valid"],
                "stale": r["stale"],
            } for r in dataset["results"]
        ]
    }
    path = os.path.join(outdir, "manifest.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2, sort_keys=True)
        f.write("\n")
    return path

def export_raw(dataset: Dict[str,Any], outdir: str) -> str:
    _ensure_dir(outdir)
    _ensure_dir(os.path.join(outdir, "raw"))
    path = os.path.join(outdir, "raw_results.json")
    # Build raw list with metrics and derived marked
    raw_list=[]
    for r in dataset["results"]:
        entry = {
            "benchmarkId": r["benchmark_id"],
            "workloadId": r["workload_id"],
            "workloadHash": r["workload_hash"],
            "profile": r["profile"],
            "scheduler": r["scheduler"],
            "schedulerDisplay": r["scheduler_display"],
            "cores": r["cores"],
            "seed": r["seed"],
            "repetition": r["repetition"],
            "taskCount": r["task_count"],
            "valid": r["valid"],
            "stale": r["stale"],
            "issues": r.get("issues", []),
            "metrics": r["metrics"],
            "softwareVersion": r["software_version"],
            "timestamp": r["timestamp"],
        }
        raw_list.append(entry)
        # per-run raw file
        per_path = os.path.join(outdir, "raw", f"{r['workload_id']}_{r['scheduler']}_c{r['cores']}_s{r['seed']}_r{r['repetition']}.json")
        with open(per_path, "w", encoding="utf-8") as pf:
            json.dump({"workloadText": r["workload_text"], "scheduler": r["scheduler"]}, pf, indent=2)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(raw_list, f, indent=2)
    return path

def export_summary(dataset: Dict[str,Any], outdir: str) -> str:
    _ensure_dir(outdir)
    from .compare import compare_by_scheduler
    comp = compare_by_scheduler(dataset["results"])
    summary = {
        "benchmarkId": dataset["benchmark_id"],
        "schedulerComparison": comp,
    }
    path = os.path.join(outdir, "summary.json")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2)
    return path

def export_csv(dataset: Dict[str,Any], outdir: str) -> str:
    _ensure_dir(outdir)
    path = os.path.join(outdir, "dataset.csv")
    fieldnames = [
        "benchmark_id","workload_id","workload_hash","profile","scheduler","scheduler_display","cores","seed","repetition","task_count",
        "total_time","cpu_busy_time","cpu_idle_time","capacity_utilization","all_completed","completed_count","missed_deadlines","met_count",
        "context_switches","preemptions","migrations","steals","queue_mode","max_ready","successful_enqueues",
        "edf_status","rm_status","gedf_status","feasibility","derived_throughput_DERIVED","derived_success_rate_DERIVED","valid","stale","software_version","timestamp",
        "assessed_count", "turnaround_sum", "waiting_sum", "response_sum", "latency_count", "response_count",
        "core_policies", "execution_skipped", "skip_reason", "issues"
    ]
    with open(path, "w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        for r in dataset["results"]:
            m = r["metrics"]
            writer.writerow({
                "benchmark_id": r["benchmark_id"],
                "workload_id": r["workload_id"],
                "workload_hash": r["workload_hash"],
                "profile": r["profile"],
                "scheduler": r["scheduler"],
                "scheduler_display": r["scheduler_display"],
                "cores": r["cores"],
                "seed": r["seed"],
                "repetition": r["repetition"],
                "task_count": r["task_count"],
                "total_time": m.get("total_time","NOT_AVAILABLE") if not m.get("skipped") else "NOT_AVAILABLE",
                "cpu_busy_time": m.get("busy","NOT_AVAILABLE") if not m.get("skipped") else "NOT_AVAILABLE",
                "cpu_idle_time": m.get("idle","NOT_AVAILABLE") if not m.get("skipped") else "NOT_AVAILABLE",
                "capacity_utilization": m.get("util","NOT_AVAILABLE") if not m.get("skipped") else "NOT_AVAILABLE",
                "all_completed": m.get("all_completed","NOT_AVAILABLE"),
                "completed_count": m.get("completed","NOT_AVAILABLE"),
                "missed_deadlines": m.get("missed","NOT_AVAILABLE"),
                "met_count": m.get("met","NOT_AVAILABLE"),
                "context_switches": m.get("switches","NOT_AVAILABLE"),
                "preemptions": m.get("preemptions","NOT_AVAILABLE"),
                "migrations": m.get("migrations","NOT_AVAILABLE"),
                "steals": m.get("steals","NOT_AVAILABLE"),
                "queue_mode": m.get("queue_mode","NOT_AVAILABLE"),
                "max_ready": m.get("max_ready","NOT_AVAILABLE"),
                "successful_enqueues": m.get("enqueues","NOT_AVAILABLE"),
                "edf_status": m.get("edf_status","NOT_AVAILABLE"),
                "rm_status": m.get("rm_status","NOT_AVAILABLE"),
                "gedf_status": m.get("gedf_status","NOT_AVAILABLE"),
                "feasibility": m.get("feasibility","NOT_AVAILABLE"),
                "derived_throughput_DERIVED": m.get("derived_throughput_DERIVED", "NOT_AVAILABLE") if m.get("derived_throughput_DERIVED") is not None else "NOT_AVAILABLE",
                "derived_success_rate_DERIVED": m.get("derived_success_rate_DERIVED", "NOT_AVAILABLE") if m.get("derived_success_rate_DERIVED") is not None else "NOT_AVAILABLE",
                "valid": r["valid"],
                "stale": r["stale"],
                **{key: m[key] if m.get(key) is not None else "NOT_AVAILABLE"
                   for key in ("assessed_count", "turnaround_sum", "waiting_sum",
                               "response_sum", "latency_count", "response_count")},
                "core_policies": json.dumps(m["core_policies"]) if "core_policies" in m else "NOT_AVAILABLE",
                "execution_skipped": m.get("skipped", "NOT_AVAILABLE"),
                "skip_reason": m.get("skip_reason", ""),
                "issues": "; ".join(r.get("issues", [])),
                "software_version": r["software_version"],
                "timestamp": r["timestamp"],
            })
    return path

def export_all(dataset: Dict[str,Any], outdir: str) -> Dict[str,str]:
    # outdir is expected to be benchmark_results/<benchmarkId>
    base = os.path.join(outdir, dataset["benchmark_id"])
    return {
        "manifest": export_manifest(dataset, base),
        "raw": export_raw(dataset, base),
        "summary": export_summary(dataset, base),
        "csv": export_csv(dataset, base),
        "dir": base,
    }
