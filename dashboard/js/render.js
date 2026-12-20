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

    clearReplay();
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

        if (timeline.spans && timeline.spans.available) {
          timeline.spans.tasks.forEach(function (task) {
            task.cpu.forEach(function (span) {
              if (span.core !== core.core || span.end <= span.start) return;
              var bar = el("div", "timeline-seg busy", "T" + task.taskId);
              bar.style.left = (span.start / total) * 100 + "%";
              bar.style.width = ((span.end - span.start) / total) * 100 + "%";
              bar.title = "T" + task.taskId + " on core " + core.core + ", ticks " + span.start + " to " + span.end;
              canvas.appendChild(bar);
            });
          });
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
        timeline.spans && timeline.spans.available
          ? "CPU intervals come from recorded starts, completions, and preemptions."
          : "Detailed CPU intervals are unavailable for this saved result."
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
              (elapsed / duration) * (entry.speed || 1)
            );

          entry.currentTime =
            startTime +
            (
              entry.timeline.totalTime -
              startTime
            ) *
            progress;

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

  function clearReplay() {
    replayPause();
    replayRegistry.length = 0;
    activeTimelines.length = 0;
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
            "CPU Starts",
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
        M.schedulerLabel(scheduling.scheduler),
        "selected policy"
      ],
      [
        "Mode",
        M.schedulerLabel(scheduling.mode),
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
        "CPU Starts",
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

  function measuredPolicy(row, comparison) {
    var policy = el("div", "comparison-policy");
    var selected = row.evaluable && row.scheduler === comparison.selected;
    var tied = comparison.tie && (comparison.measuredLeaders || []).includes(row.scheduler);
    var winner = row.scheduler === comparison.winner;
    var label = selected ? " · Selected" : winner ? (tied ? " · Tie-break winner" : " · Best measured") :
      tied ? " · Tied on metrics" : "";
    policy.appendChild(reportTag(M.schedulerLabel(row.scheduler) + label,
      !row.evaluable ? "bad" : selected ? "ok" : winner ? "info" : "muted"));
    var quantum = row.scheduler === "dqrr" ? row.dynamicSlices :
      ["rr", "rr4"].includes(row.scheduler) && row.quantum > 0 ? "Quantum " + row.quantum + " ticks" : "";
    if (quantum) policy.appendChild(el("span", "comparison-quantum", quantum));
    return policy;
  }

  function observedDeadlines(row) {
    if (!row.evaluable || row.assessedDeadlines === null) return "Unavailable";
    if (!row.assessedDeadlines) return "No deadlines";
    return M.formatRatio(row.deadlineSuccess, 2) + " (" + row.metCount + "/" + row.assessedDeadlines + ")";
  }

  function measuredTheory(row) {
    var item = row.theory;
    if (!item) return "Simulation only";
    var bound = item.bound > 0 ? item.bound : row.scheduler === "edf" && row.taskCount ? 1 : null;
    var label = item.valid
      ? item.status + " · U " + M.formatRatio(item.utilization, 3) +
        (bound === null ? "" : " / bound " + M.formatRatio(bound, 3))
      : item.status;
    if (!item.reason) return label;
    var details = el("details");
    details.appendChild(el("summary", null, label));
    details.appendChild(el("p", "panel-hint", item.reason));
    return details;
  }

  function renderComparison(model) {
    if (!model || !model.rows.length) {
      return emptyNote("Run a comparison to see measured scheduler results.", "NO COMPARISON RESULTS");
    }
    var wrap = el("div", "comparison-results");
    var measured = model.rows.find(function (row) { return row.evaluable && row.coreCount > 0; });
    var cores = measured ? measured.coreCount + (measured.coreCount === 1 ? " core · " : " cores · ") : "";
    var outcome = "Insufficient results to rank";
    if (model.winner) {
      outcome = (model.tie ? "Tie-break winner: " : "Best measured result: ") + M.schedulerLabel(model.winner);
    } else if (model.tie) {
      outcome = "Measured tie";
    }
    if (model.selected && model.selected !== model.winner) {
      var executed = "Executed: " + M.schedulerLabel(model.selected);
      outcome = model.rows.length === 1 ? executed : outcome + " · " + executed;
    }
    wrap.appendChild(el("p", "panel-hint", (model.experimentId ? model.experimentId + " · " : "") + cores +
      outcome));
    if (model.tieBreak) wrap.appendChild(el("p", "panel-hint", model.reasons[0]));
    wrap.appendChild(reportTable(["Scheduler", "Deadline success", "CPU utilization", "Elapsed ticks",
      "Completed", "Total turnaround", "Worst response", "CPU starts", "Periodic CPU model",
      "Migrations", "Steals", "Misses", "Preemptions"],
      model.rows.map(function (row) {
        var policy = measuredPolicy(row, model);
        if (!row.evaluable) {
          return [policy, row.message || row.reason || "Unavailable"].concat(Array(11).fill(""));
        }
        return [policy, observedDeadlines(row), M.formatRatio(row.capacityUtilization, 2),
          row.totalTime, row.completed + "/" + row.taskCount, value(row.turnaround), value(row.worstResponse),
          value(row.contextSwitches), measuredTheory(row), value(row.migrations), value(row.steals),
          value(row.deadlineMisses), value(row.preemptions)];
      })
    ));
    wrap.appendChild(el("p", "panel-hint", "Deadline success = deadlines met / tasks with positive deadlines. CPU utilization = busy core-ticks / (cores × elapsed ticks). Periodic bounds use a separate CPU model. Ranking starts with hard misses, all misses and soft tardiness. I/O-bound workloads compare worst and total CPU response before turnaround. Other workloads compare turnaround first. Elapsed ticks and CPU starts follow."));
    if (model.rows.length > 1) {
      (model.reasons || []).slice(model.tieBreak ? 1 : 0).forEach(function (reason) {
        wrap.appendChild(el("p", "panel-hint", reason));
      });
    }
    return wrap;
  }

  function renderSchedulerAnalysis(context, pending) {
    if (!context || context.error) return renderComparison(null);
    var wrap = el("div");
    if (pending) {
      wrap.appendChild(el("p", "panel-hint", "Measuring schedulers with the engine…"));
    }

    var profile = context.raw && context.raw.workload && context.raw.workload.classification;
    if (profile && profile.valid) {
      wrap.appendChild(el("p", "panel-hint", "Engine workload classification · " + profile.type +
        " · " + profile.compute_mix + " · " + profile.cpu_ticks + " CPU / " + profile.io_ticks + " I/O ticks"));
    }
    var engineAdaptive = M.normalizeAdaptive(context.raw);
    if (engineAdaptive) {
      var pieces = [];
      if (engineAdaptive.classification &&
          engineAdaptive.classification.type !== M.NA) {
        pieces.push("Engine classification: " + engineAdaptive.classification.type);
      }
      if (engineAdaptive.recommendation &&
          engineAdaptive.recommendation.scheduler !== M.NA) {
        pieces.push("Engine heuristic: " +
          M.schedulerLabel(engineAdaptive.recommendation.scheduler));
      }
      if (pieces.length) {
        wrap.appendChild(el("p", "panel-hint", pieces.join(" · ") + "."));
      }
    }

    var comparison = context.comparison;
    if (!comparison && context.raw && context.raw.execution && !context.raw.execution.skipped) {
      comparison = M.aggregateComparison([{scheduler: context.selectedScheduler, raw: context.raw}]);
      comparison.selected = context.selectedScheduler;
      comparison.experimentId = context.experimentId;
    }
    if (!pending && (!comparison || !comparison.completeCatalog)) {
      wrap.appendChild(el(
        "p",
        "panel-hint",
        "Measure all schedulers to compare every available policy on this recorded workload."
      ));
      var measure = el("button", "btn-secondary", "Measure all schedulers");
      measure.type = "button";
      measure.setAttribute("data-measure-report", "");
      wrap.appendChild(measure);
    }
    if (comparison) wrap.appendChild(renderComparison(comparison));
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
      function (entry, position) {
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
                position + 1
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
            position + 1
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
   * WORKLOAD TABLE
   * ---------------------------------------------------------------
   *
   * Renders the inline workload task table with delete actions.
   * Displays visual chips for CPU/I/O phases with colors.
   */

  function renderCaptureJobs(jobs) {
    if (!jobs.length) {
      return el("p", "panel-hint", "Registered jobs appear here as they run.");
    }
    return table(["Task ID", "Workload", "Status", "Measured CPU (ms)", "Elapsed since release (ms)", "PID"],
      jobs.map(function (job) {
        var measurement = job.measurements;
        var elapsed = measurement && Number.isFinite(job.release_ns)
          ? measurement.completion_ns - job.release_ns : null;
        var state = el("div", "capture-job-state");
        state.appendChild(reportTag(job.status, job.status === "completed" ? "ok" :
          job.status === "failed" ? "bad" : "info"));
        if (job.status === "running" && "linux_state" in job) {
          var linuxStates = {R: "Running or runnable", S: "Interruptible sleep",
            D: "Uninterruptible sleep", T: "Stopped", t: "Tracing stop", Z: "Exited", I: "Idle"};
          state.appendChild(el("small", null, linuxStates[job.linux_state] || "Linux state unavailable"));
        }
        if (Number.isFinite(job.sampled_rss_bytes)) {
          state.appendChild(el("small", null, "Sampled RSS " + Math.round(job.sampled_rss_bytes / 1024) + " KiB"));
        }
        if (measurement && Number.isFinite(measurement.peak_rss_kib)) {
          state.title = "Peak process RSS " + measurement.peak_rss_kib + " KiB";
        }
        if (job.error) state.appendChild(el("small", null, job.error));
        var workload = job.profile;
        if (job.application) {
          workload = el("div", "capture-job-state");
          workload.appendChild(el("strong", null, job.application.name));
          workload.appendChild(el("small", null, job.application.program +
            (job.application.id ? " · " + job.application.id : "")));
          if (job.release_count > 1) workload.appendChild(el("small", null,
            "Release " + job.release_index + " of " + job.release_count));
          if (measurement) {
            var counters = measurement.io_counters;
            workload.appendChild(el("small", null, counters
              ? "Read " + counters.rchar + " B · wrote " + counters.wchar + " B (syscall counters)"
              : "I/O activity counters unavailable"));
            workload.appendChild(el("small", null, Number.isFinite(measurement.block_io_wait_ns)
              ? "Block I/O wait " + (measurement.block_io_wait_ns / 1e6).toFixed(3) + " ms"
              : "Block I/O wait unavailable"));
            if (elapsed > 0) workload.appendChild(el("small", null,
              "Average CPU use " + (100 * measurement.process_cpu_ns / elapsed).toFixed(1) + "% of one core"));
          }
        }
        return [
          "T" + job.id, workload, state,
          measurement ? (measurement.process_cpu_ns / 1e6).toFixed(3) : M.NA,
          elapsed === null ? M.NA : (elapsed / 1e6).toFixed(3), job.pid ? String(job.pid) : M.NA
        ];
      }));
  }

  function renderWorkloadTable(tasks, onDelete) {
    var wrap =
      el("div");

    if (
      !tasks ||
      tasks.length === 0
    ) {
      wrap.appendChild(
        emptyNote(
          "No tasks defined. Use + ADD TASK above to create your first task.",
          "EMPTY WORKLOAD"
        )
      );

      return wrap;
    }

    var rows =
      tasks.map(
        function (task, index) {
          var phaseCell =
            el(
              "div",
              "phase-chips"
            );

          (task.phases || [])
            .forEach(
              function (phase) {
                var chip =
                  el(
                    "span",
                    "phase-chip " +
                      (
                        phase.type === "CPU"
                          ? "cpu"
                          : phase.type === "IO"
                            ? "io"
                            : ""
                      ),
                    phase.type +
                      ":" +
                      value(
                        phase.duration
                      )
                  );

                phaseCell.appendChild(
                  chip
                );
              }
            );

          var deleteBtn =
            el(
              "button",
              "btn-danger btn-small",
              "DELETE"
            );

          deleteBtn.type =
            "button";

          deleteBtn.setAttribute(
            "data-index",
            String(index)
          );

          if (
            typeof onDelete ===
            "function"
          ) {
            deleteBtn.addEventListener(
              "click",
              function () {
                onDelete(index);
              }
            );
          }

          var demand =
            M.taskDemand(task);

          return [
            "T" + value(task.id),
            value(task.arrival),
            value(task.deadline),
            value(task.period),
            value(task.priority),
            value(task.wcet),
            phaseCell,
            value(demand.cpu),
            value(demand.io),
            value(demand.total),
            deleteBtn
          ];
        }
      );

    var tbl =
      table(
        [
          "ID",
          "Arrival",
          "Deadline",
          "Period",
          "Priority",
          "WCET",
          "Ordered phases",
          "CPU",
          "I/O",
          "Total",
          ""
        ],
        rows
      );

    wrap.appendChild(tbl);

    wrap.appendChild(
      el(
        "div",
        "panel-hint",
        "Each row represents a task definition. CPU and I/O totals are derived from the ordered phase list."
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * TASK CARD EDITOR
   * ---------------------------------------------------------------
   *
   * Presentation only.  Every input reports its value to the main
   * controller, which owns the task state.
   */

  function taskInput(label, field, val, min, handler, isDisabled) {
    var wrapper = el("label", "task-field");

    wrapper.appendChild(el("span", "task-field-label", label));

    var input = el("input", "task-field-input");

    input.type = "number";
    input.min = String(min === undefined ? 0 : min);
    input.step = "1";
    input.value = val === null || val === undefined ? "" : String(val);
    input.setAttribute("data-task-field", field);
    input.disabled = isDisabled === true;

    input.addEventListener("input", function () {
      handler(field, input.value);
    });

    wrapper.appendChild(input);

    return wrapper;
  }

  function renderTaskCard(task, index, handlers, errors) {
    task = task || {};
    handlers = handlers || {};

    var disabled = handlers.disabled === true;

    var card = el("article", "task-card");

    card.setAttribute("data-task-index", String(index));

    function call(name) {
      if (typeof handlers[name] === "function") {
        return handlers[name];
      }

      return function () {};
    }

    var head = el("div", "task-card-head");

    var title = el("div", "task-card-title");
    title.appendChild(
      el(
        "span",
        "task-card-index",
        "TASK " + String(index + 1).padStart(2, "0")
      )
    );
    title.appendChild(
      el(
        "span",
        "task-card-id",
        "T" + value(task.id)
      )
    );

    head.appendChild(title);

    var tools = el("div", "task-card-tools");

    var duplicate = el("button", "btn-secondary btn-small", "DUPLICATE");
    duplicate.type = "button";
    duplicate.disabled = disabled;
    duplicate.addEventListener("click", function () {
      call("onDuplicate")(index);
    });

    var remove = el("button", "btn-danger btn-small", "DELETE");
    remove.type = "button";
    remove.disabled = disabled;
    remove.setAttribute("data-remove-task", String(index));
    remove.addEventListener("click", function () {
      call("onRemove")(index);
    });

    tools.appendChild(duplicate);
    tools.appendChild(remove);
    head.appendChild(tools);

    card.appendChild(head);

    var fields = el("div", "task-card-fields");

    fields.appendChild(
      taskInput("Task ID", "id", task.id, 0, function (field, val) {
        call("onField")(index, field, val);
      }, disabled)
    );
    fields.appendChild(
      taskInput("Arrival", "arrival", task.arrival, 0, function (field, val) {
        call("onField")(index, field, val);
      }, disabled)
    );
    fields.appendChild(
      taskInput("Deadline", "deadline", task.deadline, 0, function (field, val) {
        call("onField")(index, field, val);
      }, disabled)
    );
    fields.appendChild(
      taskInput("Period", "period", task.period, 0, function (field, val) {
        call("onField")(index, field, val);
      }, disabled)
    );
    fields.appendChild(
      taskInput("Priority", "priority", task.priority, 0, function (field, val) {
        call("onField")(index, field, val);
      }, disabled)
    );
    fields.appendChild(
      taskInput("WCET", "wcet", task.wcet, 0, function (field, val) {
        call("onField")(index, field, val);
      }, disabled)
    );

    var criticalityField = el("label", "task-field");
    criticalityField.appendChild(el("span", "task-field-label", "Deadline criticality"));
    var criticality = el("select", "phase-type");
    criticality.setAttribute("data-task-criticality", "");
    [["unspecified", "Unspecified"], ["soft", "Soft"], ["hard", "Hard"]].forEach(function (entry) {
      var option = el("option", "", entry[1]);
      option.value = entry[0];
      criticality.appendChild(option);
    });
    criticality.value = task.criticality || "unspecified";
    criticality.disabled = disabled;
    criticality.addEventListener("change", function () {
      call("onCriticality")(index, criticality.value);
    });
    criticalityField.appendChild(criticality);
    fields.appendChild(criticalityField);
    card.appendChild(fields);

    var phaseBox = el("div", "phase-builder");

    var phaseHead = el("div", "phase-builder-head");

    phaseHead.appendChild(
      el("span", "task-field-label", "Ordered CPU / I/O phases")
    );

    var addPhase = el("button", "btn-secondary btn-small", "+ ADD PHASE");
    addPhase.type = "button";
    addPhase.disabled = disabled;
    addPhase.setAttribute("data-add-phase", String(index));
    addPhase.addEventListener("click", function () {
      call("onAddPhase")(index);
    });

    phaseHead.appendChild(addPhase);
    phaseBox.appendChild(phaseHead);

    var phaseList = el("div", "phase-list");
    var phases = Array.isArray(task.phases) ? task.phases : [];

    if (phases.length === 0) {
      phaseList.appendChild(
        el("span", "report-muted", "No phases defined. Add at least one CPU or I/O phase.")
      );
    }

    phases.forEach(function (phase, phaseIndex) {
      phase = phase || {};

      var row = el("div", "phase-row");

      row.appendChild(
        el("span", "phase-row-index", String(phaseIndex + 1))
      );

      var select = el("select", "phase-type");

      [
        ["CPU", "CPU"],
        ["IO", "I/O"]
      ].forEach(function (option) {
        var node = document.createElement("option");
        node.value = option[0];
        node.textContent = option[1];

        if (String(phase.type || "CPU") === option[0]) {
          node.selected = true;
        }

        select.appendChild(node);
      });

      select.setAttribute("data-phase-type", String(phaseIndex));
      select.disabled = disabled;
      select.addEventListener("change", function () {
        call("onPhaseField")(index, phaseIndex, "type", select.value);
      });

      row.appendChild(select);

      var duration = el("input", "phase-duration");
      duration.type = "number";
      duration.min = "1";
      duration.step = "1";
      duration.value =
        phase.duration === null || phase.duration === undefined
          ? ""
          : String(phase.duration);
      duration.setAttribute("data-phase-duration", String(phaseIndex));
      duration.disabled = disabled;
      duration.addEventListener("input", function () {
        call("onPhaseField")(index, phaseIndex, "duration", duration.value);
      });

      row.appendChild(duration);

      var up = el("button", "phase-tool", "↑");
      up.type = "button";
      up.title = "Move phase earlier";
      up.addEventListener("click", function () {
        call("onMovePhase")(index, phaseIndex, -1);
      });

      var down = el("button", "phase-tool", "↓");
      down.type = "button";
      down.title = "Move phase later";
      down.addEventListener("click", function () {
        call("onMovePhase")(index, phaseIndex, 1);
      });

      var del = el("button", "phase-tool danger", "×");
      del.type = "button";
      del.title = "Remove phase";
      del.disabled = disabled;
      del.addEventListener("click", function () {
        call("onRemovePhase")(index, phaseIndex);
      });

      up.disabled = disabled;
      down.disabled = disabled;
      row.appendChild(up);
      row.appendChild(down);
      row.appendChild(del);

      phaseList.appendChild(row);
    });

    phaseBox.appendChild(phaseList);
    card.appendChild(phaseBox);

    var demand = el("div", "task-card-demand");
    var computed = M.taskDemand(task);

    function demandItem(label, val, tagName) {
      var item = el("span", "task-demand-item");
      item.appendChild(el("span", null, label));
      item.appendChild(el("strong", null, String(val)));
      item.setAttribute("data-task-demand", tagName);
      return item;
    }

    demand.appendChild(demandItem("CPU", computed.cpu, "cpu"));
    demand.appendChild(demandItem("I/O", computed.io, "io"));
    demand.appendChild(demandItem("Total", computed.total, "total"));

    card.appendChild(demand);

    var errorList = Array.isArray(errors) ? errors : [];
    var errorBox = el(
      "div",
      "task-card-errors" + (errorList.length ? " visible" : "")
    );
    errorBox.setAttribute("data-task-errors", String(index));

    errorList.forEach(function (message) {
      errorBox.appendChild(
        el("span", "task-card-error", String(message))
      );
    });

    card.appendChild(errorBox);

    return card;
  }

  function renderTaskCards(tasks, handlers, errorsByTask) {
    var wrap = el("div", "task-card-list-inner");

    if (!Array.isArray(tasks) || tasks.length === 0) {
      wrap.appendChild(
        emptyNote(
          "No tasks yet. Use + ADD TASK to create a task or LOAD DEMO (4 TASKS) for the reference workload.",
          "NO TASKS"
        )
      );

      return wrap;
    }

    tasks.forEach(function (task, index) {
      wrap.appendChild(
        renderTaskCard(
          task,
          index,
          handlers,
          errorsByTask && errorsByTask[index] ? errorsByTask[index] : []
        )
      );
    });

    return wrap;
  }

  function renderSubmissionSummary(context) {
    context = context || {};

    var snapshot = context.snapshot || null;
    var wrap = el("div");

    if (!snapshot || !Array.isArray(snapshot.tasks) || snapshot.tasks.length === 0) {
      wrap.appendChild(
        emptyNote(
          "No workload has been submitted yet. Create tasks and use VALIDATE & SUBMIT WORKLOAD.",
          "DRAFT"
        )
      );

      return wrap;
    }

    var tasks = snapshot.tasks;
    var totalCpu = 0;
    var totalIo = 0;

    tasks.forEach(function (task) {
      var demand = M.taskDemand(task);
      totalCpu += demand.cpu;
      totalIo += demand.io;
    });

    var validation = context.validation || {};

    wrap.appendChild(
      reportKpis([
        {
          label: "Tasks",
          value: tasks.length,
          sub: "frozen snapshot",
          tag: "RECORDED"
        },
        {
          label: "CPU demand",
          value: totalCpu,
          sub: "sum of phases",
          tag: "DERIVED"
        },
        {
          label: "I/O demand",
          value: totalIo,
          sub: "sum of phases",
          tag: "DERIVED"
        },
        {
          label: "CPU / I/O ratio",
          value: totalIo > 0 ? (totalCpu / totalIo).toFixed(2) : M.NA,
          sub: "CPU demand ÷ I/O demand",
          tag: "DERIVED"
        },
        {
          label: context.selectedScheduler ? "Selected scheduler" : "Scheduler",
          value: context.selectedScheduler ? M.schedulerLabel(context.selectedScheduler)
            : snapshot.automatic ? "Automatic selection" : M.schedulerLabel(snapshot.scheduler || M.NA),
          sub: context.selectedScheduler ? "recorded execution"
            : snapshot.automatic ? "compared before execution" : "submitted policy",
          tag: context.selectedScheduler ? "RECORDED" : "SUBMITTED"
        },
        {
          label: "Cores",
          value: snapshot.cores,
          sub: "engine core count",
          tag: "RECORDED"
        },
        {
          label: "Validation",
          value: validation.valid === false ? "REJECTED" : "VALID",
          tone: validation.valid === false ? "bad" : "ok",
          tag: "DERIVED"
        },
        {
          label: "Snapshot",
          value: context.frozen ? "FROZEN" : "STAGED",
          sub: context.submittedAt || M.NA,
          tag: "RECORDED"
        }
      ])
    );

    wrap.appendChild(
      reportTable(
        ["Task", "Arrival", "Deadline", "Period", "Priority", "WCET", "Phases", "CPU", "I/O", "Total"],
        tasks.map(function (task) {
          var demand = M.taskDemand(task);

          return [
            "T" + value(task.id),
            value(task.arrival),
            value(task.deadline),
            value(task.period),
            value(task.priority),
            value(task.wcet),
            phaseChips(task.phases),
            value(demand.cpu),
            value(demand.io),
            value(demand.total)
          ];
        })
      )
    );

    return wrap;
  }

  /*
   * ---------------------------------------------------------------
   * COMPLETE EXPERIMENT REPORT
   * ---------------------------------------------------------------
   *
   * The report is composed from one authoritative experiment document.
   * Sections never read another run's result.  Facts are labelled:
   *   RECORDED  - returned by the engine or the API
   *   DERIVED   - reconstructed from recorded events
   *   INFERRED  - dashboard heuristic, never an engine verdict
   */

  function reportObject(v) {
    return v && typeof v === "object" && !Array.isArray(v) ? v : {};
  }

  function reportArray(v) {
    return Array.isArray(v) ? v : [];
  }

  function reportNumber(obj, key) {
    var v = reportObject(obj)[key];

    return typeof v === "number" && isFinite(v) ? v : null;
  }

  function reportString(obj, key) {
    var v = reportObject(obj)[key];

    return typeof v === "string" && v.length > 0 ? v : null;
  }

  function reportBool(obj, key) {
    return reportObject(obj)[key] === true;
  }

  function reportChip(text, tone) {
    return el(
      "span",
      "report-chip" + (tone ? " " + tone : ""),
      text
    );
  }

  function reportTag(text, tone) {
    return el(
      "span",
      "report-tag" + (tone ? " " + tone : ""),
      text
    );
  }

  function reportFact(label, val, tag) {
    var item = el("div", "report-fact");

    item.appendChild(el("span", "report-fact-label", label));
    item.appendChild(el("strong", "report-fact-value", value(val)));

    if (tag) {
      item.appendChild(reportTag(tag, "muted"));
    }

    return item;
  }

  function reportKpis(items) {
    var grid = el("div", "report-kpi-grid");

    items.forEach(function (item) {
      var card = el(
        "div",
        "report-kpi" + (item.tone ? " " + item.tone : "")
      );

      card.appendChild(el("span", "report-kpi-label", item.label));
      card.appendChild(el("strong", "report-kpi-value", value(item.value)));

      if (item.sub) {
        card.appendChild(el("span", "report-kpi-sub", item.sub));
      }

      if (item.tag) {
        card.appendChild(reportTag(item.tag, "muted"));
      }

      grid.appendChild(card);
    });

    return grid;
  }

  function reportTable(headers, rows) {
    var wrap = el("div", "table-wrap report-table-wrap");
    var tbl = el("table", "data-table report-table");
    var thead = el("thead");
    var headRow = el("tr");

    headers.forEach(function (header) {
      headRow.appendChild(el("th", null, header));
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
          typeof cell === "object" &&
          typeof cell.appendChild === "function" &&
          cell.tagName
        ) {
          td.appendChild(cell);
        } else {
          td.textContent = value(cell);
        }

        row.appendChild(td);
      });

      tbody.appendChild(row);
    });

    tbl.appendChild(tbody);
    wrap.appendChild(tbl);

    return wrap;
  }

  function reportNote(text, tone) {
    var note = el("div", "report-note" + (tone ? " " + tone : ""));

    note.appendChild(
      el(
        "span",
        "report-note-mark",
        tone === "warn" ? "!" : tone === "ok" ? "✓" : "i"
      )
    );

    note.appendChild(el("span", null, text));

    return note;
  }

  function phaseChips(phases) {
    var wrap = el("span", "phase-chips");

    reportArray(phases).forEach(function (phase) {
      phase = reportObject(phase);

      var type = reportString(phase, "type") || "?";

      wrap.appendChild(
        el(
          "span",
          "phase-chip " +
            (type === "CPU" ? "cpu" : type === "IO" ? "io" : ""),
          type + ":" + value(reportNumber(phase, "duration"))
        )
      );
    });

    return wrap;
  }

  function reportSection(index, title, subtitle, body, open) {
    var section = el(
      "section",
      "report-section" + (open ? " open" : " collapsed")
    );

    section.setAttribute("data-report-section", String(index));

    var header = el("button", "report-section-header");

    header.type = "button";
    header.setAttribute("aria-expanded", open ? "true" : "false");

    var numberBox = el(
      "span",
      "report-section-number",
      String(index).padStart(2, "0")
    );

    var titleBox = el("span", "report-section-titlebox");

    titleBox.appendChild(el("strong", "report-section-title", title));

    if (subtitle) {
      titleBox.appendChild(el("span", "report-section-subtitle", subtitle));
    }

    var chevron = el("span", "report-section-chevron", "▾");

    header.appendChild(numberBox);
    header.appendChild(titleBox);
    header.appendChild(chevron);

    var bodyWrap = el("div", "report-section-body");

    if (Array.isArray(body)) {
      body.forEach(function (node) {
        bodyWrap.appendChild(node);
      });
    } else if (body) {
      bodyWrap.appendChild(body);
    }

    header.addEventListener("click", function () {
      var isOpen = section.className.indexOf("open") !== -1;

      section.className =
        "report-section" + (isOpen ? " collapsed" : " open");

      header.setAttribute("aria-expanded", isOpen ? "false" : "true");
    });

    section.appendChild(header);
    section.appendChild(bodyWrap);

    return section;
  }

  function reportStatusBadge(status) {
    var tone =
      status === "COMPLETED"
        ? "ok"
        : status === "EXECUTING"
          ? "info"
          : "bad";

    return badge(status, tone);
  }

  function reportHeader(context) {
    var raw = reportObject(context.raw);
    var overview = M.normalizeOverview(raw);
    var snapshot = reportObject(context.snapshot);
    var experimentId =
      context.experimentId || overview.experimentId || M.NA;
    var status = context.status || "COMPLETED";
    var schedulerRecorded = overview.scheduler !== M.NA;
    var coresRecorded =
      overview.cores !== null &&
      overview.cores !== undefined &&
      overview.cores !== M.NA;
    var snapshotTasks = reportArray(snapshot.tasks);
    var selectedLabel = M.schedulerLabel(context.selectedScheduler || overview.scheduler);
    var effectiveLabel = M.schedulerLabel(overview.scheduler);
    var schedulerLabel = selectedLabel.toLowerCase() === effectiveLabel.toLowerCase()
      ? selectedLabel : selectedLabel + " → " + effectiveLabel;

    var head = el("div", "report-header");

    var identity = el("div", "report-identity");
    identity.appendChild(el("span", "section-kicker", "EXPERIMENT REPORT"));
    identity.appendChild(
      el("h2", "report-experiment-id", String(experimentId))
    );
    identity.appendChild(reportStatusBadge(status));

    var meta = el("div", "report-meta");

    meta.appendChild(
      reportFact(
        "Scheduler",
        schedulerRecorded ? schedulerLabel : M.schedulerLabel(snapshot.scheduler || M.NA),
        schedulerRecorded ? "RECORDED" : snapshot.scheduler ? "SUBMITTED" : null
      )
    );

    meta.appendChild(
      reportFact(
        "Cores",
        coresRecorded ? overview.cores : snapshot.cores || M.NA,
        coresRecorded ? "RECORDED" : snapshot.cores ? "SUBMITTED" : null
      )
    );

    meta.appendChild(
      reportFact(
        "Workload source",
        overview.workloadSource !== M.NA
          ? overview.workloadSource
          : snapshotTasks.length > 0
            ? "inline"
            : M.NA,
        overview.workloadSource !== M.NA
          ? "RECORDED"
          : snapshotTasks.length > 0
            ? "SUBMITTED"
            : null
      )
    );

    meta.appendChild(
      reportFact(
        "Started",
        context.startedAt || M.NA,
        context.startedAt ? "RECORDED" : null
      )
    );

    meta.appendChild(
      reportFact(
        "Finished",
        context.finishedAt || M.NA,
        context.finishedAt ? "RECORDED" : null
      )
    );

    meta.appendChild(
      reportFact(
        "Round trip",
        context.durationMs !== null && context.durationMs !== undefined
          ? M.formatNumber(context.durationMs, 0) + " ms"
          : M.NA,
        context.durationMs !== null && context.durationMs !== undefined
          ? "RECORDED"
          : null
      )
    );

    head.appendChild(identity);
    head.appendChild(meta);

    return head;
  }

  function reportErrorBanner(context) {
    var wrap = el("div", "report-error-banner");

    wrap.appendChild(
      el(
        "strong",
        null,
        "The experiment did not produce a result."
      )
    );

    wrap.appendChild(
      el(
        "p",
        null,
        context.error ||
          "The AHS-RTOS engine or API rejected the request. No result values are shown."
      )
    );

    if (context.experimentId) {
      wrap.appendChild(
        el(
          "p",
          null,
          "Experiment identifier: " + String(context.experimentId)
        )
      );
    }

    return wrap;
  }

  function reportSystemStatus(context) {
    var raw = reportObject(context.raw);
    var overview = M.normalizeOverview(raw);
    var wrap = el("div");

    wrap.appendChild(
      reportKpis([
        {
          label: "API",
          value: context.serverStatus || "RECORDED",
          sub: context.serverDetail || "control plane",
          tone: context.serverStatus === "offline" ? "bad" : "ok"
        },
        {
          label: "Engine",
          value: overview.program,
          sub: "AHS-RTOS execution engine"
        },
        {
          label: "Mode",
          value: overview.mode,
          sub: "execution mode"
        },
        {
          label: "Experiment",
          value: context.experimentId || overview.experimentId || M.NA,
          sub: "authoritative identifier"
        },
        {
          label: "Record state",
          value: context.status || "COMPLETED",
          sub: context.error ? "no result stored" : "result returned by the engine",
          tone: context.error ? "bad" : "ok"
        },
        {
          label: "Workload source",
          value: overview.workloadSource,
          sub: "declared by the engine"
        }
      ])
    );

    wrap.appendChild(
      reportNote(
        "System facts are recorded by the API/engine. The dashboard does not run a separate health simulation.",
        "info"
      )
    );

    return wrap;
  }

  function reportWorkloadInput(context) {
    var raw = reportObject(context.raw);
    var snapshot = reportObject(context.snapshot);
    var tasks = reportArray(snapshot.tasks);

    if (tasks.length === 0) {
      tasks = M.normalizeTasks(raw);
    }

    var wrap = el("div");

    if (tasks.length === 0) {
      wrap.appendChild(
        emptyNote(
          "No workload snapshot is associated with this experiment.",
          "NOT AVAILABLE"
        )
      );

      return wrap;
    }

    var totalCpu = 0;
    var totalIo = 0;

    var rows = tasks.map(function (task) {
      task = reportObject(task);

      var phases = reportArray(task.phases);
      var demand =
        phases.length > 0
          ? M.taskDemand(task)
          : {
              cpu: reportNumber(task, "cpuDemand"),
              io: reportNumber(task, "ioDemand"),
              total: null
            };

      var cpu = demand.cpu === null ? 0 : demand.cpu;
      var io = demand.io === null ? 0 : demand.io;

      totalCpu += cpu;
      totalIo += io;

      return [
        "T" + value(task.id),
        value(reportNumber(task, "arrival")),
        value(reportNumber(task, "deadline")),
        value(reportNumber(task, "period")),
        value(reportNumber(task, "priority")),
        value(reportNumber(task, "wcet")),
        phaseChips(phases),
        value(cpu),
        value(io)
      ];
    });

    wrap.appendChild(
      reportKpis([
        {
          label: "Tasks",
          value: tasks.length,
          sub: "submitted",
          tag: "RECORDED"
        },
        {
          label: "CPU demand",
          value: totalCpu,
          sub: "sum of CPU phases",
          tag: "RECORDED"
        },
        {
          label: "I/O demand",
          value: totalIo,
          sub: "sum of I/O phases",
          tag: "RECORDED"
        },
        {
          label: "CPU / I/O ratio",
          value:
            totalIo > 0
              ? (totalCpu / totalIo).toFixed(2)
              : M.NA,
          sub: "CPU demand ÷ I/O demand",
          tag: "DERIVED"
        }
      ])
    );

    wrap.appendChild(
      reportTable(
        [
          "Task",
          "Arrival",
          "Deadline",
          "Period",
          "Priority",
          "WCET",
          "Ordered phases",
          "CPU",
          "I/O"
        ],
        rows
      )
    );

    var engineWorkload = reportObject(raw.workload);

    if (reportNumber(engineWorkload, "task_count") !== null) {
      wrap.appendChild(
        reportNote(
          "Engine workload summary: task_count=" +
            value(reportNumber(engineWorkload, "task_count")) +
            ", cpu_demand=" +
            value(reportNumber(engineWorkload, "cpu_demand")) +
            ", io_demand=" +
            value(reportNumber(engineWorkload, "io_demand")) +
            ", cpu_io_ratio=" +
            value(reportNumber(engineWorkload, "cpu_io_ratio")) +
            ", utilization=" +
            M.formatRatio(reportNumber(engineWorkload, "utilization"), 3) +
            ". Values recorded by the engine.",
          "info"
        )
      );
    }

    return wrap;
  }

  function reportValidation(context) {
    var validation = reportObject(context.validation);
    var errors = reportArray(validation.errors);
    var warnings = reportArray(validation.warnings);
    var wrap = el("div");

    var accepted = context.status === "COMPLETED" && !context.error;

    wrap.appendChild(
      reportKpis([
        {
          label: "Client validation",
          value: validation.valid === false ? "REJECTED" : "VALID",
          sub: "task, phase, scheduler and core rules",
          tone: validation.valid === false ? "bad" : "ok",
          tag: "DERIVED"
        },
        {
          label: "Engine acceptance",
          value: accepted ? "ACCEPTED" : context.error ? "REJECTED" : M.NA,
          sub: accepted
            ? "one POST /experiments request"
            : "no completed experiment",
          tone: accepted ? "ok" : "bad",
          tag: "RECORDED"
        },
        {
          label: "Errors",
          value: errors.length,
          sub: "blocking",
          tone: errors.length ? "bad" : "ok"
        },
        {
          label: "Warnings",
          value: warnings.length,
          sub: "non-blocking",
          tone: warnings.length ? "warn" : "ok"
        }
      ])
    );

    if (errors.length) {
      wrap.appendChild(
        reportTable(
          ["Field", "Problem"],
          errors.map(function (error) {
            error = reportObject(error);

            return [
              reportString(error, "field") || "workload",
              reportString(error, "message") || "Invalid value"
            ];
          })
        )
      );
    } else {
      wrap.appendChild(
        reportNote(
          "Every submitted task passed the dashboard validation rules. The engine accepted the request as one experiment.",
          "ok"
        )
      );
    }

    if (warnings.length) {
      wrap.appendChild(
        reportTable(
          ["Field", "Warning"],
          warnings.map(function (warning) {
            warning = reportObject(warning);

            return [
              reportString(warning, "field") || "workload",
              reportString(warning, "message") || "Warning"
            ];
          })
        )
      );
    }

    return wrap;
  }

  function reportClassification(context) {
    var raw = reportObject(context.raw);
    var adaptive = M.normalizeAdaptive(raw);
    var wrap = el("div");

    if (adaptive && adaptive.classification.type !== M.NA) {
      var c = adaptive.classification;

      wrap.appendChild(
        reportKpis([
          { label: "Type", value: c.type, sub: "engine classification", tag: "RECORDED" },
          { label: "Compute mix", value: c.computeMix, tag: "RECORDED" },
          { label: "CPU / I/O ratio", value: c.cpuIoRatio === null ? M.NA : Number(c.cpuIoRatio).toFixed(2), tag: "RECORDED" },
          { label: "Real-time present", value: c.realTimePresent ? "YES" : "NO", tag: "RECORDED" },
          { label: "Periodic present", value: c.periodicPresent ? "YES" : "NO", tag: "RECORDED" },
          { label: "Utilization", value: M.formatRatio(c.utilization, 3), tag: "RECORDED" }
        ])
      );

      wrap.appendChild(
        reportNote(
          "This classification was recorded by the engine workload analyser for this experiment.",
          "ok"
        )
      );

      return wrap;
    }

    var facts = reportObject(M.classifyWorkload(raw).facts);

    wrap.appendChild(
      reportKpis([
        {
          label: "Tasks",
          value: facts.taskCount === null || facts.taskCount === undefined ? M.NA : facts.taskCount,
          tag: "RECORDED"
        },
        {
          label: "CPU demand",
          value: facts.cpuDemand === null || facts.cpuDemand === undefined ? M.NA : facts.cpuDemand,
          tag: "RECORDED"
        },
        {
          label: "I/O demand",
          value: facts.ioDemand === null || facts.ioDemand === undefined ? M.NA : facts.ioDemand,
          tag: "RECORDED"
        },
        {
          label: "CPU / I/O ratio",
          value:
            facts.cpuIoRatio === null || facts.cpuIoRatio === undefined
              ? M.NA
              : Number(facts.cpuIoRatio).toFixed(2),
          tag: "RECORDED"
        },
        {
          label: "Utilization (ΣC/T)",
          value:
            facts.utilization === null || facts.utilization === undefined
              ? M.NA
              : M.formatRatio(facts.utilization, 3),
          tag: "RECORDED"
        }
      ])
    );

    wrap.appendChild(
      reportNote(
        "No engine workload classification was recorded for this experiment. Only recorded workload fields are shown; no classification is inferred.",
        "info"
      )
    );

    return wrap;
  }

  function reportExecutionSummary(context) {
    var raw = reportObject(context.raw);
    var overview = M.normalizeOverview(raw);
    var execution = reportObject(raw.execution);
    var scheduling = M.normalizeScheduling(raw);
    var wrap = el("div");

    wrap.appendChild(
      reportKpis([
        { label: "Total time", value: overview.totalTime, sub: "timeline span", tag: "RECORDED" },
        { label: "CPU busy", value: overview.cpuBusyTime, sub: "sum of cores", tag: "RECORDED" },
        { label: "CPU idle", value: overview.cpuIdleTime, sub: "sum of cores", tag: "RECORDED" },
        { label: "Capacity utilization", value: M.formatRatio(overview.capacityUtilization, 3), tag: "RECORDED" },
        { label: "All completed", value: overview.allCompleted ? "YES" : "NO", tone: overview.allCompleted ? "ok" : "bad", tag: "RECORDED" },
        { label: "CPU starts", value: scheduling.contextSwitches, tag: "RECORDED" },
        { label: "Preemptions", value: scheduling.preemptions, tag: "RECORDED" },
        { label: "Migrations", value: overview.migrations, tag: "RECORDED" },
        { label: "Work steals", value: overview.steals, tag: "RECORDED" },
        {
          label: "Quantum",
          value:
            raw.scheduler === "rr" || raw.scheduler === "rr4"
              ? raw.quantum === undefined || raw.quantum === null
                ? M.NA
                : raw.quantum
              : M.NA,
          sub: "round-robin only",
          tag: "RECORDED"
        },
        { label: "Mode", value: overview.mode, tag: "RECORDED" },
        { label: "COMPLETED events", value: scheduling.completed, tag: "RECORDED" }
      ])
    );

    return wrap;
  }

  function reportReadyQueue(raw) {
    var queue = M.deriveReadyQueueSnapshots(raw);
    var wrap = el("div");

    if (!queue.available) {
      wrap.appendChild(
        emptyNote(
          "No recorded event stream is available for queue reconstruction.",
          "NOT AVAILABLE"
        )
      );

      return wrap;
    }

    wrap.appendChild(
      reportKpis([
        { label: "Queue mode", value: queue.recorded.mode, sub: "recorded", tag: "RECORDED" },
        { label: "Recorded max ready", value: queue.recorded.maxReady, sub: "engine counter", tag: "RECORDED" },
        { label: "Recorded enqueues", value: queue.recorded.successfulEnqueues, sub: "engine counter", tag: "RECORDED" },
        { label: "Observed peak ready", value: queue.derived.maxReady, sub: "reconstructed", tag: "DERIVED" },
        { label: "State transitions to READY", value: queue.derived.enqueueTransitions, sub: "reconstructed", tag: "DERIVED" }
      ])
    );

    var strip = el("div", "report-rq-strip");

    queue.snapshots.forEach(function (snapshot) {
      var column = el("div", "report-rq-snapshot");

      column.appendChild(
        el("div", "report-rq-time", "t=" + value(snapshot.time))
      );

      function lane(label, ids, tone) {
        var row = el("div", "report-rq-lane");

        row.appendChild(el("span", "report-rq-label", label));

        if (ids.length === 0) {
          row.appendChild(el("span", "report-rq-empty", "—"));
        } else {
          ids.forEach(function (entry) {
            var taskId = typeof entry === "object" ? entry.taskId : entry;

            row.appendChild(
              el(
                "span",
                "report-rq-task " + tone,
                "T" + value(taskId)
              )
            );
          });
        }

        column.appendChild(row);
      }

      lane(
        "READY",
        snapshot.ready.map(function (entry) {
          return entry.taskId;
        }),
        "ready"
      );

      lane(
        "RUN",
        snapshot.running.map(function (entry) {
          return entry.taskId;
        }),
        "running"
      );

      lane(
        "I/O",
        snapshot.io.map(function (entry) {
          return entry.taskId;
        }),
        "io"
      );

      lane("DONE", snapshot.done, "done");

      column.appendChild(
        el(
          "div",
          "report-rq-meta",
          snapshot.head === null
            ? "head —"
            : "head T" + snapshot.head + " · tail T" + snapshot.tail
        )
      );

      strip.appendChild(column);
    });

    wrap.appendChild(
      el("div", "report-rq-scroll", strip)
    );

    wrap.appendChild(
      reportNote(
        "Queue membership is DERIVED from recorded ARRIVED / CPU / IO / COMPLETED events. Head and tail ordering is INFERRED because the engine does not record its internal queue order.",
        "warn"
      )
    );

    return wrap;
  }

  function reportCoreStatus(raw) {
    var cores = M.normalizeCores(raw);
    var wrap = el("div");

    if (cores.length === 0) {
      wrap.appendChild(
        emptyNote("This experiment did not return per-core data.", "NOT AVAILABLE")
      );

      return wrap;
    }

    var grid = el("div", "report-core-grid");

    cores.forEach(function (core) {
      var card = el("div", "report-core-card");

      var head = el("div", "report-core-head");
      head.appendChild(el("strong", null, "Core " + value(core.core)));
      head.appendChild(
        badge(M.formatRatio(core.utilization, 2), "info")
      );

      card.appendChild(head);

      var bar = el("div", "report-core-bar");
      var fill = el("div", "report-core-bar-fill");
      var percent =
        core.utilization === null
          ? 0
          : Math.max(0, Math.min(1, core.utilization)) * 100;

      fill.style.width = M.formatNumber(percent, 2) + "%";
      bar.appendChild(fill);
      card.appendChild(bar);

      var stats = el("div", "report-core-stats");

      [
        ["Busy", core.busy],
        ["Idle", core.idle],
        ["Tasks", core.distinctTasks],
        ["Switches", core.contextSwitches],
        ["Preemptions", core.preemptions],
        ["Migrations", core.migrations],
        ["Steals", core.steals]
      ].forEach(function (item) {
        var statItem = el("div", "report-core-stat");
        statItem.appendChild(el("span", null, item[0]));
        statItem.appendChild(el("strong", null, value(item[1])));
        stats.appendChild(statItem);
      });

      card.appendChild(stats);
      grid.appendChild(card);
    });

    wrap.appendChild(grid);
    wrap.appendChild(
      reportNote(
        "Utilization bars are drawn from execution.per_core. They are recorded engine values; the bar length is presentation only.",
        "info"
      )
    );

    return wrap;
  }

  function reportGantt(raw) {
    var execution = reportObject(reportObject(raw).execution);
    var total = reportNumber(execution, "total_time");
    var spans = M.deriveExecutionSpans(raw);
    var wrap = el("div");

    if (total === null || total <= 0) {
      wrap.appendChild(
        emptyNote(
          "No recorded event stream is available for the detailed timeline.",
          "NOT AVAILABLE"
        )
      );

      return wrap;
    }

    var coreIds = {};
    var taskIds = {};

    M.normalizeCores(raw).forEach(function (core) {
      if (core.core !== null) {
        coreIds[core.core] = true;
      }
    });

    spans.tasks.forEach(function (task) {
      taskIds[task.taskId] = true;

      task.cpu.forEach(function (span) {
        if (span.core !== null) {
          coreIds[span.core] = true;
        }
      });
    });

    var cores = Object.keys(coreIds)
      .map(Number)
      .sort(function (a, b) {
        return a - b;
      });

    var tasks = Object.keys(taskIds)
      .map(Number)
      .sort(function (a, b) {
        return a - b;
      });

    if (cores.length === 0) {
      wrap.appendChild(
        emptyNote("No core attribution was recorded.", "NOT AVAILABLE")
      );

      return wrap;
    }

    var legend = el("div", "report-gantt-legend");

    tasks.forEach(function (taskId) {
      var item = el("span", "report-gantt-legend-item");
      item.appendChild(
        el(
          "i",
          "report-gantt-swatch " + reportTaskHue(taskId, tasks)
        )
      );
      item.appendChild(el("span", null, "T" + taskId));
      legend.appendChild(item);
    });

    legend.appendChild(
      el("span", "report-gantt-legend-item", "CPU = solid · I/O = hatched")
    );

    wrap.appendChild(legend);

    var scroll = el("div", "report-gantt-scroll");
    var canvas = el("div", "report-gantt");

    var axis = el("div", "report-gantt-axis");
    axis.appendChild(el("span", "report-gantt-axis-label", "TIME"));

    var axisTrack = el("div", "report-gantt-axis-track");

    reportTicks(total, 12).forEach(function (tick) {
      var mark = el("span", "report-gantt-tick");
      mark.style.left = M.formatNumber((tick / total) * 100, 3) + "%";
      mark.appendChild(
        el("span", "report-gantt-tick-label", String(tick))
      );
      axisTrack.appendChild(mark);
    });

    axis.appendChild(axisTrack);
    canvas.appendChild(axis);

    cores.forEach(function (coreId) {
      var row = el("div", "report-gantt-row");

      row.appendChild(
        el("div", "report-gantt-label", "Core " + coreId)
      );

      var track = el("div", "report-gantt-track");

      spans.tasks.forEach(function (task) {
        task.cpu.forEach(function (span) {
          if (span.core !== coreId || span.start === null) {
            return;
          }

          track.appendChild(
            reportGanttSpan(
              span.start,
              span.end,
              total,
              "cpu " + reportTaskHue(task.taskId, tasks),
              "T" + task.taskId,
              "CPU"
            )
          );
        });
      });

      row.appendChild(track);
      canvas.appendChild(row);
    });

    // I/O lane: I/O is not bound to a core in the engine result.
    var ioRow = el("div", "report-gantt-row");
    ioRow.appendChild(el("div", "report-gantt-label", "I/O device"));

    var ioTrack = el("div", "report-gantt-track");

    spans.tasks.forEach(function (task) {
      task.io.forEach(function (span) {
        if (span.start === null) {
          return;
        }

        ioTrack.appendChild(
          reportGanttSpan(
            span.start,
            span.end,
            total,
            "io " + reportTaskHue(task.taskId, tasks),
            "T" + task.taskId,
            "I/O"
          )
        );
      });
    });

    ioRow.appendChild(ioTrack);
    canvas.appendChild(ioRow);

    scroll.appendChild(canvas);
    wrap.appendChild(scroll);

    wrap.appendChild(
      reportNote(
        "Intervals come from recorded CPU starts, completions, preemptions, and I/O events. Positions use execution.total_time = " +
          value(total) +
          ". The I/O lane has no core attribution in the engine result.",
        "info"
      )
    );

    return wrap;
  }

  function reportTaskHue(taskId, taskIds) {
    var index = taskIds.indexOf(taskId);

    return "task-hue-" + (index < 0 ? 0 : index % 8);
  }

  function reportTicks(total, maximum) {
    if (total === null || total <= 0) {
      return [0];
    }

    var step = Math.max(1, Math.ceil(total / maximum));
    var ticks = [];

    for (var t = 0; t < total; t += step) {
      ticks.push(t);
    }

    if (ticks[ticks.length - 1] !== total) {
      ticks.push(total);
    }

    return ticks;
  }

  function reportGanttSpan(start, end, total, hue, label, kind) {
    var span = el("div", "report-gantt-span " + hue + (kind === "I/O" ? " is-io" : ""));

    var left = Math.max(0, Math.min(100, (start / total) * 100));
    var width = ((end - start) / total) * 100;

    span.style.left = left + "%";
    span.style.width = width + "%";

    span.setAttribute(
      "title",
      label + " " + kind + " " + start + "→" + end
    );

    span.setAttribute("data-task", String(label).replace(/^T/, ""));
    span.setAttribute("data-start", String(start));
    span.setAttribute("data-end", String(end));

    if (width >= 4) {
      span.appendChild(
        el("span", "report-gantt-span-label", label)
      );
    }

    return span;
  }

  function reportTaskSequences(context) {
    var raw = reportObject(context.raw);
    var snapshot = reportObject(context.snapshot);
    var spans = M.deriveExecutionSpans(raw);
    var spanIndex = {};

    spans.tasks.forEach(function (task) {
      spanIndex[String(task.taskId)] = task;
    });

    var tasks = reportArray(snapshot.tasks);

    if (tasks.length === 0) {
      tasks = M.normalizeTasks(raw);
    }

    var wrap = el("div");

    if (tasks.length === 0) {
      wrap.appendChild(emptyNote("No task definitions are available.", "NOT AVAILABLE"));
      return wrap;
    }

    var rows = tasks.map(function (task) {
      task = reportObject(task);

      var id = reportNumber(task, "id");
      var span = spanIndex[String(id)];
      var cpuSpans = span ? span.cpu : [];
      var ioSpans = span ? span.io : [];

      function intervalCell(spansList) {
        var cell = el("div", "report-interval-list");

        if (spansList.length === 0) {
          cell.appendChild(el("span", "report-muted", "NOT RECORDED"));
          return cell;
        }

        spansList.forEach(function (spanItem) {
          cell.appendChild(
            el(
              "span",
              "report-interval",
              spanItem.start + "→" + spanItem.end
            )
          );
        });

        return cell;
      }

      return [
        "T" + value(id),
        phaseChips(reportArray(task.phases)),
        intervalCell(cpuSpans),
        intervalCell(ioSpans),
        span ? cpuSpans.length : M.NA,
        span ? ioSpans.length : M.NA
      ];
    });

    wrap.appendChild(
      reportTable(
        ["Task", "Submitted phase order", "Derived CPU intervals", "Derived I/O intervals", "CPU bursts", "I/O bursts"],
        rows
      )
    );

    wrap.appendChild(
      reportNote(
        "Submitted phases are the exact values sent to the engine. Intervals are DERIVED from the returned event trace, so every recorded burst appears in execution order.",
        "info"
      )
    );

    return wrap;
  }

  function reportLifecycle(raw) {
    var life = M.deriveTaskLifecycle(raw);
    var wrap = el("div");

    if (!life.available || life.tasks.length === 0) {
      wrap.appendChild(
        emptyNote("No recorded lifecycle events are available.", "NOT AVAILABLE")
      );

      return wrap;
    }

    wrap.appendChild(
      reportTable(
        ["Task", "Arrived", "First CPU", "Last CPU end", "I/O starts", "Preemptions", "Migrations", "Steals", "Completed", "Deadline", "Deadline status"],
        life.tasks.map(function (task) {
          var statusTone =
            task.deadlineMet === true
              ? "ok"
              : task.deadlineMet === false
                ? "bad"
                : "muted";

          var statusText =
            task.deadlineMet === true
              ? "MET"
              : task.deadlineMet === false
                ? "MISSED"
                : "NOT RECORDED";

          return [
            "T" + task.taskId,
            value(task.arrivalTime),
            value(task.firstCpuStart),
            value(task.lastCpuEnd),
            value(task.ioStarts),
            value(task.preemptions),
            value(task.migrations),
            value(task.steals),
            value(task.completion),
            value(task.deadline),
            reportTag(statusText, statusTone)
          ];
        })
      )
    );

    wrap.appendChild(
      reportNote(
        "Lifecycle columns are DERIVED from recorded events. A missing value means the event was not recorded; it is not inferred.",
        "warn"
      )
    );

    return wrap;
  }

  function reportMigrations(raw) {
    var migration = M.normalizeMigrations(raw);
    var trace = M.normalizeExecutionEvents(raw);
    var wrap = el("div");

    wrap.appendChild(
      reportKpis([
        { label: "Migrations", value: migration.totals.migrations, sub: "engine total", tag: "RECORDED" },
        { label: "Work steals", value: migration.totals.steals, sub: "engine total", tag: "RECORDED" },
        { label: "MIGRATED events", value: migration.migratedEvents, sub: "event count", tag: "RECORDED" },
        { label: "STOLEN events", value: migration.stolenEvents, sub: "event count", tag: "RECORDED" }
      ])
    );

    var events = trace.events.filter(function (event) {
      return event.type === "MIGRATED" || event.type === "STOLEN";
    });

    var activeCore = new Map();
    var redispatches = [];
    trace.events.forEach(function (event) {
      if ((event.type !== "CPU" && event.type !== "CPU_STARTED") || event.taskId == null || event.core == null) return;
      var from = activeCore.get(event.taskId);
      if (from !== undefined && from !== event.core) redispatches.push([event.time, "T" + event.taskId, from, event.core]);
      activeCore.set(event.taskId, event.core);
    });

    if (events.length === 0) {
      wrap.appendChild(
        reportNote(
          "No MIGRATED or STOLEN events were recorded for this experiment.",
          "ok"
        )
      );

    } else {
      wrap.appendChild(
        reportTable(["Time", "Type", "Task", "Source core", "Target core"], events.map(function (event) {
          return [value(event.time), reportTag(event.type, event.type === "MIGRATED" ? "info" : "warn"),
            "T" + value(event.taskId), value(event.core), value(event.targetCore)];
        }))
      );
    }

    if (redispatches.length) {
      wrap.appendChild(reportNote("CPU starts on a different core: " + redispatches.length +
        ". These are computed from consecutive recorded CPU starts of the same task. The engine counters above count explicit movement events.", "info"));
      wrap.appendChild(reportTable(["Tick", "Task", "Previous CPU core", "Next CPU core"], redispatches));
    }

    return wrap;
  }

  function reportDeadlines(raw) {
    var deadlines = M.normalizeDeadlines(raw);
    var wrap = el("div");

    wrap.appendChild(
      reportKpis([
        {
          label: "Result",
          value: deadlines.allMet ? "ALL MET" : "MISSED",
          tone: deadlines.allMet ? "ok" : "bad",
          tag: "RECORDED"
        },
        { label: "Met", value: deadlines.metCount, sub: "tasks", tag: "RECORDED" },
        { label: "Missed", value: deadlines.missed, sub: "tasks", tone: deadlines.missed ? "bad" : "ok", tag: "RECORDED" }
      ])
    );

    if (deadlines.tasks.length === 0) {
      wrap.appendChild(
        emptyNote("No deadline records were returned.", "NOT AVAILABLE")
      );

      return wrap;
    }

    wrap.appendChild(
      reportTable(
        ["Task", "Completion", "Deadline", "Slack", "Status"],
        deadlines.tasks.map(function (task) {
          var slack =
            task.completion !== null && task.deadline !== null
              ? task.deadline - task.completion
              : null;

          return [
            "T" + value(task.taskId),
            value(task.completion),
            value(task.deadline),
            value(slack),
            reportTag(
              task.met ? "MET" : "MISSED",
              task.met ? "ok" : "bad"
            )
          ];
        })
      )
    );

    return wrap;
  }

  function reportPerformance(raw) {
    var utilization = M.normalizeUtilization(raw);
    var wrap = el("div");

    wrap.appendChild(
      reportKpis([
        { label: "Workload utilization", value: M.formatRatio(utilization.workloadUtilization, 3), sub: "engine workload analysis", tag: "RECORDED" },
        { label: "Capacity utilization", value: M.formatRatio(utilization.capacity, 3), sub: "execution" , tag: "RECORDED" },
        { label: "CPU demand", value: utilization.cpuDemand, tag: "RECORDED" },
        { label: "I/O demand", value: utilization.ioDemand, tag: "RECORDED" },
        { label: "CPU / I/O ratio", value: utilization.cpuIoRatio === null ? M.NA : Number(utilization.cpuIoRatio).toFixed(2), tag: "RECORDED" },
        { label: "Total time", value: utilization.totalTime, tag: "RECORDED" },
        { label: "CPU busy", value: utilization.cpuBusyTime, tag: "RECORDED" },
        { label: "CPU idle", value: utilization.cpuIdleTime, tag: "RECORDED" }
      ])
    );

    var cores = utilization.cores;

    if (cores.length === 0) {
      wrap.appendChild(
        reportNote("No per-core utilization was recorded.", "warn")
      );

      return wrap;
    }

    var activity = el("div", "report-cpu-activity");

    cores.forEach(function (core) {
      var row = el("div", "report-cpu-activity-row");
      row.appendChild(
        el("span", "report-cpu-activity-label", "Core " + value(core.core))
      );

      var track = el("div", "report-cpu-activity-track");
      var fill = el("div", "report-cpu-activity-fill");
      var percent =
        core.utilization === null
          ? 0
          : Math.max(0, Math.min(1, core.utilization)) * 100;

      fill.style.width = M.formatNumber(percent, 2) + "%";
      track.appendChild(fill);
      row.appendChild(track);

      row.appendChild(
        el(
          "span",
          "report-cpu-activity-value",
          M.formatRatio(core.utilization, 2)
        )
      );

      activity.appendChild(row);
    });

    wrap.appendChild(activity);

    return wrap;
  }

  function reportReplay(context) {
    var replay = reportObject(context.replay);
    var wrap = el("div");

    if (!replay || Object.keys(replay).length === 0) {
      wrap.appendChild(
        emptyNote(
          "Deterministic replay was not requested for this experiment.",
          "NOT AVAILABLE"
        )
      );

      return wrap;
    }

    wrap.appendChild(
      reportKpis([
        {
          label: "Replay",
          value: replay.success ? "SUCCESS" : "FAILED",
          tone: replay.success ? "ok" : "bad",
          tag: "RECORDED"
        },
        {
          label: "Identical result",
          value: replay.identical ? "YES" : "NO",
          tone: replay.identical ? "ok" : "bad",
          tag: "RECORDED"
        },
        {
          label: "Validation",
          value: replay.validated ? "PASSED" : "FAILED",
          tone: replay.validated ? "ok" : "warn",
          tag: "RECORDED"
        },
        {
          label: "Ordered trace",
          value: replay.orderedTraceVerified === true ? "VERIFIED" : "NOT VERIFIED",
          tone: replay.orderedTraceVerified === true ? "ok" : "warn",
          tag: "RECORDED"
        },
        {
          label: "Original hash",
          value: replay.originalResultHash || M.NA,
          sub: "result identity",
          tag: "RECORDED"
        }
      ])
    );

    if (replay.diff) {
      wrap.appendChild(
        el("pre", "report-pre", String(replay.diff))
      );
    }

    return wrap;
  }

  function reportVerdict(context) {
    var raw = reportObject(context.raw);
    var overview = M.normalizeOverview(raw);
    var deadlines = M.normalizeDeadlines(raw);
    var scheduling = M.normalizeScheduling(raw);
    var wrap = el("div");

    var failed = !!context.error;
    var allMet = deadlines.allMet === true;
    var allCompleted = overview.allCompleted === true;
    var assessed = deadlines.assessedDeadlines;
    var verdict = failed
      ? "EXPERIMENT FAILED"
      : allCompleted && assessed === 0
        ? "COMPLETED — NO DEADLINES ASSESSED"
      : allMet && allCompleted
        ? "PASS — ALL DEADLINES MET"
        : "FAIL — DEADLINE OR COMPLETION LOSS";

    var banner = el(
      "div",
      "report-verdict " + (failed ? "bad" : allMet && allCompleted ? "ok" : "warn")
    );

    banner.appendChild(el("span", "report-verdict-label", "FINAL VERDICT"));
    banner.appendChild(el("strong", "report-verdict-value", verdict));

    wrap.appendChild(banner);

    if (!failed) {
      wrap.appendChild(
        reportKpis([
          { label: "Deadlines", value: assessed ? deadlines.metCount + " / " + assessed : "Unassessed", sub: "met", tag: "RECORDED" },
          { label: "Missed", value: assessed ? deadlines.missed : M.NA, tone: deadlines.missed ? "bad" : "ok", tag: "RECORDED" },
          { label: "All completed", value: allCompleted ? "YES" : "NO", tag: "RECORDED" },
          { label: "Experiment", value: context.experimentId || overview.experimentId || M.NA, tag: "RECORDED" },
          { label: "Scheduler", value: M.schedulerLabel(context.selectedScheduler || overview.scheduler), tag: "RECORDED" },
          { label: "Cores", value: overview.cores, tag: "RECORDED" },
          { label: "Total time", value: overview.totalTime, tag: "RECORDED" },
          { label: "CPU starts", value: scheduling.contextSwitches, tag: "RECORDED" }
        ])
      );
    }

    wrap.appendChild(
      reportNote(
        failed
          ? "No execution facts are reported for a rejected experiment."
          : "This verdict is composed only from execution.deadlines and execution.all_completed for this experiment.",
        failed ? "warn" : "info"
      )
    );

    return wrap;
  }

  function renderExecutionReport(context) {
    context = reportObject(context);

    var wrap = el("div", "execution-report");

    wrap.appendChild(reportHeader(context));

    if (context.error) {
      wrap.appendChild(reportErrorBanner(context));

      // A rejected request has no execution facts. Show only the workload
      // that was submitted, never placeholder result tables.
      if (reportArray(reportObject(context.snapshot).tasks).length > 0) {
        wrap.appendChild(
          reportSection(
            1,
            "Submitted Workload",
            "The exact workload in the failed request",
            reportWorkloadInput(context),
            true
          )
        );
      }

      return wrap;
    }

    var sections = [
      [
        "System Status",
        "API, engine, mode and experiment identity",
        reportSystemStatus(context)
      ],
      [
        "Workload Input",
        "Exactly the tasks submitted with this experiment",
        reportWorkloadInput(context)
      ],
      [
        "Validation",
        "Client rules and engine acceptance",
        reportValidation(context)
      ],
      [
        "Workload Classification",
        "Engine classification when recorded; otherwise a labelled heuristic",
        reportClassification(context)
      ],
      [
        "Schedulability Analysis",
        "Observed scheduler percentages and periodic CPU bounds",
        renderSchedulerAnalysis(context)
      ],
      [
        "Execution Summary",
        "Recorded execution totals",
        reportExecutionSummary(context)
      ],
      [
        "Ready Queue",
        "Reconstructed snapshots with recorded counters",
        reportReadyQueue(context.raw)
      ],
      [
        "Per-Core Status",
        "Recorded per-core execution data",
        reportCoreStatus(context.raw)
      ],
      [
        "Gantt Timeline",
        "Derived CPU and I/O intervals",
        reportGantt(context.raw)
      ],
      [
        "Per-Task Sequences",
        "Submitted phases against derived execution intervals",
        reportTaskSequences(context)
      ],
      [
        "Task Lifecycle",
        "Event-derived arrival, CPU, I/O and completion",
        reportLifecycle(context.raw)
      ],
      [
        "Migration / Work Stealing",
        "Recorded balancing events",
        reportMigrations(context.raw)
      ],
      [
        "Deadlines",
        "Observed simulation deadline outcomes",
        reportDeadlines(context.raw)
      ],
      [
        "Performance",
        "Utilization and CPU activity",
        reportPerformance(context.raw)
      ],
      [
        "Replay / Data Integrity",
        "Deterministic replay result",
        reportReplay(context)
      ],
      [
        "Final Verdict",
        "Conclusion for this experiment only",
        reportVerdict(context)
      ]
    ];

    sections.forEach(function (entry, index) {
      var open = index < 5 || entry[0] === "Per-Task Sequences" || entry[0] === "Final Verdict";

      wrap.appendChild(
        reportSection(
          index + 1,
          entry[0],
          entry[1],
          entry[2],
          open
        )
      );
    });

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

    renderCaptureJobs:
      renderCaptureJobs,

    renderWorkloadTable:
      renderWorkloadTable,

    renderTimeline:
      renderTimeline,

    renderCores:
      renderCores,

    renderUtilization:
      renderUtilization,

    renderDeadlines:
      renderDeadlines,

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

    clearReplay: clearReplay,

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

    renderSchedulerAnalysis: renderSchedulerAnalysis,

    renderHistory:
      renderHistory,

    renderExecutionReport:
      renderExecutionReport,

    renderTaskCard:
      renderTaskCard,

    renderTaskCards:
      renderTaskCards,

    renderSubmissionSummary:
      renderSubmissionSummary,

    reportTable:
      reportTable,

    emptyNote:
      emptyNote
  };

})(window);
