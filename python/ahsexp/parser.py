"""
Strict parsing of the Phase 18 JSON protocol emitted by AHS-RTOS --json.

The parser never guesses: malformed output, missing required fields, wrong
types, or a schema it does not know raise ParsingError with a precise
message. It is intentionally strict about the fields the Python framework
consumes so that a partial or corrupted document is treated as a failure
of that experiment, never silently converted into zeros.
"""

from __future__ import annotations

import json
from typing import Any, Dict, List

REQUIRED_TOP_LEVEL = ("schema", "program", "mode", "scheduler", "core_count",
                      "workload", "analysis")
REQUIRED_TASK = ("id", "arrival", "priority", "deadline", "period", "wcet",
                 "phases")
REQUIRED_ANALYSIS = ("edf", "rm")
REQUIRED_ANALYSIS_ENTRY = ("valid", "status", "utilization", "bound",
                           "reason")
EXECUTION_KEYS = ("skipped", "total_time", "cpu_busy_time", "cpu_idle_time",
                  "capacity_utilization", "all_completed", "completions",
                  "deadlines", "per_core", "totals", "event_counts", "queue")


class ParsingError(ValueError):
    """A document violated the Phase 18 protocol."""


def _require(condition: bool, message: str) -> None:
    if not condition:
        raise ParsingError(message)


def _require_mapping(value: Any, path: str) -> Dict[str, Any]:
    _require(isinstance(value, dict), "%s must be an object" % path)
    return value


def _require_key(mapping: Dict[str, Any], key: str, path: str) -> Any:
    _require(key in mapping, "%s is missing required field '%s'"
             % (path, key))
    return mapping[key]


def _as_int(value: Any, path: str) -> int:
    _require(isinstance(value, int) and not isinstance(value, bool),
             "%s must be an integer" % path)
    return value


def _as_number(value: Any, path: str) -> float:
    _require(isinstance(value, (int, float)) and not isinstance(value, bool),
             "%s must be a number" % path)
    return float(value)


def _as_bool(value: Any, path: str) -> bool:
    _require(isinstance(value, bool), "%s must be a boolean" % path)
    return value


def _as_string(value: Any, path: str) -> str:
    _require(isinstance(value, str), "%s must be a string" % path)
    return value


def parse_document(text: str) -> Dict[str, Any]:
    """Parse exactly one JSON experiment document from `text`."""
    stripped = text.strip()
    _require(bool(stripped), "empty output: no experiment document produced")
    try:
        document = json.loads(stripped)
    except json.JSONDecodeError as exc:
        raise ParsingError("output is not valid JSON: %s" % exc) from exc
    document = _require_mapping(document, "document")
    _require(_as_int(_require_key(document, "schema", "document"), "schema") == 1,
             "unsupported JSON schema: the Python framework requires schema 1")
    _require(_as_string(_require_key(document, "program", "document"),
                        "program") == "AHS-RTOS",
             "document program is not AHS-RTOS")
    for key in REQUIRED_TOP_LEVEL:
        _require_key(document, key, "document")

    workload = _require_mapping(_require_key(document, "workload", "document"),
                                "workload")
    _as_int(_require_key(workload, "task_count", "workload"), "task_count")
    tasks = _require_key(workload, "tasks", "workload")
    _require(isinstance(tasks, list), "workload.tasks must be an array")
    for index, task in enumerate(tasks):
        task_path = "workload.tasks[%d]" % index
        task = _require_mapping(task, task_path)
        for key in REQUIRED_TASK:
            _require_key(task, key, task_path)
        phases = _require_key(task, "phases", task_path)
        _require(isinstance(phases, list) and len(phases) > 0,
                 "%s.phases must be a non-empty array" % task_path)
        for phase in phases:
            phase = _require_mapping(phase, task_path + ".phases[]")
            _require_key(phase, "type", task_path + ".phases[]")
            _require_key(phase, "duration", task_path + ".phases[]")

    analysis = _require_mapping(_require_key(document, "analysis", "document"),
                                "analysis")
    for policy in REQUIRED_ANALYSIS:
        entry = _require_key(analysis, policy, "analysis")
        entry = _require_mapping(entry, "analysis." + policy)
        for key in REQUIRED_ANALYSIS_ENTRY:
            _require_key(entry, key, "analysis." + policy)

    execution = _require_key(document, "execution", "document")
    execution = _require_mapping(execution, "execution")
    skipped = _as_bool(_require_key(execution, "skipped", "execution"),
                       "execution.skipped")
    if skipped:
        _require_key(execution, "reason", "execution")
    else:
        for key in EXECUTION_KEYS:
            if key != "skipped":
                _require_key(execution, key, "execution")
        deadlines = _require_mapping(
            _require_key(execution, "deadlines", "execution"), "deadlines")
        for key in ("tasks", "all_met", "met_count", "missed"):
            _require_key(deadlines, key, "execution.deadlines")
        per_core = _require_key(execution, "per_core", "execution")
        _require(isinstance(per_core, list), "execution.per_core must be an "
                 "array")
        for index, core in enumerate(per_core):
            core_path = "execution.per_core[%d]" % index
            core = _require_mapping(core, core_path)
            for key in ("core", "busy", "idle", "utilization", "tasks",
                        "context_switches", "preemptions", "migrations",
                        "steals"):
                _require_key(core, key, core_path)
        totals = _require_mapping(
            _require_key(execution, "totals", "execution"), "totals")
        for key in ("migrations", "steals", "context_switches", "preemptions"):
            _require_key(totals, key, "execution.totals")
        _require_mapping(_require_key(execution, "event_counts", "execution"),
                         "execution.event_counts")
        queue = _require_mapping(_require_key(execution, "queue", "execution"),
                                 "execution.queue")
        _require_key(queue, "mode", "execution.queue")
        completions = _require_mapping(
            _require_key(execution, "completions", "execution"),
            "execution.completions")
        for key, value in completions.items():
            _as_int(value, "completion of task " + key)

    _as_int(_require_key(document, "core_count", "document"), "core_count")
    return document


def parse_documents(text: str) -> List[Dict[str, Any]]:
    """Parse a stream of one-or-more documents (NDJSON: the `all` mode)."""
    documents = []
    for line_number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        try:
            documents.append(parse_document(line))
        except ParsingError as exc:
            raise ParsingError("document on line %d: %s"
                               % (line_number, exc)) from exc
    _require(bool(documents), "no experiment documents found in output")
    return documents


def completions_of(document: Dict[str, Any]) -> Dict[int, int]:
    """Map task id -> completion time from an executed document."""
    execution = document["execution"]
    _require(not execution["skipped"], "document has no execution")
    raw = _require_mapping(execution["completions"], "execution.completions")
    result: Dict[int, int] = {}
    for key, value in raw.items():
        result[int(key)] = _as_int(value, "completion of task " + key)
    return result