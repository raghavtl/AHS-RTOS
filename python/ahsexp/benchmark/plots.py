"""Benchmark plots (only from real data). Matplotlib optional, CSV fallback always."""

import os
import csv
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

def _grouped_means(results: List[Dict[str,Any]], x_key: str, metric: str):
    # results are benchmark run dicts; x_key is scheduler/cores/profile etc.
    # group by x_key
    from collections import defaultdict
    groups = defaultdict(list)
    for r in results:
        if not r.get("valid") or r["metrics"].get("skipped"):
            continue
        key = str(r.get(x_key, ""))
        # metric is from metrics dict
        val = r["metrics"].get(metric)
        if val is None or val=="NOT_AVAILABLE":
            continue
        try:
            groups[key].append(float(val))
        except:
            continue
    means = {k: sum(v)/len(v) for k,v in groups.items() if v}
    return means

def _export_data(path: str, data: Dict[str,float], x_label: str, y_label: str):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow([x_label, y_label])
        for k,v in sorted(data.items()):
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
    # use met count or derived success rate
    means = _grouped_means(results, "scheduler_display", "derived_success_rate_DERIVED")
    # fallback to met
    if not means:
        means = _grouped_means(results, "scheduler_display", "met")
    if not means:
        raise ValueError("no data for scheduler vs deadline success")
    _export_data(os.path.join(outdir, "scheduler_vs_success.csv"), means, "scheduler", "mean_success")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    labels = list(means.keys())
    values = list(means.values())
    ax.bar(labels, values)
    ax.set_title("Scheduler vs Deadline Success (mean)")
    ax.set_xlabel("Scheduler")
    ax.set_ylabel("Mean success")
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
    # Need numeric sorted
    _export_data(os.path.join(outdir, "core_vs_time.csv"), means, "cores", "mean_total_time")
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(8,5))
    # sort by int
    items = sorted(means.items(), key=lambda x: int(x[0]))
    xs = [x[0] for x in items]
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
    items = sorted(means.items(), key=lambda x: int(x[0]))
    xs = [x[0] for x in items]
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
    # Group by (profile, scheduler) -> mean total_time
    grouped = defaultdict(list)
    for r in results:
        if not r.get("valid") or r["metrics"].get("skipped"):
            continue
        key = (r["profile"], r["scheduler_display"])
        try:
            grouped[key].append(float(r["metrics"]["total_time"]))
        except:
            continue
    if not grouped:
        raise ValueError("no data for workload profile vs scheduler")
    # Build profile -> scheduler means
    profiles = sorted(set(k[0] for k in grouped))
    schedulers = sorted(set(k[1] for k in grouped))
    # Export CSV
    path_csv = os.path.join(outdir, "profile_vs_scheduler.csv")
    os.makedirs(os.path.dirname(os.path.abspath(path_csv)), exist_ok=True)
    import csv as _csv
    with open(path_csv, "w", newline="", encoding="utf-8") as f:
        w = _csv.writer(f)
        w.writerow(["profile", "scheduler", "mean_total_time"])
        for (profile, sched), vals in sorted(grouped.items()):
            w.writerow([profile, sched, f"{sum(vals)/len(vals):.6f}"])
    plt = _pyplot()
    fig, ax = plt.subplots(figsize=(10,6))
    import numpy as _np
    try:
        import numpy as np
        x = np.arange(len(profiles))
        width = 0.8 / max(1, len(schedulers))
        for idx, sched in enumerate(schedulers):
            vals = []
            for p in profiles:
                vals.append(sum(grouped.get((p, sched), [0])) / max(1, len(grouped.get((p, sched), [1]))))
            ax.bar(x + idx*width - 0.4 + width/2, vals, width, label=sched)
        ax.set_xticks(x)
        ax.set_xticklabels(profiles, rotation=20, ha="right")
        ax.set_ylabel("Mean total time")
        ax.set_title("Workload Profile vs Scheduler Performance")
        ax.legend()
        ax.grid(True, axis="y", linestyle=":")
    except ImportError:
        # fallback without numpy
        for (profile, sched), vals in sorted(grouped.items()):
            ax.bar(f"{profile}:{sched}", sum(vals)/len(vals))
        ax.set_ylabel("Mean total time")
        ax.set_title("Workload Profile vs Scheduler Performance")
    path = os.path.join(outdir, "profile_vs_scheduler.png")
    fig.tight_layout(); fig.savefig(path); plt.close(fig)
    return path
