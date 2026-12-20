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

  var EXTRA_SECTIONS = [];

  var VIEWS = {
    "overview-kpis": {
      model: M.normalizeOverview,
      render: R.renderOverview
    },

    "tasks-container": {
      model: M.normalizeTasks,
      render: R.renderTasks
    },

    "timeline-container": {
      model: M.normalizeTimeline,
      render: R.renderTimeline
    },

    "cores-container": {
      model: M.normalizeCores,
      render: R.renderCores
    },

    "utilization-container": {
      model: M.normalizeUtilization,
      render: R.renderUtilization
    },

    "deadlines-container": {
      model: M.normalizeDeadlines,
      render: R.renderDeadlines
    },

    "latency-container": {
      model: M.normalizeLatency,
      render: R.renderLatency
    },

    "analysis-container": {
      model: M.normalizeAnalysis,
      render: R.renderAnalysis
    },

    "scheduling-container": {
      model: M.normalizeScheduling,
      render: R.renderScheduling
    },

    "migration-container": {
      model: M.normalizeMigrations,
      render: R.renderMigrations
    },

    "summary-container": {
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

  function setActiveArea(area) {
    if (!AREA_STATE[area]) {
      return;
    }

    activeArea = area;
    if (area === "reproducibility") refreshExperimentList();
    if ((area === "comparison" || area === "analysis") && !state.running && !state.lastRaw &&
        !window.__inlineWorkload.length) loadLatestForComparison();
    if ((area === "analysis" || area === "comparison") && state.lastRaw &&
        state.lastRaw.workload && state.lastRaw.workload.task_count && !state.fullComparison) {
      runComparison(true);
    }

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

  function intOrNull(text) {
    if (text === null || text === undefined) return null;
    var trimmed = String(text).trim();
    if (trimmed === "") return null;
    var parsed = /^-?\d+$/.test(trimmed) ? Number(trimmed) : NaN;
    return Number.isSafeInteger(parsed) && parsed <= 2147483647 ? parsed : null;
  }

  function formatPhases(phases) {
    if (!phases || phases.length === 0) return "—";
    return phases
      .map(function (p) { return p.type + "-" + p.duration; })
      .join(" → ");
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
      phases: [] // Phases will be parsed separately in addTaskFromForm
    };
  }

  function getVal(id) {
    var el = document.getElementById(id);
    return el ? el.value : "";
  }

  function showTaskFormErrors(validation) {
    var el = document.getElementById("task-form-errors");
    if (!el) return;

    el.textContent = "";

    if (!validation || validation.valid) {
      el.hidden = true;
      return;
    }

    el.hidden = false;

    var heading = document.createElement("strong");
    heading.textContent = "TASK VALIDATION ERROR";
    el.appendChild(heading);

    var list = document.createElement("ul");
    validation.errors.forEach(function (error) {
      var item = document.createElement("li");
      item.textContent = error.field + ": " + error.message;
      list.appendChild(item);
    });
    el.appendChild(list);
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

  /*
   * ---------------------------------------------------------------
   * TASK CREATION FROM FORM
   * ---------------------------------------------------------------
   * Task 2.3: Wire form submission, validate using model.js functions,
   * display field-specific errors, add to workload, update displays.
   */

  function addTaskFromForm() {
    // Step 1: Read form values
    var task = readTaskForm();
    var wcet = getVal("task-wcet").trim();
    if (wcet) task.wcet = intOrNull(wcet) === null ? wcet : Number(wcet);

    // Step 2: Parse phases using model.js parsePhaseString
    var phaseInput = getVal("task-phases");
    var phaseResult = M.parsePhaseString(phaseInput);

    if (!phaseResult.valid) {
      // Show phase parsing errors
      var validation = {
        valid: false,
        errors: phaseResult.errors.map(function(err) {
          return {
            field: "Execution Phases",
            message: err
          };
        })
      };
      showTaskFormErrors(validation);
      setState("validation", "Invalid task", "Fix the task definition errors before adding.");
      return;
    }

    // Use parsed phases
    task.phases = phaseResult.phases;

    // Step 3: Validate using model.js validateTaskDefinition
    var validation = M.validateTaskDefinition(task);

    // Step 4: Check for duplicate task ID
    if (validation.valid) {
      var uniqueness = validateTaskUniqueness(task);
      if (!uniqueness.valid) {
        validation = {
          valid: false,
          errors: validation.errors.concat(uniqueness.errors)
        };
      }
    }

    // Step 5: Display field-specific validation errors if any
    if (!validation.valid) {
      showTaskFormErrors(validation);
      setState("validation", "Invalid task", "Fix the task definition errors before adding.");
      return;
    }

    // Step 6: Add task to window.__inlineWorkload array
    window.__inlineWorkload.push(task);

    // Step 7: Update workload table and summary displays
    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateConfigStrip();

    // Step 8: Clear form errors and auto-increment task ID for next task
    showTaskFormErrors({ valid: true, errors: [] });
    autoIncrementTaskId();

    // Step 9: Update status
    setState("idle", "Task added",
      "Task " + task.id + " added to workload. " +
      window.__inlineWorkload.length + " task(s) total.");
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

      var phaseResult = M.parsePhaseString(inputs[6].value);
      var task = {
        id: intOrNull(inputs[0].value),
        arrival: intOrNull(inputs[1].value),
        priority: intOrNull(inputs[2].value),
        deadline: intOrNull(inputs[3].value),
        period: intOrNull(inputs[4].value),
        phases: phaseResult.valid ? phaseResult.phases : []
      };
      var wcetText = String(inputs[5].value).trim();
      if (wcetText !== "") {
        var wcet = intOrNull(wcetText);
        task.wcet = wcet === null ? wcetText : wcet;
      }
      tasks.push(task);
    });

    window.__inlineWorkload = tasks;
    renderWorkloadTable();
    renderWorkloadSummary();
    updateConfigStrip();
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

  function createInlineTaskRow(task) {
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
        ? (task && task.phases ? (task.phases || []).map(function (p) { return p.type + ":" + p.duration; }).join(",") : "")
        : (task && task[key] !== null && task[key] !== undefined ? String(task[key]) : "");

      input.addEventListener("input", function () {
        syncInlineWorkloadFromDom();
      });

      wrapper.appendChild(input);
      row.appendChild(wrapper);
    });

    return row;
  }

  function addInlineTaskRow() {
    var list = document.getElementById("inline-task-list");
    if (!list) return;

    list.appendChild(createInlineTaskRow({}));
  }

  function renderInlineTaskList() {
    var list = document.getElementById("inline-task-list");
    if (!list) return;

    list.innerHTML = "";

    window.__inlineWorkload.forEach(function (task) {
      list.appendChild(createInlineTaskRow(task));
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

    var summary = M.calculateWorkloadSummary(tasks, cores);
    var items = [
      { label: "Tasks", value: summary.taskCount, source: "INPUT" },
      { label: "Cores", value: cores, source: "INPUT" },
      { label: "Total CPU Demand", value: summary.totalCpuDemand, source: "DERIVED" },
      { label: "Total I/O Demand", value: summary.totalIoDemand, source: "DERIVED" },
      { label: "CPU / I/O Ratio", value: summary.cpuIoRatio === Infinity ? "∞" :
        summary.cpuIoRatio === null ? M.NA : summary.cpuIoRatio.toFixed(2), source: "DERIVED" },
      { label: "Periodic CPU Demand (Σ C/T)", value: summary.utilization === null ? M.NA :
        summary.utilization.toFixed(3), source: "DERIVED" },
      { label: "Workload Type", value: summary.hasPeriodic ? "Includes periodic tasks" : "Aperiodic", source: "INPUT" }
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
      var sched = schedEl ? schedEl.value : "auto";
      schedulerConfig.textContent = sched === "auto" ? "Automatic selection" : M.schedulerLabel(sched);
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

    var scheduler = schedulerElement && schedulerElement.value ? schedulerElement.value : "auto";

    var coresValue = coresElement ? String(coresElement.value).trim() : "";
    var cores = coresValue === "" ? 1 : Number(coresValue);

    var quantumValue = quantumElement ? String(quantumElement.value).trim() : "";

    var payload = { scheduler: scheduler, cores: cores };

    if ((scheduler === "rr" || scheduler === "auto") && quantumValue !== "") {
      payload.quantum = Number(quantumValue);
    }

    payload.workload = { tasks: window.__inlineWorkload.slice() };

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

    var input = document.getElementById("input-quantum-value");
    var custom = input && input.value;
    function toggleQuantum() {
      if (input) {
        if (!input.readOnly) custom = input.value;
        input.readOnly = selector.value === "rr4";
        input.value = input.readOnly ? "4" : custom;
      }
      var isRR = selector.value === "auto" || selector.value === "rr" || selector.value === "rr4";
      quantumField.hidden = !isRR;
      var action = document.getElementById("run-action-label");
      if (action) action.textContent = selector.value === "auto" ? "EVALUATE & EXECUTE" : "EXECUTE SELECTED POLICY";
      updateConfigStrip();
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

  var schedulerCatalogRequest;

  function refreshSchedulerCatalogFromServer() {
    return client
      .getSchedulers()
      .then(function (response) {
        var catalog = Array.isArray(response)
          ? response
          : response && Array.isArray(response.schedulers)
            ? response.schedulers
            : [];

        var advanced = response && Array.isArray(response.advanced) ? response.advanced : [];
        if (!M.refreshSchedulers(catalog.concat(advanced))) return [];
        populateSchedulerSelects();
        return M.supportedSchedulers();
      })
      .catch(function () { return []; });
  }

  function populateSchedulerSelects() {
    var schedulerIds = M.supportedSchedulers();
    var selects = ["input-scheduler", "input-schedulers-compare"];

    selects.forEach(function (id) {
      var select = document.getElementById(id);
      if (!select) return;

      var currentValue = select.value;
      var isComparison = id === "input-schedulers-compare";
      var existing = Array.prototype.slice.call(select.options || []);
      var selectedIds = new Set(existing.filter(function (option) {
        return option.selected;
      }).map(function (option) {
        return option.value;
      }));
      var allSelected = existing.length === 0 || selectedIds.size === existing.length;

      while (select.firstChild) {
        select.removeChild(select.firstChild);
      }

      var options = isComparison ? schedulerIds : ["auto"].concat(schedulerIds);
      options.forEach(function (schedId) {
        var option = document.createElement("option");
        option.value = schedId;
        option.textContent = schedId === "auto" ? "Automatic selection" : M.schedulerLabel(schedId);
        if (isComparison) {
          option.selected = allSelected || selectedIds.has(schedId);
        } else {
          option.selected = schedId === (options.includes(currentValue) ? currentValue : "auto");
        }
        select.appendChild(option);
      });

      if (!isComparison) select.value = options.includes(currentValue) ? currentValue : "auto";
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

  function decisionCards(raw, comparison) {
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

    var profile = raw.workload && raw.workload.classification;
    if (profile && profile.valid === true) {
      realTimeValue = profile.deadlines === 0 ? "GENERAL"
        : profile.periodic_deadlines === profile.task_count ? "PERIODIC REAL-TIME"
        : profile.deadlines === profile.task_count ? "REAL-TIME" : "MIXED";
      realTimeReason = "Engine classification: " + profile.deadlines + " of " +
        profile.task_count + " tasks have a deadline, and " + profile.periodic_deadlines +
        " also have a period.";
    }

    cards.push({
      label: "REAL-TIME PROFILE",
      value: realTimeValue,
      reason: realTimeReason
    });

    var schedulerReason = raw.mode === "adaptive" && raw.adaptive && raw.adaptive.recommendation
      ? raw.adaptive.recommendation.reason
      : flow && flow.recommendation && flow.selectedScheduler &&
      flow.selectedScheduler !== flow.recommendation
        ? "The adaptive engine recommended " + M.schedulerLabel(flow.recommendation) +
          "; the experiment executed with the requested scheduler."
        : hybrid && hybrid.selectedPolicy
          ? "Hybrid engine selected policy: " + String(hybrid.selectedPolicy) +
            " \u2014 " + (hybrid.decisionReason || "reason returned by the engine.")
          : "The engine executed with the scheduler requested in the experiment.";

    if (comparison) {
      schedulerReason = comparison.reasons.join(" ") +
        (hybrid && hybrid.selectedPolicy ? " The selected Hybrid mode dispatched using " +
          hybrid.selectedPolicy + ". " + (hybrid.decisionReason || "") : "");
    }
    cards.push({
      label: "SELECTED SCHEDULER",
      value: comparison ? M.schedulerLabel(comparison.selected) :
        flow && flow.selectedScheduler ? M.schedulerLabel(flow.selectedScheduler) : M.NA,
      reason: schedulerReason
    });

    var feasibility = classification.engine && classification.engine.feasibility;

    cards.push({
      label: "MODEL / TRACE CHECK",
      value: feasibility || M.NA,
      reason: feasibility
        ? "Engine comparison of the periodic CPU-demand model and observed deadline outcomes."
        : "No feasibility verdict was returned for this run mode."
    });

    return cards;
  }

  function renderLabPanels(raw, comparison) {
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
      decisionHost.appendChild(R.renderDecisionBoard(decisionCards(raw, comparison)));
    }

    var workloadConfig = document.getElementById("config-workload");
    var schedulerConfig = document.getElementById("config-scheduler");
    var coresConfig = document.getElementById("config-cores");

    if (workloadConfig) {
      var taskCount = M.normalizeOverview(raw).taskCount;
      workloadConfig.textContent = taskCount + " task" + (taskCount !== 1 ? "s" : "");
    }

    if (schedulerConfig) {
      var selectedLabel = M.schedulerLabel(raw.scheduler);
      var modeLabel = M.schedulerLabel(raw.mode);
      schedulerConfig.textContent = modeLabel === selectedLabel
        ? selectedLabel : modeLabel + " \u2192 " + selectedLabel;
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

  function addHistoryEntry(raw, name, comparison, request) {
    if (!window.__ahsHistory) window.__ahsHistory = [];

    state.historyCounter++;

    window.__ahsHistory.push({
      id: state.historyCounter,
      name: name || "Run " + state.historyCounter,
      raw: raw,
      comparison: comparison,
      request: request,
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
        if (state.running || !entry || !entry.raw) return;
        showResult(entry.raw, entry.name || null, entry.comparison, entry.request);
      });
    }
  }

  /*
   * ---------------------------------------------------------------
   * SCHEDULER ANALYSIS DISPLAY
   * ---------------------------------------------------------------
   */

  function renderWorkloadClassification(classification) {
    var container = document.getElementById("workflow-classification");
    if (!container) return;
    container.textContent = "";
    container.appendChild(el("strong", null, classification.labels.join(" · ")));
    classification.rationale.forEach(function (reason) {
      container.appendChild(el("p", "panel-hint", reason));
    });
  }

  function showResult(raw, name, comparison, request) {
    storedLoad++;
    invalidateComparison();
    state.lastRaw = raw;
    state.recordedRequest = request;
    ["input-repro-experiment-id", "comparison-experiment-id"].forEach(function (id) {
      var input = document.getElementById(id);
      if (input) input.value = raw.experiment_id || "";
    });
    window.__lastAhsRaw = raw;

    renderAll(raw);

    try { R.buildReplayFromRaw(raw); } catch (e) { console.warn("Replay init failed", e); }
    bindReplayControlsOnce();
    bindReplayConsole();
    try { R.replayReset(); } catch (e) { console.warn("Replay reset failed", e); }

    renderLabPanels(raw, comparison);
    renderWorkloadClassification(M.classifyWorkload(raw));
    if (comparison) {
      state.fullComparison = comparison;
      showComparison(comparison);
    }
    renderSuitabilityFromComparison(comparison);

    var responseState = M.stateOf(raw);

    if (responseState === "empty") {
      setState("empty", "No experiment data", "The workload produced no execution data.");
    } else {
      setState("success", "Experiment complete", "Rendered from the authoritative API response.");
    }

    try { addHistoryEntry(raw, name, comparison, request); } catch (e) { console.warn("History update failed", e); }
    try { updateNavLabels(raw); } catch (e) { console.warn("Nav update failed", e); }

    try { R.replayReset(); R.startReplay(); } catch (e) { console.warn("Replay start failed", e); }

    setActiveArea("execution");
  }

  async function runExperiment() {
    if (state.running || state.comparing) return;

    var payload = formPayload();
    var automatic = payload.scheduler === "auto";
    var validation = M.validateRequest(payload);
    if (automatic && !payload.workload.tasks.length) {
      validation.errors.push({field: "workload", message: "Create at least one task."});
    }
    if (payload.scheduler === "rr" && payload.quantum === undefined) {
      validation.errors.push({field: "quantum", message: "Enter a positive integer quantum."});
    }
    validation.valid = validation.errors.length === 0;
    showValidationErrors(validation);
    if (!validation.valid) {
      setState("validation", "Configuration invalid", "Review the workload and run settings.");
      return;
    }

    // Keep the classification, every trial, and the final run on one snapshot.
    payload = JSON.parse(JSON.stringify(payload));
    storedLoad++;
    invalidateComparison();
    var generation = comparisonGeneration;
    state.lastRaw = null;
    state.running = true;
    if (runButton) runButton.disabled = true;

    R.replayPause();
    R.replayReset();
    clearCurrentResult();
    clearViews();
    updateNavLabels(null);
    window.__lastAhsRaw = null;
    ["decision-board-host", "event-stream", "task-states", "task-pool-cards",
      "ready-queue-strip", "suitability-container", "workflow-classification"].forEach(function (id) {
      var holder = document.getElementById(id);
      if (holder) holder.textContent = "";
    });

    var comparison = null;
    var selectedTrial = null;
    try {
      if (automatic) {
        setActiveArea("analysis");
        setState("loading", "Preparing workload classification", "Loading the engine's scheduler catalog.");
        var schedulers = await schedulerCatalogRequest;
        if (generation !== comparisonGeneration) return;
        if (!schedulers.length) {
          schedulerCatalogRequest = refreshSchedulerCatalogFromServer();
          schedulers = await schedulerCatalogRequest;
        }
        if (generation !== comparisonGeneration) return;
        if (!schedulers.length) throw new Error("The engine scheduler catalog is unavailable.");

        setState("loading", "Classifying workload", "The engine is profiling the submitted tasks and core count.");
        var classified = await client.classifyWorkload(schedulerPayload(payload, schedulers[0]));
        if (generation !== comparisonGeneration) return;
        if (!classified.execution || !classified.execution.skipped) {
          throw new Error("The engine did not return a valid workload profile.");
        }
        var profile = M.verifyWorkloadProfile(classified, payload);
        renderWorkloadClassification(M.classifyWorkload(classified));

        var runs = await evaluateSchedulers(payload, schedulers, generation, function (id, index) {
          setState("loading", "Evaluating " + M.schedulerLabel(id),
            "Engine trial " + (index + 1) + " of " + schedulers.length + ".");
        }, function (raw, request) {
          M.verifyTrial(raw, request);
          if (JSON.stringify(raw.workload.classification) !== JSON.stringify(profile)) {
            throw new Error("The trial workload profile differs from classification.");
          }
        });
        if (generation !== comparisonGeneration) return;
        comparison = M.aggregateComparison(runs);
        comparison.source = comparisonSource(payload);
        var selected = comparison.winner || comparison.tied[0];
        if (!selected || comparison.rows.some(function (row) { return row.error; })) {
          comparison.incomplete = true;
          var message = selected ? "Scheduler evaluation could not verify every candidate. Review the failed trials." :
            "No scheduler completed a comparable trial.";
          comparison.reasons = [message];
          showComparison(comparison);
          renderSuitabilityFromComparison(comparison);
          throw new Error(message);
        }
        if (comparison.tie) {
          comparison.reasons.push(M.schedulerLabel(selected) +
            " was selected by policy applicability, then by policy identifier for equal applicability.");
        }
        comparison.selected = selected;
        comparison.automatic = true;
        state.fullComparison = comparison;
        showComparison(comparison);
        renderSuitabilityFromComparison(comparison);

        selectedTrial = runs.find(function (run) { return run.scheduler === selected; }).raw;
        var decisionHost = document.getElementById("decision-board-host");
        if (decisionHost) decisionHost.appendChild(R.renderDecisionBoard([{
          label: "SELECTED SCHEDULER",
          value: M.schedulerLabel(selected),
          reason: comparison.reasons.join(" ")
        }]));
        var rrTrial = comparison.rows.find(function (row) { return row.scheduler === "rr"; });
        payload = schedulerPayload(payload, selected);
        payload.metadata = Object.assign({}, payload.metadata, {
          "dashboard_selection_policies": schedulers.join(","),
          "dashboard_selection_rr_quantum": rrTrial && rrTrial.quantum > 0 ? String(rrTrial.quantum) : ""
        });
      }

      setState("loading", "Executing " + M.schedulerLabel(payload.scheduler),
        "Running the selected policy in the AHS-RTOS engine.");
      state.lastRequest = payload;
      var raw = await client.postExperiment(payload);
      if (generation !== comparisonGeneration) return;
      if (M.stateOf(raw) === "error") throw new Error("The API returned an invalid experiment result.");
      if (selectedTrial && !sameExecution(selectedTrial, raw)) {
        throw new Error("The final execution differs from the selected scheduler's trial.");
      }
      showResult(raw, payload.experimentName || null, comparison, payload);
    } catch (error) {
      if (generation !== comparisonGeneration) return;
      setState("error", "Experiment failed",
        (error.message || "The API request failed.") + (error.code ? " [" + error.code + "]" : ""));
    } finally {
      state.running = false;
      if (runButton) runButton.disabled = false;
    }
  }

  function sameExecution(trial, final) {
    return ["mode", "scheduler", "quantum", "core_count", "workload", "execution"].every(function (key) {
      return JSON.stringify(trial[key]) === JSON.stringify(final[key]);
    });
  }

  /*
   * ---------------------------------------------------------------
   * COMPARISON LAB
   * ---------------------------------------------------------------
   */

  var comparisonGeneration = 0;
  function invalidateComparison() {
    comparisonGeneration++;
    state.comparing = false;
    state.comparison = null;
    state.fullComparison = null;
    var container = document.getElementById("comparison-container");
    if (container) container.textContent = "";
    var status = document.getElementById("comparison-status");
    if (status) status.textContent = "Awaiting comparison";
    ["btn-run-comparison", "btn-compare"].forEach(function (id) {
      var button = document.getElementById(id);
      if (button) button.disabled = false;
    });
  }

  function recordedPayload(raw) {
    var tasks = raw.workload.tasks.map(function (t) {
      return { id: t.id, arrival: t.arrival, priority: t.priority, deadline: t.deadline,
        period: t.period, wcet: t.wcet, phases: t.phases };
    });
    var mode = raw.mode === "phase17" || raw.mode === "phase16" ? "gedf" :
      raw.mode === "phase15" ? "balanced-hybrid" :
      raw.mode === "phase13" || raw.mode === "phase14" ? "hybrid" : raw.mode;
    var metadata = state.recordedRequest && state.recordedRequest.metadata;
    var trialQuantum = Number(metadata && metadata.dashboard_selection_rr_quantum);
    return {scheduler: mode, cores: raw.core_count, workload: {tasks: tasks},
      quantum: Number.isInteger(trialQuantum) && trialQuantum > 0 && trialQuantum <= 2147483647
        ? trialQuantum : mode === "rr" ? raw.quantum : undefined};
  }

  function schedulerPayload(base, scheduler) {
    var payload = Object.assign({}, base, {scheduler: scheduler});
    if (scheduler !== "rr") delete payload.quantum;
    return payload;
  }

  async function evaluateSchedulers(base, schedulers, generation, onProgress, verify) {
    var runs = [];
    for (var i = 0; i < schedulers.length && generation === comparisonGeneration; i++) {
      var scheduler = schedulers[i];
      onProgress(scheduler, i);
      try {
        var payload = schedulerPayload(base, scheduler);
        var raw = await client.compareRun(payload);
        if (verify) verify(raw, payload);
        runs.push({scheduler: scheduler, raw: raw});
      } catch (error) {
        runs.push({scheduler: scheduler, error: true, message: error.message});
      }
    }
    return runs;
  }

  function comparisonSource(payload, recorded) {
    return (recorded ? "Experiment " + recorded.experiment_id : "Workload editor") +
      " · " + payload.workload.tasks.length + " tasks · " + payload.cores + " core(s)";
  }

  function showComparison(comparison) {
    state.comparison = comparison;
    var container = document.getElementById("comparison-container");
    if (container) {
      container.textContent = "";
      container.appendChild(R.renderComparison(comparison));
    }
    var status = document.getElementById("comparison-status");
    if (status) {
      var evaluated = comparison.rows.filter(function (row) { return row.evaluable; }).length;
      var summary = evaluated + " OF " + comparison.rows.length + " RUNS COMPLETED";
      if (comparison.incomplete) summary += " — EVALUATION INCOMPLETE";
      else if (comparison.automatic) {
        summary += " — SELECTED: " + M.schedulerLabel(comparison.selected);
        if (comparison.tie) summary += " (MEASURED TIE)";
      }
      else if (comparison.tie) summary += " — MEASURED TIE";
      else if (comparison.winner) summary += " — RECOMMENDED: " + M.schedulerLabel(comparison.winner);
      status.textContent = summary;
    }
  }

  async function runComparison(allPolicies) {
    if (state.running || state.comparing) return;

    var selector = document.getElementById("input-schedulers-compare");
    var status = document.getElementById("comparison-status");
    var buttons = ["btn-run-comparison", "btn-compare"].map(function (id) {
      return document.getElementById(id);
    }).filter(Boolean);
    if (!selector) return;

    var schedulers = allPolicies ? M.supportedSchedulers() :
      Array.from(selector.options || []).filter(function (option) { return option.selected; })
        .map(function (option) { return option.value; });
    var recorded = state.lastRaw && state.lastRaw.workload && state.lastRaw.workload.task_count > 0 ? state.lastRaw : null;
    var basePayload = recorded ? recordedPayload(recorded) : formPayload();
    var metadata = recorded && state.recordedRequest && state.recordedRequest.metadata;
    var originalPolicies = metadata && metadata.dashboard_selection_policies;
    var replaySelection = allPolicies && typeof originalPolicies === "string" && originalPolicies.length > 0;
    if (replaySelection) schedulers = originalPolicies.split(",");
    if (!basePayload.workload.tasks.length || schedulers.length === 0) {
      if (status) status.textContent = !basePayload.workload.tasks.length
        ? "Load a stored experiment or add tasks to the editor."
        : "SELECT AT LEAST ONE SCHEDULER";
      return;
    }
    var generation = ++comparisonGeneration;
    state.comparing = true;
    buttons.forEach(function (button) { button.disabled = true; });

    var runs = await evaluateSchedulers(basePayload, schedulers, generation, function (id, index) {
      if (status) status.textContent = "RUNNING " + M.schedulerLabel(id) +
        " (" + (index + 1) + "/" + schedulers.length + ")";
    }, replaySelection ? M.verifyTrial : undefined);
    if (generation !== comparisonGeneration) return;
    state.comparing = false;
    buttons.forEach(function (button) { button.disabled = false; });

    var comparison = M.aggregateComparison(runs);
    comparison.selected = recorded ? basePayload.scheduler : null;
    comparison.source = comparisonSource(basePayload, recorded);
    if (replaySelection) {
      var selectedTrial = runs.find(function (run) { return run.scheduler === comparison.selected; });
      if (!comparison.rows.some(function (row) { return row.error; }) &&
          selectedTrial && selectedTrial.raw && sameExecution(selectedTrial.raw, recorded) &&
          (comparison.winner || comparison.tied[0]) === comparison.selected) {
        comparison.automatic = true;
        comparison.reasons.push("The stored trial configuration reproduced the automatic selection.");
        var decision = document.getElementById("decision-board-host");
        if (decision) {
          decision.textContent = "";
          decision.appendChild(R.renderDecisionBoard(decisionCards(recorded, comparison)));
        }
      } else {
        comparison.incomplete = true;
        comparison.reasons.push("The current trials did not reproduce the stored selection and execution.");
      }
    }
    if ((replaySelection || M.supportedSchedulers().every(function (id) { return schedulers.includes(id); })) &&
        !(state.fullComparison && state.fullComparison.automatic)) {
      state.fullComparison = comparison;
      renderSuitabilityFromComparison(comparison);
    }
    showComparison(comparison);
  }

  function renderSuitabilityFromComparison(aggregated) {
    var container = document.getElementById("suitability-container");
    if (!container) return;

    container.textContent = "";
    if (!aggregated || !aggregated.rows) {
      container.textContent = "Compare schedulers to see measured results for this workload.";
      return;
    }

    container.appendChild(R.renderComparison(aggregated));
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
      container.appendChild(Repro.renderExperimentList(list, function (id) {
        document.getElementById("input-repro-experiment-id").value = id;
        loadStoredExperiment(id, container);
      }));
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div", "empty-note", "List failed: " + (e.message || "network")));
    });
  }

  var storedLoad = 0;
  function loadLatestForComparison() {
    var generation = comparisonGeneration;
    var ticket = ++storedLoad;
    var status = document.getElementById("comparison-load-status");
    client.listExperiments().then(async function (list) {
      var ids = (list.experiments || []).slice().sort(function (a, b) {
        return Number(b.slice(4)) - Number(a.slice(4));
      });
      for (var id of ids) {
        if (ticket !== storedLoad || generation !== comparisonGeneration || state.lastRaw) return;
        var raw, request;
        try {
          [raw, request] = await Promise.all([client.getExperimentResult(id), client.getExperimentRequest(id)]);
        } catch (error) { continue; }
        if (ticket !== storedLoad || generation !== comparisonGeneration || state.lastRaw ||
            (activeArea !== "comparison" && activeArea !== "analysis")) return;
        if (raw.experiment_id === id && raw.workload && raw.workload.task_count && raw.execution && !raw.execution.skipped) {
          var area = activeArea;
          showResult(raw, id, null, request);
          setActiveArea(area);
          return;
        }
      }
      if (status && ticket === storedLoad) status.textContent = "No completed stored workload. Add tasks in the workload editor.";
    }).catch(function (e) { if (status && ticket === storedLoad) status.textContent = e.message; });
  }

  function loadStoredExperiment(id, status) {
    if (state.running) return;
    if (!id) { status.textContent = "Choose a stored experiment."; return; }
    var ticket = ++storedLoad;
    status.textContent = "Loading " + id;
    Promise.all([client.getExperimentResult(id), client.getExperimentRequest(id)]).then(function (results) {
      if (ticket !== storedLoad) return;
      var raw = results[0];
      if (raw.experiment_id !== id) throw new Error("Stored result identity mismatch");
      showResult(raw, id, null, results[1]);
      setActiveArea("comparison");
      status.textContent = id + " loaded";
    }).catch(function (e) {
      if (ticket === storedLoad) status.textContent = "Load failed for " + id + ". " + e.message;
    });
  }

  function loadManifest() {
    var idEl = document.getElementById("input-repro-experiment-id");
    var container = document.getElementById("repro-manifest-container");
    if (!idEl || !container) return;
    var id = idEl.value.trim() || (state.lastRaw && state.lastRaw.experiment_id);
    if (!id) { container.textContent=""; container.appendChild(el("div","empty-note","Enter an experiment ID")); return; }
    container.textContent = ""; container.appendChild(el("div","empty-note","Loading manifest for "+id+"..."));
    client.getExperimentManifest(id).then(function (manifest) {
      container.textContent = "";
      container.appendChild(Repro.renderManifest(manifest));
    }).catch(function (e) {
      container.textContent = "";
      container.appendChild(el("div","empty-note","Manifest load failed: " + (e.message || "network")));
    });
  }

  function replayExperiment() {
    var idEl = document.getElementById("input-repro-experiment-id");
    var container = document.getElementById("repro-replay-container");
    if (!idEl || !container) return;
    var id = idEl.value.trim() || (state.lastRaw && state.lastRaw.experiment_id);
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
    var id = idEl.value.trim() || (state.lastRaw && state.lastRaw.experiment_id);
    if (!id) { container.textContent=""; container.appendChild(el("div","empty-note","Enter an experiment ID to validate")); return; }
    client.validateStoredExperiment(id).then(function (report) {
      if ((idEl.value.trim() || (state.lastRaw && state.lastRaw.experiment_id)) !== id) return;
      container.textContent = "";
      container.appendChild(Repro.renderValidation(report));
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
    storedLoad++;
    invalidateComparison();
    window.__inlineWorkload = [];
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
    var classification = document.getElementById("workflow-classification");
    if (classification) classification.textContent = "Create a workload and run the experiment.";
    renderSuitabilityFromComparison(null);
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

    if (play) play.addEventListener("click", function () { R.replayPlay(); });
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
        addInlineTaskRow();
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

    var load = document.getElementById("load-comparison-experiment");
    if (load) load.addEventListener("click", function () {
      var id = document.getElementById("comparison-experiment-id").value.trim() ||
        (state.lastRaw && state.lastRaw.experiment_id);
      loadStoredExperiment(id, document.getElementById("comparison-load-status"));
    });

    var runComparisonButton = document.getElementById("btn-run-comparison");
    if (runComparisonButton) {
      runComparisonButton.addEventListener("click", function () {
        var input = document.getElementById("comparison-experiment-id");
        var id = input && input.value.trim();
        if (id && (!state.lastRaw || id !== state.lastRaw.experiment_id)) {
          loadStoredExperiment(id, document.getElementById("comparison-load-status"));
        } else runComparison();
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
    bindReproducibilityControls();

    renderWorkloadTable();
    renderWorkloadSummary();
    renderInlineTaskList();
    updateConfigStrip();

    setState("idle", "Ready", "Create tasks, build a workload, and run the AHS-RTOS engine.");

    schedulerCatalogRequest = refreshSchedulerCatalogFromServer();
    // Phase 23: preload benchmark profiles
    refreshBenchmarkProfiles();

    checkHealth(function () {
      if (window.__inlineWorkload.length) runExperiment();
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
