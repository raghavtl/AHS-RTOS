"""
Research analysis: aggregation, repeated-experiment statistics, and
scheduler comparison over the measured dataset.

All statistics are computed from stored dataset rows; nothing is
hard-coded. Repeated experiments (multiple seeds) are aggregated with
mean / median / standard deviation. Grouping keys are passed explicitly
so the same machinery serves core sweeps, task-count sweeps, utilization
sweeps, and workload-class comparisons.
"""

from __future__ import annotations

import csv
import math
import os
import statistics
from typing import Any, Callable, Dict, List, Optional, Sequence

from . import dataset

NUMERIC_METRICS = (
    "total_time", "cpu_busy_time", "cpu_idle_time",
    "capacity_utilization", "completed_count", "met_count",
    "missed_deadlines", "total_migrations", "total_steals",
    "context_switches", "preemptions", "max_ready",
    "successful_enqueues", "actual_utilization",
)

_STD_METRICS = ("total_time", "missed_deadlines", "total_migrations",
                "total_steals", "context_switches")
_QUANTILES = (("p95", 95), ("p99", 99))


def group_rows(rows: Sequence[Dict[str, str]],
               keys: Sequence[str]) -> Dict[tuple, List[Dict[str, str]]]:
    """Group rows by the given column values (missing values become '')."""
    groups: Dict[tuple, List[Dict[str, str]]] = {}
    for row in rows:
        group = tuple(row.get(key, "") for key in keys)
        groups.setdefault(group, []).append(row)
    return groups


def aggregate(rows: Sequence[Dict[str, str]],
              keys: Sequence[str]) -> List[Dict[str, Any]]:
    """Aggregate rows per group: count, means, medians, standard deviations.

    The result is a list of dicts suitable for CSV export. Only valid,
    completed executions contribute to statistics. Failed and skipped runs
    have separate counts.
    """
    groups = group_rows(rows, keys)
    summary: List[Dict[str, Any]] = []
    for group, group_rows_ in sorted(groups.items()):
        entry: Dict[str, Any] = dict(zip(keys, group))
        executed = [row for row in group_rows_ if row.get("valid") == "True"
                    and row.get("skipped") != "True"]
        valid_rows = [row for row in executed if row.get("all_completed") == "True"]
        skipped = sum(row.get("valid") == "True" and row.get("skipped") == "True"
                      for row in group_rows_)
        entry["runs"] = len(group_rows_)
        entry["valid_runs"] = len(valid_rows)
        entry["failures"] = len(group_rows_) - len(valid_rows) - skipped
        entry["skipped_runs"] = skipped
        for metric in NUMERIC_METRICS:
            values = [dataset.numeric(row, metric) for row in valid_rows]
            if not values:
                entry[metric] = ""
                entry[metric + "_std"] = ""
                continue
            entry[metric] = "%.6f" % statistics.mean(values)
            entry[metric + "_std"] = "%.6f" % (
                statistics.stdev(values) if len(values) > 1 else 0.0)
        for metric in _STD_METRICS:
            values = sorted(dataset.numeric(row, metric) for row in valid_rows)
            if values:
                entry[metric + "_median"] = "%.6f" % statistics.median(values)
                # Nearest-rank empirical percentiles stay within observed values.
                for label, percentile in _QUANTILES:
                    rank = (len(values) * percentile + 99) // 100
                    entry[f"{metric}_{label}"] = "%.6f" % values[rank - 1]
        assessed_misses = []
        for row in valid_rows:
            met = dataset.numeric(row, "met_count", default=math.nan)
            missed = dataset.numeric(row, "missed_deadlines", default=math.nan)
            if (math.isfinite(met) and math.isfinite(missed)
                    and met >= 0 and missed >= 0 and met + missed > 0):
                assessed_misses.append(missed)
        entry["all_met_ratio"] = ("%.4f" % (assessed_misses.count(0) / len(assessed_misses))
                                  if assessed_misses else "")
        entry["schedulable_edf_ratio"] = _ratio(rows=valid_rows,
                                                column="edf_status",
                                                expected="SCHEDULABLE")
        entry["schedulable_rm_ratio"] = _ratio(rows=valid_rows,
                                               column="rm_status",
                                               expected="SCHEDULABLE")
        entry["verified_ratio"] = _ratio(rows=valid_rows,
                                         column="feasibility_verdict",
                                         expected="VERIFIED")
        summary.append(entry)
    return summary


def _ratio(rows: Sequence[Dict[str, str]], column: str,
           expected: str) -> str:
    if not rows:
        return ""
    matches = sum(1 for row in rows if row.get(column, "") == expected)
    return "%.4f" % (matches / float(len(rows)))


def write_aggregation(path: str, summary: Sequence[Dict[str, Any]],
                      keys: Sequence[str]) -> None:
    """Export the aggregation table to CSV."""
    columns = list(keys) + [
        "runs", "valid_runs", "failures", "skipped_runs",
    ]
    for metric in NUMERIC_METRICS:
        columns.append(metric)
        columns.append(metric + "_std")
    for metric in _STD_METRICS:
        columns.append(metric + "_median")
        columns.extend(f"{metric}_{label}" for label, _ in _QUANTILES)
    for ratio in ("all_met_ratio", "schedulable_edf_ratio",
                  "schedulable_rm_ratio", "verified_ratio"):
        columns.append(ratio)
    directory = os.path.dirname(os.path.abspath(path))
    os.makedirs(directory, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=columns)
        writer.writeheader()
        for entry in summary:
            writer.writerow({column: entry.get(column, "") for column in
                             columns})


def compare(rows: Sequence[Dict[str, str]],
            metric: str,
            group_key: str = "scheduler",
            lower_is_better: bool = True) -> List[Dict[str, Any]]:
    """Rank groups by the mean of one metric over valid runs."""
    aggregates = aggregate(rows, (group_key,))
    ranked = []
    for entry in aggregates:
        value = entry.get(metric)
        if value == "":
            continue
        ranked.append({
            group_key: entry[group_key],
            "runs": entry["valid_runs"],
            "mean_%s" % metric: value,
            "std_%s" % metric: entry.get(metric + "_std", ""),
        })
    ranked.sort(key=lambda item: float(item["mean_%s" % metric]),
                reverse=not lower_is_better)
    return ranked


def format_table(entries: Sequence[Dict[str, Any]],
                 columns: Sequence[str]) -> str:
    """Render a readable aligned table for terminal output."""
    headers = [str(column) for column in columns]
    widths = [len(header) for header in headers]
    for entry in entries:
        for index, column in enumerate(columns):
            widths[index] = max(widths[index],
                                len(str(entry.get(column, ""))))
    lines = ["  ".join(header.ljust(widths[index]) for index, header in
                       enumerate(headers))]
    lines.append("  ".join("-" * width for width in widths))
    for entry in entries:
        lines.append("  ".join(
            str(entry.get(column, "")).ljust(widths[index])
            for index, column in enumerate(columns)))
    return "\n".join(lines)
