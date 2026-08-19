/*
 * AHS-RTOS Phase 21 Dashboard — Main Controller
 *
 * Responsibilities:
 *   - Own application state.
 *   - Build request payloads.
 *   - Validate requests against the Phase 20 API rules (client-side
 *     feedback; the API remains the authority).
 *   - Call the Phase 20 REST API.
 *   - Pass authoritative API results to AhsModel.
 *   - Pass normalized view models to AhsRender.
 *   - Wire navigation, replay controls and the comparison lab.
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
    live: {
      nav: "nav-live",
      sections: ["view-live"]
    },

    control: {
      nav: "nav-control",
      sections: ["view-control"]
    },

    comparison: {
      nav: "nav-comparison",
      sections: ["comparison-lab"]
    }
  };

  var activeArea = "live";

  function setActiveArea(area) {
    if (!AREA_STATE[area]) {
      return;
    }

    activeArea = area;

    Object.keys(AREAS).forEach(function (key) {
      var definition = AREAS[key];
      var navButton =
        document.getElementById(
          definition.nav
        );

      var active =
        key === area;

      if (navButton) {
        navButton.classList
          ? navButton.classList.toggle(
              "active",
              active
            )
          : (navButton.className = (
              "nav-item" +
              (active ? " active" : "")
            ));

        if (active) {
          navButton.setAttribute(
            "aria-current",
            "page"
          );
        } else {
          navButton.removeAttribute &&
            navButton.removeAttribute(
              "aria-current"
            );
        }
      }

      definition.sections.forEach(
        function (id) {
          var section =
            document.getElementById(id);

          if (!section) {
            return;
          }

          if (section.classList) {
            section.classList.toggle(
              "area-active",
              active
            );
          } else {
            section.style.display =
              active
                ? ""
                : "none";
          }
        }
      );
    });

    if (typeof window !== "undefined") {
      window.__ahsDashboardArea =
        area;
    }
  }

  var AREA_STATE = {
    live: true,
    control: true,
    comparison: true
  };

  function bindAreaNavigation() {
    Object.keys(AREAS).forEach(
      function (key) {
        var navButton =
          document.getElementById(
            AREAS[key].nav
          );

        if (!navButton) {
          return;
        }

        navButton.addEventListener(
          "click",
          function () {
            setActiveArea(key);
          }
        );
      }
    );
  }

  /*
   * ---------------------------------------------------------------
   * DOM REFERENCES
   * ---------------------------------------------------------------
   */

  var statusStrip =
    document.getElementById(
      "status-strip"
    );

  var statusTitle =
    document.getElementById(
      "status-title"
    );

  var statusMessage =
    document.getElementById(
      "status-message"
    );

  var footerApi =
    document.getElementById(
      "footer-api"
    );

  var runButton =
    document.getElementById(
      "btn-run"
    );

  var form =
    document.getElementById(
      "experiment-form"
    );

  var formErrors =
    document.getElementById(
      "form-errors"
    );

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
    lastRequest: null
  };

  /*
   * ---------------------------------------------------------------
   * STATUS
   * ---------------------------------------------------------------
   */

  function setState(
    nextState,
    title,
    message
  ) {
    var normalized =
      String(nextState || "idle")
        .toLowerCase();

    state.phase =
      normalized.toUpperCase();

    if (typeof window !== "undefined") {
      window.__ahsDashboardState =
        normalized;
    }

    if (statusStrip) {
      statusStrip.setAttribute(
        "data-state",
        normalized
      );
    }

    if (statusTitle) {
      statusTitle.textContent =
        title;
    }

    if (statusMessage) {
      statusMessage.textContent =
        message;
    }
  }

  function clearCurrentResult() {
    state.lastRaw = null;
    window.__lastAhsRaw = null;
  }

  function addHistoryEntry(raw, name) {
    if (!raw || typeof raw !== "object") {
      return null;
    }

    if (!window.__ahsHistory) {
      window.__ahsHistory = [];
    }

    state.historyCounter += 1;

    var entry = {
      index: state.historyCounter,
      name: name || null,
      raw: raw
    };

    window.__ahsHistory.push(entry);
    return entry;
  }

  function updateNavLabels(raw) {
    var apiStatus =
      document.getElementById(
        "nav-api-status"
      );

    var experimentName =
      document.getElementById(
        "nav-current-experiment"
      );

    if (apiStatus) {
      apiStatus.textContent =
        "online";
    }

    if (experimentName) {
      var rawMode =
        raw && raw.mode
          ? raw.mode
          : raw && raw.workload_source
            ? raw.workload_source
            : "reference";

      var rawId =
        raw && raw.experiment_id
          ? String(raw.experiment_id)
          : "";

      experimentName.textContent =
        rawId
          ? rawId + " · " + rawMode
          : rawMode;
    }

    return raw;
  }

  window.__ahsDashboard =
    window.__ahsDashboard || {};

  window.__ahsDashboard.getState =
    function () {
      return String(
        state.phase || "IDLE"
      ).toLowerCase();
    };

  window.__ahsDashboard.getRawResult =
    function () {
      return state.lastRaw;
    };

  window.__ahsDashboard.runExperiment =
    function () {
      runExperiment();
    };

  window.__ahsDashboard.getSnapshot =
    function () {
      return {
        state:
          window.__ahsDashboard.getState(),
        running:
          !!state.running,
        comparing:
          !!state.comparing,
        lastRaw:
          state.lastRaw,
        comparison:
          state.comparison,
        phase:
          state.phase
      };
    };

  window.__ahsDashboard.getComparison =
    function () {
      return state.comparison;
    };

  window.__ahsDashboard.setArea =
    function (area) {
      setActiveArea(area);
    };

  /*
   * ---------------------------------------------------------------
   * VIEW MANAGEMENT
   * ---------------------------------------------------------------
   */

  function getHolder(
    id
  ) {
    var container =
      document.getElementById(id);

    if (!container) {
      return null;
    }

    return (
      container.querySelector(
        ".view-holder"
      ) ||
      container
    );
  }

  function clearViews() {
    Object.keys(VIEWS).forEach(
      function (id) {
        var holder =
          getHolder(id);

        if (holder) {
          holder.textContent = "";
        }
      }
    );

    EXTRA_SECTIONS.forEach(
      function (section) {
        var holder =
          getHolder(
            section.id
          );

        if (holder) {
          holder.textContent = "";
        }
      }
    );
  }

  function renderAll(
    raw
  ) {
    Object.keys(VIEWS).forEach(
      function (id) {
        var view =
          VIEWS[id];

        var holder =
          getHolder(id);

        if (
          !holder ||
          typeof view.model !==
            "function" ||
          typeof view.render !==
            "function"
        ) {
          return;
        }

        var model =
          view.model(raw);

        holder.textContent = "";

        if (
          model !== null &&
          model !== undefined
        ) {
          holder.appendChild(
            view.render(model)
          );
        } else {
          holder.appendChild(
            R.emptyNote(
              "No data was returned for this view.",
              "N/A"
            )
          );
        }
      }
    );

    EXTRA_SECTIONS.forEach(
      function (section) {
        var holder =
          getHolder(
            section.id
          );

        if (!holder) {
          return;
        }

        var model =
          section.model(raw);

        holder.textContent = "";

        if (
          model !== null &&
          model !== undefined
        ) {
          holder.appendChild(
            section.render(
              model
            )
          );
        } else {
          holder.appendChild(
            R.emptyNote(
              "This experiment did not produce a " +
                section.label.toLowerCase() +
                ".",
              "N/A"
            )
          );
        }
      }
    );
  }

  /*
   * ---------------------------------------------------------------
   * INLINE WORKLOAD EDITOR
   * ---------------------------------------------------------------
   *
   * Form-based task definition.  This is request construction only;
   * the dashboard never executes the workload.
   */

  window.__inlineWorkload =
    window.__inlineWorkload ||
    [];

  function parsePhasesString(
    text
  ) {
    if (!text) {
      return [];
    }

    return text
      .split(",")
      .map(
        function (token) {
          var trimmed =
            token.trim();

          if (!trimmed) {
            return null;
          }

          var match =
            trimmed.match(
              /^([A-Za-z]+)\s*:\s*(\d+)$/
            );

          if (match) {
            return {
              type:
                match[1].toUpperCase(),

              duration:
                parseInt(
                  match[2],
                  10
                )
            };
          }

          var duration =
            parseInt(
              trimmed,
              10
            );

          if (
            !isNaN(duration)
          ) {
            return {
              type: "CPU",
              duration: duration
            };
          }

          return null;
        }
      )
      .filter(
        function (item) {
          return item !== null;
        }
      );
  }

  function intOrNull(
    text
  ) {
    if (
      text === null ||
      text === undefined
    ) {
      return null;
    }

    var trimmed =
      String(text).trim();

    if (trimmed === "") {
      return null;
    }

    var parsed =
      parseInt(trimmed, 10);

    return isNaN(parsed)
      ? null
      : parsed;
  }

  function emptyInlineTask() {
    return {
      id: null,
      arrival: 0,
      priority: 1,
      deadline: null,
      period: null,
      wcet: null,
      phases: []
    };
  }

  function renderInlineTaskList() {
    var list =
      document.getElementById(
        "inline-task-list"
      );

    if (!list) {
      return;
    }

    list.textContent = "";

    if (
      window.__inlineWorkload
        .length === 0
    ) {
      list.appendChild(
        document.createElement("div")
      );

      list.textContent =
        "No inline tasks. Use Add Task to define the first task.";

      return;
    }

    window.__inlineWorkload.forEach(
      function (task, index) {
        var row =
          document.createElement(
            "div"
          );

        row.className =
          "inline-task-row";

        function field(
          label,
          key,
          placeholder
        ) {
          var wrapper =
            document.createElement(
              "label"
            );

          wrapper.className =
            "inline-field";

          wrapper.appendChild(
            document.createTextNode(
              label
            )
          );

          var input =
            document.createElement(
              "input"
            );

          input.type = "text";
          input.inputMode =
            "numeric";
          input.className =
            "inline-input";
          input.placeholder =
            placeholder || "";
          input.value =
            task[key] === null ||
            task[key] === undefined
              ? ""
              : String(task[key]);

          input.addEventListener(
            "input",
            function () {
              task[key] =
                intOrNull(
                  input.value
                );

              if (
                key === "wcet" &&
                task.phases.length === 0 &&
                task[key] !== null
              ) {
                task.phases = [
                  {
                    type: "CPU",
                    duration: task[key]
                  }
                ];

                var phasesInput =
                  row.querySelector(
                    ".inline-phases"
                  );

                if (phasesInput) {
                  phasesInput.value =
                    "CPU:" +
                    task[key];
                }
              }
            }
          );

          wrapper.appendChild(
            input
          );

          row.appendChild(
            wrapper
          );
        }

        field("ID", "id", "0");
        field(
          "Arrival",
          "arrival",
          "0"
        );
        field(
          "Priority",
          "priority",
          "1"
        );
        field(
          "Deadline",
          "deadline",
          "20"
        );
        field(
          "Period",
          "period",
          "20"
        );
        field("WCET", "wcet", "5");

        var phasesLabel =
          document.createElement(
            "label"
          );

        phasesLabel.className =
          "inline-field phases-field";

        phasesLabel.appendChild(
          document.createTextNode(
            "Phases (CPU:8,IO:4)"
          )
        );

        var phasesInput =
          document.createElement(
            "input"
          );

        phasesInput.type =
          "text";
        phasesInput.className =
          "inline-input inline-phases";
        phasesInput.placeholder =
          "CPU:8,IO:4,CPU:3";
        phasesInput.value =
          (task.phases || [])
            .map(
              function (phase) {
                return (
                  phase.type +
                  ":" +
                  phase.duration
                );
              }
            )
            .join(",");

        phasesInput.addEventListener(
          "input",
          function () {
            task.phases =
              parsePhasesString(
                phasesInput.value
              );
          }
        );

        phasesLabel.appendChild(
          phasesInput
        );

        row.appendChild(
          phasesLabel
        );

        var deleteButton =
          document.createElement(
            "button"
          );

        deleteButton.type =
          "button";
        deleteButton.className =
          "btn-danger";
        deleteButton.textContent =
          "Remove";

        deleteButton.addEventListener(
          "click",
          function () {
            window.__inlineWorkload.splice(
              index,
              1
            );

            renderInlineTaskList();
          }
        );

        row.appendChild(
          deleteButton
        );

        list.appendChild(
          row
        );
      }
    );
  }

  function bindInlineEditor() {
    var selector =
      document.getElementById(
        "input-workload"
      );

    var addButton =
      document.getElementById(
        "btn-add-task"
      );

    var clearButton =
      document.getElementById(
        "btn-clear-workload"
      );

    var editor =
      document.getElementById(
        "inline-workload-editor"
      );

    function showEditor(visible) {
      if (!editor) {
        return;
      }

      if (editor.classList) {
        editor.classList.toggle(
          "open",
          visible
        );

        editor.hidden =
          !visible;
      } else {
        editor.style.display =
          visible
            ? "block"
            : "none";
      }
    }

    if (selector) {
      selector.addEventListener(
        "change",
        function () {
          showEditor(
            selector.value ===
              "inline"
          );
        }
      );
    }

    if (addButton) {
      addButton.addEventListener(
        "click",
        function () {
          window.__inlineWorkload.push(
            emptyInlineTask()
          );

          if (selector) {
            selector.value =
              "inline";
          }

          showEditor(true);
          renderInlineTaskList();
        }
      );
    }

    if (clearButton) {
      clearButton.addEventListener(
        "click",
        function () {
          window.__inlineWorkload =
            [];

          renderInlineTaskList();

          if (selector) {
            selector.value =
              "examples/workloads/basic_workload.txt";
          }

          showEditor(false);
        }
      );
    }

    renderInlineTaskList();
  }

  /*
   * ---------------------------------------------------------------
   * REQUEST PAYLOAD
   * ---------------------------------------------------------------
   */

  function formPayload() {
    var schedulerElement =
      document.getElementById(
        "input-scheduler"
      );

    var workloadElement =
      document.getElementById(
        "input-workload"
      );

    var coresElement =
      document.getElementById(
        "input-cores"
      );

    var quantumElement =
      document.getElementById(
        "input-quantum-value"
      );

    var nameElement =
      document.getElementById(
        "input-name"
      );

    var descriptionElement =
      document.getElementById(
        "input-description"
      );

    var scheduler =
      schedulerElement &&
      schedulerElement.value
        ? schedulerElement.value
        : "phase17";

    var workload =
      workloadElement
        ? workloadElement.value
        : null;

    var coresValue =
      coresElement
        ? String(
            coresElement.value
          ).trim()
        : "";

    var cores =
      coresValue === ""
        ? 1
        : parseInt(
            coresValue,
            10
          );

    var quantumValue =
      quantumElement
        ? String(
            quantumElement.value
          ).trim()
        : "";

    var payload = {
      scheduler:
        scheduler,
      cores:
        cores
    };

    if (
      scheduler === "rr" &&
      quantumValue !== ""
    ) {
      payload.quantum =
        parseInt(
          quantumValue,
          10
        );
    }

    var name =
      nameElement &&
      nameElement.value &&
      String(
        nameElement.value
      ).trim() !== ""
        ? String(
            nameElement.value
          ).trim()
        : null;

    var description =
      descriptionElement &&
      descriptionElement.value &&
      String(
        descriptionElement.value
      ).trim() !== ""
        ? String(
            descriptionElement.value
          ).trim()
        : null;

    if (name) {
      payload.experimentName =
        name;
    }

    if (description) {
      payload.description =
        description;
    }

    if (
      workload ===
      "inline"
    ) {
      payload.workload = {
        tasks:
          window.__inlineWorkload
            .slice()
      };
    } else if (
      workload &&
      workload !== ""
    ) {
      payload.workload = {
        file:
          workload
      };
    } else {
      payload.workload = {};
    }

    return payload;
  }

  function showValidationErrors(
    validation
  ) {
    if (!formErrors) {
      return;
    }

    formErrors.textContent = "";

    if (
      !validation ||
      validation.valid
    ) {
      formErrors.hidden = true;
      return;
    }

    formErrors.hidden = false;

    var heading =
      document.createElement(
        "strong"
      );

    heading.textContent =
      "Configuration requires attention before submission:";

    formErrors.appendChild(
      heading
    );

    var list =
      document.createElement(
        "ul"
      );

    validation.errors.forEach(
      function (error) {
        var item =
          document.createElement(
            "li"
          );

        item.textContent =
          error.field +
          ": " +
          error.message;

        list.appendChild(
          item
        );
      }
    );

    formErrors.appendChild(
      list
    );
  }

  /*
   * ---------------------------------------------------------------
   * HEALTH
   * ---------------------------------------------------------------
   */

  function checkHealth(onReady) {
    var pill =
      document.getElementById(
        "server-status"
      );

    var text =
      document.getElementById(
        "server-status-text"
      );

    if (!pill || !text) {
      return Promise.resolve(false);
    }

    return client
      .getHealth()
      .then(
        function (health) {
          var online =
            health &&
            health.status ===
              "ok";

          pill.setAttribute(
            "data-state",
            online
              ? "ok"
              : "error"
          );

          text.textContent =
            online
              ? "API: online"
              : "API: error";

          if (footerApi) {
            footerApi.textContent =
              "API: " +
              (
                online
                  ? "online"
                  : "error"
              ) +
              " (health status: " +
              (
                health &&
                health.status
                  ? health.status
                  : "unknown"
              ) +
              ")";
          }

          if (runButton) {
            runButton.disabled =
              false;
          }

          if (online && typeof onReady === "function") {
            onReady();
          }

          return online;
        }
      )
      .catch(
        function (error) {
          pill.setAttribute(
            "data-state",
            "error"
          );

          text.textContent =
            "API: offline";

          if (footerApi) {
            footerApi.textContent =
              "API: offline";
          }

          if (runButton) {
            runButton.disabled =
              false;
          }

          setState(
            "error",
            "API offline",
            error &&
            error.message
              ? error.message
              : "Could not reach the AHS-RTOS API."
          );

          return false;
        }
      );
  }

  /*
   * ---------------------------------------------------------------
   * LAB PANELS (EVENT CONSOLE / TASK LANES / DECISION / HISTORY)
   * ---------------------------------------------------------------
   */

  function decisionCards(raw) {
    var classification =
      M.classifyWorkload(raw);

    var flow =
      M.normalizeDecisionFlow(raw);

    var adaptive =
      classification.engine &&
      classification.engine.adaptive;

    var hybrid =
      classification.engine &&
      classification.engine.hybrid;

    var cards = [];

    var classLabels =
      classification.labels || [];

    var classReason =
      classification.note || "";

    if (
      classification.rationale &&
      classification.rationale.length > 0
    ) {
      classReason =
        classReason +
        " " +
        classification.rationale.join(
          " "
        );
    }

    cards.push({
      label: "WORKLOAD CLASS",
      value:
        classification.type ||
        M.NA,
      reason:
        classReason
    });

    var realTimeValue =
      classLabels.indexOf(
        "PERIODIC REAL-TIME PROFILE"
      ) !== -1
        ? "PERIODIC REAL-TIME"
        : adaptive &&
            adaptive.classification &&
            adaptive.classification.valid ===
              true
          ? adaptive.classification.type
          : classification.type ||
            M.NA;

    var realTimeReason =
      adaptive &&
      adaptive.classification
        ? (
            adaptive.classification
              .valid === true
            ? "Engine classification (adaptive): " +
              String(
                adaptive.classification
                  .computeMix || M.NA
              ) +
              " — real_time_present=" +
              (
                adaptive.classification
                  .realTimePresent === true
                  ? "yes"
                  : "no"
              ) +
              "."
            : "Engine classification was reported invalid by the API."
          )
        : "No engine (adaptive) classification was returned; the profile is dashboard-derived from the task definitions.";

    cards.push({
      label: "REAL-TIME PROFILE",
      value:
        realTimeValue,
      reason:
        realTimeReason
    });

    var schedulerReason =
      flow &&
      flow.recommendation &&
      flow.selectedScheduler &&
      flow.selectedScheduler !==
        flow.recommendation
        ? "The adaptive engine recommended " +
          M.schedulerLabel(
            flow.recommendation
          ) +
          "; the experiment executed with the requested scheduler."
        : hybrid &&
            hybrid.selectedPolicy
          ? "Hybrid engine selected policy: " +
            String(
              hybrid.selectedPolicy
            ) +
            " — " +
            (
              hybrid.decisionReason ||
              "reason returned by the engine."
            )
          : "The engine executed with the scheduler requested in the experiment.";

    cards.push({
      label: "SELECTED SCHEDULER",
      value:
        flow &&
        flow.selectedScheduler
          ? M.schedulerLabel(
              flow.selectedScheduler
            )
          : M.NA,
      reason:
        schedulerReason
    });

    var feasibility =
      classification.engine &&
      classification.engine.feasibility;

    cards.push({
      label: "FEASIBILITY",
      value:
        feasibility || M.NA,
      reason:
        feasibility
          ? "Analytical verdict returned by the Phase 17 feasibility check; distinct from the execution result."
          : "No feasibility verdict was returned for this run mode."
    });

    return cards;
  }

  function renderLabPanels(raw) {
    var eventStream =
      document.getElementById(
        "event-stream"
      );

    var eventStatus =
      document.getElementById(
        "event-stream-status"
      );

    if (eventStream) {
      eventStream.textContent = "";

      eventStream.appendChild(
        R.renderEventConsole(
          M.buildExecutionEvents(raw)
        )
      );
    }

    if (eventStatus) {
      eventStatus.textContent =
        "REPLAY — RECORDED RESULT";
    }

    var taskStates =
      document.getElementById(
        "task-states"
      );

    var taskStateStatus =
      document.getElementById(
        "task-state-status"
      );

    if (taskStates) {
      taskStates.textContent = "";

      taskStates.appendChild(
        R.renderTaskLanes({
          tasks:
            M.normalizeTaskExecution(
              raw
            ),

          totalTime:
            M.normalizeTimeline(
              raw
            ).totalTime
        })
      );
    }

    if (taskStateStatus) {
      taskStateStatus.textContent =
        "AUTHORITATIVE LIFECYCLE";
    }

    var taskPoolCards =
      document.getElementById(
        "task-pool-cards"
      );

    if (taskPoolCards) {
      taskPoolCards.textContent = "";

      taskPoolCards.appendChild(
        R.renderTaskPool(raw)
      );
    }

    var readyQueueStrip =
      document.getElementById(
        "ready-queue-strip"
      );

    if (readyQueueStrip) {
      readyQueueStrip.textContent = "";

      readyQueueStrip.appendChild(
        R.renderReadyQueue(raw)
      );
    }

    var taskPoolStatus =
      document.getElementById(
        "task-pool-status"
      );

    if (taskPoolStatus) {
      var consoleModel =
        M.buildExecutionEvents(raw);

      taskPoolStatus.textContent =
        consoleModel.executed
          ? (
              consoleModel.events.length > 0 &&
              consoleModel.events.some(
                function (event) {
                  return (
                    event.source ===
                    "execution.events"
                  );
                }
              )
                ? "AUTHORITATIVE EVENT STREAM"
                : "RECONSTRUCTED LIFECYCLE"
            )
          : "EXECUTION SKIPPED";
    }

    var simulatorMode =
      document.getElementById(
        "simulator-mode"
      );

    if (simulatorMode) {
      simulatorMode.textContent =
        "PHASE17 — REPLAY";
    }

    var simulationClock =
      document.getElementById(
        "simulation-clock"
      );

    if (simulationClock) {
      simulationClock.textContent =
        "T=" +
        String(
          M.normalizeTimeline(
            raw
          ).totalTime
        );
    }

    var decisionHost =
      document.getElementById(
        "decision-board-host"
      );

    if (decisionHost) {
      decisionHost.textContent = "";

      decisionHost.appendChild(
        R.renderDecisionBoard(
          decisionCards(raw)
        )
      );
    }

    var workloadConfig =
      document.getElementById(
        "config-workload"
      );

    var schedulerConfig =
      document.getElementById(
        "config-scheduler"
      );

    var coresConfig =
      document.getElementById(
        "config-cores"
      );

    if (workloadConfig) {
      workloadConfig.textContent =
        raw.workload_source ||
        M.NA;
    }

    if (schedulerConfig) {
      schedulerConfig.textContent =
        M.schedulerLabel(
          raw.mode
        ) +
        (
          raw.scheduler &&
          raw.scheduler !==
            raw.mode
            ? " → " +
              raw.scheduler
            : ""
        );
    }

    if (coresConfig) {
      coresConfig.textContent =
        String(
          raw.core_count
        );
    }

    var modeBadge =
      document.getElementById(
        "experiment-mode-badge"
      );

    if (modeBadge) {
      modeBadge.textContent =
        raw.mode
          ? String(
              raw.mode
            ).toUpperCase()
          : "NO EXPERIMENT";
    }

    var flowValues = {
      "flow-task-value":
        String(
          raw.workload &&
          raw.workload.task_count
        ) +
        " task(s) · " +
        (
          raw.workload_source ||
          M.NA
        ),

      "flow-classification-value":
        decisionCards(raw)[0]
          .value,

      "flow-analysis-value":
        analysisFlowValue(
          raw
        ),

      "flow-scheduler-value":
        M.schedulerLabel(
          raw.mode
        ) +
        (
          raw.scheduler &&
          raw.scheduler !==
            raw.mode
            ? " (" +
              raw.scheduler +
              ")"
            : ""
        ),

      "flow-core-value":
        String(
          raw.core_count
        ) +
        " core(s)",

      "flow-execution-value":
        "T=" +
        String(
          raw.execution &&
          raw.execution.total_time
        ) +
        " · busy " +
        String(
          raw.execution &&
          raw.execution.cpu_busy_time
        ),

      "flow-result-value":
        String(
          raw.execution &&
          raw.execution.deadlines &&
          raw.execution.deadlines
            .met_count
        ) +
        "/" +
        String(
          raw.workload &&
          raw.workload.task_count
        ) +
        " met · " +
        String(
          raw.execution &&
          raw.execution.deadlines &&
          raw.execution.deadlines.missed
        ) +
        " missed"
    };

    Object.keys(flowValues).forEach(
      function (id) {
        var node =
          document.getElementById(
            id
          );

        if (node) {
          node.textContent =
            flowValues[id];
        }
      }
    );

    renderHistory();
  }

  function analysisFlowValue(raw) {
    var analysis =
      M.normalizeAnalysis(raw);

    var parts = [];

    [
      ["edf", "EDF"],
      ["rm", "RM"],
      ["gedf", "G-EDF"]
    ].forEach(function (entry) {
      var block =
        analysis[entry[0]];

      if (
        block &&
        block.status &&
        block.status !==
          M.NA
      ) {
        parts.push(
          entry[1] +
            ": " +
            block.status
        );
      }
    });

    return parts.length > 0
      ? parts.join(" · ")
      : "no analyzer results";
  }

  function renderHistory() {
    var history =
      document.getElementById(
        "experiment-history"
      );

    if (!history) {
      return;
    }

    var entries =
      window.__ahsHistory || [];

    history.textContent = "";

    var heading =
      document.createElement(
        "strong"
      );

    heading.textContent =
      "EXECUTION HISTORY (" +
      entries.length +
      ")";

    history.appendChild(
      heading
    );

    history.appendChild(
      R.renderHistory(
        entries
      )
    );

    bindHistoryViewButtons();
  }

  function bindHistoryViewButtons() {
    var history =
      document.getElementById(
        "experiment-history"
      );

    if (!history) {
      return;
    }

    var buttons =
      history.querySelectorAll(
        "[data-history-view]"
      );

    for (
      var i = 0;
      i < buttons.length;
      i++
    ) {
      var button = buttons[i];

      if (
        button.__historyBound
      ) {
        continue;
      }

      button.__historyBound =
        true;

      button.addEventListener(
        "click",
        function () {
          var index =
            Number(
              this.getAttribute(
                "data-history-view"
              )
            );

          var entries =
            window.__ahsHistory ||
            [];

          var entry =
            entries[index - 1];

          if (!entry || !entry.raw) {
            return;
          }

          showResult(
            entry.raw,
            entry.name ||
              null
          );
        }
      );
    }
  }

  /*
   * ---------------------------------------------------------------
   * EXPERIMENT EXECUTION
   * ---------------------------------------------------------------
   */

  function showResult(raw, name) {
    state.lastRaw =
      raw;

    window.__lastAhsRaw =
      raw;

    renderAll(raw);

    try {
      R.buildReplayFromRaw(
        raw
      );
    } catch (error) {
      console.warn(
        "Replay initialization failed",
        error
      );
    }

    bindReplayControlsOnce();
    bindReplayConsole();

    try {
      R.replayReset();
    } catch (error) {
      console.warn(
        "Replay reset failed",
        error
      );
    }

    renderLabPanels(raw);

    var responseState =
      M.stateOf(raw);

    if (
      responseState ===
      "empty"
    ) {
      setState(
        "empty",
        "No experiment data",
        "The workload produced no execution data."
      );
    } else {
      setState(
        "success",
        "Experiment complete",
        "Rendered from the authoritative API response."
      );
    }

    try {
      addHistoryEntry(
        raw,
        name
      );
    } catch (error) {
      console.warn(
        "History update failed",
        error
      );
    }

    try {
      updateNavLabels(
        raw
      );
    } catch (error) {
      console.warn(
        "Navigation update failed",
        error
      );
    }

    try {
      R.replayReset();
      R.startReplay();
    } catch (error) {
      console.warn(
        "Replay start failed",
        error
      );
    }

    setActiveArea("live");
  }

  function runExperiment() {
    if (
      state.running ||
      state.comparing
    ) {
      return;
    }

    var payload =
      formPayload();

    var validation =
      M.validateRequest(
        payload
      );

    if (
      validation.valid &&
      payload.scheduler ===
        "rr"
    ) {
      var quantumOkay =
        typeof payload.quantum ===
          "number" &&
        isFinite(
          payload.quantum
        ) &&
        Math.floor(
          payload.quantum
        ) ===
          payload.quantum &&
        payload.quantum >= 1;

      if (!quantumOkay) {
        validation = {
          valid: false,
          errors: validation.errors.concat([
            {
              field: "quantum",
              code:
                "quantum_required_for_round_robin",
              message:
                "The round-robin scheduler requires a positive integer quantum."
            }
          ])
        };
      }
    }

    showValidationErrors(
      validation
    );

    if (!validation.valid) {
      setState(
        "validation",
        "Configuration invalid",
        "The experiment was not submitted: " +
          validation.errors.length +
          " configuration issue(s) — see the control panel."
      );

      return;
    }

    state.running =
      true;

    if (runButton) {
      runButton.disabled =
        true;
    }

    clearCurrentResult();
    clearViews();

    setState(
      "loading",
      "Running experiment…",
      "Requesting the experiment from the AHS-RTOS API and waiting for the authoritative result."
    );

    state.lastRequest =
      payload;

    client
      .postExperiment(
        payload
      )
      .then(
        function (raw) {
          state.running =
            false;

          if (runButton) {
            runButton.disabled =
              false;
          }

          if (
            !raw ||
            typeof raw !==
              "object"
          ) {
            clearCurrentResult();
            clearViews();
            setState(
              "error",
              "Experiment failed",
              "The API returned an empty or malformed experiment result."
            );

            return;
          }

          var responseState =
            M.stateOf(raw);

          if (
            responseState ===
            "error"
          ) {
            clearCurrentResult();
            clearViews();
            setState(
              "error",
              "Experiment failed",
              "The API response could not be interpreted as an experiment result."
            );

            return;
          }

          showResult(raw, payload.experimentName || null);
        }
      )
      .catch(
        function (error) {
          state.running =
            false;

          if (runButton) {
            runButton.disabled =
              false;
          }

          clearCurrentResult();
          clearViews();

          var code =
            error &&
            error.code
              ? error.code
              : "request_failed";

          var field =
            error &&
            error.field
              ? " on '" +
                error.field +
                "'"
              : "";

          setState(
            "error",
            "Experiment rejected",
            (
              error &&
              error.message
                ? error.message
                : "The API request failed."
            ) +
              " [" +
              code +
              field +
              "]"
          );
        }
      );
  }

  /*
   * ---------------------------------------------------------------
   * COMPARISON LAB
   * ---------------------------------------------------------------
   */

  function runComparison() {
    if (
      state.running ||
      state.comparing
    ) {
      return;
    }

    var selector =
      document.getElementById(
        "input-schedulers-compare"
      );

    var status =
      document.getElementById(
        "comparison-status"
      );

    var runButtonElement =
      document.getElementById(
        "btn-run-comparison"
      );

    var formCompareButton =
      document.getElementById(
        "btn-compare"
      );

    if (!selector) {
      return;
    }

    var schedulers = [];

    var options =
      selector.options ||
      [];

    for (
      var i = 0;
      i < options.length;
      i++
    ) {
      if (
        options[i].selected
      ) {
        schedulers.push(
          options[i].value
        );
      }
    }

    if (schedulers.length === 0) {
      if (status) {
        status.textContent =
          "SELECT AT LEAST ONE SCHEDULER";
      }

      return;
    }

    var base =
      formPayload();

    delete base.scheduler;
    delete base.quantum;
    delete base.experimentName;
    delete base.description;

    var runs = [];

    schedulers.forEach(
      function (scheduler) {
        var payload = {};

        Object.keys(base).forEach(
          function (key) {
            payload[key] =
              base[key];
          }
        );

        payload.scheduler =
          scheduler;

        if (
          scheduler === "rr" &&
          base.cores
        ) {
          var quantumElement =
            document.getElementById(
              "input-quantum-value"
            );

          var quantumValue =
            quantumElement
              ? String(
                  quantumElement.value
                ).trim()
              : "";

          if (quantumValue !== "") {
            payload.quantum =
              parseInt(
                quantumValue,
                10
              );
          }
        }

        runs.push({
          scheduler: scheduler,
          payload: payload
        });
      }
    );

    state.comparing =
      true;

    if (status) {
      status.textContent =
        "RUNNING " +
        schedulers.length +
        " EXPERIMENT(S)";
    }

    if (runButtonElement) {
      runButtonElement.disabled =
        true;
    }

    if (formCompareButton) {
      formCompareButton.disabled =
        true;
    }

    var container =
      document.getElementById(
        "comparison-container"
      );

    if (container) {
      container.textContent = "";
    }

    var completed =
      0;

    var results = [];

    function next() {
      if (completed >= runs.length) {
        finishComparison(
          runs,
          results
        );

        return;
      }

      var run =
        runs[completed];

      if (status) {
        status.textContent =
          "RUNNING " +
          (completed + 1) +
          "/" +
          runs.length +
          " — " +
          M.schedulerLabel(
            run.scheduler
          );
      }

      client
        .postExperiment(
          run.payload
        )
        .then(
          function (raw) {
            results.push({
              scheduler:
                run.scheduler,
              raw:
                raw
            });

            completed += 1;
            next();
          }
        )
        .catch(
          function (error) {
            results.push({
              scheduler:
                run.scheduler,
              error: true,
              message:
                error &&
                error.message
                  ? error.message
                  : "The API request failed."
            });

            completed += 1;
            next();
          }
        );
    }

    next();
  }

  function finishComparison(
    runs,
    results
  ) {
    state.comparing =
      false;

    var status =
      document.getElementById(
        "comparison-status"
      );

    var runButtonElement =
      document.getElementById(
        "btn-run-comparison"
      );

    var formCompareButton =
      document.getElementById(
        "btn-compare"
      );

    var model =
      M.aggregateComparison(
        results
      );

    state.comparison =
      model;

    if (status) {
      var failed =
        results.filter(
          function (run) {
            return run.error;
          }
        ).length;

      var announcement =
        failed > 0
          ? "COMPLETE — " +
            failed +
            " RUN(S) FAILED"
          : "COMPLETE — " +
            results.length +
            " RUN(S)";

      if (
        model.winner &&
        failed === 0
      ) {
        announcement +=
          " — RECOMMENDED: " +
          M.schedulerLabel(
            model.winner
          );
      } else if (
        model.tie &&
        failed === 0
      ) {
        announcement +=
          " — NO CLEAR WINNER";
      }

      status.textContent =
        announcement;
    }

    if (runButtonElement) {
      runButtonElement.disabled =
        false;
    }

    if (formCompareButton) {
      formCompareButton.disabled =
        false;
    }

    var model =
      M.aggregateComparison(
        results
      );

    state.comparison =
      model;

    var container =
      document.getElementById(
        "comparison-container"
      );

    if (container) {
      container.textContent = "";

      container.appendChild(
        R.renderComparison(
          model
        )
      );
    }

    if (
      runs.length >= 2 &&
      model.winner
    ) {
      setState(
        "success",
        "Comparison complete",
        "Best scheduler: " +
          M.schedulerLabel(
            model.winner
          ) +
          " — see the Comparison Lab."
      );
    } else if (
      runs.length >= 2 &&
      model.tie
    ) {
      setState(
        "success",
        "Comparison complete",
        "No clear winner — the schedulers are within the 2% tolerance."
      );
    } else {
      setState(
        "success",
        "Comparison complete",
        "Results rendered; at least two successful runs are needed for a ranking."
      );
    }

    setActiveArea("comparison");
  }

  /*
   * ---------------------------------------------------------------
   * FORM
   * ---------------------------------------------------------------
   */

  if (form) {
    form.addEventListener(
      "submit",
      function (event) {
        event.preventDefault();

        runExperiment();
      }
    );
  }

  var compareButton =
    document.getElementById(
      "btn-compare"
    );

  if (compareButton) {
    compareButton.addEventListener(
      "click",
      function () {
        runComparison();
      }
    );
  }

  var runComparisonButton =
    document.getElementById(
      "btn-run-comparison"
    );

  if (runComparisonButton) {
    runComparisonButton.addEventListener(
      "click",
      function () {
        runComparison();
      }
    );
  }

  var schedulerSelect =
    document.getElementById(
      "input-scheduler"
    );

  if (schedulerSelect) {
    schedulerSelect.addEventListener(
      "change",
      function () {
        var quantumField =
          document.getElementById(
            "input-quantum"
          );

        if (!quantumField) {
          return;
        }

        quantumField.hidden =
          schedulerSelect.value !==
          "rr";

        if (quantumField.classList) {
          quantumField.classList.toggle(
            "open",
            schedulerSelect.value ===
              "rr"
          );
        } else {
          quantumField.style.display =
            schedulerSelect.value ===
            "rr"
              ? "block"
              : "none";
        }
      }
    );
  }

  /*
   * ---------------------------------------------------------------
   * REPLAY CONSOLE REVEAL
   * ---------------------------------------------------------------
   *
   * The event console reveals rows as the replay position passes
   * their authoritative timestamps.  Nothing is generated here:
   * rows exist only if the API provided the underlying data.
   */

  function bindReplayConsole() {
    if (state.consoleBound) {
      return;
    }

    state.consoleBound = true;

    var eventStream =
      document.getElementById(
        "event-stream"
      );

    var simulatorMode =
      document.getElementById(
        "simulator-mode"
      );

    if (eventStream && R.replaySubscribe) {
      R.replaySubscribe(
        function (currentTime) {
          if (!eventStream) {
            return;
          }

          var rows =
            eventStream.querySelectorAll(
              ".event-row"
            );

          for (
            var i = 0;
            i < rows.length;
            i++
          ) {
            var row =
              rows[i];

            var time =
              Number(
                row.getAttribute(
                  "data-time"
                )
              );

            var lit =
              !isNaN(time) &&
              currentTime >= time;

            row.classList
              ? row.classList.toggle(
                  "lit",
                  lit
                )
              : (row.className = (
                  "event-row" +
                  (lit ? " lit" : "")
                ));
          }
        }
      );
    }

    if (simulatorMode) {
      simulatorMode.textContent =
        "REPLAY";
    }
  }

  function initializeDashboard() {
    if (state.initialized) {
      return;
    }

    state.initialized = true;

    setState(
      "idle",
      "Waiting for experiment",
      "Ready to request an authoritative scheduling result."
    );

    bindAreaNavigation();
    bindInlineEditor();

    checkHealth(function () {
      runExperiment();
    });
  }

  initializeDashboard();

  /*
   * ---------------------------------------------------------------
   * REPLAY CONTROLS
   * ---------------------------------------------------------------
   *
   * main.js only forwards user commands.
   *
   * It does NOT calculate:
   *   - READY
   *   - RUNNING
   *   - BLOCKED
   *   - completion
   *   - deadlines
   *   - scheduling decisions
   */

  function startReplay() {
    try {
      if (
        R &&
        typeof R.startReplay ===
          "function"
      ) {
        return R.startReplay();
      }

      if (
        R &&
        typeof R.replayPlay ===
          "function"
      ) {
        return R.replayPlay();
      }
    } catch (error) {
      console.warn(
        "startReplay failed",
        error
      );
    }

    return false;
  }

  function bindReplayControlsOnce() {
    if (
      state.replayBound
    ) {
      return;
    }

    state.replayBound =
      true;

    var play =
      document.getElementById(
        "replay-play"
      );

    var pause =
      document.getElementById(
        "replay-pause"
      );

    var reset =
      document.getElementById(
        "replay-reset"
      );

    var step =
      document.getElementById(
        "replay-step"
      );

    var speed =
      document.getElementById(
        "replay-speed"
      );

    if (play) {
      play.addEventListener(
        "click",
        function () {
          R.replayPlay();
        }
      );
    }

    if (pause) {
      pause.addEventListener(
        "click",
        function () {
          R.replayPause();
        }
      );
    }

    if (reset) {
      reset.addEventListener(
        "click",
        function () {
          R.replayReset();
        }
      );
    }

    if (step) {
      step.addEventListener(
        "click",
        function () {
          R.replayStep();
        }
      );
    }

    if (speed) {
      speed.addEventListener(
        "change",
        function () {
          R.replaySetSpeed(
            speed.value
          );
        }
      );
    }
  }

  /*
   * ---------------------------------------------------------------
   * TEST SURFACE
   * ---------------------------------------------------------------
   *
   * Minimal read-only handles used by the automated dashboard
   * verification suite (tests/dashboard/js/unit_tests.js).
   */

  window.AhsMain =
    window.AhsMain || {};

  window.AhsMain.comparisonState =
    function () {
      return state.comparison;
    };

  window.AhsMain.areaState =
    function () {
      return AREA_STATE;
    };

  window.AhsMain.inlineWorkload =
    function () {
      return (
        window.__inlineWorkload ||
        []
      );
    };

})();
