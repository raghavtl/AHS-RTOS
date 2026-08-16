"""
AHS-RTOS Phase 18 experiment framework.

Deterministic, dependency-light research harness that drives the REAL
AHS-RTOS C++ simulator (the `--json` protocol) and turns its output into
validated datasets, analyses, and plots. This package never reimplements
scheduling algorithms: every metric comes from the actual execution engine.

Modules:
    config       - experiment configuration and CLI argument construction
    runner       - binary discovery and subprocess execution
    parser       - strict parsing of the Phase 18 JSON protocol
    workloadgen  - deterministic AHS-RTOS workload generation
    validate     - invariant validation of parsed results
    dataset      - structured dataset generation (CSV + JSONL + metadata)
    analysis     - aggregation and comparison statistics
    plots        - visualization from actual dataset rows
    experiments  - experiment presets and orchestration
    verify       - manual verification routine
    main         - command-line interface (python -m ahsexp ...)
"""

__version__ = "1.0.0"
