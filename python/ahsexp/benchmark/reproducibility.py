"""Reproducibility verification."""

import hashlib
import json
from typing import Dict, Any
from .generator import generate_for_profile, generate_text, workload_hash
from .runner import run_one

def verify_reproducibility(config, profile: str, scheduler: str, cores: int, seed: int, binary=None) -> Dict[str,Any]:
    # Generate twice
    tasks1 = generate_for_profile(profile, config.task_count, seed, config.utilization_target if config.utilization_target else None)
    text1 = generate_text(tasks1)
    h1 = workload_hash(text1)
    tasks2 = generate_for_profile(profile, config.task_count, seed, config.utilization_target if config.utilization_target else None)
    text2 = generate_text(tasks2)
    h2 = workload_hash(text2)
    workload_identical = h1==h2 and text1==text2

    # Engine deterministic: run engine twice same workload
    bench_id = "REPRO-TEST"
    run1 = run_one(config, profile, scheduler, cores, seed, 0, bench_id, binary=binary)
    run2 = run_one(config, profile, scheduler, cores, seed, 0, bench_id, binary=binary)
    def fingerprint(r):
        doc = r.get("document")
        execution = doc.get("execution", {}) if doc else {}
        if (not r.get("valid") or r.get("stale") or execution.get("skipped") is not False
                or execution.get("all_completed") is not True or not execution.get("events")):
            return None
        data = json.dumps(doc, sort_keys=True, separators=(",", ":"))
        return hashlib.sha256(data.encode()).hexdigest()[:12]
    f1 = fingerprint(run1)
    f2 = fingerprint(run2)
    engine_deterministic = (f1 is not None and f1 == f2 and
                            run1["document"] == run2["document"])
    passed = workload_identical and engine_deterministic
    return {
        "verification": "fresh_run_determinism",
        "workload_identical": "PASS" if workload_identical else "FAIL",
        "engine_deterministic": "PASS" if engine_deterministic else "FAIL",
        "overall": "PASS" if passed else "FAIL",
        "passed": passed,
        "hash1": h1,
        "hash2": h2,
        "metrics1": f1,
        "metrics2": f2,
        "details": f"workload {h1} vs {h2}; traces {f1} vs {f2}"
                   + ("; valid execution required on both runs" if f1 is None or f2 is None else ""),
    }
