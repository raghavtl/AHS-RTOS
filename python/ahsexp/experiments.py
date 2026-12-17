"""
Experiment presets and orchestration.

Every preset drives the REAL AHS-RTOS binary through the --json protocol,
stores the raw document per run, validates it, and accumulates dataset
rows. Analysis and visualization run over the stored dataset afterwards,
so the measured results and the graphs always agree.
"""

from __future__ import annotations

import os
from typing import Any, Dict, List, Optional, Sequence, Tuple

from . import analysis, dataset, parser, plots, validate
from .config import RunConfig
from .runner import RunOutcome, run as run_binary
from .workloadgen import GenConfig, generate, summarize, write_file


class ExperimentFailure(RuntimeError):
    """A run did not produce a valid, validated experiment result."""


def prepare_workload(outdir: str,
                     gen_config: GenConfig,
                     filename: str = "workload.txt") -> Tuple[str, str, dict]:
    """Generate a deterministic workload file; returns (path, hash, summary)."""
    tasks = generate(gen_config)
    path = os.path.join(outdir, "workloads",
                        "seed%d_%s" % (gen_config.seed, filename))
    write_file(tasks, path)
    with open(path, "r", encoding="utf-8") as handle:
        text = handle.read()
    return path, dataset.workload_hash(text), summarize(tasks)


def run_experiment(binary: str,
                   config: RunConfig,
                   timeout_s: float = 120.0) -> Tuple[Dict[str, Any],
                                                      RunOutcome]:
    """Execute one experiment and return (parsed document, outcome)."""
    outcome = run_binary(binary, config.cli_args(), timeout_s=timeout_s)
    if not outcome.succeeded:
        raise ExperimentFailure(
            "%s failed with exit code %d%s%s" % (
                outcome.command, outcome.exit_code,
                ": " + outcome.stderr.strip()
                if outcome.stderr.strip() else "",
                " (timed out)" if outcome.timed_out else ""))
    documents = parser.parse_documents(outcome.stdout)
    if len(documents) != 1:
        raise ExperimentFailure("%s produced %d documents, expected 1"
                                % (outcome.command, len(documents)))
    return documents[0], outcome


def collect(binary: str,
            configs: Sequence[RunConfig],
            seeds: Sequence[int],
            gen_config: Optional[GenConfig],
            outdir: str,
            timeout_s: float = 120.0,
            source_label: str = "generated") -> Dict[str, Any]:
    """Run configs x seeds, returning dataset rows + raw documents."""
    os.makedirs(outdir, exist_ok=True)
    rows: List[Dict[str, str]] = []
    documents: List[Dict[str, Any]] = []
    for config in configs:
        for seed in seeds:
            wl_summary = {"task_count": "", "total_cpu": "", "total_io": "",
                          "utilization": None}
            wl_hash = ""
            source = source_label
            if gen_config is not None:
                gen = GenConfig(task_count=gen_config.task_count,
                                total_cpu=gen_config.total_cpu,
                                io_fraction=gen_config.io_fraction,
                                real_time=gen_config.real_time,
                                utilization=gen_config.utilization,
                                staggered=gen_config.staggered,
                                seed=seed)
                path, wl_hash, wl_summary = prepare_workload(
                    outdir, gen, "wl_%s.txt" % config.canonical_key()
                    .replace("|", "_"))
                source = path
                config = RunConfig(mode=config.mode, cores=config.cores,
                                   scheduler=config.scheduler,
                                   workload_file=path, seed=seed,
                                   requested_utilization=gen.utilization)
            try:
                document, _outcome = run_experiment(binary, config,
                                                    timeout_s)
            except ExperimentFailure as exc:
                rows.append(dataset.row_for(
                    None, config, seed, wl_hash, wl_summary,
                    exit_code=-1, issues=["command failure: %s" % exc],
                    source=source))
                continue
            issues = validate.validate_document(
                document,
                expected_cores=config.cores,
                workload_tasks=generate(gen) if gen_config is not None
                else None)
            documents.append(document)
            rows.append(dataset.row_for(
                document, config, seed, wl_hash, wl_summary,
                exit_code=0, issues=issues, source=source))
    return {"rows": rows, "documents": documents}


# ---------------------------------------------------------------------------
# Presets
# ---------------------------------------------------------------------------

def scheduler_comparison(binary: str, outdir: str,
                         seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """All single-core schedulers plus adaptive and hybrid on one workload."""
    return collect(binary, [RunConfig(mode=name) for name in (
        "lowestid", "fcfs", "sjf", "priority", "rr", "rr4", "edf", "rm",
        "adaptive", "hybrid")], seeds, None, outdir,
        source_label="examples/workloads/basic_workload.txt")


def core_scale(binary: str, outdir: str,
               modes: Sequence[str] = ("phase15", "phase16", "phase17",
                                       "multicore", "hybrid"),
               cores: Sequence[int] = (1, 2, 4, 8),
               seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """Processor-count sweeps per mode on the default example workload."""
    configs = [RunConfig(mode=mode, cores=count)
               for mode in modes for count in cores]
    return collect(binary, configs, seeds, None, outdir,
                   source_label="examples/workloads/basic_workload.txt")


def task_count_sweep(binary: str, outdir: str,
                     counts: Sequence[int] = (5, 10, 20, 40),
                     utilization: float = 0.6,
                     seeds: Sequence[int] = (42,),
                     modes: Sequence[str] = ("edf", "rm", "sjf")) -> Dict[str, Any]:
    """Generated-workload task-count sweep (real-time tasks)."""
    rows: List[Dict[str, str]] = []
    documents: List[Dict[str, Any]] = []
    for count in counts:
        collected = collect(
            binary,
            [RunConfig(mode=mode) for mode in modes],
            seeds,
            GenConfig(task_count=count, total_cpu=40, real_time=True,
                      utilization=utilization),
            outdir)
        rows.extend(collected["rows"])
        documents.extend(collected["documents"])
    return {"rows": rows, "documents": documents}


def utilization_sweep(binary: str, outdir: str,
                      utilizations: Sequence[float] = (0.2, 0.4, 0.6, 0.8,
                                                       1.0, 1.2),
                      modes: Sequence[str] = ("edf", "rm", "sjf"),
                      seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """Requested-utilization sweep on generated real-time workloads."""
    rows: List[Dict[str, str]] = []
    documents: List[Dict[str, Any]] = []
    for utilization in utilizations:
        collected = collect(
            binary,
            [RunConfig(mode=mode) for mode in modes],
            seeds,
            GenConfig(task_count=8, total_cpu=40, real_time=True,
                      utilization=utilization),
            outdir)
        rows.extend(collected["rows"])
        documents.extend(collected["documents"])
    return {"rows": rows, "documents": documents}


def workload_class_experiment(binary: str, outdir: str,
                              seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """CPU-bound vs I/O-bound vs balanced generated workloads."""
    classes = (
        ("cpu_bound", GenConfig(task_count=6, total_cpu=80, io_fraction=0.0,
                                real_time=True, utilization=0.6)),
        ("io_bound", GenConfig(task_count=6, total_cpu=40, io_fraction=0.6,
                               real_time=True, utilization=0.6)),
        ("balanced", GenConfig(task_count=6, total_cpu=60, io_fraction=0.3,
                               real_time=True, utilization=0.6)),
    )
    rows: List[Dict[str, str]] = []
    documents: List[Dict[str, Any]] = []
    for class_name, gen_config in classes:
        collected = collect(
            binary,
            [RunConfig(mode="edf"), RunConfig(mode="sjf")],
            seeds, gen_config, outdir)
        for row in collected["rows"]:
            row["workload_class"] = class_name
        rows.extend(collected["rows"])
        documents.extend(collected["documents"])
    return {"rows": rows, "documents": documents}


def real_time_experiment(binary: str, outdir: str,
                         seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """Real-time schedulable workload across RT schedulers."""
    return collect(
        binary,
        [RunConfig(mode=mode) for mode in ("edf", "rm")],
        seeds,
        GenConfig(task_count=6, total_cpu=30, real_time=True,
                  utilization=0.5),
        outdir)


def overload_experiment(binary: str, outdir: str,
                        seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """Overloaded workload (U > 1) across schedulers."""
    return collect(
        binary,
        [RunConfig(mode=mode) for mode in ("edf", "rm", "sjf", "rr")],
        seeds,
        GenConfig(task_count=6, total_cpu=60, real_time=True,
                  utilization=1.5),
        outdir)


def rr_quantum_experiment(binary: str, outdir: str,
                          seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """Round-robin quantum comparison (quantum 2 vs quantum 4)."""
    return collect(
        binary,
        [RunConfig(mode="rr"), RunConfig(mode="rr4")],
        seeds, None, outdir,
        source_label="examples/workloads/basic_workload.txt")


def gedf_experiment(binary: str, outdir: str,
                    cores: Sequence[int] = (1, 2, 4, 8),
                    seeds: Sequence[int] = (42,)) -> Dict[str, Any]:
    """Global G-EDF (phase16/17) processor-count experiment."""
    return collect(
        binary,
        [RunConfig(mode="phase16", cores=count) for count in cores] +
        [RunConfig(mode="phase17", cores=count) for count in cores],
        seeds, None, outdir,
        source_label="examples/workloads/basic_workload.txt")