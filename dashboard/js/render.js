/*
 * AHS-RTOS Phase 21 Dashboard — Renderer
 *
 * Presentation layer only.
 *
 * Rules:
 *   - No scheduler logic.
 *   - No workload parsing.
 *   - No fabricated telemetry.
 *   - No synthetic RUNNING / READY / IO_WAIT states.
 *   - All displayed execution facts come from the normalized model.
 *   - All API-originated strings are inserted with textContent.
 *
 * Model:
 *   AhsModel
 *
 * Output:
 *   DOM fragments only.
 */

(function (global) {
  "use strict";

  var M = global.AhsModel;

  /*
   * ---------------------------------------------------------------
   * DOM HELPERS
   * ---------------------------------------------------------------
   */

  function el(tag, className, text) {
    var node = document.createElement(tag);

    if (className) {
      node.className = className;
    }

    if (text !== undefined && text !== null) {
      if (Array.isArray(text)) {
        text.forEach(function (item) {
          if (item && item.nodeType) {
            node.appendChild(item);
          } else {
            node.appendChild(
              document.createTextNode(String(item))
            );
          }
        });
      } else if (text && text.nodeType) {
        node.appendChild(text);
      } else {
        node.textContent = String(text);
      }
    }

    return node;
  }

  function value(value) {
    return (
      value === null ||
      value === undefined
    )
      ? M.NA
      : String(value);
  }

  function emptyNote(text, label) {
    var wrap = el("div", "empty-note");

    if (label) {
      wrap.appendChild(
        el("div", "big", label)
      );
    }

    wrap.appendChild(
      el("div", null, text)
    );

    return wrap;
  }

  function badge(text, tone) {
    return el(
      "span",
      "badge" + (tone ? " " + tone : ""),
      text
    );
  }

  function kpi(label, val, sub, tone) {
    var card = el(
      "div",
      "kpi" + (tone ? " " + tone : "")
    );

    card.appendChild(
      el("div", "kpi-label", label)
    );

    card.appendChild(
      el("div", "kpi-value", value(val))
    );

    if (
      sub !== undefined &&
      sub !== null
    ) {
      card.appendChild(
        el("div", "kpi-sub", sub)
      );
    }

    return card;
  }

  function stat(label, val) {
    var item =
      el(
        "span",
        "task-pool-stat"
      );

    item.appendChild(
      el(
        "span",
        "task-pool-stat-label",
        label + ":"
      )
    );

    item.appendChild(
      el(
        "span",
        "task-pool-stat-value",
        value(val)
      )
    );

    return item;
  }

  function table(headers, rows) {
    var wrap = el(
      "div",
      "table-wrap"
    );

    var tbl = el(
      "table",
      "data-table"
    );

    var thead = el("thead");
    var headRow = el("tr");

    headers.forEach(function (header) {
      headRow.appendChild(
        el("th", null, header)
      );
    });

    thead.appendChild(headRow);
    tbl.appendChild(thead);

    var tbody = el("tbody");

    rows.forEach(function (cells) {
      var row = el("tr");

      cells.forEach(function (cell) {
        var td = el("td");

        if (
          cell &&
          cell.nodeType
        ) {
          td.appendChild(cell);
        } else {
          td.textContent =
            cell === null ||
            cell === undefined
              ? ""
              : String(cell);
        }

        row.appendChild(td);
      });

      tbody.appendChild(row);
    });

    tbl.appendChild(tbody);
    wrap.appendChild(tbl);

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * OVERVIEW
   * ---------------------------------------------------------------
   */

  function renderOverview(overview) {
    var grid = el(
      "div",
      "kpi-grid"
    );

    grid.appendChild(
      kpi(
        "Experiment",
        overview.experimentId ||
          M.NA,
        "tracking id"
      )
    );

    grid.appendChild(
      kpi(
        "Program",
        overview.program,
        "experiment schema"
      )
    );

    grid.appendChild(
      kpi(
        "Mode",
        overview.mode,
        "run mode"
      )
    );

    grid.appendChild(
      kpi(
        "Scheduler",
        overview.scheduler,
        "selected policy"
      )
    );

    grid.appendChild(
      kpi(
        "Cores",
        overview.cores,
        "configured cores"
      )
    );

    grid.appendChild(
      kpi(
        "Workload",
        overview.workloadSource,
        "source"
      )
    );

    grid.appendChild(
      kpi(
        "Tasks",
        overview.taskCount,
        "task count"
      )
    );

    grid.appendChild(
      kpi(
        "CPU Demand",
        overview.cpuDemand,
        "total CPU work"
      )
    );

    grid.appendChild(
      kpi(
        "I/O Demand",
        overview.ioDemand,
        "total I/O work"
      )
    );

    grid.appendChild(
      kpi(
        "Total Time",
        overview.totalTime,
        "execution span"
      )
    );

    grid.appendChild(
      kpi(
        "Capacity Utilization",
        M.formatRatio(
          overview.capacityUtilization,
          3
        ),
        "busy / capacity",
        "accent"
      )
    );

    grid.appendChild(
      kpi(
        "All Completed",
        overview.allCompleted === null
          ? M.NA
          : (
              overview.allCompleted
                ? "YES"
                : "NO"
            ),
        overview.allCompleted
          ? "every task finished"
          : "not all tasks finished",
        overview.allCompleted
          ? "good"
          : "bad"
      )
    );

    grid.appendChild(
      kpi(
        "Migrations",
        overview.migrations,
        overview.migrations
          ? "across cores"
          : "none",
        overview.migrations
          ? "info"
          : ""
      )
    );

    grid.appendChild(
      kpi(
        "Work Steals",
        overview.steals,
        overview.steals
          ? "stolen tasks"
          : "none",
        overview.steals
          ? "info"
          : ""
      )
    );

    grid.appendChild(
      kpi(
        "Deadline Misses",
        overview.deadlineMisses,
        "execution result",
        overview.deadlineMisses
          ? "bad"
          : "good"
      )
    );

    grid.appendChild(
      kpi(
        "Feasibility",
        overview.feasibilityVerdict,
        "analytical verdict",
        "accent"
      )
    );

    return grid;
  }

  /*
   * ---------------------------------------------------------------
   * TASK TABLE
   * ---------------------------------------------------------------
   */

  function renderTasks(tasks) {
    if (
      !tasks ||
      tasks.length === 0
    ) {
      return emptyNote(
        "The workload contains no tasks.",
        "EMPTY WORKLOAD"
      );
    }

    var rows =
      tasks.map(function (task) {
        var phaseCell =
          el(
            "span",
            "phase-chips"
          );

        (task.phases || [])
          .forEach(function (phase) {
            phaseCell.appendChild(
              el(
                "span",
                "phase-chip " +
                  (
                    phase.type === "CPU"
                      ? "cpu"
                      : "io"
                  ),
                phase.type +
                  " " +
                  value(
                    phase.duration
                  )
              )
            );
          });

        return [
          value(task.id),
          value(task.arrival),
          value(task.priority),
          value(task.deadline),
          value(task.period),
          value(task.wcet),
          value(task.cpuDemand),
          value(task.ioDemand),
          phaseCell
        ];
      });

    var result =
      table(
        [
          "Task ID",
          "Arrival",
          "Priority",
          "Deadline",
          "Period",
          "WCET",
          "CPU Demand",
          "I/O Demand",
          "Phases"
        ],
        rows
      );

    result.appendChild(
      el(
        "div",
        "panel-hint",
        "Every row represents the workload definition supplied to the engine."
      )
    );

    return result;
  }

  /*
   * ---------------------------------------------------------------
   * TIMELINE
   * ---------------------------------------------------------------
   *
   * IMPORTANT:
   *
   * The timeline contains only authoritative aggregate execution
   * information:
   *
   *   - per-core busy
   *   - per-core idle
   *   - completion timestamps
   *
   * It does NOT invent task execution intervals.
   */

  var replayRegistry = [];
  var activeTimelines = [];

  function registerTimeline(
    wrap,
    timeline
  ) {
    var entry = {
      wrap: wrap,
      timeline: timeline,

      currentTime: 0,
      playing: false,
      speed: 1,

      events: [],
      eventCursor: 0,

      subscribers: [],

      animationFrame: null
    };

    replayRegistry.push(entry);

    activeTimelines.length = 0;
    activeTimelines.push(entry);

    return entry;
  }

  function findEntry(
    timeline
  ) {
    for (
      var i = 0;
      i < replayRegistry.length;
      i++
    ) {
      if (
        replayRegistry[i].timeline ===
        timeline
      ) {
        return replayRegistry[i];
      }
    }

    return null;
  }

  function renderTimeline(
    timeline
  ) {
    if (
      !timeline ||
      timeline.totalTime === null ||
      timeline.totalTime <= 0
    ) {
      return emptyNote(
        "No execution timeline is available for this workload.",
        "NO TIMELINE"
      );
    }

    var wrap =
      el(
        "div",
        "timeline"
      );

    var total =
      timeline.totalTime;

    /*
     * Static authoritative timeline.
     */
    timeline.cores.forEach(
      function (core) {
        var row =
          el(
            "div",
            "timeline-row"
          );

        row.appendChild(
          el(
            "div",
            "timeline-label",
            "Core " +
              value(core.core)
          )
        );

        var canvas =
          el(
            "div",
            "timeline-canvas"
          );

        /*
         * Busy span.
         *
         * This is a real aggregate from the engine.
         */
        if (
          core.busy !== null &&
          core.busy > 0
        ) {
          var busy =
            el(
              "div",
              "timeline-seg busy"
            );

          busy.style.left = "0%";

          busy.style.width =
            M.formatNumber(
              (
                core.busy /
                total
              ) * 100,
              3
            ) + "%";

          canvas.appendChild(busy);
        }

        /*
         * Idle span.
         *
         * It follows the aggregate busy duration.
         * No claim is made that a particular task ran there.
         */
        if (
          core.idle !== null &&
          core.idle > 0
        ) {
          var idle =
            el(
              "div",
              "timeline-seg idle"
            );

          idle.style.left =
            M.formatNumber(
              (
                (
                  total -
                  core.idle
                ) /
                total
              ) * 100,
              3
            ) + "%";

          idle.style.width =
            M.formatNumber(
              (
                core.idle /
                total
              ) * 100,
              3
            ) + "%";

          canvas.appendChild(idle);
        }

        /*
         * Completion markers.
         */
        timeline.completions
          .forEach(
            function (completion) {
              if (
                completion.time ===
                  null ||
                completion.time < 0 ||
                completion.time >
                  total
              ) {
                return;
              }

              var marker =
                el(
                  "div",
                  "timeline-marker"
                );

              marker.style.left =
                M.formatNumber(
                  (
                    completion.time /
                    total
                  ) * 100,
                  3
                ) + "%";

              marker.setAttribute(
                "data-task",
                String(
                  completion.taskId
                )
              );

              marker.setAttribute(
                "data-time",
                String(
                  completion.time
                )
              );

              var c = completion;

              marker.appendChild(
                el(
                  "span",
                  "marker-flag",
                  "T" + c.taskId
                )
              );

              canvas.appendChild(marker);
            }
          );

        /*
         * Engine-recorded migration / steal / preemption events
         * are marked on the source core row when the engine exposed
         * timestamps for them (execution.events).
         */
        (timeline.coreEvents || [])
          .forEach(
            function (event) {
              if (
                event.time === null ||
                event.time === undefined ||
                event.time < 0 ||
                event.time > total
              ) {
                return;
              }

              var rowCore =
                Number(
                  event.core
                );

              if (
                rowCore !==
                core.core
              ) {
                return;
              }

              var marker =
                el(
                  "div",
                  "timeline-marker " +
                    (
                      event.type ===
                        "MIGRATED"
                        ? "migrated"
                        : event.type ===
                            "STOLEN"
                          ? "stolen"
                          : "preempted"
                    )
                );

              marker.style.left =
                M.formatNumber(
                  (
                    event.time /
                    total
                  ) * 100,
                  3
                ) + "%";

              marker.setAttribute(
                "data-time",
                String(
                  event.time
                )
              );

              marker.setAttribute(
                "data-task",
                String(
                  event.taskId
                )
              );

              marker.appendChild(
                el(
                  "span",
                  "marker-flag",
                  (
                    event.type ===
                      "MIGRATED"
                      ? "T" +
                          value(
                            event.taskId
                          ) +
                          "→C" +
                          value(
                            event.targetCore
                          )
                      : event.type ===
                          "STOLEN"
                        ? "T" +
                            value(
                              event.taskId
                            ) +
                            "⇢"
                        : "T" +
                            value(
                              event.taskId
                            ) +
                            "✕"
                  )
                )
              );

              canvas.appendChild(marker);
            }
          );

        /*
         * Playhead is separate from authoritative data.
         * It is merely the viewer position.
         */
        var playhead =
          el(
            "div",
            "timeline-playhead"
          );

        playhead.style.left =
          "0%";

        playhead.style.opacity =
          "0";

        canvas.appendChild(
          playhead
        );

        row.appendChild(
          canvas
        );

        row.appendChild(
          el(
            "div",
            "timeline-stats",
            "busy " +
              value(core.busy) +
              " / idle " +
              value(core.idle) +
              " / total " +
              value(total)
          )
        );

        wrap.appendChild(row);
      }
    );

    var controls =
      el(
        "div",
        "timeline-controls"
      );

    var replayButton =
      el(
        "button",
        "btn-replay",
        "Replay"
      );

    replayButton.type =
      "button";

    controls.appendChild(
      replayButton
    );

    controls.appendChild(
      el(
        "span",
        "panel-hint",
        "Replay moves the viewer playhead across the authoritative execution result. It does not modify the recorded data."
      )
    );

    wrap.appendChild(
      controls
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Busy/idle spans come from execution.per_core. Completion markers come from execution.completions. No task execution interval is fabricated."
      )
    );

    var entry =
      registerTimeline(
        wrap,
        timeline
      );

    replayButton.addEventListener(
      "click",
      function () {
        replayPlay();
      }
    );

    /*
     * Populate event list from already-normalized timeline data.
     */
    entry.events =
      buildReplayFromTimeline(
        timeline
      );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * REPLAY EVENT MODEL
   * ---------------------------------------------------------------
   */

  function buildReplayFromTimeline(
    timeline
  ) {
    if (!timeline) {
      return [];
    }

    var events = [];

    /*
     * Only completion timestamps are guaranteed by the timeline.
     */
    (timeline.completions || [])
      .forEach(
        function (completion) {
          if (
            completion.time ===
              null
          ) {
            return;
          }

          events.push({
            time:
              completion.time,

            type:
              "COMPLETION",

            taskId:
              completion.taskId,

            authoritative:
              true,

            source:
              "execution.completions"
          });
        }
      );

    events.sort(
      function (a, b) {
        if (
          a.time !== b.time
        ) {
          return (
            a.time -
            b.time
          );
        }

        return (
          (a.taskId || 0) -
          (b.taskId || 0)
        );
      }
    );

    return events;
  }

  /*
   * ---------------------------------------------------------------
   * RAW → REPLAY
   * ---------------------------------------------------------------
   *
   * Kept for main.js compatibility.
   *
   * IMPORTANT:
   * We do NOT use local arr()/num()/bool() helpers.
   * The normalized AhsModel is the source of truth.
   */

  function buildReplayFromRaw(
    raw
  ) {
    if (
      !M ||
      typeof M.buildViewModel !==
        "function"
    ) {
      return [];
    }

    var vm =
      M.buildViewModel(
        raw || {}
      );

    var events = [];

    /*
     * When the engine exposed a timestamped event stream
     * (execution.events), replay it verbatim.  Lifecycle synthesis
     * below is the fallback for payloads without one.
     */
    var engineEvents =
      M.normalizeExecutionEvents(
        raw || {}
      );

    if (
      engineEvents.available &&
      engineEvents.events.length > 0
    ) {
      engineEvents.events.forEach(
        function (event) {
          events.push({
            time:
              event.time,

            type:
              event.type,

            taskId:
              event.taskId,

            core:
              event.core,

            targetCore:
              event.targetCore,

            authoritative:
              true,

            source:
              "execution.events"
          });
        }
      );
    } else {
      {
        /*
         * Arrival events are workload-definition facts.
         */
        (vm.tasks || [])
          .forEach(
            function (task) {
              if (
                task.arrival !==
                  null
              ) {
                events.push({
                  time:
                    task.arrival,

                  type:
                    "ARRIVAL",

                  taskId:
                    task.id,

                  authoritative:
                    true,

                  source:
                    "workload.tasks.arrival"
                });
              }
            }
          );

        /*
         * Completion events are execution facts.
         */
        (
          vm.timeline &&
          vm.timeline.completions
            ? vm.timeline.completions
            : []
        ).forEach(
          function (completion) {
            events.push({
              time:
                completion.time,

              type:
                "COMPLETION",

              taskId:
                completion.taskId,

              authoritative:
                true,

              source:
                "execution.completions"
            });
          }
        );

        /*
         * Deadline events are engine-reported deadline facts.
         */
        (
          vm.deadlines &&
          vm.deadlines.tasks
            ? vm.deadlines.tasks
            : []
        ).forEach(
          function (deadline) {
            if (
              deadline.deadline ===
                null
            ) {
              return;
            }

            events.push({
              time:
                deadline.deadline,

              type:
                "DEADLINE",

              taskId:
                deadline.taskId,

              met:
                deadline.met,

              authoritative:
                true,

              source:
                "execution.deadlines"
            });
          }
        );
      }
    }

    events.sort(
      function (a, b) {
        if (
          a.time !== b.time
        ) {
          return (
            a.time -
            b.time
          );
        }

        var order = {
          ARRIVAL: 0,
          CPU: 1,
          CPU_COMPLETED: 2,
          IO: 3,
          IO_COMPLETED: 4,
          PREEMPTED: 5,
          MIGRATED: 6,
          STOLEN: 7,
          COMPLETED: 8,
          COMPLETION: 9,
          DEADLINE: 10,
          DEADLINE_MET: 10,
          DEADLINE_MISSED: 10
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

    replayRegistry.forEach(
      function (entry) {
        entry.events =
          events.slice();

        entry.eventCursor =
          0;

        entry.currentTime =
          0;
      }
    );

    return events;
  }

  /*
   * ---------------------------------------------------------------
   * REPLAY ENGINE
   * ---------------------------------------------------------------
   *
   * This only moves a playhead.
   * It never rewrites authoritative timeline measurements.
   */

  function notify(
    entry
  ) {
    entry.subscribers
      .forEach(
        function (callback) {
          try {
            callback(
              entry.currentTime
            );
          } catch (error) {
            /*
             * Subscriber failures must not break replay.
             */
          }
        }
      );
  }

  function renderPlayhead(
    entry
  ) {
    if (
      !entry ||
      !entry.wrap
    ) {
      return;
    }

    var total =
      entry.timeline.totalTime;

    if (
      !total ||
      total <= 0
    ) {
      return;
    }

    var percent =
      Math.max(
        0,
        Math.min(
          100,
          (
            entry.currentTime /
            total
          ) * 100
        )
      );

    var playheads =
      entry.wrap.querySelectorAll(
        ".timeline-playhead"
      );

    for (
      var i = 0;
      i < playheads.length;
      i++
    ) {
      playheads[i].style.left =
        M.formatNumber(
          percent,
          3
        ) + "%";

      playheads[i].style.opacity =
        entry.playing
          ? "1"
          : "0";
    }

    /*
     * Completion marker emphasis.
     */
    var markers =
      entry.wrap.querySelectorAll(
        ".timeline-marker"
      );

    for (
      var j = 0;
      j < markers.length;
      j++
    ) {
      var t =
        Number(
          markers[j].getAttribute(
            "data-time"
          )
        );

      markers[j].style.opacity =
        entry.currentTime >= t
          ? "1"
          : "0.35";
    }

    /*
     * Simulation clock.
     */
    var clock =
      document.getElementById(
        "simulation-clock"
      );

    if (clock) {
      clock.textContent =
        "T=" +
        M.formatNumber(
          entry.currentTime,
          3
        );
    }
  }

  function replayPlay() {
    replayRegistry.forEach(
      function (entry) {
        if (
          entry.playing
        ) {
          return;
        }

        if (
          entry.currentTime >=
          entry.timeline.totalTime
        ) {
          entry.currentTime =
            0;
        }

        entry.playing =
          true;

        var startedAt =
          null;

        var startTime =
          entry.currentTime;

        function frame(
          now
        ) {
          if (
            !entry.playing
          ) {
            entry.animationFrame =
              null;

            return;
          }

          if (
            startedAt === null
          ) {
            startedAt =
              now;
          }

          var elapsed =
            now -
            startedAt;

          var duration =
            Math.max(
              1500,
              Math.min(
                6000,
                (
                  entry.timeline.totalTime ||
                  1
                ) * 60
              )
            );

          var progress =
            Math.min(
              1,
              elapsed /
                duration
            );

          entry.currentTime =
            startTime +
            (
              entry.timeline.totalTime -
              startTime
            ) *
            progress *
            (
              entry.speed ||
              1
            );

          if (
            entry.currentTime >
            entry.timeline.totalTime
          ) {
            entry.currentTime =
              entry.timeline.totalTime;
          }

          renderPlayhead(
            entry
          );

          notify(
            entry
          );

          if (
            progress < 1 &&
            entry.currentTime <
              entry.timeline.totalTime
          ) {
            entry.animationFrame =
              requestAnimationFrame(
                frame
              );
          } else {
            entry.playing =
              false;

            entry.animationFrame =
              null;

            renderPlayhead(
              entry
            );

            notify(
              entry
            );
          }
        }

        if (
          typeof requestAnimationFrame ===
          "function"
        ) {
          entry.animationFrame =
            requestAnimationFrame(
              frame
            );
        }
      }
    );
  }

  function replayPause() {
    replayRegistry.forEach(
      function (entry) {
        entry.playing =
          false;

        if (
          entry.animationFrame !==
            null &&
          typeof cancelAnimationFrame ===
            "function"
        ) {
          cancelAnimationFrame(
            entry.animationFrame
          );
        }

        entry.animationFrame =
          null;

        renderPlayhead(
          entry
        );
      }
    );
  }

  function replayReset() {
    replayRegistry.forEach(
      function (entry) {
        entry.playing =
          false;

        entry.currentTime =
          0;

        entry.eventCursor =
          0;

        if (
          entry.animationFrame !==
            null &&
          typeof cancelAnimationFrame ===
            "function"
        ) {
          cancelAnimationFrame(
            entry.animationFrame
          );
        }

        entry.animationFrame =
          null;

        renderPlayhead(
          entry
        );

        notify(
          entry
        );
      }
    );
  }

  function replayStep() {
    replayRegistry.forEach(
      function (entry) {
        var events =
          entry.events || [];

        if (
          events.length ===
          0
        ) {
          return;
        }

        var cursor =
          entry.eventCursor || 0;

        if (
          cursor >=
          events.length
        ) {
          return;
        }

        var event =
          events[cursor];

        entry.currentTime =
          event.time;

        entry.eventCursor =
          cursor + 1;

        renderPlayhead(
          entry
        );

        notify(
          entry
        );
      }
    );
  }

  function replaySetSpeed(
    speed
  ) {
    var numericSpeed =
      Number(speed);

    if (
      !isFinite(
        numericSpeed
      ) ||
      numericSpeed <= 0
    ) {
      return;
    }

    replayRegistry.forEach(
      function (entry) {
        entry.speed =
          numericSpeed;
      }
    );
  }

  function replaySubscribe(
    callback
  ) {
    if (
      typeof callback !==
      "function"
    ) {
      return;
    }

    replayRegistry.forEach(
      function (entry) {
        entry.subscribers.push(
          callback
        );
      }
    );
  }

  function startReplay() {
    replayPlay();
    return true;
  }

  /*
   * ---------------------------------------------------------------
   * EVENT STREAM
   * ---------------------------------------------------------------
   *
   * Only authoritative events are shown.
   */

  function renderEventStreamFromRaw(
    raw
  ) {
    var wrap =
      el(
        "div",
        "event-stream-list"
      );

    var events =
      buildReplayFromRaw(
        raw
      );

    if (
      events.length ===
      0
    ) {
      wrap.appendChild(
        emptyNote(
          "No timestamped execution events are available.",
          "NO EVENTS"
        )
      );

      return wrap;
    }

    events.forEach(
      function (event) {
        var row =
          el(
            "div",
            "event-row"
          );

        row.appendChild(
          el(
            "span",
            "event-time",
            "[T=" +
              M.formatNumber(
                event.time,
                3
              ) +
              "]"
          )
        );

        row.appendChild(
          el(
            "span",
            "event-type",
            event.type
          )
        );

        if (
          event.taskId !==
          null &&
          event.taskId !==
          undefined
        ) {
          row.appendChild(
            el(
              "span",
              "event-task",
              "T" +
                event.taskId
            )
          );
        }

        if (
          event.type ===
          "DEADLINE"
        ) {
          row.appendChild(
            badge(
              event.met === true
                ? "MET"
                : event.met === false
                  ? "MISSED"
                  : M.NA,
              event.met === true
                ? "good"
                : event.met === false
                  ? "bad"
                  : ""
            )
          );
        }

        wrap.appendChild(
          row
        );
      }
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * TASK STATE VIEW
   * ---------------------------------------------------------------
   *
   * IMPORTANT:
   *
   * We do not call an unfinished task "READY".
   *
   * The API only guarantees arrival/completion/deadline information.
   */

  function renderTaskStatesFromRaw(
    raw
  ) {
    if (
      !M ||
      typeof M.buildViewModel !==
        "function"
    ) {
      return emptyNote(
        "Task state model unavailable.",
        "NO MODEL"
      );
    }

    var vm =
      M.buildViewModel(
        raw || {}
      );

    var tasks =
      vm.taskExecution || [];

    if (
      tasks.length ===
      0
    ) {
      return emptyNote(
        "No tasks are present.",
        "NO TASKS"
      );
    }

    var rows =
      tasks.map(
        function (task) {
          var lifecycle =
            task.lifecycle || [];

          var state =
            task.completed
              ? "COMPLETED"
              : task.arrived
                ? "ARRIVED"
                : "DEFINED";

          /*
           * Explicitly distinguish unavailable runtime state.
           */
          var runtime =
            task.completed
              ? "COMPLETED"
              : "NOT RECORDED";

          return [
            value(task.taskId),
            value(task.arrival),
            state,
            runtime,
            value(task.deadline),
            value(task.completion),
            task.deadlineMet === true
              ? badge(
                  "MET",
                  "good"
                )
              : task.deadlineMet ===
                  false
                ? badge(
                    "MISSED",
                    "bad"
                  )
                : badge(
                    M.NA,
                    ""
                  ),
            lifecycle.length
          ];
        }
      );

    return table(
      [
        "Task",
        "Arrival",
        "Definition State",
        "Runtime State",
        "Deadline",
        "Completion",
        "Deadline Result",
        "Recorded Stages"
      ],
      rows
    );
  }

  /*
   * ---------------------------------------------------------------
   * CORE VIEW
   * ---------------------------------------------------------------
   */

  function renderCores(
    cores
  ) {
    if (
      !cores ||
      cores.length ===
      0
    ) {
      return emptyNote(
        "No per-core execution data is available.",
        "NO CORES"
      );
    }

    var grid =
      el(
        "div",
        "core-grid"
      );

    cores.forEach(
      function (core) {
        var card =
          el(
            "div",
            "core-card"
          );

        var head =
          el(
            "div",
            "core-head"
          );

        head.appendChild(
          el(
            "div",
            "core-name",
            "Core " +
              value(core.core)
          )
        );

        head.appendChild(
          badge(
            M.formatRatio(
              core.utilization,
              2
            ),
            "info"
          )
        );

        card.appendChild(
          head
        );

        var metrics =
          el(
            "div",
            "core-metrics"
          );

        [
          [
            "Busy",
            core.busy
          ],
          [
            "Idle",
            core.idle
          ],
          [
            "Tasks",
            core.distinctTasks
          ],
          [
            "Context Switches",
            core.contextSwitches
          ],
          [
            "Preemptions",
            core.preemptions
          ],
          [
            "Migrations",
            core.migrations
          ],
          [
            "Steals",
            core.steals
          ]
        ].forEach(
          function (item) {
            metrics.appendChild(
              el(
                "div",
                "metric-line",
                [
                  el(
                    "span",
                    "k",
                    item[0]
                  ),
                  el(
                    "span",
                    "v",
                    value(
                      item[1]
                    )
                  )
                ]
              )
            );
          }
        );

        card.appendChild(
          metrics
        );

        grid.appendChild(
          card
        );
      }
    );

    return grid;
  }

  /*
   * ---------------------------------------------------------------
   * UTILIZATION
   * ---------------------------------------------------------------
   */

  function meter(
    label,
    right,
    fraction
  ) {
    var row =
      el(
        "div",
        "util-row"
      );

    var head =
      el(
        "div",
        "util-head"
      );

    head.appendChild(
      el(
        "span",
        null,
        label
      )
    );

    head.appendChild(
      el(
        "b",
        null,
        value(right)
      )
    );

    row.appendChild(
      head
    );

    var track =
      el(
        "div",
        "bar-track"
      );

    var fill =
      el(
        "div",
        "bar-fill busy"
      );

    var pct =
      (
        typeof fraction ===
          "number" &&
        isFinite(fraction)
      )
        ? Math.max(
            0,
            Math.min(
              1,
              fraction
            )
          ) * 100
        : 0;

    fill.style.width =
      M.formatNumber(
        pct,
        3
      ) + "%";

    track.appendChild(
      fill
    );

    row.appendChild(
      track
    );

    return row;
  }

  function renderUtilization(
    util
  ) {
    var wrap =
      el("div");

    if (
      util.totalTime ===
        null ||
      util.totalTime <=
        0
    ) {
      wrap.appendChild(
        emptyNote(
          "No execution was performed, so no utilization can be shown.",
          "NO UTILIZATION"
        )
      );

      return wrap;
    }

    if (
      util.capacity !==
      null
    ) {
      wrap.appendChild(
        meter(
          "Capacity utilization",
          M.formatRatio(
            util.capacity,
            3
          ),
          util.capacity
        )
      );
    }

    if (
      util.workloadUtilization !==
      null
    ) {
      wrap.appendChild(
        meter(
          "Workload utilization",
          M.formatRatio(
            util.workloadUtilization,
            3
          ),
          util.workloadUtilization
        )
      );
    }

    var totalDemand =
      (
        util.cpuDemand ||
        0
      ) +
      (
        util.ioDemand ||
        0
      );

    if (
      totalDemand > 0
    ) {
      wrap.appendChild(
        meter(
          "CPU workload share",
          value(
            util.cpuDemand
          ) +
            " / " +
            value(
              totalDemand
            ),
          (
            util.cpuDemand ||
            0
          ) /
            totalDemand
        )
      );

      wrap.appendChild(
        meter(
          "I/O workload share",
          value(
            util.ioDemand
          ) +
            " / " +
            value(
              totalDemand
            ),
          (
            util.ioDemand ||
            0
          ) /
            totalDemand
        )
      );
    }

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "CPU/I/O ratio: " +
          value(
            util.cpuIoRatio
          )
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * DEADLINES
   * ---------------------------------------------------------------
   */

  function renderDeadlines(
    deadlines
  ) {
    var wrap =
      el("div");

    var grid =
      el(
        "div",
        "kpi-grid"
      );

    grid.appendChild(
      kpi(
        "All Deadlines Met",
        deadlines.allMet ===
          null
          ? M.NA
          : deadlines.allMet
            ? "YES"
            : "NO",
        "engine result",
        deadlines.allMet
          ? "good"
          : "bad"
      )
    );

    grid.appendChild(
      kpi(
        "Met",
        deadlines.metCount,
        "within deadline",
        "good"
      )
    );

    grid.appendChild(
      kpi(
        "Missed",
        deadlines.missed,
        "deadline violations",
        deadlines.missed
          ? "bad"
          : ""
      )
    );

    wrap.appendChild(
      grid
    );

    if (
      !deadlines.tasks ||
      deadlines.tasks.length ===
        0
    ) {
      return emptyNote(
        "No deadline information is available for this experiment.",
        "NO DEADLINES"
      );
    }

    var rows =
      deadlines.tasks.map(
        function (task) {
          var result =
            task.met === true
              ? badge(
                  "MET",
                  "good"
                )
              : task.met === false
                ? badge(
                    "MISSED",
                    "bad"
                  )
                : badge(
                    M.NA,
                    ""
                  );

          return [
            value(task.taskId),
            value(task.deadline),
            value(task.completion),
            result
          ];
        }
      );

    wrap.appendChild(
      table(
        [
          "Task ID",
          "Deadline",
          "Completion",
          "Result"
        ],
        rows
      )
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Actual execution deadline results are shown separately from analytical schedulability."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * ANALYSIS
   * ---------------------------------------------------------------
   */

  function analysisCard(
    name,
    analysis
  ) {
    var card =
      el(
        "div",
        "analysis-card"
      );

    var status =
      analysis
        ? analysis.status
        : M.NA;

    var tone = "";

    if (
      status ===
      "SCHEDULABLE"
    ) {
      tone =
        "verdict-schedulable";
    } else if (
      status ===
      "NOT_SCHEDULABLE"
    ) {
      tone =
        "verdict-unschedulable";
    } else if (
      status ===
      "INVALID_INPUT"
    ) {
      tone =
        "verdict-invalid";
    }

    if (tone) {
      card.className =
        "analysis-card " +
        tone;
    }

    card.appendChild(
      el(
        "div",
        "an-name",
        name
      )
    );

    card.appendChild(
      el(
        "div",
        "an-status",
        status
      )
    );

    var details = [];

    if (
      analysis &&
      analysis.utilization !==
        null
    ) {
      details.push(
        "utilization " +
          M.formatNumber(
            analysis.utilization,
            4
          )
      );
    }

    if (
      analysis &&
      analysis.bound !==
        null
    ) {
      details.push(
        "bound " +
          M.formatNumber(
            analysis.bound,
            4
          )
      );
    }

    if (
      analysis &&
      analysis.reason
    ) {
      details.push(
        analysis.reason
      );
    }

    card.appendChild(
      el(
        "div",
        "an-reason",
        details.join(
          ". "
        )
      )
    );

    return card;
  }

  function renderAnalysis(
    analysis
  ) {
    var wrap =
      el(
        "div",
        "analysis-grid"
      );

    wrap.appendChild(
      analysisCard(
        "EDF Schedulability",
        analysis.edf
      )
    );

    wrap.appendChild(
      analysisCard(
        "Rate Monotonic",
        analysis.rm
      )
    );

    wrap.appendChild(
      analysisCard(
        "Global EDF",
        analysis.gedf
      )
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Analyzer results are displayed exactly as reported by the authoritative engine."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * HYBRID
   * ---------------------------------------------------------------
   */

  function renderHybrid(
    hybrid
  ) {
    if (!hybrid) {
      return emptyNote(
        "No hybrid scheduling decision was returned.",
        "NOT AVAILABLE"
      );
    }

    var wrap =
      el(
        "div",
        "analysis-grid"
      );

    var card =
      el(
        "div",
        "analysis-card"
      );

    card.appendChild(
      el(
        "div",
        "an-name",
        "Hybrid Scheduling Decision"
      )
    );

    card.appendChild(
      el(
        "div",
        "an-status",
        hybrid.valid
          ? value(
              hybrid.selectedPolicy
            )
          : "INVALID"
      )
    );

    card.appendChild(
      el(
        "div",
        "an-reason",
        hybrid.decisionReason ||
          hybrid.reason ||
          M.NA
      )
    );

    if (
      hybrid.factors &&
      hybrid.factors.length
    ) {
      card.appendChild(
        table(
          [
            "Factor",
            "Value",
            "Description"
          ],
          hybrid.factors.map(
            function (factor) {
              return [
                value(
                  factor.name
                ),
                value(
                  factor.value
                ),
                value(
                  factor.description
                )
              ];
            }
          )
        )
      );
    }

    wrap.appendChild(
      card
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * ADAPTIVE
   * ---------------------------------------------------------------
   */

  function renderAdaptive(
    adaptive
  ) {
    if (!adaptive) {
      return emptyNote(
        "No adaptive classification was returned.",
        "NOT AVAILABLE"
      );
    }

    var wrap =
      el(
        "div",
        "analysis-grid"
      );

    var card =
      el(
        "div",
        "analysis-card"
      );

    var classification =
      adaptive.classification ||
      {};

    var recommendation =
      adaptive.recommendation ||
      {};

    card.appendChild(
      el(
        "div",
        "an-name",
        "Adaptive Workload Classification"
      )
    );

    card.appendChild(
      el(
        "div",
        "an-status",
        value(
          classification.type
        )
      )
    );

    card.appendChild(
      el(
        "div",
        "an-reason",
        "Compute mix: " +
          value(
            classification.computeMix
          ) +
          " | CPU/I/O ratio: " +
          value(
            classification.cpuIoRatio
          ) +
          " | Utilization: " +
          value(
            classification.utilization
          )
      )
    );

    card.appendChild(
      el(
        "div",
        "an-reason",
        "Recommended scheduler: " +
          value(
            recommendation.scheduler
          )
      )
    );

    if (
      recommendation.reason &&
      recommendation.reason !==
        M.NA
    ) {
      card.appendChild(
        el(
          "div",
          "an-reason",
          recommendation.reason
        )
      );
    }

    wrap.appendChild(
      card
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULING
   * ---------------------------------------------------------------
   */

  function renderScheduling(
    scheduling
  ) {
    var wrap =
      el("div");

    var grid =
      el(
        "div",
        "kpi-grid"
      );

    [
      [
        "Scheduler",
        scheduling.scheduler,
        "selected policy"
      ],
      [
        "Mode",
        scheduling.mode,
        "run mode"
      ],
      [
        "Quantum",
        scheduling.quantum,
        "time slice"
      ],
      [
        "Queue",
        scheduling.queueMode,
        "ready queue"
      ],
      [
        "Context Switches",
        scheduling.contextSwitches,
        "recorded"
      ],
      [
        "Preemptions",
        scheduling.preemptions,
        "recorded"
      ],
      [
        "Arrived",
        scheduling.arrived,
        "event count"
      ],
      [
        "Completed",
        scheduling.completed,
        "event count"
      ],
      [
        "Max Ready",
        scheduling.maxReady,
        "peak queue"
      ],
      [
        "Enqueues",
        scheduling.successfulEnqueues,
        "successful"
      ]
    ].forEach(
      function (item) {
        grid.appendChild(
          kpi(
            item[0],
            item[1],
            item[2]
          )
        );
      }
    );

    wrap.appendChild(
      grid
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Scheduling counters are reported engine metadata. They are not recomputed by the dashboard."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * MIGRATION / STEALING
   * ---------------------------------------------------------------
   */

  function renderMigrations(
    migration
  ) {
    var wrap =
      el("div");

    var grid =
      el(
        "div",
        "kpi-grid"
      );

    grid.appendChild(
      kpi(
        "Migrations",
        migration.totals.migrations,
        "total migrated tasks",
        migration.totals.migrations
          ? "info"
          : ""
      )
    );

    grid.appendChild(
      kpi(
        "Work Steals",
        migration.totals.steals,
        "total stolen tasks",
        migration.totals.steals
          ? "info"
          : ""
      )
    );

    grid.appendChild(
      kpi(
        "MIGRATED Events",
        migration.migratedEvents,
        "event trace"
      )
    );

    grid.appendChild(
      kpi(
        "STOLEN Events",
        migration.stolenEvents,
        "event trace"
      )
    );

    wrap.appendChild(
      grid
    );

    var total =
      (
        migration.totals.migrations ||
        0
      ) +
      (
        migration.totals.steals ||
        0
      );

    if (
      total === 0
    ) {
      wrap.appendChild(
        emptyNote(
          "No migrations or work stealing were recorded.",
          "ZERO"
        )
      );

      return wrap;
    }

    var rows =
      migration.perCore.map(
        function (core) {
          return [
            "Core " +
              value(core.core),
            value(
              core.migrations
            ),
            value(
              core.steals
            ),
            (
              core.migrations ||
              0
            ) +
              (
                core.steals ||
                0
              )
          ];
        }
      );

    wrap.appendChild(
      table(
        [
          "Core",
          "Migrations",
          "Steals",
          "Total"
        ],
        rows
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * SUMMARY
   * ---------------------------------------------------------------
   */

  function renderSummary(
    summary
  ) {
    var tone =
      summary.statusName ===
      "good"
        ? "overall-good"
        : summary.statusName ===
          "bad"
          ? "overall-bad"
          : "";

    var banner =
      el(
        "div",
        "summary-banner " +
          tone
      );

    var head =
      el(
        "div",
        "summary-head"
      );

    head.appendChild(
      el(
        "div",
        "summary-verdict",
        summary.verdictLabel
      )
    );

    head.appendChild(
      badge(
        String(
          summary.statusName ||
          "UNKNOWN"
        ).toUpperCase(),
        summary.statusName
      )
    );

    if (
      summary.reason &&
      summary.reason !==
        M.NA
    ) {
      head.appendChild(
        el(
          "div",
          "an-reason",
          summary.reason
        )
      );
    }

    head.appendChild(
      el(
        "div",
        "an-reason",
        "Analytical verdict and actual execution deadline results are kept separate."
      )
    );

    banner.appendChild(
      head
    );

    var grid =
      el(
        "div",
        "summary-grid"
      );

    grid.appendChild(
      el(
        "div",
        "summary-item " +
          (
            summary.allCompleted
              ? "good"
              : "bad"
          ),
        [
          el(
            "div",
            "si-label",
            "All Tasks Completed"
          ),
          el(
            "div",
            "si-value",
            summary.allCompleted ===
              null
              ? M.NA
              : summary.allCompleted
                ? "YES"
                : "NO"
          )
        ]
      )
    );

    grid.appendChild(
      el(
        "div",
        "summary-item",
        [
          el(
            "div",
            "si-label",
            "Total Time"
          ),
          el(
            "div",
            "si-value",
            value(
              summary.totalTime
            )
          )
        ]
      )
    );

    grid.appendChild(
      el(
        "div",
        "summary-item " +
          (
            summary.deadlineMissed
              ? "bad"
              : "good"
          ),
        [
          el(
            "div",
            "si-label",
            "Deadlines Met / Missed"
          ),
          el(
            "div",
            "si-value",
            value(
              summary.deadlineMetCount
            ) +
              " / " +
              value(
                summary.deadlineMissed
              )
          )
        ]
      )
    );

    grid.appendChild(
      el(
        "div",
        "summary-item",
        [
          el(
            "div",
            "si-label",
            "Migrations"
          ),
          el(
            "div",
            "si-value",
            value(
              summary.migrations
            )
          )
        ]
      )
    );

    banner.appendChild(
      grid
    );

    var checksBox =
      el(
        "div",
        "panel"
      );

    checksBox.appendChild(
      el(
        "div",
        "panel-title",
        "Data Consistency"
      )
    );

    var checksGrid =
      el(
        "div",
        "analysis-grid"
      );

    (
      summary.checks ||
      []
    ).forEach(
      function (check) {
        var card =
          el(
            "div",
            "analysis-card"
          );

        card.appendChild(
          el(
            "div",
            "an-name",
            check.label
          )
        );

        card.appendChild(
          el(
            "div",
            "an-status",
            check.valid
              ? "PASS"
              : "WARN"
          )
        );

        card.appendChild(
          el(
            "div",
            "an-reason",
            check.valid
              ? "The API response is self-consistent."
              : "Inconsistency detected; displayed for transparency."
          )
        );

        checksGrid.appendChild(
          card
        );
      }
    );

    checksBox.appendChild(
      checksGrid
    );

    var result =
      el("div");

    result.appendChild(
      banner
    );

    result.appendChild(
      checksBox
    );

    return result;
  }

  /*
   * ---------------------------------------------------------------
   * EVENT CONSOLE (TERMINAL STYLE)
   * ---------------------------------------------------------------
   *
   * Terminal-like list of authoritative events only.  Rows are
   * stamped with data-time so replay can reveal them progressively.
   */

  function renderEventConsole(model) {
    var wrap =
      el(
        "div",
        "event-stream-list"
      );

    if (!model) {
      wrap.appendChild(
        emptyNote(
          "No execution trace is available.",
          "NO EXECUTION TRACE"
        )
      );

      return wrap;
    }

    var events =
      model.events || [];

    var counts =
      model.counts || {};

    var unrecorded =
      model.unrecorded || [];

    if (
      events.length === 0 &&
      unrecorded.length === 0
    ) {
      wrap.appendChild(
        emptyNote(
          "The recorded result contains no timestamped events.",
          "NO EVENTS"
        )
      );

      return wrap;
    }

    events.forEach(
      function (event) {
        var row =
          el(
            "div",
            "event-row"
          );

        row.setAttribute(
          "data-time",
          String(event.time)
        );

        row.appendChild(
          el(
            "span",
            "event-time",
            "[T=" +
              M.formatNumber(
                event.time,
                3
              ) +
              "]"
          )
        );

        var typeClass =
          event.type ===
            "DEADLINE_MISSED"
            ? " bad"
            : event.type ===
                "DEADLINE_MET"
              ? " good"
              : event.type ===
                  "MIGRATED"
                ? " migration"
                : event.type ===
                    "STOLEN"
                  ? " steal"
                  : event.type ===
                      "PREEMPTED"
                    ? " preempted"
                    : event.type ===
                        "CPU" ||
                        event.type ===
                          "CPU_COMPLETED" ||
                        event.type ===
                          "CPU_IDLE"
                      ? " cpu"
                      : event.type ===
                          "IO" ||
                          event.type ===
                            "IO_COMPLETED"
                        ? " io"
                        : "";

        row.appendChild(
          el(
            "span",
            "event-type" +
              typeClass,
            event.type
          )
        );

        if (
          event.taskId !== null &&
          event.taskId !== undefined
        ) {
          row.appendChild(
            el(
              "span",
              "event-task",
              "T" +
                event.taskId
            )
          );
        }

        if (
          event.type ===
          "MIGRATED"
        ) {
          row.appendChild(
            badge(
              "C" +
                value(
                  event.core
                ) +
                " → C" +
                value(
                  event.targetCore
                ),
              "info"
            )
          );
        }

        if (
          event.type ===
          "STOLEN"
        ) {
          row.appendChild(
            badge(
              "FROM C" +
                value(
                  event.core
                ),
              "info"
            )
          );
        }

        if (
          event.type ===
          "PREEMPTED"
        ) {
          row.appendChild(
            badge(
              "PREEMPTED",
              "warn"
            )
          );
        }

        if (
          event.type ===
          "DEADLINE_MET"
        ) {
          row.appendChild(
            badge(
              "MET",
              "good"
            )
          );
        }

        if (
          event.type ===
          "DEADLINE_MISSED"
        ) {
          row.appendChild(
            badge(
              "MISSED",
              "bad"
            )
          );
        }

        row.setAttribute(
          "title",
          (
            event.detail ||
            "Authoritative recorded event."
          )
        );

        wrap.appendChild(
          row
        );
      }
    );

    if (unrecorded.length > 0) {
      var countsHeader =
        el(
          "div",
          "event-group-header",
          "ENGINE COUNTS — NO PER-EVENT TIMESTAMPS EXPOSED"
        );

      wrap.appendChild(
        countsHeader
      );

      unrecorded.forEach(
        function (entry) {
          var row =
            el(
              "div",
              "event-row aggregate"
            );

          row.appendChild(
            el(
              "span",
              "event-type",
              entry.key
            )
          );

          row.appendChild(
            el(
              "span",
              "event-task",
              String(
                entry.count
              )
            )
          );

          row.appendChild(
            el(
              "span",
              "event-note",
              "count only — " +
                entry.what +
                " NOT RECORDED"
            )
          );

          wrap.appendChild(
            row
          );
        }
      );
    }

    var footer =
      el(
        "div",
        "event-console-footer",
        "REPLAY of the recorded result. " +
          (
            events.length > 0
              ? "Timestamped events have authoritative sources."
              : ""
          ) +
          " Aggregate counters that lack per-event timestamps are shown separately as evidence of engine activity, never as invented timeline rows."
      );

    wrap.appendChild(
      footer
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * TASK LIFECYCLE LANES
   * ---------------------------------------------------------------
   *
   * One lane per task.  Only life-cycle stages with authoritative
   * timestamps are drawn:
   *
   *   arrival  (workload definition)
   *   completion (engine record)
   *   deadline (engine result)
   *
   * The span between arrival and completion shows NO runtime
   * transition detail and is labeled accordingly.
   */

  function renderTaskLanes(model) {
    var wrap =
      el("div");

    if (!model) {
      wrap.appendChild(
        emptyNote(
          "No task lifecycle data is available.",
          "NO TASKS"
        )
      );

      return wrap;
    }

    var tasks =
      model.tasks || [];

    var total =
      model.totalTime;

    if (tasks.length === 0) {
      wrap.appendChild(
        emptyNote(
          "The workload contains no tasks.",
          "EMPTY WORKLOAD"
        )
      );

      return wrap;
    }

    if (
      total === null ||
      total <= 0
    ) {
      total = 0;

      tasks.forEach(
        function (task) {
          var values = [
            task.arrival,
            task.completion,
            task.deadline
          ];

          values.forEach(
            function (value) {
              if (
                typeof value ===
                  "number" &&
                isFinite(value)
              ) {
                total = Math.max(
                  total,
                  value
                );
              }
            }
          );
        }
      );
    }

    function position(value) {
      if (
        value === null ||
        value === undefined ||
        total <= 0
      ) {
        return null;
      }

      return Math.max(
        0,
        Math.min(
          100,
          (
            value /
            total
          ) * 100
        )
      );
    }

    var lanes =
      el(
        "div",
        "task-lanes"
      );

    tasks.forEach(
      function (task) {
        var lane =
          el(
            "div",
            "task-lane"
          );

        lane.appendChild(
          el(
            "span",
            "lane-label",
            "T" +
              value(task.taskId)
          )
        );

        var track =
          el(
            "div",
            "lane-track"
          );

        var start =
          position(
            task.arrival
          );

        var end =
          position(
            task.completion
          );

        if (
          start !== null &&
          end !== null &&
          end >= start
        ) {
          var span =
            el(
              "div",
              "lane-span"
            );

          span.style.left =
            M.formatNumber(
              start,
              3
            ) + "%";

          span.style.width =
            M.formatNumber(
              end - start,
              3
            ) + "%";

          span.setAttribute(
            "title",
            "T" +
              value(task.taskId) +
              " arrived at " +
              value(task.arrival) +
              " and completed at " +
              value(task.completion) +
              ". Runtime transitions between them are NOT RECORDED by the API."
          );

          track.appendChild(
            span
          );
        }

        if (
          start !== null
        ) {
          var arrivalDot =
            el(
              "span",
              "lane-dot arrival"
            );

          arrivalDot.style.left =
            M.formatNumber(
              start,
              3
            ) + "%";

          arrivalDot.setAttribute(
            "title",
            "ARRIVAL (workload definition): T" +
              value(task.taskId) +
              " at " +
              value(task.arrival)
          );

          track.appendChild(
            arrivalDot
          );
        }

        if (
          end !== null
        ) {
          var completionDot =
            el(
              "span",
              "lane-dot completion"
            );

          completionDot.style.left =
            M.formatNumber(
              end,
              3
            ) + "%";

          completionDot.setAttribute(
            "title",
            "COMPLETION (engine record): T" +
              value(task.taskId) +
              " at " +
              value(task.completion)
          );

          track.appendChild(
            completionDot
          );
        }

        if (
          task.deadline !== null
        ) {
          var deadlineDot =
            el(
              "span",
              "lane-dot " +
                (
                  task.deadlineMet === true
                    ? "deadline-met"
                    : task.deadlineMet ===
                        false
                      ? "deadline-missed"
                      : "deadline-unknown"
                )
            );

          deadlineDot.style.left =
            M.formatNumber(
              position(
                task.deadline
              ),
              3
            ) + "%";

          deadlineDot.setAttribute(
            "title",
            (
              task.deadlineMet === true
                ? "DEADLINE MET"
                : task.deadlineMet ===
                    false
                  ? "DEADLINE MISSED"
                  : "DEADLINE"
            ) +
              " (engine result): T" +
              value(task.taskId) +
              " at " +
              value(task.deadline)
          );

          track.appendChild(
            deadlineDot
          );
        }

        if (
          start === null &&
          end === null &&
          total > 0
        ) {
          track.appendChild(
            el(
              "span",
              "lane-note",
              "no recorded lifecycle position"
            )
          );
        }

        lane.appendChild(
          track
        );

        var stats =
          el(
            "span",
            "lane-stats"
          );

        stats.appendChild(
          el(
            "span",
            null,
            "arr " +
              value(task.arrival)
          )
        );

        stats.appendChild(
          el(
            "span",
            "lane-divider",
            "|"
          )
        );

        stats.appendChild(
          el(
            "span",
            null,
            "done " +
              value(task.completion)
          )
        );

        stats.appendChild(
          el(
            "span",
            "lane-divider",
            "|"
          )
        );

        stats.appendChild(
          el(
            "span",
            null,
            "deadline " +
              value(task.deadline)
          )
        );

        lane.appendChild(
          stats
        );

        lanes.appendChild(
          lane
        );
      }
    );

    wrap.appendChild(
      lanes
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Arrival comes from the workload definition; completion and deadline results come from the engine record. Runtime transitions between arrival and completion are NOT RECORDED by the Phase 20 API and are therefore not drawn."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * TASK POOL (INCOMING TASKS)
   * ---------------------------------------------------------------
   *
   * One card per task.  Lifecycle state is aggregated from the
   * authoritative event stream (execution.events) and the
   * engine-reported completion/deadline records.  Nothing is
   * fabricated: cards only show values that exist in the result.
   */

  function renderTaskPool(raw) {
    var wrap =
      el(
        "div",
        "task-pool-cards"
      );

    if (
      !M ||
      typeof M.normalizeTasks !==
        "function"
    ) {
      wrap.appendChild(
        emptyNote(
          "The model layer is unavailable.",
          "NO MODEL"
        )
      );

      return wrap;
    }

    var rawObject =
      M.safeObject
        ? M.safeObject(raw)
        : (raw || {});

    var tasks =
      M.normalizeTasks(rawObject);

    if (
      !tasks ||
      tasks.length === 0
    ) {
      wrap.appendChild(
        emptyNote(
          "The workload contains no tasks.",
          "EMPTY WORKLOAD"
        )
      );

      return wrap;
    }

    var events =
      M.normalizeExecutionEvents(
        rawObject
      );

    var eventList =
      events.available &&
      events.events.length > 0
        ? events.events
        : [];

    var completions =
      M.normalizeTimeline(
        rawObject
      ).completions;

    var byTask = {};

    completions.forEach(
      function (completion) {
        byTask[completion.taskId] =
          completion.time;
      }
    );

    var deadlines =
      M.normalizeDeadlines(
        rawObject
      ).tasks;

    var deadlineByTask = {};

    deadlines.forEach(
      function (row) {
        deadlineByTask[row.taskId] =
          row;
      }
    );

    tasks.forEach(
      function (task) {
        var card =
          el(
            "article",
            "task-pool-card"
          );

        var taskEvents =
          eventList.filter(
            function (event) {
              return (
                event.taskId ===
                task.id
              );
            }
          );

        var cpuStarts = 0;
        var ioStarts = 0;
        var preemptions = 0;
        var migrations = 0;
        var steals = 0;

        taskEvents.forEach(
          function (event) {
            if (
              event.type === "CPU"
            ) {
              cpuStarts++;
            } else if (
              event.type === "IO"
            ) {
              ioStarts++;
            } else if (
              event.type === "PREEMPTED"
            ) {
              preemptions++;
            } else if (
              event.type === "MIGRATED"
            ) {
              migrations++;
            } else if (
              event.type === "STOLEN"
            ) {
              steals++;
            }
          }
        );

        var deadlineRow =
          deadlineByTask[task.id];

        var completion =
          byTask[task.id];

        var state =
          completion !== undefined
            ? (
                deadlineRow &&
                deadlineRow.met ===
                  false
                  ? "MISSED"
                  : "COMPLETED"
              )
            : "IN SYSTEM";

        var stateClass =
          state === "COMPLETED"
            ? " good"
            : state === "MISSED"
              ? " bad"
              : " active";

        card.appendChild(
          el(
            "span",
            "task-pool-id",
            "T" +
              value(task.id)
          )
        );

        card.appendChild(
          badge(
            state,
            stateClass.replace(
              " ",
              ""
            ) || "info"
          )
        );

        var meta =
          el(
            "div",
            "task-pool-meta"
          );

        meta.appendChild(
          stat(
            "ARRIVE",
            String(
              value(task.arrival)
            )
          )
        );

        meta.appendChild(
          stat(
            "DEADLINE",
            String(
              value(task.deadline)
            )
          )
        );

        meta.appendChild(
          stat(
            "WCET",
            String(
              value(task.wcet)
            )
          )
        );

        if (
          completion !== undefined
        ) {
          meta.appendChild(
            stat(
              "DONE",
              String(completion)
            )
          );
        }

        card.appendChild(
          meta
        );

        if (
          eventList.length > 0
        ) {
          var activity =
            el(
              "div",
              "task-pool-activity"
            );

          activity.appendChild(
            stat(
              "CPU",
              String(cpuStarts)
            )
          );

          activity.appendChild(
            stat(
              "IO",
              String(ioStarts)
            )
          );

          activity.appendChild(
            stat(
              "PRE",
              String(preemptions)
            )
          );

          activity.appendChild(
            stat(
              "MIG",
              String(migrations)
            )
          );

          activity.appendChild(
            stat(
              "STL",
              String(steals)
            )
          );

          card.appendChild(
            activity
          );
        }

        wrap.appendChild(
          card
        );
      }
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Lifecycle state is aggregated from the authoritative event stream (execution.events) and the engine completion/deadline records only."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * READY QUEUE STRIP
   * ---------------------------------------------------------------
   *
   * Engine-reported queue shape (execution.queue) plus the
   * in-system task span derived from authoritative arrival and
   * completion timestamps.  Queue capacity numbers come from the
   * engine; the strip itself is a presentation of event-derived
   * arrivals/completions, never a claim about scheduler internals.
   */

  function renderReadyQueue(raw) {
    var wrap =
      el(
        "div",
        "ready-queue-strip"
      );

    var rawObject =
      M && M.safeObject
        ? M.safeObject(raw)
        : (raw || {});

    var evidence =
      M && typeof M.normalizeSchedulerEvidence ===
        "function"
        ? M.normalizeSchedulerEvidence(
            rawObject
          )
        : null;

    var header =
      el(
        "div",
        "ready-queue-header"
      );

    header.appendChild(
      el(
        "span",
        "ready-queue-title",
        "READY QUEUE"
      )
    );

    if (
      evidence &&
      evidence.queueMode !==
        M.NA
    ) {
      header.appendChild(
        badge(
          evidence.queueMode.toUpperCase(),
          "info"
        )
      );
    }

    if (
      evidence &&
      evidence.maxReady !== null &&
      evidence.maxReady !== undefined
    ) {
      header.appendChild(
        stat(
          "MAX",
          String(
            evidence.maxReady
          )
        )
      );
    }

    if (
      evidence &&
      evidence.successfulEnqueues !==
        null &&
      evidence.successfulEnqueues !==
        undefined
    ) {
      header.appendChild(
        stat(
          "ENQUEUES",
          String(
            evidence.successfulEnqueues
          )
        )
      );
    }

    wrap.appendChild(
      header
    );

    var events =
      M && typeof M.normalizeExecutionEvents ===
        "function"
        ? M.normalizeExecutionEvents(
            rawObject
          )
        : { available: false, events: [] };

    var eventList =
      events.available &&
      events.events.length > 0
        ? events.events
        : [];

    var arrivalByTask = {};
    var completionByTask = {};

    eventList.forEach(
      function (event) {
        if (
          event.taskId === null ||
          event.taskId === undefined
        ) {
          return;
        }

        if (
          event.type === "ARRIVED"
        ) {
          arrivalByTask[event.taskId] =
            event.time;
        } else if (
          event.type === "COMPLETED"
        ) {
          completionByTask[event.taskId] =
            event.time;
        }
      }
    );

    var arrivalKeys =
      Object.keys(
        arrivalByTask
      );

    if (
      arrivalKeys.length === 0
    ) {
      wrap.appendChild(
        emptyNote(
          "No ARRIVED timestamps were recorded.",
          "NO ARRIVALS"
        )
      );

      return wrap;
    }

    var total = 0;

    arrivalKeys.forEach(
      function (key) {
        var t = arrivalByTask[key];
        if (
          t !== null &&
          t !== undefined &&
          t > total
        ) {
          total = t;
        }
      }
    );

    Object.keys(
      completionByTask
    ).forEach(
      function (key) {
        var t = completionByTask[key];
        if (
          t !== null &&
          t !== undefined &&
          t > total
        ) {
          total = t;
        }
      }
    );

    function position(t) {
      if (
        t === null ||
        t === undefined ||
        total <= 0
      ) {
        return 0;
      }

      return Math.max(
        0,
        Math.min(
          100,
          (
            t /
            total
          ) * 100
        )
      );
    }

    var strip =
      el(
        "div",
        "ready-queue-track"
      );

    arrivalKeys.forEach(
      function (key) {
        var taskId =
          Number(key);

        var arrival =
          arrivalByTask[key];

        var completion =
          completionByTask[key];

        if (
          completion === null ||
          completion === undefined ||
          completion < arrival
        ) {
          completion = total;
        }

        var lane =
          el(
            "div",
            "queue-lane"
          );

        lane.appendChild(
          el(
            "span",
            "queue-lane-label",
            "T" +
              String(taskId)
          )
        );

        var track =
          el(
            "div",
            "queue-lane-track"
          );

        var span =
          el(
            "div",
            "queue-lane-span"
          );

        span.style.left =
          M.formatNumber(
            position(arrival),
            3
          ) + "%";

        span.style.width =
          M.formatNumber(
            Math.max(
              0.5,
              position(completion) -
                position(arrival)
            ),
            3
          ) + "%";

        span.setAttribute(
          "title",
          "T" +
            String(taskId) +
            " in system: arrived " +
            value(arrival) +
            ", completed " +
            value(completion)
        );

        track.appendChild(
          span
        );

        var arrivalTick =
          el(
            "span",
            "queue-tick arrival"
          );

        arrivalTick.style.left =
          M.formatNumber(
            position(arrival),
            3
          ) + "%";

        track.appendChild(
          arrivalTick
        );

        lane.appendChild(
          track
        );

        strip.appendChild(
          lane
        );
      }
    );

    wrap.appendChild(
      strip
    );

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "In-system spans are derived from authoritative ARRIVED/COMPLETED timestamps; queue capacity is engine-reported. Ready-queue internals are not exposed by the API."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * DECISION BOARD (CLASSIFICATION)
   * ---------------------------------------------------------------
   *
   * Dumb renderer: takes an array of { label, value, reason }
   * cards already assembled by the controller from the model
   * (classifyWorkload + decision flow).  Engine-produced values are
   * shown verbatim; the dashboard heuristic is explicitly labeled
   * dashboard-derived in the reason text.
   */

  function renderDecisionBoard(cards) {
    var grid =
      el(
        "div",
        "decision-grid"
      );

    if (
      !cards ||
      cards.length === 0
    ) {
      grid.appendChild(
        emptyNote(
          "No classification data is available.",
          "NO CLASSIFICATION"
        )
      );

      return grid;
    }

    cards.forEach(
      function (card) {
        var article =
          el(
            "article",
            "decision-card"
          );

        article.appendChild(
          el(
            "span",
            "decision-label",
            card.label || ""
          )
        );

        article.appendChild(
          el(
            "strong",
            "decision-value",
            card.value === null ||
            card.value === undefined
              ? M.NA
              : String(card.value)
          )
        );

        article.appendChild(
          el(
            "p",
            "decision-reason",
            card.reason ||
              M.NA
          )
        );

        grid.appendChild(
          article
        );
      }
    );

    return grid;
  }

  /*
   * ---------------------------------------------------------------
   * COMPARISON CHARTS
   * ---------------------------------------------------------------
   */

  function barChart(
    title,
    rows,
    format
  ) {
    var wrap =
      el(
        "div",
        "chart"
      );

    wrap.appendChild(
      el(
        "div",
        "chart-title",
        title
      )
    );

    var max =
      0;

    rows.forEach(function (row) {
      var numeric =
        row.value * 1;

      if (
        typeof numeric ===
          "number" &&
        isFinite(numeric) &&
        numeric > max
      ) {
        max = numeric;
      }
    });

    if (max <= 0) {
      max = 1;
    }

    rows.forEach(function (row) {
      var line =
        el(
          "div",
          "chart-row"
        );

      line.appendChild(
        el(
          "span",
          "chart-label",
          row.label
        )
      );

      var track =
        el(
          "div",
          "chart-track"
        );

      var fill =
        el(
          "div",
          "chart-fill"
        );

      var numeric =
        row.value * 1;

      fill.style.width =
        M.formatNumber(
          Math.max(
            0,
            Math.min(
              100,
              (
                numeric /
                max
              ) * 100
            )
          ),
          3
        ) + "%";

      track.appendChild(
        fill
      );

      line.appendChild(
        track
      );

      line.appendChild(
        el(
          "span",
          "chart-value",
          typeof format ===
            "function"
            ? format(
                row.value
              )
            : value(row.value)
        )
      );

      wrap.appendChild(
        line
      );
    });

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * COMPARISON RESULT
   * ---------------------------------------------------------------
   */

  function renderComparison(model) {
    var wrap =
      el(
        "div",
        "comparison-results"
      );

    if (!model) {
      wrap.appendChild(
        emptyNote(
          "No comparison has been executed.",
          "NO COMPARISON RESULTS"
        )
      );

      return wrap;
    }

    var rows =
      model.rows || [];

    var header =
      el(
        "div",
        "comparison-meta"
      );

    header.appendChild(
      el(
        "span",
        null,
        "Every scheduler ran the SAME workload and SAME core configuration through the AHS-RTOS engine (independent API requests)."
      )
    );

    header.appendChild(
      el(
        "span",
        null,
        "All values are measured results returned by the engine."
      )
    );

    wrap.appendChild(
      header
    );

    var evaluated =
      rows.filter(function (row) {
        return row.evaluable;
      });

    if (evaluated.length >= 1) {
      var cards =
        el(
          "div",
          "comparison-cards"
        );

      rows.forEach(
        function (row) {
          var card =
            el(
              "div",
              "comparison-card" +
                (
                  row.error
                    ? " error"
                    : row.skipped
                      ? " skipped"
                      : model.winner ===
                          row.scheduler &&
                        !model.tie
                        ? " winner"
                        : ""
                )
            );

          card.appendChild(
            el(
              "div",
              "comparison-card-name",
              (
                row.mode ||
                row.scheduler ||
                M.NA
              ) +
                (
                  row.schedulerResolved &&
                  row.schedulerResolved !==
                    row.mode
                    ? " → " +
                      row.schedulerResolved
                    : ""
                )
            )
          );

          if (
            row.error
          ) {
            card.appendChild(
              el(
                "div",
                "comparison-card-note",
                "Run failed: " +
                  (
                    row.message ||
                    "API error."
                  )
              )
            );
          } else if (
            row.skipped
          ) {
            card.appendChild(
              el(
                "div",
                "comparison-card-note",
                "Skipped: " +
                  (
                    row.reason ||
                    "engine did not execute."
                  )
              )
            );
          } else {
            card.appendChild(
              kpi(
                "Total Time",
                value(
                  row.totalTime
                ),
                "execution span",
                model.winner ===
                    row.scheduler &&
                  !model.tie
                  ? "good"
                  : ""
              )
            );

            card.appendChild(
              kpi(
                "Capacity",
                M.formatRatio(
                  row.capacityUtilization,
                  3
                ),
                "busy / capacity"
              )
            );

            card.appendChild(
              kpi(
                "Completed",
                value(row.completed) +
                  " / " +
                  value(
                    row.taskCount
                  ),
                row.allCompleted ===
                    true
                  ? "all tasks"
                  : "not all tasks",
                row.allCompleted ===
                    true
                  ? "good"
                  : "bad"
              )
            );

            card.appendChild(
              kpi(
                "Deadline Misses",
                value(
                  row.deadlineMisses
                ),
                "of " +
                  value(
                    row.taskCount
                  ) +
                  " tasks",
                (
                  row.deadlineMisses ||
                  0
                ) > 0
                  ? "bad"
                  : "good"
              )
            );

            card.appendChild(
              kpi(
                "Migrations",
                value(
                  row.migrations
                ),
                "overhead"
              )
            );

            card.appendChild(
              kpi(
                "Steals",
                value(row.steals),
                "overhead"
              )
            );

            card.appendChild(
              kpi(
                "Context Switches",
                value(
                  row.contextSwitches
                ),
                "overhead"
              )
            );

            card.appendChild(
              kpi(
                "Preemptions",
                value(
                  row.preemptions
                ),
                "overhead"
              )
            );

            card.appendChild(
              kpi(
                "Weighted Score",
                M.formatNumber(
                  row.score === null
                    ? null
                    : row.score,
                  3
                ),
                "lower is better"
              )
            );
          }

          cards.appendChild(
            card
          );
        }
      );

      wrap.appendChild(
        cards
      );

      var charts =
        el(
          "div",
          "comparison-charts"
        );

      charts.appendChild(
        barChart(
          "Total Execution Time",
          evaluated.map(
            function (row) {
              return {
                label:
                  row.mode ||
                  row.scheduler,
                value: row.totalTime
              };
            }
          ),
          function (v) {
            return M.formatNumber(
              v,
              3
            );
          }
        )
      );

      charts.appendChild(
        barChart(
          "Capacity Utilization",
          evaluated.map(
            function (row) {
              return {
                label:
                  row.mode ||
                  row.scheduler,
                value:
                  row.capacityUtilization
              };
            }
          ),
          function (v) {
            return M.formatRatio(
              v,
              3
            );
          }
        )
      );

      charts.appendChild(
        barChart(
          "Deadline Misses",
          evaluated.map(
            function (row) {
              return {
                label:
                  row.mode ||
                  row.scheduler,
                value:
                  row.deadlineMisses
              };
            }
          ),
          function (v) {
            return M.formatNumber(
              v,
              0
            );
          }
        )
      );

      charts.appendChild(
        barChart(
          "Migrations",
          evaluated.map(
            function (row) {
              return {
                label:
                  row.mode ||
                  row.scheduler,
                value:
                  row.migrations
              };
            }
          ),
          function (v) {
            return M.formatNumber(
              v,
              0
            );
          }
        )
      );

      charts.appendChild(
        barChart(
          "Work Stealing",
          evaluated.map(
            function (row) {
              return {
                label:
                  row.mode ||
                  row.scheduler,
                value:
                  row.steals
              };
            }
          ),
          function (v) {
            return M.formatNumber(
              v,
              0
            );
          }
        )
      );

      charts.appendChild(
        barChart(
          "Completed Tasks",
          evaluated.map(
            function (row) {
              return {
                label:
                  row.mode ||
                  row.scheduler,
                value:
                  row.completed
              };
            }
          ),
          function (v) {
            return M.formatNumber(
              v,
              0
            );
          }
        )
      );

      wrap.appendChild(
        charts
      );
    }

    var banner =
      el(
        "div",
        "recommendation" +
          (
            model.tie
              ? " tie"
              : model.winner
                ? " resolved"
                : ""
          )
      );

    banner.appendChild(
      el(
        "span",
        "recommendation-label",
        model.tie
          ? "RECOMMENDATION"
          : model.winner
            ? "BEST SCHEDULER"
            : "RECOMMENDATION"
      )
    );

    banner.appendChild(
      el(
        "strong",
        "recommendation-value",
        model.tie
          ? "NO CLEAR WINNER"
          : model.winner
            ? M.schedulerLabel(
                model.winner
              )
            : "NOT ENOUGH DATA"
      )
    );

    var reasonBox =
      el(
        "ul",
        "recommendation-reasons"
      );

    if (
      model.reasons &&
      model.reasons.length > 0
    ) {
      model.reasons.forEach(
        function (reason) {
          reasonBox.appendChild(
            el(
              "li",
              null,
              reason
            )
          );
        }
      );
    } else {
      reasonBox.appendChild(
        el(
          "li",
          null,
          model.tie
            ? "Weights and the 2% tolerance did not separate the schedulers; a preference would be fabricated, so none is claimed."
            : model.winner
              ? "The winner is claimed only where engine-measured values support it."
              : "At least two successful runs are required before a recommendation is produced."
        )
      );
    }

    banner.appendChild(
      reasonBox
    );

    var weightsBox =
      el(
        "div",
        "weights-box"
      );

    weightsBox.appendChild(
      el(
        "div",
        "weights-title",
        "EXPLICIT RANKING WEIGHTS"
      )
    );

    var weightList =
      el(
        "ul",
        "weights-list"
      );

    Object.keys(
      model.weights || {}
    ).forEach(
      function (key) {
        weightList.appendChild(
          el(
            "li",
            null,
            key +
              ": " +
              model.weights[key] +
              " — " +
              (
                model.weightDescriptions &&
                model.weightDescriptions[
                  key
                ]
                  ? model.weightDescriptions[
                      key
                    ]
                  : ""
              )
          )
        );
      }
    );

    weightsBox.appendChild(
      weightList
    );

    banner.appendChild(
      weightsBox
    );

    wrap.appendChild(
      banner
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * HISTORY
   * ---------------------------------------------------------------
   */

  function renderHistory(entries) {
    var wrap =
      el(
        "div",
        "history-list"
      );

    if (
      !entries ||
      entries.length === 0
    ) {
      wrap.appendChild(
        el(
          "div",
          "panel-hint",
          "No experiment has been executed yet."
        )
      );

      return wrap;
    }

    entries.forEach(
      function (entry) {
        var raw =
          entry.raw || {};

        var row =
          el(
            "div",
            "history-row"
          );

        row.appendChild(
          el(
            "span",
            "history-index",
            "#" +
              String(
                entry.index
              )
          )
        );

        row.appendChild(
          el(
            "span",
            "history-name",
            entry.name
              ? String(
                  entry.name
                )
              : (
                  raw.workload_source ||
                  "experiment"
                )
          )
        );

        row.appendChild(
          el(
            "span",
            "history-config",
            M.schedulerLabel(
              raw.mode
            ) +
              " • " +
              value(
                raw.core_count
              ) +
              " cores • " +
              value(
                raw.workload &&
                raw.workload.task_count
              ) +
              " tasks"
          )
        );

        row.appendChild(
          el(
            "span",
            "history-metrics",
            "T=" +
              value(
                raw.execution &&
                raw.execution.total_time
              ) +
              " missed=" +
              value(
                raw.execution &&
                raw.execution.deadlines &&
                raw.execution.deadlines.missed
              )
          )
        );

        var viewButton =
          el(
            "button",
            "btn-secondary",
            "View"
          );

        viewButton.type =
          "button";

        viewButton.setAttribute(
          "data-history-view",
          String(
            entry.index
          )
        );

        row.appendChild(
          viewButton
        );

        wrap.appendChild(
          row
        );
      }
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * PUBLIC API
   * ---------------------------------------------------------------
   */

  global.AhsRender = {

    renderOverview:
      renderOverview,

    renderTasks:
      renderTasks,

    renderTimeline:
      renderTimeline,

    renderCores:
      renderCores,

    renderUtilization:
      renderUtilization,

    renderDeadlines:
      renderDeadlines,

    renderAnalysis:
      renderAnalysis,

    renderHybrid:
      renderHybrid,

    renderAdaptive:
      renderAdaptive,

    renderScheduling:
      renderScheduling,

    renderMigrations:
      renderMigrations,

    renderSummary:
      renderSummary,

    startReplay:
      startReplay,

    replayPlay:
      replayPlay,

    replayPause:
      replayPause,

    replayReset:
      replayReset,

    replayStep:
      replayStep,

    replaySetSpeed:
      replaySetSpeed,

    replaySubscribe:
      replaySubscribe,

    buildReplayFromRaw:
      buildReplayFromRaw,

    renderEventStreamFromRaw:
      renderEventStreamFromRaw,

    renderTaskStatesFromRaw:
      renderTaskStatesFromRaw,

    renderEventConsole:
      renderEventConsole,

    renderTaskLanes:
      renderTaskLanes,

    renderTaskPool:
      renderTaskPool,

    renderReadyQueue:
      renderReadyQueue,

    renderDecisionBoard:
      renderDecisionBoard,

    renderComparison:
      renderComparison,

    renderHistory:
      renderHistory,

    emptyNote:
      emptyNote
  };

})(window);