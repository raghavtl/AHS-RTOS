#!/usr/bin/env node
// AHS-RTOS Phase 21 — Live system test against the real engine.
//
// Requires the API server running on 127.0.0.1:8899
//   (e.g. build\AHS-RTOS-API.exe 8899  launched from the repo root)
//
// Exercises the master-lab surfaces end to end:
//   1. static assets served by the Phase 21 StaticAssets layer
//   2. real experiments across schedulers and workloads
//   3. api-side validation rejections
//   4. deterministic repeat runs
//   5. multi-scheduler comparison aggregation
// Exits non-zero on any failure.
"use strict";

const BASE = "http://127.0.0.1:8899";
const fs = require("fs");
const path = require("path");

let passed = 0;
let failed = 0;
const failures = [];

function check(name, condition, detail) {
  if (condition) {
    passed++;
    console.log("PASS  " + name);
  } else {
    failed++;
    failures.push(name);
    console.log("FAIL  " + name + "  ->  " + (detail || "condition false"));
  }
}

async function post(pathName, body, contentType) {
  const response = await fetch(BASE + pathName, {
    method: "POST",
    headers: {
      "Content-Type": contentType || "application/json"
    },
    body: typeof body === "string" ? body : JSON.stringify(body)
  });

  let text = await response.text();

  let parsed = null;
  try {
    parsed = JSON.parse(text);
  } catch (error) {
    parsed = null;
  }

  return { status: response.status, parsed, text };
}

async function get(pathName) {
  const response = await fetch(BASE + pathName);
  const text = await response.text();
  return {
    status: response.status,
    text,
    contentType: response.headers.get("content-type") || ""
  };
}

function experiment(scheduler, workload, cores, extra) {
  const payload = { scheduler };
  if (cores !== undefined && cores !== null) {
    payload.cores = cores;
  }
  if (typeof workload === "string") {
    payload.workload = { file: workload };
  } else {
    payload.workload = { tasks: workload };
  }
  Object.assign(payload, extra || {});
  return payload;
}

async function runExperiment(payload) {
  const result = await post("/experiments", payload);
  return result;
}

function stripRunIdentity(document) {
  if (!document || typeof document !== "object") {
    return document;
  }
  // The correlation identity is unique per run by design;
  // everything else must be byte-identical.
  return JSON.parse(
    JSON.stringify(document, function (key, value) {
      return key === "experiment_id" ? "EXP-000" : value;
    })
  );
}

async function main() {
  // ---------------------------------------------------------------
  // 1. STATIC ASSETS
  // ---------------------------------------------------------------

  const assets = [
    ["/", "text/html"],
    ["/assets/index.html", "text/html"],
    ["/assets/styles.css", "text/css"],
    ["/assets/js/main.js", "application/javascript"],
    ["/assets/js/render.js", "application/javascript"],
    ["/assets/js/model.js", "application/javascript"],
    ["/assets/js/client.js", "application/javascript"]
  ];

  for (const [asset, contentType] of assets) {
    const result = await get(asset);

    check(
      "static asset served: " + asset,
      result.status === 200 && result.text.length > 0,
      "status=" + result.status + " bytes=" + result.text.length
    );

    check(
      "static asset content type: " + asset,
      result.contentType.indexOf(contentType) !== -1,
      "type=" + result.contentType
    );
  }

  const grip = await get("/assets/styles.css");

  check(
    "css reaches the browser (not embedded bytes)",
    grip.text.indexOf("PHASE 21 MASTER LAB") !== -1,
    "marker missing"
  );

  const mainScript = await get("/assets/js/main.js");

  check(
    "main.js served as javascript (tag order safe)",
    mainScript.text.indexOf("postExperiment") !== -1,
    "client entry missing"
  );

  check(
    "no script tag loads styles.css from the body",
    (await get("/")).text.indexOf(
      "<script src=\"/assets/styles.css\">"
    ) === -1,
    "stray stylesheet script tag"
  );

  const pageHtml = await get("/");

  check(
    "script tags reference the whitelisted asset paths",
    pageHtml.text.indexOf(
      "/assets/js/main.js"
    ) !== -1 &&
      pageHtml.text.indexOf(
        "/assets/js/model.js"
      ) !== -1 &&
      pageHtml.text.indexOf(
        "/assets/js/client.js"
      ) !== -1,
    "asset path mismatch"
  );

  // ---------------------------------------------------------------
  // 2. REAL EXPERIMENTS — REFERENCE
  // ---------------------------------------------------------------

  const reference = await runExperiment(
    experiment(
      "gedf",
      "examples/workloads/basic_workload.txt",
      2
    )
  );

  check(
    "reference experiment accepted",
    reference.status === 200,
    "status=" + reference.status
  );

  check(
    "gedf request resolves to the engine G-EDF phase17 mode",
    reference.parsed &&
      reference.parsed.scheduler === "G-EDF" &&
      reference.parsed.mode === "phase17",
    "scheduler=" +
      (reference.parsed && reference.parsed.scheduler) +
      " mode=" +
      (reference.parsed && reference.parsed.mode)
  );

  // ---------------------------------------------------------------
  // 2a. SCHEDULER CATALOG (GET /schedulers)
  // ---------------------------------------------------------------

  const catalogResult = await get("/schedulers");

  let catalog = null;
  try {
    catalog = catalogResult.text
      ? JSON.parse(catalogResult.text)
      : null;
  } catch (error) {
    catalog = null;
  }

  check(
    "scheduler catalog served by the API",
    catalogResult.status === 200 &&
      catalog &&
      Array.isArray(catalog.schedulers),
    "status=" +
      catalogResult.status +
      " schedulers=" +
      (catalog && Array.isArray(catalog.schedulers)
        ? catalog.schedulers.length
        : "none")
  );

  check(
    "catalog advertises gedf with a display name",
    catalog &&
      Array.isArray(catalog.schedulers) &&
      catalog.schedulers.some(
        (entry) =>
          entry.id === "gedf" &&
          typeof entry.name === "string" &&
          entry.name.length > 0
      ),
    "gedf entry missing"
  );

  check(
    "reference experiment executed successfully",
    reference.parsed &&
      reference.parsed.execution &&
      reference.parsed.execution.success === true,
    "missing execution.success"
  );

  check(
    "reference experiment carries completions",
    reference.parsed &&
      reference.parsed.execution &&
      reference.parsed.execution.completions &&
      Object.keys(reference.parsed.execution.completions).length > 0,
    "no completions recorded"
  );

  check(
    "reference experiment carries deadline verdicts",
    reference.parsed &&
      reference.parsed.execution &&
      reference.parsed.execution.deadlines &&
      typeof reference.parsed.execution.deadlines.missed === "number",
    "no deadline verdicts"
  );

  check(
    "reference experiment carries per-core evidence",
    reference.parsed &&
      Array.isArray(reference.parsed.execution.per_core) &&
      reference.parsed.execution.per_core.length === 2,
    "per_core data missing"
  );

  // ---------------------------------------------------------------
  // 3. MULTI-SCHEDULER SWEEP (same workloads, deterministic engine)
  // ---------------------------------------------------------------

  const schedulers = [
    "gedf", "edf", "rm", "fcfs", "sjf", "priority",
    "lowestid", "rr", "rr4", "hybrid", "adaptive",
    "phase13", "phase14", "phase15", "phase16", "phase17",
    "g-edf", "global-edf"
  ];

  const workloads = [
    "examples/workloads/basic_workload.txt",
    "examples/workloads/io_heavy.txt",
    "examples/workloads/imbalanced_cpu.txt"
  ];

  const sweepResults = {};

  for (const scheduler of schedulers) {
    const payload = experiment(
      scheduler,
      workloads[scheduler === "rr" ? 1 : 0],
      2,
      scheduler === "rr" ? { quantum: 2 } : undefined
    );

    const result = await runExperiment(payload);

    const okay =
      result.status === 200 &&
      result.parsed &&
      result.parsed.execution &&
      Array.isArray(result.parsed.execution.per_core);

    check(
      "sweep scheduler accepted: " + scheduler,
      okay,
      "status=" + result.status
    );

    if (okay) {
      sweepResults[scheduler] = result.parsed;
    }
  }

  // ---------------------------------------------------------------
  // 4. DETERMINISM — the engine is authoritative and repeatable
  // ---------------------------------------------------------------

  const first = await runExperiment(
    experiment("gedf", "examples/workloads/basic_workload.txt", 2)
  );
  const second = await runExperiment(
    experiment("gedf", "examples/workloads/basic_workload.txt", 2)
  );

  check(
    "repeat runs are byte-identical (modulo run identity)",
    JSON.stringify(stripRunIdentity(first.parsed)) ===
      JSON.stringify(stripRunIdentity(second.parsed)),
    "determinism broken"
  );

  // ---------------------------------------------------------------
  // 5. INLINE WORKLOAD VIA REAL API
  // ---------------------------------------------------------------

  const inline = await runExperiment(
    experiment("edf", [
      { id: 1, arrival: 0, priority: 1, deadline: 10, period: 10, wcet: 3, phases: [{ type: "CPU", duration: 3 }] },
      { id: 2, arrival: 0, priority: 2, deadline: 15, period: 15, wcet: 4, phases: [{ type: "CPU", duration: 4 }] }
    ], 1)
  );

  check(
    "inline workload accepted",
    inline.status === 200 &&
      inline.parsed &&
      inline.parsed.workload &&
      inline.parsed.workload.task_count === 2,
    "status=" + inline.status
  );

  const rr = await runExperiment(
    experiment("rr", [
      { id: 1, arrival: 0, priority: 1, deadline: 10, period: 10, wcet: 4, phases: [{ type: "CPU", duration: 4 }] }
    ], 1, { quantum: 2 })
  );

  check(
    "round robin with quantum accepted",
    rr.status === 200 && rr.parsed && rr.parsed.scheduler === "rr",
    "status=" + rr.status
  );

  // ---------------------------------------------------------------
  // 6. API VALIDATION — rejections the dashboard must surface cleanly
  // ---------------------------------------------------------------

  const rejections = [
    [
      "unknown scheduler rejected",
      experiment("INVALID", "examples/workloads/basic_workload.txt", 2),
      400,
      "invalid_scheduler"
    ],
    [
      "core count 0 rejected",
      experiment("phase17", "examples/workloads/basic_workload.txt", 0),
      400,
      "core_count_too_small"
    ],
    [
      "core count 65 rejected",
      experiment("phase17", "examples/workloads/basic_workload.txt", 65),
      400,
      "core_count_too_large"
    ],
    [
      "missing workload rejected",
      { scheduler: "phase17", cores: 2 },
      400,
      "missing_workload"
    ],
    [
      "quantum without rr rejected",
      experiment("phase17", "examples/workloads/basic_workload.txt", 2, { quantum: 2 }),
      400,
      "quantum_requires_round_robin"
    ],
    [
      "rr without quantum uses the engine default",
      experiment("rr", "examples/workloads/basic_workload.txt", 2),
      200,
      null
    ],
    [
      "zero quantum rejected",
      experiment("rr", "examples/workloads/basic_workload.txt", 2, { quantum: 0 }),
      400,
      "invalid_quantum"
    ],
    [
      "negative task wcet rejected",
      experiment("phase17", [{ id: 1, arrival: 0, priority: 1, deadline: 10, period: 10, wcet: -1, phases: [{ type: "CPU", duration: 1 }] }], 1),
      400,
      "invalid_wcet"
    ],
    [
      "task without phases rejected",
      experiment("phase17", [{ id: 1, arrival: 0, priority: 1, deadline: 10, period: 10, wcet: 2 }], 1),
      400,
      "invalid_phase"
    ],
    [
      "duplicate task id rejected",
      experiment("phase17", [
        { id: 1, arrival: 0, priority: 1, deadline: 10, period: 10, wcet: 2, phases: [{ type: "CPU", duration: 2 }] },
        { id: 1, arrival: 0, priority: 2, deadline: 10, period: 10, wcet: 2, phases: [{ type: "CPU", duration: 2 }] }
      ], 1),
      400,
      "duplicate_task_id"
    ]
  ];

  for (const [name, payload, status, code] of rejections) {
    const result = await post("/experiments", payload);

    if (code === null) {
      check(
        "acceptance: " + name,
        result.status === status &&
          result.parsed &&
          result.parsed.scheduler === "rr",
        "status=" + result.status
      );

      continue;
    }

    const matched =
      result.status === status &&
      result.parsed &&
      result.parsed.error &&
      result.parsed.error.code === code;

    check(
      "rejection: " + name,
      matched,
      "status=" + result.status +
        " code=" +
        (result.parsed && result.parsed.error
          ? result.parsed.error.code
          : "none")
    );
  }

  const badJson = await post(
    "/experiments",
    "{not valid json",
    "application/json"
  );

  check(
    "malformed JSON rejected",
    badJson.status === 400 && badJson.parsed && badJson.parsed.error,
    "status=" + badJson.status
  );

  const badType = await post(
    "/experiments",
    "scheduler=phase17",
    "text/plain"
  );

  check(
    "wrong content type rejected",
    badType.status === 415,
    "status=" + badType.status
  );

  // ---------------------------------------------------------------
  // 7. COMPARISON AGGREGATION ACROSS LIVE RUNS
  // ---------------------------------------------------------------

  const compareSchedulers = ["gedf", "edf", "rm"];
  const comparisonRuns = [];

  for (const scheduler of compareSchedulers) {
    const result = await runExperiment(
      experiment(
        scheduler,
        "examples/workloads/basic_workload.txt",
        2
      )
    );

    if (result.status === 200 && result.parsed) {
      comparisonRuns.push({
        scheduler,
        raw: result.parsed
      });
    }
  }

  global.window = global;
  const src = fs.readFileSync(
    path.join("dashboard", "js", "model.js"),
    "utf8"
  );
  (0, eval)(src);
  const M = global.window.AhsModel;

  const aggregate = M.aggregateComparison(comparisonRuns);

  check(
    "comparison aggregated all live runs",
    aggregate.rows.length === compareSchedulers.length,
    "rows=" + aggregate.rows.length
  );

  check(
    "comparison produced a determinable winner",
    typeof aggregate.winner === "string" || aggregate.tie === true,
    "winner=" + aggregate.winner + " tie=" + aggregate.tie
  );

  check(
    "comparison explains its reasoning",
    aggregate.reasons.length > 0,
    "reasons missing"
  );

  // ---------------------------------------------------------------
  // 8. CONSOLE MODEL FROM LIVE DATA
  // ---------------------------------------------------------------

  const consoleModel = M.buildExecutionEvents(reference.parsed);

  check(
    "console model derived from live data",
    consoleModel.events.length >=
      3 * Object.keys(reference.parsed.execution.completions).length &&
      consoleModel.unrecorded.length > 0,
    "events=" + consoleModel.events.length +
      " unrecorded=" + consoleModel.unrecorded.length
  );

  // ---------------------------------------------------------------
  // SUMMARY
  // ---------------------------------------------------------------

  console.log("");
  console.log("==================================================");
  console.log("AHS-RTOS PHASE 21 LIVE SYSTEM TEST");
  console.log("==================================================");
  console.log("Passed : " + passed);
  console.log("Failed : " + failed);

  if (failed > 0) {
    console.log("");
    console.log("FAILURES:");
    failures.forEach(function (name) {
      console.log("  FAILED: " + name);
    });
    console.log("");
    console.log("LIVE SYSTEM TEST: FAIL");
    process.exitCode = 1;
    return;
  }

  console.log("");
  console.log("LIVE SYSTEM TEST: PASS");
}

main().catch(function (error) {
  console.error("system test crashed:", error);
  process.exitCode = 1;
});