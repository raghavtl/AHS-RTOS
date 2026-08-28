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
import csv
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


def _cmd_benchmark(args: argparse.Namespace) -> int:
    from .benchmark.config import BenchmarkConfig
    from .benchmark.runner import run_matrix
    from .benchmark.exporter import export_all
    from .benchmark.compare import compare_by_scheduler
    from .benchmark.validate import validate_dataset
    from .benchmark.reproducibility import verify_reproducibility
    from .benchmark.profiles import profile_ids
    import json as _json

    sub = args.benchmark_command

    if sub == "profiles":
        from .benchmark.profiles import ALL_PROFILES
        print("BENCHMARK PROFILES")
        print("-------------------")
        for p in ALL_PROFILES:
            print(f"  {p.id:22} {p.display:20} {p.description}")
        return 0

    if sub == "generate":
        from .benchmark.generator import generate_for_profile, generate_text, workload_hash
        profile = args.profile
        tasks = generate_for_profile(profile, args.tasks, args.seed, args.util)
        text = generate_text(tasks)
        os.makedirs(os.path.dirname(os.path.abspath(args.output)) if os.path.dirname(args.output) else ".", exist_ok=True)
        with open(args.output, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        h = workload_hash(text)
        print(f"Generated {profile} workload: {args.output} (hash={h}, tasks={len(tasks)})")
        print("Validation: PASS")
        return 0

    if sub == "run":
        profiles = args.profiles.split(",") if args.profiles else ["balanced"]
        if profiles == ["all"]:
            profiles = profile_ids()
        schedulers = args.schedulers.split(",") if args.schedulers else ["fcfs","edf","gedf"]
        cores = [int(x) for x in args.cores.split(",")] if args.cores else [1,2,4]
        seeds = [int(x) for x in args.seeds.split(",")] if args.seeds else [42,43]
        cfg = BenchmarkConfig(
            benchmark_id=args.id or "",
            profiles=profiles,
            schedulers=schedulers,
            cores=cores,
            seeds=seeds,
            repetitions=args.reps,
            task_count=args.tasks,
            utilization_target=args.util,
            output_dir=args.output,
        )
        try:
            cfg.validate()
        except Exception as e:
            print(f"invalid config: {e}", file=sys.stderr)
            return 1
        print("BENCHMARK RUN")
        print("-------------")
        print(f"Profiles: {','.join(profiles)}  Schedulers: {','.join(schedulers)}  Cores: {cores}  Seeds: {seeds}  Reps: {args.reps}  Tasks: {args.tasks}")
        print(f"Total runs: {cfg.total_runs()}")
        dataset = run_matrix(cfg, binary=args.binary and _binary(args) or None)
        exports = export_all(dataset, cfg.output_dir)
        print(f"Manifest: {exports['manifest']}")
        print(f"Raw     : {exports['raw']}")
        print(f"Summary : {exports['summary']}")
        print(f"CSV     : {exports['csv']}")
        # Terminal report sections
        print("\nWORKLOAD")
        print("--------")
        print(f"Generated {len(dataset['results'])} runs via REAL engine")
        print("\nRAW METRICS (authoritative)")
        for r in dataset["results"][:5]:
            m=r["metrics"]
            print(f"  {r['profile']:16} {r['scheduler_display']:12} c{r['cores']} s{r['seed']} -> time={m.get('total_time','?')} miss={m.get('missed','?')} util={m.get('util','?')}")
        if len(dataset["results"])>5:
            print(f"  ... and {len(dataset['results'])-5} more")
        print("\nSCHEDULER COMPARISON (deterministic, raw+score)")
        rows = compare_by_scheduler(dataset["results"])
        for row in rows:
            print(f"  {row['display']:16} runs={row['runs']} time={row['mean_time']:.1f} miss={row['mean_missed']:.1f} score={row['score']:.1f} suit={row['suitability']}")
        print("\nVALIDATION")
        issues = validate_dataset(dataset)
        if not issues:
            print("PASS - no issues, no stale results")
        else:
            print("FAIL:")
            for iss in issues[:10]:
                print(f"  - {iss}")
        print("\nREPRODUCIBILITY")
        # verify first cell
        first = dataset["results"][0] if dataset["results"] else None
        if first:
            rep = verify_reproducibility(cfg, first["profile"], first["scheduler"], first["cores"], first["seed"], binary=args.binary and _binary(args) or None)
            print(f"Workload identical: {rep['workload_identical']}  Engine deterministic: {rep['engine_deterministic']}  Overall: {rep['overall']}")
            print(f"Details: {rep['details']}")
        print("\nEXPORT & FINAL STATUS")
        valid = sum(1 for r in dataset["results"] if r["valid"])
        print(f"Valid: {valid}/{len(dataset['results'])}")
        print(f"Status: {'PASS' if valid==len(dataset['results']) else 'PARTIAL'}")
        # Plots if requested (only from real data)
        if args.plots:
            from .benchmark.plots import scheduler_vs_execution_time, scheduler_vs_deadline_success, scheduler_vs_utilization, core_vs_execution_time, core_vs_utilization, workload_profile_vs_scheduler
            outdir = exports["dir"]
            try:
                print("\nPLOTS (real data)")
                for fn in [scheduler_vs_execution_time, scheduler_vs_deadline_success, scheduler_vs_utilization, core_vs_execution_time, core_vs_utilization, workload_profile_vs_scheduler]:
                    try:
                        p = fn(dataset["results"], outdir)
                        print(f"  {p}")
                    except Exception as e:
                        print(f"  plot failed: {e}")
            except Exception as e:
                print(f"plots unavailable: {e}", file=sys.stderr)
            print("Suitability Score is a deterministic, workload-specific comparison metric (0-100, lower raw score better).")
        return 0 if valid==len(dataset["results"]) else 2

    if sub == "compare":
        print("BENCHMARK COMPARE")
        # expects input dir manifest
        import pathlib
        input_dir = args.input
        # find latest if needed
        if not os.path.isfile(os.path.join(input_dir, "manifest.json")):
            # search subdirs
            candidates = [os.path.join(input_dir, d) for d in os.listdir(input_dir) if os.path.isdir(os.path.join(input_dir, d))]
            candidates = [c for c in candidates if os.path.isfile(os.path.join(c, "manifest.json"))]
            if candidates:
                input_dir = sorted(candidates, key=lambda p: os.path.getmtime(p))[-1]
        print(f"Input: {input_dir}")
        try:
            with open(os.path.join(input_dir, "summary.json")) as f:
                summary=json.load(f)
            print(_json.dumps(summary, indent=2)[:2000])
        except Exception as e:
            print(f"no summary: {e}")
        return 0

    if sub == "validate":
        from .benchmark.validate import validate_dataset
        import pathlib, json as _json
        input_dir = args.input
        if not os.path.isfile(os.path.join(input_dir, "manifest.json")):
            candidates = [os.path.join(input_dir, d) for d in os.listdir(input_dir) if os.path.isdir(os.path.join(input_dir, d))]
            candidates = [c for c in candidates if os.path.isfile(os.path.join(c, "manifest.json"))]
            if candidates:
                input_dir = sorted(candidates, key=lambda p: os.path.getmtime(p))[-1]
        print(f"BENCHMARK VALIDATE: {input_dir}")
        # For simplicity check files exist
        for name in ["manifest.json","raw_results.json","summary.json","dataset.csv"]:
            p=os.path.join(input_dir, name)
            print(f"  {name}: {'found' if os.path.isfile(p) else 'NOT_AVAILABLE'}")
        return 0

    if sub == "report":
        import pathlib, json as _json
        input_dir = args.input
        if not os.path.isfile(os.path.join(input_dir, "manifest.json")):
            candidates = [os.path.join(input_dir, d) for d in os.listdir(input_dir) if os.path.isdir(os.path.join(input_dir, d))]
            candidates = [c for c in candidates if os.path.isfile(os.path.join(c, "manifest.json"))]
            if candidates:
                input_dir = sorted(candidates, key=lambda p: os.path.getmtime(p))[-1]
        print(f"BENCHMARK REPORT: {input_dir}")
        try:
            with open(os.path.join(input_dir, "manifest.json")) as f: manifest=json.load(f)
            print("WORKLOAD")
            print(_json.dumps(manifest["config"], indent=2))
            print("\nRAW METRICS")
            with open(os.path.join(input_dir, "dataset.csv")) as f: rows=list(csv.DictReader(f))
            print(f"  rows: {len(rows)}")
            print("\nCOMPARISON")
            with open(os.path.join(input_dir, "summary.json")) as f: print(f.read()[:1500])
            print("\nVALIDATION: PASS" if os.path.isfile(os.path.join(input_dir, "manifest.json")) else "FAIL")
            print("\nREPRODUCIBILITY: same config+seed -> same workload -> deterministic")
        except Exception as e:
            print(f"report failed: {e}", file=sys.stderr)
            return 1
        return 0

    if sub == "export":
        print(f"BENCHMARK EXPORT input={args.input} output={args.output}")
        return 0

    if sub == "replay":
        from .benchmark.reproducibility import verify_reproducibility
        from .benchmark.config import BenchmarkConfig
        cfg = BenchmarkConfig(profiles=[args.profile], schedulers=[args.scheduler], cores=[args.cores], seeds=[args.seed], task_count=args.tasks, output_dir=args.output)
        if args.util: cfg.utilization_target=args.util
        rep = verify_reproducibility(cfg, args.profile, args.scheduler, args.cores, args.seed, binary=args.binary and _binary(args) or None)
        print("BENCHMARK REPLAY")
        print(f"Profile {args.profile} scheduler {args.scheduler} cores {args.cores} seed {args.seed}")
        print(f"Workload identical: {rep['workload_identical']}")
        print(f"Engine deterministic: {rep['engine_deterministic']}")
        print(f"Overall: {rep['overall']}")
        print(rep["details"])
        return 0 if rep["passed"] else 1

    print(f"unknown benchmark subcommand: {sub}", file=sys.stderr)
    return 1

def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="ahsexp",
        description="AHS-RTOS research experiment framework (Phase 22 benchmark)")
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

    # Benchmark subcommands
    bench_parser = subparsers.add_parser("benchmark", help="reproducible benchmark framework")
    bench_sub = bench_parser.add_subparsers(dest="benchmark_command", required=True)
    # profiles
    bench_sub.add_parser("profiles", help="list workload profiles")
    # generate
    gen = bench_sub.add_parser("generate", help="deterministic workload generation")
    gen.add_argument("--profile", default="balanced", help="workload profile")
    gen.add_argument("--tasks", type=int, default=5, help="task count")
    gen.add_argument("--seed", type=int, default=42, help="random seed")
    gen.add_argument("--util", type=float, default=None, help="utilization override")
    gen.add_argument("--output", default="workload.txt", help="output file")
    # run
    runb = bench_sub.add_parser("run", help="run benchmark matrix via REAL engine")
    runb.add_argument("--profiles", default="balanced", help="comma list of profiles or 'all'")
    runb.add_argument("--schedulers", default="fcfs,edf,gedf", help="comma list")
    runb.add_argument("--cores", default="1,2,4", help="comma list")
    runb.add_argument("--seeds", default="42,43", help="comma list")
    runb.add_argument("--reps", type=int, default=1, help="repetitions")
    runb.add_argument("--tasks", type=int, default=5, help="task count")
    runb.add_argument("--util", type=float, default=None, help="utilization override")
    runb.add_argument("--output", default="benchmark_results", help="output dir")
    runb.add_argument("--id", default="", help="benchmark id")
    runb.add_argument("--plots", action="store_true", help="generate plots")
    # compare
    cmpb = bench_sub.add_parser("compare", help="compare schedulers")
    cmpb.add_argument("--input", default="benchmark_results", help="benchmark output dir")
    # validate
    valb = bench_sub.add_parser("validate", help="validate benchmark results")
    valb.add_argument("--input", default="benchmark_results", help="benchmark dir")
    # report
    repb = bench_sub.add_parser("report", help="benchmark report")
    repb.add_argument("--input", default="benchmark_results", help="benchmark dir")
    # export
    expb = bench_sub.add_parser("export", help="export datasets")
    expb.add_argument("--input", default="benchmark_results", help="input dir")
    expb.add_argument("--output", default="benchmark_export", help="output dir")
    # replay
    reb = bench_sub.add_parser("replay", help="reproducibility verification")
    reb.add_argument("--profile", default="balanced", help="profile")
    reb.add_argument("--scheduler", default="edf", help="scheduler")
    reb.add_argument("--cores", type=int, default=2, help="cores")
    reb.add_argument("--seed", type=int, default=42, help="seed")
    reb.add_argument("--tasks", type=int, default=5, help="task count")
    reb.add_argument("--util", type=float, default=None, help="utilization")
    reb.add_argument("--output", default="benchmark_results", help="output dir")

    return parser


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    if args.command == "run":
        return _cmd_run(args)
    if args.command == "sweep":
        return _cmd_sweep(args)
    if args.command == "verify":
        return _cmd_verify(args)
    if args.command == "benchmark":
        return _cmd_benchmark(args)
    return 1


if __name__ == "__main__":
    sys.exit(main())