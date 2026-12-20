"""
Structured dataset generation: CSV rows, JSONL documents, and metadata.

Each row fuses the experiment configuration (requested parameters), the
parsed AHS-RTOS document (measured results), and the validation outcome.
Experiment IDs are deterministic (hash of the canonical configuration) so
identical experiments map to identical rows. The dataset is written only
after a run is executed; a failed experiment is recorded with its failure
reason and an explicit `valid=false`, never silently dropped.
"""

from __future__ import annotations

import csv
import hashlib
import json
import math
import os
from typing import Any, Dict, List, Optional

from .config import RunConfig
from .workloadgen import summarize

COLUMNS = [
    "experiment_id", "mode", "scheduler", "cores", "seed",
    "task_count", "requested_utilization", "actual_utilization",
    "cpu_demand", "io_demand", "workload_source", "exit_code",
    "valid", "skipped", "skip_reason", "total_time", "cpu_busy_time",
    "cpu_idle_time", "capacity_utilization", "all_completed",
    "completed_count", "met_count", "missed_deadlines",
    "total_migrations", "total_steals", "context_switches",
    "preemptions", "queue_mode", "max_ready", "successful_enqueues",
    "edf_status", "rm_status", "gedf_status", "feasibility_verdict",
    "hybrid_valid", "hybrid_policy", "adaptive_scheduler",
    "validation_issues",
]

_PATH_SEP = "_"


def experiment_id(config: RunConfig, seed: Optional[int],
                  workload_hash: str) -> str:
    """Deterministic identifier for one experiment row."""
    key = "%s|%s|%s" % (config.canonical_key(), seed, workload_hash)
    return hashlib.md5(key.encode("utf-8")).hexdigest()[:12]


def workload_hash(text: str) -> str:
    """Deterministic hash of the exact workload file contents."""
    return hashlib.md5(text.encode("utf-8")).hexdigest()[:12]


def row_for(document: Optional[Dict[str, Any]],
            config: RunConfig,
            seed: Optional[int],
            wl_hash: str,
            wl_summary: Dict[str, Any],
            exit_code: int,
            issues: List[str],
            skipped: bool = False,
            skip_reason: str = "",
            source: str = "") -> Dict[str, str]:
    """Build one dataset row from the parsed document (or a failure)."""
    row: Dict[str, str] = {
        "experiment_id": experiment_id(config, seed, wl_hash),
        "mode": config.mode,
        "scheduler": config.scheduler or "",
        "cores": str(config.cores),
        "seed": "" if seed is None else str(seed),
        "task_count": str(wl_summary.get("task_count", "")),
        "requested_utilization": _fmt(config.requested_utilization),
        "actual_utilization": _fmt(wl_summary.get("utilization")),
        "cpu_demand": str(wl_summary.get("total_cpu", "")),
        "io_demand": str(wl_summary.get("total_io", "")),
        "workload_source": source,
        "exit_code": str(exit_code),
        "valid": str(not bool(issues)),
        "skipped": str(skipped),
        "skip_reason": skip_reason,
        "total_time": "", "cpu_busy_time": "", "cpu_idle_time": "",
        "capacity_utilization": "", "all_completed": "",
        "completed_count": "", "met_count": "", "missed_deadlines": "",
        "total_migrations": "", "total_steals": "", "context_switches": "",
        "preemptions": "", "queue_mode": "", "max_ready": "",
        "successful_enqueues": "", "edf_status": "", "rm_status": "",
        "gedf_status": "", "feasibility_verdict": "", "hybrid_valid": "",
        "hybrid_policy": "", "adaptive_scheduler": "",
        "validation_issues": "; ".join(issues),
    }
    if document is None:
        return row
    execution = document["execution"]
    is_skipped = bool(skipped or execution.get("skipped", False))
    row["skipped"] = str(is_skipped)
    if is_skipped:
        row["skip_reason"] = str(execution.get("reason", skip_reason))
    else:
        row.update({
            "total_time": str(execution["total_time"]),
            "cpu_busy_time": str(execution["cpu_busy_time"]),
            "cpu_idle_time": str(execution["cpu_idle_time"]),
            "capacity_utilization": _fmt(
                execution["capacity_utilization"]),
            "all_completed": str(execution["all_completed"]),
            "completed_count": str(len(execution["completions"])),
            "met_count": str(execution["deadlines"]["met_count"]),
            "missed_deadlines": str(execution["deadlines"]["missed"]),
            "total_migrations": str(execution["totals"]["migrations"]),
            "total_steals": str(execution["totals"]["steals"]),
            "context_switches":
                str(execution["totals"]["context_switches"]),
            "preemptions": str(execution["totals"]["preemptions"]),
            "queue_mode": str(execution["queue"]["mode"]),
            "max_ready": str(execution["queue"]["max_ready"]),
            "successful_enqueues":
                str(execution["queue"]["successful_enqueues"]),
        })
    analysis = document["analysis"]
    row["edf_status"] = analysis["edf"]["status"]
    row["rm_status"] = analysis["rm"]["status"]
    if "gedf" in analysis:
        row["gedf_status"] = analysis["gedf"]["status"]
    if "feasibility" in document and document["feasibility"]:
        row["feasibility_verdict"] = document["feasibility"]["verdict"]
    hybrid = document.get("hybrid")
    if hybrid:
        row["hybrid_valid"] = str(hybrid.get("valid", ""))
        row["hybrid_policy"] = hybrid.get("selected_policy", "")
    adaptive = document.get("adaptive")
    if adaptive and "recommendation" in adaptive:
        row["adaptive_scheduler"] = \
            adaptive["recommendation"].get("scheduler", "")
    return row


def _fmt(value: Any) -> str:
    if value is None:
        return ""
    if isinstance(value, float):
        return "%.9f" % value
    return str(value)


def write_dataset(path: str,
                  rows: List[Dict[str, str]],
                  metadata: Dict[str, Any]) -> None:
    """Write the dataset CSV plus JSONL documents if present in metadata."""
    directory = os.path.dirname(os.path.abspath(path))
    os.makedirs(directory, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=COLUMNS)
        writer.writeheader()
        for row in rows:
            writer.writerow({column: row.get(column, "") for column in COLUMNS})

    documents = metadata.pop("documents", [])
    if documents:
        jsonl_path = os.path.splitext(path)[0] + ".jsonl"
        with open(jsonl_path, "w", encoding="utf-8") as handle:
            for document in documents:
                handle.write(json.dumps(document, sort_keys=True) + "\n")
        metadata["jsonl_path"] = jsonl_path

    meta_path = os.path.splitext(path)[0] + ".meta.json"
    metadata["row_count"] = len(rows)
    metadata["columns"] = COLUMNS
    with open(meta_path, "w", encoding="utf-8") as handle:
        json.dump(metadata, handle, indent=2, sort_keys=True)
        handle.write("\n")


def read_rows(path: str) -> List[Dict[str, str]]:
    """Read a dataset CSV into row dicts (no external dependencies)."""
    rows = []
    with open(path, "r", encoding="utf-8", newline="") as handle:
        for row in csv.DictReader(handle):
            rows.append(row)
    return rows


def numeric(row: Dict[str, str], column: str,
            default: float = 0.0) -> float:
    """Read a numeric column safely; missing values become `default`."""
    value = numeric_or_none(row, column)
    return default if value is None else value


def numeric_or_none(row: Dict[str, str],
                    column: str) -> Optional[float]:
    """Return a finite numeric value, or None when the field is unavailable."""
    value = row.get(column)
    if value in ("", None):
        return None
    try:
        result = float(value)
    except (TypeError, ValueError):
        return None
    return result if math.isfinite(result) else None