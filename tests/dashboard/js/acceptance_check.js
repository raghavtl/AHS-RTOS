// Starts a temporary browser profile and seeds two experiments on a dedicated
// QA API instance. Requires Node.js 22+ and Edge (or set AHS_BROWSER_EXE).
"use strict";

const assert = require("node:assert/strict");
const {spawn} = require("node:child_process");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const {setTimeout: delay} = require("node:timers/promises");
const {scenarios} = require("./faculty-demo.json");

function independentMetrics(scenario, slices, completions) {
  let cpu = 0, io = 0, met = 0, missed = 0;
  const latency = scenario.tasks.map(([id, arrival, deadline, , , phases]) => {
    const demand = {CPU: 0, IO: 0};
    phases.split(",").forEach(phase => {
      const [type, ticks] = phase.split(":");
      demand[type] += Number(ticks);
    });
    cpu += demand.CPU;
    io += demand.IO;
    const slicesForTask = slices.filter(([,task]) => task === id);
    assert.equal(slicesForTask.reduce((sum, [, , start, end]) => sum + end - start, 0), demand.CPU);
    const first = slicesForTask.length ? Math.min(...slicesForTask.map(slice => slice[2])) : null;
    const completion = completions[id];
    if (deadline) completion <= arrival + deadline ? met++ : missed++;
    const turnaround = completion - arrival;
    return {task_id: id, completion, turnaround, waiting: turnaround - demand.CPU - demand.IO,
      first_cpu_start: first, response: first === null ? null : first - arrival};
  });
  const elapsed = Math.max(...Object.values(completions));
  const responses = latency.map(row => row.response).filter(value => value !== null);
  return { cpu, io, elapsed, met, missed, latency, utilization: cpu / (scenario.cores * elapsed),
    key: [missed, latency.reduce((sum, row) => sum + row.turnaround, 0),
      Math.max(0, ...responses), responses.reduce((sum, value) => sum + value, 0), elapsed, slices.length] };
}

function slicesFromTrace(events) {
  const open = new Map();
  const slices = [];
  events.forEach(event => {
    if (event.type === "CPU") {
      assert.ok(!open.has(event.core), "Each core must finish a slice before starting another");
      open.set(event.core, event);
    } else if (event.type === "CPU_COMPLETED" || event.type === "PREEMPTED") {
      const started = open.get(event.core);
      if (!started) {
        assert.equal(event.type, "PREEMPTED", "Only a phase-boundary preemption can have no open slice");
        return;
      }
      assert.equal(event.task, started.task);
      assert.ok(event.time > started.time);
      slices.push([event.core, event.task, started.time, event.time]);
      open.delete(event.core);
    }
  });
  assert.equal(open.size, 0);
  return slices.sort((a, b) => a[2] - b[2] || a[0] - b[0]);
}

function verifyMeasurement(scenario, result, slices, completions) {
  const expected = independentMetrics(scenario, slices, completions);
  assert.equal(result.execution.cpu_busy_time, expected.cpu);
  assert.equal(result.workload.classification.io_ticks, expected.io);
  assert.equal(result.workload.classification.cpu_ticks, expected.cpu);
  if (expected.io) assert.ok(Math.abs(result.workload.classification.cpu_io_ratio - expected.cpu / expected.io) < 1e-5);
  else assert.equal(result.workload.classification.cpu_io_ratio, null);
  assert.equal(result.execution.total_time, expected.elapsed);
  assert.equal(result.execution.deadlines.met_count, expected.met);
  assert.ok(Math.abs(result.execution.capacity_utilization - expected.utilization) < 1e-6);
  assert.deepEqual(result.execution.latency.tasks, expected.latency);
  assert.deepEqual(result.execution.comparison_key, expected.key);
  return expected;
}

const base = process.env.AHS_API_URL || "http://127.0.0.1:8899";
const browserExe = process.env.AHS_BROWSER_EXE ||
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe";

async function until(read, description) {
  for (let i = 0; i < 200; i++) {
    const value = await read();
    if (value) return value;
    await delay(100);
  }
  throw new Error("Timed out waiting for " + description);
}

async function seed(scheduler, quantum) {
  const tasks = [
    [1, 0, 20, 1, [4, 2, 2]], [2, 0, 18, 2, [3, 1, 2]],
    [3, 1, 25, 3, [2, 2, 2]], [4, 2, 30, 4, [5, 1, 1]]
  ].map(([id, arrival, deadline, priority, bursts]) => ({
    id, arrival, deadline, period: deadline, priority,
    phases: bursts.map((duration, i) => ({type: i % 2 ? "IO" : "CPU", duration}))
  }));
  const response = await fetch(base + "/experiments", {
    method: "POST", headers: {"Content-Type": "application/json"},
    body: JSON.stringify({scheduler, quantum, cores: 2, workload: {tasks}})
  });
  assert.equal(response.status, 200);
  return (await response.json()).experiment_id;
}

async function verify() {
  assert.ok(fs.existsSync(browserExe), "Browser executable not found: " + browserExe);
  const rr = await seed("rr", 3);
  const edf = await seed("edf");
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), "ahs-browser-"));
  const browser = spawn(browserExe, [
    "--headless=new", "--disable-gpu", "--no-first-run", "--disable-extensions",
    "--remote-debugging-port=0", "--user-data-dir=" + profile, "about:blank"
  ], {windowsHide: true, stdio: "ignore"});
  let socket;
  try {
    const portFile = path.join(profile, "DevToolsActivePort");
    await until(() => fs.existsSync(portFile), "browser startup");
    const port = fs.readFileSync(portFile, "utf8").trim().split(/\s+/)[0];
    const pages = await (await fetch("http://127.0.0.1:" + port + "/json/list")).json();
    socket = new WebSocket(pages.find(page => page.type === "page").webSocketDebuggerUrl);
    await new Promise((resolve, reject) => {
      socket.onopen = resolve;
      socket.onerror = reject;
    });

    let sequence = 0;
    const pending = new Map();
    const exceptions = [];
    socket.onmessage = ({data}) => {
      const message = JSON.parse(data);
      if (message.id) {
        pending.get(message.id)(message);
        pending.delete(message.id);
      } else if (message.method === "Runtime.exceptionThrown") {
        exceptions.push(message.params.exceptionDetails.text);
      }
    };
    async function call(method, params = {}) {
      const response = await new Promise(resolve => {
        const id = ++sequence;
        pending.set(id, resolve);
        socket.send(JSON.stringify({id, method, params}));
      });
      assert.ok(!response.error, JSON.stringify(response.error));
      return response.result;
    }
    async function read(expression) {
      const response = await call("Runtime.evaluate", {expression, returnByValue: true});
      assert.ok(!response.exceptionDetails, response.exceptionDetails?.exception?.description);
      return response.result.value;
    }
    await call("Runtime.enable");
    await call("Page.navigate", {url: base + "/"});
    await until(() => read('document.querySelector("#input-scheduler")?.options.length === 13'), "scheduler catalog");
    assert.equal(await read('document.getElementById("input-scheduler").value'), "auto");
    await read('document.getElementById("nav-comparison").click()');
    await until(() => read('window.AhsMain?.comparisonState()?.rows.length === 12'), "automatic comparison");
    assert.equal(await read("window.__lastAhsRaw.experiment_id"), edf);

    const result = await read(`({
      headings: document.querySelectorAll("#view-timeline h2,#view-analysis h2,#view-cores h2").length,
      selected: document.querySelectorAll("#comparison-container .policy-selected").length,
      alternatives: document.querySelectorAll("#comparison-container .policy-other").length,
      analysisRows: document.querySelectorAll("#suitability-container tbody tr").length,
      quantum: document.getElementById("scheduling-container").textContent.includes("Quantum"),
      moves: document.getElementById("migration-container").textContent,
      bars: document.querySelectorAll("#timeline-container .timeline-seg.busy").length,
      console: document.getElementById("event-stream").children.length,
      winner: window.AhsMain.comparisonState().winner
    })`);
    assert.equal(result.headings, 3);
    assert.equal(result.selected, 1);
    assert.equal(result.alternatives, 11);
    assert.equal(result.analysisRows, 12);
    assert.equal(result.quantum, false);
    assert.ok(result.bars >= 8);
    assert.ok(result.console > 0);

    await read('document.getElementById("nav-reproducibility").click(); document.getElementById("btn-repro-validate").click()');
    await until(() => read('document.getElementById("repro-validation-container").textContent.includes("VALIDATION PASS")'), "stored validation");
    await read('document.getElementById("replay-pause").click(); document.getElementById("replay-reset").click(); document.getElementById("replay-step").click()');

    await read(`document.getElementById("nav-comparison").click();
      document.getElementById("comparison-experiment-id").value = ${JSON.stringify(rr)};
      document.getElementById("btn-run-comparison").click()`);
    await until(() => read(`window.__lastAhsRaw.experiment_id === ${JSON.stringify(rr)} &&
      window.AhsMain.comparisonState()?.rows.length === 12`), "selected Round Robin experiment");
    assert.equal(await read('window.AhsMain.comparisonState().rows.find(row => row.scheduler === "rr").quantum'), 3);
    assert.match(await read('document.getElementById("scheduling-container").textContent'), /Quantum\s*3/);

    for (const [id, visible, ticks] of [["rr", true, "2"], ["rr4", true, "4"], ["edf", false, "2"], ["auto", true, "2"]]) {
      const quantum = await read(`(() => {
        const select = document.getElementById("input-scheduler");
        select.value = "${id}";
        select.dispatchEvent(new Event("change"));
        const input = document.getElementById("input-quantum-value");
        return [!document.getElementById("input-quantum").hidden, input.value, input.readOnly];
      })()`);
      assert.deepEqual(quantum, [visible, ticks, id === "rr4"]);
    }

    const observations = [];
    let savedSelection;
    for (const scenario of scenarios) {
      await read(`(() => {
        const scenario = ${JSON.stringify(scenario)};
        document.getElementById("nav-tasks").click();
        document.getElementById("btn-clear-all-tasks").click();
        document.getElementById("input-cores").value = scenario.cores;
        const policy = document.getElementById("input-scheduler");
        policy.value = scenario.policy || "auto";
        policy.dispatchEvent(new Event("change"));
        if (scenario.quantum) document.getElementById("input-quantum-value").value = scenario.quantum;
        scenario.tasks.forEach(task => {
          ["id", "arrival", "deadline", "period", "priority", "phases"].forEach((field, index) => {
            document.getElementById("task-" + field).value = task[index];
          });
          document.getElementById("btn-create-task").click();
        });
        window.workflowCalls = [];
        window.workflowTrials = {};
        window.originalFetch ||= window.fetch;
        window.fetch = async (url, options) => {
          if (url === "/workloads/classify" || url === "/comparisons/run" ||
              (url === "/experiments" && options.method === "POST")) {
            const job = JSON.parse(options.body);
            window.workflowCalls.push([url, job.scheduler]);
            const reply = await window.originalFetch(url, options);
            if (url === "/comparisons/run") window.workflowTrials[job.scheduler] = await reply.clone().json();
            return reply;
          }
          return window.originalFetch(url, options);
        };
        document.getElementById("btn-run").click();
      })()`);
      await until(() => read('["success", "error"].includes(document.getElementById("status-strip").dataset.state)'), scenario.name);
      assert.equal(await read('document.getElementById("status-strip").dataset.state'), "success",
        scenario.name + ": " + await read('document.getElementById("status-message").textContent'));
      const calls = await read("window.workflowCalls");
      const policy = scenario.policy || scenario.winner;
      assert.deepEqual(calls.at(-1), ["/experiments", policy]);
      const raw = await read("window.__lastAhsRaw");
      const selectedLabel = await read(`window.AhsModel.schedulerLabel(${JSON.stringify(policy)})`);
      if (scenario.winner || policy === "gedf") {
        assert.equal(await read('document.getElementById("config-scheduler").textContent'), selectedLabel);
        assert.equal(await read(`Array.from(document.querySelectorAll("#decision-board-host .decision-card"))
          .find(card => card.querySelector(".decision-label").textContent === "SELECTED SCHEDULER")
          .querySelector(".decision-value").textContent`), selectedLabel);
      }
      if (scenario.name.startsWith("Supplied")) {
        const profileCard = await read(`Array.from(document.querySelectorAll("#decision-board-host .decision-card"))
          .find(card => card.querySelector(".decision-label").textContent === "REAL-TIME PROFILE")
          .textContent`);
        assert.match(profileCard, scenario.cpuModel
          ? /PERIODIC REAL-TIMEEngine classification: 4 of 4/
          : /GENERALEngine classification: 0 of 4/);
        assert.equal(await read('document.querySelectorAll("#decision-board-host.decision-grid > .decision-grid").length'), 0);
        assert.equal(await read('document.querySelectorAll("#analysis-container.analysis-grid > .analysis-grid").length'), 0);
      }
      const slices = slicesFromTrace(raw.execution.events);
      assert.deepEqual(slices, scenario.slices.slice().sort((a, b) => a[2] - b[2] || a[0] - b[0]), scenario.name);
      assert.deepEqual(raw.execution.completions, scenario.completions);
      const expected = verifyMeasurement(scenario, raw, scenario.slices, scenario.completions);
      const mix = expected.io === 0 || expected.cpu / expected.io >= 2 ? "CPU_BOUND"
        : expected.cpu / expected.io <= 0.5 ? "IO_BOUND" : "MIXED";
      assert.equal(raw.workload.classification.compute_mix, mix);
      if (scenario.cpuModel) {
        const model = scenario.cpuModel;
        const utilization = scenario.tasks.reduce((sum, task) =>
          sum + [...task[5].matchAll(/CPU:(\d+)/g)].reduce((cpu, phase) => cpu + Number(phase[1]), 0) / task[3], 0);
        assert.ok(Math.abs(utilization - model.utilization) < 1e-9);
        assert.equal(mix, model.mix);
        for (const policy of ["rm", "edf", "gedf"].filter(policy => model[policy])) {
          assert.equal(raw.analysis[policy].status, model[policy]);
          assert.ok(Math.abs(raw.analysis[policy].utilization - utilization) < 1e-6);
        }
        const n = scenario.tasks.length;
        assert.ok(Math.abs(raw.analysis.rm.bound - n * (2 ** (1 / n) - 1)) < 1e-6);
        assert.equal(raw.analysis.edf.bound, 1);
        if (model.gedf) {
          assert.equal(raw.analysis.gedf.bound, 3.1);
          assert.equal(raw.feasibility.verdict, "VERIFIED");
          assert.deepEqual(raw.execution.per_core.map(core => core.busy), [8, 6, 2, 5]);
        }
      }
      assert.match(await read('document.getElementById("workflow-classification").textContent'), /Engine profile/);
      assert.match(await read('document.getElementById("latency-container").textContent'), /CPU response/);
      const timeline = await read('document.querySelectorAll("#timeline-container .timeline-seg.busy").length');
      assert.equal(timeline, slices.length);
      const showQuantum = await read('document.getElementById("scheduling-container").textContent.includes("Quantum")');
      assert.equal(showQuantum, !!raw.quantum || raw.execution.per_core.some(core => core.quantum > 0));
      const movement = raw.execution.events.filter(e => ["MIGRATED", "STOLEN"].includes(e.type))
        .map(e => [e.type, e.time, e.task, e.core, e.target_core]);
      if (scenario.movements) {
        assert.deepEqual(movement, scenario.movements);
        const rendered = await read(`Array.from(document.querySelector("#migration-container table tbody").rows,
          row => Array.from(row.cells, cell => cell.textContent))`);
        assert.deepEqual(rendered, movement.map(([type, time, task, from, to]) => [time, type, task, from, to].map(String)));
      }
      const trials = await read("window.workflowTrials");
      if (scenario.winner) {
        if (scenario.adaptive) {
          assert.equal(trials.adaptive.scheduler, scenario.adaptive);
          assert.equal(trials.adaptive.adaptive.recommendation.scheduler, scenario.adaptive);
          assert.deepEqual(trials.adaptive.execution.completions, trials[scenario.adaptive].execution.completions);
        }
        assert.ok((await read('document.getElementById("comparison-status").textContent'))
          .includes("SELECTED: " + selectedLabel));
        assert.equal(calls.length, 14);
        assert.equal(calls[0][0], "/workloads/classify");
        assert.equal(new Set(calls.slice(1, -1).map(call => call[1])).size, 12);
        assert.ok(calls.slice(1, -1).every(call => call[0] === "/comparisons/run"));
        assert.deepEqual(raw.execution, trials[policy].execution);
        assert.equal(trials.rr.quantum, scenario.quantum);
        assert.equal(trials.rr4.quantum, 4);
        assert.equal(await read('document.querySelectorAll("#suitability-container .policy-other").length'), 11);
        assert.equal(await read('document.querySelectorAll("#suitability-container .policy-selected").length'), 1);
        const rowText = await read('document.querySelector("#suitability-container .policy-selected").closest("tr").textContent');
        assert.ok(rowText.includes((100 * raw.execution.capacity_utilization).toFixed(2) + "%"));
        const assessed = expected.met + expected.missed;
        if (assessed) assert.ok(rowText.includes((100 * expected.met / assessed).toFixed(2) + "%"));
        else assert.match(rowText, /no deadlines/);
        const order = Object.entries(trials).map(([id, trial]) => {
          const measured = verifyMeasurement(scenario, trial, slicesFromTrace(trial.execution.events), trial.execution.completions);
          const hasDeadline = scenario.tasks.some(task => task[2] > 0);
          const hasPeriod = scenario.tasks.some(task => task[3] > 0);
          const variedPriority = new Set(scenario.tasks.map(task => task[4])).size > 1;
          const fallback = (["gedf","edf"].includes(id) && !hasDeadline) || (id === "rm" && !hasPeriod) ||
            (id === "priority" && !variedPriority);
          const tier = fallback ? 2 : ["adaptive","hybrid","balanced-hybrid","lowestid"].includes(id) ? 1 : 0;
          assert.equal(trial.execution.tie_break_priority, tier);
          return {id, key: measured.key, tier};
        }).sort((a, b) => {
          const different = a.key.findIndex((value, i) => value !== b.key[i]);
          return different === -1 ? a.tier - b.tier || a.id.localeCompare(b.id)
            : a.key[different] - b.key[different];
        });
        assert.equal(order[0].id, policy);
        if (scenario.tie) assert.equal(await read('window.AhsMain.comparisonState().tie'), true);
        if (scenario.quantum === 3 && policy === "fcfs") savedSelection = raw.experiment_id;
      }
      observations.push({scenario: scenario.name, policy, expected, actual: {
        completions: raw.execution.completions, slices, utilization: raw.execution.capacity_utilization,
        rankingKey: raw.execution.comparison_key, movements: movement, latency: raw.execution.latency.tasks,
        trialRankingKeys: Object.fromEntries(Object.entries(trials).map(([id, trial]) => [id, trial.execution.comparison_key]))
      }});
      console.log("PASS " + scenario.name + " → " + policy + " [" + expected.key.join(", ") + "]");
    }

    await call("Page.navigate", {url: base + "/"});
    await until(() => read('document.querySelector("#input-scheduler")?.options.length === 13'), "dashboard reload");
    await read(`document.getElementById("nav-comparison").click();
      document.getElementById("comparison-experiment-id").value = ${JSON.stringify(savedSelection)};
      document.getElementById("load-comparison-experiment").click()`);
    await until(() => read(`window.__lastAhsRaw?.experiment_id === ${JSON.stringify(savedSelection)} &&
      window.AhsMain.comparisonState()?.automatic === true`), "stored automatic selection");
    assert.equal(await read('window.AhsMain.comparisonState().rows.find(row => row.scheduler === "rr").quantum'), 3);
    assert.match(await read('document.getElementById("decision-board-host").textContent'), /reproduced the automatic selection/);

    await read(`document.getElementById("nav-tasks").click(); document.getElementById("btn-run").click()`);
    assert.equal(await read('document.getElementById("status-strip").dataset.state'), "validation");
    await read(`document.getElementById("task-phases").value = "CPU:1";
      document.getElementById("btn-create-task").click();
      window.originalFetch = window.fetch;
      window.workflowCalls = [];
      window.fetch = (url, options) => {
        window.workflowCalls.push([url, options?.method]);
        return window.originalFetch(url, options);
      };`);
    await read(`(() => {
      window.workflowCalls = [];
      const fetchAndRecord = window.fetch;
      window.fetch = async (url, options) => {
        const response = await fetchAndRecord(url, options);
        if (url !== "/comparisons/run" || JSON.parse(options.body).scheduler !== "fcfs") return response;
        const raw = await response.json();
        raw.execution.capacity_utilization = 0;
        return new Response(JSON.stringify(raw), {status: 200});
      };
      document.getElementById("nav-tasks").click();
      document.getElementById("btn-run").click();
    })()`);
    await until(() => read('document.getElementById("status-strip").dataset.state === "error"'), "inconsistent trial rejection");
    assert.equal(await read('window.workflowCalls.filter(call => call[0] === "/experiments").length'), 0);
    assert.match(await read('document.getElementById("suitability-container").textContent'), /CPU totals and utilization do not reconcile/);

    await read(`(() => {
      window.workflowCalls = [];
      window.fetch = async (url, options) => {
        window.workflowCalls.push([url, options?.method]);
        const response = await window.originalFetch(url, options);
        if (url !== "/workloads/classify") return response;
        const raw = await response.json();
        raw.workload.classification.cpu_ticks++;
        return new Response(JSON.stringify(raw), {status: 200});
      };
      document.getElementById("btn-run").click();
    })()`);
    await until(() => read('document.getElementById("status-strip").dataset.state === "error"'), "inconsistent classification rejection");
    assert.deepEqual(await read("window.workflowCalls"), [["/workloads/classify", "POST"]]);
    assert.match(await read('document.getElementById("status-message").textContent'), /profile does not reconcile/);

    assert.deepEqual(exceptions, []);
    if (process.env.AHS_FACULTY_RESULTS) {
      fs.writeFileSync(process.env.AHS_FACULTY_RESULTS, JSON.stringify({scenarios: observations}, null, 2) + "\n");
    }
    console.log("PASS: automatic EDF, RM, SJF, RR and FCFS workflows, stored comparison, replay, migration, quantum and validation");
  } finally {
    if (socket) socket.close();
    if (browser.exitCode === null) {
      const exited = new Promise(resolve => browser.once("exit", resolve));
      browser.kill();
      await exited;
    }
    fs.rmSync(profile, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
  }
}

verify().catch(error => { console.error(error); process.exitCode = 1; });
