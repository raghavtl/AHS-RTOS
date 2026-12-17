"""Deterministic scheduler comparison (raw + normalized score)."""

from typing import List, Dict, Any
from collections import defaultdict

def _matched_groups(results, group_key, other_key):
    groups = {run[group_key] for run in results}
    cells = defaultdict(dict)
    for run in results:
        metrics = run.get("metrics", {})
        if not run.get("valid") or run.get("stale") or metrics.get("skipped") or not metrics.get("all_completed", True):
            continue
        cell = tuple(run.get(key) for key in ("profile", "workload_hash", other_key, "seed", "repetition"))
        group = run[group_key]
        entries = cells[cell]
        entries[group] = None if group in entries else run
    matched = defaultdict(list)
    for entries in cells.values():
        if entries.keys() == groups and all(entries.values()):
            for group, run in entries.items():
                matched[group].append(run)
    return matched

def _score_row(row: Dict[str,Any], all_rows: List[Dict[str,Any]]) -> float:
    def max_of(key):
        m = max([r[key] for r in all_rows], default=0)
        return m if m>0 else 1.0
    missesMax = max_of("mean_missed")
    timeMax = max_of("mean_time")
    migrMax = max_of("mean_migrations")
    stealMax = max_of("mean_steals")
    switchMax = max_of("mean_switches")
    utilMax = max_of("mean_util")
    return (40.0 * row["mean_missed"]/missesMax +
            25.0 * row["mean_time"]/timeMax +
            10.0 * row["mean_migrations"]/migrMax +
            10.0 * row["mean_steals"]/stealMax +
            5.0 * row["mean_switches"]/switchMax +
            10.0 * (1.0 - row["mean_util"]/utilMax))

def compare_by_scheduler(results: List[Dict[str,Any]]) -> List[Dict[str,Any]]:
    groups = _matched_groups(results, "scheduler", "cores")
    rows=[]
    for sched, vec in groups.items():
        success_rates = [rate for run in vec
                         if (rate := run["metrics"].get("derived_success_rate_DERIVED")) is not None]
        row = {
            "scheduler": sched,
            "display": vec[0]["scheduler_display"],
            "profile": vec[0]["profile"],
            "cores": vec[0]["cores"],
            "runs": len(vec),
            "mean_time": sum(x["metrics"]["total_time"] for x in vec)/len(vec),
            "mean_missed": sum(x["metrics"]["missed"] for x in vec)/len(vec),
            "mean_util": sum(x["metrics"]["util"] for x in vec)/len(vec),
            "mean_migrations": sum(x["metrics"]["migrations"] for x in vec)/len(vec),
            "mean_steals": sum(x["metrics"]["steals"] for x in vec)/len(vec),
            "mean_switches": sum(x["metrics"]["switches"] for x in vec)/len(vec),
            "mean_success": sum(success_rates) / len(success_rates) if success_rates else None,
        }
        rows.append(row)
    for r in rows:
        r["score"] = _score_row(r, rows)
    best = min([r["score"] for r in rows], default=0)
    for r in rows:
        tol = max(0.02*best, 0.0001)
        if r["mean_missed"]==0 and r["score"] <= best+tol:
            r["suitability"]="BEST"
        elif r["mean_missed"]==0:
            r["suitability"]="SUITABLE"
        elif r["mean_missed"]>0:
            r["suitability"]="UNSUITABLE"
        else:
            r["suitability"]="N/A"
        r["raw_time"] = r["mean_time"]
        r["raw_missed"] = r["mean_missed"]
    rows.sort(key=lambda x: (x["score"], x["scheduler"]))
    return rows

def compare_by_cores(results: List[Dict[str,Any]]) -> List[Dict[str,Any]]:
    groups = _matched_groups(results, "cores", "scheduler")
    rows=[]
    for cores, vec in groups.items():
        row = {
            "cores": cores,
            "scheduler": vec[0]["scheduler"],
            "display": vec[0]["scheduler_display"],
            "profile": vec[0]["profile"],
            "runs": len(vec),
            "mean_time": sum(x["metrics"]["total_time"] for x in vec)/len(vec),
            "mean_util": sum(x["metrics"]["util"] for x in vec)/len(vec),
            "mean_missed": sum(x["metrics"]["missed"] for x in vec)/len(vec),
            "mean_migrations": sum(x["metrics"]["migrations"] for x in vec)/len(vec),
            "mean_steals": sum(x["metrics"]["steals"] for x in vec)/len(vec),
            "mean_switches": sum(x["metrics"]["switches"] for x in vec)/len(vec),
        }
        rows.append(row)
    rows.sort(key=lambda x: x["cores"])
    return rows
