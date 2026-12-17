"""
AHS-RTOS Phase 22 Benchmark Framework.

Automated benchmark & reproducible experiment framework that systematically
generates deterministic workloads, executes the REAL AHS-RTOS engine,
collects authoritative metrics, validates results and exports research-ready
datasets.

Architecture:
    BenchmarkConfiguration -> Deterministic Workload Generator -> Validation
    -> REAL Engine (binary --json) -> Authoritative Result -> Metric Extraction
    -> Validation -> Dataset -> Comparison/Statistics -> JSON+CSV+Terminal Report

Python package may analyse/export/plot but MUST NOT simulate scheduler.
"""

from .profiles import ALL_PROFILES, profile_ids, get_profile, is_valid_profile
from .config import BenchmarkConfig
from .generator import generate_for_profile, generate_text, workload_hash, workload_id
from .runner import run_matrix, run_one
from .validate import validate_run, validate_dataset
from .compare import compare_by_scheduler, compare_by_cores
from .exporter import export_all, export_manifest, export_csv, export_raw, export_summary
from .reproducibility import verify_reproducibility

__all__ = [
    "ALL_PROFILES", "profile_ids", "get_profile", "is_valid_profile",
    "BenchmarkConfig",
    "generate_for_profile", "generate_text", "workload_hash", "workload_id",
    "run_matrix", "run_one",
    "validate_run", "validate_dataset",
    "compare_by_scheduler", "compare_by_cores",
    "export_all", "export_manifest", "export_csv", "export_raw", "export_summary",
    "verify_reproducibility",
]
