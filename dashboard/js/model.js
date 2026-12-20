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

          criticality:
            str(task, "criticality") || "unspecified",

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
      spans: deriveExecutionSpans(raw, events),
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
              str(event, "note"),
              str(event, "dispatch_policy")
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
   * DERIVED EXECUTION SPANS
   * ---------------------------------------------------------------
   *
   * Reconstructs CPU and I/O intervals by pairing consecutive recorded
   * events (CPU -> CPU_COMPLETED, IO -> IO_COMPLETED).  The intervals
   * are DERIVED from the authoritative event stream; they are never
   * inferred from the submitted phase plan.  OPEN spans are only
   * emitted when a matching completion event exists.
   */

  function deriveExecutionSpans(raw, trace) {
    trace = trace || normalizeExecutionEvents(raw);
    var tasks = {};
    var order = [];
    var openCpu = {};
    var openIo = {};

    function ensure(taskId) {
      var key = String(taskId);

      if (!tasks[key]) {
        tasks[key] = {
          taskId: taskId,
          cpu: [],
          io: [],
          events: []
        };

        order.push(tasks[key]);
      }

      return tasks[key];
    }

    function closeCpu(taskId, endTime) {
      var open = openCpu[String(taskId)];

      if (!open) {
        return;
      }

      if (
        open.start !== null &&
        endTime !== null &&
        endTime >= open.start
      ) {
        ensure(taskId).cpu.push({
          start: open.start,
          end: endTime,
          core: open.core
        });
      }

      delete openCpu[String(taskId)];
    }

    function closeIo(taskId, endTime) {
      var open = openIo[String(taskId)];

      if (!open) {
        return;
      }

      if (
        open.start !== null &&
        endTime !== null &&
        endTime >= open.start
      ) {
        ensure(taskId).io.push({
          start: open.start,
          end: endTime
        });
      }

      delete openIo[String(taskId)];
    }

    trace.events.forEach(function (event) {
      var type = String(event.type || "").toUpperCase();
      var taskId = event.taskId;
      var time = event.time;
      var key = taskId === null ? null : String(taskId);

      if (key !== null) {
        var entry = ensure(taskId);

        entry.events.push({
          time: time,
          type: type,
          core: event.core,
          targetCore: event.targetCore,
          annotation: annotationFor(type),
          authoritative: true
        });
      }

      if (type === "CPU" || type === "CPU_STARTED") {
        if (key !== null) {
          closeCpu(taskId, time);
          openCpu[key] = { start: time, core: event.core };
        }
      } else if (type === "CPU_COMPLETED") {
        if (key !== null) {
          var open = openCpu[key];

          if (open && open.core === null && event.core !== null) {
            open.core = event.core;
          }

          closeCpu(taskId, time);
        }
      } else if (type === "PREEMPTED") {
        if (key !== null) {
          closeCpu(taskId, time);
        }
      } else if (type === "IO" || type === "IO_STARTED") {
        if (key !== null) {
          closeIo(taskId, time);
          openIo[key] = { start: time };
        }
      } else if (type === "IO_COMPLETED") {
        if (key !== null) {
          closeIo(taskId, time);
        }
      }
    });

    return {
      available: trace.available,
      source: trace.source,
      events: trace.events,
      tasks: order
    };
  }

  function annotationFor(type) {
    switch (type) {
      case "ARRIVED":
        return "READY (entry, inferred)";
      case "CPU":
      case "CPU_STARTED":
        return "RUNNING (recorded)";
      case "CPU_COMPLETED":
        return "CPU burst ended (recorded)";
      case "IO":
      case "IO_STARTED":
        return "IO_WAIT (recorded)";
      case "IO_COMPLETED":
        return "READY (inferred)";
      case "PREEMPTED":
        return "READY (inferred after preemption)";
      case "COMPLETED":
        return "DONE (recorded)";
      case "MIGRATED":
        return "MIGRATION (recorded)";
      case "STOLEN":
        return "WORK STEAL (recorded)";
      case "CPU_IDLE":
        return "CPU idle (recorded)";
      default:
        return "RECORDED";
    }
  }

  /**
   * Compute CPU and I/O demand directly from a task's defined phases.
   *
   * @param {Object} task - Task definition
   * @returns {Object} { cpu, io, total }
   */
  function taskDemand(task) {
    task = safeObject(task);

    var cpu = 0;
    var io = 0;

    arr(task, "phases").forEach(function (phase) {
      phase = safeObject(phase);

      var type = str(phase, "type");
      var duration = num(phase, "duration");

      // Task cards render the raw text the user typed while the table and
      // engine payload use the normalized integer.  Accept an exact integer
      // string here so the live per-card demand is not zeroed out by the
      // display layer.  Malformed text is still ignored, not coerced.
      if (duration === null && typeof phase.duration === "string") {
        var text = phase.duration.trim();
        var parsed = Number(text);

        if (
          text !== "" &&
          isFinite(parsed) &&
          Math.floor(parsed) === parsed &&
          String(parsed) === text
        ) {
          duration = parsed;
        }
      }

      if (duration === null || duration <= 0) {
        return;
      }

      if (type === "CPU") {
        cpu += duration;
      } else if (type === "IO" || type === "I/O") {
        io += duration;
      }
    });

    return {
      cpu: cpu,
      io: io,
      total: cpu + io
    };
  }

  /**
   * Reconstruct ready-queue snapshots from recorded engine events.
   *
   * The engine records task-state transitions but not the scheduler's
   * internal queue ordering.  This helper rebuilds, for every recorded
   * timestamp, which tasks were READY, RUNNING, waiting on I/O, or
   * DONE.  The membership is DERIVED from the recorded events; the
   * head/tail ordering is INFERRED and must be labelled as such.
   *
   * @param {Object} raw - Authoritative experiment document
   * @returns {Object} Snapshots plus the recorded queue counters
   */
  function deriveReadyQueueSnapshots(raw) {
    var trace = normalizeExecutionEvents(raw);
    var execution = safeObject(safeObject(raw).execution);
    var queue = safeObject(execution.queue);

    var states = {};
    var readyOrder = [];
    var snapshots = [];
    var enqueueCount = 0;
    var maxReadyObserved = 0;

    function keyOf(taskId) {
      return String(taskId);
    }

    function ensure(taskId) {
      var key = keyOf(taskId);

      if (!states[key]) {
        states[key] = {
          taskId: taskId,
          state: "NOT_ARRIVED",
          core: null,
          since: null
        };
      }

      return states[key];
    }

    function removeReady(taskId) {
      var index = readyOrder.indexOf(keyOf(taskId));

      if (index >= 0) {
        readyOrder.splice(index, 1);
      }
    }

    function makeReady(taskId, time) {
      var entry = ensure(taskId);
      var wasReady = entry.state === "READY";

      removeReady(taskId);

      entry.state = "READY";
      entry.core = null;
      entry.since = time;

      readyOrder.push(keyOf(taskId));

      if (!wasReady) {
        enqueueCount += 1;
      }

      if (readyOrder.length > maxReadyObserved) {
        maxReadyObserved = readyOrder.length;
      }
    }

    function capture(time) {
      var ready = [];
      var running = [];
      var io = [];
      var done = [];
      var notArrived = [];

      readyOrder.forEach(function (key) {
        var entry = states[key];

        if (entry && entry.state === "READY") {
          ready.push({
            taskId: entry.taskId,
            since: entry.since
          });
        }
      });

      Object.keys(states).forEach(function (key) {
        var entry = states[key];

        if (entry.state === "RUNNING") {
          running.push({
            taskId: entry.taskId,
            core: entry.core,
            since: entry.since
          });
        } else if (entry.state === "IO_WAIT") {
          io.push({
            taskId: entry.taskId,
            since: entry.since
          });
        } else if (entry.state === "DONE") {
          done.push(entry.taskId);
        } else if (entry.state === "NOT_ARRIVED") {
          notArrived.push(entry.taskId);
        }
      });

      running.sort(function (a, b) {
        if (a.core === null && b.core === null) {
          return 0;
        }

        if (a.core === null) {
          return 1;
        }

        if (b.core === null) {
          return -1;
        }

        return a.core - b.core;
      });

      snapshots.push({
        time: time,
        ready: ready,
        running: running,
        io: io,
        done: done,
        notArrived: notArrived,
        head: ready.length > 0 ? ready[0].taskId : null,
        tail: ready.length > 0 ? ready[ready.length - 1].taskId : null
      });
    }

    var pendingTime = null;
    var hasPending = false;

    trace.events.forEach(function (event) {
      var time = event.time;

      if (hasPending && time !== pendingTime) {
        capture(pendingTime);
      }

      pendingTime = time;
      hasPending = true;

      var type = String(event.type || "").toUpperCase();
      var taskId = event.taskId;

      if (taskId === null || taskId === undefined) {
        return;
      }

      var entry = ensure(taskId);

      if (type === "ARRIVED") {
        makeReady(taskId, time);
      } else if (type === "CPU" || type === "CPU_STARTED") {
        removeReady(taskId);

        entry.state = "RUNNING";
        entry.core = event.core;
        entry.since = time;
      } else if (type === "CPU_COMPLETED") {
        makeReady(taskId, time);
      } else if (type === "PREEMPTED") {
        makeReady(taskId, time);
      } else if (type === "IO" || type === "IO_STARTED") {
        removeReady(taskId);

        entry.state = "IO_WAIT";
        entry.core = null;
        entry.since = time;
      } else if (type === "IO_COMPLETED") {
        makeReady(taskId, time);
      } else if (type === "COMPLETED") {
        removeReady(taskId);

        entry.state = "DONE";
        entry.core = null;
        entry.since = time;
      }
    });

    if (hasPending) {
      capture(pendingTime);
    }

    return {
      available: trace.available && snapshots.length > 0,
      source: trace.source,
      membership: "DERIVED from recorded events",
      ordering: "INFERRED (queue order is not recorded)",
      recorded: {
        mode: str(queue, "mode") || NA,
        maxReady: num(queue, "max_ready"),
        successfulEnqueues: num(queue, "successful_enqueues")
      },
      derived: {
        maxReady: maxReadyObserved,
        enqueueTransitions: enqueueCount
      },
      snapshots: snapshots
    };
  }

  /**
   * Build a per-task lifecycle from recorded events.
   *
   * Arrival, first CPU start, completion, migrations and steals are all
   * event-derived.  Nothing is simulated and nothing is inferred beyond
   * the explicit event types.
   *
   * @param {Object} raw - Authoritative experiment document
   * @returns {Object} { available, source, tasks }
   */
  function deriveTaskLifecycle(raw) {
    var trace = normalizeExecutionEvents(raw);
    var spans = deriveExecutionSpans(raw);
    var workload = safeObject(safeObject(raw).workload);
    var execution = safeObject(safeObject(raw).execution);
    var deadlineInfo = safeObject(execution.deadlines);
    var deadlineTasks = arr(deadlineInfo, "tasks");
    var order = [];
    var entries = {};

    function ensure(taskId) {
      var key = String(taskId);

      if (!entries[key]) {
        entries[key] = {
          taskId: taskId,
          arrivalTime: null,
          firstCpuStart: null,
          lastCpuEnd: null,
          completion: null,
          deadline: null,
          deadlineMet: null,
          cpuStarts: 0,
          cpuCompletions: 0,
          ioStarts: 0,
          ioCompletions: 0,
          preemptions: 0,
          migrations: 0,
          steals: 0,
          cpuSpans: [],
          ioSpans: [],
          eventCount: 0
        };

        order.push(entries[key]);
      }

      return entries[key];
    }

    deadlineTasks.forEach(function (row) {
      row = safeObject(row);
      var id = num(row, "task_id");

      if (id === null) {
        return;
      }

      var entry = ensure(id);
      entry.deadline = num(row, "deadline");
      entry.deadlineMet = bool(row, "met");
      entry.completion = num(row, "completion");
    });

    arr(workload, "tasks").forEach(function (task) {
      task = safeObject(task);
      var id = num(task, "id");

      if (id === null) {
        return;
      }

      var entry = ensure(id);

      if (entry.deadline === null) {
        entry.deadline = num(task, "deadline");
      }
    });

    trace.events.forEach(function (event) {
      if (event.taskId === null || event.taskId === undefined) {
        return;
      }

      var entry = ensure(event.taskId);
      var type = String(event.type || "").toUpperCase();

      entry.eventCount += 1;

      if (type === "ARRIVED" && entry.arrivalTime === null) {
        entry.arrivalTime = event.time;
      } else if (type === "CPU" || type === "CPU_STARTED") {
        entry.cpuStarts += 1;

        if (entry.firstCpuStart === null) {
          entry.firstCpuStart = event.time;
        }
      } else if (type === "CPU_COMPLETED") {
        entry.cpuCompletions += 1;

        if (event.time !== null) {
          entry.lastCpuEnd = event.time;
        }
      } else if (type === "IO" || type === "IO_STARTED") {
        entry.ioStarts += 1;
      } else if (type === "IO_COMPLETED") {
        entry.ioCompletions += 1;
      } else if (type === "PREEMPTED") {
        entry.preemptions += 1;
      } else if (type === "MIGRATED") {
        entry.migrations += 1;
      } else if (type === "STOLEN") {
        entry.steals += 1;
      } else if (type === "COMPLETED") {
        entry.completion = event.time;
      }
    });

    var spanIndex = {};

    spans.tasks.forEach(function (span) {
      spanIndex[String(span.taskId)] = span;
    });

    order.forEach(function (entry) {
      var span = spanIndex[String(entry.taskId)];

      if (span) {
        entry.cpuSpans = span.cpu.slice();
        entry.ioSpans = span.io.slice();
      }
    });

    order.sort(function (a, b) {
      return a.taskId - b.taskId;
    });

    return {
      available: trace.available,
      source: trace.source,
      tasks: order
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

    var tasks =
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

              hasDeadline:
                bool(
                  row,
                  "has_deadline"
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
        );

    /*
     * The engine now reports assessed_count directly. Older payloads are
     * supported by falling back to has_deadline, then to the absolute
     * deadline (which is arrival + relative deadline).
     */
    var assessed =
      num(
        deadlines,
        "assessed_count"
      );

    if (assessed === null) {
      assessed =
        tasks.filter(
          function (row) {
            if (row.hasDeadline !== null) {
              return (
                row.hasDeadline ===
                true
              );
            }

            return (
              row.deadline !== null &&
              row.deadline > 0
            );
          }
        ).length;
    }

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

      assessedDeadlines:
        assessed,

      tasks:
        tasks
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

  function dynamicSliceSummary(execution) {
    var ticks = arr(execution, "events").filter(function (event) {
      return event.type === "CPU" && Number.isInteger(event.slice_budget) && event.slice_budget > 0;
    }).map(function (event) { return event.slice_budget; });
    if (!ticks.length) return "";
    var range = ticks.reduce(function (bounds, tick) {
      return [Math.min(bounds[0], tick), Math.max(bounds[1], tick)];
    }, [ticks[0], ticks[0]]);
    return "dynamic slices " + range[0] + (range[1] === range[0] ? "" : "–" + range[1]) + " ticks";
  }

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
      dynamicSlices: dynamicSliceSummary(execution),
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

    /*
     * The EDF/RM bounds are single-CPU tests.  When a run executed on more
     * than one core and no G-EDF analytical result was recorded, the recorded
     * execution outcome is the authoritative final result for that run.  A
     * workload with no positive deadlines likewise has no deadline verdict
     * to prove; its recorded completion outcome is the whole result.
     */
    var coreCount =
      overview.cores === null
        ? 1
        : overview.cores;

    var hasGlobalAnalysis =
      !!(analysis.gedf && analysis.gedf.valid === true);

    var executionUsable =
      overview.executionSkipped !== true &&
      overview.executionSuccess !== false;

    if (executionUsable && !hasGlobalAnalysis) {
      if (
        deadlines.assessedDeadlines === 0 &&
        overview.allCompleted === true
      ) {
        statusName = "good";
        verdictLabel = "ALL TASKS COMPLETED (NO DEADLINES)";
        reason =
          "The recorded execution completed every task. The workload " +
          "declares no positive deadline, so no deadline verdict applies.";
      } else if (
        coreCount > 1 &&
        deadlines.assessedDeadlines > 0 &&
        deadlines.missed === 0 &&
        overview.allCompleted === true
      ) {
        statusName = "good";
        verdictLabel = "ALL DEADLINES MET (MULTICORE)";
        reason =
          "The recorded execution completed all tasks within their " +
          "deadlines on " +
          formatNumber(coreCount, 0) +
          " cores. The EDF/RM utilisation bounds are single-CPU tests and " +
          "do not decide this multicore run.";
      } else if (
        coreCount > 1 &&
        deadlines.assessedDeadlines > 0 &&
        deadlines.missed > 0
      ) {
        statusName = "bad";
        verdictLabel = "DEADLINE MISSES (MULTICORE)";
        reason =
          "The recorded multicore execution missed " +
          formatNumber(deadlines.missed, 0) +
          " of " +
          formatNumber(deadlines.assessedDeadlines, 0) +
          " assessed deadlines.";
      }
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
    { id: "fcfs", name: "FCFS" },
    { id: "sjf", name: "SJF" },
    { id: "priority", name: "Priority" },
    { id: "rr", name: "Round Robin" },
    { id: "rr4", name: "Round Robin (Q=4)" },
    { id: "edf", name: "EDF" },
    { id: "rm", name: "Rate Monotonic" },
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
  SCHEDULER_LABELS.phase15 = "Balanced Hybrid";
  SCHEDULER_LABELS.phase16 = "G-EDF";
  SCHEDULER_LABELS.phase17 = "G-EDF";
  SCHEDULER_LABELS.adaptive = "Adaptive";
  SCHEDULER_LABELS.hybrid = "Hybrid";
  SCHEDULER_LABELS.lowestid = "Lowest-ID";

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
    SCHEDULER_LABELS.phase15 = "Balanced Hybrid";
    SCHEDULER_LABELS.phase16 = "G-EDF";
    SCHEDULER_LABELS.phase17 = "G-EDF";
    SCHEDULER_LABELS.adaptive = "Adaptive";
    SCHEDULER_LABELS.hybrid = "Hybrid";
    SCHEDULER_LABELS.lowestid = "Lowest-ID";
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
    adaptive: true,
    hybrid: true,
    lowestid: true,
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
   * PHASE STRING PARSER AND PRETTY-PRINTER
   * ---------------------------------------------------------------
   *
   * Parse phase strings in format "CPU:5,IO:3,CPU:5" and format
   * phase objects back to display strings.
   *
   * Requirements: 20.1, 20.2, 20.3, 20.4, 20.5, 20.6
   */

  /**
   * Parse a phase string into structured phase objects.
   *
   * Format: "CPU:5,IO:3,CPU:5" or "cpu:5,io:3"
   *
   * @param {string} phaseString - The comma-separated phase string
   * @returns {Object} { valid: boolean, phases: Array, errors: Array }
   */
  function parsePhaseString(phaseString) {
    if (typeof phaseString !== "string") {
      return {
        valid: false,
        phases: [],
        errors: ["Phase input must be a string"]
      };
    }

    // Trim whitespace
    phaseString = phaseString.trim();

    // Empty string returns empty valid result
    if (phaseString.length === 0) {
      return {
        valid: true,
        phases: [],
        errors: []
      };
    }

    var phases = [];
    var errors = [];
    var parts = phaseString.split(",");

    for (var i = 0; i < parts.length; i++) {
      var part = parts[i].trim();

      if (part.length === 0) {
        errors.push("Empty phase at position " + (i + 1));
        continue;
      }

      var colonIndex = part.indexOf(":");

      if (colonIndex === -1) {
        errors.push("Phase at position " + (i + 1) + " missing ':' separator (expected format: TYPE:DURATION)");
        continue;
      }

      var type = part.substring(0, colonIndex).trim().toUpperCase();
      var durationStr = part.substring(colonIndex + 1).trim();

      // Validate type
      if (type !== "CPU" && type !== "IO") {
        errors.push("Phase at position " + (i + 1) + " has invalid type '" + type + "' (must be CPU or IO)");
        continue;
      }

      // Validate duration
      var duration = parseInt(durationStr, 10);

      if (isNaN(duration) || !isFinite(duration) || duration < 1 || String(duration) !== durationStr) {
        errors.push("Phase at position " + (i + 1) + " has invalid duration '" + durationStr + "' (must be a positive integer)");
        continue;
      }

      phases.push({
        type: type,
        duration: duration
      });
    }

    return {
      valid: errors.length === 0,
      phases: phases,
      errors: errors
    };
  }

  /**
   * Format phase objects back into display string.
   *
   * @param {Array} phases - Array of phase objects with type and duration
   * @returns {string} Formatted phase string like "CPU:5,IO:3,CPU:5"
   */
  function formatPhaseArray(phases) {
    if (!Array.isArray(phases)) {
      return "";
    }

    var parts = [];

    for (var i = 0; i < phases.length; i++) {
      var phase = safeObject(phases[i]);
      var type = str(phase, "type");
      var duration = num(phase, "duration");

      if (type !== null && duration !== null) {
        parts.push(type.toUpperCase() + ":" + duration);
      }
    }

    return parts.join(",");
  }

  /**
   * Validate a task definition object.
   *
   * @param {Object} task - Task object with id, arrival, deadline, period, priority, phases
   * @param {number} index - Task index for error messages (optional)
   * @returns {Object} { valid: boolean, errors: Array }
   */
  function validateTaskDefinition(task, index) {
    task = safeObject(task);
    var errors = [];
    var fieldPrefix = index !== undefined ? "task[" + index + "]" : "task";

    function addError(field, message) {
      errors.push({
        field: fieldPrefix + "." + field,
        message: message
      });
    }

    // Validate task ID
    var id = task.id;
    if (typeof id !== "number" || !isFinite(id) || Math.floor(id) !== id || id < 1) {
      addError("id", "Task ID must be a positive integer");
    }

    // Validate arrival time
    var arrival = task.arrival;
    if (typeof arrival !== "number" || !isFinite(arrival) || Math.floor(arrival) !== arrival || arrival < 0) {
      addError("arrival", "Arrival time must be a non-negative integer");
    }

    // Validate deadline
    var deadline = task.deadline;
    if (typeof deadline !== "number" || !isFinite(deadline) || Math.floor(deadline) !== deadline || deadline < 0) {
      addError("deadline", "Deadline must be a non-negative integer");
    }

    // Validate period
    var period = task.period;
    if (typeof period !== "number" || !isFinite(period) || Math.floor(period) !== period || period < 0) {
      addError("period", "Period must be a non-negative integer");
    }

    // Validate priority
    var priority = task.priority;
    if (typeof priority !== "number" || !isFinite(priority) || Math.floor(priority) !== priority || priority < 0) {
      addError("priority", "Priority must be a non-negative integer");
    }

    // Validate phases
    if (!Array.isArray(task.phases) || task.phases.length === 0) {
      addError("phases", "Task must have at least one execution phase");
    } else {
      for (var i = 0; i < task.phases.length; i++) {
        var phase = safeObject(task.phases[i]);
        var type = phase.type;
        var duration = phase.duration;

        if (typeof type !== "string") {
          addError("phases[" + i + "].type", "Phase type must be a string");
        } else if (type.toUpperCase() !== "CPU" && type.toUpperCase() !== "IO") {
          addError("phases[" + i + "].type", "Phase type must be 'CPU' or 'IO'");
        }

        if (typeof duration !== "number" || !isFinite(duration) || Math.floor(duration) !== duration || duration < 1) {
          addError("phases[" + i + "].duration", "Phase duration must be a positive integer");
        }
      }

    }

    return {
      valid: errors.length === 0,
      errors: errors
    };
  }

  /**
   * Validate a complete task collection (Task Manager submission gate).
   *
   * Combines per-task structural validation from validateTaskDefinition
   * with collection-level rules the engine enforces (unique task ids).
   *
   * The API remains authoritative; this is a deterministic pre-submit
   * check used to produce clear field-level feedback before submission.
   *
   * @param {Array} tasks - Array of task definition objects
   * @returns {Object} { valid, errors, tasks: [{ valid, errors }] }
   */
  function validateTaskSet(tasks) {
    if (!Array.isArray(tasks)) {
      tasks = [];
    }

    var errors = [];
    var perTask = [];
    var seen = {};

    if (tasks.length === 0) {
      errors.push({
        field: "tasks",
        message: "At least one task is required before submission."
      });
    }

    tasks.forEach(function (task, index) {
      var result = validateTaskDefinition(task, index);

      if (!result.valid) {
        Array.prototype.push.apply(errors, result.errors);
      }

      var id =
        task && typeof task.id === "number" && isFinite(task.id)
          ? task.id
          : null;

      if (id !== null) {
        if (Object.prototype.hasOwnProperty.call(seen, String(id))) {
          var duplicate = {
            field: "task[" + index + "].id",
            message: "Task ID " + id + " is duplicated (first used by task " +
              (seen[String(id)] + 1) + ")."
          };

          result = {
            valid: false,
            errors: result.errors.concat([duplicate])
          };

          errors.push(duplicate);
        } else {
          seen[String(id)] = index;
        }
      }

      perTask.push(result);
    });

    return {
      valid: errors.length === 0,
      errors: errors,
      tasks: perTask
    };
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

  /*
   * ---------------------------------------------------------------
   * WORKLOAD SUMMARY CALCULATOR
   * ---------------------------------------------------------------
   *
   * Calculates aggregate metrics from an array of task definitions.
   *
   * Requirements: 2.7, 17.1, 17.2, 17.3, 17.4, 17.5
   * Design: Data Models > Workload Object Structure
   *
   * INPUT:
   *   tasks: Array of task objects with phases
   *   cores: Number of cores (for utilization calculation)
   *
   * OUTPUT:
   *   {
   *     taskCount: number,
   *     totalCpuDemand: number,
   *     totalIoDemand: number,
   *     cpuIoRatio: number | null,
   *     utilization: number | null,
   *     maxDeadline: number,
   *     hasPeriodic: boolean,
   *     isMulticore: boolean
   *   }
   */
  function calculateWorkloadSummary(tasks, cores) {
    // Default parameters
    if (!Array.isArray(tasks)) {
      tasks = [];
    }

    if (
      typeof cores !== "number" ||
      !isFinite(cores) ||
      cores < 1
    ) {
      cores = 1;
    }

    // Initialize accumulators
    var totalCpuDemand = 0;
    var totalIoDemand = 0;
    var maxDeadline = 0;
    var hasPeriodic = false;
    var periodicCount = 0;
    var periodicDemand = 0;

    // Process each task
    tasks.forEach(
      function (task) {
        task = safeObject(task);

        // Sum phase durations
        var phases = arr(task, "phases");
        var taskCpu = 0;
        phases.forEach(
          function (phase) {
            phase = safeObject(phase);

            var type = str(phase, "type");
            var duration = num(phase, "duration");

            if (duration !== null && duration > 0) {
              if (type === "CPU") {
                taskCpu += duration;
                totalCpuDemand += duration;
              } else if (type === "IO" || type === "I/O") {
                totalIoDemand += duration;
              }
            }
          }
        );

        // Track max deadline
        var deadline = num(task, "deadline");
        if (deadline !== null && deadline > maxDeadline) {
          maxDeadline = deadline;
        }

        // Check for periodic tasks
        var period = num(task, "period");
        if (period !== null && period > 0) {
          hasPeriodic = true;
          periodicCount++;
          periodicDemand += taskCpu / period;
        }
      }
    );

    // Calculate CPU/I/O ratio
    var cpuIoRatio = null;
    if (totalIoDemand > 0) {
      cpuIoRatio = totalCpuDemand / totalIoDemand;
    } else if (totalCpuDemand > 0) {
      // Infinite ratio (all CPU, no I/O)
      cpuIoRatio = Infinity;
    }

    var utilization = tasks.length && periodicCount === tasks.length ? periodicDemand : null;

    return {
      taskCount: tasks.length,
      totalCpuDemand: totalCpuDemand,
      totalIoDemand: totalIoDemand,
      cpuIoRatio: cpuIoRatio,
      utilization: utilization,
      maxDeadline: maxDeadline,
      hasPeriodic: hasPeriodic,
      isMulticore: cores > 1
    };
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

          if (task.criticality !== undefined &&
              (["unspecified", "soft", "hard"].indexOf(task.criticality) === -1 ||
               (task.criticality !== "unspecified" && !(task.deadline > 0)))) {
            add(field + ".criticality", "invalid_criticality",
                "Soft and hard criticality require a positive deadline.");
          }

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
   * WORKLOAD CLASSIFICATION (LABELLED DASHBOARD HEURISTIC)
   * ---------------------------------------------------------------
   *
   * The profile is derived only from authoritative workload fields
   * returned by the engine and is explicitly labelled as a dashboard
   * heuristic - never presented as an engine verdict.  Engine
   * classification data, when recorded, remains available through
   * `engine.adaptive`.
   */

  function classifyWorkload(raw) {
    raw =
      safeObject(raw);

    var workload =
      safeObject(
        raw.workload
      );

    var profile = safeObject(workload.classification);
    if (profile.valid === true) {
      var computeLabels = {CPU_BOUND: "CPU-BOUND", IO_BOUND: "I/O-BOUND", MIXED: "MIXED CPU/I/O", NONE: "EMPTY WORKLOAD"};
      var engineType = computeLabels[profile.compute_mix];
      var engineLabels = [engineType];
      var engineRationale = [
        "Engine totals: " + profile.cpu_ticks + " CPU ticks and " + profile.io_ticks +
          " I/O ticks across " + profile.cores + " configured core(s).",
        profile.hard_real_time + " hard, " + profile.soft_real_time + " soft, and " +
          (profile.task_count - profile.deadlines) + " task(s) without deadlines."
      ];
      if (profile.hard_real_time) engineLabels.push("HARD REAL-TIME");
      if (profile.soft_real_time) engineLabels.push("SOFT REAL-TIME");
      if (typeof profile.periodic_cpu_demand === "number") {
        engineRationale.push("Periodic CPU demand " + formatRatio(profile.periodic_cpu_demand, 2) + " of one core (sum C/T).");
      }
      if (profile.selection_objective) {
        engineRationale.push(profile.selection_objective === "RESPONSE_FIRST" ? "CPU response ranks before turnaround." : "Turnaround ranks before CPU response.");
      }
      return {source: "core engine", note: "Computed from the submitted task phases and timing.",
        type: engineType, labels: engineLabels, rationale: engineRationale,
        facts: {taskCount: profile.task_count, cpuDemand: profile.cpu_ticks, ioDemand: profile.io_ticks,
          cpuIoRatio: profile.cpu_io_ratio, utilization: profile.periodic_cpu_demand},
        engine: {analysis: normalizeAnalysis(raw), adaptive: normalizeAdaptive(raw), hybrid: normalizeHybrid(raw),
          feasibility: str(raw, "feasibility", "verdict") || null}};
    }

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
          task.period > 0 && task.deadline > 0
        ) {
          periodicPresent = true;
        }

        if (
          task.deadline > 0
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
   * Presents measured engine results without any dashboard-derived
   * scoring or weighting.  Every value is reported by the Core Engine.
   */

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

    var deadlineMisses = num(deadlines, "missed");
    var metCount = num(deadlines, "met_count");
    var assessedDeadlines = null;
    if (Array.isArray(workload.tasks)) {
      var assessed = workload.tasks.filter(function (task) { return task.deadline > 0; });
      metCount = assessed.filter(function (task) {
        var completion = completions[task.id];
        return typeof completion === "number" && completion <= task.arrival + task.deadline;
      }).length;
      assessedDeadlines = assessed.length;
      deadlineMisses = assessedDeadlines - metCount;
    } else if (metCount !== null && deadlineMisses !== null) {
      assessedDeadlines = metCount + deadlineMisses;
    }
    var policy = scheduler === "gedf" ? "gedf" : scheduler;
    var theory = safeObject(raw.analysis)[policy];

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

      deadlineMisses: deadlineMisses,
      metCount: metCount,
      assessedDeadlines: assessedDeadlines,
      deadlineSuccess: assessedDeadlines > 0 ? metCount / assessedDeadlines : null,
      theory: theory,
      key: arr(execution, "comparison_key"),
      hardMisses: num(execution, "hard_deadline_misses") || 0,
      selectionKey: arr(execution, "selection_key"),
      selectionObjective: str(raw, "workload", "classification", "selection_objective"),
      coreCount: num(raw, "core_count"),
      turnaround: num(execution, "latency", "turnaround_sum"),
      worstResponse: num(execution, "latency", "max_response"),
      analyticProof: execution.applicable_analytic_proof === true,
      tier: num(execution, "tie_break_priority"),
      quantum: num(raw, "quantum"),
      dynamicSlices: dynamicSliceSummary(execution),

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

      evaluable: execution.all_completed !== false &&
        num(execution, "total_time") !== null && deadlineMisses !== null
    };
  }

  function matchesEngineRatio(reported, numerator, denominator) {
    // The API serializes ratios with six significant digits.
    return typeof reported === "number" &&
      Math.abs(reported - (denominator ? numerator / denominator : 0)) <= 5.1e-7;
  }

  function verifyWorkloadProfile(raw, request) {
    var tasks = request.workload.tasks;
    var workload = safeObject(safeObject(raw).workload);
    var profile = safeObject(workload.classification);
    var summary = calculateWorkloadSummary(tasks, request.cores);
    var arrivals = tasks.map(function (task) { return task.arrival; });
    var deadlineTasks = tasks.filter(function (task) { return task.deadline > 0; });
    var periods = tasks.filter(function (task) { return task.period > 0; }).length;
    var varied = new Set(tasks.map(function (task) { return task.priority; })).size > 1;
    var counts = {CPU: 0, IO: 0};
    tasks.forEach(function (task) {
      task.phases.forEach(function (phase) { counts[phase.type.toUpperCase()]++; });
    });
    var mix = !counts.CPU && !counts.IO ? "NONE" : !counts.IO || summary.cpuIoRatio >= 2
      ? "CPU_BOUND" : summary.cpuIoRatio <= 0.5 ? "IO_BOUND" : "MIXED";
    function matches(reported, expected) {
      return expected === null ? reported === null : typeof reported === "number" &&
        Math.abs(reported - expected) <= Math.abs(expected) * 5.1e-6;
    }
    if (profile.valid !== true || profile.cores !== request.cores || profile.task_count !== tasks.length ||
        profile.cpu_ticks !== summary.totalCpuDemand || profile.io_ticks !== summary.totalIoDemand ||
        profile.cpu_bursts !== counts.CPU || profile.io_bursts !== counts.IO || profile.compute_mix !== mix ||
        profile.first_arrival !== (arrivals.length ? Math.min.apply(null, arrivals) : 0) ||
        profile.last_arrival !== (arrivals.length ? Math.max.apply(null, arrivals) : 0) ||
        profile.release_times !== new Set(arrivals).size || profile.deadlines !== deadlineTasks.length ||
        profile.periodic !== periods || profile.varied_priorities !== varied ||
        profile.periodic_deadlines !== deadlineTasks.filter(function (task) { return task.period > 0; }).length ||
        !matches(profile.cpu_io_ratio, counts.IO ? summary.cpuIoRatio : null) ||
        !matches(profile.periodic_cpu_demand, periods === tasks.length ? summary.utilization : null)) {
      throw new Error("The engine workload profile does not reconcile with the submitted tasks.");
    }
    if (Array.isArray(profile.tasks)) {
      var classes = new Map(profile.tasks.map(function (entry) { return [entry.task_id, entry]; }));
      var hard = 0, soft = 0;
      var invalidClass = tasks.some(function (task) {
        var entry = classes.get(task.id);
        var deadlineClass = task.deadline <= 0 ? "NONE" : task.criticality === "hard"
          ? "HARD_REAL_TIME" : task.criticality === "soft" ? "SOFT_REAL_TIME" : "UNSPECIFIED";
        hard += deadlineClass === "HARD_REAL_TIME" ? 1 : 0;
        soft += deadlineClass === "SOFT_REAL_TIME" ? 1 : 0;
        var cpu = 0, io = 0;
        task.phases.forEach(function (phase) {
          if (phase.type.toUpperCase() === "CPU") cpu += phase.duration;
          else io += phase.duration;
        });
        var computeMix = !cpu && !io ? "NONE" : cpu >= 2 * io ? "CPU_BOUND"
          : 2 * cpu <= io ? "IO_BOUND" : "MIXED";
        return !entry || entry.deadline_class !== deadlineClass || entry.compute_mix !== computeMix;
      });
      if (invalidClass || classes.size !== tasks.length ||
          hard !== profile.hard_real_time || soft !== profile.soft_real_time) {
        throw new Error("The engine per-task workload classifications do not reconcile.");
      }
    }
    if (profile.selection_objective !== undefined &&
        profile.selection_objective !== (mix === "IO_BOUND" ? "RESPONSE_FIRST" : "TURNAROUND_FIRST")) {
      throw new Error("The engine selection objective does not match the workload classification.");
    }
    return profile;
  }

  function verifyTrial(raw, request) {
    var expectedMode = request.scheduler === "gedf" ? "phase17" : request.scheduler;
    var tasks = request.workload.tasks;
    var recorded = normalizeTasks(raw);
    var sameTasks = recorded.length === tasks.length && tasks.every(function (task, i) {
      var actual = recorded[i];
      return ["id", "arrival", "deadline", "period", "priority", "wcet"].every(function (key) {
        return actual[key] === (task[key] || 0);
      }) && actual.criticality === (task.criticality || "unspecified") &&
        actual.phases.length === task.phases.length && actual.phases.every(function (phase, index) {
        return phase.type === task.phases[index].type.toUpperCase() &&
          phase.duration === task.phases[index].duration;
      });
    });
    if (!sameTasks || raw.mode !== expectedMode || raw.core_count !== request.cores ||
        raw.workload.task_count !== tasks.length ||
        (request.quantum !== undefined && raw.quantum !== request.quantum)) {
      throw new Error("The trial does not match the submitted workload or policy.");
    }
    var execution = raw.execution;
    if (execution && execution.skipped === true && execution.reason) return;
    if (!execution || execution.success !== true || !Array.isArray(execution.events)) {
      throw new Error("The trial has no completed execution trace.");
    }

    var elapsed = execution.total_time;
    var capacity = request.cores * elapsed;
    var summary = calculateWorkloadSummary(tasks, request.cores);
    var busy = execution.cpu_busy_time;
    if (busy !== summary.totalCpuDemand || execution.cpu_idle_time !== capacity - busy ||
        !matchesEngineRatio(execution.capacity_utilization, busy, capacity) ||
        !Array.isArray(execution.per_core) || execution.per_core.length !== request.cores ||
        execution.per_core.some(function (core, index) {
          return core.core !== index || core.busy < 0 || core.idle < 0 ||
            core.busy + core.idle !== elapsed || !matchesEngineRatio(core.utilization, core.busy, elapsed);
        }) || execution.per_core.reduce(function (sum, core) { return sum + core.busy; }, 0) !== busy) {
      throw new Error("The trial CPU totals and utilization do not reconcile.");
    }

    var completions = safeObject(execution.completions);
    var deadlineTasks = tasks.filter(function (task) { return task.deadline > 0; });
    var met = deadlineTasks.filter(function (task) {
      return completions[task.id] <= task.arrival + task.deadline;
    }).length;
    var hardMisses = deadlineTasks.filter(function (task) {
      return task.criticality === "hard" && completions[task.id] > task.arrival + task.deadline;
    }).length;
    if (execution.hard_deadline_misses !== undefined &&
        execution.hard_deadline_misses !== hardMisses) {
      throw new Error("The trial hard deadline misses do not reconcile.");
    }
    var deadlines = safeObject(execution.deadlines);
    var records = new Map(arr(deadlines, "tasks").map(function (entry) { return [entry.task_id, entry]; }));
    if (tasks.some(function (task) {
      var completion = completions[task.id];
      return !Number.isInteger(completion) || completion < task.arrival || completion > elapsed;
    }) || Object.keys(completions).length !== tasks.length ||
        deadlines.assessed_count !== deadlineTasks.length || deadlines.met_count !== met ||
        deadlines.missed !== deadlineTasks.length - met || deadlines.all_met !== (met === deadlineTasks.length) ||
        records.size !== deadlineTasks.length || deadlineTasks.some(function (task) {
          var expected = task.arrival + task.deadline;
          var entry = records.get(task.id);
          return !entry || entry.deadline !== expected || entry.completion !== completions[task.id] ||
            entry.met !== (entry.completion <= expected);
        })) {
      throw new Error("The trial completions and deadline totals do not reconcile.");
    }

    var eventCounts = {};
    var firstStarts = new Map();
    var movements = execution.per_core.map(function () { return {MIGRATED: 0, STOLEN: 0}; });
    execution.events.forEach(function (event) {
      eventCounts[event.type] = (eventCounts[event.type] || 0) + 1;
      if (event.type === "CPU" && !firstStarts.has(event.task)) firstStarts.set(event.task, event.time);
      if (event.type === "MIGRATED" || event.type === "STOLEN") {
        if (!movements[event.core] || !movements[event.target_core] || event.core === event.target_core) {
          throw new Error("The trial contains an invalid movement.");
        }
        movements[event.target_core][event.type]++;
      }
    });
    var counters = {MIGRATED: "migrations", STOLEN: "steals", CPU: "context_switches", PREEMPTED: "preemptions"};
    var totals = safeObject(execution.totals);
    if (Object.keys(counters).some(function (type) {
      return totals[counters[type]] !== (eventCounts[type] || 0);
    }) || execution.per_core.some(function (core, i) {
      return core.migrations !== movements[i].MIGRATED || core.steals !== movements[i].STOLEN;
    })) {
      throw new Error("The trial activity counters do not match the execution trace.");
    }

    var latency = safeObject(execution.latency);
    var timing = new Map(arr(latency, "tasks").map(function (entry) { return [entry.task_id, entry]; }));
    var turnaroundSum = 0, waitingSum = 0, responseSum = 0, maxResponse = null;
    if (timing.size !== tasks.length || tasks.some(function (task) {
      var entry = timing.get(task.id);
      var completion = completions[task.id];
      var turnaround = completion - task.arrival;
      var waiting = turnaround - task.phases.reduce(function (sum, phase) { return sum + phase.duration; }, 0);
      var first = firstStarts.has(task.id) ? firstStarts.get(task.id) : null;
      var response = first === null ? null : first - task.arrival;
      turnaroundSum += turnaround;
      waitingSum += waiting;
      if (response !== null) {
        maxResponse = Math.max(maxResponse === null ? 0 : maxResponse, response);
        responseSum += response;
      }
      return !entry || waiting < 0 || (response !== null && response < 0) ||
        entry.completion !== completion || entry.turnaround !== turnaround || entry.waiting !== waiting ||
        entry.first_cpu_start !== first || entry.response !== response;
    }) || latency.task_count !== tasks.length || latency.response_count !== firstStarts.size ||
        latency.turnaround_sum !== turnaroundSum || latency.waiting_sum !== waitingSum ||
        latency.response_sum !== responseSum || latency.max_response !== maxResponse ||
        JSON.stringify(execution.comparison_key) !== JSON.stringify([
          deadlineTasks.length - met, turnaroundSum, maxResponse || 0, responseSum, elapsed, totals.context_switches
        ])) {
      throw new Error("The trial latency metrics and ranking key do not reconcile with the trace.");
    }
    var profile = safeObject(raw.workload.classification);
    if (profile.selection_objective !== undefined) {
      var responseFirst = profile.compute_mix === "IO_BOUND";
      var softTardiness = deadlineTasks.reduce(function (sum, task) {
        return sum + (task.criticality === "soft"
          ? Math.max(0, completions[task.id] - task.arrival - task.deadline) : 0);
      }, 0);
      var latencyKey = responseFirst ? [maxResponse || 0, responseSum, turnaroundSum]
        : [turnaroundSum, maxResponse || 0, responseSum];
      var expected = [hardMisses, deadlineTasks.length - met, softTardiness]
        .concat(latencyKey, [elapsed, totals.context_switches]);
      if (profile.selection_objective !== (responseFirst ? "RESPONSE_FIRST" : "TURNAROUND_FIRST") ||
          execution.soft_deadline_tardiness !== softTardiness ||
          JSON.stringify(execution.selection_key) !== JSON.stringify(expected)) {
        throw new Error("The workload-specific selection key does not reconcile with the trace.");
      }
    }

  }

  function comparisonRank(row) {
    return [
      typeof row.deadlineMisses === "number"
        ? row.deadlineMisses
        : Number.MAX_SAFE_INTEGER,
      row.allCompleted === true ? 0 : 1,
      typeof row.completed === "number"
        ? -row.completed
        : 0,
      typeof row.totalTime === "number" && isFinite(row.totalTime)
        ? row.totalTime
        : Number.MAX_SAFE_INTEGER
    ];
  }

  function compareRank(left, right) {
    for (var index = 0; index < left.length; index += 1) {
      if (left[index] !== right[index]) {
        return left[index] < right[index] ? -1 : 1;
      }
    }

    return 0;
  }


  function measuredCost(row) {
    return row.selectionKey.length === 8 ? row.selectionKey :
      [row.hardMisses, row.key[0], 0].concat(row.key.slice(1));
  }

  function rankingExplanation(best, other) {
    var responseFirst = best.selectionObjective === "RESPONSE_FIRST";
    var labels = ["hard deadline misses", "all deadline misses", "soft deadline tardiness"].concat(
      responseFirst ? ["worst CPU response", "total CPU response", "total turnaround"] :
        ["total turnaround", "worst CPU response", "total CPU response"], ["elapsed ticks", "CPU starts"]);
    var objective = responseFirst ? "I/O-bound workload: CPU response ranks before turnaround."
      : "Turnaround ranks before CPU response.";
    if (!other) return objective;
    var key = measuredCost(best), alternative = measuredCost(other);
    var i = key.findIndex(function (value, index) { return value !== alternative[index]; });
    return i < 0 ? objective : objective + " Compared with " + schedulerLabel(other.scheduler) +
      ", " + labels[i] + " decided the rank (" + key[i] + " vs " + alternative[i] + ").";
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

    var reasons = [];

    if (rows.some(function (row) { return !row.evaluable; })) {
      return {rows: rows, winner: null, tie: false,
        reasons: ["Comparison incomplete. Every candidate must return a completed execution to declare a winner."]};
    }

    if (evaluated.length >= 2 && evaluated.every(function (row) {
      return row.key.length === 6 && row.key.every(function (value) {
        return Number.isSafeInteger(value) && value >= 0;
      }) && [0, 1, 2].includes(row.tier);
    })) {
      var ordered = evaluated.slice().sort(function (a, b) {
        return compareRank(measuredCost(a), measuredCost(b)) ||
          Number(b.analyticProof) - Number(a.analyticProof) || a.tier - b.tier ||
          (a.scheduler < b.scheduler ? -1 : a.scheduler > b.scheduler ? 1 : 0);
      });
      var leader = ordered[0];
      var peers = ordered.filter(function (row) { return compareRank(measuredCost(row), measuredCost(leader)) === 0; });
      var tieBreak = null;
      if (peers.length > 1) {
        var sameProof = peers.filter(function (row) { return row.analyticProof === leader.analyticProof; });
        var sameTier = sameProof.filter(function (row) { return row.tier === leader.tier; });
        tieBreak = sameProof.length === 1 ? "applicable analytical proof" :
          sameTier.length === 1 ? "policy applicability" : "policy ID order";
        reasons.push(peers.length + " policies share the best measured key. " +
          schedulerLabel(leader.scheduler) + " wins the tie by " + tieBreak + ".");
      } else {
        reasons.push(schedulerLabel(leader.scheduler) + " has the lowest measured key.");
      }
      reasons.push("Measured key [" + measuredCost(leader).join(", ") + "]. " +
        rankingExplanation(leader, ordered[peers.length]));
      return {
        rows: rows, winner: leader.scheduler, tie: peers.length > 1, tieBreak: tieBreak,
        measuredLeaders: peers.map(function (row) { return row.scheduler; }), reasons: reasons
      };
    }

    if (evaluated.length < 2) {
      reasons.push(
        "At least two successful runs are required before a recommendation is produced."
      );

      return {
        rows: rows,
        winner: null,
        tie: false,
        reasons: reasons
      };
    }

    var best =
      evaluated[0];

    var bestRank =
      comparisonRank(best);

    evaluated.forEach(
      function (row) {
        var rank =
          comparisonRank(row);

        var order =
          compareRank(rank, bestRank);

        if (order < 0) {
          best =
            row;

          bestRank =
            rank;

        }
      }
    );

    var allMet =
      evaluated.every(function (row) {
        return row.deadlineMisses === 0 && row.allCompleted === true;
      });

    if (allMet) {
      reasons.push(
        "Every evaluated scheduler completed all tasks with zero assessed deadline misses."
      );
    } else {
      reasons.push(
        "Ranking prioritises recorded deadline results, completion, then total execution time."
      );
    }

    var tie = evaluated.some(function (row) {
      return row !== best && compareRank(comparisonRank(row), bestRank) === 0;
    });

    if (tie) {
      reasons.push(
        "No scheduler separated on the measured engine metrics; no preference is claimed."
      );

      return {
        rows: rows,
        winner: null,
        tie: true,
        reasons: reasons
      };
    }

    reasons.push(
      schedulerLabel(best.scheduler) +
        " recorded the best measured result across " +
        evaluated.length +
        " evaluated scheduler runs."
    );

    return {
      rows: rows,
      winner: best.scheduler,
      tie: false,
      reasons: reasons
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

    calculateWorkloadSummary:
      calculateWorkloadSummary,
    validateRequest:
      validateRequest,

    parsePhaseString:
      parsePhaseString,

    formatPhaseArray:
      formatPhaseArray,

    validateTaskDefinition:
      validateTaskDefinition,

    validateTaskSet:
      validateTaskSet,

    taskDemand:
      taskDemand,

    deriveExecutionSpans:
      deriveExecutionSpans,

    deriveReadyQueueSnapshots:
      deriveReadyQueueSnapshots,

    deriveTaskLifecycle:
      deriveTaskLifecycle,

    buildExecutionEvents:
      buildExecutionEvents,

    supportedSchedulers:
      supportedSchedulers,

    schedulerLabel:
      schedulerLabel,

    refreshSchedulers:
      refreshSchedulers,

    classifyWorkload:
      classifyWorkload,

    verifyWorkloadProfile: verifyWorkloadProfile,
    verifyTrial: verifyTrial,
    aggregateComparison:
      aggregateComparison,

    SCHEDULER_IDS:
      SCHEDULER_IDS
  };

})(window);
