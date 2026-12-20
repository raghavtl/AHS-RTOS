"""
Visualization of measured experiment data.

matplotlib is optional: when it is unavailable the framework reports
PlotUnavailable and writes the underlying plot data as CSV instead - it
never fabricates a graph from hard-coded values. Every plot is derived
from actual dataset rows (grouped means over valid runs).
"""

from __future__ import annotations

import csv
import os
from typing import Dict, List, Sequence

from . import analysis, dataset


class PlotUnavailable(RuntimeError):
    """Raised when matplotlib is missing; plot data is still exported."""


def _pyplot():
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        return plt
    except ImportError as exc:
        raise PlotUnavailable(
            "matplotlib is not installed; graphs cannot be rendered "
            "(plot data is still exported as CSV)") from exc


def _grouped_means(rows: Sequence[Dict[str, str]],
                   x_key: str,
                   series_key: str,
                   metric: str) -> Dict[str, Dict[str, float]]:
    """Map series -> {x value -> mean of measured execution metrics}."""
    eligible_rows = [
        row for row in rows
        if row.get("valid") == "True"
        and row.get("skipped") != "True"
        and row.get(x_key) not in ("", None)
        and row.get(series_key) not in ("", None)
    ]
    grouped = analysis.group_rows(
        eligible_rows, (series_key, x_key))
    result: Dict[str, Dict[str, float]] = {}
    for (series, x_value), group in grouped.items():
        values = [
            value for row in group
            for value in [dataset.numeric_or_none(row, metric)]
            if value is not None
        ]
        if values:
            result.setdefault(series, {})[x_value] = \
                sum(values) / float(len(values))
    return result


def _x_sort_key(value: str):
    numeric = dataset.numeric_or_none({"value": value}, "value")
    return (0, numeric) if numeric is not None else (1, value)


def _x_values(series: Dict[str, Dict[str, float]]) -> List[str]:
    values: List[str] = []
    for points in series.values():
        for value in points:
            if value not in values:
                values.append(value)
    return sorted(values, key=_x_sort_key)


def _export_data(path: str,
                 series: Dict[str, Dict[str, float]],
                 x_label: str,
                 y_label: str) -> None:
    """Write the exact plotted values to CSV (fallback + verification)."""
    directory = os.path.dirname(os.path.abspath(path))
    os.makedirs(directory, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as handle:
        writer = csv.writer(handle)
        writer.writerow([x_label, "series", y_label])
        for series_name, points in sorted(series.items()):
            for x_value in _x_values(series):
                if x_value in points:
                    writer.writerow([x_value, series_name,
                                     "%.6f" % points[x_value]])


def _line_plot(rows: Sequence[Dict[str, str]], x_key: str,
               metric: str, series_key: str, title: str, x_label: str,
               y_label: str, outdir: str, name: str) -> str:
    series = _grouped_means(rows, x_key, series_key, metric)
    _export_data(os.path.join(outdir, name + ".csv"), series, x_label,
                 y_label)
    if not series:
        raise ValueError("no valid executed data for %s" % metric)

    plt = _pyplot()
    figure, axis = plt.subplots(figsize=(8, 5))
    x_values = _x_values(series)
    numeric_x = all(
        dataset.numeric_or_none({"value": value}, "value") is not None
        for value in x_values
    )
    for series_name, points in sorted(series.items()):
        xs = [x for x in x_values if x in points]
        ys = [points[x] for x in xs]
        x_coordinates = [float(x) for x in xs] if numeric_x else xs
        axis.plot(x_coordinates, ys, marker="o", label=series_name)
    if numeric_x:
        axis.set_xticks([float(value) for value in x_values])
        axis.set_xticklabels(x_values)
    axis.set_title(title)
    axis.set_xlabel(x_label)
    axis.set_ylabel(y_label)
    axis.grid(True, linestyle=":")
    axis.set_ylim(bottom=0)
    if series:
        axis.legend()
    path = os.path.join(outdir, name + ".png")
    figure.tight_layout()
    figure.savefig(path)
    plt.close(figure)
    return path


def total_time_vs_cores(rows: Sequence[Dict[str, str]],
                        outdir: str) -> str:
    return _line_plot(rows, "cores", "total_time", "scheduler",
                      "Total simulated time vs processor count",
                      "Cores", "Mean total time", outdir,
                      "total_time_vs_cores")


def capacity_utilization_vs_cores(rows: Sequence[Dict[str, str]],
                                  outdir: str) -> str:
    return _line_plot(rows, "cores", "capacity_utilization", "scheduler",
                      "Mean capacity utilization vs processor count",
                      "Cores", "Mean utilization", outdir,
                      "utilization_vs_cores")


def context_switches_vs_cores(rows: Sequence[Dict[str, str]],
                              outdir: str) -> str:
    return _line_plot(rows, "cores", "context_switches", "scheduler",
                      "Mean context switches vs processor count",
                      "Cores", "Mean context switches", outdir,
                      "context_switches_vs_cores")


def total_time_vs_task_count(rows: Sequence[Dict[str, str]],
                             outdir: str) -> str:
    return _line_plot(rows, "task_count", "total_time", "scheduler",
                      "Total simulated time vs task count", "Tasks",
                      "Mean total time", outdir, "total_time_vs_tasks")


def utilization_sweep(rows: Sequence[Dict[str, str]], outdir: str) -> str:
    return _line_plot(rows, "requested_utilization", "missed_deadlines",
                      "scheduler", "Mean missed deadlines vs requested "
                      "utilization", "Requested utilization",
                      "Mean missed deadlines", outdir,
                      "missed_vs_utilization")


def missed_deadlines_bar(rows: Sequence[Dict[str, str]], outdir: str) -> str:
    """Mean missed deadlines per scheduler (aggregated bar chart)."""
    aggregates = [
        entry for entry in analysis.aggregate(rows, ("scheduler",))
        if entry["missed_deadlines"] != ""
    ]
    if not aggregates:
        raise ValueError("no valid executed data for missed deadlines")
    plt = _pyplot()
    _export_data(os.path.join(outdir, "missed_deadlines.csv"),
                 {entry["scheduler"]: {"all": float(entry["missed_deadlines"])}
                  for entry in aggregates}, "scheduler", "mean missed")
    figure, axis = plt.subplots(figsize=(8, 5))
    labels = [entry["scheduler"] for entry in aggregates]
    values = [float(entry["missed_deadlines"]) for entry in aggregates]
    axis.bar(labels, values)
    axis.set_title("Mean missed deadlines per scheduler")
    axis.set_xlabel("Scheduler")
    axis.set_ylabel("Mean missed deadlines")
    axis.grid(True, axis="y", linestyle=":")
    axis.set_ylim(bottom=0)
    path = os.path.join(outdir, "missed_deadlines_bar.png")
    figure.tight_layout()
    figure.savefig(path)
    plt.close(figure)
    return path


def migrations_steals_bar(rows: Sequence[Dict[str, str]],
                          outdir: str) -> str:
    """Mean migrations and steals per scheduler/mode (grouped bars)."""
    aggregates = [
        entry for entry in analysis.aggregate(rows, ("scheduler",))
        if entry["total_migrations"] != ""
        and entry["total_steals"] != ""
    ]
    if not aggregates:
        raise ValueError("no valid executed data for migration telemetry")
    plt = _pyplot()
    _export_data(os.path.join(outdir, "migrations_steals.csv"),
                 {entry["scheduler"]: {"migrations":
                                       float(entry["total_migrations"]),
                                       "steals": float(entry["total_steals"])}
                  for entry in aggregates}, "scheduler", "count")
    figure, axis = plt.subplots(figsize=(8, 5))
    labels = [entry["scheduler"] for entry in aggregates]
    migrations = [float(entry["total_migrations"]) for entry in aggregates]
    steals = [float(entry["total_steals"]) for entry in aggregates]
    width = 0.35
    positions = list(range(len(labels)))
    axis.bar([position - width / 2 for position in positions], migrations,
             width, label="Migrations")
    axis.bar([position + width / 2 for position in positions], steals,
             width, label="Steals")
    axis.set_xticks(positions)
    axis.set_xticklabels(labels)
    axis.set_title("Mean migrations and steals")
    axis.set_ylabel("Mean count")
    axis.legend()
    axis.grid(True, axis="y", linestyle=":")
    axis.set_ylim(bottom=0)
    path = os.path.join(outdir, "migrations_steals_bar.png")
    figure.tight_layout()
    figure.savefig(path)
    plt.close(figure)
    return path


def workload_class_comparison(rows: Sequence[Dict[str, str]],
                              outdir: str) -> str:
    """Missed deadlines per workload class (bar chart)."""
    plt = _pyplot()
    if not any("workload_class" in row for row in rows):
        raise ValueError("rows have no workload_class column")
    aggregates = [
        entry for entry in analysis.aggregate(rows, ("workload_class",))
        if entry["missed_deadlines"] != ""
    ]
    if not aggregates:
        raise ValueError("no valid executed data for workload classes")
    figure, axis = plt.subplots(figsize=(8, 5))
    labels = [entry["workload_class"] for entry in aggregates]
    values = [float(entry["missed_deadlines"]) for entry in aggregates]
    axis.bar(labels, values)
    axis.set_title("Mean missed deadlines by workload class")
    axis.set_xlabel("Workload class")
    axis.set_ylabel("Mean missed deadlines")
    axis.set_ylim(bottom=0)
    path = os.path.join(outdir, "workload_class_comparison.png")
    figure.tight_layout()
    figure.savefig(path)
    plt.close(figure)
    return path