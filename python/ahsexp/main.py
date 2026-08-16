"""
Command-line entry point: ``python -m ahsexp ...``.

Commands:
    run    - run one experiment and print its parsed, validated document
    sweep  - run an experiment preset and produce dataset + analysis +
             visualization
    verify - run the manual verification routine (Phase 18 check 12)
"""

from __future__ import annotations

import argparse
import json
import os
import sys

from . import dataset, parser, validate
from .config import RunConfig
from .runner import find_binary


def _binary(args: argparse.Namespace) -> str:
    return find_binary(args.binary)


def _cmd_run(args: argparse.Namespace) -> int:
    from .experiments import run_experiment
    config = RunConfig(mode=args.mode, cores=args.cores,
                       scheduler=args.scheduler,
                       workload_file=args.workload)
    try:
        document, outcome = run_experiment(_binary(args), config,
                                           timeout_s=args.timeout)
    except Exception as exc:  # surfaced clearly, never swallowed
        print("run failed: %s" % exc, file=sys.stderr)
        return 1
    issues = validate.validate_document(
        document, expected_cores=config.cores)
    print(json.dumps(document, indent=2, sort_keys=True))
    if issues:
        print("VALIDATION ISSUES:", file=sys.stderr)
        for issue in issues:
            print("  - %s" % issue, file=sys.stderr)
        return 1
    print("# validation: OK (exit %d)" % outcome.exit_code)
    return 0


def _cmd_sweep(args: argparse.Namespace) -> int:
    from . import analysis, experiments, plots
    binary = _binary(args)
    os.makedirs(args.outdir, exist_ok=True)
    presets = {
        "scheduler": lambda: experiments.scheduler_comparison(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "cores": lambda: experiments.core_scale(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "tasks": lambda: experiments.task_count_sweep(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "utilization": lambda: experiments.utilization_sweep(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "rt": lambda: experiments.realtime_experiment(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "overload": lambda: experiments.overload_experiment(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "hybrid": lambda: experiments.scheduler_comparison(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "multicore": lambda: experiments.core_scale(
            binary, args.outdir, modes=("multicore",),
            seeds=tuple(args.seeds)),
        "gedf": lambda: experiments.gedf_experiment(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "rr": lambda: experiments.rr_quantum_experiment(
            binary, args.outdir, seeds=tuple(args.seeds)),
        "classes": lambda: experiments.workload_class_experiment(
            binary, args.outdir, seeds=tuple(args.seeds)),
    }
    if args.what not in presets:
        print("unknown sweep: %s (choose %s)" % (
            args.what, ", ".join(sorted(presets))), file=sys.stderr)
        return 1
    collected = presets[args.what]()
    rows = collected["rows"]
    valid = [row for row in rows if row["valid"] == "True"]
    failed = len(rows) - len(valid)
    dataset_path = os.path.join(args.outdir, "dataset.csv")
    dataset.write_dataset(dataset_path, rows, {
        "experiment": args.what,
        "binary": binary,
        "seeds": list(args.seeds),
        "documents": collected["documents"],
    })
    summary = analysis.aggregate(rows, ("mode", "scheduler"))
    summary_path = os.path.join(args.outdir, "aggregation.csv")
    analysis.write_aggregation(summary_path, summary, ("mode", "scheduler"))
    print("dataset: %s (%d rows, %d valid, %d failed)"
          % (dataset_path, len(rows), len(valid), failed))
    print("aggregation: %s" % summary_path)
    if args.plots:
        try:
            produced = []
            produced.append(plots.total_time_vs_cores(rows, args.outdir))
            produced.append(plots.capacity_utilization_vs_cores(
                rows, args.outdir))
            produced.append(plots.context_switches_vs_cores(rows,
                                                             args.outdir))
            produced.append(plots.missed_deadlines_bar(rows, args.outdir))
            produced.append(plots.migrations_steals_bar(rows, args.outdir))
            print("plots:")
            for path in produced:
                print("  %s" % path)
        except plots.PlotUnavailable as exc:
            print("plots unavailable: %s" % exc, file=sys.stderr)
    print(analysis.format_table(
        summary[:12],
        ("mode", "scheduler", "runs", "total_time", "missed_deadlines",
         "total_migrations", "total_steals", "context_switches")))
    return 0 if failed == 0 else 2


def _cmd_verify(args: argparse.Namespace) -> int:
    from .verify import format_report, run_verification
    outcome = run_verification(_binary(args), args.outdir)
    report = format_report(outcome)
    print(report)
    report_path = os.path.join(args.outdir, "manual_verification.txt")
    with open(report_path, "w", encoding="utf-8") as handle:
        handle.write(report + "\n")
    return 0 if "OVERALL: PASS" in report else 1


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="ahsexp",
        description="AHS-RTOS Phase 18 research experiment framework")
    parser.add_argument("--binary", default=None,
                        help="path to the AHS-RTOS executable (default: "
                             "AHS_RTOS_BINARY env var, then build dirs)")
    parser.add_argument("--outdir", default="results",
                        help="output directory for datasets and plots")
    subparsers = parser.add_subparsers(dest="command", required=True)

    run_parser = subparsers.add_parser("run", help="run one experiment")
    run_parser.add_argument("--mode", required=True,
                            help="e.g. edf, hybrid, phase15, phase17, "
                                 "multicore")
    run_parser.add_argument("--cores", type=int, default=1)
    run_parser.add_argument("--scheduler", default=None,
                            help="multicore sub-scheduler")
    run_parser.add_argument("--workload", default=None,
                            help="workload file for phase15/16/17")
    run_parser.add_argument("--timeout", type=float, default=120.0)

    sweep_parser = subparsers.add_parser(
        "sweep", help="run an experiment preset")
    sweep_parser.add_argument("what", choices=(
        "scheduler", "cores", "tasks", "utilization", "rt", "overload",
        "hybrid", "multicore", "gedf", "rr", "classes"))
    sweep_parser.add_argument("--seeds", type=int, nargs="+",
                              default=[42])
    sweep_parser.add_argument("--plots", action="store_true",
                              help="render matplotlib graphs")

    verify_parser = subparsers.add_parser(
        "verify", help="run the manual verification routine")
    verify_parser.add_argument("--outdir", default="results/manual")
    return parser


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    if args.command == "run":
        return _cmd_run(args)
    if args.command == "sweep":
        return _cmd_sweep(args)
    if args.command == "verify":
        return _cmd_verify(args)
    return 1


if __name__ == "__main__":
    sys.exit(main())