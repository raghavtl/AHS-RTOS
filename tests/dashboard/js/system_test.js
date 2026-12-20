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

const BASE = process.env.AHS_API_URL || "http://127.0.0.1:8899";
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

// Explicit CPU intervals are the oracle. They are independent of the trace renderer.
async function verifyPolicyMatrix(M) {
  const catalog = JSON.parse((await get("/schedulers")).text);
  const policies = catalog.schedulers.concat(catalog.advanced).map(entry => entry.id);
  const expectedIds = ["fcfs","sjf","priority","rr","rr4","edf","rm","gedf","adaptive","hybrid","balanced-hybrid","lowestid"];
  check("every distinct policy is advertised", policies.length === expectedIds.length &&
    expectedIds.every(id => policies.includes(id)));
  function task(id, arrival, deadline, period, priority, ...bursts) {
    return {id, arrival, deadline, period, priority,
      phases: bursts.map((duration, i) => ({type: i % 2 ? "IO" : "CPU", duration}))};
  }
  async function execute(scheduler, tasks, cores, quantum) {
    const payload = {scheduler, cores, quantum, workload: {tasks}};
    const result = await post("/comparisons/run", payload);
    if (result.status !== 200) throw new Error(JSON.stringify(result.parsed));
    M.verifyTrial(result.parsed, payload);
    const spans = M.normalizeTimeline(result.parsed).intervals;
    for (const core of result.parsed.execution.per_core) {
      const onCore = spans.filter(span => span.core === core.core);
      if (onCore.some((span, i) => span.start >= span.end ||
          (i > 0 && span.start < onCore[i - 1].end)) ||
          onCore.reduce((sum, span) => sum + span.end - span.start, 0) !== core.busy) {
        throw new Error("Independent trace accounting disagrees with core " + core.core + " for " + scheduler);
      }
    }
    for (const input of tasks) {
      const cpu = input.phases.filter(phase => phase.type === "CPU").reduce((n, p) => n + p.duration, 0);
      const onTask = spans.filter(span => span.task === input.id).sort((a, b) => a.start - b.start);
      if (onTask.some((span, i) => span.start < input.arrival ||
          (i > 0 && span.start < onTask[i - 1].end)) ||
          onTask.reduce((sum, span) => sum + span.end - span.start, 0) !== cpu) {
        throw new Error("Independent trace accounting disagrees with task " + input.id + " for " + scheduler);
      }
    }
    return {scheduler, raw: result.parsed};
  }
  function close(a, b) { return Math.abs(a - b) < 0.0001; }
  const before = JSON.parse((await get("/experiments/list")).text).count;
  const classified = await post("/workloads/classify", {scheduler:"fcfs", cores:3, workload:{tasks:[
    task(1,2,10,10,0,2,8,1), task(2,5,0,20,4,3)
  ]}});
  const profile = classified.parsed?.workload.classification;
  check("core workload profile precedes execution and uses actual submitted parameters",
    classified.status === 200 && classified.parsed.execution.skipped && !classified.parsed.experiment_id &&
    profile?.cores === 3 && profile.cpu_ticks === 6 && profile.io_ticks === 8 &&
    profile.compute_mix === "MIXED" && profile.cpu_io_ratio === 0.75 &&
    profile.periodic === 2 && profile.periodic_deadlines === 1 && profile.deadlines === 1 &&
    profile.varied_priorities && profile.release_times === 2 && profile.first_arrival === 2 &&
    profile.last_arrival === 5 && close(profile.periodic_cpu_demand, 3/10 + 3/20));
  for (const policy of policies) {
    // Both tasks start at tick 1, wait for I/O from 2 to 4, then finish at 5.
    const {raw} = await execute(policy, [task(1,1,5,5,1,1,2,1), task(2,1,0,0,2,1,2,1)], 2);
    const e = raw.execution;
    const intervals = M.normalizeTimeline(raw).intervals;
    check(policy + " two-core timeline, deadlines and utilization", [0,1].every(core => {
      const spans = intervals.filter(i => i.core === core);
      return spans.length === 2 && spans[0].start === 1 && spans[0].end === 2 &&
        spans[1].start === 4 && spans[1].end === 5;
    }) && e.completions[1] === 5 && e.completions[2] === 5 && e.cpu_busy_time === 4 &&
      e.cpu_idle_time === 6 && close(e.capacity_utilization, 0.4) &&
      e.deadlines.met_count === 1 && e.deadlines.assessed_count === 1 &&
      e.totals.migrations === 0 && e.totals.steals === 0);

    const ioHeavy = (await execute(policy, [
      task(1,0,8,0,0,1,6,1), task(2,1,7,0,0,1,6,1)
    ], 2)).raw;
    check(policy + " I/O-heavy staggered releases, deadline and capacity",
      ioHeavy.workload.classification.compute_mix === "IO_BOUND" &&
      ioHeavy.execution.completions[1] === 8 && ioHeavy.execution.completions[2] === 9 &&
      ioHeavy.execution.deadlines.met_count === 1 && ioHeavy.execution.deadlines.missed === 1 &&
      close(ioHeavy.execution.capacity_utilization, 4/18));

    // T2 has the higher priority and earliest deadline, T1 the shorter period.
    const cpu = await execute(policy, [task(1,0,8,8,1,4), task(2,0,1,20,3,1)], 1);
    const shortFirst = ["sjf","priority","edf","gedf","adaptive","hybrid","balanced-hybrid"].includes(policy);
    const ends = shortFirst ? [5,1] : policy === "rr" ? [5,3] : [4,5];
    const expectedSpans = shortFirst ? [[2,0,1],[1,1,5]] :
      policy === "rr" ? [[1,0,2],[2,2,3],[1,3,5]] : [[1,0,4],[2,4,5]];
    const exec = cpu.raw.execution;
    check(policy + " single-core dispatch and 50%/100% observed success",
      JSON.stringify(M.normalizeTimeline(cpu.raw).intervals.map(x => [x.task,x.start,x.end])) === JSON.stringify(expectedSpans) &&
      exec.completions[1] === ends[0] && exec.completions[2] === ends[1] &&
      exec.deadlines.met_count === (shortFirst ? 2 : 1) &&
      exec.deadlines.assessed_count === 2 && exec.capacity_utilization === 1);
  }
  // Arrival during a quantum must queue before the preempted task.
  for (const quantum of [1, 2, 4]) {
    const run = await execute("rr", [task(1,0,0,0,1,5),task(2,1,0,0,1,1)], 1, quantum);
    const finish2 = quantum === 1 ? 3 : quantum + 1; // preemption precedes same-tick arrivals
    check("RR quantum " + quantum + " FIFO and recorded slice", run.raw.quantum === quantum &&
      run.raw.execution.completions[2] === finish2 && run.raw.execution.completions[1] === 6);
  }
  for (const policy of ["adaptive", "hybrid", "balanced-hybrid"]) {
    // CPU/I/O ratio 7/5 with equal priority and no deadlines selects RR.
    const run = await execute(policy, [task(1,0,0,0,1,5,5,1),task(2,1,0,0,1,1)], 1);
    check(policy + " applies the delegated Round Robin quantum",
      run.raw.quantum === 2 && run.raw.execution.per_core[0].quantum === 2 &&
      run.raw.execution.totals.preemptions === 2 && run.raw.execution.completions[2] === 3);
  }
  // FCFS orders every CPU-ready entry, including return from I/O.
  const fifo = await execute("fcfs", [
    task(1,0,0,0,0,1,4,1), task(2,1,0,0,0,5), task(3,2,0,0,0,1)
  ], 1);
  check("FCFS I/O return joins behind older READY task",
    JSON.stringify(M.normalizeTimeline(fifo.raw).intervals.map(x => [x.task,x.start,x.end])) ===
    "[[1,0,1],[2,1,6],[3,6,7],[1,7,8]]" &&
    JSON.stringify(fifo.raw.execution.comparison_key) === "[0,18,4,4,8,4]");

  for (const [policy, quantum] of [["rr",2], ["rr4",4]]) {
    const adjacent = await execute(policy, [
      {id:1,arrival:0,deadline:0,period:0,priority:0,phases:[{type:"CPU",duration:1},{type:"CPU",duration:6}]},
      task(2,0,0,0,0,1)
    ], 1);
    check(policy + " carries its slice across adjacent CPU phases",
      adjacent.raw.execution.completions[2] === quantum + 1 &&
      adjacent.raw.execution.events.some(e => e.type === "PREEMPTED" && e.task === 1 && e.time === quantum));
  }
  const leadingIo = await execute("fcfs", [{
    id:1,arrival:3,deadline:9,period:0,priority:0,
    phases:[{type:"IO",duration:2},{type:"CPU",duration:3},{type:"IO",duration:2}]
  }, {id:2,arrival:5,deadline:0,period:0,priority:0,phases:[{type:"IO",duration:4}]}], 2);
  check("leading/trailing and I/O-only latency accounting",
    JSON.stringify(leadingIo.raw.execution.latency.tasks) ===
      '[{"task_id":1,"completion":10,"turnaround":7,"waiting":0,"first_cpu_start":5,"response":2},{"task_id":2,"completion":9,"turnaround":4,"waiting":0,"first_cpu_start":null,"response":null}]' &&
    leadingIo.raw.execution.capacity_utilization === 0.15);

  const cases = [
    ["edf", 1, [task(1,0,20,4,0,6), task(2,1,1,20,0,1)], [0,8,0,0,7,3]],
    ["rm", 1, [task(1,0,2,20,0,5), task(2,1,3,3,0,1)], [1,7,0,0,6,3]],
    ["rr", 1, [task(1,0,0,0,0,8), task(2,1,0,0,0,1)], [0,11,1,1,9,5]],
    ["rr4", 1, [task(1,0,0,0,0,8), task(2,3,0,0,0,1)], [0,11,1,1,9,3]],
    ["sjf", 1, [task(1,0,0,0,0,5), task(2,0,0,0,0,1)], [0,7,1,1,6,2]],
    ["fcfs", 1, [task(1,0,0,0,0,1), task(2,0,0,0,0,3)], [0,5,1,1,4,2]]
  ];
  for (const [expected, cores, tasks, key] of cases) {
    const runs = [];
    for (const policy of policies) runs.push(await execute(policy,tasks,cores));
    const ranked = M.aggregateComparison(runs);
    const row = ranked.rows.find(r => r.scheduler === expected);
    check("measured selection " + expected + " and hand-computed key",
      (ranked.winner || ranked.tied[0]) === expected && JSON.stringify(row.key) === JSON.stringify(key),
      JSON.stringify({winner:ranked.winner,tied:ranked.tied,key:row.key}));
    if (expected === "edf" || expected === "rm") {
      const trace = runs.find(r => r.scheduler === expected).raw.execution.events;
      check(expected + " preempts on a higher-ranked arrival", trace.some(e =>
        e.type === "PREEMPTED" && e.time === 1 && e.task === 1 && e.core === 0));
    }
  }
  const global = (await execute("gedf", [
    task(1,0,12,12,0,8), task(2,0,20,20,0,8), task(3,1,2,2,0,1)
  ], 2)).raw.execution;
  check("G-EDF displaces only the lowest-ranked running task",
    global.events.filter(e => e.type === "PREEMPTED").length === 1 &&
    global.events.some(e => e.type === "PREEMPTED" && e.task === 2 && e.core === 1 && e.time === 1) &&
    global.completions[1] === 8 && global.completions[2] === 9 && global.completions[3] === 2);
  const spare = (await execute("gedf", [task(1,0,20,20,0,8), task(3,1,2,2,0,1)],2)).raw.execution;
  check("G-EDF uses a free core before preempting", spare.totals.preemptions === 0 && spare.completions[3] === 2);

  const steal = (await execute("balanced-hybrid", [task(1,0,0,0,0,4), task(3,1,0,0,0,8)], 2)).raw.execution;
  check("idle core steals queued work from a busy owner", steal.totals.steals === 1 && steal.totals.migrations === 0 &&
    steal.events.some(e => e.type === "STOLEN" && e.task === 3 && e.core === 1 && e.target_core === 0 && e.time === 1));
  const owned = (await execute("balanced-hybrid", [task(1,0,0,0,0,5)], 2)).raw.execution;
  check("idle owner dispatches its task without a spurious steal", owned.totals.steals === 0 &&
    owned.events.some(e => e.type === "CPU" && e.task === 1 && e.core === 1 && e.time === 0));
  const balanced = (await execute("balanced-hybrid",[4,8,12].map(id => task(id,0,60,60,1,10)),4)).raw.execution;
  check("load balancing performs two queue migrations", balanced.totals.migrations === 2 &&
    balanced.totals.steals === 0 && balanced.total_time === 10 && balanced.capacity_utilization === 0.75);
  check("comparisons preserve the active experiment repository",
    JSON.parse((await get("/experiments/list")).text).count === before);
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
    "gedf alias resolves to G-EDF in engine phase17 mode",
    reference.parsed &&
      reference.parsed.scheduler === "G-EDF" &&
      reference.parsed.mode === "phase17",
    "scheduler=" +
      (reference.parsed && reference.parsed.scheduler) +
      " mode=" +
      (reference.parsed && reference.parsed.mode)
  );

  const referenceId = reference.parsed.experiment_id;
  const saved = await get("/experiments/" + referenceId + "/result");
  const validation = await post("/experiments/" + referenceId + "/validate", {});
  const unknown = await post("/experiments/EXP-DOES-NOT-EXIST/validate", {});
  check("stored experiment resolves without a separate ID submission",
    saved.status === 200 && JSON.parse(saved.text).experiment_id === referenceId);
  check("stored validation uses the selected ID and rejects unknown IDs",
    validation.status === 200 && validation.parsed.valid === true &&
    validation.parsed.experimentId === referenceId && unknown.status === 404);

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
    "catalog advertises EDF with a display name",
    catalog &&
      Array.isArray(catalog.schedulers) &&
      catalog.schedulers.some(
        (entry) =>
          entry.id === "edf" &&
          typeof entry.name === "string" &&
          entry.name.length > 0
      ),
    "EDF entry missing"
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
    "edf", "rm", "fcfs", "sjf", "priority", "rr", "rr4"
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

  await verifyPolicyMatrix(M);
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
