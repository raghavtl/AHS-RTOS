import os, tempfile, json, csv, hashlib
import pytest

from ahsexp.benchmark.profiles import ALL_PROFILES, profile_ids, is_valid_profile
from ahsexp.benchmark.generator import generate_for_profile, generate_text, workload_hash, workload_id, config_for_profile
from ahsexp.benchmark.config import BenchmarkConfig
from ahsexp.benchmark.runner import run_one, run_matrix
from ahsexp.benchmark.validate import validate_run, validate_dataset, is_stale
from ahsexp.benchmark.compare import compare_by_scheduler, compare_by_cores
from ahsexp.benchmark.exporter import export_all, export_manifest, export_csv, export_raw
from ahsexp.benchmark.reproducibility import verify_reproducibility
from ahsexp.benchmark import plots

def test_generator_deterministic():
    tasks1 = generate_for_profile("balanced", 5, 42)
    tasks2 = generate_for_profile("balanced", 5, 42)
    assert generate_text(tasks1) == generate_text(tasks2)
    assert workload_hash(generate_text(tasks1)) == workload_hash(generate_text(tasks2))

def test_different_seed():
    t1 = generate_text(generate_for_profile("balanced", 5, 42))
    t2 = generate_text(generate_for_profile("balanced", 5, 43))
    assert t1 != t2

def test_all_profiles():
    required = ["cpu-bound","io-bound","balanced","deadline-sensitive","low-utilization","medium-utilization","high-utilization","overloaded","staggered-arrival","bursty","multicore-balanced","multicore-imbalanced","mixed"]
    for pid in required:
        assert is_valid_profile(pid), pid
        tasks = generate_for_profile(pid, 5, 42)
        assert len(tasks) ==5
        assert "TASK 1" in generate_text(tasks)

def test_profile_validation_invalid():
    assert not is_valid_profile("unknown123")

def test_invalid_config():
    cfg = BenchmarkConfig(profiles=["unknown"], schedulers=["fcfs"], cores=[1], seeds=[42], task_count=3)
    with pytest.raises(ValueError):
        cfg.validate()
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["unknown"], cores=[1], seeds=[42])
    with pytest.raises(ValueError):
        cfg.validate()
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs"], cores=[0], seeds=[42])
    with pytest.raises(ValueError):
        cfg.validate()
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs"], cores=[1], seeds=[42], task_count=0)
    with pytest.raises(ValueError):
        cfg.validate()

def test_task_count_configurable():
    for n in [1,3,8]:
        tasks = generate_for_profile("balanced", n, 42)
        assert len(tasks)==n

def test_utilization_target():
    cfg_low = config_for_profile("low-utilization", 5, 42)
    cfg_high = config_for_profile("high-utilization", 5, 42)
    assert cfg_low.utilization < cfg_high.utilization

def test_single_experiment_real_engine():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs"], cores=[1], seeds=[42], task_count=3, repetitions=1, output_dir=tempfile.mkdtemp())
    result = run_one(cfg, "balanced", "fcfs", 1, 42, 0, "TEST-001")
    assert result["valid"]
    assert not result["metrics"]["skipped"]
    assert result["metrics"]["total_time"]>0
    assert result["workload_hash"] != ""
    assert result["benchmark_id"]=="TEST-001"

def test_scheduler_matrix():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs","sjf","edf"], cores=[1], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    ds = run_matrix(cfg)
    assert len(ds["results"])==3
    for r in ds["results"]:
        assert r["valid"]

def test_core_matrix():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["edf"], cores=[1,2,4], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    ds = run_matrix(cfg)
    assert len(ds["results"])==3
    cores = set(r["cores"] for r in ds["results"])
    assert cores=={1,2,4}

def test_repetitions():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs"], cores=[1], seeds=[42], task_count=3, repetitions=3, output_dir=tempfile.mkdtemp())
    ds = run_matrix(cfg)
    assert len(ds["results"])==3
    # same seed -> same workload hash across reps
    assert ds["results"][0]["workload_hash"] == ds["results"][1]["workload_hash"]

def test_metric_extraction():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["edf"], cores=[1], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    r = run_one(cfg, "balanced", "edf", 1, 42, 0, "TEST")
    m = r["metrics"]
    assert "total_time" in m
    assert "util" in m
    assert "missed" in m
    assert "migrations" in m
    assert "switches" in m
    assert "queue_mode" in m

def test_derived_metrics():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs"], cores=[1], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    r = run_one(cfg, "balanced", "fcfs", 1, 42, 0, "TEST")
    m = r["metrics"]
    assert "derived_throughput_DERIVED" in m
    assert m["derived_throughput_DERIVED"] is not None
    # missing metrics should be NOT_AVAILABLE? Check edf_status present, gedf may be NOT_AVAILABLE for single core edf
    assert m["edf_status"] != "NOT_AVAILABLE"
    # For single core fcfs, gedf should be NOT_AVAILABLE
    assert m["gedf_status"] == "NOT_AVAILABLE"

def test_json_manifest_csv():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs","edf"], cores=[1], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp(), benchmark_id="TEST-JSON-001")
    ds = run_matrix(cfg)
    outdir = tempfile.mkdtemp()
    exports = export_all(ds, outdir)
    assert os.path.isfile(exports["manifest"])
    assert os.path.isfile(exports["raw"])
    assert os.path.isfile(exports["csv"])
    with open(exports["manifest"]) as f:
        man = json.load(f)
    assert man["benchmarkId"]=="TEST-JSON-001"
    assert "profiles" in man["config"]
    with open(exports["csv"]) as f:
        header = f.readline()
    assert "benchmark_id" in header
    assert "DERIVED" in header
    # raw should contain derived
    with open(exports["raw"]) as f:
        raw = json.load(f)
    assert len(raw)==2
    assert "derived_throughput_DERIVED" in raw[0]["metrics"]

def test_stale_protection():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs"], cores=[1], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    r = run_one(cfg, "balanced", "fcfs", 1, 42, 0, "TEST")
    assert not is_stale(r, r["workload_hash"])
    assert is_stale(r, "differenthash")

def test_determinism():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["edf"], cores=[1], seeds=[42], task_count=4, output_dir=tempfile.mkdtemp())
    rep = verify_reproducibility(cfg, "balanced", "edf", 1, 42)
    assert rep["overall"]=="PASS"
    assert rep["workload_identical"]=="PASS"
    assert rep["engine_deterministic"]=="PASS"

def test_plots_real_data():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs","edf"], cores=[1,2], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    ds = run_matrix(cfg)
    results = ds["results"]
    outdir = tempfile.mkdtemp()
    for fn in [plots.scheduler_vs_execution_time, plots.scheduler_vs_deadline_success, plots.scheduler_vs_utilization, plots.core_vs_execution_time, plots.core_vs_utilization, plots.workload_profile_vs_scheduler]:
        p = fn(results, outdir)
        assert os.path.isfile(p)
        # csv should exist alongside
        csv_path = p.replace(".png",".csv")
        assert os.path.isfile(csv_path)

def test_deadline_success_plot_never_uses_deadline_count_as_rate():
    results = [{
        "valid": True,
        "scheduler_display": "EDF",
        "metrics": {
            "skipped": False,
            "derived_success_rate_DERIVED": None,
            "met": 2,
        },
    }]
    with pytest.raises(ValueError, match="deadline success rate"):
        plots.scheduler_vs_deadline_success(results, tempfile.mkdtemp())

def test_compare_preserves_raw():
    cfg = BenchmarkConfig(profiles=["balanced"], schedulers=["fcfs","sjf","edf"], cores=[1], seeds=[42], task_count=3, output_dir=tempfile.mkdtemp())
    ds = run_matrix(cfg)
    rows = compare_by_scheduler(ds["results"])
    assert len(rows)==3
    for r in rows:
        assert "score" in r
        assert "raw_time" in r
        assert r["raw_time"]>0

def test_end_to_end_benchmark():
    cfg = BenchmarkConfig(
        profiles=["cpu-bound","balanced"],
        schedulers=["fcfs","edf","gedf"],
        cores=[1,2],
        seeds=[42,43],
        task_count=4,
        repetitions=1,
        output_dir=tempfile.mkdtemp(),
        benchmark_id="E2E-TEST"
    )
    ds = run_matrix(cfg)
    assert len(ds["results"]) == 2*3*2*2 # profiles * schedulers * cores * seeds
    for r in ds["results"]:
        assert r["valid"]
    exports = export_all(ds, tempfile.mkdtemp())
    assert os.path.isfile(exports["manifest"])
    issues = validate_dataset(ds)
    assert not issues
    rows = compare_by_scheduler(ds["results"])
    assert rows
    # check reproducibility
    rep = verify_reproducibility(cfg, "balanced", "edf", 2, 42)
    assert rep["passed"]
