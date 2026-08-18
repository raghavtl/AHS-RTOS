// Cross-check: normalize the LIVE API response (reference experiment) with
// the dashboard's model.js and print every view the page renders, plus the
// summary consistency checks.  Exits non-zero if anything is inconsistent.
"use strict";
const fs = require("fs");
global.window = global;
const src = fs.readFileSync("dashboard/js/model.js", "utf8");
(0, eval)(src);
const M = global.window.AhsModel;

function fromFile() {
  return JSON.parse(fs.readFileSync(process.argv[2], "utf8"));
}

async function fromLiveApi() {
  const response = await fetch("http://127.0.0.1:8899/experiments", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({
      scheduler: "phase17",
      cores: 2,
      workload: { file: "examples/workloads/basic_workload.txt" }
    })
  });
  if (response.status !== 200) {
    throw new Error("live API returned " + response.status);
  }
  return JSON.parse(await response.text());
}

const rawPromise = process.argv[2] ? Promise.resolve(fromFile()) : fromLiveApi();
rawPromise.then(function (raw) {
  console.log("state:", M.stateOf(raw));
const overview = M.normalizeOverview(raw);
console.log("overview:", JSON.stringify({
  scheduler: overview.scheduler, cores: overview.cores,
  tasks: overview.taskCount, cpu: overview.cpuDemand, io: overview.ioDemand,
  totalTime: overview.totalTime, migrations: overview.migrations,
  feasibility: overview.feasibilityVerdict
}));
console.log("tasks rows:", M.normalizeTasks(raw).length);
const timeline = M.normalizeTimeline(raw);
console.log("timeline total:", timeline.totalTime, "completions:",
  timeline.completions.map(c => "T" + c.taskId + "@" + c.time).join(" "));
console.log("cores:", M.normalizeCores(raw).map(c =>
  "C" + c.core + " busy=" + c.busy + " idle=" + c.idle).join(" "));
const deadlines = M.normalizeDeadlines(raw);
console.log("deadlines: met=" + deadlines.metCount + " missed=" + deadlines.missed);
const analysis = M.normalizeAnalysis(raw);
console.log("gedf:", analysis.gedf.status, "edf:", analysis.edf.status);
const summary = M.normalizeSummary(raw);
console.log("summary verdict:", summary.verdictLabel, "(" + summary.statusName + ")");
summary.checks.forEach(c => console.log("  [" + (c.valid ? "PASS" : "WARN") + "] " + c.label));
console.log("checks passed:", summary.checksPassed);
  if (!summary.checksPassed) { process.exitCode = 1; }
}).catch(function (err) {
  console.error("crosscheck failed:", err.message);
  process.exitCode = 1;
});