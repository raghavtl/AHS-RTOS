"""Benchmark plots (only from real data). Matplotlib optional, CSV fallback always."""

import os
import csv
import math
from typing import Dict, Any, List

class PlotUnavailable(RuntimeError):
    pass

def _pyplot():
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        return plt
    except ImportError as e:
        raise PlotUnavailable("matplotlib not installed; plot data still exported as CSV") from e

def _numeric(value):
    if value in (None, "") or value == "NOT_AVAILABLE":
        return None
    try:
        result = float(value)
    except (TypeError, ValueError):
        return None
    return result if math.isfinite(result) else None

def _sort_key(value):
    numeric = _numeric(value)
    return (0, numeric) if numeric is not None else (1, str(value))

def _grouped_means(results: List[Dict[str,Any]], x_key: str, metric: str):
    # results are benchmark run dicts; x_key is scheduler/cores/profile etc.
    # group by x_key
    from collections import defaultdict
    groups = defaultdict(list)
    for r in results:
        metrics = r.get("metrics")
        if (r.get("valid") is not True or not isinstance(metrics, dict) or
                metrics.get("skipped")):
            continue
        raw_key = r.get(x_key)
        if raw_key in (None, ""):
            continue
        value = _numeric(metrics.get(metric))
        if value is None:
            continue
        groups[str(raw_key)].append(value)
    means = {k: sum(v)/len(v) for k,v in groups.items() if v}
    return means

def _export_data(path: str, data: Dict[str,float], x_label: str, y_label: str):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow([x_label, y_label])
        for k,v in sorted(data.items(), key=lambda item: _sort_key(item[0])):
            w.writerow([k, f"{v:.6f}"])

def scheduler_vs_execution_time(results: List[Dict[str,Any]], outdir: str) -> str:
    means = _grouped_means(results, "scheduler_display", "total_time")
    if not means:
        raise ValueError("no data for scheduler vs execution time")
    _export_data(os.path.join(outdir, "scheduler_vs_time.csv"), means, "scheduler", "mean_total_time")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    labels = list(means.keys())
    values = list(means.values())
    ax.bar(labels, values)
    ax.set_title("Scheduler vs Execution Time (mean total_time)")
    ax.set_xlabel("Scheduler")
    ax.set_ylabel("Mean total time")
    ax.grid(True, axis="y", linestyle=":")
    path = os.path.join(outdir, "scheduler_vs_time.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path

def scheduler_vs_deadline_success(results: List[Dict[str,Any]], outdir: str) -> str:
    means = _grouped_means(results, "scheduler_display", "derived_success_rate_DERIVED")
    if not means:
        raise ValueError("no data for deadline success rate")
    _export_data(os.path.join(outdir, "scheduler_vs_success.csv"), means, "scheduler", "mean_success_rate")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    labels = list(means.keys())
    values = list(means.values())
    ax.bar(labels, values)
    ax.set_title("Scheduler vs Deadline Success Rate")
    ax.set_xlabel("Scheduler")
    ax.set_ylabel("Mean deadline success rate")
    ax.set_ylim(0, 1)
    ax.grid(True, axis="y", linestyle=":")
    path = os.path.join(outdir, "scheduler_vs_success.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path

def scheduler_vs_utilization(results: List[Dict[str,Any]], outdir: str) -> str:
    means = _grouped_means(results, "scheduler_display", "util")
    if not means:
        raise ValueError("no data for scheduler vs utilization")
    _export_data(os.path.join(outdir, "scheduler_vs_util.csv"), means, "scheduler", "mean_utilization")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    labels = list(means.keys())
    values = list(means.values())
    ax.bar(labels, values)
    ax.set_title("Scheduler vs Utilization (mean capacity)")
    ax.set_xlabel("Scheduler")
    ax.set_ylabel("Mean utilization")
    ax.grid(True, axis="y", linestyle=":")
    path = os.path.join(outdir, "scheduler_vs_util.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path

def core_vs_execution_time(results: List[Dict[str,Any]], outdir: str) -> str:
    means = _grouped_means(results, "cores", "total_time")
    if not means:
        raise ValueError("no data for core vs time")
    _export_data(os.path.join(outdir, "core_vs_time.csv"), means, "cores", "mean_total_time")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    items = sorted(means.items(), key=lambda item: _sort_key(item[0]))
    xs = [float(x[0]) for x in items]
    ys = [x[1] for x in items]
    ax.plot(xs, ys, marker="o")
    ax.set_title("Core Count vs Execution Time")
    ax.set_xlabel("Cores")
    ax.set_ylabel("Mean total time")
    ax.grid(True, linestyle=":")
    path = os.path.join(outdir, "core_vs_time.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path

def core_vs_utilization(results: List[Dict[str,Any]], outdir: str) -> str:
    means = _grouped_means(results, "cores", "util")
    if not means:
        raise ValueError("no data for core vs utilization")
    _export_data(os.path.join(outdir, "core_vs_util.csv"), means, "cores", "mean_utilization")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    items = sorted(means.items(), key=lambda item: _sort_key(item[0]))
    xs = [float(x[0]) for x in items]
    ys = [x[1] for x in items]
    ax.plot(xs, ys, marker="o")
    ax.set_title("Core Count vs Utilization")
    ax.set_xlabel("Cores")
    ax.set_ylabel("Mean utilization")
    ax.grid(True, linestyle=":")
    path = os.path.join(outdir, "core_vs_util.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path

def workload_profile_vs_scheduler(results: List[Dict[str,Any]], outdir: str) -> str:
    """Scheduler performance across workload profiles (grouped bar)."""
    from collections import defaultdict
    grouped = defaultdict(list)
    for r in results:
        metrics = r.get("metrics")
        if (r.get("valid") is not True or not isinstance(metrics, dict) or
                metrics.get("skipped")):
            continue
        profile = r.get("profile")
        scheduler = r.get("scheduler_display")
        value = _numeric(metrics.get("total_time"))
        if profile in (None, "") or scheduler in (None, "") or value is None:
            continue
        grouped[(str(profile), str(scheduler))].append(value)
    if not grouped:
        raise ValueError("no data for workload profile vs scheduler")
    profiles = sorted(set(k[0] for k in grouped))
    schedulers = sorted(set(k[1] for k in grouped))
    path_csv = os.path.join(outdir, "profile_vs_scheduler.csv")
    os.makedirs(os.path.dirname(os.path.abspath(path_csv)), exist_ok=True)
    with open(path_csv, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["profile", "scheduler", "mean_total_time"])
        for (profile, sched), vals in sorted(grouped.items()):
            w.writerow([profile, sched, f"{sum(vals)/len(vals):.6f}"])
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(10,6))
    positions = list(range(len(profiles)))
    width = 0.8 / max(1, len(schedulers))
    for idx, sched in enumerate(schedulers):
        x_values = []
        y_values = []
        for profile_index, profile in enumerate(profiles):
            samples = grouped.get((profile, sched))
            if not samples:
                continue
            x_values.append(profile_index + idx * width - 0.4 + width / 2)
            y_values.append(sum(samples) / len(samples))
        if x_values:
            ax.bar(x_values, y_values, width, label=sched)
    ax.set_xticks(positions)
    ax.set_xticklabels(profiles, rotation=20, ha="right")
    ax.set_ylabel("Mean total time")
    ax.set_title("Workload Profile vs Scheduler Performance")
    ax.legend()
    ax.grid(True, axis="y", linestyle=":")
    ax.set_ylim(bottom=0)
    path = os.path.join(outdir, "profile_vs_scheduler.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path
