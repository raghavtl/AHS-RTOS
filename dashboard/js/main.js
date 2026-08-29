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
      model: M.normalizeOverview,
      render: R.renderOverview
    },

    "view-tasks": {
      model: M.normalizeTasks,
      render: R.renderTasks
    },

    "view-timeline": {
      model: M.normalizeTimeline,
      render: R.renderTimeline
    },

    "view-cores": {
      model: M.normalizeCores,
      render: R.renderCores
    },

    "view-utilization": {
      model: M.normalizeUtilization,
      render: R.renderUtilization
    },

    "view-deadlines": {
      model: M.normalizeDeadlines,
      render: R.renderDeadlines
    },

    "view-analysis": {
      model: M.normalizeAnalysis,
      render: R.renderAnalysis
    },

    "view-scheduling": {
      model: M.normalizeScheduling,
      render: R.renderScheduling
    },

    "view-migration": {
      model: M.normalizeMigrations,
      render: R.renderMigrations
    },

    "view-summary": {
      model: M.normalizeSummary,
      render: R.renderSummary
    }
  };

  var EXTRA_SECTIONS = [
    {
      id: "view-hybrid",
      model: M.normalizeHybrid,
      render: R.renderHybrid,
      label: "Hybrid Decision"
    },

    {
      id: "view-adaptive",
      model: M.normalizeAdaptive,
      render: R.renderAdaptive,
      label: "Adaptive Classification"
    }
  ];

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

  function setActiveArea(area) {
    if (!AREA_STATE[area]) {
      return;
    }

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
    }
  }

  function bindAreaNavigation() {
    Object.keys(AREAS).forEach(function (key) {
      var navButton = document.getElementById(AREAS[key].nav);
      if (!navButton) return;

      navButton.addEventListener("click", function () {
        setActiveArea(key);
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

  function parsePhasesString(text) {
    if (!text) return [];

    return text
      .split(",")
      .map(function (token) {
        var trimmed = token.trim();
        if (!trimmed) return null;

        var match = trimmed.match(/^([A-Za-z]+)\s*:\s*(\d+)$/);
        if (match) {
          return { type: match[1].toUpperCase(), duration: parseInt(match[2], 10) };
        }

        var duration = parseInt(trimmed, 10);
        if (!isNaN(duration)) {
          return { type: "CPU", duration: duration };
        }

        return null;
      })
      .filter(function (item) { return item !== null; });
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
      .map(function (p) { return p.type + "-" + p.duration; })
      .join(" → ");
  }

  function validateTask(task) {
    var errors = [];

    if (task.id === null || task.id === undefined || task.id === "") {
      errors.push({ field: "Task ID", message: "Task ID is required." });
    }

    if (task.arrival === null || task.arrival === undefined) {
      errors.push({ field: "Arrival", message: "Arrival time is required." });
    } else if (task.arrival < 0) {
      errors.push({ field: "Arrival", message: "Arrival must be >= 0." });
    }

    if (task.deadline === null || task.deadline === undefined) {
      errors.push({ field: "Deadline", message: "Deadline is required." });
    } else if (task.deadline <= (task.arrival || 0)) {
      errors.push({ field: "Deadline", message: "Deadline must be greater than arrival." });
    }

    if (task.period === null || task.period === undefined) {
      errors.push({ field: "Period", message: "Period is required for real-time analysis." });
    } else if (task.period <= 0) {
      errors.push({ field: "Period", message: "Period must be greater than zero." });
    }

    if (task.priority === null || task.priority === undefined) {
      errors.push({ field: "Priority", message: "Priority is required." });
    } else if (task.priority < 1) {
      errors.push({ field: "Priority", message: "Priority must be >= 1." });
    }

    if (!task.phases || task.phases.length === 0) {
      errors.push({ field: "Phases", message: "At least one CPU phase is required." });
    } else {
      var hasCpu = task.phases.some(function (p) { return p.type === "CPU"; });
      if (!hasCpu) {
        errors.push({ field: "Phases", message: "At least one CPU phase must exist." });
      }
      var badPhases = task.phases.filter(function (p) { return p.duration <= 0; });
      if (badPhases.length > 0) {
        errors.push({ field: "Phases", message: "Phase duration must be > 0." });
      }
    }

    return { valid: errors.length === 0, errors: errors };
  }

  function validateTaskUniqueness(task) {
    var duplicate = window.__inlineWorkload.some(function (t) {
      return t.id === task.id;
    });
    if (duplicate) {
      return {
        valid: false,
        errors: [{ field: "Task ID", message: "Task ID " + task.id + " already exists." }]
      };
    }
    return { valid: true, errors: [] };
  }

  /*
   * ---------------------------------------------------------------
   * TASK CREATION FORM
   * ---------------------------------------------------------------
   */

  function readTaskForm() {
    return {
      id: intOrNull(getVal("task-id")),
      arrival: intOrNull(getVal("task-arrival")),
      deadline: intOrNull(getVal("task-deadline")),
      period: intOrNull(getVal("task-period")),
      priority: intOrNull(getVal("task-priority")),
      phases: parsePhasesString(getVal("task-phases"))
    };
  }

  function getVal(id) {
    var el = document.getElementById(id);
    return el ? el.value : "";
  }

  function showTaskFormErrors(validation) {
    if (!formErrors) return;

    formErrors.textContent = "";

    if (!validation || validation.valid) {
      formErrors.hidden = true;
      return;
    }

    formErrors.hidden = false;

    var heading = document.createElement("strong");
    heading.textContent = "TASK VALIDATION ERROR";
    formErrors.appendChild(heading);

    var list = document.createElement("ul");
    validation.errors.forEach(function (error) {
      var item = document.createElement("li");
      item.textContent = error.field + ": " + error.message;
      list.appendChild(item);
    });
    formErrors.appendChild(list);
  }

  function showValidationErrors(validation) {
    var el = document.getElementById("form-errors");
    if (!el) return;

    el.textContent = "";

    if (!validation || validation.valid) {
      el.hidden = true;
      return;
    }

    el.hidden = false;

    var heading = document.createElement("strong");
    heading.textContent = "Configuration requires attention before submission:";
    el.appendChild(heading);

    var list = document.createElement("ul");
    validation.errors.forEach(function (error) {
      var item = document.createElement("li");
      item.textContent = error.field + ": " + error.message;
      list.appendChild(item);
    });
    el.appendChild(list);
  }

  function addTaskFromForm() {
    var list = document.getElementById("inline-task-list");
    if (!list) return;

    var row = document.createElement("div");
    row.setAttribute("class", "inline-task-row");

    var keys = ["id", "arrival", "priority", "deadline", "period", "wcet", "phases"];

    keys.forEach(function (key) {
      var wrapper = document.createElement("div");
      wrapper.setAttribute("class", "inline-task-cell");

      var input = document.createElement("input");
      input.setAttribute("type", "text");
      input.setAttribute("class", "inline-task-input");
      input.setAttribute("data-field", key);
      input.setAttribute("placeholder", key);

      input.addEventListener("input", function () {
        syncInlineWorkloadFromDom();
      });

      wrapper.appendChild(input);
      row.appendChild(wrapper);
    });

    list.appendChild(row);

    renderWorkloadTable();
    renderWorkloadSummary();
    updateConfigStrip();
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
        id: intOrNull(inputs[0].value),
        arrival: intOrNull(inputs[1].value),
        priority: intOrNull(inputs[2].value),
        deadline: intOrNull(inputs[3].value),
        period: intOrNull(inputs[4].value),
        wcet: intOrNull(inputs[5].value),
        phases: parsePhasesString(inputs[6].value)
      };

      if (task.id !== null) {
        tasks.push(task);
      }
    });

    window.__inlineWorkload = tasks;
  }

  function autoIncrementTaskId() {
    var maxId = 0;
    window.__inlineWorkload.forEach(function (t) {
      if (t.id !== null && t.id > maxId) maxId = t.id;
    });
    var idInput = document.getElementById("task-id");
    if (idInput) idInput.value = maxId + 1;
  }

  function deleteTask(index) {
    window.__inlineWorkload.splice(index, 1);
    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateConfigStrip();
  }

  function clearAllTasks() {
    window.__inlineWorkload = [];
    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateConfigStrip();
    setState("idle", "Workload cleared", "All tasks removed.");
  }

  function renderInlineTaskList() {
    var list = document.getElementById("inline-task-list");
    if (!list) return;

    list.innerHTML = "";

    window.__inlineWorkload.forEach(function (task) {
      var row = document.createElement("div");
      row.setAttribute("class", "inline-task-row");

      var keys = ["id", "arrival", "priority", "deadline", "period", "wcet", "phases"];

      keys.forEach(function (key) {
        var wrapper = document.createElement("div");
        wrapper.setAttribute("class", "inline-task-cell");

        var input = document.createElement("input");
        input.setAttribute("type", "text");
        input.setAttribute("class", "inline-task-input");
        input.setAttribute("data-field", key);
        input.value = key === "phases"
          ? (task.phases || []).map(function (p) { return p.type + ":" + p.duration; }).join(",")
          : (task[key] !== null && task[key] !== undefined ? String(task[key]) : "");

        input.addEventListener("input", function () {
          syncInlineWorkloadFromDom();
        });

        wrapper.appendChild(input);
        row.appendChild(wrapper);
      });

      list.appendChild(row);
    });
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

    if (badge) {
      badge.textContent = window.__inlineWorkload.length + " TASKS";
    }

    if (window.__inlineWorkload.length === 0) {
      var empty = document.createElement("div");
      empty.className = "empty-state";
      empty.textContent = "No tasks defined. Use the form above to create your first task.";
      container.appendChild(empty);
      return;
    }

    var table = document.createElement("table");
    table.className = "workload-table";

    var thead = document.createElement("thead");
    var headerRow = document.createElement("tr");
    ["ID", "ARRIVAL", "DEADLINE", "PERIOD", "PRIORITY", "EXECUTION", ""].forEach(function (h) {
      var th = document.createElement("th");
      th.textContent = h;
      headerRow.appendChild(th);
    });
    thead.appendChild(headerRow);
    table.appendChild(thead);

    var tbody = document.createElement("tbody");
    window.__inlineWorkload.forEach(function (task, index) {
      var tr = document.createElement("tr");

      var tdId = document.createElement("td");
      tdId.textContent = "T" + task.id;
      tdId.className = "task-id-cell";
      tr.appendChild(tdId);

      var tdArrival = document.createElement("td");
      tdArrival.textContent = task.arrival;
      tr.appendChild(tdArrival);

      var tdDeadline = document.createElement("td");
      tdDeadline.textContent = task.deadline;
      tr.appendChild(tdDeadline);

      var tdPeriod = document.createElement("td");
      tdPeriod.textContent = task.period;
      tr.appendChild(tdPeriod);

      var tdPriority = document.createElement("td");
      tdPriority.textContent = task.priority;
      tr.appendChild(tdPriority);

      var tdPhases = document.createElement("td");
      tdPhases.textContent = formatPhases(task.phases);
      tdPhases.className = "phases-cell";
      tr.appendChild(tdPhases);

      var tdActions = document.createElement("td");
      tdActions.className = "actions-cell";

      var deleteBtn = document.createElement("button");
      deleteBtn.type = "button";
      deleteBtn.className = "btn-danger btn-small";
      deleteBtn.textContent = "DELETE";
      deleteBtn.addEventListener("click", function () {
        deleteTask(index);
      });
      tdActions.appendChild(deleteBtn);

      tr.appendChild(tdActions);
      tbody.appendChild(tr);
    });

    table.appendChild(tbody);
    container.appendChild(table);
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

    var maxDeadline = 0;
    tasks.forEach(function (t) {
      if (t.deadline && t.deadline > maxDeadline) maxDeadline = t.deadline;
    });

    var utilization = maxDeadline > 0 ? totalCpu / (maxDeadline * cores) : 0;

    var hasPeriodic = tasks.some(function (t) { return t.period !== null && t.period > 0; });
    var isMulticore = cores > 1;

    var items = [
      { label: "Tasks", value: tasks.length, source: "INPUT" },
      { label: "Cores", value: cores, source: "INPUT" },
      { label: "Total CPU Demand", value: totalCpu, source: "DERIVED" },
      { label: "Total I/O Demand", value: totalIo, source: "DERIVED" },
      { label: "CPU / I/O Ratio", value: totalIo > 0 ? (totalCpu / totalIo).toFixed(2) : "∞", source: "DERIVED" },
      { label: "Utilization", value: (utilization * 100).toFixed(1) + "%", source: "DERIVED" },
      { label: "Workload Type", value: (hasPeriodic ? "REAL-TIME " : "") + (isMulticore ? "MULTICORE" : "SINGLE-CORE"), source: "INPUT" }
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
      var schedEl = document.getElementById("input-scheduler");
      var sched = schedEl ? schedEl.value : "gedf";
      schedulerConfig.textContent = M.schedulerLabel(sched) + " \u2192 " + sched;
    }

    if (coresConfig) {
      var coresEl = document.getElementById("input-cores");
      coresConfig.textContent = coresEl ? coresEl.value : "1";
    }
  }

  /*
   * ---------------------------------------------------------------
   * FORM PAYLOAD
   * ---------------------------------------------------------------
   */

  function formPayload() {
    var schedulerElement = document.getElementById("input-scheduler");
    var coresElement = document.getElementById("input-cores");
    var quantumElement = document.getElementById("input-quantum-value");

    var scheduler = schedulerElement && schedulerElement.value ? schedulerElement.value : "gedf";

    var coresValue = coresElement ? String(coresElement.value).trim() : "";
    var cores = coresValue === "" ? 1 : parseInt(coresValue, 10);

    var quantumValue = quantumElement ? String(quantumElement.value).trim() : "";

    var payload = { scheduler: scheduler, cores: cores };

    if (scheduler === "rr" && quantumValue !== "") {
      payload.quantum = parseInt(quantumValue, 10);
    }

    if (window.__inlineWorkload.length > 0) {
      payload.workload = { tasks: window.__inlineWorkload.slice() };
    } else {
      payload.workload = { file: "examples/workloads/basic_workload.txt" };
    }

    return payload;
  }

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
      var isRR = selector.value === "rr" || selector.value === "rr4";
      quantumField.hidden = !isRR;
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

        M.refreshSchedulers(catalog);
        populateSchedulerSelects();
      })
      .catch(function () {});
  }

  function populateSchedulerSelects() {
    var schedulerIds = M.supportedSchedulers();
    var selects = ["input-scheduler", "input-schedulers-compare"];

    selects.forEach(function (id) {
      var select = document.getElementById(id);
      if (!select) return;

      var currentValue = select.value;

      while (select.firstChild) {
        select.removeChild(select.firstChild);
      }

      schedulerIds.forEach(function (schedId) {
        var option = document.createElement("option");
        option.value = schedId;
        option.textContent = M.schedulerLabel(schedId) || schedId;
        if (schedId === "gedf") option.selected = true;
        select.appendChild(option);
      });

      if (currentValue) select.value = currentValue;
    });
  }

  /*
   * ---------------------------------------------------------------
   * NAV LABELS
   * ---------------------------------------------------------------
   */

  function updateNavLabels(raw) {
    var modeEl = document.getElementById("experiment-mode-badge");
    var navExp = document.getElementById("nav-current-experiment");
    var simulatorMode = document.getElementById("simulator-mode");

    var mode = raw ? raw.mode : null;
    var label = mode ? M.schedulerLabel(mode) : null;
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
      simulatorMode.textContent = mode ? mode.toUpperCase() + " \u2014 REPLAY" : "NO DATA";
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
      if (holder) holder.textContent = "";
    });

    EXTRA_SECTIONS.forEach(function (section) {
      var holder = document.getElementById(section.id);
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

      if (!holder || !entry) return;

      try {
        var modelData = entry.model(raw);
        holder.textContent = "";
        holder.appendChild(entry.render(modelData));
      } catch (error) {
        console.warn("Render failed for " + id, error);
      }
    });

    EXTRA_SECTIONS.forEach(function (section) {
      var holder = document.getElementById(section.id);
      if (!holder) return;

      try {
        var modelData = section.model(raw);
        holder.textContent = "";
        holder.appendChild(section.render(modelData));
      } catch (error) {
        console.warn("Render failed for " + section.id, error);
      }
    });
  }

  /*
   * ---------------------------------------------------------------
   * LAB PANELS (EVENT CONSOLE / TASK LANES / DECISION / HISTORY)
   * ---------------------------------------------------------------
   */

  function decisionCards(raw) {
    var classification = M.classifyWorkload(raw);
    var flow = M.normalizeDecisionFlow(raw);
    var adaptive = classification.engine && classification.engine.adaptive;
    var hybrid = classification.engine && classification.engine.hybrid;

    var cards = [];
    var classLabels = classification.labels || [];
    var classReason = classification.note || "";

    if (classification.rationale && classification.rationale.length > 0) {
      classReason = classReason + " " + classification.rationale.join(" ");
    }

    cards.push({
      label: "WORKLOAD CLASS",
      value: classification.type || M.NA,
      reason: classReason
    });

    var realTimeValue = classLabels.indexOf("PERIODIC REAL-TIME PROFILE") !== -1
      ? "PERIODIC REAL-TIME"
      : adaptive && adaptive.classification && adaptive.classification.valid === true
        ? adaptive.classification.type
        : classification.type || M.NA;

    var realTimeReason = adaptive && adaptive.classification
      ? (adaptive.classification.valid === true
          ? "Engine classification (adaptive): " +
            String(adaptive.classification.computeMix || M.NA) +
            " \u2014 real_time_present=" +
            (adaptive.classification.realTimePresent === true ? "yes" : "no") + "."
          : "Engine classification was reported invalid by the API.")
      : "No engine (adaptive) classification was returned; the profile is dashboard-derived from the task definitions.";

    cards.push({
      label: "REAL-TIME PROFILE",
      value: realTimeValue,
      reason: realTimeReason
    });

    var schedulerReason = flow && flow.recommendation && flow.selectedScheduler &&
      flow.selectedScheduler !== flow.recommendation
        ? "The adaptive engine recommended " + M.schedulerLabel(flow.recommendation) +
          "; the experiment executed with the requested scheduler."
        : hybrid && hybrid.selectedPolicy
          ? "Hybrid engine selected policy: " + String(hybrid.selectedPolicy) +
            " \u2014 " + (hybrid.decisionReason || "reason returned by the engine.")
          : "The engine executed with the scheduler requested in the experiment.";

    cards.push({
      label: "SELECTED SCHEDULER",
      value: flow && flow.selectedScheduler ? M.schedulerLabel(flow.selectedScheduler) : M.NA,
      reason: schedulerReason
    });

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

    var decisionHost = document.getElementById("decision-board-host");
    if (decisionHost) {
      decisionHost.textContent = "";
      decisionHost.appendChild(R.renderDecisionBoard(decisionCards(raw)));
    }

    var workloadConfig = document.getElementById("config-workload");
    var schedulerConfig = document.getElementById("config-scheduler");
    var coresConfig = document.getElementById("config-cores");

    if (workloadConfig) {
      var taskCount = M.normalizeOverview(raw).taskCount;
      workloadConfig.textContent = taskCount + " task" + (taskCount !== 1 ? "s" : "");
    }

    if (schedulerConfig) {
      schedulerConfig.textContent =
        M.schedulerLabel(raw.mode) + " \u2192 " + raw.scheduler;
    }

    if (coresConfig) {
      coresConfig.textContent = raw.core_count;
    }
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
        showResult(entry.raw, entry.name || null);
      });
    }
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULER ANALYSIS DISPLAY
   * ---------------------------------------------------------------
   */

  function renderSchedulerAnalysis(raw) {
    var analysisContainer = document.getElementById("analysis-container");
    if (!analysisContainer) return;

    analysisContainer.textContent = "";

    var analysis = M.normalizeAnalysis(raw);
    if (!analysis || !analysis.analyzers) return;

    analysis.analyzers.forEach(function (analyzer) {
      var card = document.createElement("div");
      card.className = "analysis-card";

      var name = document.createElement("div");
      name.className = "analysis-name";
      name.textContent = analyzer.name || analyzer.scheduler;
      card.appendChild(name);

      var feasibility = document.createElement("div");
      feasibility.className = "analysis-feasibility " +
        (analyzer.schedulable ? "feasible" : "not-feasible");
      feasibility.textContent = analyzer.schedulable ? "SCHEDULABLE" : "NOT SCHEDULABLE";
      card.appendChild(feasibility);

      if (analyzer.utilization !== undefined) {
        var util = document.createElement("div");
        util.className = "analysis-utilization";
        util.textContent = "Utilization: " + (analyzer.utilization * 100).toFixed(1) + "%";
        card.appendChild(util);
      }

      if (analyzer.reason) {
        var reason = document.createElement("div");
        reason.className = "analysis-reason";
        reason.textContent = analyzer.reason;
        card.appendChild(reason);
      }

      analysisContainer.appendChild(card);
    });
  }

  /*
   * ---------------------------------------------------------------
   * SUITABILITY BARS
   * ---------------------------------------------------------------
   */

  function renderSuitability(raw) {
    var container = document.getElementById("suitability-container");
    if (!container) return;

    container.textContent = "";

    var analysis = M.normalizeAnalysis(raw);
    if (!analysis || !analysis.analyzers) return;

    var items = analysis.analyzers
      .filter(function (a) { return a.utilization !== undefined; })
      .map(function (a) {
        var schedulable = a.schedulable;
        var score = schedulable ? Math.max(20, Math.round((1 - (a.utilization || 0)) * 100)) : 0;
        return { name: a.name || a.scheduler, score: score, schedulable: schedulable };
      })
      .sort(function (a, b) { return b.score - a.score; });

    items.forEach(function (item) {
      var row = document.createElement("div");
      row.className = "suitability-row";

      var label = document.createElement("span");
      label.className = "suitability-label";
      label.textContent = item.name;

      var barTrack = document.createElement("div");
      barTrack.className = "suitability-bar-track";

      var barFill = document.createElement("div");
      barFill.className = "suitability-bar-fill" + (item.schedulable ? "" : " not-feasible");
      barFill.style.width = item.score + "%";

      barTrack.appendChild(barFill);

      var score = document.createElement("span");
      score.className = "suitability-score";
      score.textContent = item.schedulable ? item.score + "%" : "INELIGIBLE";

      row.appendChild(label);
      row.appendChild(barTrack);
      row.appendChild(score);
      container.appendChild(row);
    });
  }

  /*
   * ---------------------------------------------------------------
   * EXPERIMENT EXECUTION
   * ---------------------------------------------------------------
   */

  function showResult(raw, name) {
    state.lastRaw = raw;
    window.__lastAhsRaw = raw;

    renderAll(raw);

    try { R.buildReplayFromRaw(raw); } catch (e) { console.warn("Replay init failed", e); }
    bindReplayControlsOnce();
    bindReplayConsole();
    try { R.replayReset(); } catch (e) { console.warn("Replay reset failed", e); }

    renderLabPanels(raw);
    renderSchedulerAnalysis(raw);
    renderSuitability(raw);

    var responseState = M.stateOf(raw);

    if (responseState === "empty") {
      setState("empty", "No experiment data", "The workload produced no execution data.");
    } else {
      setState("success", "Experiment complete", "Rendered from the authoritative API response.");
    }

    try { addHistoryEntry(raw, name); } catch (e) { console.warn("History update failed", e); }
    try { updateNavLabels(raw); } catch (e) { console.warn("Nav update failed", e); }

    try { R.replayReset(); R.startReplay(); } catch (e) { console.warn("Replay start failed", e); }

    setActiveArea("execution");
  }

  function runExperiment() {
    if (state.running || state.comparing) return;

    var payload = formPayload();

    var validation = M.validateRequest(payload);

    if (validation.valid && payload.scheduler === "rr") {
      var quantumOkay = typeof payload.quantum === "number" &&
        isFinite(payload.quantum) &&
        Math.floor(payload.quantum) === payload.quantum &&
        payload.quantum >= 1;

      if (!quantumOkay) {
        validation = {
          valid: false,
          errors: validation.errors.concat([{
            field: "quantum",
            code: "quantum_required_for_round_robin",
            message: "The round-robin scheduler requires a positive integer quantum."
          }])
        };
      }
    }

    if (!validation.valid) {
      showValidationErrors(validation);
      setState(
        "validation",
        "Configuration invalid",
        "The experiment was not submitted: " +
          validation.errors.length +
          " configuration issue(s) \u2014 see the control panel."
      );

      return;
    }

    state.running = true;
    if (runButton) runButton.disabled = true;

    clearCurrentResult();
    clearViews();

    setState("loading", "Running experiment\u2026",
      "Requesting the experiment from the AHS-RTOS API and waiting for the authoritative result.");

    state.lastRequest = payload;

    client
      .postExperiment(payload)
      .then(function (raw) {
        state.running = false;
        if (runButton) runButton.disabled = false;

        if (!raw || typeof raw !== "object") {
          clearCurrentResult();
          clearViews();
          setState("error", "Experiment failed",
            "The API returned an empty or malformed experiment result.");
          return;
        }

        var responseState = M.stateOf(raw);
        if (responseState === "error") {
          clearCurrentResult();
          clearViews();
          setState("error", "Experiment failed",
            "The API response could not be interpreted as an experiment result.");
          return;
        }

        showResult(raw, payload.experimentName || null);
      })
      .catch(function (error) {
        state.running = false;
        if (runButton) runButton.disabled = false;

        clearCurrentResult();
        clearViews();

        var code = error && error.code ? error.code : "request_failed";
        var field = error && error.field ? " on '" + error.field + "'" : "";

        setState("error", "Experiment rejected",
          (error && error.message ? error.message : "The API request failed.") +
            " [" + code + field + "]");
      });
  }

  /*
   * ---------------------------------------------------------------
   * COMPARISON LAB
   * ---------------------------------------------------------------
   */

  function runComparison() {
    if (state.running || state.comparing) return;

    var selector = document.getElementById("input-schedulers-compare");
    var status = document.getElementById("comparison-status");
    var runButtonElement = document.getElementById("btn-run-comparison");
    var formCompareButton = document.getElementById("btn-compare");

    if (!selector) return;

    var schedulers = [];
    var options = selector.options || [];
    for (var i = 0; i < options.length; i++) {
      if (options[i].selected) schedulers.push(options[i].value);
    }

    if (schedulers.length === 0) {
      if (status) status.textContent = "SELECT AT LEAST ONE SCHEDULER";
      return;
    }

    state.comparing = true;

    if (runButtonElement) runButtonElement.disabled = true;
    if (formCompareButton) formCompareButton.disabled = true;
    if (status) status.textContent = "RUNNING " + schedulers.length + " SCHEDULERS\u2026";

    var basePayload = formPayload();
    var runs = [];

    function runNext(index) {
      if (index >= schedulers.length) {
        finishComparison();
        return;
      }

      var schedulerPayload = JSON.parse(JSON.stringify(basePayload));
      schedulerPayload.scheduler = schedulers[index];

      if (status) status.textContent = "RUNNING " + schedulers[index] + " (" + (index + 1) + "/" + schedulers.length + ")";

      client
        .postExperiment(schedulerPayload)
        .then(function (raw) {
          runs.push({ scheduler: schedulers[index], raw: raw });
          runNext(index + 1);
        })
        .catch(function (error) {
          console.warn("Comparison run failed for " + schedulers[index], error);
          runs.push({ scheduler: schedulers[index], raw: null, error: true, message: String(error) });
          runNext(index + 1);
        });
    }

    function finishComparison() {
      state.comparing = false;
      if (runButtonElement) runButtonElement.disabled = false;
      if (formCompareButton) formCompareButton.disabled = false;

      var aggregated = M.aggregateComparison(runs);

      state.comparison = aggregated;

      var container = document.getElementById("comparison-container");
      if (container) {
        container.textContent = "";
        container.appendChild(R.renderComparison(aggregated));
      }

      var statusText = "COMPLETE \u2014 " + runs.length + " RUNS";
      if (aggregated.winner) {
        statusText += " \u2014 RECOMMENDED: " +
          (aggregated.rows && aggregated.rows.find
            ? (aggregated.rows.find(function (r) { return r.scheduler === aggregated.winner; }) || {}).schedulerName || aggregated.winner
            : aggregated.winner);
      }
      if (status) status.textContent = statusText;

      renderSuitabilityFromComparison(aggregated);
    }

    runNext(0);
  }

  function renderSuitabilityFromComparison(aggregated) {
    var container = document.getElementById("suitability-container");
    if (!container || !aggregated || !aggregated.rows) return;

    container.textContent = "";

    aggregated.rows.forEach(function (row) {
      var score = row.suitability !== undefined ? Math.round(row.suitability) : 0;

      var r = document.createElement("div");
      r.className = "suitability-row";

      var label = document.createElement("span");
      label.className = "suitability-label";
      label.textContent = row.schedulerName || row.scheduler;

      var barTrack = document.createElement("div");
      barTrack.className = "suitability-bar-track";

      var barFill = document.createElement("div");
      barFill.className = "suitability-bar-fill" + (row.evaluable ? "" : " not-feasible");
      barFill.style.width = score + "%";

      barTrack.appendChild(barFill);

      var scoreEl = document.createElement("span");
      scoreEl.className = "suitability-score";
      scoreEl.textContent = row.evaluable ? score + "%" : "INELIGIBLE";

      r.appendChild(label);
      r.appendChild(barTrack);
      r.appendChild(scoreEl);
      container.appendChild(r);
    });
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
    function parseCommaInts(text) {
      if (!text) return [];
      return text.split(",").map(function (s) { return parseInt(s.trim(),10); }).filter(function (n) { return !isNaN(n); });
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
    if (tasksEl) {
      var tc = parseInt(tasksEl.value,10);
      if (!isNaN(tc)) payload.task_count = tc;
    }
    if (repsEl) {
      var rep = parseInt(repsEl.value,10);
      if (!isNaN(rep)) payload.repetitions = rep;
    }
    if (utilEl && utilEl.value.trim() !== "") {
      var util = parseFloat(utilEl.value);
      if (!isNaN(util)) payload.utilization_target = util;
    }
    if (idEl && idEl.value.trim() !== "") payload.benchmark_id = idEl.value.trim();
    return payload;
  }

  function validateBenchmarkPayload(payload) {
    var errors = [];
    if (!payload.profiles || payload.profiles.length === 0) errors.push({ field: "profiles", message: "Select at least one profile." });
    if (!payload.schedulers || payload.schedulers.length === 0) errors.push({ field: "schedulers", message: "Select at least one scheduler." });
    if (!payload.cores || payload.cores.length === 0) errors.push({ field: "cores", message: "Cores must be 1..64." });
    else payload.cores.forEach(function (c) { if (c <1 || c>64) errors.push({ field:"cores", message:"Core "+c+" out of range." }); });
    if (!payload.seeds || payload.seeds.length === 0) errors.push({ field:"seeds", message:"At least one seed required." });
    if (payload.task_count !== undefined && (payload.task_count <1 || payload.task_count>100)) errors.push({ field:"task_count", message:"Task count 1..100." });
    if (payload.repetitions !== undefined && (payload.repetitions <1 || payload.repetitions>100)) errors.push({ field:"repetitions", message:"Repetitions 1..100." });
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

  function refreshExperimentList() {
    var container = document.getElementById("repro-experiments-container");
    if (!container) return;
    container.textContent = "";
    container.appendChild(Repro ? Repro.renderExperimentList({experiments:[],count:0}) : document.createTextNode("loading..."));
    client.listExperiments().then(function (list) {
      container.textContent = "";
      container.appendChild(Repro.renderExperimentList(list));
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div", "empty-note", "List failed: " + (e.message || "network")));
    });
  }

  function loadManifest() {
    var idEl = document.getElementById("input-repro-experiment-id");
    var container = document.getElementById("repro-manifest-container");
    if (!idEl || !container) return;
    var id = idEl.value.trim();
    if (!id) { container.textContent=""; container.appendChild(el("div","empty-note","Enter an experiment ID")); return; }
    container.textContent = ""; container.appendChild(el("div","empty-note","Loading manifest for "+id+"..."));
    client.getExperimentManifest(id).then(function (manifest) {
      container.textContent = "";
      container.appendChild(Repro.renderManifest(manifest));
      // Also load validation
      var valContainer = document.getElementById("repro-validation-container");
      if (valContainer) {
        valContainer.textContent = "";
        // For now, show manifest's validated flag
        valContainer.appendChild(Repro.renderValidation({valid: manifest.validated, errors: manifest.validationErrors}));
      }
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div","empty-note","Manifest load failed: " + (e.message || "network")));
    });
  }

  function replayExperiment() {
    var idEl = document.getElementById("input-repro-experiment-id");
    var container = document.getElementById("repro-replay-container");
    if (!idEl || !container) return;
    var id = idEl.value.trim();
    if (!id) { container.textContent=""; container.appendChild(el("div","empty-note","Enter an experiment ID to replay")); return; }
    container.textContent = ""; container.appendChild(el("div","empty-note","Replaying "+id+"..."));
    client.postExperimentReplay(id).then(function (replay) {
      container.textContent = "";
      container.appendChild(Repro.renderReplay(replay));
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div","empty-note","Replay failed: " + (e.message || "network")));
    });
  }

  function validateExperiment() {
    var idEl = document.getElementById("input-repro-experiment-id");
    var container = document.getElementById("repro-validation-container");
    if (!idEl || !container) return;
    var id = idEl.value.trim();
    if (!id) { container.textContent=""; container.appendChild(el("div","empty-note","Enter an experiment ID to validate")); return; }
    // Fetch manifest and then validate via API
    client.getExperimentManifest(id).then(function (manifest) {
      // Use the manifest itself as validation payload? For now, just show its validated flag
      container.textContent = "";
      container.appendChild(Repro.renderValidation({valid: manifest.validated, errors: manifest.validationErrors}));
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div","empty-note","Validate failed: " + (e.message || "network")));
    });
  }

  function bindReproducibilityControls() {
    var vBtn = document.getElementById("btn-repro-version");
    var lBtn = document.getElementById("btn-repro-list");
    var mBtn = document.getElementById("btn-repro-manifest");
    var rBtn = document.getElementById("btn-repro-replay");
    var valBtn = document.getElementById("btn-repro-validate");
    if (vBtn && !vBtn.__bound) { vBtn.__bound=true; vBtn.addEventListener("click", refreshVersion); }
    if (lBtn && !lBtn.__bound) { lBtn.__bound=true; lBtn.addEventListener("click", refreshExperimentList); }
    if (mBtn && !mBtn.__bound) { mBtn.__bound=true; mBtn.addEventListener("click", loadManifest); }
    if (rBtn && !rBtn.__bound) { rBtn.__bound=true; rBtn.addEventListener("click", replayExperiment); }
    if (valBtn && !valBtn.__bound) { valBtn.__bound=true; valBtn.addEventListener("click", validateExperiment); }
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
    state.lastRaw = null;
    state.comparison = null;
    state.historyCounter = 0;
    window.__ahsHistory = [];
    window.__lastAhsRaw = null;

    renderWorkloadTable();
    renderWorkloadSummary();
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
      empty.innerHTML = "<strong>Comparison not executed</strong><span>Select schedulers and run the experiment comparison.</span>";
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
    if (pause) pause.addEventListener("click", function () { R.pauseReplay(); });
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

  function bindForms() {
    var taskForm = document.getElementById("task-form");
    var addButton = document.getElementById("btn-add-task");
    var clearAllButton = document.getElementById("btn-clear-all-tasks");
    var experimentForm = document.getElementById("experiment-form");

    if (taskForm) {
      taskForm.addEventListener("submit", function (e) {
        if (e.preventDefault) e.preventDefault();
        addTaskFromForm();
      });
    }

    if (addButton) {
      addButton.addEventListener("click", function () {
        addTaskFromForm();
      });
    }

    if (clearAllButton) {
      clearAllButton.addEventListener("click", function () {
        clearAllTasks();
      });
    }

    if (experimentForm) {
      experimentForm.addEventListener("submit", function (e) {
        if (e.preventDefault) e.preventDefault();
        runExperiment();
      });
    }

    if (runButton) {
      runButton.addEventListener("click", function () {
        runExperiment();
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
        runComparison();
      });
    }
  }

  /*
   * ---------------------------------------------------------------
   * INITIALIZATION
   * ---------------------------------------------------------------
   */

  function initializeDashboard() {
    if (state.initialized) return;
    state.initialized = true;

    bindAreaNavigation();
    bindForms();
    bindQuantumToggle();
    bindBenchmarkControls();

    renderWorkloadTable();
    renderWorkloadSummary();
    updateConfigStrip();

    setState("idle", "Ready", "Create tasks, build a workload, and run the AHS-RTOS engine.");

    refreshSchedulerCatalogFromServer();
    // Phase 23: preload benchmark profiles
    refreshBenchmarkProfiles();

    checkHealth(function () {
      runExperiment();
    });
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
