// AHS-RTOS Phase 21 — Dashboard Final JavaScript Verification Tests
"use strict";

const fs = require("fs");
const path = require("path");
const assert = require("assert");

const dashboardJs = path.join(
  __dirname, "..", "..", "..", "dashboard", "js"
);

global.window = global;

let passed = 0;
let failed = 0;
const failures = [];
const tests = [];

function test(name, fn) {
  tests.push({ name, fn });
}

async function runAll() {
  for (const t of tests) {
    try {
      await t.fn();
      passed++;
      console.log("PASS  " + t.name);
    } catch (err) {
      failed++;
      failures.push({ name: t.name, err });
      console.log("FAIL  " + t.name + "  ->  " + err.message);

      if (process.env.VERBOSE) {
        console.log(err.stack);
      }
    }
  }

  console.log("");
  console.log("==================================================");
  console.log("AHS-RTOS PHASE 21 DASHBOARD TEST RESULT");
  console.log("==================================================");
  console.log("Passed : " + passed);
  console.log("Failed : " + failed);

  if (failed > 0) {
    console.log("");
    console.log("FAILURES:");

    failures.forEach((f) => {
      console.log(
        "  FAILED: " +
        f.name +
        " -> " +
        f.err.message
      );
    });

    console.log("");
    console.log("PHASE 21 DASHBOARD TESTS: FAIL");
    process.exitCode = 1;
    return;
  }

  console.log("");
  console.log("PHASE 21 DASHBOARD TESTS: PASS");
  console.log("MODEL: PASS");
  console.log("API CLIENT: PASS");
  console.log("MAIN DASHBOARD: PASS");
  console.log("REPLAY/TIMELINE: PASS");
  console.log("EMPTY WORKLOAD: PASS");
  console.log("DATA INTEGRITY: PASS");
  console.log("DETERMINISM: PASS");
  console.log("==================================================");
}

function readDashboardFile(name) {
  return fs.readFileSync(
    path.join(dashboardJs, name),
    "utf8"
  );
}

/* ============================================================
 * LOAD MODEL
 * ========================================================== */

function loadModel() {
  global.window = global;
  delete global.window.AhsModel;

  (0, eval)(readDashboardFile("model.js"));

  assert.ok(
    global.window.AhsModel,
    "model.js must expose window.AhsModel"
  );

  return global.window.AhsModel;
}

/* ============================================================
 * LOAD CLIENT
 * ========================================================== */

function loadClient(fetchStub) {
  global.window = global;
  delete global.window.AhsApi;

  global.fetch = fetchStub;

  (0, eval)(readDashboardFile("client.js"));

  assert.ok(
    global.window.AhsApi,
    "client.js must expose window.AhsApi"
  );

  return global.window.AhsApi;
}

/* ============================================================
 * AUTHORITATIVE REFERENCE DATA
 * ========================================================== */

function referenceResponse() {
  return {
    schema: 1,
    program: "AHS-RTOS",
    mode: "phase17",
    scheduler: "phase17",
    quantum: 1,
    core_count: 2,

    workload_source:
      "examples/workloads/basic_workload.txt",

    workload: {
      task_count: 3,
      cpu_demand: 28,
      io_demand: 12,
      cpu_io_ratio: 2.33333,
      utilization: 1.36333,

      tasks: [
        {
          id: 1,
          arrival: 0,
          priority: 2,
          deadline: 20,
          period: 20,
          wcet: 11,
          cpu_demand: 11,
          io_demand: 4,
          phases: [
            { type: "CPU", duration: 8 },
            { type: "IO", duration: 4 },
            { type: "CPU", duration: 3 }
          ]
        },
        {
          id: 2,
          arrival: 5,
          priority: 1,
          deadline: 15,
          period: 15,
          wcet: 5,
          cpu_demand: 5,
          io_demand: 0,
          phases: [
            { type: "CPU", duration: 5 }
          ]
        },
        {
          id: 3,
          arrival: 2,
          priority: 3,
          deadline: 25,
          period: 25,
          wcet: 20,
          cpu_demand: 12,
          io_demand: 8,
          phases: [
            { type: "CPU", duration: 4 },
            { type: "IO", duration: 6 },
            { type: "CPU", duration: 5 },
            { type: "IO", duration: 2 },
            { type: "CPU", duration: 3 }
          ]
        }
      ]
    },

    analysis: {
      edf: {
        valid: true,
        status: "NOT_SCHEDULABLE",
        utilization: 1.36333,
        bound: 1,
        reason: "utilization exceeds 1"
      },

      rm: {
        valid: true,
        status: "NOT_SCHEDULABLE",
        utilization: 1.36333,
        bound: 0.77976,
        reason: "utilization exceeds the bound"
      },

      gedf: {
        valid: true,
        status: "SCHEDULABLE",
        utilization: 1.36333,
        bound: 1.45,
        reason: "schedulable with two cores"
      },

      gedf_max_utilization: 0.55
    },

    execution: {
      skipped: false,
      success: true,

      total_time: 22,
      cpu_busy_time: 28,
      cpu_idle_time: 16,
      capacity_utilization: 0.636364,

      all_completed: true,

      completions: {
        "1": 15,
        "2": 11,
        "3": 22
      },

      deadlines: {
        tasks: [
          {
            task_id: 1,
            completion: 15,
            deadline: 20,
            met: true
          },
          {
            task_id: 2,
            completion: 11,
            deadline: 15,
            met: true
          },
          {
            task_id: 3,
            completion: 22,
            deadline: 25,
            met: true
          }
        ],
        all_met: true,
        met_count: 3,
        missed: 0
      },

      per_core: [
        {
          core: 0,
          busy: 14,
          idle: 8,
          utilization: 0.636364,
          tasks: 3,
          context_switches: 4,
          preemptions: 0,
          migrations: 1,
          steals: 0
        },
        {
          core: 1,
          busy: 14,
          idle: 8,
          utilization: 0.636364,
          tasks: 2,
          context_switches: 3,
          preemptions: 0,
          migrations: 0,
          steals: 0
        }
      ],

      totals: {
        migrations: 1,
        steals: 0,
        context_switches: 7,
        preemptions: 0
      },

      event_counts: {
        ARRIVED: 3,
        COMPLETED: 3,
        CPU: 7,
        CPU_COMPLETED: 7,
        IO: 2,
        IO_COMPLETED: 2,
        CPU_IDLE: 2,
        PREEMPTED: 0,
        MIGRATED: 1,
        STOLEN: 0
      },

      queue: {
        mode: "global",
        max_ready: 2,
        successful_enqueues: 5
      }
    },

    feasibility: {
      verdict: "VERIFIED"
    }
  };
}

function emptyResponse() {
  return {
    schema: 1,
    program: "AHS-RTOS",
    mode: "fcfs",
    scheduler: "fcfs",
    quantum: 1,
    core_count: 1,

    workload_source: "inline",

    workload: {
      task_count: 0,
      cpu_demand: 0,
      io_demand: 0,
      cpu_io_ratio: null,
      utilization: null,
      tasks: []
    },

    analysis: {
      edf: {
        valid: false,
        status: "INVALID_INPUT",
        utilization: 0,
        bound: 0,
        reason: "no tasks"
      },

      rm: {
        valid: false,
        status: "INVALID_INPUT",
        utilization: 0,
        bound: 0,
        reason: "no tasks"
      }
    },

    execution: {
      skipped: false,
      success: true,
      total_time: 0,
      cpu_busy_time: 0,
      cpu_idle_time: 0,
      capacity_utilization: 0,
      all_completed: true,
      completions: {},

      deadlines: {
        tasks: [],
        all_met: true,
        met_count: 0,
        missed: 0
      },

      per_core: [
        {
          core: 0,
          busy: 0,
          idle: 0,
          utilization: 0,
          tasks: 0,
          context_switches: 0,
          preemptions: 0,
          migrations: 0,
          steals: 0
        }
      ],

      totals: {
        migrations: 0,
        steals: 0,
        context_switches: 0,
        preemptions: 0
      },

      event_counts: {
        ARRIVED: 0,
        COMPLETED: 0,
        CPU: 0,
        CPU_COMPLETED: 0,
        IO: 0,
        IO_COMPLETED: 0,
        CPU_IDLE: 0,
        PREEMPTED: 0,
        MIGRATED: 0,
        STOLEN: 0
      },

      queue: {
        mode: "single",
        max_ready: 0,
        successful_enqueues: 0
      }
    }
  };
}

const AhsModel = loadModel();

/* ============================================================
 * MODEL TESTS
 * ========================================================== */

test(
  "model exposes the complete normalization surface",
  () => {
    [
      "normalizeOverview",
      "normalizeTasks",
      "normalizeTimeline",
      "normalizeCores",
      "normalizeUtilization",
      "normalizeDeadlines",
      "normalizeAnalysis",
      "normalizeScheduling",
      "normalizeMigrations",
      "normalizeSummary",
      "stateOf"
    ].forEach((name) => {
      assert.strictEqual(
        typeof AhsModel[name],
        "function",
        "Missing model function: " + name
      );
    });
  }
);

test("task editor accepts a valid I/O-only task", () => {
  const job = {
    id: 1, arrival: 0, deadline: 0, period: 0, priority: 0,
    phases: [{type: "IO", duration: 4}]
  };
  assert.strictEqual(AhsModel.validateTaskSet([job]).valid, true);
  assert.strictEqual(AhsModel.validateTaskSet([{...job, phases: []}]).valid, false);
  assert.strictEqual(AhsModel.validateTaskSet([
    {...job, phases: [{type: "IO", duration: 0}]}
  ]).valid, false);
});

test(
  "overview preserves authoritative experiment values",
  () => {
    const view =
      AhsModel.normalizeOverview(
        referenceResponse()
      );

    assert.strictEqual(view.scheduler, "phase17");
    assert.strictEqual(view.cores, 2);
    assert.strictEqual(view.taskCount, 3);
    assert.strictEqual(view.cpuDemand, 28);
    assert.strictEqual(view.ioDemand, 12);
    assert.strictEqual(view.totalTime, 22);
    assert.strictEqual(view.allCompleted, true);
    assert.strictEqual(view.migrations, 1);
    assert.strictEqual(view.deadlineMisses, 0);
    assert.strictEqual(
      view.feasibilityVerdict,
      "VERIFIED"
    );
  }
);

test(
  "task normalization preserves every authoritative task",
  () => {
    const tasks =
      AhsModel.normalizeTasks(
        referenceResponse()
      );

    assert.strictEqual(tasks.length, 3);

    assert.strictEqual(tasks[0].id, 1);
    assert.strictEqual(tasks[0].arrival, 0);
    assert.strictEqual(tasks[0].priority, 2);
    assert.strictEqual(tasks[0].deadline, 20);
    assert.strictEqual(tasks[0].period, 20);
    assert.strictEqual(tasks[0].wcet, 11);
    assert.strictEqual(tasks[0].cpuDemand, 11);
    assert.strictEqual(tasks[0].ioDemand, 4);

    assert.strictEqual(
      tasks[0].phases.length,
      3
    );

    assert.strictEqual(
      tasks[0].phases[0].type,
      "CPU"
    );

    assert.strictEqual(
      tasks[0].phases[1].type,
      "IO"
    );

    assert.strictEqual(
      tasks[0].phases[1].duration,
      4
    );
  }
);

test(
  "timeline preserves authoritative completion times",
  () => {
    const timeline =
      AhsModel.normalizeTimeline(
        referenceResponse()
      );

    assert.strictEqual(
      timeline.totalTime,
      22
    );

    assert.strictEqual(
      timeline.completions.length,
      3
    );

    assert.strictEqual(
      timeline.cores.length,
      2
    );

    const byId = {};

    timeline.completions.forEach(
      (completion) => {
        byId[completion.taskId] =
          completion.time;
      }
    );

    assert.deepStrictEqual(
      byId,
      {
        1: 15,
        2: 11,
        3: 22
      }
    );

    assert.strictEqual(
      timeline.cores[0].busy,
      14
    );

    assert.strictEqual(
      timeline.cores[0].idle,
      8
    );

    assert.strictEqual(
      timeline.cores[1].busy,
      14
    );

    assert.strictEqual(
      timeline.cores[1].idle,
      8
    );
  }
);

test(
  "deadline normalization preserves engine verdicts",
  () => {
    const deadlines =
      AhsModel.normalizeDeadlines(
        referenceResponse()
      );

    assert.strictEqual(
      deadlines.allMet,
      true
    );

    assert.strictEqual(
      deadlines.metCount,
      3
    );

    assert.strictEqual(
      deadlines.missed,
      0
    );

    assert.strictEqual(
      deadlines.tasks.length,
      3
    );

    deadlines.tasks.forEach(
      (task) => {
        assert.strictEqual(
          task.met,
          true
        );
      }
    );
  }
);

test(
  "analysis normalization preserves EDF/RM/G-EDF results",
  () => {
    const analysis =
      AhsModel.normalizeAnalysis(
        referenceResponse()
      );

    assert.strictEqual(
      analysis.edf.status,
      "NOT_SCHEDULABLE"
    );

    assert.strictEqual(
      analysis.rm.status,
      "NOT_SCHEDULABLE"
    );

    assert.strictEqual(
      analysis.gedf.status,
      "SCHEDULABLE"
    );

    assert.strictEqual(
      analysis.gedf.bound,
      1.45
    );
  }
);

test(
  "migration normalization preserves real migration and steal values",
  () => {
    const migration =
      AhsModel.normalizeMigrations(
        referenceResponse()
      );

    assert.strictEqual(
      migration.totals.migrations,
      1
    );

    assert.strictEqual(
      migration.totals.steals,
      0
    );

    assert.strictEqual(
      migration.perCore.length,
      2
    );
  }
);

test(
  "summary identifies the authoritative schedulability result",
  () => {
    const summary =
      AhsModel.normalizeSummary(
        referenceResponse()
      );

    assert.strictEqual(
      summary.verdictLabel,
      "SCHEDULABLE"
    );

    assert.strictEqual(
      summary.statusName,
      "good"
    );

    assert.strictEqual(
      summary.checksPassed,
      true
    );
  }
);

test(
  "normal experiment state is success",
  () => {
    assert.strictEqual(
      AhsModel.stateOf(
        referenceResponse()
      ),
      "success"
    );
  }
);

test(
  "empty workload is represented as empty",
  () => {
    const raw = emptyResponse();

    assert.strictEqual(
      AhsModel.stateOf(raw),
      "empty"
    );

    assert.strictEqual(
      AhsModel.normalizeOverview(raw)
        .taskCount,
      0
    );

    assert.strictEqual(
      AhsModel.normalizeTasks(raw).length,
      0
    );

    assert.strictEqual(
      AhsModel.normalizeTimeline(raw)
        .completions.length,
      0
    );
  }
);

test(
  "missing fields never crash normalization",
  () => {
    const overview =
      AhsModel.normalizeOverview({});

    assert.strictEqual(
      overview.scheduler,
      "N/A"
    );

    assert.strictEqual(
      overview.cores,
      null
    );

    assert.strictEqual(
      overview.feasibilityVerdict,
      "N/A"
    );

    const analysis =
      AhsModel.normalizeAnalysis({});

    assert.strictEqual(
      analysis.edf.status,
      "N/A"
    );

    assert.strictEqual(
      AhsModel.normalizeTasks({}).length,
      0
    );

    assert.strictEqual(
      AhsModel.normalizeMigrations({})
        .totals.migrations,
      null
    );

    assert.strictEqual(
      AhsModel.stateOf(null),
      "error"
    );
  }
);

test(
  "number and ratio formatting handles valid and invalid values",
  () => {
    assert.strictEqual(
      AhsModel.formatRatio(0.5, 3),
      "50%"
    );

    assert.strictEqual(
      AhsModel.formatRatio(null, 3),
      "N/A"
    );

    assert.strictEqual(
      AhsModel.formatNumber(
        1.36333,
        4
      ),
      "1.3633"
    );

    assert.strictEqual(
      AhsModel.formatNumber(
        undefined,
        4
      ),
      "N/A"
    );
  }
);

/* ============================================================
 * CLIENT TESTS
 * ========================================================== */

test(
  "API client posts experiment and returns parsed JSON",
  async () => {
    let seenUrl = null;
    let seenBody = null;

    const stub = (url, options) => {
      seenUrl = url;
      seenBody =
        JSON.parse(options.body);

      return Promise.resolve({
        status: 200,
        text: () =>
          Promise.resolve(
            JSON.stringify({
              ok: true
            })
          )
      });
    };

    const AhsApi =
      loadClient(stub);

    const result =
      await AhsApi
        .builder(
          "http://localhost:8080"
        )
        .postExperiment({
          scheduler: "phase17"
        });

    assert.deepStrictEqual(
      result,
      { ok: true }
    );

    assert.strictEqual(
      seenUrl,
      "http://localhost:8080/experiments"
    );

    assert.deepStrictEqual(
      seenBody,
      {
        scheduler: "phase17"
      }
    );
  }
);

test(
  "API client health endpoint is correct",
  async () => {
    let seen = null;

    const stub = (url) => {
      seen = url;

      return Promise.resolve({
        status: 200,
        text: () =>
          Promise.resolve(
            JSON.stringify({
              status: "ok"
            })
          )
      });
    };

    const AhsApi =
      loadClient(stub);

    const result =
      await AhsApi
        .builder("")
        .getHealth();

    assert.strictEqual(
      seen,
      "/health"
    );

    assert.deepStrictEqual(
      result,
      {
        status: "ok"
      }
    );
  }
);

test(
  "API client preserves structured API errors",
  async () => {
    const stub = () =>
      Promise.resolve({
        status: 400,
        text: () =>
          Promise.resolve(
            JSON.stringify({
              error: {
                code:
                  "invalid_scheduler",
                category:
                  "validation",
                message:
                  "Unknown scheduler.",
                field:
                  "scheduler"
              }
            })
          )
      });

    const AhsApi =
      loadClient(stub);

    try {
      await AhsApi
        .builder("")
        .postExperiment({});

      assert.fail(
        "Expected API request to fail"
      );
    } catch (err) {
      assert.strictEqual(
        err.name,
        "ApiError"
      );

      assert.strictEqual(
        err.code,
        "invalid_scheduler"
      );

      assert.strictEqual(
        err.field,
        "scheduler"
      );

      assert.strictEqual(
        err.status,
        400
      );
    }
  }
);

test(
  "API client rejects malformed successful JSON",
  async () => {
    const stub = () =>
      Promise.resolve({
        status: 200,
        text: () =>
          Promise.resolve("{broken")
      });

    const AhsApi =
      loadClient(stub);

    try {
      await AhsApi
        .builder("")
        .postExperiment({});

      assert.fail(
        "Expected malformed JSON rejection"
      );
    } catch (err) {
      assert.strictEqual(
        err.name,
        "ApiError"
      );

      assert.ok(
        err.message
          .toLowerCase()
          .includes("malformed")
      );
    }
  }
);

test(
  "API client handles network failure",
  async () => {
    const stub = () =>
      Promise.reject(
        new TypeError(
          "Failed to fetch"
        )
      );

    const AhsApi =
      loadClient(stub);

    try {
      await AhsApi
        .builder("")
        .postExperiment({});

      assert.fail(
        "Expected network failure"
      );
    } catch (err) {
      assert.strictEqual(
        err.name,
        "ApiError"
      );

      assert.ok(
        err.message.includes(
          "Could not reach"
        )
      );
    }
  }
);

test(
  "API client handles timeout",
  async () => {
    const stub =
      (url, options) =>
        new Promise(
          (resolve, reject) => {
            const signal =
              options &&
              options.signal;

            if (signal) {
              signal.addEventListener(
                "abort",
                () => {
                  reject(
                    Object.assign(
                      new Error(
                        "aborted"
                      ),
                      {
                        name:
                          "AbortError"
                      }
                    )
                  );
                }
              );
            }
          }
        );

    const AhsApi =
      loadClient(stub);

    try {
      await AhsApi
        .builder("", 30)
        .postExperiment({});

      assert.fail(
        "Expected timeout"
      );
    } catch (err) {
      assert.strictEqual(
        err.name,
        "ApiError"
      );

      assert.ok(
        err.message
          .toLowerCase()
          .includes("timed out")
      );
    }
  }
);

/* ============================================================
 * DOM TEST IMPLEMENTATION
 *
 * These browser APIs were missing from the previous test
 * harness and caused the six failures:
 *
 *   document.querySelectorAll is not a function
 *   document.getElementById is not a function
 * ========================================================== */

class StubElement {
  constructor(tag) {
    this.tagName = tag;
    this.children = [];
    this.parentNode = null;
    this.style = {};
    this.attributes = {};
    this._listeners = {};
    this._innerHTML = "";
    this.textContent = "";
    this.className = "";
    this.id = "";
    this.disabled = false;
    this.value = "";
    this.checked = false;
  }

  setAttribute(name, value) {
    value = String(value);
    this.attributes[name] = value;

    if (name === "id") {
      this.id = value;
    }

    if (name === "class") {
      this.className = value;
    }
  }

  getAttribute(name) {
    return Object.prototype.hasOwnProperty.call(
      this.attributes,
      name
    )
      ? this.attributes[name]
      : null;
  }

  removeAttribute(name) {
    delete this.attributes[name];

    if (name === "id") {
      this.id = "";
    }

    if (name === "class") {
      this.className = "";
    }
  }

  addEventListener(type, handler) {
    if (!this._listeners[type]) {
      this._listeners[type] = [];
    }

    this._listeners[type].push(handler);
  }

  removeEventListener(type, handler) {
    const listeners =
      this._listeners[type];

    if (!listeners) {
      return;
    }

    const index =
      listeners.indexOf(handler);

    if (index >= 0) {
      listeners.splice(index, 1);
    }
  }

  dispatchEvent(event) {
    const listeners =
      this._listeners[event.type] || [];

    listeners.forEach((handler) => {
      handler.call(this, event);
    });

    return true;
  }

  appendChild(child) {
    if (child) {
      child.parentNode = this;
      this.children.push(child);
    }

    return child;
  }

  removeChild(child) {
    const index =
      this.children.indexOf(child);

    if (index >= 0) {
      this.children.splice(index, 1);
      child.parentNode = null;
    }

    return child;
  }

  click() {
    this.dispatchEvent({
      type: "click",
      target: this,
      preventDefault() {},
      stopPropagation() {}
    });
  }

  focus() {}

  blur() {}

  matches(selector) {
    if (!selector) {
      return false;
    }

    selector = selector.trim();

    if (selector[0] === "#") {
      return (
        this.id ===
        selector.substring(1)
      );
    }

    if (selector[0] === ".") {
      const wanted =
        selector.substring(1);

      return this.className
        .split(/\s+/)
        .filter(Boolean)
        .includes(wanted);
    }

    return (
      this.tagName &&
      this.tagName.toLowerCase() ===
        selector.toLowerCase()
    );
  }

  querySelector(selector) {
    const all =
      this.querySelectorAll(selector);

    return all.length > 0
      ? all[0]
      : null;
  }

  querySelectorAll(selector) {
    const result = [];

    const walk = (node) => {
      if (!node || !node.children) {
        return;
      }

      node.children.forEach(
        (child) => {
          if (
            child.matches &&
            child.matches(selector)
          ) {
            result.push(child);
          }

          walk(child);
        }
      );
    };

    walk(this);

    return result;
  }

  get firstChild() {
    return this.children.length > 0
      ? this.children[0]
      : null;
  }

  set innerHTML(value) {
    this._innerHTML =
      String(value);

    if (value === "") {
      this.children = [];
    }
  }

  get innerHTML() {
    return this._innerHTML;
  }

  get firstElementChild() {
    return this.children.length > 0
      ? this.children[0]
      : null;
  }

  getBoundingClientRect() {
    return {
      top: 0,
      left: 0,
      right: 100,
      bottom: 100,
      width: 100,
      height: 100
    };
  }
}

function createDocument(elements) {
  const body =
    new StubElement("body");

  const html =
    new StubElement("html");

  html.appendChild(body);

  function findBySelector(
    selector
  ) {
    const result = [];

    const search = (node) => {
      if (!node) {
        return;
      }

      if (
        node.matches &&
        node.matches(selector)
      ) {
        result.push(node);
      }

      if (node.children) {
        node.children.forEach(search);
      }
    };

    search(html);

    elements.forEach((element) => {
      if (
        result.indexOf(element) === -1 &&
        element.matches &&
        element.matches(selector)
      ) {
        result.push(element);
      }
    });

    return result;
  }

  return {
    getElementById(id) {
      if (!elements.has(id)) {
        const element =
          new StubElement("div");

        element.setAttribute(
          "id",
          id
        );

        elements.set(
          id,
          element
        );
      }

      return elements.get(id);
    },

    querySelectorAll(selector) {
      return findBySelector(selector);
    },

    querySelector(selector) {
      const result =
        findBySelector(selector);

      return result.length > 0
        ? result[0]
        : null;
    },

    createElement(tag) {
      return new StubElement(tag);
    },

    createTextNode(text) {
      const node =
        new StubElement("#text");

      node.textContent =
        String(text);

      return node;
    },

    body,
    documentElement: html
  };
}

/* ============================================================
 * MAIN DASHBOARD TEST SUPPORT
 * ========================================================== */

const VIEW_IDS = [
  "view-overview",
  "view-tasks",
  "view-timeline",
  "view-cores",
  "view-utilization",
  "view-deadlines",
  "view-analysis",
  "view-scheduling",
  "view-migration",
  "view-summary"
];

function loadMain(fetchStub, replayStub = okEnvelope({success: true, identical: true})) {
  const elements =
    new Map();

  function stubFor(id) {
    if (!elements.has(id)) {
      const element =
        new StubElement("div");

      element.setAttribute(
        "id",
        id
      );

      elements.set(
        id,
        element
      );
    }

    return elements.get(id);
  }

  [
    "status-strip",
    "status-icon",
    "status-title",
    "status-message",
    "footer-api",
    "btn-run",
    "btn-submit-workload",
    "btn-execute-experiment",
    "btn-edit-workload",
    "btn-report-replay",
    "replay-pause",
    "btn-cancel-comparison",
    "nav-tasks",
    "nav-analysis",
    "nav-execution",
    "nav-results",
    "nav-comparison",
    "nav-benchmark",
    "nav-reproducibility",
    "nav-current-experiment",
    "experiment-form",
    "input-scheduler",
    "input-auto-scheduler",
    "input-workload",
    "input-cores",
    "server-status",
    "server-status-text"
  ]
    .concat(VIEW_IDS)
    .concat([
      "btn-add-task",
      "btn-clear-workload",
      "inline-workload-editor",
      "inline-task-list",
      "input-name",
      "input-description",
      "input-quantum",
      "input-quantum-value",
      "form-errors",
      "btn-compare",
      "btn-run-comparison",
      "input-schedulers-compare",
      "comparison-status",
      "comparison-container",
      "decision-board-host",
      "event-stream",
      "event-stream-status",
      "task-states",
      "task-state-status",
      "config-workload",
      "config-scheduler",
      "config-cores",
      "experiment-history",
      "simulator-mode",
      "simulation-clock",
      "view-timeline-holder",
      "view-cores-holder",
      "view-tasks-holder"
    ])
    .forEach(stubFor);

  global.window = global;
  global.window.__inlineWorkload = [];
  global.window.__lastAhsRaw = null;
  stubFor("input-cores").value = "2";

  global.document =
    createDocument(elements);

  delete global.window.AhsModel;
  delete global.window.AhsRender;
  delete global.window.AhsApi;
  delete global.window.AhsBenchmark;

  // Wrap fetchStub to handle Phase 23 benchmark endpoints automatically;
  // most tests stub only /health, /schedulers and /experiments. Benchmark
  // traffic is therefore intercepted here and given a benign empty response
  // so that requestCount / apiCalls accounting in older tests is not shifted.
  const wrappedFetch = (url, options) => {
    if (typeof url === "string" && url.indexOf("/benchmarks") === 0) {
      if (url === "/benchmarks/profiles") {
        return Promise.resolve({ status: 200, text: () => Promise.resolve(JSON.stringify({ profiles: [] })) });
      }
      // POST /benchmarks, GET /benchmarks, replay, etc. — return a minimal valid dataset shape
      return Promise.resolve({ status: 200, text: () => Promise.resolve(JSON.stringify({ benchmark_id: "BM-TEST", generated_at: "2026-01-01T00:00:00Z", tool_version: "23", config: { profiles: ["balanced"], schedulers: ["edf"], cores: [1], seeds: [42], task_count: 3, repetitions: 1, total_runs: 1, canonical: "test" }, summary: { total_runs: 1, valid_runs: 1, failed_runs: 0 }, comparison: [], runs: [], persisted: true, persistence_path: "benchmark_results/BM-TEST" })) });
    }
    if (url.endsWith("/replay")) return replayStub();
    return fetchStub(url, options);
  };

  global.fetch = wrappedFetch;

  (0, eval)(
    readDashboardFile("model.js")
  );

  (0, eval)(
    readDashboardFile("render.js")
  );

  (0, eval)(
    readDashboardFile("client.js")
  );

  try { (0, eval)(readDashboardFile("benchmark.js")); } catch (e) {}

  (0, eval)(
    readDashboardFile("main.js")
  );

  return {
    elements,

    submit(execute = true) {
      if (!elements.get("input-scheduler").value) elements.get("input-scheduler").value = "edf";
      if (!global.window.__inlineWorkload.length) {
        global.window.__inlineWorkload.push({id: 1, arrival: 0, deadline: 20, period: 20,
          priority: 1, wcet: 2, phases: [{type: "CPU", duration: 2}]});
      }
      elements.get("btn-submit-workload").click();
      if (execute) elements.get("btn-execute-experiment").click();
    },

    setScheduler(value) {
      const element =
        elements.get(
          "input-scheduler"
        );

      element.value = value;

      const listeners =
        element._listeners.change ||
        [];

      listeners.forEach(
        (handler) =>
          handler({
            target: element
          })
      );
    },

    setWorkload(value) {
      elements.get(
        "input-workload"
      ).value = value;
    },

    setCores(value) {
      const element = elements.get("input-cores");
      element.value = value;
      (element._listeners.change || []).forEach(handler => handler({ target: element }));
    },

    setQuantum(value) {
      elements.get(
        "input-quantum-value"
      ).value = value;
    },

    addInlineTask(task) {
      elements
        .get("btn-add-task")
        .click();

      const rows =
        elements
          .get("inline-task-list")
          .children.filter(
            (c) =>
              (c.className || "")
                .split(/\s+/)
                .includes(
                  "inline-task-row"
                )
          );

      const row =
        rows[rows.length - 1];

      assert.ok(
        row,
        "Add Task must create an inline-task-row"
      );

      const inputs =
        row.children
          .map((wrapper) => {
            const found =
              wrapper.children.filter(
                (c) =>
                  c.tagName === "input"
              );

            return found.length > 0
              ? found[0]
              : null;
          })
          .filter(Boolean);

      const keys = [
        "id",
        "arrival",
        "priority",
        "deadline",
        "period",
        "wcet",
        "phases"
      ];

      keys.forEach((key, index) => {
        const value =
          task && task[key];

        if (
          value !== undefined
        ) {
          inputs[index].value =
            String(value);

          const listeners =
            inputs[index]._listeners
              .input ||
            [];

          listeners.forEach(
            (handler) =>
              handler({
                target: inputs[index]
              })
          );
        }
      });

      return window.AhsMain.inlineWorkload();
    }
  };
}

function httpJson(
  status,
  body
) {
  return Promise.resolve({
    status,
    text: () =>
      Promise.resolve(body)
  });
}

function okEnvelope(body) {
  return () =>
    httpJson(
      200,
      JSON.stringify(body)
    );
}

function errorEnvelope(
  status,
  code,
  field
) {
  return () =>
    httpJson(
      status,
      JSON.stringify({
        error: {
          code,
          category: "validation",
          message:
            "The request was rejected.",
          field: field || ""
        }
      })
    );
}

const tick = (ms) =>
  new Promise((resolve) =>
    setTimeout(resolve, ms)
  );

/* ============================================================
 * MAIN DASHBOARD TESTS
 * ========================================================== */

test("each dashboard page opens at the top, including the active tab", () => {
  const page = loadMain((url) => okEnvelope(url === "/health" ? {status: "ok"} : {})());
  const calls = [];
  const prior = global.window.scrollTo;
  global.window.scrollTo = (options) => calls.push(options);
  try {
    const areas = ["tasks", "analysis", "execution", "results", "comparison", "benchmark", "reproducibility"];
    for (const area of areas.concat("reproducibility")) {
      page.elements.get("nav-" + area).click();
      assert.equal(global.window.__ahsDashboardArea, area);
      assert.deepEqual(calls.pop(), {top: 0, left: 0, behavior: "instant"});
    }
  } finally {
    global.window.scrollTo = prior;
  }
});

test("draft navigation never starts a reference run or compares unsubmitted tasks", async () => {
  let posts = 0;
  const page = loadMain((url, options) => {
    if (url === "/health") return okEnvelope({status: "ok"})();
    if (options && options.method === "POST") posts++;
    return okEnvelope({schedulers: []})();
  });
  await tick(50);
  page.addInlineTask({id: 6, arrival: 0, priority: 1, deadline: 10, period: 10, wcet: 1, phases: "CPU:1"});
  ["nav-analysis", "nav-execution", "nav-comparison", "btn-run-comparison"].forEach(id => page.elements.get(id).click());
  await tick(50);
  assert.equal(posts, 0);
  assert.equal(global.window.__lastAhsRaw, null);
  assert.match(page.elements.get("comparison-status").textContent, /Submit a workload/);
});

test(
  "main renders the authoritative experiment",
  async () => {
    const fetchStub =
      (url) =>
        url === "/health"
          ? okEnvelope({
              status: "ok"
            })()
          : okEnvelope(
              referenceResponse()
            )();

    const page =
      loadMain(fetchStub);

    page.submit();
    await tick(100);

    if (process.env.DEBUG) {
      console.log(
        "[debug main]",
        page.elements
          .get("status-strip")
          .attributes["data-state"],
        "|",
        page.elements
          .get("status-title")
          .textContent,
        "|",
        page.elements
          .get("status-message")
          .textContent
      );
    }

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "success"
    );

    VIEW_IDS.forEach((id) => {
      assert.ok(
        page.elements
          .get(id)
          .children.length > 0,
        "Missing rendered view: " +
          id
      );
    });
  }
);

test("Execution Pause calls the renderer's replay pause action", async () => {
  const page = loadMain((url) => {
    if (url === "/health") return okEnvelope({status: "ok"})();
    if (url === "/schedulers") return okEnvelope({schedulers: []})();
    return okEnvelope(referenceResponse())();
  });
  await tick(50);
  page.submit();
  await tick(50);
  let paused = false;
  global.window.AhsRender.replayPause = () => { paused = true; };
  page.elements.get("replay-pause").click();
  assert.equal(paused, true);
});

test("Results replay distinguishes a verified trace, legacy metrics and a mismatch", async () => {
  let replay;
  const page = loadMain((url) => {
    if (url === "/health") return okEnvelope({status: "ok"})();
    if (url === "/schedulers") return okEnvelope({schedulers: []})();
    return okEnvelope(referenceResponse())();
  }, () => okEnvelope(replay)());
  await tick(50);
  page.submit();
  await tick(50);

  for (const [report, state, title] of [
    [{success: true, identical: true, validated: true, orderedTraceVerified: true}, "success", "Replay verified"],
    [{success: true, identical: true, validated: true, orderedTraceVerified: false}, "success", "Replay metrics matched"],
    [{success: true, identical: false, validated: true, diff: "Result mismatch"}, "error", "Replay mismatch"]
  ]) {
    replay = report;
    page.elements.get("btn-report-replay").click();
    await tick(50);
    assert.equal(page.elements.get("status-strip").attributes["data-state"], state);
    assert.equal(page.elements.get("status-title").textContent, title);
  }
});

test("main accepts zero task attributes and executes the measured winner", async () => {
  const posted = [];
  let pendingTrials = 0;
  let peakTrials = 0;
  const page = loadMain((url, options) => {
    if (url === "/health") return okEnvelope({status: "ok"})();
    if (url === "/schedulers") return okEnvelope({schedulers: [
      {id: "fcfs", name: "FCFS"}, {id: "edf", name: "EDF"}, {id: "adaptive", name: "Adaptive"}
    ]})();
    const req = JSON.parse(options.body);
    posted.push([url, req]);
    const profile = {valid: true, cores: 2, task_count: 1, cpu_ticks: 2, io_ticks: 0,
      cpu_bursts: 1, io_bursts: 0, compute_mix: "CPU_BOUND", first_arrival: 0,
      last_arrival: 0, release_times: 1, deadlines: 0, periodic: 0,
      periodic_deadlines: 0, varied_priorities: false, cpu_io_ratio: null, periodic_cpu_demand: null};
    const raw = {schema: 1, mode: req.scheduler, scheduler: req.scheduler, core_count: 2, quantum: 0,
      workload: {task_count: 1, tasks: req.workload.tasks, classification: profile}};
    if (url === "/workloads/classify") {
      raw.execution = {skipped: true};
    } else {
      raw.execution = {skipped: false, success: true, total_time: 2, all_completed: true,
        capacity_utilization: 0.5, cpu_busy_time: 2, cpu_idle_time: 2,
        per_core: [{core: 0, busy: 2, idle: 0, utilization: 1, migrations: 0, steals: 0},
          {core: 1, busy: 0, idle: 2, utilization: 0, migrations: 0, steals: 0}],
        completions: {1: 2}, deadlines: {tasks: [], all_met: true, assessed_count: 0, met_count: 0, missed: 0},
        totals: {migrations: 0, steals: 0, context_switches: 1, preemptions: 0},
        events: [{type: "CPU", time: 0, task: 1, core: 0}],
        latency: {tasks: [{task_id: 1, completion: 2, turnaround: 2, waiting: 0, first_cpu_start: 0, response: 0}],
          task_count: 1, response_count: 1, turnaround_sum: 2, waiting_sum: 0, response_sum: 0, max_response: 0},
        comparison_key: [0, 2, 0, 0, 2, 1], tie_break_priority: {fcfs: 0, edf: 1, adaptive: 2}[req.scheduler]};
    }
    if (url !== "/comparisons/run") return okEnvelope(raw)();
    peakTrials = Math.max(peakTrials, ++pendingTrials);
    return tick(5).then(() => {
      pendingTrials--;
      return okEnvelope(raw)();
    });
  });
  await tick(50);
  global.window.__inlineWorkload = [{
    id: 1, arrival: 0, deadline: 0, period: 0, priority: 0, wcet: 0,
    phases: [{type: "CPU", duration: 2}]
  }];
  page.elements.get("input-auto-scheduler").checked = true;
  page.submit();
  const finishBy = Date.now() + 3000;
  while (!global.window.__lastAhsRaw && Date.now() < finishBy) await tick(10);
  assert.deepEqual(posted.map(([url, req]) => [url, req.scheduler]), [
    ["/workloads/classify", "fcfs"], ["/comparisons/run", "fcfs"], ["/comparisons/run", "edf"],
    ["/comparisons/run", "adaptive"], ["/experiments", "fcfs"]
  ]);
  assert.strictEqual(peakTrials, 1, "measure each candidate without a burst of loopback requests");
  assert.strictEqual(global.window.AhsMain.comparisonState().rows.length, 3);
  assert.strictEqual(global.window.__lastAhsRaw.mode, "fcfs");
  assert.strictEqual(posted.at(-1)[1].workload.tasks[0].deadline, 0);
  assert.strictEqual(posted.at(-1)[1].workload.tasks[0].period, 0);
  assert.strictEqual(posted.at(-1)[1].workload.tasks[0].priority, 0);
});

test(
  "main clears stale dashboard data after API rejection",
  async () => {
    let requestCount = 0;

    const fetchStub =
      (url) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        if (url === "/schedulers") {
          return okEnvelope({
            schedulers: []
          })();
        }

        if (url && url.indexOf("/benchmarks") === 0) {
          if (url === "/benchmarks/profiles") {
            return okEnvelope({ profiles: [] })();
          }
          if (url === "/benchmarks" || url.indexOf("/benchmarks/") === 0) {
            return okEnvelope({ benchmark_id: "BM-TEST", summary: { total_runs: 1, valid_runs: 1 }, runs: [], comparison: [] })();
          }
          return okEnvelope({ ok: true })();
        }

        requestCount++;

        if (requestCount === 1) {
          return okEnvelope(
            referenceResponse()
          )();
        }

        return errorEnvelope(
          400,
          "invalid_workload",
          "workload"
        )();
      };

    const page =
      loadMain(fetchStub);

    page.submit();
    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "success"
    );

    page.elements.get("btn-edit-workload").click();
    page.setScheduler(
      "gedf"
    );

    page.setWorkload(
      "examples/workloads/missing_workload.txt"
    );

    page.submit();

    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "error"
    );
  }
);

test(
  "main blocks unknown scheduler before contacting the API",
  async () => {
    let apiCalls = 0;

    const fetchStub =
      (url) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        if (url === "/schedulers") {
          return okEnvelope({ schedulers: [] })();
        }

        if (url && url.indexOf("/benchmarks") === 0) {
          if (url === "/benchmarks/profiles") return okEnvelope({ profiles: [] })();
          return okEnvelope({ benchmark_id: "BM-TEST", summary: { total_runs: 1, valid_runs: 1 }, runs: [], comparison: [] })();
        }

        apiCalls++;

        return okEnvelope(
          referenceResponse()
        )();
      };

    const page =
      loadMain(fetchStub);

    await tick(100);

    const callsBeforeSubmit =
      apiCalls;

    page.setScheduler(
      "INVALID"
    );

    page.submit();

    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "validation"
    );

    assert.strictEqual(
      apiCalls,
      callsBeforeSubmit,
      "unknown scheduler must not be sent to the API"
    );

    assert.strictEqual(
      page.elements
        .get("form-errors")
        .hidden,
      false,
      "form-errors must be revealed"
    );
  }
);

test(
  "main sends the selected core count and only shows the configurable Round Robin quantum",
  async () => {
    const posted = [];

    const fetchStub =
      (url, options) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        if (url === "/schedulers") {
          return okEnvelope({ schedulers: [] })();
        }

        if (url && url.indexOf("/benchmarks") === 0) {
          if (url === "/benchmarks/profiles") return okEnvelope({ profiles: [] })();
          return okEnvelope({ benchmark_id: "BM-TEST", summary: { total_runs: 1, valid_runs: 1 }, runs: [], comparison: [] })();
        }

        posted.push(
          JSON.parse(
            options && options.body
              ? options.body
              : "{}"
          )
        );

        return okEnvelope(
          referenceResponse()
        )();
      };

    const page =
      loadMain(fetchStub);

    await tick(100);

    const baseline =
      posted.length;

    const quantumField = page.elements.get("input-quantum");
    page.setScheduler("rr4");
    assert.strictEqual(quantumField.hidden, true);
    page.setScheduler("dqrr");
    assert.strictEqual(quantumField.hidden, true);
    page.setScheduler("rr");
    page.setCores("3");
    page.setQuantum(2147483648);
    page.submit(false);
    assert.strictEqual(posted.length, baseline);
    assert.strictEqual(page.elements.get("form-errors").hidden, false);

    page.setQuantum(3);
    page.submit();

    await tick(100);

    if (process.env.DEBUG) {
      console.log(
        "[debug rr]",
        page.elements
          .get("status-strip")
          .attributes["data-state"],
        "|",
        page.elements
          .get("status-title")
          .textContent,
        "|",
        page.elements
          .get("status-message")
          .textContent
      );
    }

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "success"
    );

    assert.deepStrictEqual(
      page.elements
        .get("input-quantum")
        .hidden,
      false,
      "quantum field wrapper must be revealed for rr"
    );

    assert.strictEqual(
      posted.length,
      baseline + 1
    );
    assert.strictEqual(posted[baseline].cores, 3);

    const rrPost =
      posted[posted.length - 1];

    assert.strictEqual(
      rrPost.scheduler,
      "rr",
      "round robin scheduler must be posted"
    );

    assert.strictEqual(
      rrPost.quantum,
      3,
      "configured quantum must be posted"
    );
  }
);

test(
  "main rejects a round robin request without a quantum",
  async () => {
    let apiCalls = 0;

    const fetchStub =
      (url) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        if (url === "/schedulers") {
          return okEnvelope({ schedulers: [] })();
        }

        if (url && url.indexOf("/benchmarks") === 0) {
          if (url === "/benchmarks/profiles") return okEnvelope({ profiles: [] })();
          return okEnvelope({ benchmark_id: "BM-TEST", summary: { total_runs: 1, valid_runs: 1 }, runs: [], comparison: [] })();
        }

        apiCalls++;

        return okEnvelope(
          referenceResponse()
        )();
      };

    const page =
      loadMain(fetchStub);

    await tick(100);

    const callsBeforeSubmit =
      apiCalls;

    page.setScheduler("rr");

    page.submit();

    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "validation"
    );

    assert.strictEqual(
      apiCalls,
      callsBeforeSubmit,
      "round robin without a quantum must not reach the API"
    );
  }
);

test(
  "main submits an inline workload as inline tasks",
  async () => {
    const posted = [];

    const fetchStub =
      (url, options) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        if (url === "/schedulers") {
          return okEnvelope({ schedulers: [] })();
        }

        if (url && url.indexOf("/benchmarks") === 0) {
          if (url === "/benchmarks/profiles") return okEnvelope({ profiles: [] })();
          return okEnvelope({ benchmark_id: "BM-TEST", summary: { total_runs: 1, valid_runs: 1 }, runs: [], comparison: [] })();
        }

        posted.push(
          JSON.parse(
            options && options.body
              ? options.body
              : "{}"
          )
        );

        return okEnvelope(
          referenceResponse()
        )();
      };

    const page =
      loadMain(fetchStub);

    await tick(100);

    page.setWorkload("inline");

    page.addInlineTask({
      id: 4,
      arrival: 0,
      priority: 1,
      deadline: 30,
      period: 30,
      wcet: 6,
      phases: "CPU:4,IO:2"
    });

    page.submit();

    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "success"
    );

    const inlinePost =
      posted.find(
        (entry) =>
          entry.workload &&
          entry.workload.tasks &&
          entry.workload.tasks.length >
            0
      );

    assert.ok(
      inlinePost,
      "an inline workload must be posted"
    );

    assert.strictEqual(
      inlinePost.workload.tasks
        .length,
      1
    );

    const task =
      inlinePost.workload.tasks[0];

    assert.strictEqual(
      task.id,
      4
    );

    assert.strictEqual(
      task.wcet,
      6
    );

    assert.deepStrictEqual(
      task.phases,
      [
        {
          type: "CPU",
          duration: 4
        },
        {
          type: "IO",
          duration: 2
        }
      ]
    );
  }
);

test(
  "main aggregates a comparison across schedulers",
  async () => {
    let posts = 0;

    const fetchStub =
      (url, options) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        posts++;

        const requested =
          options && options.body
            ? JSON.parse(
                options.body
              )
            : {};

        const body =
          referenceResponse();

        if (
          requested.scheduler ===
          "gedf"
        ) {
          body.scheduler =
            "gedf";
          body.mode =
            "gedf";
        } else {
          body.scheduler =
            "edf";
          body.mode = "edf";
          body.execution.total_time =
            25;
          body.execution.totals = {
            migrations: 3,
            steals: 0,
            context_switches: 9,
            preemptions: 1
          };
        }

        return okEnvelope(body)();
      };

    const page =
      loadMain(fetchStub);

    await tick(100);

    const postsBefore =
      posts;

    page.setWorkload(
      "examples/workloads/basic_workload.txt"
    );

    page.submit(false);

    const selector =
      page.elements.get(
        "input-schedulers-compare"
      );

    selector.options = [
      {
        value: "gedf",
        selected: true
      },
      {
        value: "edf",
        selected: true
      }
    ];

    page.elements
      .get("btn-run-comparison")
      .click();

    await tick(250);

    assert.strictEqual(
      posts,
      postsBefore + 2,
      "comparison must run one experiment per scheduler"
    );

    const comparison =
      global.window.AhsMain
        .comparisonState();

    assert.ok(
      comparison,
      "comparison state must be recorded"
    );

    assert.strictEqual(
      comparison.rows.length,
      2
    );

    assert.strictEqual(
      comparison.winner,
      "gedf"
    );
    assert.strictEqual(comparison.selected, null, "a draft comparison has no recorded scheduler");

    assert.ok(
      comparison.reasons.length >= 1,
      "recommendation must carry reasons"
    );

    assert.strictEqual(
      page.elements
        .get("comparison-status")
        .textContent
        .indexOf("RECOMMENDED") !==
        -1,
      true,
      "the recommendation must be announced in the comparison status"
    );
  }
);

test(
  "model classifies a workload from authoritative data",
  () => {
    const model = loadModel();

    const flow =
      model.normalizeDecisionFlow({
        schema: 1,
        program: "AHS-RTOS",
        mode: "phase17",
        scheduler: "phase17",
        quantum: 1,
        core_count: 2,
        workload_source: "inline",
        workload: {
          task_count: 2,
          cpu_demand: 10,
          io_demand: 20,
          cpu_io_ratio: 0.5,
          utilization: 0.4,
          tasks: [
            {
              id: 1,
              arrival: 0,
              priority: 1,
              deadline: 20,
              period: 20,
              wcet: 4,
              cpu_demand: 1,
              io_demand: 5,
              phases: [
                { type: "CPU", duration: 1 },
                { type: "IO", duration: 5 }
              ]
            },
            {
              id: 2,
              arrival: 0,
              priority: 2,
              deadline: 30,
              period: 30,
              wcet: 5,
              cpu_demand: 5,
              io_demand: 0,
              phases: [
                { type: "CPU", duration: 5 }
              ]
            }
          ]
        },
        adaptive: {
          classification: {
            valid: true,
            type: "I/O-bound",
            compute_mix: "low",
            cpu_io_ratio: 0.5,
            utilization: 0.4
          },
          recommendation: {
            scheduler: "phase17"
          }
        },
        execution: {
          skipped: false,
          success: true,
          total_time: 30,
          cpu_busy_time: 12,
          cpu_idle_time: 48,
          capacity_utilization: 0.2,
          all_completed: true,
          completions: {
            "1": 12,
            "2": 30
          },
          deadlines: {
            tasks: [
              {
                task_id: 1,
                completion: 12,
                deadline: 20,
                met: true
              },
              {
                task_id: 2,
                completion: 30,
                deadline: 30,
                met: true
              }
            ],
            all_met: true,
            met_count: 2,
            missed: 0
          },
          per_core: [
            {
              core: 0,
              busy: 12,
              idle: 18,
              utilization: 0.4,
              tasks: 2,
              context_switches: 8,
              preemptions: 0,
              migrations: 0,
              steals: 0
            }
          ],
          totals: {
            migrations: 0,
            steals: 0,
            context_switches: 8,
            preemptions: 0
          }
        }
      });

    assert.ok(
      flow.stages.length >= 4,
      "decision flow must expose workload, classification, analysis and scheduler stages"
    );

    assert.strictEqual(
      flow.selectedScheduler,
      "phase17"
    );

    assert.strictEqual(
      flow.recommendation,
      "phase17"
    );

    const classification =
      model.classifyWorkload({
        schema: 1,
        program: "AHS-RTOS",
        mode: "phase17",
        scheduler: "phase17",
        core_count: 2,
        workload: {
          task_count: 2,
          cpu_demand: 10,
          io_demand: 20,
          cpu_io_ratio: 0.5,
          utilization: 0.4,
          tasks: [
            {
              id: 1,
              arrival: 0,
              priority: 1,
              deadline: 20,
              period: 20,
              wcet: 4,
              phases: [
                { type: "CPU", duration: 1 },
                { type: "IO", duration: 5 }
              ]
            },
            {
              id: 2,
              arrival: 0,
              priority: 2,
              deadline: 30,
              period: 30,
              wcet: 5,
              phases: [
                { type: "CPU", duration: 5 }
              ]
            }
          ]
        }
      });

    assert.ok(
      classification,
      "classifyWorkload must return a classification"
    );

    assert.strictEqual(
      classification.type,
      "MIXED CPU/I/O",
      "10 CPU vs 20 I/O demand must classify as mixed"
    );

    assert.ok(
      classification.labels.indexOf(
        "LOW-UTILIZATION"
      ) !== -1,
      "40% utilization must be labelled low"
    );

    assert.ok(
      classification.labels.indexOf(
        "PERIODIC REAL-TIME PROFILE"
      ) !== -1
    );

    assert.strictEqual(
      classification.facts.taskCount,
      2
    );

    assert.strictEqual(
      classification.facts.cpuDemand,
      10
    );

    assert.strictEqual(
      classification.facts.ioDemand,
      20
    );

    assert.ok(
      classification.rationale.length >= 2,
      "the classification must be explainable"
    );
  }
);

test(
  "model aggregates comparison rows and ranks the winner",
  () => {
    const model = loadModel();

    const aggregate =
      model.aggregateComparison([
        {
          scheduler: "phase17",
          raw: {
            mode: "phase17",
            scheduler: "phase17",
            core_count: 2,
            workload: {
              task_count: 3
            },
            execution: {
              total_time: 22,
              capacity_utilization: 0.636,
              deadlines: {
                met_count: 3,
                missed: 0,
                all_met: true
              },
              totals: {
                migrations: 1,
                steals: 0,
                context_switches: 7
              }
            }
          }
        },
        {
          scheduler: "edf",
          raw: {
            mode: "edf",
            scheduler: "edf",
            core_count: 2,
            workload: {
              task_count: 3
            },
            execution: {
              total_time: 25,
              capacity_utilization: 0.7,
              deadlines: {
                met_count: 2,
                missed: 1,
                all_met: false
              },
              totals: {
                migrations: 3,
                steals: 0,
                context_switches: 9
              }
            }
          }
        }
      ]);

    assert.strictEqual(
      aggregate.rows.length,
      2
    );

    assert.strictEqual(
      aggregate.winner,
      "phase17",
      "fewer missed deadlines and shorter total time must win"
    );

    assert.strictEqual(
      aggregate.tie,
      false
    );

    assert.ok(
      aggregate.reasons.length >= 1
    );

    assert.ok(
      aggregate.reasons.some(
        (reason) => /best measured result/.test(reason)
      ),
      "the ranking must explain the measured winner"
    );
  }
);

test("an incomplete comparison retains failed rows and withholds a winner", () => {
  const model = loadModel();
  const first = referenceResponse();
  const result = model.aggregateComparison([
    {scheduler: "phase17", raw: first},
    {scheduler: "fcfs", raw: first},
    {scheduler: "sjf", error: true, message: "trial failed"}
  ]);
  assert.strictEqual(result.winner, null);
  assert.strictEqual(result.rows.length, 3);
  assert.strictEqual(result.rows[2].evaluable, false);
});

test("measured ties report the deciding rule without changing the ranking", () => {
  const model = loadModel();
  const run = (scheduler, starts = 2, proof = false, tier = 0) => ({
    scheduler,
    raw: {
      mode: scheduler,
      workload: {task_count: 2},
      execution: {
        all_completed: true, total_time: 6, deadlines: {missed: 0},
        selection_key: [0, 0, 0, 9, 3, 3, 6, starts],
        comparison_key: [0, 9, 3, 3, 6, starts],
        applicable_analytic_proof: proof, tie_break_priority: tier
      }
    }
  });

  const alphabetical = model.aggregateComparison([run("fcfs"), run("rr", 3), run("dqrr")]);
  assert.strictEqual(alphabetical.winner, "dqrr");
  assert.deepStrictEqual(alphabetical.measuredLeaders, ["dqrr", "fcfs"]);
  assert.strictEqual(alphabetical.tieBreak, "policy ID order");
  assert.match(alphabetical.reasons[0], /2 policies share the best measured key/);
  const applicable = model.aggregateComparison([run("adaptive", 2, false, 1), run("fcfs")]);
  assert.strictEqual(applicable.winner, "fcfs");
  assert.strictEqual(applicable.tieBreak, "policy applicability");
  const proof = model.aggregateComparison([run("dqrr"), run("edf", 2, true)]);
  assert.strictEqual(proof.winner, "edf");
  assert.strictEqual(proof.tieBreak, "applicable analytical proof");
  const measured = model.aggregateComparison([run("dqrr", 3, true), run("fcfs")]);
  assert.strictEqual(measured.winner, "fcfs");
  assert.strictEqual(measured.tie, false);
  assert.strictEqual(measured.tieBreak, null);
});

test(
  "model advertises the public scheduler catalog with gedf",
  () => {
    const model = loadModel();

    const ids =
      model.supportedSchedulers();

    assert.ok(
      ids.indexOf("gedf") !== -1,
      "the public catalog must include gedf"
    );

    assert.ok(
      ids.indexOf("phase17") === -1,
      "phase aliases must not be advertised"
    );

    assert.ok(
      ids.indexOf("phase13") === -1,
      "phase aliases must not be advertised"
    );

    assert.strictEqual(
      model.schedulerLabel("gedf"),
      "G-EDF"
    );

    ["adaptive", "hybrid", "lowestid"].forEach((id) => {
      assert.strictEqual(
        ids.indexOf(id),
        -1,
        id + " must not be advertised as a public scheduler"
      );
    });

    assert.strictEqual(
      model.SCHEDULER_IDS.length,
      8,
      "the catalog must contain exactly the public scheduler set"
    );
  }
);

test(
  "model accepts engine aliases but rejects unknown schedulers",
  () => {
    const model = loadModel();

    [
      "gedf",
      "g-edf",
      "global-edf",
      "phase13",
      "phase17"
    ].forEach((id) => {
      const result =
        model.validateRequest({
          scheduler: id,
          cores: 1,
          workload: {
            file:
              "examples/workloads/basic_workload.txt"
          }
        });

      assert.ok(
        !result.errors.some(
          (error) =>
            error.code ===
            "invalid_scheduler"
        ),
        id + " must be an accepted scheduler spelling"
      );
    });

    const result =
      model.validateRequest({
        scheduler: "series90",
        cores: 1,
        workload: {
          file:
            "examples/workloads/basic_workload.txt"
        }
      });

    assert.ok(
      result.errors.some(
        (error) =>
          error.code ===
          "invalid_scheduler"
      ),
      "unknown scheduler must be rejected"
    );
  }
);

test(
  "model refreshes the catalog from the server",
  () => {
    const model = loadModel();

    const refreshed =
      model.refreshSchedulers([
        { id: "gedf", name: "G-EDF" },
        { id: "fcfs", name: "FCFS" }
      ]);

    assert.strictEqual(
      refreshed,
      true
    );

    assert.deepStrictEqual(
      model.supportedSchedulers(),
      ["gedf", "fcfs"]
    );

    assert.strictEqual(
      model.schedulerLabel("fcfs"),
      "FCFS"
    );

    assert.strictEqual(
      model.refreshSchedulers(null),
      false,
      "a null catalog must be refused"
    );

    assert.strictEqual(
      model.refreshSchedulers([]),
      false,
      "an empty catalog must be refused"
    );
  }
);

test(
  "main fetches the scheduler catalog and rebuilds the selects",
  async () => {
    let catalogCalls = 0;
    let experimentCalls = 0;

    const fetchStub =
      (url) => {
        if (url === "/health") {
          return okEnvelope({
            status: "ok"
          })();
        }

        if (url === "/schedulers") {
          catalogCalls++;
          return okEnvelope({
            schedulers: [
              { id: "gedf", name: "G-EDF" },
              { id: "edf", name: "EDF" }
            ]
          })();
        }

        if (url === "/experiments") experimentCalls++;
        return okEnvelope(
          referenceResponse()
        )();
      };

    const page =
      loadMain(fetchStub);

    await tick(100);
    assert.strictEqual(experimentCalls, 0, "dashboard startup must await an explicit run");

    assert.strictEqual(
      catalogCalls,
      1,
      "the catalog must be fetched once at startup"
    );

    const scheduler =
      page.elements.get(
        "input-scheduler"
      );

    const options =
      scheduler.children.map(
        (option) => option.value
      );

    assert.deepStrictEqual(
      options,
      ["", "gedf", "edf"],
      "the scheduler select adds a neutral choice to the advertised catalog"
    );

    assert.strictEqual(
      scheduler.children[0].selected,
      true,
      "no scheduler should be selected before a manual choice"
    );
  }
);

test("periodic CPU demand uses the sum of each task's CPU ticks divided by its period", () => {
  const tasks = [
    {period: 4, deadline: 20, phases: [{type: "CPU", duration: 6}]},
    {period: 20, deadline: 1, phases: [{type: "CPU", duration: 1}]}
  ];
  const model = loadModel();
  assert.strictEqual(model.calculateWorkloadSummary(tasks, 2).utilization, 1.55);
  assert.strictEqual(model.calculateWorkloadSummary([...tasks, {period: 0, phases: []}], 2).utilization, null);
});

test(
  "model exposes the authoritative console view surface",
  () => {
    const model = loadModel();

    const consoleModel =
      model.buildExecutionEvents(
        referenceResponse()
      );

    assert.ok(
      consoleModel,
      "buildExecutionEvents must expose the console model"
    );

    assert.strictEqual(
      consoleModel.executed,
      true
    );

    assert.strictEqual(
      consoleModel.events.length,
      9,
      "three arrivals, three completions and three met-deadlines"
    );

    const arrivals =
      consoleModel.events.filter(
        (event) =>
          event.type ===
          "ARRIVAL"
      );

    assert.strictEqual(
      arrivals.length,
      3
    );

    const completions =
      consoleModel.events.filter(
        (event) =>
          event.type ===
          "COMPLETION"
      );

    assert.strictEqual(
      completions.length,
      3
    );

    const met =
      consoleModel.events.filter(
        (event) =>
          event.type ===
          "DEADLINE_MET"
      );

    assert.strictEqual(
      met.length,
      3
    );

    const times =
      consoleModel.events.map(
        (event) => event.time
      );

    assert.deepStrictEqual(
      times,
      times.slice().sort(
        (a, b) =>
          a - b
      ),
      "events must be time-ordered"
    );

    consoleModel.events.forEach(
      (event) => {
        assert.strictEqual(
          event.authoritative,
          true,
          "every constructed event must be marked authoritative"
        );
      }
    );

    assert.strictEqual(
      consoleModel.counts.COMPLETED,
      3
    );

    assert.strictEqual(
      consoleModel.unrecorded.length,
      7,
      "engine counters without per-event timestamps must be surfaced"
    );
  }
);

test(
  "main renders the authoritative event console",
  () => {
    const page =
      loadMain(
        (url) =>
          url === "/health"
            ? okEnvelope({
                status: "ok"
              })()
            : okEnvelope(
                referenceResponse()
              )()
      );

    page.submit();
    return tick(100).then(() => {
      const stream =
        page.elements.get(
          "event-stream"
        );

      const rows =
        stream.querySelectorAll(
          ".event-row"
        );

      if (process.env.DEBUG) {
        console.log(
          "[debug console]",
          "rows=" + rows.length,
          "event-stream children=" +
            stream.children.length,
          "aggregate=" +
            stream.querySelectorAll(
              ".aggregate"
            ).length,
          "event-stream-status=",
          page.elements.get(
            "event-stream-status"
          ).textContent
        );

        const wrapper =
          stream.firstElementChild;

        if (wrapper) {
          console.log(
            "[debug console] wrapper=",
            wrapper.className,
            "children=" +
              wrapper.children.length
          );

          wrapper.children.forEach(
            (child, index) =>
              console.log(
                "  [" + index + "]",
                child.className,
                "| data-time:",
                child.attributes
                  ? child.attributes[
                      "data-time"
                    ]
                  : "-"
              )
          );
        }
      }

      assert.ok(
        rows.length >= 9,
        "arrivals, completions and deadline rows must be rendered"
      );

      const times =
        rows
          .map((row) =>
            Number(
              row.attributes[
                "data-time"
              ]
            )
          )
          .filter((value) =>
            Number.isFinite(value)
          );

      assert.deepStrictEqual(
        times,
        times.slice().sort(
          (a, b) =>
            a - b
        ),
        "console rows must be time-ordered"
      );

      const aggregate =
        stream.querySelectorAll(
          ".event-group-header"
        );

      assert.strictEqual(
        aggregate.length,
        1,
        "count-only evidence must render under the engine-counts header"
      );

      assert.strictEqual(
        rows.length,
        16,
        "nine timestamped rows plus seven count-only rows"
      );
    });
  }
);

test(
  "main represents an empty workload safely",
  async () => {
    const page =
      loadMain(
        (url) =>
          url === "/health"
            ? okEnvelope({
                status: "ok"
              })()
            : okEnvelope(
                emptyResponse()
              )()
      );

    page.submit();
    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "empty"
    );
  }
);

test(
  "main represents unreachable API as error",
  async () => {
    const page =
      loadMain(
        () =>
          Promise.reject(
            new TypeError(
              "Failed to fetch"
            )
          )
      );

    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "error"
    );
  }
);

test(
  "main rejects malformed API response safely",
  async () => {
    const page =
      loadMain(
        (url) =>
          url === "/health"
            ? httpJson(
                200,
                JSON.stringify({
                  status: "ok"
                })
              )
            : httpJson(
                200,
                "{broken"
              )
      );

    page.submit();
    await tick(100);

    assert.strictEqual(
      page.elements
        .get("status-strip")
        .attributes["data-state"],
      "error"
    );
  }
);

/* ============================================================
 * REPLAY SUPPORT
 * ========================================================== */

class AnimatedStubElement
  extends StubElement {

  get nodeType() { return 1; }

  getContext() {
    return {
      clearRect() {},
      fillRect() {},
      strokeRect() {},
      beginPath() {},
      closePath() {},
      moveTo() {},
      lineTo() {},
      stroke() {},
      fill() {},
      arc() {},
      save() {},
      restore() {},
      translate() {},
      scale() {},
      fillText() {},

      measureText() {
        return {
          width: 0
        };
      }
    };
  }
}

function loadRenderForReplay() {
  global.window = global;

  let pendingFrame =
    null;

  let frameCount = 0;

  global.requestAnimationFrame =
    (callback) => {
      pendingFrame =
        callback;

      frameCount++;

      return frameCount;
    };

  global.cancelAnimationFrame =
    () => {
      pendingFrame = null;
    };

  const replayElements =
    new Map();

  global.document =
    createDocument(
      replayElements
    );

  global.document.createElement =
    (tag) =>
      new AnimatedStubElement(
        tag
      );

  delete global.window.AhsModel;
  delete global.window.AhsRender;

  (0, eval)(
    readDashboardFile("model.js")
  );

  (0, eval)(
    readDashboardFile("render.js")
  );

  return {
    model:
      global.window.AhsModel,

    render:
      global.window.AhsRender,

    nextFrame(timestamp) {
      assert.ok(
        pendingFrame,
        "Expected a scheduled animation frame"
      );

      const callback =
        pendingFrame;

      pendingFrame = null;

      callback(timestamp);
    },

    hasPendingFrame() {
      return !!pendingFrame;
    },

    clear() {
      delete global.requestAnimationFrame;
      delete global.cancelAnimationFrame;
    }
  };
}

/* ============================================================
 * REPLAY TESTS
 * ========================================================== */

test(
  "render module loads without syntax/runtime failure",
  () => {
    const env =
      loadRenderForReplay();

    assert.ok(
      env.render,
      "AhsRender must exist"
    );

    env.clear();
  }
);

test(
  "Linux capture shows live job status and measured time before conversion",
  () => {
    const env = loadRenderForReplay();
    try {
      const capture = env.render.renderCaptureJobs([
        {id: 1, profile: "cpu", pid: 101, status: "completed", release_ns: 1_000_000,
          measurements: {process_cpu_ns: 1_250_000, completion_ns: 3_000_000}},
        {id: 2, profile: "io", status: "running"},
        {id: 3, profile: "mixed", status: "failed", error: "interrupted"}
      ]);
      const rows = capture.children[0].children[1].children;
      const cells = row => row.children.map(cell => cell.textContent || cell.children[0].children[0].textContent);
      assert.deepStrictEqual(cells(rows[0]), ["T1", "cpu", "completed", "1.250", "2.000", "101"]);
      assert.deepStrictEqual(cells(rows[1]), ["T2", "io", "running", env.model.NA, env.model.NA, env.model.NA]);
      assert.deepStrictEqual(cells(rows[2]), ["T3", "mixed", "failed", env.model.NA, env.model.NA, env.model.NA]);
      assert.strictEqual(rows[2].children[2].children[0].children[1].textContent, "interrupted");
    } finally {
      env.clear();
    }
  }
);

test(
  "Linux capture shows actual application identity and unavailable block I/O wait",
  () => {
    const env = loadRenderForReplay();
    try {
      const capture = env.render.renderCaptureJobs([{
        id: 4, profile: "command", application: {name: "Compress", program: "gzip"}, pid: 123,
        status: "completed", release_ns: 1_000_000, measurements: {
          process_cpu_ns: 4_000_000, completion_ns: 6_000_000,
          io_counters: {rchar: 512, wchar: 64}, block_io_wait_ns: null
        }
      }]);
      const cells = capture.children[0].children[1].children[0].children;
      assert.strictEqual(cells[0].textContent, "T4");
      assert.strictEqual(cells[5].textContent, "123");
      assert.deepStrictEqual(cells[1].children[0].children.map(node => node.textContent), [
        "Compress", "gzip", "Read 512 B · wrote 64 B (syscall counters)", "Block I/O wait unavailable",
        "Average CPU use 80.0% of one core"
      ]);
    } finally {
      env.clear();
    }
  }
);

test(
  "Analysis keeps the executed scheduler visible while other policies are measured",
  () => {
    const env = loadRenderForReplay();
    try {
      const raw = referenceResponse();
      const selected = "gedf";
      const section = env.render.renderSchedulerAnalysis({raw, selectedScheduler: selected}, true);
      const descendants = node => [node, ...node.children.flatMap(descendants)];
      const labels = descendants(section).filter(node => node.className === "report-tag ok");
      assert.deepStrictEqual(labels.map(node => node.textContent),
        [env.model.schedulerLabel(selected) + " · Selected"]);
    } finally {
      env.clear();
    }
  }
);

test(
  "timeline contains authoritative multicore data",
  () => {
    const env =
      loadRenderForReplay();

    const timeline =
      env.model.normalizeTimeline(
        referenceResponse()
      );

    assert.strictEqual(
      timeline.totalTime,
      22
    );

    assert.strictEqual(
      timeline.cores.length,
      2
    );

    assert.strictEqual(
      timeline.cores[0].busy,
      14
    );

    assert.strictEqual(
      timeline.cores[1].busy,
      14
    );

    env.clear();
  }
);

test(
  "timeline contains authoritative completion set",
  () => {
    const env =
      loadRenderForReplay();

    const timeline =
      env.model.normalizeTimeline(
        referenceResponse()
      );

    const completions =
      timeline.completions
        .map((item) => ({
          taskId: item.taskId,
          time: item.time
        }))
        .sort(
          (a, b) =>
            a.taskId - b.taskId
        );

    assert.deepStrictEqual(
      completions,
      [
        {
          taskId: 1,
          time: 15
        },
        {
          taskId: 2,
          time: 11
        },
        {
          taskId: 3,
          time: 22
        }
      ]
    );

    env.clear();
  }
);

test(
  "timeline rendering does not mutate API response",
  () => {
    const env =
      loadRenderForReplay();

    const raw =
      referenceResponse();

    const before =
      JSON.stringify(raw);

    const timeline =
      env.model.normalizeTimeline(
        raw
      );

    env.render.renderTimeline(
      timeline
    );

    const after =
      JSON.stringify(raw);

    assert.strictEqual(
      after,
      before
    );

    env.clear();
  }
);

test(
  "replay uses real completion positions",
  () => {
    const env =
      loadRenderForReplay();

    const timeline =
      env.model.normalizeTimeline(
        referenceResponse()
      );

    const wrapper =
      env.render.renderTimeline(
        timeline
      );

    assert.ok(wrapper);

    const markers =
      wrapper.querySelectorAll(
        ".timeline-marker"
      );

    if (
      markers.length > 0 &&
      typeof env.render.startReplay ===
        "function"
    ) {
      env.render.startReplay();

      let timestamp = 0;
      let guard = 0;

      while (
        env.hasPendingFrame() &&
        guard < 500
      ) {
        timestamp += 17;
        env.nextFrame(timestamp);
        guard++;
      }

      assert.ok(
        guard > 0,
        "Replay must execute frames"
      );

      markers.forEach(
        (marker) => {
          const left =
            parseFloat(
              marker.style.left
            );

          if (
            !Number.isNaN(left)
          ) {
            assert.ok(
              left >= 0 &&
              left <= 100
            );
          }
        }
      );
    }

    env.clear();
  }
);

test("quarter-speed execution replay reaches the recorded end", () => {
  const env = loadRenderForReplay();
  try {
    const timeline = env.model.normalizeTimeline(referenceResponse());
    env.render.renderTimeline(timeline);
    env.render.replaySetSpeed(0.25);
    let lastTick = 0;
    env.render.replaySubscribe(time => { lastTick = time; });
    env.render.startReplay();
    for (let timestamp = 0; env.hasPendingFrame() && timestamp <= 24000; timestamp += 50) {
      env.nextFrame(timestamp);
    }
    assert.equal(lastTick, timeline.totalTime);
    assert.equal(env.hasPendingFrame(), false);
  } finally {
    env.clear();
  }
});

test(
  "replay completion positions are deterministic",
  () => {
    function calculate() {
      const env =
        loadRenderForReplay();

      const timeline =
        env.model.normalizeTimeline(
          referenceResponse()
        );

      const wrapper =
        env.render.renderTimeline(
          timeline
        );

      const markers =
        wrapper.querySelectorAll(
          ".timeline-marker"
        );

      const values =
        markers.map(
          (marker) =>
            marker.getAttribute(
              "data-task"
            )
        );

      env.clear();

      return values;
    }

    assert.deepStrictEqual(
      calculate(),
      calculate()
    );
  }
);

test(
  "empty workload produces no replay task markers",
  () => {
    const env =
      loadRenderForReplay();

    const timeline =
      env.model.normalizeTimeline(
        emptyResponse()
      );

    assert.strictEqual(
      timeline.completions.length,
      0
    );

    const wrapper =
      env.render.renderTimeline(
        timeline
      );

    assert.ok(wrapper);

    assert.strictEqual(
      wrapper.querySelectorAll(
        ".timeline-marker"
      ).length,
      0
    );

    env.clear();
  }
);

/* ============================================================
 * DATA INTEGRITY TESTS
 * ========================================================== */

test(
  "dashboard never invents additional tasks",
  () => {
    const raw =
      referenceResponse();

    const tasks =
      AhsModel.normalizeTasks(
        raw
      );

    assert.strictEqual(
      tasks.length,
      raw.workload.task_count
    );

    assert.deepStrictEqual(
      tasks.map(
        (task) => task.id
      ),
      [1, 2, 3]
    );
  }
);

test(
  "dashboard preserves migration count",
  () => {
    const raw =
      referenceResponse();

    const migration =
      AhsModel.normalizeMigrations(
        raw
      );

    assert.strictEqual(
      migration.totals.migrations,
      raw.execution.totals.migrations
    );
  }
);

test(
  "dashboard preserves work-stealing count",
  () => {
    const raw =
      referenceResponse();

    const migration =
      AhsModel.normalizeMigrations(
        raw
      );

    assert.strictEqual(
      migration.totals.steals,
      raw.execution.totals.steals
    );
  }
);

test(
  "dashboard preserves per-core count",
  () => {
    const raw =
      referenceResponse();

    const cores =
      AhsModel.normalizeCores(
        raw
      );

    assert.strictEqual(
      cores.length,
      raw.execution.per_core.length
    );
  }
);

test(
  "dashboard preserves deadline results",
  () => {
    const raw =
      referenceResponse();

    const deadlines =
      AhsModel.normalizeDeadlines(
        raw
      );

    deadlines.tasks.forEach(
      (task) => {
        const source =
          raw.execution.deadlines.tasks
            .find(
              (item) =>
                item.task_id ===
                task.taskId
            );

        assert.ok(source);

        assert.strictEqual(
          task.completion,
          source.completion
        );

        assert.strictEqual(
          task.deadline,
          source.deadline
        );

        assert.strictEqual(
          task.met,
          source.met
        );
      }
    );
  }
);

function engineEventResponse() {
  const raw =
    referenceResponse();

  raw.experiment_id =
    "exp-engine-1";

  const events = [
    { time: 0, type: "ARRIVED", task: 1 },
    { time: 0, type: "ARRIVED", task: 2 },
    { time: 0, type: "ARRIVED", task: 3 },
    { time: 2, type: "CPU", task: 1, core: 0 },
    { time: 3, type: "MIGRATED", task: 1, core: 0, target_core: 1 },
    { time: 5, type: "STOLEN", task: 2, core: 1 },
    { time: 6, type: "PREEMPTED", task: 3, core: 0 },
    { time: 7, type: "CPU", task: 2, core: 1 },
    { time: 8, type: "CPU_COMPLETED", task: 1, core: 1 },
    { time: 9, type: "IO", task: 3, core: 0 },
    { time: 11, type: "IO_COMPLETED", task: 3, core: 0 },
    { time: 12, type: "CPU_COMPLETED", task: 2, core: 1 },
    { time: 15, type: "COMPLETED", task: 1, core: 1 },
    { time: 18, type: "COMPLETED", task: 2, core: 1 },
    { time: 22, type: "COMPLETED", task: 3, core: 0 }
  ];

  raw.execution.events =
    events;

  raw.execution.event_counts = {
    ARRIVED: 3,
    COMPLETED: 3,
    CPU: 2,
    CPU_COMPLETED: 3,
    IO: 1,
    IO_COMPLETED: 0,
    CPU_IDLE: 0,
    PREEMPTED: 1,
    MIGRATED: 1,
    STOLEN: 1
  };

  return raw;
}

test(
  "model prefers the authoritative event stream over synthesis",
  () => {
    const raw =
      engineEventResponse();

    const consoleModel =
      AhsModel.buildExecutionEvents(
        raw
      );

    assert.ok(consoleModel);

    assert.strictEqual(
      consoleModel.executed,
      true
    );

    assert.strictEqual(
      consoleModel.events.length,
      15,
      "every engine event must be surfaced verbatim"
    );

    assert.ok(
      consoleModel.events.every(
        (event) =>
          event.authoritative === true &&
          event.source ===
            "execution.events"
      ),
      "all events must come from the authoritative stream"
    );

    const migrated =
      consoleModel.events.find(
        (event) =>
          event.type === "MIGRATED"
      );

    assert.ok(migrated);

    assert.strictEqual(
      migrated.taskId,
      1
    );

    assert.strictEqual(
      migrated.core,
      0
    );

    assert.strictEqual(
      migrated.targetCore,
      1,
      "MIGRATED must carry its destination core"
    );

    assert.strictEqual(
      consoleModel.counts.COMPLETED,
      3
    );

    assert.strictEqual(
      consoleModel.unrecorded.length,
      0,
      "a complete event stream leaves no unrecorded counters"
    );
  }
);

test(
  "model maps engine task and target_core fields",
  () => {
    const raw =
      engineEventResponse();

    const events =
      AhsModel.normalizeExecutionEvents(
        raw
      );

    assert.strictEqual(
      events.available,
      true
    );

    assert.strictEqual(
      events.source,
      "execution.events"
    );

    assert.strictEqual(
      events.events.length,
      15
    );

    const stolen =
      events.events.find(
        (event) =>
          event.type === "STOLEN"
      );

    assert.ok(stolen);

    assert.strictEqual(
      stolen.taskId,
      2,
      "engine task id alias must be read"
    );

    assert.strictEqual(
      stolen.core,
      1
    );

    const migrated =
      events.events.find(
        (event) =>
          event.type === "MIGRATED"
      );

    assert.ok(migrated);

    assert.strictEqual(
      migrated.targetCore,
      1,
      "engine target_core alias must be read"
    );

    const times =
      events.events.map(
        (event) => event.time
      );

    assert.deepStrictEqual(
      times,
      times.slice().sort(
        (a, b) =>
          a - b
      ),
      "events must be time-ordered"
    );
  }
);

test(
  "timeline exposes engine migration markers",
  () => {
    const raw =
      engineEventResponse();

    const timeline =
      AhsModel.normalizeTimeline(
        raw
      );

    assert.ok(
      Array.isArray(
        timeline.coreEvents
      )
    );

    assert.strictEqual(
      timeline.coreEvents.length,
      3,
      "migrated, stolen and preempted markers"
    );

    assert.deepStrictEqual(
      timeline.coreEvents
        .map(
          (event) =>
            event.type
        )
        .sort(),
      ["MIGRATED", "PREEMPTED", "STOLEN"]
    );
  }
);

test(
  "overview exposes the experiment id",
  () => {
    const raw =
      engineEventResponse();

    const overview =
      AhsModel.normalizeOverview(
        raw
      );

    assert.strictEqual(
      overview.experimentId,
      "exp-engine-1"
    );
  }
);

test(
  "main renders task pool cards and ready queue strip",
  async () => {
    const fetchStub =
      (url) =>
        url === "/health"
          ? okEnvelope({
              status: "ok"
            })()
          : okEnvelope(
              engineEventResponse()
            )();

    const page =
      loadMain(fetchStub);

    page.submit();
    await tick(100);

    const cards =
      page.elements.get(
        "task-pool-cards"
      );

    assert.ok(cards);

    const cardNodes =
      cards.querySelectorAll(
        ".task-pool-card"
      );

    assert.strictEqual(
      cardNodes.length,
      3,
      "one card per task"
    );

    const ids =
      cardNodes.map(
        (card) =>
          card.querySelector(
            ".task-pool-id"
          ).textContent
      );

    assert.deepStrictEqual(
      ids.sort(),
      ["T1", "T2", "T3"]
    );

    const firstCard =
      cardNodes.find(
        (card) =>
          card.querySelector(
            ".task-pool-id"
          ).textContent ===
          "T1"
      );

    assert.ok(firstCard);

    assert.ok(
      firstCard.querySelector(
        ".task-pool-activity"
      ),
      "task pool cards must include engine activity counts"
    );

    const status =
      page.elements.get(
        "task-pool-status"
      ).textContent;

    assert.strictEqual(
      status,
      "AUTHORITATIVE EVENT STREAM"
    );

    const strip =
      page.elements.get(
        "ready-queue-strip"
      );

    assert.ok(strip);

    const lanes =
      strip.querySelectorAll(
        ".queue-lane"
      );

    assert.strictEqual(
      lanes.length,
      3,
      "one lane per arrived task"
    );

    assert.ok(
      strip.querySelector(
        ".arrival"
      ),
      "arrival ticks must be drawn"
    );
  }
);

test(
  "main shows the experiment id in the navigation",
  async () => {
    const fetchStub =
      (url) =>
        url === "/health"
          ? okEnvelope({
              status: "ok"
            })()
          : okEnvelope(
              engineEventResponse()
            )();

    const page =
      loadMain(fetchStub);

    page.submit();
    await tick(100);

    const label =
      page.elements.get(
        "nav-current-experiment"
      ).textContent;

    assert.ok(
      label.indexOf("exp-engine-1") === 0,
      "experiment id must lead the navigation label"
    );
  }
);

/* ============================================================
 * PHASE 23 BENCHMARK CENTER
 * ========================================================== */

test(
  "benchmark module loads and exposes normalization surface",
  () => {
    delete global.window.AhsBenchmark;
    (0, eval)(readDashboardFile("benchmark.js"));
    assert.ok(global.window.AhsBenchmark, "benchmark.js must expose window.AhsBenchmark");
    const B = global.window.AhsBenchmark;
    ["normalizeBenchmark","normalizeProfiles","normalizeBenchmarkList","normalizeReplay",
     "renderProfiles","renderConfigSummary","renderRawMetrics","renderComparison",
     "renderValidation","renderReproducibility","renderHistory","renderExportLinks"].forEach((name)=>{
      assert.strictEqual(typeof B[name], "function", "Missing benchmark function: "+name);
    });
  }
);

test(
  "benchmark normalization preserves authoritative engine metrics",
  () => {
    delete global.window.AhsBenchmark;
    (0, eval)(readDashboardFile("benchmark.js"));
    const B = global.window.AhsBenchmark;
    const raw = {
      benchmark_id: "BM-TEST",
      generated_at: "2026-01-01T00:00:00Z",
      tool_version: "23",
      config: { profiles: ["balanced"], schedulers: ["edf"], cores: [2], seeds: [42], task_count: 5, repetitions: 1, total_runs: 2, canonical: "profiles=balanced" },
      summary: { total_runs: 2, valid_runs: 2, failed_runs: 0 },
      comparison: [{ scheduler: "edf", display: "EDF", runs: 1, mean_total_time: 22, mean_missed: 0, mean_utilization: 0.6, mean_migrations: 1 }],
      runs: [
        { workload_id: "WL-1", workload_hash: "abc123", profile: "balanced", scheduler: "edf", scheduler_display: "EDF", cores: 2, seed: 42, repetition: 0, valid: true, stale: false, issues: [],
          metrics: { total_time: 22, busy_time: 14, idle_time: 8, capacity_utilization: 0.6, all_completed: true, completed_count: 3, missed_deadlines: 0, met_count: 3, context_switches: 7, preemptions: 0, migrations: 1, steals: 0, queue_mode: "global", max_ready: 2, successful_enqueues: 5, cpu_demand: 20, io_demand: 5, edf_status: "SCHEDULABLE", rm_status: "NOT_SCHEDULABLE", gedf_status: "SCHEDULABLE", feasibility: "VERIFIED" },
          config_hash: "hash1", timestamp: "2026-01-01T00:00:00Z"
        }
      ],
      persisted: true,
      persistence_path: "benchmark_results/BM-TEST"
    };
    const model = B.normalizeBenchmark(raw);
    assert.strictEqual(model.benchmarkId, "BM-TEST");
    assert.strictEqual(model.summary.totalRuns, 2);
    assert.strictEqual(model.runs.length, 1);
    assert.strictEqual(model.runs[0].metrics.totalTime, 22);
    assert.strictEqual(model.runs[0].metrics.migrations, 1);
    assert.strictEqual(model.comparison[0].scheduler, "edf");
    assert.strictEqual(model.comparison[0].meanTotalTime, 22);
    assert.ok(!("score" in model.comparison[0]), "comparison row must not carry score");
    assert.ok(!("suitability" in model.comparison[0]), "comparison row must not carry suitability");
  }
);

test(
  "benchmark client references the real Phase 23 endpoints",
  () => {
    const content = readDashboardFile("client.js");
    assert.ok(content.includes("/benchmarks/profiles"), "client.js must call GET /benchmarks/profiles");
    assert.ok(content.includes("/benchmarks"), "client.js must call POST /benchmarks");
    assert.ok(content.includes("/replay"), "client.js must call POST /benchmarks/{id}/replay");
  }
);

test(
  "benchmark center DOM anchors exist",
  () => {
    const html = fs.readFileSync(path.join(__dirname, "..", "..", "..", "dashboard", "index.html"), "utf8");
    assert.ok(html.includes('id="area-benchmark"'), "index.html must have area-benchmark");
    assert.ok(html.includes('id="nav-benchmark"'), "index.html must have nav-benchmark");
    assert.ok(html.includes('view-benchmark-config'), "benchmark config view must exist");
    assert.ok(html.includes('view-benchmark-raw'), "raw metrics view must exist");
    assert.ok(html.includes('view-benchmark-comparison'), "comparison view must exist");
    assert.ok(html.includes('benchmark.js'), "index.html must load benchmark.js");
  }
);

test(
  "benchmark renderers use textContent and expose empty states",
  () => {
    const content = readDashboardFile("benchmark.js");
    assert.ok(content.includes("textContent"), "benchmark.js must use textContent");
    assert.ok(!content.includes("innerHTML ="), "benchmark.js must not use innerHTML for data injection");
    assert.ok(content.includes("NO RAW METRICS") || content.includes("NO COMPARISON") || content.includes("empty-note"), "benchmark renderers must declare empty states");
  }
);

/* ============================================================
 * RUN
 * ========================================================== */

runAll();
