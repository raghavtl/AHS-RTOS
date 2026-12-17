"""
Manual verification routine: reproduces the 17 required Phase 18 manual
checks against the real binary and records PASS/FAIL per item with
evidence. Determined results only; every check either passes with
concrete numbers or fails with the actual mismatch.
"""

from __future__ import annotations

import os
import tempfile
from typing import Dict, List, Sequence

from . import dataset, parser, runner, validate
from .config import RunConfig
from .experiments import collect, prepare_workload, run_experiment
from .workloadgen import GenConfig, generate, write_file

VERIFY_ITEMS = (
    "workload generation",
    "scheduler comparison",
    "1-core experiment",
    "2-core experiment",
    "4-core experiment",
    "8-core experiment",
    "task-count sweep",
    "utilization sweep",
    "real-time workload",
    "overloaded workload",
    "adaptive/hybrid workload",
    "multicore workload",
    "global/G-EDF workload",
    "deterministic repeated experiment",
    "dataset generation",
    "analysis",
    "graph generation",
)


def _check(outcome: Dict[str, str], name: str, passed: bool,
           evidence: str) -> None:
    outcome[name] = "PASS" if passed else "FAIL"
    outcome[name + " evidence"] = evidence


def run_verification(binary: str, outdir: str) -> Dict[str, str]:
    """Execute all manual checks; returns a name -> verdict/evidence map."""
    os.makedirs(outdir, exist_ok=True)
    outcome: Dict[str, str] = {}

    # 1. Workload generation: deterministic file round-trip.
    workdir = os.path.join(outdir, "gen")
    os.makedirs(workdir, exist_ok=True)
    gen = GenConfig(task_count=5, total_cpu=50, io_fraction=0.2,
                    real_time=True, utilization=0.6, seed=7)
    tasks_a = generate(gen)
    path_a, hash_a, summary_a = prepare_workload(workdir, gen)
    tasks_b = generate(gen)
    path_b, hash_b, _summary_b = prepare_workload(workdir, gen)
    identical = tasks_a == tasks_b and hash_a == hash_b
    _check(outcome, "workload generation", identical,
           "same seed -> identical bytes (hash %s), actual U=%.4f"
           % (hash_a, summary_a["utilization"]))
    if not identical:
        return outcome

    # 2. Scheduler comparison on one fixed workload.
    rows = collect(binary, [RunConfig(mode=mode) for mode in (
        "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm")],
        (42,), None, outdir)["rows"]
    passed = len(rows) == 8 and all(row["valid"] == "True" for row in rows)
    _check(outcome, "scheduler comparison", passed,
           "%d/8 validated rows" % len([row for row in rows
                                        if row["valid"] == "True"]))

    # 3-6. Core scaling experiments.
    for cores in (1, 2, 4, 8):
        rows = collect(binary, [RunConfig(mode="phase15", cores=cores)],
                       (42,), None, outdir)["rows"]
        ok = len(rows) == 1 and rows[0]["valid"] == "True"
        _check(outcome, "%d-core experiment" % cores, ok,
               "phase15 %d cores: total_time=%s" % (cores,
                                                    rows[0].get("total_time")))

    # 7. Task-count sweep on generated real-time workloads.
    sweep_rows = []
    for count in (5, 10, 20):
        sweep_rows.extend(collect(
            binary, [RunConfig(mode="edf")], (42,),
            GenConfig(task_count=count, total_cpu=40, real_time=True,
                      utilization=0.6), outdir)["rows"])
    ok = len(sweep_rows) == 3 and \
        all(row["valid"] == "True" for row in sweep_rows)
    _check(outcome, "task-count sweep", ok,
           "5/10/20-task workloads, all validated")

    # 8. Utilization sweep: 0.2 (schedulable), 0.8 (schedulable), 1.2 (overload).
    sweep_rows = []
    for utilization in (0.2, 0.8, 1.2):
        sweep_rows.extend(collect(
            binary, [RunConfig(mode="edf")], (42,),
            GenConfig(task_count=6, total_cpu=40, real_time=True,
                      utilization=utilization), outdir)["rows"])
    statuses = {float(row["requested_utilization"]): row["edf_status"]
                for row in sweep_rows
                if row["requested_utilization"]}
    ok = len(sweep_rows) == 3 and \
        all(row["valid"] == "True" for row in sweep_rows) and \
        statuses.get(0.2) == "SCHEDULABLE" and \
        statuses.get(0.8) == "SCHEDULABLE" and \
        statuses.get(1.2) == "NOT_SCHEDULABLE"
    _check(outcome, "utilization sweep", ok,
           "EDF status per requested U: %s" % statuses)

    # 9. Real-time workload.
    rows = collect(binary, [RunConfig(mode="edf"), RunConfig(mode="rm")],
                   (42,), GenConfig(task_count=6, total_cpu=30,
                                    real_time=True, utilization=0.5),
                   outdir)["rows"]
    ok = all(row["valid"] == "True" for row in rows)
    _check(outcome, "real-time workload", ok,
           "E[edf]=%s E[rm]=%s" % (rows[0]["edf_status"],
                                   rows[1]["edf_status"]))

    # 10. Overloaded workload.
    rows = collect(binary, [RunConfig(mode="edf")],
                   (42,), GenConfig(task_count=6, total_cpu=60,
                                    real_time=True, utilization=1.5),
                   outdir)["rows"]
    ok = rows[0]["valid"] == "True" and rows[0]["edf_status"] == \
        "NOT_SCHEDULABLE"
    _check(outcome, "overloaded workload", ok,
           "U requested 1.5 -> EDF status %s" % rows[0]["edf_status"])

    # 11. Adaptive/hybrid workload.
    rows = collect(binary, [RunConfig(mode="adaptive"),
                            RunConfig(mode="hybrid")], (42,), None,
                   outdir)["rows"]
    ok = all(row["valid"] == "True" for row in rows)
    _check(outcome, "adaptive/hybrid workload", ok,
           "adaptive=%s hybrid=%s" % (rows[0]["adaptive_scheduler"] or "n/a",
                                      rows[1]["hybrid_policy"] or "n/a"))

    # 12. Multicore workload.
    rows = collect(binary, [RunConfig(mode="multicore", cores=2,
                                      scheduler="edf")], (42,), None,
                   outdir)["rows"]
    ok = rows[0]["valid"] == "True" and rows[0]["cores"] == "2"
    _check(outcome, "multicore workload", ok,
           "multicore 2 edf: total_time=%s" % rows[0].get("total_time"))

    # 13. Global/G-EDF workload.
    rows = collect(binary, [RunConfig(mode="phase17", cores=2)], (42,),
                   None, outdir)["rows"]
    ok = rows[0]["valid"] == "True" and rows[0]["gedf_status"] in (
        "SCHEDULABLE", "NOT_PROVEN", "NOT_SCHEDULABLE")
    _check(outcome, "global/G-EDF workload", ok,
           "phase17 2 cores: G-EDF=%s verdict=%s"
           % (rows[0]["gedf_status"], rows[0]["feasibility_verdict"]))

    # 14. Deterministic repeated experiment (byte-identical documents).
    first_doc, _ = run_experiment(binary, RunConfig(mode="hybrid"))
    second_doc, _ = run_experiment(binary, RunConfig(mode="hybrid"))
    import json
    same = json.dumps(first_doc, sort_keys=True) == \
        json.dumps(second_doc, sort_keys=True)
    _check(outcome, "deterministic repeated experiment", same,
           "hybrid --json byte-identical across two runs")

    # 15. Dataset generation + 16. analysis + 17. graphs are performed by
    # the `verify` workflow itself; the CSV + aggregation are written below.
    rows = collect(binary, [RunConfig(mode="edf")], (42,), None, outdir)
    dataset_path = os.path.join(outdir, "dataset.csv")
    dataset.write_dataset(dataset_path, rows["rows"],
                          {"experiment": "manual verification",
                           "binary": binary, "documents": rows["documents"]})
    _check(outcome, "dataset generation",
           os.path.isfile(dataset_path), dataset_path)
    from .analysis import aggregate, write_aggregation
    summary = aggregate(rows["rows"], ("mode", "scheduler"))
    summary_path = os.path.join(outdir, "aggregation.csv")
    write_aggregation(summary_path, summary, ("mode", "scheduler"))
    _check(outcome, "analysis", os.path.isfile(summary_path),
           "%d groups in %s" % (len(summary), summary_path))
    try:
        from . import plots
        png = plots.total_time_vs_cores(rows["rows"], outdir)
        _check(outcome, "graph generation", os.path.isfile(png), png)
    except plots.PlotUnavailable as exc:
        _check(outcome, "graph generation", False, str(exc))

    return outcome


def format_report(outcome: Dict[str, str]) -> str:
    lines = ["AHS-RTOS PHASE 18 MANUAL VERIFICATION", "=" * 42]
    all_pass = True
    for item in VERIFY_ITEMS:
        verdict = outcome.get(item, "MISSING")
        if verdict != "PASS":
            all_pass = False
        lines.append("%-28s %s" % (item, verdict))
        lines.append("  evidence: %s" % outcome.get(item + " evidence", ""))
    lines.append("=" * 42)
    lines.append("OVERALL: %s" % ("PASS" if all_pass else "FAIL"))
    return "\n".join(lines)