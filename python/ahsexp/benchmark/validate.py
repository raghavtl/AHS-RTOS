"""Validation of benchmark results (invariants + stale protection)."""

from math import isclose
from typing import List, Dict, Any

def validate_run(run: Dict[str, Any]) -> List[str]:
    issues = list(run.get("issues", []))
    # Additional stale check
    if run.get("stale"):
        issues.append("stale result")
    metrics = run.get("metrics", {})
    # Check invariants
    if not metrics.get("skipped"):
        elapsed = metrics.get("total_time", 0)
        busy = metrics.get("busy", 0)
        idle = metrics.get("idle", 0)
        if elapsed <= 0:
            issues.append("total_time not positive")
        if metrics.get("busy",0) <0 or metrics.get("idle",0)<0:
            issues.append("negative busy/idle")
        cores = run.get("cores",1)
        # capacity utilization bounds
        util = metrics.get("util",0)
        if not 0 <= util <= 1.00001:
            issues.append(f"capacityUtilization out of bounds: {util}")
        if elapsed > 0 and cores > 0:
            capacity = elapsed * cores
            if busy + idle != capacity:
                issues.append("busy + idle does not match CPU capacity")
            if not isclose(util, busy / capacity, rel_tol=1e-5, abs_tol=1e-5):
                issues.append("capacity utilization does not match busy / capacity")
        if metrics.get("missed",0) <0 or metrics.get("missed",0) > run.get("task_count",0):
            issues.append("missed out of range")
    return issues

def validate_dataset(dataset: Dict[str,Any]) -> List[str]:
    issues=[]
    results = dataset.get("results",[])
    seen=set()
    for r in results:
        key = f"{r['profile']}|{r['scheduler']}|{r['cores']}|{r['seed']}|{r['repetition']}"
        if key in seen:
            issues.append(f"duplicate run key: {key}")
        seen.add(key)
        for iss in validate_run(r):
            issues.append(f"{key}: {iss}")
        # stale check via workload hash recomputation would be here
    if not results:
        issues.append("dataset has no runs")
    return issues

def is_stale(run: Dict[str,Any], regenerated_hash: str) -> bool:
    return run.get("workload_hash") != regenerated_hash
