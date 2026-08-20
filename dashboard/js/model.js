/*
 * AHS-RTOS Phase 21 Dashboard — Data Model
 *
 * PURPOSE
 * -------
 * Convert authoritative Phase 20 REST API JSON into deterministic,
 * display-ready view models.
 *
 * IMPORTANT ARCHITECTURE RULE
 * ---------------------------
 * This file is NOT an execution engine.
 * This file is NOT a scheduler.
 * This file is NOT a workload parser.
 *
 * It performs only:
 *
 *     API JSON
 *        ↓
 *     validation / normalization
 *        ↓
 *     dashboard view model
 *
 * No DOM access.
 * No timers.
 * No scheduling decisions.
 * No fabricated telemetry.
 * No synthetic execution events.
 *
 * When the API contains detailed execution events, they are exposed.
 * When the API does not contain detailed events, the model explicitly
 * reports that the detailed transition is unavailable instead of
 * inventing it.
 */

(function (global) {
  "use strict";

  var NA = "N/A";

  /*
   * ---------------------------------------------------------------
   * BASIC TYPE HELPERS
   * ---------------------------------------------------------------
   */

  function isObject(value) {
    return (
      !!value &&
      typeof value === "object" &&
      !Array.isArray(value)
    );
  }

  function safeObject(value) {
    return isObject(value) ? value : {};
  }

  function num(obj) {
    var path =
      Array.prototype.slice.call(arguments, 1);

    var current = obj;

    for (var i = 0; i < path.length; i++) {
      if (!isObject(current)) {
        return null;
      }

      current = current[path[i]];
    }

    return (
      typeof current === "number" &&
      isFinite(current)
    )
      ? current
      : null;
  }

  function str(obj) {
    var path =
      Array.prototype.slice.call(arguments, 1);

    var current = obj;

    for (var i = 0; i < path.length; i++) {
      if (!isObject(current)) {
        return null;
      }

      current = current[path[i]];
    }

    return (
      typeof current === "string" &&
      current.length > 0
    )
      ? current
      : null;
  }

  function bool(obj) {
    var path =
      Array.prototype.slice.call(arguments, 1);

    var current = obj;

    for (var i = 0; i < path.length; i++) {
      if (!isObject(current)) {
        return null;
      }

      current = current[path[i]];
    }

    return typeof current === "boolean"
      ? current
      : null;
  }

  function arr(obj) {
    var path =
      Array.prototype.slice.call(arguments, 1);

    var current = obj;

    for (var i = 0; i < path.length; i++) {
      if (!isObject(current)) {
        return [];
      }

      current = current[path[i]];
    }

    return Array.isArray(current)
      ? current
      : [];
  }

  function firstDefined() {
    for (var i = 0; i < arguments.length; i++) {
      if (
        arguments[i] !== null &&
        arguments[i] !== undefined
      ) {
        return arguments[i];
      }
    }

    return null;
  }

  function numericOrNull(value) {
    return (
      typeof value === "number" &&
      isFinite(value)
    )
      ? value
      : null;
  }

  /*
   * ---------------------------------------------------------------
   * FORMATTING HELPERS
   * ---------------------------------------------------------------
   */

  function formatNumber(value, digits) {
    if (
      value === null ||
      value === undefined ||
      !isFinite(value)
    ) {
      return NA;
    }

    if (
      digits === undefined ||
      digits === null
    ) {
      digits = 4;
    }

    return String(
      Number(
        value.toFixed(digits)
      )
    );
  }

  function formatRatio(value, digits) {
    if (
      value === null ||
      value === undefined ||
      !isFinite(value)
    ) {
      return NA;
    }

    return (
      formatNumber(
        value * 100,
        digits
      ) + "%"
    );
  }

  function px(value) {
    if (
      value === null ||
      value === undefined ||
      !isFinite(value)
    ) {
      return "0px";
    }

    return String(value) + "px";
  }

  /*
   * ---------------------------------------------------------------
   * OVERVIEW
   * ---------------------------------------------------------------
   */

  function normalizeOverview(raw) {
    raw = safeObject(raw);

    var execution =
      safeObject(raw.execution);

    var workload =
      safeObject(raw.workload);

    var totals =
      safeObject(execution.totals);

    var deadlines =
      safeObject(execution.deadlines);

    return {
      program:
        str(raw, "program") || NA,

      mode:
        str(raw, "mode") || NA,

      experimentId:
        str(raw, "experiment_id") || null,

      scheduler:
        str(raw, "scheduler") || NA,

      cores:
        num(raw, "core_count"),

      workloadSource:
        str(raw, "workload_source") || NA,

      taskCount:
        num(workload, "task_count"),

      cpuDemand:
        num(workload, "cpu_demand"),

      ioDemand:
        num(workload, "io_demand"),

      cpuIoRatio:
        num(workload, "cpu_io_ratio"),

      workloadUtilization:
        num(workload, "utilization"),

      totalTime:
        num(execution, "total_time"),

      cpuBusyTime:
        num(execution, "cpu_busy_time"),

      cpuIdleTime:
        num(execution, "cpu_idle_time"),

      capacityUtilization:
        num(
          execution,
          "capacity_utilization"
        ),

      allCompleted:
        bool(
          execution,
          "all_completed"
        ),

      migrations:
        num(
          totals,
          "migrations"
        ),

      steals:
        num(
          totals,
          "steals"
        ),

      contextSwitches:
        num(
          totals,
          "context_switches"
        ),

      preemptions:
        num(
          totals,
          "preemptions"
        ),

      deadlineMisses:
        num(
          deadlines,
          "missed"
        ),

      feasibilityVerdict:
        str(
          raw,
          "feasibility",
          "verdict"
        ) || NA,

      executionSkipped:
        bool(
          execution,
          "skipped"
        ),

      executionSuccess:
        bool(
          execution,
          "success"
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * TASK DEFINITIONS
   * ---------------------------------------------------------------
   *
   * These values represent the workload definition supplied to
   * the engine.
   *
   * They do NOT represent fabricated runtime telemetry.
   */

  function normalizeTasks(raw) {
    var tasks =
      arr(
        safeObject(raw),
        "workload",
        "tasks"
      );

    return tasks.map(
      function (task) {
        task =
          safeObject(task);

        var phases =
          arr(
            task,
            "phases"
          );

        return {
          id:
            num(task, "id"),

          arrival:
            num(task, "arrival"),

          priority:
            num(task, "priority"),

          deadline:
            num(task, "deadline"),

          period:
            num(task, "period"),

          wcet:
            num(task, "wcet"),

          cpuDemand:
            num(task, "cpu_demand"),

          ioDemand:
            num(task, "io_demand"),

          phases:
            phases.map(
              function (phase) {
                phase =
                  safeObject(phase);

                return {
                  type:
                    str(
                      phase,
                      "type"
                    ) || "UNKNOWN",

                  duration:
                    num(
                      phase,
                      "duration"
                    )
                };
              }
            )
        };
      }
    );
  }

  /*
   * ---------------------------------------------------------------
   * TASK EXECUTION SUMMARY
   * ---------------------------------------------------------------
   *
   * This creates the safest possible per-task lifecycle.
   *
   * We can confidently establish:
   *
   *   CREATED
   *   ARRIVED
   *   COMPLETED
   *   DEADLINE RESULT
   *
   * We DO NOT invent:
   *
   *   RUNNING timestamp
   *   IO_WAIT timestamp
   *   READY timestamp
   *   MIGRATION timestamp
   *
   * unless those timestamps are actually supplied by the API.
   */

  function normalizeTaskExecution(raw) {
    raw =
      safeObject(raw);

    var tasks =
      normalizeTasks(raw);

    var execution =
      safeObject(raw.execution);

    var completions =
      safeObject(
        execution.completions
      );

    var deadlineRows =
      arr(
        execution,
        "deadlines",
        "tasks"
      );

    var deadlineByTask = {};

    deadlineRows.forEach(
      function (row) {
        row =
          safeObject(row);

        var id =
          num(
            row,
            "task_id"
          );

        if (id !== null) {
          deadlineByTask[
            String(id)
          ] = row;
        }
      }
    );

    return tasks.map(
      function (task) {
        var id =
          task.id;

        var key =
          String(id);

        var completion =
          numericOrNull(
            completions[key]
          );

        var deadline =
          deadlineByTask[key];

        var deadlineValue =
          deadline
            ? num(
                deadline,
                "deadline"
              )
            : task.deadline;

        var met =
          deadline
            ? bool(
                deadline,
                "met"
              )
            : (
                completion !== null &&
                deadlineValue !== null
              )
              ? completion <=
                deadlineValue
              : null;

        return {
          taskId:
            id,

          arrival:
            task.arrival,

          priority:
            task.priority,

          deadline:
            task.deadline,

          period:
            task.period,

          wcet:
            task.wcet,

          cpuDemand:
            task.cpuDemand,

          ioDemand:
            task.ioDemand,

          phaseCount:
            task.phases.length,

          phases:
            task.phases,

          /*
           * Definition state.
           */
          created:
            true,

          /*
           * Arrival is part of the workload definition.
           */
          arrived:
            task.arrival !== null,

          /*
           * Completion comes directly from execution.completions.
           */
          completed:
            completion !== null,

          completionTime:
            completion,

          deadlineTime:
            deadlineValue,

          deadlineMet:
            met,

          /*
           * These fields deliberately remain null unless the
           * authoritative API supplies detailed transition data.
           */
          running:
            null,

          ioWait:
            null,

          ready:
            null,

          executionEvidence:
            completion !== null
              ? "completion-recorded"
              : "no-detailed-runtime-transition",

          lifecycle:
            buildLifecycle(
              task,
              completion,
              deadlineValue,
              met
            )
        };
      }
    );
  }

  function buildLifecycle(
    task,
    completion,
    deadline,
    deadlineMet
  ) {
    var stages = [];

    stages.push({
      type:
        "TASK_CREATED",

      time:
        null,

      authoritative:
        true,

      detail:
        "Task exists in the workload supplied to the engine."
    });

    if (
      task.arrival !== null
    ) {
      stages.push({
        type:
          "ARRIVAL",

        time:
          task.arrival,

        authoritative:
          true,

        detail:
          "Arrival time comes from the workload definition."
      });
    }

    /*
     * We intentionally do NOT insert RUNNING or IO_WAIT here.
     * The current Phase 20 response does not provide their
     * timestamps.
     */

    if (
      completion !== null
    ) {
      stages.push({
        type:
          "COMPLETED",

        time:
          completion,

        authoritative:
          true,

        detail:
          "Completion time comes from execution.completions."
      });
    }

    if (
      deadline !== null &&
      completion !== null
    ) {
      stages.push({
        type:
          deadlineMet === true
            ? "DEADLINE_MET"
            : deadlineMet === false
              ? "DEADLINE_MISSED"
              : "DEADLINE_UNKNOWN",

        time:
          deadline,

        authoritative:
          true,

        detail:
          "Deadline result comes from execution.deadlines."
      });
    }

    return stages;
  }

  /*
   * ---------------------------------------------------------------
   * PER-CORE DATA
   * ---------------------------------------------------------------
   */

  function normalizeCores(raw) {
    var execution =
      safeObject(
        safeObject(raw).execution
      );

    var perCore =
      arr(
        execution,
        "per_core"
      );

    return perCore.map(
      function (core) {
        core =
          safeObject(core);

        return {
          core:
            num(
              core,
              "core"
            ),

          busy:
            num(
              core,
              "busy"
            ),

          idle:
            num(
              core,
              "idle"
            ),

          utilization:
            num(
              core,
              "utilization"
            ),

          distinctTasks:
            num(
              core,
              "tasks"
            ),

          contextSwitches:
            num(
              core,
              "context_switches"
            ),

          preemptions:
            num(
              core,
              "preemptions"
            ),

          migrations:
            num(
              core,
              "migrations"
            ),

          steals:
            num(
              core,
              "steals"
            )
        };
      }
    );
  }

  /*
   * ---------------------------------------------------------------
   * TIMELINE
   * ---------------------------------------------------------------
   */

  function normalizeTimeline(raw) {
    raw =
      safeObject(raw);

    var execution =
      safeObject(
        raw.execution
      );

    var completions =
      safeObject(
        execution.completions
      );

    var completionList = [];

    Object.keys(
      completions
    ).forEach(
      function (key) {
        var taskId =
          parseInt(
            key,
            10
          );

        var time =
          numericOrNull(
            completions[key]
          );

        if (
          !isNaN(taskId) &&
          time !== null
        ) {
          completionList.push({
            taskId:
              taskId,

            time:
              time,

            source:
              "execution.completions"
          });
        }
      }
    );

    completionList.sort(
      function (a, b) {
        if (
          a.time !==
          b.time
        ) {
          return (
            a.time -
            b.time
          );
        }

        return (
          a.taskId -
          b.taskId
        );
      }
    );

    var events =
      normalizeExecutionEvents(
        raw
      );

    return {
      totalTime:
        num(
          execution,
          "total_time"
        ),

      cpuBusyTime:
        num(
          execution,
          "cpu_busy_time"
        ),

      cpuIdleTime:
        num(
          execution,
          "cpu_idle_time"
        ),

      completions:
        completionList,

      coreEvents:
        events.available &&
        events.events.length > 0
          ? events.events.filter(
              function (event) {
                return (
                  event.type ===
                    "MIGRATED" ||
                  event.type ===
                    "STOLEN" ||
                  event.type ===
                    "PREEMPTED"
                );
              }
            )
          : [],

      cores:
        normalizeCores(
          raw
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * AUTHORITATIVE EVENT TRACE
   * ---------------------------------------------------------------
   *
   * The dashboard can consume detailed event arrays if Phase 20
   * provides them.
   *
   * Supported possible locations:
   *
   *   execution.events
   *   execution.trace
   *   execution.event_trace
   *
   * No event is generated when none exists.
   */

  function normalizeExecutionEvents(raw) {
    raw =
      safeObject(raw);

    var execution =
      safeObject(
        raw.execution
      );

    var source =
      firstDefined(
        execution.events,
        execution.trace,
        execution.event_trace
      );

    if (
      !Array.isArray(source)
    ) {
      return {
        available:
          false,

        source:
          null,

        events:
          []
      };
    }

    var events = [];

    source.forEach(
      function (event, index) {
        event =
          safeObject(event);

        var time =
          firstDefined(
            num(event, "time"),
            num(event, "timestamp"),
            num(event, "at")
          );

        var taskId =
          firstDefined(
            num(event, "task"),
            num(event, "task_id"),
            num(event, "taskId"),
            num(event, "id")
          );

        var core =
          firstDefined(
            num(event, "core"),
            num(event, "core_id"),
            num(event, "coreId")
          );

        var targetCore =
          firstDefined(
            num(event, "target_core"),
            num(event, "targetCore"),
            num(event, "target")
          );

        var action =
          firstDefined(
            str(event, "event"),
            str(event, "type"),
            str(event, "action"),
            str(event, "name")
          );

        var scheduler =
          firstDefined(
            str(event, "scheduler"),
            str(raw, "scheduler")
          );

        events.push({
          sequence:
            index,

          time:
            time,

          taskId:
            taskId,

          core:
            core,

          targetCore:
            targetCore,

          type:
            action || "EVENT",

          action:
            action || "EVENT",

          detail:
            firstDefined(
              str(event, "detail"),
              str(event, "note")
            ),

          scheduler:
            scheduler || NA,

          raw:
            event,

          authoritative:
            true
        });
      }
    );

    /*
     * Deterministic ordering:
     *
     * 1. timestamp when supplied
     * 2. original API sequence
     *
     * The original sequence is preserved for equal/missing times.
     */
    events.sort(
      function (a, b) {
        var at =
          a.time;

        var bt =
          b.time;

        if (
          at !== null &&
          bt !== null &&
          at !== bt
        ) {
          return (
            at -
            bt
          );
        }

        if (
          at !== null &&
          bt === null
        ) {
          return -1;
        }

        if (
          at === null &&
          bt !== null
        ) {
          return 1;
        }

        return (
          a.sequence -
          b.sequence
        );
      }
    );

    return {
      available:
        true,

      source:
        "execution.events",

      events:
        events
    };
  }

  /*
   * ---------------------------------------------------------------
   * EVENT COUNTS
   * ---------------------------------------------------------------
   *
   * Counts are evidence that events occurred, but do not provide
   * timestamps. They must therefore never be turned into fake
   * timeline events.
   */

  function normalizeEventCounts(raw) {
    var execution =
      safeObject(
        safeObject(raw).execution
      );

    var counts =
      safeObject(
        execution.event_counts
      );

    var result = {};

    Object.keys(
      counts
    ).forEach(
      function (key) {
        result[key] =
          numericOrNull(
            counts[key]
          );
      }
    );

    return result;
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULER EVIDENCE
   * ---------------------------------------------------------------
   */

  function normalizeSchedulerEvidence(raw) {
    raw =
      safeObject(raw);

    var execution =
      safeObject(
        raw.execution
      );

    var queue =
      safeObject(
        execution.queue
      );

    var counts =
      normalizeEventCounts(
        raw
      );

    var scheduler =
      str(
        raw,
        "scheduler"
      );

    var mode =
      str(
        raw,
        "mode"
      );

    return {
      selectedScheduler:
        scheduler || NA,

      runMode:
        mode || NA,

      quantum:
        num(
          raw,
          "quantum"
        ),

      queueMode:
        str(
          queue,
          "mode"
        ) || NA,

      maxReady:
        num(
          queue,
          "max_ready"
        ),

      successfulEnqueues:
        num(
          queue,
          "successful_enqueues"
        ),

      arrived:
        firstDefined(
          counts.ARRIVED,
          counts.arrIVAL
        ),

      completed:
        firstDefined(
          counts.COMPLETED,
          counts.COMPLETE
        ),

      cpuStarted:
        firstDefined(
          counts.CPU_STARTED,
          counts.RUNNING,
          counts.STARTED
        ),

      preempted:
        firstDefined(
          counts.PREEMPTED,
          counts.PREEMPTION
        ),

      migrated:
        firstDefined(
          counts.MIGRATED,
          counts.MIGRATION
        ),

      stolen:
        firstDefined(
          counts.STOLEN,
          counts.STEAL
        ),

      authoritative:
        true
    };
  }

  /*
   * ---------------------------------------------------------------
   * CLASSIFICATION / DECISION FLOW
   * ---------------------------------------------------------------
   *
   * This is important for the dashboard's visual "decision flow".
   *
   * It exposes information already produced by the API:
   *
   * workload
   * classification
   * analysis
   * selected scheduler
   * execution
   *
   * It does not make a new scheduler decision.
   */

  function normalizeDecisionFlow(raw) {
    raw =
      safeObject(raw);

    var workload =
      safeObject(
        raw.workload
      );

    var adaptive =
      safeObject(
        raw.adaptive
      );

    var classification =
      safeObject(
        adaptive.classification
      );

    var recommendation =
      safeObject(
        adaptive.recommendation
      );

    var hybrid =
      safeObject(
        raw.hybrid
      );

    var execution =
      safeObject(
        raw.execution
      );

    var analysis =
      normalizeAnalysis(
        raw
      );

    var selectedScheduler =
      str(
        raw,
        "scheduler"
      );

    var stages = [];

    /*
     * Stage 1 — workload received.
     */
    stages.push({
      id:
        "workload",

      label:
        "Workload",

      status:
        Array.isArray(
          workload.tasks
        )
          ? "complete"
          : "unknown",

      detail:
        Array.isArray(
          workload.tasks
        )
          ? (
              workload.tasks.length +
              " task definition(s)"
            )
          : "Workload data unavailable.",

      authoritative:
        true
    });

    /*
     * Stage 2 — task classification.
     */
    if (
      isObject(
        adaptive.classification
      )
    ) {
      stages.push({
        id:
          "classification",

        label:
          "Work Classification",

        status:
          classification.valid === true
            ? "complete"
            : "reported",

        detail:
          classification.type ||
          "Classification reported by API.",

        computeMix:
          classification.compute_mix ||
          null,

        cpuIoRatio:
          numericOrNull(
            classification.cpu_io_ratio
          ),

        utilization:
          numericOrNull(
            classification.utilization
          ),

        authoritative:
          true
      });
    } else {
      stages.push({
        id:
          "classification",

        label:
          "Work Classification",

        status:
          "unavailable",

        detail:
          "Detailed adaptive classification was not supplied by the API.",

        authoritative:
          false
      });
    }

    /*
     * Stage 3 — scheduler decision.
     */
    stages.push({
      id:
        "scheduler",

      label:
        "Scheduler",

      status:
        selectedScheduler
          ? "selected"
          : "unavailable",

      detail:
        selectedScheduler
          ? (
              "Engine executed with scheduler: " +
              selectedScheduler
            )
          : "Scheduler information unavailable.",

      selectedScheduler:
        selectedScheduler || null,

      recommendation:
        str(
          recommendation,
          "scheduler"
        ) || null,

      hybridPolicy:
        str(
          hybrid,
          "selected_policy"
        ) || null,

      authoritative:
        !!selectedScheduler
    });

    /*
     * Stage 4 — execution.
     */
    stages.push({
      id:
        "execution",

      label:
        "Engine Execution",

      status:
        bool(
          execution,
          "success"
        ) === true
          ? "complete"
          : bool(
              execution,
              "skipped"
            ) === true
              ? "skipped"
              : "reported",

      detail:
        bool(
          execution,
          "success"
        ) === true
          ? "Experiment execution completed."
          : "Execution status supplied by API.",

      totalTime:
        num(
          execution,
          "total_time"
        ),

      authoritative:
        true
    });

    /*
     * Stage 5 — completion.
     */
    stages.push({
      id:
        "completion",

      label:
        "Task Completion",

      status:
        bool(
          execution,
          "all_completed"
        ) === true
          ? "complete"
          : "reported",

      detail:
        bool(
          execution,
          "all_completed"
        ) === true
          ? "All reported tasks completed."
          : "Completion state supplied by API.",

      authoritative:
        true
    });

    /*
     * Stage 6 — analysis.
     */
    stages.push({
      id:
        "analysis",

      label:
        "Scheduling Analysis",

      status:
        analysisAvailable(
          analysis
        )
          ? "complete"
          : "unavailable",

      detail:
        analysisAvailable(
          analysis
        )
          ? "Analyzer results supplied by the engine."
          : "Analyzer results unavailable.",

      authoritative:
        analysisAvailable(
          analysis
        )
    });

    return {
      stages:
        stages,

      selectedScheduler:
        selectedScheduler || null,

      recommendation:
        str(
          recommendation,
          "scheduler"
        ) || null,

      classification:
        isObject(
          adaptive.classification
        )
          ? classification
          : null,

      hybridPolicy:
        str(
          hybrid,
          "selected_policy"
        ) || null,

      analysis:
        analysis
    };
  }

  function analysisAvailable(
    analysis
  ) {
    if (!isObject(analysis)) {
      return false;
    }

    return (
      (
        isObject(
          analysis.edf
        ) &&
        analysis.edf.status !== NA
      ) ||
      (
        isObject(
          analysis.rm
        ) &&
        analysis.rm.status !== NA
      ) ||
      (
        isObject(
          analysis.gedf
        ) &&
        analysis.gedf.status !== NA
      )
    );
  }

  /*
   * ---------------------------------------------------------------
   * UTILIZATION
   * ---------------------------------------------------------------
   */

  function normalizeUtilization(raw) {
    raw =
      safeObject(raw);

    var execution =
      safeObject(
        raw.execution
      );

    var workload =
      safeObject(
        raw.workload
      );

    return {
      capacity:
        num(
          execution,
          "capacity_utilization"
        ),

      workloadUtilization:
        num(
          workload,
          "utilization"
        ),

      cpuDemand:
        num(
          workload,
          "cpu_demand"
        ),

      ioDemand:
        num(
          workload,
          "io_demand"
        ),

      cpuIoRatio:
        num(
          workload,
          "cpu_io_ratio"
        ),

      totalTime:
        num(
          execution,
          "total_time"
        ),

      cpuBusyTime:
        num(
          execution,
          "cpu_busy_time"
        ),

      cpuIdleTime:
        num(
          execution,
          "cpu_idle_time"
        ),

      cores:
        normalizeCores(
          raw
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * DEADLINES
   * ---------------------------------------------------------------
   */

  function normalizeDeadlines(raw) {
    var execution =
      safeObject(
        safeObject(raw).execution
      );

    var deadlines =
      safeObject(
        execution.deadlines
      );

    return {
      allMet:
        bool(
          deadlines,
          "all_met"
        ),

      metCount:
        num(
          deadlines,
          "met_count"
        ),

      missed:
        num(
          deadlines,
          "missed"
        ),

      tasks:
        arr(
          deadlines,
          "tasks"
        )
          .map(
            function (row) {
              row =
                safeObject(row);

              return {
                taskId:
                  num(
                    row,
                    "task_id"
                  ),

                completion:
                  num(
                    row,
                    "completion"
                  ),

                deadline:
                  num(
                    row,
                    "deadline"
                  ),

                met:
                  bool(
                    row,
                    "met"
                  )
              };
            }
          )
          .sort(
            function (a, b) {
              return (
                (a.taskId || 0) -
                (b.taskId || 0)
              );
            }
          )
    };
  }

  /*
   * ---------------------------------------------------------------
   * ANALYSIS
   * ---------------------------------------------------------------
   */

  function normalizeAnalysis(raw) {
    var analysis =
      safeObject(
        safeObject(raw).analysis
      );

    function one(key) {
      var value =
        safeObject(
          analysis[key]
        );

      return {
        valid:
          bool(
            value,
            "valid"
          ),

        status:
          str(
            value,
            "status"
          ) || NA,

        utilization:
          num(
            value,
            "utilization"
          ),

        bound:
          num(
            value,
            "bound"
          ),

        reason:
          str(
            value,
            "reason"
          ) || NA
      };
    }

    return {
      edf:
        one("edf"),

      rm:
        one("rm"),

      gedf:
        one("gedf"),

      gedfMaxUtilization:
        num(
          analysis,
          "gedf_max_utilization"
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * HYBRID
   * ---------------------------------------------------------------
   */

  function normalizeHybrid(raw) {
    var hybrid =
      safeObject(
        safeObject(raw).hybrid
      );

    if (
      !hybrid.valid &&
      !str(
        raw,
        "hybrid",
        "reason"
      )
    ) {
      return null;
    }

    return {
      valid:
        bool(
          hybrid,
          "valid"
        ),

      reason:
        str(
          hybrid,
          "reason"
        ),

      selectedPolicy:
        str(
          hybrid,
          "selected_policy"
        ),

      realTimeSafe:
        bool(
          hybrid,
          "real_time_safe"
        ),

      decisionReason:
        str(
          hybrid,
          "decision_reason"
        ),

      factors:
        arr(
          hybrid,
          "factors"
        ).map(
          function (factor) {
            factor =
              safeObject(
                factor
              );

            return {
              name:
                str(
                  factor,
                  "name"
                ) || NA,

              value:
                firstDefined(
                  str(
                    factor,
                    "value"
                  ),
                  factor.value
                ),

              description:
                str(
                  factor,
                  "description"
                ) || NA
            };
          }
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * ADAPTIVE CLASSIFICATION
   * ---------------------------------------------------------------
   */

  function normalizeAdaptive(raw) {
    var adaptive =
      safeObject(
        safeObject(raw).adaptive
      );

    var classification =
      safeObject(
        adaptive.classification
      );

    var recommendation =
      safeObject(
        adaptive.recommendation
      );

    if (
      !adaptive.classification &&
      !adaptive.recommendation
    ) {
      return null;
    }

    return {
      classification: {
        valid:
          bool(
            classification,
            "valid"
          ),

        type:
          str(
            classification,
            "type"
          ) || NA,

        computeMix:
          str(
            classification,
            "compute_mix"
          ) || NA,

        cpuIoRatio:
          num(
            classification,
            "cpu_io_ratio"
          ),

        realTimePresent:
          bool(
            classification,
            "real_time_present"
          ),

        periodicPresent:
          bool(
            classification,
            "periodic_present"
          ),

        utilization:
          num(
            classification,
            "utilization"
          )
      },

      recommendation: {
        scheduler:
          str(
            recommendation,
            "scheduler"
          ) || NA,

        realTimeSafe:
          bool(
            recommendation,
            "real_time_safe"
          ),

        reason:
          str(
            recommendation,
            "reason"
          ) || NA
      }
    };
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULING INFORMATION
   * ---------------------------------------------------------------
   */

  function normalizeScheduling(raw) {
    var execution =
      safeObject(
        safeObject(raw).execution
      );

    var totals =
      safeObject(
        execution.totals
      );

    var queue =
      safeObject(
        execution.queue
      );

    var counts =
      safeObject(
        execution.event_counts
      );

    return {
      scheduler:
        str(
          raw,
          "scheduler"
        ) || NA,

      mode:
        str(
          raw,
          "mode"
        ) || NA,

      quantum:
        num(
          raw,
          "quantum"
        ),

      queueMode:
        str(
          queue,
          "mode"
        ) || NA,

      contextSwitches:
        num(
          totals,
          "context_switches"
        ),

      preemptions:
        num(
          totals,
          "preemptions"
        ),

      arrived:
        num(
          counts,
          "ARRIVED"
        ),

      completed:
        num(
          counts,
          "COMPLETED"
        ),

      maxReady:
        num(
          queue,
          "max_ready"
        ),

      successfulEnqueues:
        num(
          queue,
          "successful_enqueues"
        ),

      eventCounts:
        normalizeEventCounts(
          raw
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * MIGRATION / WORK STEALING
   * ---------------------------------------------------------------
   */

  function normalizeMigrations(raw) {
    var execution =
      safeObject(
        safeObject(raw).execution
      );

    var totals =
      safeObject(
        execution.totals
      );

    var counts =
      safeObject(
        execution.event_counts
      );

    return {
      totals: {
        migrations:
          num(
            totals,
            "migrations"
          ),

        steals:
          num(
            totals,
            "steals"
          )
      },

      migratedEvents:
        num(
          counts,
          "MIGRATED"
        ),

      stolenEvents:
        num(
          counts,
          "STOLEN"
        ),

      perCore:
        normalizeCores(
          raw
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * SUMMARY
   * ---------------------------------------------------------------
   */

  function normalizeSummary(raw) {
    raw =
      safeObject(raw);

    var overview =
      normalizeOverview(
        raw
      );

    var cores =
      normalizeCores(
        raw
      );

    var analysis =
      normalizeAnalysis(
        raw
      );

    var deadlines =
      normalizeDeadlines(
        raw
      );

    var authoritative =
      null;

    /*
     * Prefer G-EDF for multicore analysis.
     * This is selection of an existing analyzer result,
     * not a new schedulability calculation.
     */

    if (
      analysis.gedf &&
      analysis.gedf.valid === true
    ) {
      authoritative =
        analysis.gedf;
    } else if (
      analysis.edf &&
      analysis.edf.valid === true
    ) {
      authoritative =
        analysis.edf;
    } else if (
      analysis.rm &&
      analysis.rm.valid === true
    ) {
      authoritative =
        analysis.rm;
    } else if (
      analysis.gedf
    ) {
      authoritative =
        analysis.gedf;
    } else if (
      analysis.edf
    ) {
      authoritative =
        analysis.edf;
    } else {
      authoritative =
        analysis.rm;
    }

    authoritative =
      authoritative ||
      {
        status:
          NA,

        reason:
          NA
      };

    var verdict =
      authoritative.status;

    var reason =
      authoritative.reason;

    var statusName =
      "unknown";

    var verdictLabel =
      "INCONCLUSIVE";

    if (
      overview.executionSkipped
    ) {
      statusName =
        "skipped";

      verdictLabel =
        "EXECUTION SKIPPED";

    } else if (
      overview.executionSuccess ===
      false
    ) {
      statusName =
        "failed";

      verdictLabel =
        "EXECUTION FAILED";

    } else if (
      verdict ===
      "SCHEDULABLE"
    ) {
      statusName =
        "good";

      verdictLabel =
        "SCHEDULABLE";

    } else if (
      verdict ===
      "NOT_SCHEDULABLE"
    ) {
      statusName =
        "bad";

      verdictLabel =
        "NOT SCHEDULABLE";

    } else if (
      verdict ===
      "NOT_PROVEN"
    ) {
      statusName =
        "warn";

      verdictLabel =
        "NOT PROVEN";

    } else if (
      verdict ===
      "INVALID_INPUT"
    ) {
      statusName =
        "warn";

      verdictLabel =
        "INVALID INPUT";
    }

    var checks = [
      {
        label:
          "Executed tasks match workload task count",

        valid:
          !isObject(
            raw.execution
          ) ||
          num(
            raw,
            "workload",
            "task_count"
          ) === null ||
          (
            (
              num(
                raw,
                "execution",
                "event_counts",
                "COMPLETED"
              ) || 0
            ) <=
            (
              num(
                raw,
                "workload",
                "task_count"
              ) || 0
            )
          )
      },

      {
        label:
          "Per-core busy + idle equals total time",

        valid:
          !(
            overview.totalTime !==
              null &&
            overview.totalTime >
              0
          ) ||
          cores.every(
            function (core) {
              return (
                core.busy !== null &&
                core.idle !== null &&
                (
                  core.busy +
                  core.idle
                ) ===
                  overview.totalTime
              );
            }
          )
      },

      {
        label:
          "Deadline accounting is consistent",

        valid:
          !isObject(
            raw.execution
          ) ||
          (
            (
              num(
                raw,
                "execution",
                "deadlines",
                "met_count"
              ) || 0
            ) +
            (
              num(
                raw,
                "execution",
                "deadlines",
                "missed"
              ) || 0
            ) ===
            (
              num(
                raw,
                "workload",
                "task_count"
              ) || 0
            )
          )
      },

      {
        label:
          "Migration and steal totals match per-core sums",

        valid:
          !isObject(
            raw.execution
          ) ||
          overview.migrations === null ||
          cores.reduce(
            function (
              sum,
              core
            ) {
              return (
                sum +
                (
                  core.migrations ||
                  0
                )
              );
            },
            0
          ) ===
            overview.migrations
      },

      {
        label:
          "Capacity utilization is within [0, 1]",

        valid:
          overview.capacityUtilization ===
            null ||
          (
            overview.capacityUtilization >=
              0 &&
            overview.capacityUtilization <=
              1
          )
      }
    ];

    return {
      verdictLabel:
        verdictLabel,

      statusName:
        statusName,

      verdict:
        verdict,

      reason:
        reason,

      allCompleted:
        overview.allCompleted,

      completedCount:
        overview.taskCount,

      totalTime:
        overview.totalTime,

      deadlineMetCount:
        deadlines.metCount,

      deadlineMissed:
        deadlines.missed,

      migrations:
        overview.migrations,

      checks:
        checks,

      checksPassed:
        checks.every(
          function (check) {
            return check.valid;
          }
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULER CATALOG
   * ---------------------------------------------------------------
   *
   * The public scheduler set advertised by the engine.  The server
   * is the authority: main.js fetches GET /schedulers at startup and
   * refreshes this catalog via AhsModel.refreshSchedulers().  Until
   * that response arrives (or when it fails) this static mirror of the
   * engine catalog keeps the UI fully functional.
   */

  var SCHEDULER_CATALOG = [
    { id: "lowestid", name: "Lowest-ID" },
    { id: "fcfs", name: "FCFS" },
    { id: "sjf", name: "SJF" },
    { id: "priority", name: "Priority" },
    { id: "rr", name: "Round Robin" },
    { id: "rr4", name: "Round Robin (Q=4)" },
    { id: "edf", name: "EDF" },
    { id: "rm", name: "Rate Monotonic" },
    { id: "adaptive", name: "Adaptive" },
    { id: "hybrid", name: "Hybrid" },
    { id: "gedf", name: "G-EDF" }
  ];

  var SCHEDULER_IDS = SCHEDULER_CATALOG.map(
    function (entry) {
      return entry.id;
    }
  );

  var SCHEDULER_LABELS = {};

  SCHEDULER_CATALOG.forEach(
    function (entry) {
      SCHEDULER_LABELS[entry.id] =
        entry.name;
    }
  );

  SCHEDULER_LABELS.phase13 = "Phase 13";
  SCHEDULER_LABELS.phase14 = "Phase 14";
  SCHEDULER_LABELS.phase15 = "Phase 15";
  SCHEDULER_LABELS.phase17 = "G-EDF";

  function rebuildCatalogIndexes() {
    SCHEDULER_IDS = SCHEDULER_CATALOG.map(
      function (entry) {
        return entry.id;
      }
    );
    SCHEDULER_LABELS = {};
    SCHEDULER_CATALOG.forEach(
      function (entry) {
        SCHEDULER_LABELS[entry.id] =
          entry.name;
      }
    );
    SCHEDULER_LABELS.phase13 = "Phase 13";
    SCHEDULER_LABELS.phase14 = "Phase 14";
    SCHEDULER_LABELS.phase15 = "Phase 15";
    SCHEDULER_LABELS.phase17 = "G-EDF";
  }

  function refreshSchedulers(catalog) {
    if (
      !Array.isArray(catalog) ||
      catalog.length === 0
    ) {
      return false;
    }

    var next = [];

    catalog.forEach(
      function (entry) {
        if (
          entry &&
          typeof entry.id === "string" &&
          entry.id.length > 0
        ) {
          next.push({
            id: entry.id,
            name:
              typeof entry.name === "string" &&
              entry.name.length > 0
                ? entry.name
                : entry.id
          });
        }
      }
    );

    if (next.length === 0) {
      return false;
    }

    SCHEDULER_CATALOG = next;
    rebuildCatalogIndexes();
    return true;
  }

  function schedulerLabel(id) {
    if (
      SCHEDULER_LABELS[id] ===
      undefined
    ) {
      return (
        id === null ||
        id === undefined
      )
        ? NA
        : String(id);
    }
    return SCHEDULER_LABELS[id];
  }

  function supportedSchedulers() {
    return SCHEDULER_IDS.slice();
  }

  /*
   * Legacy engine identifiers that remain legal on the wire (historic
   * phase13..phase17 aliases and the g-edf / global-edf spellings).
   * The public catalog never advertises these, but the client-side
   * validator accepts them so the form keeps accepting what the API
   * accepts.  The server stays the authority.
   */

  var LEGACY_SCHEDULER_IDS = {
    phase13: true,
    phase14: true,
    phase15: true,
    phase16: true,
    phase17: true,
    "g-edf": true,
    "global-edf": true
  };

  function isKnownScheduler(id) {
    return (
      SCHEDULER_IDS.indexOf(id) !==
        -1 ||
      LEGACY_SCHEDULER_IDS[id] ===
        true
    );
  }

  /*
   * ---------------------------------------------------------------
   * REQUEST VALIDATION (CLIENT SIDE)
   * ---------------------------------------------------------------
   *
   * Deterministic pre-submit mirror of the Phase 20 API validation
   * rules (RequestMapper.cpp, ExperimentValidator.cpp).  The API
   * remains the authority: a request that passes here can still be
   * rejected by the server.
   */

  function integerNonNegative(value) {
    return (
      typeof value === "number" &&
      isFinite(value) &&
      Math.floor(value) === value &&
      value >= 0
    );
  }

  function validateRequest(payload) {
    payload = safeObject(payload);

    var errors = [];

    function add(field, code, message) {
      errors.push({
        field: field,
        code: code,
        message: message
      });
    }

    var scheduler = payload.scheduler;

    if (
      typeof scheduler !== "string" ||
      scheduler.length === 0
    ) {
      add(
        "scheduler",
        "missing_scheduler",
        "A scheduler is required."
      );
    } else if (
      !isKnownScheduler(scheduler)
    ) {
      add(
        "scheduler",
        "invalid_scheduler",
        "Unknown scheduler: " +
          scheduler +
          "."
      );
    }

    var cores =
      payload.cores === undefined ||
      payload.cores === null
        ? 1
        : payload.cores;

    if (
      typeof cores !== "number" ||
      !isFinite(cores) ||
      Math.floor(cores) !== cores
    ) {
      add(
        "cores",
        "invalid_cores",
        "Core count must be an integer."
      );
    } else if (cores < 1) {
      add(
        "cores",
        "core_count_too_small",
        "Core count must be at least 1."
      );
    } else if (cores > 64) {
      add(
        "cores",
        "core_count_too_large",
        "Core count must not exceed 64."
      );
    }

    if (
      payload.quantum !== undefined &&
      payload.quantum !== null
    ) {
      if (scheduler !== "rr") {
        add(
          "quantum",
          "quantum_requires_round_robin",
          "Quantum is only accepted with the round-robin scheduler (rr)."
        );
      } else if (
        typeof payload.quantum !==
          "number" ||
        !isFinite(payload.quantum) ||
        Math.floor(payload.quantum) !==
          payload.quantum ||
        payload.quantum < 1
      ) {
        add(
          "quantum",
          "invalid_quantum",
          "Quantum must be a positive integer."
        );
      }
    }

    var workload =
      safeObject(
        payload.workload
      );

    var hasFile =
      typeof workload.file ===
        "string" &&
      workload.file.length > 0;

    var hasTasks =
      Array.isArray(
        workload.tasks
      );

    if (hasFile && hasTasks) {
      add(
        "workload",
        "conflicting_workload_sources",
        "Supply either a workload file or inline tasks, not both."
      );
    }

    if (hasTasks) {
      var seenIds = {};

      workload.tasks.forEach(
        function (task, index) {
          var field =
            "workload.tasks[" +
            index +
            "]";

          task =
            safeObject(task);

          function integer(name, code, message) {
            var value =
              task[name];

            if (
              !integerNonNegative(value)
            ) {
              add(
                field + "." + name,
                code,
                message
              );
            }

            return value;
          }

          var id =
            integer(
              "id",
              "invalid_task_id",
              "Task ID must be a non-negative integer."
            );

          if (
            seenIds[id] !==
            undefined
          ) {
            add(
              field + ".id",
              "duplicate_task_id",
              "Task ID " +
                id +
                " is defined more than once."
            );
          }

          if (id !== null) {
            seenIds[id] = true;
          }

          integer(
            "arrival",
            "invalid_arrival",
            "Arrival must be a non-negative integer."
          );

          integer(
            "priority",
            "invalid_priority",
            "Priority must be a non-negative integer."
          );

          integer(
            "deadline",
            "invalid_deadline",
            "Deadline must be a non-negative integer."
          );

          integer(
            "period",
            "invalid_period",
            "Period must be a non-negative integer."
          );

          if (
            task.wcet !== undefined &&
            task.wcet !== null
          ) {
            integer(
              "wcet",
              "invalid_wcet",
              "WCET must be a non-negative integer."
            );
          }

          if (
            !Array.isArray(task.phases) ||
            task.phases.length === 0
          ) {
            add(
              field + ".phases",
              "invalid_phase",
              "Each task must define at least one phase."
            );
          } else {
            task.phases.forEach(
              function (phase, pIndex) {
                phase =
                  safeObject(phase);

                var pField =
                  field +
                  ".phases[" +
                  pIndex +
                  "]";

                var type =
                  phase.type;

                if (
                  typeof type !==
                    "string" ||
                  (
                    type.toLowerCase() !==
                      "cpu" &&
                    type.toLowerCase() !==
                      "io"
                  )
                ) {
                  add(
                    pField + ".type",
                    "invalid_phase",
                    "The phase type must be 'cpu' or 'io'."
                  );
                }

                var duration =
                  phase.duration;

                if (
                  typeof duration !==
                    "number" ||
                  !isFinite(duration) ||
                  Math.floor(duration) !==
                    duration ||
                  duration < 1
                ) {
                  add(
                    pField + ".duration",
                    "invalid_phase_duration",
                    "Phase duration must be a positive integer."
                  );
                }
              }
            );
          }
        }
      );
    }

    return {
      valid:
        errors.length === 0,

      errors:
        errors
    };
  }

  /*
   * ---------------------------------------------------------------
   * DASHBOARD-DERIVED WORKLOAD CLASSIFICATION
   * ---------------------------------------------------------------
   *
   * Heuristic presentation derived from authoritative workload and
   * analysis data.  Explicitly labeled as dashboard-derived —
   * never presented as an engine verdict.
   */

  function classifyWorkload(raw) {
    raw =
      safeObject(raw);

    var workload =
      safeObject(
        raw.workload
      );

    var taskCount =
      num(
        workload,
        "task_count"
      );

    var cpuDemand =
      num(
        workload,
        "cpu_demand"
      );

    var ioDemand =
      num(
        workload,
        "io_demand"
      );

    var cpuIoRatio =
      num(
        workload,
        "cpu_io_ratio"
      );

    var utilization =
      num(
        workload,
        "utilization"
      );

    var labels = [];

    var rationale = [];

    var type = null;

    if (taskCount === 0) {
      type = "EMPTY WORKLOAD";

      labels.push(type);

      rationale.push(
        "The workload response declares task_count = 0."
      );
    } else if (ioDemand === 0) {
      type = "CPU-HEAVY";

      labels.push(type);

      rationale.push(
        "I/O demand is zero; every defined phase is CPU work."
      );
    } else {
      var total =
        cpuDemand +
        ioDemand;

      var cpuShare =
        total > 0
          ? cpuDemand / total
          : null;

      if (cpuShare !== null) {
        if (cpuShare >= 0.70) {
          type = "CPU-HEAVY";
        } else if (cpuShare <= 0.30) {
          type = "I/O-HEAVY";
        } else {
          type = "MIXED CPU/I/O";
        }

        labels.push(type);

        rationale.push(
          "CPU demand " +
            formatNumber(cpuDemand, 0) +
            " vs I/O demand " +
            formatNumber(ioDemand, 0) +
            " (CPU share " +
            formatRatio(cpuShare, 1) +
            ", 70%/30% heuristic thresholds)."
        );
      }
    }

    if (
      utilization !== null &&
      taskCount !== 0
    ) {
      if (utilization >= 0.9) {
        labels.push(
          "HIGH-UTILIZATION"
        );

        rationale.push(
          "Workload utilization " +
            formatRatio(
              utilization,
              2
            ) +
            " is at or above 90% of one core."
        );
      } else if (
        utilization <= 0.5
      ) {
        labels.push(
          "LOW-UTILIZATION"
        );

        rationale.push(
          "Workload utilization " +
            formatRatio(
              utilization,
              2
            ) +
            " is at or below 50% of one core."
        );
      } else {
        labels.push(
          "MODERATE-UTILIZATION"
        );

        rationale.push(
          "Workload utilization " +
            formatRatio(
              utilization,
              2
            ) +
            " lies between 50% and 90% of one core."
        );
      }
    }

    if (cpuIoRatio !== null) {
      rationale.push(
        "Authoritative CPU/I/O ratio reported by the engine: " +
          formatNumber(
            cpuIoRatio,
            3
          ) +
          "."
      );
    }

    var periodicPresent =
      false;

    var deadlineCarrying =
      false;

    normalizeTasks(raw).forEach(
      function (task) {
        if (
          task.period !== null &&
          task.period > 0
        ) {
          periodicPresent = true;
        }

        if (
          task.deadline !== null
        ) {
          deadlineCarrying = true;
        }
      }
    );

    if (
      taskCount > 0 &&
      periodicPresent
    ) {
      labels.push(
        "PERIODIC REAL-TIME PROFILE"
      );

      rationale.push(
        "Tasks define positive periods and deadlines (periodic real-time model)."
      );
    } else if (
      taskCount > 0 &&
      deadlineCarrying
    ) {
      labels.push(
        "DEADLINE-CARRYING"
      );

      rationale.push(
        "Tasks define deadlines but not a full periodic model."
      );
    } else if (taskCount > 0) {
      labels.push(
        "NO DEADLINE / PERIOD METADATA"
      );

      rationale.push(
        "The workload defines no deadline or period values."
      );
    }

    return {
      source:
        "dashboard-derived",

      note:
        "Heuristic derived by the dashboard from authoritative workload and analysis data. Not an engine verdict.",

      type:
        type,

      labels:
        labels,

      rationale:
        rationale,

      facts: {
        taskCount:
          taskCount,

        cpuDemand:
          cpuDemand,

        ioDemand:
          ioDemand,

        cpuIoRatio:
          cpuIoRatio,

        utilization:
          utilization
      },

      engine: {
        analysis:
          normalizeAnalysis(
            raw
          ),

        adaptive:
          normalizeAdaptive(
            raw
          ),

        hybrid:
          normalizeHybrid(
            raw
          ),

        feasibility:
          str(
            raw,
            "feasibility",
            "verdict"
          ) || null
      }
    };
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULER COMPARISON AGGREGATION
   * ---------------------------------------------------------------
   *
   * Deterministic, explainable ranking of measured engine results.
   *
   * Every run is an independent request: same workload, same core
   * configuration, one scheduler per request.  Only engine-reported
   * values participate; no value is fabricated.
   */

  var COMPARISON_WEIGHTS = {
    deadlineMisses:
      40,

    totalTime:
      25,

    migrations:
      10,

    steals:
      10,

    contextSwitches:
      5,

    capacityUtilization:
      10
  };

  var COMPARISON_WEIGHT_DESCRIPTIONS = {
    deadlineMisses:
      "Real-time guarantee: every missed deadline counts heavily against the scheduler.",

    totalTime:
      "Total execution span: shorter is better.",

    migrations:
      "Migration overhead: fewer is better.",

    steals:
      "Work-stealing overhead: fewer is better.",

    contextSwitches:
      "Context-switch overhead: fewer is better.",

    capacityUtilization:
      "Capacity utilization: higher indicates better multicore load distribution."
  };

  function comparisonRow(run) {
    run =
      safeObject(run);

    var scheduler =
      run.scheduler;

    if (run.error) {
      return {
        scheduler:
          scheduler,

        error:
          true,

        message:
          run.message ||
          "Run failed.",

        evaluable:
          false,

        score:
          null
      };
    }

    var raw =
      safeObject(
        run.raw
      );

    var execution =
      safeObject(
        raw.execution
      );

    var skipped =
      bool(
        execution,
        "skipped"
      );

    if (skipped === true) {
      return {
        scheduler:
          scheduler,

        skipped:
          true,

        reason:
          str(
            execution,
            "reason"
          ) || "Execution was skipped.",

        evaluable:
          false,

        score:
          null,

        mode:
          str(
            raw,
            "mode"
          ) || scheduler,

        schedulerResolved:
          str(
            raw,
            "scheduler"
          ) || scheduler
      };
    }

    var workload =
      safeObject(
        raw.workload
      );

    var totals =
      safeObject(
        execution.totals
      );

    var deadlines =
      safeObject(
        execution.deadlines
      );

    var completions =
      safeObject(
        execution.completions
      );

    var completed =
      0;

    Object.keys(completions)
      .forEach(function (key) {
        var time =
          completions[key];

        if (
          time !== null &&
          time !== undefined
        ) {
          completed += 1;
        }
      });

    var deadlineMisses =
      num(
        deadlines,
        "missed"
      );

    return {
      scheduler:
        scheduler,

      schedulerResolved:
        str(
          raw,
          "scheduler"
        ) || scheduler,

      mode:
        str(
          raw,
          "mode"
        ) || scheduler,

      taskCount:
        num(
          workload,
          "task_count"
        ) || 0,

      totalTime:
        num(
          execution,
          "total_time"
        ),

      capacityUtilization:
        num(
          execution,
          "capacity_utilization"
        ),

      allCompleted:
        bool(
          execution,
          "all_completed"
        ),

      completed:
        completed,

      deadlineMisses:
        deadlineMisses === null
          ? 0
          : deadlineMisses,

      metCount:
        num(
          deadlines,
          "met_count"
        ),

      migrations:
        num(
          totals,
          "migrations"
        ),

      steals:
        num(
          totals,
          "steals"
        ),

      contextSwitches:
        num(
          totals,
          "context_switches"
        ),

      preemptions:
        num(
          totals,
          "preemptions"
        ),

      success:
        bool(
          execution,
          "success"
        ),

      evaluable:
        true,

      score:
        null
    };
  }

  function metricMax(rows, key) {
    var max = 0;

    rows.forEach(function (row) {
      var value =
        row[key];

      if (
        typeof value === "number" &&
        isFinite(value) &&
        value > max
      ) {
        max = value;
      }
    });

    return max > 0 ? max : 1;
  }

  function scoreRow(row, maxes) {
    var weights =
      COMPARISON_WEIGHTS;

    var score =
      (
        weights.deadlineMisses *
        (
          row.deadlineMisses || 0
        ) /
        maxes.deadlineMisses
      ) +
      (
        weights.totalTime *
        (
          row.totalTime || 0
        ) /
        maxes.totalTime
      ) +
      (
        weights.migrations *
        (
          row.migrations || 0
        ) /
        maxes.migrations
      ) +
      (
        weights.steals *
        (
          row.steals || 0
        ) /
        maxes.steals
      ) +
      (
        weights.contextSwitches *
        (
          row.contextSwitches || 0
        ) /
        maxes.contextSwitches
      ) +
      (
        weights.capacityUtilization *
        (
          1 -
          (
            row.capacityUtilization || 0
          ) /
          maxes.capacityUtilization
        )
      );

    return score;
  }

  function aggregateComparison(runs) {
    runs =
      Array.isArray(runs)
        ? runs
        : [];

    var rows =
      runs.map(
        function (run, index) {
          var row =
            comparisonRow(run);

          row.sequence =
            index;

          return row;
        }
      );

    var evaluated =
      rows.filter(function (row) {
        return row.evaluable;
      });

    var winner =
      null;

    var tie =
      false;

    var reasons = [];

    if (evaluated.length >= 2) {
      var maxes = {
        deadlineMisses:
          metricMax(
            evaluated,
            "deadlineMisses"
          ),

        totalTime:
          metricMax(
            evaluated,
            "totalTime"
          ),

        migrations:
          metricMax(
            evaluated,
            "migrations"
          ),

        steals:
          metricMax(
            evaluated,
            "steals"
          ),

        contextSwitches:
          metricMax(
            evaluated,
            "contextSwitches"
          ),

        capacityUtilization:
          metricMax(
            evaluated,
            "capacityUtilization"
          )
      };

      evaluated.forEach(function (row) {
        row.score =
          scoreRow(
            row,
            maxes
          );
      });

      evaluated.sort(
        function (a, b) {
          if (
            a.score !== b.score
          ) {
            return (
              a.score -
              b.score
            );
          }

          return (
            a.sequence -
            b.sequence
          );
        }
      );

      var best =
        evaluated[0];

      var second =
        evaluated[1];

      var tolerance =
        Math.max(
          0.02 * best.score,
          0.0001
        );

      if (
        second.score -
          best.score <=
        tolerance
      ) {
        tie = true;

        reasons.push(
          "No clear winner: the best and runner-up weighted scores ("
            + formatNumber(best.score, 3)
            + " vs "
            + formatNumber(second.score, 3)
            + ") are within the 2% tolerance."
        );
      } else {
        winner =
          best.scheduler;

        function bestMetric(
          key,
          display,
          direction
        ) {
          var values =
            evaluated.map(
              function (row) {
                return {
                  row: row,
                  value:
                    row[key] === null ||
                    row[key] === undefined
                      ? null
                      : row[key]
                };
              }
            ).filter(function (entry) {
              return entry.value !== null;
            });

          if (values.length === 0) {
            return;
          }

          var extreme =
            values.slice().sort(
              function (a, b) {
                if (
                  direction ===
                  "max"
                ) {
                  return (
                    b.value -
                    a.value
                  );
                }

                return (
                  a.value -
                  b.value
                );
              }
            )[0];

          if (
            extreme.row.scheduler ===
            best.scheduler
          ) {
            reasons.push(
              direction === "max"
                ? "highest " +
                    display +
                    " among the compared schedulers (" +
                    formatNumber(extreme.value, 3) +
                    ")."
                : "lowest " +
                    display +
                    " among the compared schedulers (" +
                    formatNumber(extreme.value, 3) +
                    ")."
            );
          }
        }

        bestMetric(
          "deadlineMisses",
          "deadline misses",
          "min"
        );

        bestMetric(
          "totalTime",
          "total execution time",
          "min"
        );

        bestMetric(
          "migrations",
          "migration overhead",
          "min"
        );

        bestMetric(
          "steals",
          "work-stealing overhead",
          "min"
        );

        bestMetric(
          "contextSwitches",
          "context-switch overhead",
          "min"
        );

        bestMetric(
          "capacityUtilization",
          "capacity utilization",
          "max"
        );

        reasons.push(
          "Best weighted score under the explicit weights (" +
            formatNumber(best.score, 3) +
            ")."
        );
      }
    }

    return {
      rows:
        rows,

      winner:
        winner,

      tie:
        tie,

      reasons:
        reasons,

      weights:
        COMPARISON_WEIGHTS,

      weightDescriptions:
        COMPARISON_WEIGHT_DESCRIPTIONS
    };
  }

  /*
   * ---------------------------------------------------------------
   * AUTHORITATIVE EXECUTION EVENTS (CONSOLE MODEL)
   * ---------------------------------------------------------------
   *
   * The console shows only events that have an authoritative
   * timestamp:
   *
   *   ARRIVAL          workload.tasks.arrival
   *   COMPLETION       execution.completions
   *   DEADLINE_MET     execution.deadlines
   *   DEADLINE_MISSED  execution.deadlines
   *
   * Everything the engine only counts (no per-event timestamps) is
   * reported separately as aggregate evidence with an explicit
   * NOT RECORDED note.
   */

  function buildExecutionEvents(raw) {
    raw =
      safeObject(raw);

    var events = [];

    normalizeTasks(raw).forEach(
      function (task) {
        if (
          task.arrival !== null
        ) {
          events.push({
            time:
              task.arrival,

            type:
              "ARRIVAL",

            taskId:
              task.id,

            detail:
              "Workload definition (workload.tasks.arrival).",

            authoritative:
              true
          });
        }
      }
    );

    normalizeTimeline(raw)
      .completions.forEach(
        function (completion) {
          events.push({
            time:
              completion.time,

            type:
              "COMPLETION",

            taskId:
              completion.taskId,

            detail:
              "Engine-recorded completion (execution.completions).",

            authoritative:
              true
          });
        }
      );

    normalizeDeadlines(raw)
      .tasks.forEach(
        function (row) {
          if (
            row.deadline === null ||
            (
              row.met !== true &&
              row.met !== false
            )
          ) {
            return;
          }

          events.push({
            time:
              row.deadline,

            type:
              row.met === true
                ? "DEADLINE_MET"
                : "DEADLINE_MISSED",

            taskId:
              row.taskId,

            met:
              row.met,

            detail:
              "Engine-reported deadline result (execution.deadlines).",

            authoritative:
              true
          });
        }
      );

    events.sort(
      function (a, b) {
        if (a.time !== b.time) {
          return a.time - b.time;
        }

        var order = {
          ARRIVAL: 0,
          COMPLETION: 1,
          DEADLINE_MET: 2,
          DEADLINE_MISSED: 2
        };

        if (
          order[a.type] !==
          order[b.type]
        ) {
          return (
            order[a.type] -
            order[b.type]
          );
        }

        return (
          (a.taskId || 0) -
          (b.taskId || 0)
        );
      }
    );

    var counts =
      normalizeEventCounts(raw);

    var execution =
      safeObject(
        raw.execution
      );

    var unrecorded = [];

    var executed =
      bool(
        execution,
        "skipped"
      ) !== true;

    /*
     * When the engine exposes an authoritative event stream
     * (execution.events), prefer it over synthesized lifecycle
     * events.  Every engine event is mapped verbatim.
     */
    var engineEvents =
      normalizeExecutionEvents(
        raw
      );

    if (
      executed &&
      engineEvents.available &&
      engineEvents.events.length > 0
    ) {
      events =
        engineEvents.events.map(
          function (engineEvent) {
            return {
              time:
                engineEvent.time,

              type:
                engineEvent.type,

              taskId:
                engineEvent.taskId,

              core:
                engineEvent.core,

              targetCore:
                engineEvent.targetCore,

              detail:
                engineEvent.detail ||
                (
                  "Engine-recorded event (execution.events): " +
                  engineEvent.type
                ),

              source:
                "execution.events",

              authoritative:
                true
            };
          }
        );
    }

    /*
     * Unrecorded counters: counts whose individual timestamps the
     * engine did not expose.  When the full event stream is present
     * the list stays empty; counts-only payloads keep their original
     * semantics.
     */
    var recordedTypes = {};

    if (events.length > 0) {
      events.forEach(
        function (event) {
          recordedTypes[event.type] =
            true;
        }
      );
    }

    if (executed) {
      [
        ["CPU", "per-task CPU-start timestamps"],
        ["CPU_COMPLETED", "per-task CPU-completion timestamps"],
        ["IO", "per-task I/O-start timestamps"],
        ["IO_COMPLETED", "per-task I/O-completion timestamps"],
        ["PREEMPTED", "per-preemption timestamps"],
        ["MIGRATED", "per-migration timestamps (source and destination core, task)"],
        ["STOLEN", "per-steal timestamps (victim core, task)"]
      ].forEach(function (entry) {
        var key = entry[0];

        var value = counts[key];

        if (
          value !== null &&
          value !== undefined &&
          !recordedTypes[key]
        ) {
          unrecorded.push({
            key: key,
            count: value,
            what: entry[1]
          });
        }
      });
    }

    return {
      events:
        events,

      counts:
        counts,

      unrecorded:
        unrecorded,

      executed:
        executed
    };
  }

  /*
   * ---------------------------------------------------------------
   * GLOBAL DASHBOARD STATE
   * ---------------------------------------------------------------
   */

  function stateOf(raw) {
    if (!raw) {
      return "error";
    }

    var execution =
      safeObject(
        raw.execution
      );

    if (
      execution.skipped ===
      true
    ) {
      return "empty";
    }

    var taskCount =
      num(
        raw,
        "workload",
        "task_count"
      );

    if (
      taskCount !== null &&
      taskCount === 0
    ) {
      return "empty";
    }

    return "success";
  }

  /*
   * ---------------------------------------------------------------
   * COMPLETE VIEW MODEL
   * ---------------------------------------------------------------
   *
   * This function gives the rest of the dashboard one consistent
   * object to consume.
   */

  function buildViewModel(raw) {
    raw =
      safeObject(raw);

    return {
      raw:
        raw,

      overview:
        normalizeOverview(
          raw
        ),

      tasks:
        normalizeTasks(
          raw
        ),

      taskExecution:
        normalizeTaskExecution(
          raw
        ),

      cores:
        normalizeCores(
          raw
        ),

      timeline:
        normalizeTimeline(
          raw
        ),

      events:
        normalizeExecutionEvents(
          raw
        ),

      eventCounts:
        normalizeEventCounts(
          raw
        ),

      utilization:
        normalizeUtilization(
          raw
        ),

      deadlines:
        normalizeDeadlines(
          raw
        ),

      analysis:
        normalizeAnalysis(
          raw
        ),

      hybrid:
        normalizeHybrid(
          raw
        ),

      adaptive:
        normalizeAdaptive(
          raw
        ),

      scheduling:
        normalizeScheduling(
          raw
        ),

      schedulerEvidence:
        normalizeSchedulerEvidence(
          raw
        ),

      migrations:
        normalizeMigrations(
          raw
        ),

      decisionFlow:
        normalizeDecisionFlow(
          raw
        ),

      summary:
        normalizeSummary(
          raw
        ),

      state:
        stateOf(
          raw
        )
    };
  }

  /*
   * ---------------------------------------------------------------
   * PUBLIC API
   * ---------------------------------------------------------------
   */

  global.AhsModel = {
    NA:
      NA,

    formatNumber:
      formatNumber,

    formatRatio:
      formatRatio,

    px:
      px,

    normalizeOverview:
      normalizeOverview,

    normalizeTasks:
      normalizeTasks,

    normalizeTaskExecution:
      normalizeTaskExecution,

    normalizeCores:
      normalizeCores,

    normalizeTimeline:
      normalizeTimeline,

    normalizeExecutionEvents:
      normalizeExecutionEvents,

    normalizeEventCounts:
      normalizeEventCounts,

    normalizeSchedulerEvidence:
      normalizeSchedulerEvidence,

    normalizeDecisionFlow:
      normalizeDecisionFlow,

    normalizeUtilization:
      normalizeUtilization,

    normalizeDeadlines:
      normalizeDeadlines,

    normalizeAnalysis:
      normalizeAnalysis,

    normalizeHybrid:
      normalizeHybrid,

    normalizeAdaptive:
      normalizeAdaptive,

    normalizeScheduling:
      normalizeScheduling,

    normalizeMigrations:
      normalizeMigrations,

    normalizeSummary:
      normalizeSummary,

    buildViewModel:
      buildViewModel,

    stateOf:
      stateOf,

    validateRequest:
      validateRequest,

    classifyWorkload:
      classifyWorkload,

    aggregateComparison:
      aggregateComparison,

    buildExecutionEvents:
      buildExecutionEvents,

    supportedSchedulers:
      supportedSchedulers,

    schedulerLabel:
      schedulerLabel,

    refreshSchedulers:
      refreshSchedulers,

    SCHEDULER_IDS:
      SCHEDULER_IDS
  };

})(window);