/*
 * AHS-RTOS Scheduler Control Center — Main Controller
 *
 * Responsibilities:
 *   - Own application state.
 *   - Manage dynamic task creation, editing, deletion.
 *   - Build workload summaries from user-defined tasks.
 *   - Build request payloads.
 *   - Validate requests against the API rules.
 *   - Call the AHS-RTOS REST API.
 *   - Pass authoritative API results to AhsModel.
 *   - Pass normalized view models to AhsRender.
 *   - Wire navigation, replay controls, and the comparison lab.
 *
 * Non-responsibilities:
 *   - No scheduler logic.
 *   - No execution simulation.
 *   - No task-state inference.
 *   - No deadline calculations.
 *   - No replay event reconstruction.
 *
 * State:
 *
 *   IDLE
 *     ↓
 *   LOADING
 *     ├── SUCCESS
 *     ├── EMPTY
 *     └── ERROR
 */

(function () {
  "use strict";

  var M = window.AhsModel;
  var R = window.AhsRender;
  var client = window.AhsApi.builder("");

  /*
   * ---------------------------------------------------------------
   * VIEW REGISTRY
   * ---------------------------------------------------------------
   */

  var VIEWS = {
    "view-overview": {
      container: "#overview-kpis",
      model: M.normalizeOverview,
      render: R.renderOverview
    },

    "view-tasks": {
      container: "#tasks-container",
      model: M.normalizeTasks,
      render: R.renderTasks
    },

    "view-timeline": {
      container: "#timeline-container",
      model: M.normalizeTimeline,
      render: R.renderTimeline
    },

    "view-cores": {
      container: "#cores-container",
      model: M.normalizeCores,
      render: R.renderCores
    },

    "view-utilization": {
      container: "#utilization-container",
      model: M.normalizeUtilization,
      render: R.renderUtilization
    },

    "view-deadlines": {
      container: "#deadlines-container",
      model: M.normalizeDeadlines,
      render: R.renderDeadlines
    },

    "view-analysis": {
      container: "#analysis-container",
      render: R.renderSchedulerAnalysis
    },

    "view-scheduling": {
      container: "#scheduling-container",
      model: M.normalizeScheduling,
      render: R.renderScheduling
    },

    "view-migration": {
      container: "#migration-container",
      model: M.normalizeMigrations,
      render: R.renderMigrations
    },

    "view-summary": {
      container: "#summary-container",
      model: M.normalizeSummary,
      render: R.renderSummary
    }
  };

  /*
   * ---------------------------------------------------------------
   * AREA DEFINITIONS
   * ---------------------------------------------------------------
   */

  var AREAS = {
    tasks: {
      nav: "nav-tasks",
      sections: ["area-tasks"]
    },

    analysis: {
      nav: "nav-analysis",
      sections: ["area-analysis"]
    },

    execution: {
      nav: "nav-execution",
      sections: ["area-execution"]
    },

    results: {
      nav: "nav-results",
      sections: ["area-results"]
    },

    comparison: {
      nav: "nav-comparison",
      sections: ["area-comparison"]
    },

    benchmark: {
      nav: "nav-benchmark",
      sections: ["area-benchmark"]
    },

    reproducibility: {
      nav: "nav-reproducibility",
      sections: ["area-reproducibility"]
    }
  };

  var AREA_STATE = {
    tasks: true,
    analysis: true,
    execution: true,
    results: true,
    comparison: true,
    benchmark: true,
    reproducibility: true
  };

  var activeArea = "tasks";

  function setActiveArea(area, resetScroll) {
    if (!AREA_STATE[area]) {
      return;
    }

    var changedArea = activeArea !== area;
    activeArea = area;

    Object.keys(AREAS).forEach(function (key) {
      var definition = AREAS[key];
      var navButton = document.getElementById(definition.nav);

      var active = key === area;

      if (navButton) {
        if (navButton.classList) {
          navButton.classList.toggle("active", active);
        } else {
          navButton.className = "nav-item" + (active ? " active" : "");
        }

        if (active) {
          navButton.setAttribute("aria-current", "page");
        } else if (navButton.removeAttribute) {
          navButton.removeAttribute("aria-current");
        }
      }

      definition.sections.forEach(function (id) {
        var section = document.getElementById(id);
        if (!section) return;

        if (section.classList) {
          section.classList.toggle("area-active", active);
        } else {
          section.style.display = active ? "" : "none";
        }
      });
    });

    if (typeof window !== "undefined") {
      window.__ahsDashboardArea = area;
      if ((changedArea || resetScroll) && typeof window.scrollTo === "function") {
        window.scrollTo({ top: 0, left: 0, behavior: "instant" });
      }
    }
    if (area === "reproducibility") {
      var versionHolder = document.getElementById("repro-version-container");
      if (versionHolder && !versionHolder.firstChild) refreshVersion();
      refreshExperimentList();
    }
    if ((area === "analysis" || area === "execution") && workflow.phase === "SUBMITTED") {
      executeWorkflow(area);
    } else if (area === "analysis" && workflow.reportContext && !workflow.reportContext.error &&
        !(workflow.reportContext.comparison && workflow.reportContext.comparison.completeCatalog)) {
      runComparison(true);
    }
  }

  function bindAreaNavigation() {
    Object.keys(AREAS).forEach(function (key) {
      var navButton = document.getElementById(AREAS[key].nav);
      if (!navButton) return;

      navButton.addEventListener("click", function () {
        setActiveArea(key, true);
      });
    });
  }

  /*
   * ---------------------------------------------------------------
   * DOM REFERENCES
   * ---------------------------------------------------------------
   */

  var statusStrip = document.getElementById("status-strip");
  var statusTitle = document.getElementById("status-title");
  var statusMessage = document.getElementById("status-message");
  var footerApi = document.getElementById("footer-api");
  var runButton = document.getElementById("btn-run");
  var formErrors = document.getElementById("form-errors");

  /*
   * ---------------------------------------------------------------
   * APPLICATION STATE
   * ---------------------------------------------------------------
   */

  var state = {
    phase: "IDLE",
    running: false,
    comparing: false,
    lastRaw: null,
    replayBound: false,
    consoleBound: false,
    initialized: false,
    historyCounter: 0,
    comparison: null,
    comparisonOwner: null,
    comparisonRun: null,
    openRequest: 0,
    apiOnline: false,
    lastRequest: null,
    benchmarkRunning: false,
    lastBenchmarkRaw: null,
    benchmarkHistory: []
  };

  /*
   * ---------------------------------------------------------------
   * STATUS
   * ---------------------------------------------------------------
   */

  function setState(phase, title, message) {
    state.phase = phase;

    if (statusStrip) {
      statusStrip.setAttribute("data-state", phase);
    }

    if (statusTitle) {
      statusTitle.textContent = title || "Ready";
    }

    if (statusMessage) {
      statusMessage.textContent = message || "";
    }
  }

  /*
   * ---------------------------------------------------------------
   * DYNAMIC TASK MANAGEMENT
   * ---------------------------------------------------------------
   *
   * The workload is a client-side array of task objects.
   * Each task has: id, arrival, deadline, period, priority, phases.
   * The array is sent to the API as inline workload.
   */

  window.__inlineWorkload = window.__inlineWorkload || [];
  var importedCapture = null;

  var TASK_FIELDS = [
    "id",
    "arrival",
    "deadline",
    "period",
    "priority",
    "wcet"
  ];

  var DEMO_TASKS = [
    {
      id: 1,
      arrival: 0,
      deadline: 20,
      period: 20,
      priority: 1,
      wcet: 6,
      phases: [
        { type: "CPU", duration: 4 },
        { type: "IO", duration: 2 },
        { type: "CPU", duration: 2 }
      ]
    },
    {
      id: 2,
      arrival: 0,
      deadline: 18,
      period: 18,
      priority: 2,
      wcet: 5,
      phases: [
        { type: "CPU", duration: 3 },
        { type: "IO", duration: 1 },
        { type: "CPU", duration: 2 }
      ]
    },
    {
      id: 3,
      arrival: 1,
      deadline: 25,
      period: 25,
      priority: 3,
      wcet: 4,
      phases: [
        { type: "CPU", duration: 2 },
        { type: "IO", duration: 2 },
        { type: "CPU", duration: 2 }
      ]
    },
    {
      id: 4,
      arrival: 2,
      deadline: 30,
      period: 30,
      priority: 4,
      wcet: 6,
      phases: [
        { type: "CPU", duration: 5 },
        { type: "IO", duration: 1 },
        { type: "CPU", duration: 1 }
      ]
    }
  ];

  var workflow = {
    phase: "DRAFT",
    snapshot: null,
    validation: null,
    experimentId: null,
    submittedAt: null,
    startedAt: null,
    finishedAt: null,
    durationMs: null,
    error: null,
    reportContext: null
  };

  var WORKFLOW_TITLES = {
    DRAFT: "DRAFT WORKLOAD",
    VALIDATED: "WORKLOAD VALIDATED",
    SUBMITTED: "WORKLOAD SUBMITTED",
    EXECUTING: "EXECUTING EXPERIMENT",
    COMPLETED: "EXPERIMENT COMPLETED",
    FAILED: "EXPERIMENT FAILED"
  };

  var WORKFLOW_MESSAGES = {
    DRAFT: "Add tasks, optionally load the reference demo, then submit the workload.",
    VALIDATED: "Every task passed validation. Freeze the snapshot and submit it.",
    SUBMITTED: "The exact snapshot below is frozen. Execute it as one experiment request.",
    EXECUTING: "The engine is executing the submitted snapshot. Results will appear when the batch finishes.",
    COMPLETED: "The experiment finished. Read the complete report or open another experiment.",
    FAILED: "The request failed. No result values are shown for this experiment."
  };

  function strictInteger(text, minimum) {
    if (text === null || text === undefined) {
      return null;
    }

    var trimmed = String(text).trim();

    if (!/^\d+$/.test(trimmed)) {
      return null;
    }

    var parsed = Number(trimmed);

    if (!isFinite(parsed) || Math.floor(parsed) !== parsed) {
      return null;
    }

    if (minimum !== undefined && parsed < minimum) {
      return null;
    }

    return parsed;
  }

  function parsePhasesString(text) {
    if (!text) return [];

    return text
      .split(",")
      .map(function (token) {
        var trimmed = token.trim();
        if (!trimmed) return null;

        var match = trimmed.match(/^([A-Za-z]+)\s*:\s*(\d+)$/);
        if (match) {
          return {
            type: match[1].toUpperCase(),
            duration: parseInt(match[2], 10)
          };
        }

        var duration = parseInt(trimmed, 10);
        if (!isNaN(duration)) {
          return { type: "CPU", duration: duration };
        }

        return null;
      })
      .filter(function (item) {
        return item !== null;
      });
  }

  function intOrNull(text) {
    if (text === null || text === undefined) return null;
    var trimmed = String(text).trim();
    if (trimmed === "") return null;
    var parsed = parseInt(trimmed, 10);
    return isNaN(parsed) ? null : parsed;
  }

  function formatPhases(phases) {
    if (!phases || phases.length === 0) return "—";
    return phases
      .map(function (p) {
        return p.type + "-" + p.duration;
      })
      .join(" → ");
  }

  function taskDisplayValue(task, field) {
    if (
      task &&
      task.__raw &&
      task.__raw[field] !== undefined
    ) {
      return task.__raw[field];
    }

    return task ? task[field] : "";
  }

  function displayTasks() {
    return window.__inlineWorkload.map(function (task) {
      var copy = {
        criticality: task.criticality || "unspecified",
        phases: (task.phases || []).map(function (phase) {
          return {
            type: phase.type,
            duration:
              phase.__rawDuration !== undefined
                ? phase.__rawDuration
                : phase.duration
          };
        })
      };

      TASK_FIELDS.forEach(function (field) {
        copy[field] = taskDisplayValue(task, field);
      });

      return copy;
    });
  }

  function normalizedTask(task) {
    var out = {
      phases: []
    };

    TASK_FIELDS.forEach(function (field) {
      var minimum = field === "id" ? 1 : 0;

      out[field] = strictInteger(
        taskDisplayValue(task, field),
        minimum
      );

      if (field === "wcet" && out[field] === null) {
        out[field] = 0;
      }
    });

    if (task.criticality && task.criticality !== "unspecified") {
      out.criticality = task.criticality;
    }

    out.phases = (task.phases || []).map(function (phase) {
      return {
        type: String(phase.type || "").toUpperCase(),
        duration: strictInteger(
          phase.__rawDuration !== undefined
            ? phase.__rawDuration
            : phase.duration,
          1
        )
      };
    });

    return out;
  }

  function normalizedTasks() {
    return window.__inlineWorkload.map(normalizedTask);
  }

  function nextFreeTaskId() {
    var maxId = 0;

    window.__inlineWorkload.forEach(function (task) {
      var id = strictInteger(taskDisplayValue(task, "id"), 1);

      if (id !== null && id > maxId) {
        maxId = id;
      }
    });

    return maxId + 1;
  }

  function makeTask(overrides) {
    var id = nextFreeTaskId();
    var task = {
      id: id,
      arrival: 0,
      deadline: 10,
      period: 10,
      priority: Math.max(1, window.__inlineWorkload.length + 1),
      wcet: 1,
      phases: [
        { type: "CPU", duration: 1 }
      ],
      __raw: {
        id: String(id),
        arrival: "0",
        deadline: "10",
        period: "10",
        priority: String(Math.max(1, window.__inlineWorkload.length + 1)),
        wcet: "1"
      }
    };

    if (overrides) {
      task.criticality = overrides.criticality;
      TASK_FIELDS.forEach(function (field) {
        if (
          overrides[field] !== undefined &&
          overrides[field] !== null &&
          String(overrides[field]).trim() !== ""
        ) {
          task[field] = strictInteger(
            overrides[field],
            field === "id" ? 1 : 0
          );
          task.__raw[field] = String(overrides[field]);
        }
      });

      if (Array.isArray(overrides.phases) && overrides.phases.length > 0) {
        task.phases = overrides.phases.map(function (phase) {
          var rawDuration =
            phase.__rawDuration !== undefined
              ? phase.__rawDuration
              : phase.duration;

          return {
            type: String(phase.type || "CPU").toUpperCase() === "IO" ? "IO" : "CPU",
            duration: strictInteger(rawDuration, 1),
            __rawDuration: String(rawDuration)
          };
        });
      }
    }

    return task;
  }

  function markDraftDirty() {
    if (
      workflow.phase === "EXECUTING" ||
      workflow.phase === "COMPLETED" ||
      workflow.phase === "FAILED" ||
      workflow.phase === "SUBMITTED"
    ) {
      return false;
    }

    if (workflow.phase !== "DRAFT") {
      workflow.phase = "DRAFT";
      workflow.validation = null;
      updateWorkflowUI();
    }

    return true;
  }

  function addTask(initial) {
    if (
      workflow.phase === "EXECUTING" ||
      workflow.phase === "COMPLETED" ||
      workflow.phase === "FAILED" ||
      workflow.phase === "SUBMITTED"
    ) {
      return null;
    }

    markDraftDirty();

    var task = makeTask(initial);

    window.__inlineWorkload.push(task);

    refreshTaskSurface();

    setState(
      "idle",
      "Task added",
      "Task " + task.id + " added. " +
        window.__inlineWorkload.length +
        " task(s) in the draft."
    );

    return task;
  }

  function duplicateTask(index) {
    if (
      workflow.phase === "EXECUTING" ||
      workflow.phase === "COMPLETED" ||
      workflow.phase === "FAILED" ||
      workflow.phase === "SUBMITTED"
    ) {
      return;
    }

    var source = window.__inlineWorkload[index];

    if (!source) {
      return;
    }

    markDraftDirty();

    var copy = makeTask({
      arrival: taskDisplayValue(source, "arrival"),
      deadline: taskDisplayValue(source, "deadline"),
      period: taskDisplayValue(source, "period"),
      priority: taskDisplayValue(source, "priority"),
      wcet: taskDisplayValue(source, "wcet"),
      criticality: source.criticality,
      phases: (source.phases || []).map(function (phase) {
        return {
          type: phase.type,
          duration: phase.duration,
          __rawDuration:
            phase.__rawDuration !== undefined
              ? phase.__rawDuration
              : phase.duration
        };
      })
    });

    window.__inlineWorkload.push(copy);
    refreshTaskSurface();
  }

  function removeTask(index) {
    if (
      workflow.phase === "EXECUTING" ||
      workflow.phase === "COMPLETED" ||
      workflow.phase === "FAILED" ||
      workflow.phase === "SUBMITTED"
    ) {
      return;
    }

    if (index < 0 || index >= window.__inlineWorkload.length) {
      return;
    }

    markDraftDirty();
    window.__inlineWorkload.splice(index, 1);
    refreshTaskSurface();
  }

  function clearAllTasks() {
    window.__inlineWorkload = [];
    importedCapture = null;
    workflow.snapshot = null;
    workflow.validation = null;
    workflow.experimentId = null;
    workflow.error = null;
    workflow.phase = "DRAFT";
    clearReport();
    refreshTaskSurface();
    setState("idle", "Workload cleared", "All tasks removed. The draft is empty.");
  }

  function loadDemoTasks() {
    importedCapture = null;
    window.__inlineWorkload = DEMO_TASKS.map(function (task) {
      return makeTask(task);
    });

    workflow.phase = "DRAFT";
    workflow.snapshot = null;
    workflow.validation = null;
    workflow.experimentId = null;
    workflow.error = null;
    clearReport();

    var cores = document.getElementById("input-cores");

    if (cores) cores.value = "2";

    refreshTaskSurface();
    updateConfigStrip();

    setState(
      "idle",
      "Demo workload loaded",
      readAutoSelection()
        ? "4 reference tasks loaded. The engine will classify the set and compare the schedulers on two cores."
        : "4 reference tasks loaded. Configuration: " +
            M.schedulerLabel(readSchedulerValue()) + ", 2 cores."
    );
  }

  function addPhase(index) {
    if (!markDraftDirty()) {
      return;
    }

    var task = window.__inlineWorkload[index];

    if (!task) {
      return;
    }

    task.phases = task.phases || [];
    task.phases.push({ type: "CPU", duration: 1 });

    refreshTaskSurface();
  }

  function setPhaseField(index, phaseIndex, field, rawValue) {
    if (!markDraftDirty()) {
      return;
    }

    var task = window.__inlineWorkload[index];

    if (!task || !task.phases || !task.phases[phaseIndex]) {
      return;
    }

    var phase = task.phases[phaseIndex];

    if (field === "type") {
      phase.type = String(rawValue).toUpperCase() === "IO" ? "IO" : "CPU";
    } else if (field === "duration") {
      phase.__rawDuration = rawValue;
      phase.duration = strictInteger(rawValue, 1);
    }

    syncTaskCard(index);
    updateTaskTotals();
    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
  }

  function removePhase(index, phaseIndex) {
    if (!markDraftDirty()) {
      return;
    }

    var task = window.__inlineWorkload[index];

    if (!task || !task.phases) {
      return;
    }

    task.phases.splice(phaseIndex, 1);
    refreshTaskSurface();
  }

  function movePhase(index, phaseIndex, delta) {
    if (!markDraftDirty()) {
      return;
    }

    var task = window.__inlineWorkload[index];

    if (!task || !task.phases) {
      return;
    }

    var target = phaseIndex + delta;

    if (target < 0 || target >= task.phases.length) {
      return;
    }

    var moved = task.phases.splice(phaseIndex, 1)[0];
    task.phases.splice(target, 0, moved);

    refreshTaskSurface();
  }

  function setTaskField(index, field, rawValue) {
    if (!markDraftDirty()) {
      return;
    }

    var task = window.__inlineWorkload[index];

    if (!task || TASK_FIELDS.indexOf(field) === -1) {
      return;
    }

    task.__raw = task.__raw || {};

    // The raw text is kept exactly as typed.  Only a strictly valid
    // non-negative integer updates the numeric value used for demand.
    task.__raw[field] = rawValue;
    task[field] = strictInteger(rawValue, 0);

    if (field === "wcet") {
      task.wcet = task[field] === null ? 0 : task[field];
    }

    syncTaskCard(index);
    updateTaskTotals();
    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
  }

  /*
   * Refresh the live parts of one task card without rebuilding the card.
   * Rebuilding would steal focus while the user is typing, so the identity,
   * phase demand and phase colours are patched in place instead.
   */
  function syncTaskCard(index) {
    var card = document.querySelector(
      '.task-card[data-task-index="' + index + '"]'
    );
    var task = window.__inlineWorkload[index];

    if (!card || !task) {
      return;
    }

    var identity = card.querySelector(".task-card-id");

    if (identity) {
      identity.textContent = "T" + taskDisplayValue(task, "id");
    }

    var computed = M.taskDemand(task);
    var demand = {
      cpu: computed.cpu,
      io: computed.io,
      total: computed.total
    };

    Array.prototype.forEach.call(
      card.querySelectorAll(".task-demand-item"),
      function (item) {
        var key = item.getAttribute("data-task-demand");
        var strong = item.querySelector("strong");

        if (strong && Object.prototype.hasOwnProperty.call(demand, key)) {
          strong.textContent = String(demand[key]);
        }
      }
    );
  }

  function taskCardHandlers() {
    return {
      disabled:
        workflow.phase === "SUBMITTED" ||
        workflow.phase === "EXECUTING" ||
        workflow.phase === "COMPLETED" ||
        workflow.phase === "FAILED",

      onField: setTaskField,
      onCriticality: function (index, value) {
        if (!markDraftDirty()) return;
        var task = window.__inlineWorkload[index];
        if (task) task.criticality = value;
      },
      onAddPhase: addPhase,
      onRemovePhase: removePhase,
      onMovePhase: movePhase,
      onPhaseField: setPhaseField,
      onDuplicate: duplicateTask,
      onRemove: removeTask
    };
  }

  function refreshTaskSurface() {
    renderTaskCards();
    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateTaskTotals();
    updateConfigStrip();
    updateWorkflowUI();
  }

  function renderTaskCards(errorsByTask) {
    var container = document.getElementById("task-cards");

    if (!container) {
      return;
    }

    container.textContent = "";

    if (typeof R.renderTaskCards !== "function") {
      return;
    }

    container.appendChild(
      R.renderTaskCards(
        displayTasks(),
        taskCardHandlers(),
        errorsByTask
      )
    );
  }

  function updateTaskTotals() {
    var tasks = normalizedTasks();
    var cpu = 0;
    var io = 0;

    tasks.forEach(function (task) {
      var demand = M.taskDemand(task);
      cpu += demand.cpu;
      io += demand.io;
    });

    var setText = function (id, text) {
      var node = document.getElementById(id);
      if (node) node.textContent = String(text);
    };

    setText("task-total-tasks", window.__inlineWorkload.length);
    setText("task-total-cpu", cpu);
    setText("task-total-io", io);
    setText(
      "task-total-ratio",
      io > 0 ? (cpu / io).toFixed(2) : M.NA
    );

    var badge = document.getElementById("task-toolbar-count");
    if (badge) {
      badge.textContent =
        window.__inlineWorkload.length +
        (window.__inlineWorkload.length === 1 ? " TASK" : " TASKS");
    }
  }

  /*
   * Legacy inline mirror.  The visible editor is the task-card list;
   * the hidden inline list keeps the automated regression harness and
   * the historic test surface working.
   */

  function createInlineTaskRow(task) {
    var row = document.createElement("div");
    row.setAttribute("class", "inline-task-row");

    var keys = [
      "id",
      "arrival",
      "priority",
      "deadline",
      "period",
      "wcet",
      "phases"
    ];

    keys.forEach(function (key) {
      var wrapper = document.createElement("div");
      wrapper.setAttribute("class", "inline-task-cell");

      var input = document.createElement("input");
      input.setAttribute("type", "text");
      input.setAttribute("class", "inline-task-input");
      input.setAttribute("data-field", key);

      if (key === "phases") {
        input.value = (task && task.phases ? task.phases : [])
          .map(function (p) {
            return p.type + ":" + p.duration;
          })
          .join(",");
      } else {
        input.value =
          task && task[key] !== null && task[key] !== undefined
            ? String(task[key])
            : "";
      }

      input.addEventListener("input", function () {
        syncInlineWorkloadFromDom();
      });

      wrapper.appendChild(input);
      row.appendChild(wrapper);
    });

    return row;
  }

  function addInlineTaskRow() {
    addTask();
  }

  function renderInlineTaskList() {
    var list = document.getElementById("inline-task-list");
    if (!list) return;

    list.textContent = "";

    window.__inlineWorkload.forEach(function (task) {
      list.appendChild(createInlineTaskRow(task));
    });
  }

  function syncInlineWorkloadFromDom() {
    var list = document.getElementById("inline-task-list");
    if (!list) return;

    var rows = [];
    for (var i = 0; i < list.children.length; i++) {
      var child = list.children[i];
      if ((child.className || "").split(/\s+/).indexOf("inline-task-row") >= 0) {
        rows.push(child);
      }
    }

    var tasks = [];
    rows.forEach(function (row) {
      var inputs = [];
      for (var j = 0; j < row.children.length; j++) {
        var wrapper = row.children[j];
        for (var k = 0; k < wrapper.children.length; k++) {
          if (
            wrapper.children[k].tagName === "input" ||
            wrapper.children[k].tagName === "INPUT"
          ) {
            inputs.push(wrapper.children[k]);
          }
        }
      }

      if (inputs.length < 7) return;

      var task = {
        id: strictInteger(inputs[0].value, 0),
        arrival: strictInteger(inputs[1].value, 0),
        priority: strictInteger(inputs[2].value, 0),
        deadline: strictInteger(inputs[3].value, 0),
        period: strictInteger(inputs[4].value, 0),
        wcet: strictInteger(inputs[5].value, 0),
        phases: [],
        __raw: {
          id: inputs[0].value,
          arrival: inputs[1].value,
          priority: inputs[2].value,
          deadline: inputs[3].value,
          period: inputs[4].value,
          wcet: inputs[5].value
        }
      };

      var parsedPhases = M.parsePhaseString(inputs[6].value);

      if (parsedPhases.valid) {
        task.phases = parsedPhases.phases;
      } else {
        task.phases = parsedPhases.phases;
        task.__phaseError = parsedPhases.errors.join("; ");
      }

      if (task.id !== null) {
        tasks.push(task);
      }
    });

    window.__inlineWorkload = tasks;

    // The hidden mirror is the editing surface in this legacy path. Do not
    // rebuild it here: doing so would detach the row inputs the user (or the
    // regression harness) is currently typing into. Refresh the derived
    // surfaces only.
    renderTaskCards();
    renderWorkloadTable();
    renderWorkloadSummary();
    updateTaskTotals();
    updateConfigStrip();
    updateWorkflowUI();
  }

  function autoIncrementTaskId() {
    var id = nextFreeTaskId();
    var idInput = document.getElementById("task-id");
    if (idInput) idInput.value = id;
  }

  function deleteTask(index) {
    removeTask(index);
  }

  /*
   * ---------------------------------------------------------------
   * WORKFLOW STATE MACHINE
   * ---------------------------------------------------------------
   *
   * DRAFT → VALIDATED → SUBMITTED → EXECUTING → COMPLETED / FAILED
   *
   * The engine is batch-oriented: the dashboard never fabricates a live
   * RUNNING process.  EXECUTING means one request is in flight.
   */

  function workflowStepsFor(phase) {
    var order = [
      "draft",
      "validated",
      "submitted",
      "executing",
      "completed"
    ];

    var active = {
      DRAFT: "draft",
      VALIDATED: "validated",
      SUBMITTED: "submitted",
      EXECUTING: "executing",
      COMPLETED: "completed",
      FAILED: "completed"
    }[phase] || "draft";

    var activeIndex = order.indexOf(active);

    return {
      order: order,
      active: active,
      activeIndex: activeIndex
    };
  }

  function updateWorkflowUI() {
    var artifact = document.getElementById("capture-artifact");
    if (artifact && !importedCapture) artifact.hidden = true;
    var banner = document.getElementById("workflow-banner");
    var badge = document.getElementById("workflow-badge");
    var title = document.getElementById("workflow-title");
    var message = document.getElementById("workflow-message");
    var steps = document.getElementById("workflow-steps");

    if (banner) {
      banner.setAttribute("data-state", workflow.phase.toLowerCase());
    }

    if (badge) {
      badge.textContent = workflow.phase;
    }

    if (title) {
      title.textContent = WORKFLOW_TITLES[workflow.phase] || workflow.phase;
    }

    if (message) {
      message.textContent =
        WORKFLOW_MESSAGES[workflow.phase] || "";
    }

    if (steps && steps.querySelectorAll) {
      var definition = workflowStepsFor(workflow.phase);
      var items = steps.querySelectorAll("li");

      for (var i = 0; i < items.length; i++) {
        var step = items[i].getAttribute("data-step");

        if (!step) {
          continue;
        }

        var index = definition.order.indexOf(step);
        var classes = "workflow-step";

        if (workflow.phase === "FAILED" && step === "completed") {
          classes += " failed";
        } else if (step === definition.active) {
          classes += " active";
        } else if (index >= 0 && index < definition.activeIndex) {
          classes += " complete";
        }

        items[i].className = classes;
      }
    }

    updateSubmissionUI();
  }

  function updateSubmissionUI() {
    var status = document.getElementById("submission-status");
    var summary = document.getElementById("submission-summary");
    var experiment = document.getElementById("submission-experiment");
    var submitButton = document.getElementById("btn-submit-workload");
    var executeButton = document.getElementById("btn-execute-experiment");
    var editButton = document.getElementById("btn-edit-workload");
    var newButton = document.getElementById("btn-new-workload");
    var replayButton = document.getElementById("btn-report-replay");
    var schedulerInput = document.getElementById("input-scheduler");
    var autoInput = document.getElementById("input-auto-scheduler");
    var coresInput = document.getElementById("input-cores");
    var quantumInput = document.getElementById("input-quantum-value");
    var addTaskButton = document.getElementById("btn-add-task");
    var loadDemoButton = document.getElementById("btn-load-demo");
    var clearAllButton = document.getElementById("btn-clear-all-tasks");

    var locked =
      workflow.phase === "EXECUTING" ||
      workflow.phase === "SUBMITTED" ||
      workflow.phase === "COMPLETED" ||
      workflow.phase === "FAILED";

    // Configuration and task editing are frozen together with the
    // submitted snapshot.  EDIT WORKLOAD returns to DRAFT and unlocks them.
    [autoInput, schedulerInput, coresInput, quantumInput, addTaskButton, loadDemoButton, clearAllButton].forEach(
      function (control) {
        if (control) {
          control.disabled = locked;
        }
      }
    );

    if (!locked && schedulerInput) {
      schedulerInput.disabled = readAutoSelection();
    }

    if (status) {
      status.textContent = workflow.phase;
    }

    if (summary) {
      summary.textContent = "";

      summary.appendChild(
        R.renderSubmissionSummary({
          snapshot: workflow.snapshot,
          validation: workflow.validation,
          selectedScheduler: workflow.phase === "COMPLETED" && workflow.reportContext
            ? workflow.reportContext.selectedScheduler : null,
          frozen:
            workflow.phase === "SUBMITTED" ||
            workflow.phase === "EXECUTING" ||
            workflow.phase === "COMPLETED" ||
            workflow.phase === "FAILED",
          submittedAt: workflow.submittedAt
        })
      );
    }

    if (experiment) {
      experiment.textContent = "";

      if (workflow.experimentId) {
        var row = document.createElement("div");
        row.className = "submission-experiment-row";

        var label = document.createElement("span");
        label.textContent = "EXPERIMENT ID";

        var idValue = document.createElement("strong");
        idValue.id = "submission-experiment-id";
        idValue.textContent = workflow.experimentId;

        var stateValue = document.createElement("span");
        stateValue.className = "submission-experiment-state";
        stateValue.textContent = workflow.phase;

        row.appendChild(label);
        row.appendChild(idValue);
        row.appendChild(stateValue);
        experiment.appendChild(row);
      } else if (workflow.phase === "SUBMITTED") {
        var pending = document.createElement("div");
        pending.className = "submission-experiment-row";
        pending.textContent =
          "The experiment ID is assigned by the API when the experiment is executed.";
        experiment.appendChild(pending);
      }
    }

    if (submitButton) {
      submitButton.disabled =
        window.__inlineWorkload.length === 0 ||
        locked;
    }

    if (executeButton) {
      executeButton.disabled = workflow.phase !== "SUBMITTED";
    }

    if (editButton) {
      editButton.disabled = !(
        workflow.phase === "SUBMITTED" ||
        workflow.phase === "COMPLETED" ||
        workflow.phase === "FAILED"
      );
    }

    if (newButton) {
      newButton.disabled = workflow.phase === "EXECUTING";
    }

    if (replayButton) {
      replayButton.disabled =
        !workflow.experimentId ||
        workflow.phase === "EXECUTING" ||
        workflow.phase === "SUBMITTED" ||
        workflow.phase === "DRAFT";
    }
  }

  function showSubmissionErrors(errors, headingText) {
    var container = document.getElementById("submission-errors");
    var legacy = document.getElementById("form-errors");

    [container, legacy].forEach(function (node) {
      if (!node) {
        return;
      }

      node.textContent = "";
      node.hidden = true;

      if (!errors || errors.length === 0) {
        return;
      }

      node.hidden = false;

      var heading = document.createElement("strong");
      heading.textContent =
        headingText || "The workload was not submitted. Fix these errors:";
      node.appendChild(heading);

      var list = document.createElement("ul");

      errors.forEach(function (error) {
        var item = document.createElement("li");
        item.textContent =
          (error.field || "workload") +
          ": " +
          (error.message || "Invalid value");
        list.appendChild(item);
      });

      node.appendChild(list);
    });
  }

  function showValidationErrors(validation) {
    showSubmissionErrors(
      validation && !validation.valid
        ? validation.errors
        : []
    );
  }

  function errorsByTask(errors) {
    var map = {};

    (errors || []).forEach(function (error) {
      var match = /^task\[(\d+)\]\./.exec(error.field || "");

      if (match) {
        var index = Number(match[1]);
        map[index] = map[index] || [];
        map[index].push(error.message);
      }
    });

    return map;
  }

  function readCoreValue() {
    var element = document.getElementById("input-cores");
    var raw = element ? String(element.value).trim() : "";

    if (raw === "") {
      return { raw: raw, value: null };
    }

    return { raw: raw, value: strictInteger(raw, 1) };
  }

  function readSchedulerValue() {
    var element = document.getElementById("input-scheduler");
    return element ? String(element.value).trim() : "";
  }

  function readAutoSelection() {
    var element = document.getElementById("input-auto-scheduler");
    return !!(element && element.checked);
  }

  function effectiveSchedulerValue() {
    return readAutoSelection() ? "adaptive" : readSchedulerValue();
  }

  function syncSchedulerMode() {
    var auto = readAutoSelection();
    var selector = document.getElementById("input-scheduler");
    var quantumField = document.getElementById("input-quantum");
    var quantumInput = document.getElementById("input-quantum-value");

    if (selector) selector.disabled = auto;

    if (quantumField) {
      quantumField.hidden = !auto && (!selector || selector.value !== "rr");
    }

    if (quantumInput) quantumInput.disabled = false;
  }

  function readQuantumValue() {
    var element = document.getElementById("input-quantum-value");
    var raw = element ? String(element.value).trim() : "";
    return { raw: raw, value: strictInteger(raw, 1) };
  }

  function configErrors(payload) {
    var errors = [];
    var scheduler = payload && payload.scheduler !== undefined
      ? String(payload.scheduler)
      : readSchedulerValue();
    var cores = readCoreValue();
    var quantum = readQuantumValue();

    if (scheduler === "") {
      errors.push({
        field: "scheduler",
        message: "Scheduler is required."
      });
    }

    if (cores.value === null) {
      errors.push({
        field: "cores",
        message: "Cores must be an integer between 1 and 64."
      });
    } else if (cores.value > 64) {
      errors.push({
        field: "cores",
        message: "Cores must be between 1 and 64."
      });
    }

    if (
      scheduler === "rr" &&
      (quantum.value === null || quantum.value > 2147483647)
    ) {
      errors.push({
        field: "quantum",
        message:
          "Round Robin quantum must be a positive 32-bit integer."
      });
    }

    return errors;
  }

  function errorTarget(error) {
    var field = String((error && error.field) || "workload");

    field = field.replace(/^workload\.tasks\[(\d+)\]\./, "task[$1].");

    if (field.indexOf("task[") === 0) {
      return field;
    }

    return "request." + field.replace(/^workload\.?/, "");
  }

  function validateDraft() {
    var tasks = normalizedTasks();
    var taskSet = M.validateTaskSet(tasks);
    var errors = taskSet.errors.slice();

    if (window.__inlineWorkload.length === 0) {
      errors.push({
        field: "tasks",
        message: "At least one task is required before submission."
      });
    }

    window.__inlineWorkload.forEach(function (task, index) {
      if (task.__phaseError) {
        errors.push({
          field: "task[" + index + "].phases",
          message: task.__phaseError
        });
      }
    });

    var cores = readCoreValue();
    var auto = readAutoSelection();
    var scheduler = auto ? "fcfs" : readSchedulerValue();
    var quantum = readQuantumValue();

    var payload = {
      scheduler: scheduler,
      cores: cores.value,
      workload: { tasks: tasks }
    };

    if (!auto && scheduler === "rr") {
      payload.quantum = quantum.value;
    }

    if (auto && quantum.raw && (quantum.value === null || quantum.value > 2147483647)) {
      errors.push({field: "quantum", message: "Round Robin trial quantum must be a positive 32-bit integer."});
    }
    var requestValidation = M.validateRequest(payload);

    (requestValidation.errors || []).forEach(function (error) {
      var duplicate = errors.some(function (existing) {
        return errorTarget(existing) === errorTarget(error);
      });

      if (!duplicate) {
        errors.push(error);
      }
    });

    configErrors(payload).forEach(function (error) {
      var duplicate = errors.some(function (existing) {
        return errorTarget(existing) === errorTarget(error);
      });

      if (!duplicate) {
        errors.push(error);
      }
    });

    return {
      valid: errors.length === 0,
      errors: errors,
      tasks: tasks,
      payload: payload
    };
  }

  function submitWorkload() {
    if (
      workflow.phase === "EXECUTING" ||
      workflow.phase === "SUBMITTED" ||
      workflow.phase === "COMPLETED" ||
      workflow.phase === "FAILED"
    ) {
      return;
    }

    var validation = validateDraft();
    workflow.validation = validation;

    if (!validation.valid) {
      workflow.phase = "DRAFT";
      workflow.snapshot = null;
      workflow.experimentId = null;
      workflow.error = null;

      renderTaskCards(errorsByTask(validation.errors));
      showSubmissionErrors(validation.errors);
      updateWorkflowUI();

      setState(
        "validation",
        "Workload rejected",
        "The workload was not submitted: " +
          validation.errors.length +
          " validation issue(s)."
      );

      return;
    }

    var request = {
      scheduler: validation.payload.scheduler,
      cores: validation.payload.cores,
      workload: {
        tasks: JSON.parse(JSON.stringify(validation.tasks))
      }
    };

    if (validation.payload.quantum !== undefined) {
      request.quantum = validation.payload.quantum;
    }
    if (importedCapture && importedCapture.tasks === JSON.stringify(normalizedTasks())) {
      request.metadata = importedCapture.metadata;
    }

    workflow.phase = "VALIDATED";
    workflow.validation = {
      valid: true,
      errors: [],
      warnings: []
    };
    workflow.error = null;
    workflow.experimentId = null;

    // Stage the exact request that will be sent later.  The snapshot is
    // immutable from this point until the user edits or resets it.
    workflow.snapshot = {
      tasks: JSON.parse(JSON.stringify(validation.tasks)),
      automatic: readAutoSelection(),
      trialQuantum: readQuantumValue().value,
      scheduler: request.scheduler,
      cores: request.cores,
      quantum: request.quantum,
      request: request,
      submittedAt: new Date().toISOString()
    };

    workflow.phase = "SUBMITTED";
    workflow.submittedAt = workflow.snapshot.submittedAt;

    // A previously displayed report belongs to another experiment; clear it
    // so the user cannot mistake it for this submission's result.
    clearActiveResult();

    renderTaskCards();
    showSubmissionErrors([]);
    updateWorkflowUI();

    setState(
      "success",
      "Workload validated and submitted",
      "Analysis, Execution, and Compare will use this submitted workload."
    );
  }

  function executeWorkflow(targetArea) {
    if (workflow.phase !== "SUBMITTED" || !workflow.snapshot) {
      return;
    }

    if (state.running || state.comparing) {
      return;
    }

    state.openRequest++;
    workflow.phase = "EXECUTING";
    workflow.startedAt = new Date().toISOString();
    workflow.finishedAt = null;
    workflow.durationMs = null;
    workflow.error = null;

    state.running = true;
    if (runButton) runButton.disabled = true;

    clearCurrentResult();
    clearViews();
    clearReport();

    var reportHolder = document.getElementById("report-container");

    if (reportHolder) {
      reportHolder.appendChild(
        R.emptyNote(
          "The AHS-RTOS engine is executing the submitted snapshot. The engine is batch-oriented; results appear when the request completes.",
          "EXECUTING"
        )
      );
    }

    updateWorkflowUI();

    setState(
      "loading",
      "Executing experiment…",
      "POST /experiments with the frozen snapshot. Waiting for the authoritative result."
    );

    var request = JSON.parse(JSON.stringify(workflow.snapshot.request));
    var startedAt = workflow.startedAt;
    var startedMs = Date.now();

    showSubmissionErrors([]);

    var comparison = null;
    var selectedTrial = null;
    async function runSubmittedRequest() {
      if (workflow.snapshot.automatic) {
        var catalog = await client.getSchedulers();
        var policies = (catalog.schedulers || []).concat(catalog.advanced || []);
        if (policies.length < 2) throw new Error("The API scheduler catalog is incomplete.");
        var trialPayload = function (scheduler) {
          var trial = {scheduler: scheduler, cores: request.cores, workload: request.workload};
          if (scheduler === "rr" && workflow.snapshot.trialQuantum) trial.quantum = workflow.snapshot.trialQuantum;
          return trial;
        };
        setState("loading", "Classifying workload", "Checking the engine workload profile against the submitted tasks.");
        var classified = await client.classifyWorkload(trialPayload(policies[0].id));
        var profile = M.verifyWorkloadProfile(classified, request);
        setState("loading", "Evaluating schedulers", "Comparing " + policies.length + " policies on the frozen workload.");
        var runs = [];
        for (var policy of policies) {
          var payload = trialPayload(policy.id);
          var raw = await client.compareRun(payload);
          M.verifyTrial(raw, payload);
          if (JSON.stringify(raw.workload.classification) !== JSON.stringify(profile)) {
            throw new Error("A scheduler trial used a different workload profile.");
          }
          runs.push({scheduler: policy.id, raw: raw});
        }
        comparison = M.aggregateComparison(runs);
        if (!comparison.winner || comparison.rows.some(function (row) {
          return !row.evaluable || row.key.length !== 6;
        })) throw new Error("The engine did not return a complete measured scheduler comparison.");
        comparison.selected = comparison.winner;
        comparison.completeCatalog = true;
        comparison.automatic = true;
        var metadata = request.metadata || {};
        request = trialPayload(comparison.selected);
        request.metadata = Object.assign({}, metadata, {
          comparison_rr_quantum: String(workflow.snapshot.trialQuantum || 2)
        });
        selectedTrial = runs.find(function (run) { return run.scheduler === comparison.selected; }).raw;
        setState("loading", "Executing " + M.schedulerLabel(comparison.selected),
          "Running the selected policy on the frozen workload.");
      }
      var final = await client.postExperiment(request);
      if (selectedTrial && ["mode", "scheduler", "core_count", "quantum", "workload", "execution"].some(function (field) {
        return JSON.stringify(selectedTrial[field]) !== JSON.stringify(final[field]);
      })) throw new Error("The final execution differs from the selected trial.");
      return final;
    }

    runSubmittedRequest()
      .then(function (raw) {
        state.running = false;
        if (runButton) runButton.disabled = false;

        if (!raw || typeof raw !== "object") {
          throw new Error(
            "The API returned an empty or malformed experiment result."
          );
        }

        var responseState = M.stateOf(raw);
        if (responseState === "error") {
          throw new Error(
            "The API response could not be interpreted as an experiment result."
          );
        }

        workflow.finishedAt = new Date().toISOString();
        workflow.durationMs = Date.now() - startedMs;
        workflow.experimentId =
          raw.experiment_id || workflow.experimentId;
        workflow.phase = "COMPLETED";
        workflow.error = null;

        var reportOptions = {
          snapshot: {
            tasks: workflow.snapshot.tasks,
            scheduler: workflow.snapshot.scheduler,
            cores: workflow.snapshot.cores
          },
          validation: workflow.validation,
          startedAt: startedAt,
          finishedAt: workflow.finishedAt,
          durationMs: workflow.durationMs,
          manual: true,
          area: targetArea ? activeArea : activeArea === "tasks" ? "results" : activeArea
        };

        if (comparison) {
          comparison.experimentId = workflow.experimentId;
          reportOptions.comparison = comparison;
          state.comparison = comparison;
          state.comparisonOwner = workflow.snapshot;
          paintComparison(comparison, comparison.rows.length + " RUNS COMPLETED — SELECTED: " +
            M.schedulerLabel(comparison.selected) + (comparison.tie ? " (MEASURED TIE)" : ""));
        }
        showResult(raw, workflow.experimentId, reportOptions);

        if (responseState !== "empty") {
          setState(
            "success",
            "Experiment completed",
            "Report composed from " + (workflow.experimentId || "the returned experiment") + "."
          );
        }

        // Replay verification is an extra integrity check for manually
        // executed experiments; it never changes the recorded result.
        if (workflow.experimentId) {
          var executedContext = workflow.reportContext;
          client
            .postExperimentReplay(workflow.experimentId)
            .then(function (replay) {
              if (workflow.reportContext === executedContext) {
                executedContext.replay = replay;
                renderReportFromContext();
              }
            })
            .catch(function () {});
        }
      })
      .catch(function (error) {
        state.running = false;
        if (runButton) runButton.disabled = false;

        workflow.phase = "FAILED";
        workflow.finishedAt = new Date().toISOString();
        workflow.durationMs = Date.now() - startedMs;
        workflow.error =
          error && error.message
            ? error.message
            : "The API request failed.";

        var code = error && error.code ? error.code : "request_failed";
        var field =
          error && error.field ? " on '" + error.field + "'" : "";

        var message =
          workflow.error + " [" + code + field + "]";

        clearCurrentResult();
        clearViews();

        renderFailedReport(message);

        showSubmissionErrors([
          {
            field: field ? field.replace(/^ on '/, "").replace(/'$/, "") : "request",
            message: message
          }
        ], "The experiment request failed:");

        updateWorkflowUI();

        setState("error", "Experiment rejected", message);
      });
  }

  function clearReport() {
    var container = document.getElementById("report-container");
    var title = document.getElementById("report-title");

    if (container) {
      container.textContent = "";
      container.appendChild(
        R.emptyNote(
          "No experiment result is displayed. Submit and execute a workload, or open an experiment by ID.",
          "NO REPORT"
        )
      );
    }

    if (title) {
      title.textContent = "Experiment Report";
    }

    workflow.reportContext = null;
  }

  function reportContextFor(raw, options) {
    options = options || {};

    var snapshot = options.snapshot;

    if (!snapshot) {
      var tasks = M.normalizeTasks(raw);

      snapshot = {
        tasks: tasks.map(function (task) {
          return {
            id: task.id,
            arrival: task.arrival,
            deadline: task.deadline,
            period: task.period,
            priority: task.priority,
            wcet: task.wcet,
            criticality: task.criticality,
            phases: task.phases
          };
        }),
        scheduler: raw.scheduler,
        cores: raw.core_count
      };
    }

    var comparison = options.comparison !== undefined ? options.comparison :
      state.comparisonOwner === workflow.snapshot ? state.comparison : null;

    return {
      raw: raw,
      selectedScheduler: comparison && comparison.selected || recordedSelection(raw),
      trialQuantum: options.trialQuantum,
      snapshot: snapshot,
      experimentId:
        options.experimentId ||
        raw.experiment_id ||
        M.NA,
      status: options.status || "COMPLETED",
      error: options.error || null,
      validation:
        options.validation || {
          valid: true,
          errors: [],
          warnings: []
        },
      comparison: comparison,
      replay: options.replay || null,
      serverStatus: state.apiOnline ? "ONLINE" : "OFFLINE",
      serverDetail: state.apiOnline
        ? "health status: ok"
        : "health status unavailable",
      startedAt: options.startedAt || null,
      finishedAt: options.finishedAt || null,
      durationMs:
        options.durationMs !== undefined
          ? options.durationMs
          : null
    };
  }

  function renderReportFromContext() {
    var container = document.getElementById("report-container");
    var title = document.getElementById("report-title");

    if (!container) {
      return;
    }

    var context = workflow.reportContext;

    container.textContent = "";

    if (!context) {
      container.appendChild(
        R.emptyNote(
          "No experiment result is displayed.",
          "NO REPORT"
        )
      );

      return;
    }

    container.appendChild(R.renderExecutionReport(context));
    bindMeasureSchedulers(container, context);

    if (title) {
      title.textContent =
        "Experiment " +
        String(context.experimentId || M.NA) +
        " — " +
        String(M.schedulerLabel(context.selectedScheduler) || M.NA);
    }
  }

  function renderFailedReport(message) {
    var container = document.getElementById("report-container");

    workflow.reportContext = {
      raw: {},
      snapshot: workflow.snapshot
        ? {
            tasks: workflow.snapshot.tasks,
            scheduler: workflow.snapshot.scheduler,
            cores: workflow.snapshot.cores
          }
        : null,
      experimentId: workflow.experimentId,
      status: "FAILED",
      error: message,
      validation: workflow.validation || {
        valid: true,
        errors: [],
        warnings: []
      },
      comparison: null,
      replay: null,
      serverStatus: state.apiOnline ? "ONLINE" : "OFFLINE",
      startedAt: workflow.startedAt,
      finishedAt: workflow.finishedAt,
      durationMs: workflow.durationMs
    };

    renderReportFromContext();
  }

  function editWorkload() {
    if (
      workflow.phase !== "SUBMITTED" &&
      workflow.phase !== "COMPLETED" &&
      workflow.phase !== "FAILED"
    ) {
      return;
    }

    workflow.phase = "DRAFT";
    workflow.snapshot = null;
    workflow.validation = null;
    workflow.experimentId = null;
    workflow.error = null;
    workflow.startedAt = null;
    workflow.finishedAt = null;
    workflow.durationMs = null;

    clearActiveResult();
    refreshTaskSurface();
    setState(
      "idle",
      "Workload unlocked",
      "Edit the tasks, then validate and submit a new snapshot."
    );
  }

  function newWorkload() {
    if (workflow.phase === "EXECUTING") {
      return;
    }

    window.__inlineWorkload = [];
    importedCapture = null;
    workflow.phase = "DRAFT";
    workflow.snapshot = null;
    workflow.validation = null;
    workflow.experimentId = null;
    workflow.error = null;
    workflow.startedAt = null;
    workflow.finishedAt = null;
    workflow.durationMs = null;

    clearActiveResult();
    refreshTaskSurface();
    setActiveArea("tasks");

    setState(
      "idle",
      "New workload",
      "Add tasks to start a new experiment. History remains available."
    );
  }

  function openExperimentById() {
    var input = document.getElementById("input-open-experiment");
    openSavedExperiment(input ? String(input.value).trim() : "");
  }

  function openSavedExperiment(id) {
    if (state.running) return;

    if (id === "") {
      showSubmissionErrors([
        {
          field: "experiment",
          message: "Enter an experiment ID, for example EXP-015."
        }
      ]);
      return;
    }

    var request = ++state.openRequest;
    setState(
      "loading",
      "Opening " + id + "…",
      "GET /experiments/" + id
    );

    Promise.all([
      client.getExperiment(id),
      client.getExperimentRequest(id).catch(function () { return null; })
    ]).then(function (results) {
        if (request !== state.openRequest || state.running) return;
        var raw = results[0];
        var metadata = results[1] && results[1].metadata;
        var trialQuantum = Number(metadata && metadata.comparison_rr_quantum);
        if (!Number.isInteger(trialQuantum) || trialQuantum < 1 || trialQuantum > 2147483647) {
          trialQuantum = null;
        }
        if (!raw || typeof raw !== "object") {
          throw new Error("The API returned no experiment document.");
        }

        if (!raw.experiment_id) {
          raw.experiment_id = id;
        }

        clearActiveResult();
        workflow.experimentId = raw.experiment_id;
        window.__inlineWorkload = recordedRequest(raw).workload.tasks;
        importedCapture = null;
        var schedulerInput = document.getElementById("input-scheduler");
        if (schedulerInput) schedulerInput.value = publicSchedulerId(raw.mode || raw.scheduler);
        var coreInput = document.getElementById("input-cores");
        if (coreInput) coreInput.value = raw.core_count;
        if (raw.quantum > 0 && publicSchedulerId(raw.mode || raw.scheduler) === "rr") {
          var quantumInput = document.getElementById("input-quantum-value");
          if (quantumInput) quantumInput.value = raw.quantum;
        }
        workflow.phase = "COMPLETED";
        workflow.error = null;
        workflow.snapshot = null;
        workflow.validation = {
          valid: true,
          errors: [],
          warnings: []
        };
        workflow.submittedAt = null;
        workflow.startedAt = null;
        workflow.finishedAt = null;
        workflow.durationMs = null;

        showResult(raw, raw.experiment_id, {
          experimentId: raw.experiment_id,
          area: "results",
          comparison: null,
          trialQuantum: trialQuantum,
          addHistory: true
        });

        refreshTaskSurface();
        setState(
          "success",
          "Experiment opened",
          "Report composed from " + raw.experiment_id + "."
        );
      })
      .catch(function (error) {
        if (request !== state.openRequest) return;
        setState(
          "error",
          "Experiment not found",
          (error && error.message
            ? error.message
            : "GET /experiments failed.") +
            " [" + id + "]"
        );

        showSubmissionErrors([
          {
            field: "experiment",
            message:
              "Could not open " + id + ": " +
              (error && error.message
                ? error.message
                : "request failed")
          }
        ]);
      });
  }

  function verifyReplay() {
    var id =
      (workflow.reportContext &&
        workflow.reportContext.experimentId) ||
      workflow.experimentId;

    if (!id) {
      return;
    }

    var button = document.getElementById("btn-report-replay");

    if (button) {
      button.disabled = true;
      button.textContent = "VERIFYING…";
    }

    setState(
      "loading",
      "Verifying replay…",
      "POST /experiments/" + id + "/replay"
    );

    client
      .postExperimentReplay(id)
      .then(function (replay) {
        if (workflow.reportContext && workflow.reportContext.experimentId === id) {
          workflow.reportContext.replay = replay;
          renderReportFromContext();
        }

        if (button) {
          button.textContent = "VERIFY REPLAY";
          button.disabled = false;
        }

        if (!replay || replay.success !== true || replay.identical !== true ||
            replay.validated !== true) {
          setState("error", "Replay mismatch",
            (replay && (replay.error || replay.diff)) || "The replay did not verify the recorded result.");
        } else if (replay.orderedTraceVerified !== true) {
          setState("success", "Replay metrics matched",
            "Ordered trace verification is unavailable for this record.");
        } else {
          setState("success", "Replay verified", "The replay matched the saved result and ordered trace.");
        }
      })
      .catch(function (error) {
        if (button) {
          button.textContent = "VERIFY REPLAY";
          button.disabled = false;
        }

        setState(
          "error",
          "Replay failed",
          error && error.message
            ? error.message
            : "The replay request failed."
        );
      });
  }

  function expandReport(expand) {
    var container = document.getElementById("report-container");

    if (!container || !container.querySelectorAll) {
      return;
    }

    var sections = container.querySelectorAll(".report-section");

    for (var i = 0; i < sections.length; i++) {
      sections[i].className =
        "report-section" + (expand ? " open" : " collapsed");

      var header = sections[i].querySelector
        ? sections[i].querySelector(".report-section-header")
        : null;

      if (header) {
        header.setAttribute("aria-expanded", expand ? "true" : "false");
      }
    }
  }

  /*
   * ---------------------------------------------------------------
   * WORKLOAD TABLE
   * ---------------------------------------------------------------
   */

  function renderWorkloadTable() {
    var container = document.getElementById("workload-table-container");
    var badge = document.getElementById("task-count-badge");

    if (!container) return;

    container.textContent = "";

    // Update task count badge
    if (badge) {
      badge.textContent = window.__inlineWorkload.length + " TASKS";
    }

    // Use the renderer from render.js
    var R = window.AhsRender;
    if (R && typeof R.renderWorkloadTable === "function") {
      var fragment = R.renderWorkloadTable(window.__inlineWorkload, deleteTask);
      container.appendChild(fragment);
    } else {
      // Fallback if renderer not available
      var empty = document.createElement("div");
      empty.className = "empty-state";
      empty.textContent = "Renderer not available.";
      container.appendChild(empty);
    }
  }

  /*
   * ---------------------------------------------------------------
   * WORKLOAD SUMMARY
   * ---------------------------------------------------------------
   */

  function renderWorkloadSummary() {
    var container = document.getElementById("workload-summary-container");
    if (!container) return;

    container.textContent = "";

    if (window.__inlineWorkload.length === 0) {
      var empty = document.createElement("div");
      empty.className = "empty-state";
      empty.textContent = "Create tasks to see the workload summary.";
      container.appendChild(empty);
      return;
    }

    var tasks = window.__inlineWorkload;
    var coresEl = document.getElementById("input-cores");
    var cores = coresEl ? parseInt(coresEl.value, 10) || 1 : 1;

    var totalCpu = 0;
    var totalIo = 0;
    tasks.forEach(function (t) {
      (t.phases || []).forEach(function (p) {
        if (p.type === "CPU") totalCpu += p.duration;
        if (p.type === "IO") totalIo += p.duration;
      });
    });

    // Engine utilization convention: U = sum(C_i / T_i) over periodic tasks.
    // A partial periodic task set has no engine utilization; say so instead of
    // substituting a different metric.
    var taskUtilization = 0;
    var utilizationAvailable = tasks.length > 0;

    tasks.forEach(function (t) {
      if (t.period !== null && t.period > 0) {
        taskUtilization += M.taskDemand(t).cpu / t.period;
      } else {
        utilizationAvailable = false;
      }
    });

    var hasPeriodic = tasks.some(function (t) { return t.period !== null && t.period > 0; });
    var isMulticore = cores > 1;

    var items = [
      { label: "Tasks", value: tasks.length, source: "INPUT" },
      { label: "Cores", value: cores, source: "INPUT" },
      { label: "Total CPU Demand", value: totalCpu, source: "DERIVED" },
      { label: "Total I/O Demand", value: totalIo, source: "DERIVED" },
      {
        label: "CPU / I/O Ratio",
        value: totalIo > 0 ? (totalCpu / totalIo).toFixed(2) : "∞",
        source: "DERIVED"
      },
      {
        label: "Task Utilization (ΣC/T)",
        value: utilizationAvailable
          ? (taskUtilization * 100).toFixed(2) + "%"
          : M.NA,
        source: "DERIVED"
      },
      {
        label: "Capacity Used (" + cores + " core" + (cores === 1 ? "" : "s") + ")",
        value: utilizationAvailable
          ? ((taskUtilization / cores) * 100).toFixed(2) + "%"
          : M.NA,
        source: "DERIVED"
      },
      {
        label: "Workload Type",
        value: (hasPeriodic ? "REAL-TIME " : "") + (isMulticore ? "MULTICORE" : "SINGLE-CORE"),
        source: "INPUT"
      }
    ];

    items.forEach(function (item) {
      var card = document.createElement("div");
      card.className = "kpi-card";

      var label = document.createElement("span");
      label.className = "kpi-label";
      label.textContent = item.label;

      var value = document.createElement("span");
      value.className = "kpi-value";
      value.textContent = item.value;

      var source = document.createElement("span");
      source.className = "kpi-source";
      source.textContent = item.source;

      card.appendChild(label);
      card.appendChild(value);
      card.appendChild(source);
      container.appendChild(card);
    });
  }

  /*
   * ---------------------------------------------------------------
   * CONFIGURATION STRIP
   * ---------------------------------------------------------------
   */

  function updateConfigStrip() {
    var workloadConfig = document.getElementById("config-workload");
    var schedulerConfig = document.getElementById("config-scheduler");
    var coresConfig = document.getElementById("config-cores");

    if (workloadConfig) {
      var count = window.__inlineWorkload.length;
      workloadConfig.textContent = count + " task" + (count !== 1 ? "s" : "");
    }

    if (schedulerConfig) {
      if (readAutoSelection()) {
        schedulerConfig.textContent = "Automatic \u2014 highest measured rank";
      } else {
        var schedEl = document.getElementById("input-scheduler");
        var sched = schedEl && schedEl.value;
        schedulerConfig.textContent = sched ? M.schedulerLabel(sched) + " \u2192 " + sched : "Choose a manual scheduler";
      }
    }

    if (coresConfig) {
      var coresEl = document.getElementById("input-cores");
      coresConfig.textContent =
        coresEl && String(coresEl.value).trim() !== ""
          ? coresEl.value
          : "2";
    }
  }

  /*
   * ---------------------------------------------------------------
   * FORM PAYLOAD
   * ---------------------------------------------------------------
   */

  /*
   * ---------------------------------------------------------------
   * SCHEDULER QUANTUM VISIBILITY
   * ---------------------------------------------------------------
   */

  function bindQuantumToggle() {
    var selector = document.getElementById("input-scheduler");
    var quantumField = document.getElementById("input-quantum");

    if (!selector || !quantumField) return;

    function toggleQuantum() {
      quantumField.hidden = !readAutoSelection() && selector.value !== "rr";
    }

    if (selector.addEventListener) {
      selector.addEventListener("change", toggleQuantum);
    } else if (selector.attachEvent) {
      selector.attachEvent("onchange", toggleQuantum);
    }

    toggleQuantum();
  }

  /*
   * ---------------------------------------------------------------
   * HEALTH
   * ---------------------------------------------------------------
   */

  function checkHealth(onReady) {
    var pill = document.getElementById("server-status");
    var text = document.getElementById("server-status-text");

    if (!pill || !text) return Promise.resolve(false);

    return client
      .getHealth()
      .then(function (health) {
        var online = health && health.status === "ok";

        pill.setAttribute("data-state", online ? "ok" : "error");
        text.textContent = online ? "API: online" : "API: error";
        state.apiOnline = online;

        var navApi = document.getElementById("nav-api-status");
        if (navApi) navApi.textContent = online ? "online" : "error";

        if (footerApi) {
          footerApi.textContent = "API: " + (online ? "online" : "error") +
            " (health status: " + (health && health.status ? health.status : "unknown") + ")";
        }

        if (runButton) runButton.disabled = false;

        if (online && typeof onReady === "function") onReady();

        return online;
      })
      .catch(function (error) {
        pill.setAttribute("data-state", "error");
        text.textContent = "API: offline";
        state.apiOnline = false;

        var navApi = document.getElementById("nav-api-status");
        if (navApi) navApi.textContent = "offline";

        if (footerApi) footerApi.textContent = "API: offline";

        if (runButton) runButton.disabled = false;

        setState("error", "API offline",
          error && error.message ? error.message : "Could not reach the AHS-RTOS API.");

        return false;
      });
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULER CATALOG
   * ---------------------------------------------------------------
   */

  function refreshSchedulerCatalogFromServer() {
    return client
      .getSchedulers()
      .then(function (response) {
        var catalog = Array.isArray(response)
          ? response
          : response && Array.isArray(response.schedulers)
            ? response.schedulers
            : [];

        if (response && Array.isArray(response.advanced)) catalog = catalog.concat(response.advanced);

        if (catalog.length) {
          M.refreshSchedulers(catalog);
        }
        populateSchedulerSelects();
      })
      .catch(function () {});
  }

  // Local fallback mirror of the public scheduler catalog. GET /schedulers
  // remains authoritative; this list only keeps the selects usable when the
  // catalog request fails. G-EDF is advertised by the engine as "gedf".
  var FALLBACK_SCHEDULERS = [
    "fcfs",
    "sjf",
    "priority",
    "rr",
    "rr4",
    "dqrr",
    "edf",
    "rm",
    "gedf",
    "adaptive",
    "hybrid",
    "balanced-hybrid",
    "lowestid"
  ];

  function populateSchedulerSelects() {
    var schedulerIds = M.supportedSchedulers();

    if (!schedulerIds || schedulerIds.length === 0) {
      schedulerIds = FALLBACK_SCHEDULERS;
    }

    var selects = ["input-scheduler", "input-schedulers-compare", "input-benchmark-schedulers"];

    selects.forEach(function (id) {
      var select = document.getElementById(id);
      if (!select) return;

      var isComparison = id === "input-schedulers-compare";
      var isBenchmark = id === "input-benchmark-schedulers";
      var benchmarkDefaults = isBenchmark ? new Set(Array.from(select.options || [])
        .filter(function (option) { return option.selected; })
        .map(function (option) { return option.value; })) : null;
      var currentValue = select.value;

      while (select.firstChild) {
        select.removeChild(select.firstChild);
      }

      if (!isComparison && !isBenchmark) {
        var placeholder = document.createElement("option");
        placeholder.value = "";
        placeholder.selected = !schedulerIds.includes(currentValue);
        placeholder.textContent = "Choose a manual scheduler";
        select.appendChild(placeholder);
      }
      schedulerIds.forEach(function (schedId) {
        var option = document.createElement("option");
        option.value = schedId;
        option.textContent = M.schedulerLabel(schedId) || schedId;

        if (isBenchmark) {
          option.selected = benchmarkDefaults.has(schedId);
        } else if (isComparison) {
          // The comparison lab evaluates every public scheduler by default
          // so the winner is selected from the complete measured set.
          option.selected = true;
        } else if (
          currentValue && schedId === currentValue
        ) {
          option.selected = true;
        }

        select.appendChild(option);
      });

      if (!isComparison && !isBenchmark) {
        select.value = schedulerIds.includes(currentValue) ? currentValue : "";
      }
    });
  }

  /*
   * ---------------------------------------------------------------
   * NAV LABELS
   * ---------------------------------------------------------------
   */

  function publicSchedulerId(mode) {
    if (
      mode === "phase16" ||
      mode === "phase17" ||
      mode === "g-edf" ||
      mode === "global-edf" ||
      mode === "G-EDF"
    ) {
      return "gedf";
    }
    if (mode === "phase15") return "balanced-hybrid";
    return mode;
  }

  function recordedSelection(raw) {
    var mode = publicSchedulerId(raw.mode);
    return ["adaptive", "hybrid", "balanced-hybrid"].includes(mode)
      ? mode : publicSchedulerId(raw.scheduler || raw.mode);
  }

  function updateNavLabels(raw) {
    var modeEl = document.getElementById("experiment-mode-badge");
    var navExp = document.getElementById("nav-current-experiment");
    var simulatorMode = document.getElementById("simulator-mode");

    var resolved = raw ? publicSchedulerId(raw.mode || raw.scheduler) : null;
    var label = resolved ? M.schedulerLabel(resolved) : null;
    var expId = raw ? raw.experiment_id : null;

    if (modeEl) {
      modeEl.textContent = label ? label.toUpperCase() : "NO EXPERIMENT";
    }

    if (navExp) {
      if (expId && label) {
        navExp.textContent = expId + " " + label;
      } else if (expId) {
        navExp.textContent = expId;
      } else {
        navExp.textContent = label || "idle";
      }
    }

    if (simulatorMode) {
      simulatorMode.textContent = label ? label.toUpperCase() + " \u2014 REPLAY" : "NO DATA";
    }

    if (raw) {
      var publicId = resolved;
      var workloadConfig = document.getElementById("config-workload");
      var schedulerConfig = document.getElementById("config-scheduler");
      var coresConfig = document.getElementById("config-cores");

      if (workloadConfig && raw.workload) {
        var taskCount = raw.workload.task_count;
        if (typeof taskCount === "number") {
          workloadConfig.textContent =
            taskCount + " task" + (taskCount !== 1 ? "s" : "");
        }
      }

      if (schedulerConfig && publicId) {
        var engineLabel = M.schedulerLabel(raw.scheduler);
        schedulerConfig.textContent = label === engineLabel ? label : label + " \u2192 " + engineLabel;
      }

      if (coresConfig && typeof raw.core_count === "number") {
        coresConfig.textContent = String(raw.core_count);
      }
    }
  }

  /*
   * ---------------------------------------------------------------
   * VIEW RENDERING
   * ---------------------------------------------------------------
   */

  function clearViews() {
    Object.keys(VIEWS).forEach(function (id) {
      var holder = document.getElementById(id);
      if (holder) holder = holder.querySelector(VIEWS[id].container) || holder;
      if (holder) holder.textContent = "";
    });
  }

  function clearCurrentResult() {
    var overviewStatus = document.getElementById("overview-result-status");
    if (overviewStatus) overviewStatus.textContent = "WAITING";

    var finalVerdict = document.getElementById("final-verdict");
    if (finalVerdict) finalVerdict.textContent = "WAITING";

    var coreStatus = document.getElementById("core-system-status");
    if (coreStatus) coreStatus.textContent = "WAITING";
  }

  function renderAll(raw) {
    Object.keys(VIEWS).forEach(function (id) {
      var entry = VIEWS[id];
      var holder = document.getElementById(id);
      if (holder) holder = holder.querySelector(VIEWS[id].container) || holder;

      if (!holder || !entry) return;

      try {
        var modelData = entry.model ? entry.model(raw) : null;
        holder.textContent = "";
        holder.appendChild(entry.render(modelData));
      } catch (error) {
        console.warn("Render failed for " + id, error);
      }
    });
  }

  /*
   * ---------------------------------------------------------------
   * LAB PANELS (EVENT CONSOLE / TASK LANES / DECISION / HISTORY)
   * ---------------------------------------------------------------
   */

  function decisionCards(raw, comparison) {
    var classification = M.classifyWorkload(raw);
    var flow = M.normalizeDecisionFlow(raw);
    var engineAdaptive = M.normalizeAdaptive(raw);

    var cards = [];
    var classLabels = classification.labels || [];
    var classReason = classification.note || "";

    if (classification.rationale && classification.rationale.length > 0) {
      classReason = classReason + " " + classification.rationale.join(" ");
    }

    var engineClass =
      engineAdaptive && engineAdaptive.classification &&
      engineAdaptive.classification.type !== M.NA
        ? engineAdaptive.classification
        : null;

    if (engineClass) {
      var engineClassDetail =
        "Core engine classification computed from the actual task set";
      if (classification.facts && classification.facts.taskCount !== null) {
        engineClassDetail += " (" + classification.facts.taskCount + " task" +
          (classification.facts.taskCount === 1 ? "" : "s") + ")";
      }
      engineClassDetail += ".";
      if (engineClass.computeMix !== M.NA) {
        engineClassDetail += " Compute mix: " + engineClass.computeMix + ".";
      }
      if (engineClass.cpuIoRatio !== null) {
        engineClassDetail += " CPU/I/O ratio: " +
          M.formatNumber(engineClass.cpuIoRatio, 3) + ".";
      }
      if (engineClass.utilization !== null) {
        engineClassDetail += " Single-CPU utilisation: " +
          M.formatRatio(engineClass.utilization, 3) + " (sum C/T).";
      }
      if (engineClass.realTimePresent) {
        engineClassDetail += " Real-time attributes present.";
      }
      if (engineClass.periodicPresent) {
        engineClassDetail += " Periodic attributes present.";
      }
      cards.push({
        label: "ENGINE CLASSIFICATION",
        value: engineClass.type,
        reason: engineClassDetail
      });
      cards.push({
        label: "WORKLOAD CLASS (HEURISTIC)",
        value: classification.type || M.NA,
        reason: classReason
      });
    } else {
      cards.push({
        label: "WORKLOAD CLASS",
        value: classification.type || M.NA,
        reason: classReason
      });
    }

    var workloadProfile = raw && raw.workload && raw.workload.classification;
    if (workloadProfile && Array.isArray(workloadProfile.tasks)) {
      cards.push({
        label: "DEADLINE CLASSES",
        value: workloadProfile.hard_real_time + " hard, " + workloadProfile.soft_real_time + " soft",
        reason: workloadProfile.tasks.map(function (task) {
          return "T" + task.task_id + " " + task.compute_mix + " / " + task.deadline_class;
        }).join(", ")
      });
    }

    var realTimeValue = classLabels.indexOf("PERIODIC REAL-TIME PROFILE") !== -1
      ? "PERIODIC REAL-TIME"
      : classLabels.indexOf("REAL-TIME PROFILE") !== -1
        ? "REAL-TIME"
        : M.NA;

    if (workloadProfile && workloadProfile.valid === true) {
      realTimeValue = workloadProfile.deadlines === 0 ? "GENERAL"
        : workloadProfile.periodic_deadlines === workloadProfile.task_count ? "PERIODIC REAL-TIME"
        : workloadProfile.deadlines === workloadProfile.task_count ? "REAL-TIME" : "MIXED";
    } else if (engineClass) {
      realTimeValue = engineClass.periodicPresent
        ? "PERIODIC REAL-TIME"
        : engineClass.realTimePresent
          ? "REAL-TIME"
          : "NOT REAL-TIME";
    }

    cards.push({
      label: "REAL-TIME PROFILE",
      value: realTimeValue,
      reason:
        realTimeValue === M.NA
          ? "No engine workload classification was recorded for this experiment."
          : "Real-time attributes reported by the engine workload classification."
    });

    if (engineAdaptive && engineAdaptive.recommendation &&
        engineAdaptive.recommendation.scheduler !== M.NA) {
      cards.push({
        label: "ENGINE HEURISTIC",
        value: M.schedulerLabel(engineAdaptive.recommendation.scheduler),
        reason: engineAdaptive.recommendation.reason !== M.NA
          ? engineAdaptive.recommendation.reason
          : "Formula-based recommendation returned by the engine."
      });
    }

    var schedulerReason = "The engine executed with the scheduler requested in the experiment.";

    if (flow && flow.recommendation && flow.selectedScheduler) {
      if (flow.selectedScheduler === flow.recommendation) {
        schedulerReason =
          "The engine classified the workload and selected " +
          M.schedulerLabel(flow.recommendation) +
          " by formula before execution.";
      } else {
        schedulerReason =
          "The engine recorded a recommendation of " +
          M.schedulerLabel(flow.recommendation) +
          "; the experiment executed with the requested scheduler.";
      }
    }

    var selectedPolicy = comparison && comparison.selected || recordedSelection(raw);
    cards.push({
      label: "SELECTED SCHEDULER",
      value: M.schedulerLabel(selectedPolicy),
      reason: comparison && comparison.automatic ? comparison.reasons.join(" ") : schedulerReason
    });

    if (comparison && comparison.rows && comparison.rows.length) {
      var evaluated = comparison.rows.filter(function (row) {
        return row.evaluable;
      });
      var leaderValue = M.NA;
      var leaderReason =
        "No evaluable scheduler runs are recorded for this workload.";

      if (comparison.winner && comparison.tie) {
        leaderValue = M.schedulerLabel(comparison.winner);
        leaderReason = comparison.reasons[0];
      } else if (comparison.winner) {
        leaderValue = M.schedulerLabel(comparison.winner);
        leaderReason =
          "Best measured result across " + evaluated.length +
          " evaluated schedulers (deadline misses, turnaround, response, " +
          "elapsed ticks and CPU starts).";
      } else if (comparison.tie) {
        leaderValue = "Tie";
        leaderReason =
          "The evaluated schedulers did not separate on the measured " +
          "engine metrics; no measured preference is claimed.";
      }

      var selectedRow = evaluated.filter(function (row) {
        return row.scheduler === selectedPolicy;
      })[0];

      if (selectedRow) {
        leaderReason += " Selected " +
          M.schedulerLabel(selectedRow.scheduler) + " recorded " +
          selectedRow.deadlineMisses + " assessed deadline miss(es), " +
          selectedRow.completed + "/" + selectedRow.taskCount +
          " completed, and elapsed time " + selectedRow.totalTime + ".";
      }

      cards.push({
        label: "MEASURED COMPARISON",
        value: leaderValue,
        reason: leaderReason
      });
    }

    var feasibility = classification.engine && classification.engine.feasibility;

    cards.push({
      label: "FEASIBILITY",
      value: feasibility || M.NA,
      reason: feasibility
        ? "Analytical verdict returned by the feasibility check; distinct from the execution result."
        : "No feasibility verdict was returned for this run mode."
    });

    return cards;
  }

  function renderDecisionBoard(raw, comparison) {
    var decisionHost = document.getElementById("decision-board-host");
    if (!decisionHost) return;
    decisionHost.textContent = "";
    decisionHost.appendChild(
      R.renderDecisionBoard(decisionCards(raw, comparison))
    );
  }

  function renderLabPanels(raw) {
    var eventStream = document.getElementById("event-stream");
    var eventStatus = document.getElementById("event-stream-status");

    if (eventStream) {
      eventStream.textContent = "";
      eventStream.appendChild(R.renderEventConsole(M.buildExecutionEvents(raw)));
    }

    if (eventStatus) eventStatus.textContent = "REPLAY \u2014 RECORDED RESULT";

    var taskStates = document.getElementById("task-states");
    var taskStateStatus = document.getElementById("task-state-status");

    if (taskStates) {
      taskStates.textContent = "";
      taskStates.appendChild(R.renderTaskLanes({
        tasks: M.normalizeTaskExecution(raw),
        totalTime: M.normalizeTimeline(raw).totalTime
      }));
    }

    if (taskStateStatus) taskStateStatus.textContent = "AUTHORITATIVE LIFECYCLE";

    var taskPoolCards = document.getElementById("task-pool-cards");
    if (taskPoolCards) {
      taskPoolCards.textContent = "";
      taskPoolCards.appendChild(R.renderTaskPool(raw));
    }

    var readyQueueStrip = document.getElementById("ready-queue-strip");
    if (readyQueueStrip) {
      readyQueueStrip.textContent = "";
      readyQueueStrip.appendChild(R.renderReadyQueue(raw));
    }

    var taskPoolStatus = document.getElementById("task-pool-status");
    if (taskPoolStatus) {
      var consoleModel = M.buildExecutionEvents(raw);
      taskPoolStatus.textContent = consoleModel.executed
        ? (consoleModel.events.length > 0 &&
            consoleModel.events.some(function (e) { return e.source === "execution.events"; })
              ? "AUTHORITATIVE EVENT STREAM"
              : "RECONSTRUCTED LIFECYCLE")
        : "EXECUTION SKIPPED";
    }

    var simulationClock = document.getElementById("simulation-clock");
    if (simulationClock) {
      simulationClock.textContent = "T=" + String(M.normalizeTimeline(raw).totalTime);
    }

    renderDecisionBoard(
      raw,
      workflow.reportContext && workflow.reportContext.comparison
        ? workflow.reportContext.comparison
        : null
    );

    // The configuration strip belongs to the workload editor, not to the
    // last rendered experiment.  It is refreshed by updateConfigStrip() from
    // the current draft so a background or historical result cannot make the
    // editor claim a configuration the user did not enter.
  }

  /*
   * ---------------------------------------------------------------
   * HISTORY
   * ---------------------------------------------------------------
   */

  function addHistoryEntry(raw, name) {
    if (!window.__ahsHistory) window.__ahsHistory = [];

    state.historyCounter++;

    window.__ahsHistory.push({
      id: state.historyCounter,
      name: name || "Run " + state.historyCounter,
      raw: raw,
      timestamp: new Date().toISOString()
    });

    renderHistory();
  }

  function renderHistory() {
    var history = document.getElementById("experiment-history");
    if (!history) return;

    var entries = window.__ahsHistory || [];
    history.textContent = "";

    var heading = document.createElement("strong");
    heading.textContent = "EXECUTION HISTORY (" + entries.length + ")";
    history.appendChild(heading);
    history.appendChild(R.renderHistory(entries));
    bindHistoryViewButtons();
  }

  function bindHistoryViewButtons() {
    var history = document.getElementById("experiment-history");
    if (!history) return;

    var buttons = history.querySelectorAll("[data-history-view]");
    for (var i = 0; i < buttons.length; i++) {
      var button = buttons[i];
      if (button.__historyBound) continue;
      button.__historyBound = true;

      button.addEventListener("click", function () {
        var index = Number(this.getAttribute("data-history-view"));
        var entries = window.__ahsHistory || [];
        var entry = entries[index - 1];
        if (!entry || !entry.raw) return;
        if (entry.raw.experiment_id) openSavedExperiment(entry.raw.experiment_id);
      });
    }
  }

  /*
   * ---------------------------------------------------------------
   * EXPERIMENT EXECUTION
   * ---------------------------------------------------------------
   */

  function showResult(raw, name, options) {
    options = options || {};

    state.lastRaw = raw;
    window.__lastAhsRaw = raw;

    renderAll(raw);

    try { R.buildReplayFromRaw(raw); } catch (e) { console.warn("Replay init failed", e); }
    bindReplayControlsOnce();
    bindReplayConsole();
    try { R.replayReset(); } catch (e) { console.warn("Replay reset failed", e); }

    var responseState = M.stateOf(raw);

    if (responseState === "empty") {
      setState("empty", "No experiment data", "The workload produced no execution data.");
    } else {
      setState("success", "Experiment complete", "Rendered from the authoritative API response.");
    }

    workflow.reportContext = reportContextFor(raw, {
      snapshot: options.snapshot,
      experimentId:
        options.experimentId ||
        raw.experiment_id ||
        null,
      status: options.status || "COMPLETED",
      error: options.error || null,
      validation: options.validation,
      comparison: options.comparison,
      trialQuantum: options.trialQuantum,
      replay: options.replay || null,
      startedAt: options.startedAt,
      finishedAt: options.finishedAt,
      durationMs: options.durationMs
    });

    if (options.manual || options.adopt) {
      workflow.experimentId = workflow.reportContext.experimentId || workflow.experimentId;
    }

    renderLabPanels(raw);
    renderReportFromContext();
    renderAnalysisMeasurements(workflow.reportContext);

    if (options.addHistory !== false) {
      try { addHistoryEntry(raw, name || raw.experiment_id || null); } catch (e) { console.warn("History update failed", e); }
    }

    try { updateNavLabels(raw); } catch (e) { console.warn("Nav update failed", e); }

    try { R.replayReset(); R.startReplay(); } catch (e) { console.warn("Replay start failed", e); }

    updateWorkflowUI();

    setActiveArea(options.area || (options.manual ? "results" : "execution"));
  }

  /*
   * ---------------------------------------------------------------
   * COMPARISON LAB
   * ---------------------------------------------------------------
   */

  function bindMeasureSchedulers(container, context) {
    var compare = container.querySelector("[data-measure-report]");
    if (compare) compare.addEventListener("click", function () {
      runComparison(true);
    });
  }

  function renderAnalysisMeasurements(context, pending) {
    var host = document.getElementById("analysis-container");
    if (!host) return;
    var section = document.createElement("div");
    section.id = "analysis-measured-comparison";
    section.style.gridColumn = "1 / -1";
    section.appendChild(R.renderSchedulerAnalysis(context, pending));
    host.textContent = "";
    host.appendChild(section);
    bindMeasureSchedulers(section, context);
  }

  function recordedRequest(raw) {
    var tasks = raw.workload && raw.workload.tasks || [];
    return {
      // Re-evaluate the recorded mode, which may delegate to another policy.
      scheduler: publicSchedulerId(raw.mode || raw.scheduler),
      cores: raw.core_count,
      quantum: raw.quantum,
      workload: {tasks: tasks.map(function (task) {
        return {id: task.id, arrival: task.arrival, deadline: task.deadline, period: task.period,
          priority: task.priority, wcet: task.wcet, criticality: task.criticality, phases: task.phases};
      })}
    };
  }

  function setComparisonControls(running) {
    state.comparing = running;
    var run = document.getElementById("btn-run-comparison");
    var cancel = document.getElementById("btn-cancel-comparison");
    if (run) run.disabled = running;
    if (cancel) cancel.hidden = !running;
  }

  function paintComparison(comparison, message) {
    var panel = document.getElementById("comparison-container");
    var status = document.getElementById("comparison-status");
    if (panel) {
      panel.textContent = "";
      panel.appendChild(comparison ? R.renderComparison(comparison) :
        R.emptyNote(message || "Submit a workload or open a saved experiment.", "NO COMPARISON RESULTS"));
    }
    if (status) status.textContent = message || "";
  }

  function cancelComparison(restore) {
    var session = state.comparisonRun;
    state.comparisonRun = null;
    setComparisonControls(false);
    if (!restore || !session) return;
    var previous = state.comparisonOwner === session.owner ? state.comparison : null;
    paintComparison(previous, "Comparison cancelled. Choose schedulers and run again.");
    if (session.context && workflow.reportContext === session.context) renderAnalysisMeasurements(session.context);
  }

  function clearActiveResult() {
    state.openRequest++;
    cancelComparison(false);
    state.lastRaw = null;
    window.__lastAhsRaw = null;
    state.comparison = null;
    state.comparisonOwner = null;
    clearReport();
    clearCurrentResult();
    clearViews();
    R.clearReplay();
    ["event-stream", "task-states", "task-pool-cards", "ready-queue-strip", "decision-board-host"].forEach(function (id) {
      var node = document.getElementById(id);
      if (node) node.textContent = "";
    });
    ["event-stream-status", "task-state-status", "task-pool-status"].forEach(function (id) {
      var status = document.getElementById(id);
      if (status) status.textContent = "WAITING";
    });
    updateNavLabels(null);
    var clock = document.getElementById("simulation-clock");
    if (clock) clock.textContent = "T=0";
    paintComparison(null, workflow.snapshot ? "Ready to compare the submitted workload." : "");
  }

  function runComparison(allPolicies) {
    if (state.running || state.comparing) return;

    var selector = document.getElementById("input-schedulers-compare");
    var status = document.getElementById("comparison-status");
    if (!selector) return;

    var context = workflow.reportContext && !workflow.reportContext.error ? workflow.reportContext : null;
    var recorded = context && context.raw;
    var owner = workflow.snapshot || context;
    var base = workflow.snapshot ? workflow.snapshot.request : recorded && recordedRequest(recorded);
    if (!base || !base.workload.tasks.length) {
      paintComparison(null, "Submit a workload or open a saved experiment to compare schedulers.");
      return;
    }

    var options = Array.from(selector.options || []);
    var schedulers = options.filter(function (option) {
      return allPolicies || option.selected;
    }).map(function (option) { return option.value; });
    if (!schedulers.length) {
      if (status) status.textContent = "Select at least one scheduler.";
      return;
    }

    var previous = state.comparisonOwner === owner ? state.comparison : null;
    if (allPolicies && previous && previous.completeCatalog) {
      paintComparison(previous, previous.rows.length + " RUNS COMPLETED");
      return;
    }

    var session = { owner: owner, context: context };
    state.comparisonRun = session;
    setComparisonControls(true);
    paintComparison(null, "Measuring scheduler runs…");
    if (context && allPolicies) renderAnalysisMeasurements(context, true);

    var runs = [];
    function runNext(index) {
      if (state.comparisonRun !== session) return;
      if (index === schedulers.length) {
        finishComparison();
        return;
      }

      var scheduler = schedulers[index];
      var payload = {scheduler: scheduler, cores: base.cores, workload: base.workload};
      var trialQuantum = workflow.snapshot && workflow.snapshot.automatic
        ? workflow.snapshot.trialQuantum : (context && context.trialQuantum) || base.quantum;
      if (scheduler === "rr" && trialQuantum > 0) payload.quantum = trialQuantum;

      if (recorded && scheduler === publicSchedulerId(recorded.mode || recorded.scheduler) &&
          (scheduler !== "rr" || (payload.quantum || 2) === recorded.quantum) &&
          recorded.execution && !recorded.execution.skipped) {
        runs.push({scheduler: scheduler, raw: recorded});
        runNext(index + 1);
        return;
      }

      if (status) status.textContent = "RUNNING " + M.schedulerLabel(scheduler) + " (" + (index + 1) + "/" + schedulers.length + ")";
      client.compareRun(payload).then(function (raw) {
        runs.push({scheduler: scheduler, raw: raw});
        runNext(index + 1);
      }, function (error) {
        runs.push({scheduler: scheduler, error: true, message: error.message || String(error)});
        runNext(index + 1);
      });
    }

    function finishComparison() {
      state.comparisonRun = null;
      setComparisonControls(false);
      var aggregated = M.aggregateComparison(runs);
      aggregated.selected = recorded ? recordedSelection(recorded) : null;
      aggregated.experimentId = recorded && recorded.experiment_id;
      aggregated.completeCatalog = schedulers.length === options.length &&
        aggregated.rows.every(function (row) { return row.evaluable; });

      // Retain a full comparison for Analysis when Compare reruns a subset.
      if (aggregated.completeCatalog || !previous || !previous.completeCatalog) {
        state.comparisonOwner = owner;
        state.comparison = aggregated;
        if (context && workflow.reportContext === context) {
          context.comparison = aggregated;
          renderReportFromContext();
          renderAnalysisMeasurements(context);
          renderDecisionBoard(context.raw, aggregated);
        }
      }

      var evaluated = aggregated.rows.filter(function (row) { return row.evaluable; }).length;
      var summary = evaluated + " OF " + runs.length + " RUNS COMPLETED";
      if (aggregated.winner) summary += " · RECOMMENDED: " + M.schedulerLabel(aggregated.winner);
      paintComparison(aggregated, summary);
      if (workflow.phase === "SUBMITTED" && (activeArea === "analysis" || activeArea === "execution")) {
        executeWorkflow(activeArea);
      }
    }

    runNext(0);
  }

  /*
   * ---------------------------------------------------------------
   * BENCHMARK CENTER (Phase 23)
   * ---------------------------------------------------------------
   */

  var B = window.AhsBenchmark;

  function getBenchmarkFormPayload() {
    var profilesEl = document.getElementById("input-benchmark-profiles");
    var schedulersEl = document.getElementById("input-benchmark-schedulers");
    var coresEl = document.getElementById("input-benchmark-cores");
    var seedsEl = document.getElementById("input-benchmark-seeds");
    var tasksEl = document.getElementById("input-benchmark-tasks");
    var repsEl = document.getElementById("input-benchmark-reps");
    var utilEl = document.getElementById("input-benchmark-util");
    var idEl = document.getElementById("input-benchmark-id");

    function selectedValues(select) {
      var out = [];
      if (!select || !select.options) return out;
      for (var i=0;i<select.options.length;i++) if (select.options[i].selected) out.push(select.options[i].value);
      return out;
    }
    function parseInteger(text) {
      var value = text.trim();
      return /^[+-]?\d+$/.test(value) ? Number(value) : NaN;
    }
    function parseCommaInts(text) {
      return text.trim() ? text.split(",").map(parseInteger) : [];
    }

    var payload = {};
    var profiles = selectedValues(profilesEl);
    if (profiles.length > 0) payload.profiles = profiles;
    var schedulers = selectedValues(schedulersEl);
    if (schedulers.length > 0) payload.schedulers = schedulers;
    if (coresEl) {
      var cores = parseCommaInts(coresEl.value);
      if (cores.length > 0) payload.cores = cores;
    }
    if (seedsEl) {
      var seeds = parseCommaInts(seedsEl.value);
      if (seeds.length > 0) payload.seeds = seeds;
    }
    if (tasksEl && tasksEl.value.trim()) payload.task_count = parseInteger(tasksEl.value);
    if (repsEl && repsEl.value.trim()) payload.repetitions = parseInteger(repsEl.value);
    if (utilEl && utilEl.value.trim()) payload.utilization_target = Number(utilEl.value);
    if (idEl && idEl.value.trim() !== "") payload.benchmark_id = idEl.value.trim();
    return payload;
  }

  function validateBenchmarkPayload(payload) {
    var errors = [];
    if (!payload.profiles || payload.profiles.length === 0) errors.push({ field: "profiles", message: "Select at least one profile." });
    if (!payload.schedulers || payload.schedulers.length === 0) errors.push({ field: "schedulers", message: "Select at least one scheduler." });
    if (!payload.cores || payload.cores.some(function (value) {
      return !Number.isInteger(value) || value < 1 || value > 64;
    })) errors.push({ field: "cores", message: "Enter whole core counts from 1 to 64." });
    if (!payload.seeds || payload.seeds.some(function (value) {
      return !Number.isInteger(value) || value < -2147483648 || value > 2147483647;
    })) errors.push({ field: "seeds", message: "Enter signed 32-bit integer seeds." });
    ["task_count", "repetitions"].forEach(function (field) {
      var value = payload[field];
      if (value !== undefined && (!Number.isInteger(value) || value < 1 || value > 100)) {
        errors.push({ field: field, message: "Enter a whole number from 1 to 100." });
      }
    });
    var util = payload.utilization_target;
    if (util !== undefined && (!Number.isFinite(util) || util <= 0 || util > 100)) {
      errors.push({ field: "utilization_target", message: "Enter a positive number up to 100." });
    }
    return { valid: errors.length===0, errors: errors };
  }

  function showBenchmarkErrors(validation) {
    var el = document.getElementById("benchmark-form-errors");
    if (!el) return;
    el.textContent = "";
    if (!validation || validation.valid) { el.hidden = true; return; }
    el.hidden = false;
    var heading = document.createElement("strong");
    heading.textContent = "Benchmark configuration invalid:";
    el.appendChild(heading);
    var list = document.createElement("ul");
    validation.errors.forEach(function (e) { var li=document.createElement("li"); li.textContent=e.field+": "+e.message; list.appendChild(li); });
    el.appendChild(list);
  }

  function setBenchmarkStatus(text, stateName) {
    var badge = document.getElementById("benchmark-status-badge");
    var status = document.getElementById("benchmark-run-status");
    if (badge) { badge.textContent = text; badge.setAttribute("data-state", stateName||"idle"); }
    if (status) status.textContent = text;
  }

  function renderBenchmark(model) {
    var statusContainer = document.getElementById("benchmark-status-container");
    var profilesContainer = document.getElementById("benchmark-profiles-container");
    var rawContainer = document.getElementById("benchmark-raw-container");
    var compContainer = document.getElementById("benchmark-comparison-container");
    var validContainer = document.getElementById("benchmark-validation-container");
    var reproContainer = document.getElementById("benchmark-repro-container");
    var exportsContainer = document.getElementById("benchmark-exports-container");

    if (statusContainer) {
      statusContainer.textContent = "";
      statusContainer.appendChild(B.renderConfigSummary(model));
    }
    if (profilesContainer) {
      // profiles are fetched separately; if model available, reuse else empty
      profilesContainer.textContent = "";
      if (window.__benchmarkProfiles) profilesContainer.appendChild(B.renderProfiles(window.__benchmarkProfiles));
      else profilesContainer.appendChild(B.renderProfiles([]));
    }
    if (rawContainer) {
      rawContainer.textContent = "";
      rawContainer.appendChild(B.renderRawMetrics(model));
    }
    if (compContainer) {
      compContainer.textContent = "";
      compContainer.appendChild(B.renderComparison(model));
    }
    if (validContainer) {
      validContainer.textContent = "";
      validContainer.appendChild(B.renderValidation(model));
    }
    if (exportsContainer) {
      exportsContainer.textContent = "";
      exportsContainer.appendChild(B.renderExportLinks(model));
    }
    // repro container left for replay result
  }

  function runBenchmark() {
    if (state.benchmarkRunning) return;
    var payload = getBenchmarkFormPayload();
    var validation = validateBenchmarkPayload(payload);
    if (!validation.valid) { showBenchmarkErrors(validation); setBenchmarkStatus("VALIDATION FAILED", "error"); return; }
    showBenchmarkErrors({valid:true});
    state.benchmarkRunning = true;
    var btn = document.getElementById("btn-run-benchmark");
    if (btn) btn.disabled = true;
    setBenchmarkStatus("RUNNING — engine executing " + (payload.profiles.length * payload.schedulers.length * payload.cores.length * payload.seeds.length * (payload.repetitions||1)) + " runs…", "loading");
    setState("loading", "Benchmark running…", "The benchmark service is executing the real AHS-RTOS engine for each matrix cell.");

    client.postBenchmark(payload).then(function (raw) {
      state.benchmarkRunning = false;
      if (btn) btn.disabled = false;
      state.lastBenchmarkRaw = raw;
      window.__lastBenchmarkRaw = raw;
      var model = B.normalizeBenchmark(raw);
      setBenchmarkStatus("COMPLETE — " + model.benchmarkId + " (" + model.summary.validRuns + "/" + model.summary.totalRuns + " valid)", "success");
      setState("success", "Benchmark complete", "Rendered from authoritative benchmark API response.");
      renderBenchmark(model);
      // add to history
      window.__benchmarkHistory = window.__benchmarkHistory || [];
      window.__benchmarkHistory.push({ id: model.benchmarkId, raw: raw, time: new Date().toISOString() });
      renderBenchmarkHistory();
      // auto-show benchmark area
      setActiveArea("benchmark");
      // also auto-trigger replay verification for first cell
      return client.postBenchmarkReplay(model.benchmarkId, {}).then(function (replayRaw) {
        var repro = B.normalizeReplay(replayRaw);
        var reproContainer = document.getElementById("benchmark-repro-container");
        if (reproContainer) { reproContainer.textContent = ""; reproContainer.appendChild(B.renderReproducibility(repro)); }
      }).catch(function () {});
    }).catch(function (error) {
      state.benchmarkRunning = false;
      if (btn) btn.disabled = false;
      var code = error && error.code ? error.code : "request_failed";
      var field = error && error.field ? " on '" + error.field + "'" : "";
      setBenchmarkStatus("FAILED [" + code + field + "]", "error");
      setState("error", "Benchmark failed", (error && error.message ? error.message : "The benchmark request failed.") + " ["+code+field+"]");
    });
  }

  function refreshBenchmarkProfiles() {
    setBenchmarkStatus("LOADING PROFILES…", "loading");
    client.getBenchmarkProfiles().then(function (raw) {
      var profiles = B.normalizeProfiles(raw);
      window.__benchmarkProfiles = profiles;
      var container = document.getElementById("benchmark-profiles-container");
      if (container) { container.textContent = ""; container.appendChild(B.renderProfiles(profiles)); }
      setBenchmarkStatus("PROFILES LOADED ("+profiles.length+")", "success");
    }).catch(function (error) {
      setBenchmarkStatus("PROFILES FAILED: " + (error.message||"network"), "error");
    });
  }

  function refreshBenchmarkList() {
    setBenchmarkStatus("LOADING HISTORY…", "loading");
    client.listBenchmarks().then(function (raw) {
      var listModel = B.normalizeBenchmarkList(raw);
      var container = document.getElementById("benchmark-history-container");
      if (container) { container.textContent=""; container.appendChild(B.renderHistory(listModel)); }
      setBenchmarkStatus("HISTORY: "+listModel.count+" STORED", "success");
    }).catch(function (error) {
      setBenchmarkStatus("HISTORY FAILED: " + (error.message||"network"), "error");
    });
  }

  function replayBenchmark() {
    if (!state.lastBenchmarkRaw) { setBenchmarkStatus("NO BENCHMARK TO REPLAY", "error"); return; }
    var model = B.normalizeBenchmark(state.lastBenchmarkRaw);
    var id = model.benchmarkId;
    if (!id || id===B.NA) { setBenchmarkStatus("NO BENCHMARK ID", "error"); return; }
    setBenchmarkStatus("REPLAYING "+id+"…", "loading");
    client.postBenchmarkReplay(id, {}).then(function (raw) {
      var repro = B.normalizeReplay(raw);
      var container = document.getElementById("benchmark-repro-container");
      if (container) { container.textContent=""; container.appendChild(B.renderReproducibility(repro)); }
      setBenchmarkStatus("REPLAY: "+repro.overall, repro.passed?"success":"error");
    }).catch(function (error) {
      setBenchmarkStatus("REPLAY FAILED: "+(error.message||"network"), "error");
    });
  }

  function renderBenchmarkHistory() {
    var container = document.getElementById("benchmark-history-container");
    if (!container) return;
    var history = window.__benchmarkHistory || [];
    if (history.length===0) {
      container.textContent="";
      container.appendChild(B.renderHistory({benchmarks:[], count:0}));
      return;
    }
    var list = { benchmarks: history.map(function (h) { return h.id; }), count: history.length };
    container.textContent="";
    container.appendChild(B.renderHistory(list));
  }

  function bindBenchmarkControls() {
    var runBtn = document.getElementById("btn-run-benchmark");
    var profilesBtn = document.getElementById("btn-benchmark-profiles");
    var listBtn = document.getElementById("btn-benchmark-list");
    var replayBtn = document.getElementById("btn-benchmark-replay");
    if (runBtn && !runBtn.__bound) { runBtn.__bound=true; runBtn.addEventListener("click", runBenchmark); }
    if (profilesBtn && !profilesBtn.__bound) { profilesBtn.__bound=true; profilesBtn.addEventListener("click", refreshBenchmarkProfiles); }
    if (listBtn && !listBtn.__bound) { listBtn.__bound=true; listBtn.addEventListener("click", refreshBenchmarkList); }
    if (replayBtn && !replayBtn.__bound) { replayBtn.__bound=true; replayBtn.addEventListener("click", replayBenchmark); }
  }

  /*
   * ---------------------------------------------------------------
   * REPRODUCIBILITY CENTER (Phase 24)
   * ---------------------------------------------------------------
   */

  var Repro = window.AhsRepro;

  function refreshVersion() {
    var container = document.getElementById("repro-version-container");
    if (!container) return;
    container.textContent = "";
    container.appendChild(Repro ? Repro.renderVersion({projectVersion:"loading"}) : document.createTextNode("loading..."));
    client.getVersion().then(function (info) {
      container.textContent = "";
      container.appendChild(Repro.renderVersion(info));
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div", "empty-note", "Version fetch failed: " + (e.message || "network")));
    });
  }

  var repositoryList = null;
  var repositoryRefresh = 0;

  function selectedExperimentId() {
    var input = document.getElementById("input-repro-experiment-id");
    return input ? String(input.value || "").trim() : "";
  }

  function selectSavedExperiment(id) {
    var input = document.getElementById("input-repro-experiment-id");
    if (!input) return;
    input.value = id;
    ["repro-manifest-container", "repro-validation-container", "repro-replay-container"].forEach(function (key) {
      var holder = document.getElementById(key);
      if (holder) {
        holder.__repoRequest = (holder.__repoRequest || 0) + 1;
        holder.textContent = "";
      }
    });
    renderRepositoryList();
    if (id) loadManifest();
  }

  function renderRepositoryList() {
    var container = document.getElementById("repro-experiments-container");
    if (!container || !repositoryList) return;
    container.textContent = "";
    container.appendChild(Repro.renderExperimentList(repositoryList, selectedExperimentId(), selectSavedExperiment));
  }

  function refreshExperimentList() {
    var container = document.getElementById("repro-experiments-container");
    if (!container) return;
    var request = ++repositoryRefresh;
    container.textContent = "Loading saved experiments…";
    client.listExperiments().then(function (list) {
      if (request !== repositoryRefresh) return;
      repositoryList = list;
      var ids = list.experiments || [];
      var selected = selectedExperimentId();
      if (ids.indexOf(selected) !== -1) {
        renderRepositoryList();
      } else {
        selectSavedExperiment(ids.indexOf(workflow.experimentId) !== -1 ? workflow.experimentId : "");
      }
    }).catch(function (error) {
      if (request === repositoryRefresh) container.textContent = "Repository unavailable. " + error.message;
    });
  }

  function runRepositoryAction(containerId, pending, action, render) {
    var container = document.getElementById(containerId);
    if (!container) return;
    var id = selectedExperimentId();
    if (!id) {
      container.textContent = "Select a saved experiment from the repository.";
      return;
    }
    var request = (container.__repoRequest || 0) + 1;
    container.__repoRequest = request;
    container.textContent = pending + " " + id + "…";
    function isCurrent() {
      return selectedExperimentId() === id && container.__repoRequest === request;
    }
    action(id).then(function (result) {
      if (!isCurrent()) return;
      container.textContent = "";
      container.appendChild(el("strong", null, id));
      container.appendChild(render(result));
    }).catch(function (error) {
      if (isCurrent()) container.textContent = id + " · " + (error.message || "Request failed");
    });
  }

  function loadManifest() {
    runRepositoryAction("repro-manifest-container", "Loading manifest for",
      function (id) { return client.getExperimentManifest(id); }, Repro.renderManifest);
  }

  function replayExperiment() {
    runRepositoryAction("repro-replay-container", "Replaying",
      function (id) { return client.postExperimentReplay(id); }, Repro.renderReplay);
  }

  function validateExperiment() {
    runRepositoryAction("repro-validation-container", "Validating", function (id) {
      return Promise.all([client.getExperimentManifest(id), client.getExperimentResult(id)]).then(function (responses) {
        return client.postExperimentValidate(responses[1]).then(function (report) {
          return {
            valid: responses[0].validated === true && report.valid === true,
            errors: (responses[0].validationErrors || []).concat(report.errors || [])
          };
        });
      });
    }, Repro.renderValidation);
  }

  function bindReproducibilityControls() {
    [
      ["btn-repro-version", refreshVersion],
      ["btn-repro-list", refreshExperimentList],
      ["btn-repro-manifest", loadManifest],
      ["btn-repro-open", function () { openSavedExperiment(selectedExperimentId()); }],
      ["btn-repro-replay", replayExperiment],
      ["btn-repro-validate", validateExperiment]
    ].forEach(function (entry) {
      var button = document.getElementById(entry[0]);
      if (button) button.addEventListener("click", entry[1]);
    });
    var input = document.getElementById("input-repro-experiment-id");
    if (input) input.addEventListener("change", function () { selectSavedExperiment(selectedExperimentId()); });
  }

  function el(tag, cls, text) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined && text !== null) e.textContent = text;
    return e;
  }

  /*
   * ---------------------------------------------------------------
   * RESET / NEW EXPERIMENT
   * ---------------------------------------------------------------
   */

  function resetExperiment() {
    window.__inlineWorkload = [];
    importedCapture = null;
    state.lastRaw = null;
    state.comparison = null;
    state.historyCounter = 0;
    window.__ahsHistory = [];
    window.__lastAhsRaw = null;

    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateConfigStrip();
    clearCurrentResult();
    clearViews();
    updateNavLabels(null);

    var overviewStatus = document.getElementById("overview-result-status");
    if (overviewStatus) overviewStatus.textContent = "WAITING";

    var comparisonStatus = document.getElementById("comparison-status");
    if (comparisonStatus) comparisonStatus.textContent = "NOT RUN";

    var comparisonContainer = document.getElementById("comparison-container");
    if (comparisonContainer) {
      comparisonContainer.textContent = "";
      var empty = document.createElement("div");
      empty.className = "comparison-empty";
      var emptyTitle = document.createElement("strong");
      emptyTitle.textContent = "Comparison not executed";
      var emptyHint = document.createElement("span");
      emptyHint.textContent = "Select schedulers and run the experiment comparison.";
      empty.appendChild(emptyTitle);
      empty.appendChild(emptyHint);
      comparisonContainer.appendChild(empty);
    }

    renderHistory();

    var simulatorMode = document.getElementById("simulator-mode");
    if (simulatorMode) simulatorMode.textContent = "NO DATA";

    var clock = document.getElementById("simulation-clock");
    if (clock) clock.textContent = "T=0";

    setState("idle", "Ready", "Create tasks, build a workload, and run the AHS-RTOS engine.");

    setActiveArea("tasks");
  }

  /*
   * ---------------------------------------------------------------
   * REPLAY CONTROLS
   * ---------------------------------------------------------------
   */

  function bindReplayControlsOnce() {
    if (state.replayBound) return;
    state.replayBound = true;

    var play = document.getElementById("replay-play");
    var pause = document.getElementById("replay-pause");
    var reset = document.getElementById("replay-reset");
    var step = document.getElementById("replay-step");
    var speed = document.getElementById("replay-speed");

    if (play) play.addEventListener("click", function () { R.startReplay(); });
    if (pause) pause.addEventListener("click", function () { R.replayPause(); });
    if (reset) reset.addEventListener("click", function () { R.replayReset(); });
    if (step) step.addEventListener("click", function () { R.replayStep(); });
    if (speed) speed.addEventListener("change", function () { R.replaySetSpeed(speed.value); });
  }

  function bindReplayConsole() {
    if (state.consoleBound) return;
    state.consoleBound = true;
  }

  /*
   * ---------------------------------------------------------------
   * FORM BINDING
   * ---------------------------------------------------------------
   */

  function bindLinuxCapture() {
    var mode = document.getElementById("workload-input-mode");
    if (!mode) return;
    var panel = document.getElementById("linux-capture");
    var editor = document.getElementById("workload-editor");
    var manualMode = document.getElementById("btn-workload-manual");
    var captureMode = document.getElementById("btn-workload-capture");
    var captureJobs = document.getElementById("capture-jobs");
    var detail = document.getElementById("capture-review-details");
    var status = document.getElementById("capture-status");
    var actionError = document.getElementById("capture-error");
    var start = document.getElementById("btn-capture-start");
    var stop = document.getElementById("btn-capture-stop");
    var review = document.getElementById("btn-capture-review");
    var demo = document.getElementById("btn-capture-demo");
    var convert = document.getElementById("btn-capture-import");
    var draftHint = document.getElementById("capture-draft-hint");
    var timer = null;
    var working = false;
    var statusSequence = 0;
    var reviewedJobs = [];

    function renderReview() {
      document.getElementById("capture-review").textContent = JSON.stringify(reviewedJobs, null, 2);
    }

    async function call(action, body) {
      var options = body === undefined ? {} : {
        method: "POST", headers: {"Content-Type": "application/json"},
        body: JSON.stringify(body)
      };
      var reply = await fetch("/capture/" + action, options);
      if (reply.status === 404) throw new Error("Open the dashboard through the Ubuntu capture gateway.");
      var data = await reply.json();
      if (!reply.ok) throw new Error(typeof data.error === "string" ? data.error : "Capture request failed.");
      return data;
    }

    var appDetails = document.getElementById("capture-applications");
    var appForm = document.getElementById("capture-app-form");
    var appList = document.getElementById("capture-app-list");
    var appError = document.getElementById("capture-app-error");
    var appCommand = document.getElementById("capture-app-command");
    var approvedApps = [];

    function showApplicationError(message) {
      appError.textContent = message;
      appError.hidden = !message;
    }

    function showApplication() {
      var app = approvedApps.find(function (row) { return row.id === appList.value; });
      appCommand.replaceChildren();
      if (!app) return;
      var command = document.createElement("code");
      command.textContent = "python3 -m ahs_capture run-app " + app.id;
      appCommand.append(
        "Priority " + app.priority + " · deadline " + (app.deadline_ms ? app.deadline_ms + " ms" : "unspecified") +
        " · period " + (app.period_ms ? app.period_ms + " ms" : "unspecified") +
        " · criticality " + app.criticality + " · " + app.releases + " release(s). Run in Ubuntu after starting capture. ",
        command
      );
    }

    async function loadApplications() {
      try {
        var selected = appList.value;
        var result = await call("applications");
        approvedApps = result.applications;
        appList.replaceChildren(new Option("Select an application", ""));
        approvedApps.forEach(function (app) {
          appList.add(new Option(app.name + " (" + app.id + ")", app.id));
        });
        if (approvedApps.some(function (app) { return app.id === selected; })) appList.value = selected;
        showApplicationError("");
        showApplication();
      } catch (error) {
        showApplicationError(error.message);
      }
    }

    appDetails.addEventListener("toggle", function () {
      if (appDetails.open) loadApplications();
    });
    appList.addEventListener("change", showApplication);
    document.getElementById("btn-capture-app-refresh").addEventListener("click", loadApplications);
    appForm.addEventListener("submit", function (event) {
      event.preventDefault();
      var form = new FormData(appForm);
      try {
        var args = JSON.parse(form.get("arguments"));
        if (!Array.isArray(args) || !args.every(function (arg) {
          return typeof arg === "string" && !arg.includes("\0");
        })) throw new Error("Arguments must be a JSON array of strings.");
        var manifest = {
          id: form.get("id"), name: form.get("name"), executable: form.get("executable"),
          arguments: args, cwd: form.get("cwd") || null, criticality: form.get("criticality"),
          priority: Number(form.get("priority")), deadline_ms: Number(form.get("deadline_ms")),
          period_ms: Number(form.get("period_ms")), releases: Number(form.get("releases")),
          timeout: Number(form.get("timeout"))
        };
        if (manifest.releases > 1 && !manifest.period_ms) throw new Error("Multiple releases require a positive period.");
        if (manifest.criticality !== "unspecified" && !manifest.deadline_ms) {
          throw new Error("Hard and soft criticality require a positive deadline.");
        }
        var url = URL.createObjectURL(new Blob([JSON.stringify(manifest, null, 2) + "\n"], {type: "application/json"}));
        var download = document.createElement("a");
        download.href = url;
        download.download = manifest.id + ".json";
        download.click();
        setTimeout(function () { URL.revokeObjectURL(url); }, 1000);
        showApplicationError("");
      } catch (error) {
        showApplicationError(error instanceof SyntaxError ? "Arguments must be a valid JSON array of strings." : error.message);
      }
    });

    function paint(capture) {
      var jobs = capture.jobs || [];
      reviewedJobs = jobs;
      captureJobs.replaceChildren(R.renderCaptureJobs(jobs));
      var completed = jobs.filter(function (job) { return job.status === "completed"; }).length;
      var failed = jobs.filter(function (job) { return job.status === "failed"; }).length;
      var message = capture.state + " · " + completed + " complete · " + failed + " failed · " +
        (jobs.length - completed - failed) + " running.";
      status.setAttribute("data-state", capture.state);
      if (status.textContent !== message) status.textContent = message;
      start.disabled = capture.state === "capturing" || capture.state === "stopping";
      stop.disabled = demo.disabled = capture.state !== "capturing";
      review.disabled = !jobs.length;
      convert.disabled = capture.state !== "stopped" || !completed || workflow.phase !== "DRAFT";
      draftHint.hidden = capture.state !== "stopped" || !completed || workflow.phase === "DRAFT";
      if (detail.open) renderReview();
    }

    async function run(action) {
      if (action === "review") {
        renderReview();
        detail.hidden = false;
        detail.open = true;
        return;
      }
      if (working) return;
      var statusOnly = action === "status";
      var sequence = ++statusSequence;
      if (!statusOnly) {
        working = true;
        actionError.hidden = true;
      }
      try {
        if (action === "start") {
          await call("start", {});
          reviewedJobs = [];
          renderReview();
          detail.hidden = true;
          detail.open = false;
        } else if (action === "convert") {
          if (workflow.phase !== "DRAFT") throw new Error("Open a new draft or edit the current workload first.");
          var tick = Number(document.getElementById("capture-tick-us").value);
          var record = await call("convert", {tick_us: tick});
          if (workflow.phase !== "DRAFT") throw new Error("The draft was submitted before conversion finished.");
          window.__inlineWorkload = record.tasks.map(makeTask);
          importedCapture = {
            tasks: JSON.stringify(normalizedTasks()),
            metadata: {linux_capture_id: record.capture_id, linux_capture_tick_ns: String(record.tick_ns),
              linux_capture_artifact: record.artifact}
          };
          document.getElementById("capture-download").href = "/capture/artifacts/" + encodeURIComponent(record.artifact);
          var missingWait = record.conversion.filter(function (row) {
            return row.measurement_model === "command_aggregate" && row.block_io_wait_ns === null;
          }).length;
          document.getElementById("capture-import-summary").textContent =
            "Linux conversion · " + record.tasks.length + " " + (record.tasks.length === 1 ? "task" : "tasks") +
            " · " + (record.tick_ns / 1000) + " µs per tick" +
            (missingWait ? " · Block I/O timing unavailable for " + missingWait +
              (missingWait === 1 ? " application job" : " application jobs") : "");
          document.getElementById("capture-artifact").hidden = false;
          refreshTaskSurface();
          mode.value = "manual";
          updateMode();
          manualMode.focus({preventScroll: true});
          setState("success", "Linux tasks imported", "Review the task values, then submit for simulation.");
          return;
        } else if (action !== "status") {
          await call(action, {});
        }
        var capture = await call("status");
        if (sequence === statusSequence) paint(capture);
      } catch (error) {
        if (sequence !== statusSequence) return;
        if (statusOnly) {
          status.setAttribute("data-state", "error");
          status.textContent = error.message;
          captureJobs.replaceChildren();
          draftHint.hidden = true;
          start.disabled = stop.disabled = review.disabled = demo.disabled = convert.disabled = true;
        } else {
          actionError.textContent = error.message;
          actionError.hidden = false;
        }
      } finally {
        if (!statusOnly) working = false;
      }
    }

    function updateMode() {
      var capture = mode.value === "capture";
      panel.hidden = !capture;
      editor.hidden = capture;
      manualMode.setAttribute("aria-pressed", String(!capture));
      captureMode.setAttribute("aria-pressed", String(capture));
      if (timer !== null) window.clearInterval(timer);
      timer = null;
      if (capture) {
        run("status");
        timer = window.setInterval(function () { run("status"); }, 1000);
      }
    }
    mode.addEventListener("change", updateMode);
    manualMode.addEventListener("click", function () {
      mode.value = "manual";
      updateMode();
    });
    captureMode.addEventListener("click", function () {
      mode.value = "capture";
      updateMode();
    });
    [[start, "start"], [stop, "stop"], [review, "review"], [demo, "demo"], [convert, "convert"]]
      .forEach(function (control) {
        control[0].addEventListener("click", function () { run(control[1]); });
      });
    updateMode();
  }

  function bindForms() {
    var taskForm = document.getElementById("task-form");
    var addButton = document.getElementById("btn-add-task");
    var loadDemoButton = document.getElementById("btn-load-demo");
    var clearAllButton = document.getElementById("btn-clear-all-tasks");
    var experimentForm = document.getElementById("experiment-form");
    var submitWorkloadButton = document.getElementById("btn-submit-workload");
    var executeButton = document.getElementById("btn-execute-experiment");
    var editButton = document.getElementById("btn-edit-workload");
    var newButton = document.getElementById("btn-new-workload");
    var openButton = document.getElementById("btn-open-experiment");
    var replayButton = document.getElementById("btn-report-replay");
    var compareReportButton = document.getElementById("btn-report-compare");
    var expandButton = document.getElementById("btn-report-expand");
    var collapseButton = document.getElementById("btn-report-collapse");
    var schedulerSelect = document.getElementById("input-scheduler");
    var autoSelect = document.getElementById("input-auto-scheduler");
    var coresInput = document.getElementById("input-cores");
    var quantumInput = document.getElementById("input-quantum-value");

    if (taskForm) {
      taskForm.addEventListener("submit", function (e) {
        if (e.preventDefault) e.preventDefault();
      });
    }

    if (addButton) {
      addButton.addEventListener("click", function () {
        addTask();
      });
    }

    if (loadDemoButton) {
      loadDemoButton.addEventListener("click", function () {
        loadDemoTasks();
      });
    }

    if (clearAllButton) {
      clearAllButton.addEventListener("click", function () {
        clearAllTasks();
      });
    }

    if (submitWorkloadButton) {
      submitWorkloadButton.addEventListener("click", function () {
        submitWorkload();
      });
    }

    if (executeButton) {
      executeButton.addEventListener("click", function () {
        executeWorkflow();
      });
    }

    if (editButton) {
      editButton.addEventListener("click", function () {
        editWorkload();
      });
    }

    if (newButton) {
      newButton.addEventListener("click", function () {
        newWorkload();
      });
    }

    if (openButton) {
      openButton.addEventListener("click", function () {
        openExperimentById();
      });
    }

    if (replayButton) {
      replayButton.addEventListener("click", function () {
        verifyReplay();
      });
    }

    if (compareReportButton) {
      compareReportButton.addEventListener("click", function () {
        setActiveArea("comparison");
        runComparison(true);
      });
    }

    if (expandButton) {
      expandButton.addEventListener("click", function () {
        expandReport(true);
      });
    }

    if (collapseButton) {
      collapseButton.addEventListener("click", function () {
        expandReport(false);
      });
    }

    function configChanged() {
      syncSchedulerMode();

      if (
        workflow.phase === "VALIDATED" ||
        workflow.phase === "SUBMITTED"
      ) {
        workflow.phase = "DRAFT";
        workflow.snapshot = null;
        workflow.validation = null;
        workflow.experimentId = null;
        workflow.submittedAt = null;
        clearReport();
        renderTaskCards();
        showSubmissionErrors([]);
      }

      updateConfigStrip();
      renderWorkloadSummary();
      updateWorkflowUI();
    }

    if (schedulerSelect) {
      schedulerSelect.addEventListener("change", configChanged);
    }

    if (autoSelect) {
      autoSelect.addEventListener("change", configChanged);
    }

    if (coresInput) {
      coresInput.addEventListener("change", configChanged);
    }

    if (quantumInput) {
      quantumInput.addEventListener("input", configChanged);
    }

    if (experimentForm) {
      experimentForm.addEventListener("submit", function (e) {
        if (e.preventDefault) e.preventDefault();
        executeWorkflow();
      });
    }

    if (runButton) {
      runButton.addEventListener("click", function () {
        executeWorkflow();
      });
    }

    var compareButton = document.getElementById("btn-compare");
    if (compareButton) {
      compareButton.addEventListener("click", function () {
        setActiveArea("comparison");
      });
    }

    var runComparisonButton = document.getElementById("btn-run-comparison");
    if (runComparisonButton) {
      runComparisonButton.addEventListener("click", function () {
        runComparison(false);
      });
    }
    var cancel = document.getElementById("btn-cancel-comparison");
    if (cancel) cancel.addEventListener("click", function () { cancelComparison(true); });

    syncSchedulerMode();
  }

  /*
   * ---------------------------------------------------------------
   * INITIALIZATION
   * ---------------------------------------------------------------
   */

  function initializeDashboard() {
    if (state.initialized) return;
    state.initialized = true;

    var moreCores = document.getElementById("input-more-cores");
    if (moreCores) {
      for (var count = 5; count <= 64; count++) {
        var option = document.createElement("option");
        option.value = String(count);
        option.textContent = count + " cores";
        moreCores.appendChild(option);
      }
    }

    bindAreaNavigation();
    bindForms();
    bindLinuxCapture();
    bindQuantumToggle();
    bindBenchmarkControls();
    bindReproducibilityControls();

    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateConfigStrip();

    setState("idle", "Ready", "Create tasks, build a workload, and run the AHS-RTOS engine.");

    refreshSchedulerCatalogFromServer();
    // Phase 23: preload benchmark profiles
    refreshBenchmarkProfiles();

    checkHealth();
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", initializeDashboard);
  } else {
    initializeDashboard();
  }

  /*
   * ---------------------------------------------------------------
   * TEST SURFACE
   * ---------------------------------------------------------------
   *
   * Minimal read-only handles used by the automated dashboard
   * verification suite (tests/dashboard/js/unit_tests.js).
   */

  window.AhsMain = window.AhsMain || {};

  window.AhsMain.loadMeasuredWorkload = function (record, experimentId) {
    if (workflow.phase !== "DRAFT") throw new Error("Open a new draft or edit the workload before importing.");
    window.__inlineWorkload = record.tasks.map(makeTask);
    importedCapture = {
      tasks: JSON.stringify(normalizedTasks()),
      metadata: {linux_worker_run: experimentId, linux_capture_tick_ns: String(record.tick_ns)}
    };
    document.getElementById("capture-artifact").hidden = true;
    refreshTaskSurface();
    document.getElementById("btn-workload-manual").click();
    setState("success", "Measured worker tasks imported", "Review the measured workload before simulation.");
  };

  window.AhsMain.comparisonState = function () {
    return state.comparison;
  };

  window.AhsMain.areaState = function () {
    return AREA_STATE;
  };

  window.AhsMain.inlineWorkload = function () {
    return window.__inlineWorkload || [];
  };

})();
