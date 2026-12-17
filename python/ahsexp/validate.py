"""
Invariant validation of parsed AHS-RTOS experiment documents.

Every check derives from the proven invariants of the C++ engine. An issue
is reported as a string; a document with any issue must be treated as a
failed experiment, never silently accepted. Validation covers:

  - task/core consistency (counts, per-core sizing)
  - CPU-work conservation (busy/idle sums, capacity utilization)
  - I/O consistency (event counts vs phase structure)
  - deadline consistency (met/missed counts, completion agreement)
  - scheduler identity (expected scheduler/cores match the document)
  - workload identity (parsed tasks match the generated definition)
  - metric validity (totals equal per-core sums, bounds, statuses)
  - Phase 17 feasibility mapping (analysis verdict vs execution outcome)
"""

from __future__ import annotations

import math
from typing import Any, Dict, List, Optional, Sequence

from .workloadgen import TaskSpec, summarize

_EPSILON = 1e-9
# The C++ writer prints ratios like utilization to 6 decimal places;
# comparisons must tolerate that rounding, not exact float equality.
_FLOAT_TOL = 1e-5

FEASIBILITY_MAP = {
    # (analysis_status, all_deadlines_met) -> expected verdict text
    ("SCHEDULABLE", True): "VERIFIED",
    ("SCHEDULABLE", False): "DISCREPANCY",
    ("NOT_SCHEDULABLE", False): "VERIFIED",
    ("NOT_SCHEDULABLE", True): "CONSISTENT",
    ("NOT_PROVEN", True): "CONSISTENT",
    ("NOT_PROVEN", False): "CONSISTENT",
}

STATUS_VALUES = ("SCHEDULABLE", "NOT_PROVEN", "NOT_SCHEDULABLE",
                 "INVALID_INPUT")


def _close(actual: float, expected: float) -> bool:
    return math.isclose(actual, expected, rel_tol=_FLOAT_TOL, abs_tol=_FLOAT_TOL)


class ValidationError(ValueError):
    """A document failed invariant validation."""

    def __init__(self, issues: Sequence[str]):
        super().__init__("; ".join(issues))
        self.issues = list(issues)


def validate_document(
        document: Dict[str, Any],
        expected_scheduler: Optional[str] = None,
        expected_cores: Optional[int] = None,
        workload_tasks: Optional[Sequence[TaskSpec]] = None,
) -> List[str]:
    """Return a list of issues; an empty list means the document is valid."""
    issues: List[str] = []

    # --- identity ---------------------------------------------------------
    if expected_cores is not None and document["core_count"] != expected_cores:
        issues.append("core_count %d does not match expected %d"
                      % (document["core_count"], expected_cores))
    if expected_scheduler is not None:
        scheduler = document["scheduler"]
        if scheduler != expected_scheduler:
            issues.append("scheduler '%s' does not match expected '%s'"
                          % (scheduler, expected_scheduler))

    workload = document["workload"]
    task_count = workload["task_count"]
    if task_count != len(workload["tasks"]):
        issues.append("task_count %d disagrees with %d task entries"
                      % (task_count, len(workload["tasks"])))

    parsed_ids = [task["id"] for task in workload["tasks"]]
    if len(set(parsed_ids)) != len(parsed_ids):
        issues.append("duplicate task ids in workload")
    for task in workload["tasks"]:
        if task["period"] < 0 or task["deadline"] < 0 or task["wcet"] < 0:
            issues.append("task %d has a negative real-time attribute"
                          % task["id"])

    # --- scheduler identity for hybrid/adaptive blocks --------------------
    if "hybrid" in document:
        hybrid = document["hybrid"]
        if hybrid.get("valid") is True:
            if not isinstance(hybrid.get("selected_policy"), str) \
                    or not hybrid["selected_policy"]:
                issues.append("hybrid block claims valid but has no "
                              "selected_policy")
            if not isinstance(hybrid.get("real_time_safe"), bool):
                issues.append("hybrid block has no real_time_safe boolean")

    # --- schedulability analysis -----------------------------------------
    for policy in ("edf", "rm", "gedf"):
        if policy not in document["analysis"]:
            continue
        entry = document["analysis"][policy]
        if entry["status"] not in STATUS_VALUES:
            issues.append("analysis.%s has unknown status '%s'"
                          % (policy, entry["status"]))
        if entry["utilization"] < 0.0:
            issues.append("analysis.%s utilization is negative" % policy)
        if policy == "gedf":
            if entry["valid"] and entry["bound"] < 0.0:
                issues.append("gedf analysis bound is negative")

    # --- execution --------------------------------------------------------
    execution = document["execution"]
    if execution.get("skipped"):
        if not execution.get("reason"):
            issues.append("skipped execution has no reason")
        return issues

    total_time = execution["total_time"]
    cpu_busy = execution["cpu_busy_time"]
    cpu_idle = execution["cpu_idle_time"]
    cores = document["core_count"]
    if total_time <= 0:
        issues.append("total_time is not positive")
    per_core = execution["per_core"]
    if len(per_core) != cores:
        issues.append("per_core has %d entries but core_count is %d"
                      % (len(per_core), cores))

    busy_sum = 0
    idle_sum = 0
    for core in per_core:
        busy_sum += core["busy"]
        idle_sum += core["idle"]
        if core.get("core") is not None and \
                not 0 <= core["core"] < cores:
            issues.append("per_core entry has out-of-range core id %d"
                          % core["core"])
        if core["busy"] < 0 or core["idle"] < 0:
            issues.append("core %d has negative busy/idle time"
                          % core.get("core", -1))
        if total_time > 0 and core["busy"] + core["idle"] != total_time:
            issues.append("core %d busy+idle %d != total_time %d"
                          % (core.get("core", -1),
                             core["busy"] + core["idle"], total_time))
        if total_time > 0 and not _close(
                core["utilization"], core["busy"] / float(total_time)):
            issues.append("core %d utilization %.6f does not match busy/total "
                          "%.6f" % (core.get("core", -1), core["utilization"],
                                    core["busy"] / float(total_time)))

    # CPU-work conservation.
    if busy_sum != cpu_busy:
        issues.append("sum of per-core busy %d != cpu_busy_time %d"
                      % (busy_sum, cpu_busy))
    if total_time > 0:
        expected_capacity = (busy_sum / float(total_time * cores)
                             if cores > 0 else 0.0)
        if not _close(execution["capacity_utilization"], expected_capacity):
            issues.append("capacity_utilization %.6f != busy/(time*cores) "
                          "%.6f" % (execution["capacity_utilization"],
                                    expected_capacity))
        if execution["capacity_utilization"] > 1.0 + _EPSILON:
            issues.append("capacity_utilization exceeds 1.0")

    # Event-count consistency and totals.
    events = execution["event_counts"]
    for name in ("ARRIVED", "COMPLETED", "CPU", "CPU_COMPLETED", "IO",
                 "IO_COMPLETED", "CPU_IDLE"):
        if name not in events:
            issues.append("event_counts missing '%s'" % name)
            continue
        if events[name] < 0:
            issues.append("event_counts.%s is negative" % name)
    if events.get("ARRIVED", -1) != task_count:
        issues.append("ARRIVED count %r != task_count %d"
                      % (events.get("ARRIVED"), task_count))

    totals = execution["totals"]
    total_migrations = sum(core["migrations"] for core in per_core)
    total_steals = sum(core["steals"] for core in per_core)
    total_switches = sum(core["context_switches"] for core in per_core)
    total_preemptions = sum(core["preemptions"] for core in per_core)
    for label, actual, expected in (
            ("migrations", totals["migrations"], total_migrations),
            ("steals", totals["steals"], total_steals),
            ("context_switches", totals["context_switches"], total_switches),
            ("preemptions", totals["preemptions"], total_preemptions)):
        if actual != expected:
            issues.append("totals.%s %d != sum of per-core %d"
                          % (label, actual, expected))
    if totals["context_switches"] != events.get("CPU"):
        issues.append("context_switches %d != CPU_STARTED events %d"
                      % (totals["context_switches"], events.get("CPU")))
    if totals["preemptions"] != events.get("PREEMPTED"):
        issues.append("preemptions %d != PREEMPTED events %r"
                      % (totals["preemptions"], events.get("PREEMPTED")))

    # Completions and deadlines (JSON object keys arrive as strings).
    completions = execution["completions"]
    completions = {int(raw_id): int(raw_time)
                   for raw_id, raw_time in completions.items()}
    completed = list(completions.keys())
    if len(set(completed)) != len(completed):
        issues.append("duplicate task ids in completions")
    if events.get("COMPLETED") != len(completed):
        issues.append("COMPLETED events %r != %d completed tasks"
                      % (events.get("COMPLETED"), len(completed)))
    expected_completed = task_count if execution["all_completed"] else None
    if execution["all_completed"] and len(completed) != task_count:
        issues.append("all_completed claims %d but only %d completed"
                      % (task_count, len(completed)))
    for task_id, time in completions.items():
        if time < 0 or time > total_time:
            issues.append("completion %d of task %s outside [0, total_time]"
                          % (time, task_id))

    deadlines = execution["deadlines"]
    deadline_tasks = deadlines["tasks"]
    tasks_by_id = {task["id"]: task for task in workload["tasks"]}
    expected_deadline_ids = set(tasks_by_id)
    if "assessed_count" in deadlines:
        expected_deadline_ids = {task_id for task_id, task in tasks_by_id.items()
                                 if task["deadline"] > 0}
        if deadlines["assessed_count"] != len(expected_deadline_ids):
            issues.append("assessed_count disagrees with positive workload deadlines")
    if len(deadline_tasks) != len(expected_deadline_ids):
        issues.append("deadline entry count does not match the assessed tasks")
    missed = 0
    for entry in deadline_tasks:
        task_id = entry["task_id"]
        missed += 0 if entry["met"] else 1
        if "assessed_count" in deadlines and task_id in expected_deadline_ids:
            task = tasks_by_id[task_id]
            absolute_deadline = task["arrival"] + task["deadline"]
            actual_completion = completions.get(task_id)
            expected_met = actual_completion is not None and actual_completion <= absolute_deadline
            if (entry["deadline"] != absolute_deadline or entry["met"] != expected_met
                    or entry["completion"] != actual_completion):
                issues.append("deadline assessment disagrees for task %d" % task_id)
        if task_id in completions:
            if entry["completion"] != completions[task_id]:
                issues.append("deadline completion %r for task %d disagrees "
                              "with completions %d"
                              % (entry["completion"], task_id,
                                 completions[task_id]))
        elif entry["met"]:
            issues.append("task %d reports met deadline without a completion"
                          % task_id)
        if entry["met"] and entry["completion"] is None:
            issues.append("task %d met its deadline with no completion time"
                          % task_id)
    if missed != deadlines["missed"]:
        issues.append("missed %d != deadlines.missed %d"
                      % (missed, deadlines["missed"]))
    if deadlines["met_count"] != len(expected_deadline_ids) - deadlines["missed"]:
        issues.append("met_count %d != task_count - missed %d"
                      % (deadlines["met_count"], len(expected_deadline_ids) - missed))
    if deadlines["all_met"] != (deadlines["missed"] == 0):
        issues.append("all_met disagrees with missed count")
    parsed_ids_set = set(parsed_ids)
    deadline_ids = {entry["task_id"] for entry in deadline_tasks}
    if deadline_ids != expected_deadline_ids:
        issues.append("deadline task ids differ from workload task ids")

    # I/O consistency: every executed I/O phase produces exactly one
    # IO_STARTED and one IO_COMPLETED event.
    io_phases = sum(1 for task in workload["tasks"] for phase in task["phases"]
                    if phase["type"] == "IO")
    if execution["all_completed"]:
        if events.get("IO") != io_phases or \
                events.get("IO_COMPLETED") != io_phases:
            issues.append("I/O event counts %r/%r != %d I/O phases on full "
                          "completion" % (events.get("IO"),
                                          events.get("IO_COMPLETED"),
                                          io_phases))

    # Queue statistics sanity.
    queue = execution["queue"]
    if queue["max_ready"] < 0 or queue["successful_enqueues"] < 0:
        issues.append("negative queue statistics")

    # --- workload identity (generator round-trip) -------------------------
    if workload_tasks is not None:
        if [task.id for task in workload_tasks] != parsed_ids:
            issues.append("workload task ids differ from the generated "
                          "definition")
        by_id = {task.id: task for task in workload_tasks}
        for task in workload["tasks"]:
            spec = by_id.get(task["id"])
            if spec is None:
                continue
            if task["cpu_demand"] != spec.cpu_demand:
                issues.append("task %d cpu_demand %d != generated %d"
                              % (task["id"], task["cpu_demand"],
                                 spec.cpu_demand))
            if task["io_demand"] != spec.io_demand:
                issues.append("task %d io_demand %d != generated %d"
                              % (task["id"], task["io_demand"],
                                 spec.io_demand))
            for field in ("arrival", "priority", "period", "deadline", "wcet"):
                if task[field] != getattr(spec, field):
                    issues.append("task %d %s differs from the generated definition"
                                  % (task["id"], field))
            phases = [(phase["type"], phase["duration"]) for phase in task["phases"]]
            if phases != spec.phases:
                issues.append("task %d ordered phases differ from the generated definition"
                              % task["id"])

    # --- Phase 17 feasibility mapping -------------------------------------
    if "gedf" in document["analysis"] and document["mode"] == "phase17":
        gedf = document["analysis"]["gedf"]
        verdict = document.get("feasibility", {}).get("verdict")
        expected = FEASIBILITY_MAP.get(
            (gedf["status"], deadlines["all_met"] if "deadlines" in execution
             else False))
        if verdict is None:
            issues.append("phase17 document missing feasibility verdict")
        elif expected is None:
            if verdict != "NOT_APPLICABLE":
                issues.append("phase17 verdict '%s' should be NOT_APPLICABLE"
                              % verdict)
        elif verdict != expected:
            issues.append("phase17 verdict '%s' contradicts analysis "
                          "status '%s' and deadline outcome '%s'"
                          % (verdict, gedf["status"],
                             "met" if deadlines["all_met"] else "missed"))

    return issues


def assert_valid(document: Dict[str, Any], **kwargs) -> None:
    """Raise ValidationError when the document has any issue."""
    issues = validate_document(document, **kwargs)
    if issues:
        raise ValidationError(issues)


def summarize_workload_mismatch(document: Dict[str, Any],
                                workload_tasks: Sequence[TaskSpec]) -> bool:
    """True when the parsed document matches the generated workload."""
    parsed = summarize([_spec_from_doc(task) for task in
                        document["workload"]["tasks"]])
    generated = summarize(workload_tasks)
    return parsed["task_count"] == generated["task_count"] and \
        parsed["total_cpu"] == generated["total_cpu"] and \
        parsed["total_io"] == generated["total_io"]


def _spec_from_doc(task: Dict[str, Any]) -> TaskSpec:
    phases = [(phase["type"], phase["duration"]) for phase in task["phases"]]
    return TaskSpec(id=task["id"], arrival=task["arrival"],
                    priority=task["priority"], deadline=task["deadline"],
                    period=task["period"], wcet=task["wcet"], phases=phases)
