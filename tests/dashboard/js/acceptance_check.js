// AHS-RTOS Phase 21 — Headless Edge acceptance audit.
//
// Audits dashboard startup in headless Edge. The operator submits and
// executes workloads explicitly. The live system tests and demonstration
// workflows cover populated execution, analysis, and replay views.
//
// Checks the idle state, controls, and browser console.
//
// Requires the API server on 127.0.0.1:8899 and Edge installed.
"use strict";

const { execFile } = require("child_process");

const EDGE =
  "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe";
const URL = "http://127.0.0.1:8899/";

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

function main() {
  execFile(
    EDGE,
    [
      "--headless=new",
      "--disable-gpu",
      "--no-first-run",
      "--no-default-browser-check",
      "--disable-extensions",
      "--mute-audio",
      "--virtual-time-budget=15000",
      "--enable-logging=stderr",
      "--dump-dom",
      URL
    ],
    {
      timeout: 60000,
      maxBuffer: 64 * 1024 * 1024
    },
    (error, stdout, stderr) => {
      const dom = stdout || "";

      console.log(
        "dom bytes: " +
          dom.length +
          "  stderr bytes: " +
          (stderr || "").length
      );

      if (error) {
        check(
          "edge launched",
          false,
          String(error && error.message)
        );
      }

      // ---------------------------------------------------------
      // STATE
      // ---------------------------------------------------------

      check(
        "dashboard awaits explicit execution",
        /id="status-strip"[^>]*data-state="idle"/.test(dom) &&
          /id="experiment-mode-badge"[^>]*>NO EXPERIMENT<\/div>/.test(dom),
        "idle experiment state missing"
      );

      check(
        "submit and execute controls enforce the workflow",
        /id="btn-submit-workload"/.test(dom) &&
          /id="btn-execute-experiment"[^>]*disabled/.test(dom),
        "submission controls missing or execute enabled before validation"
      );

      check(
        "execution and persistence views are ready",
        /id="timeline-controls"/.test(dom) &&
          /id="cores-container"/.test(dom) &&
          /id="btn-report-replay"[^>]*disabled/.test(dom),
        "execution, multicore or replay controls missing"
      );

      // ---------------------------------------------------------
      // CONTROL PANEL SURFACE
      // ---------------------------------------------------------

      check(
        "experiment form controls present",
        /id="input-workload"/.test(dom) &&
          /id="input-cores"/.test(dom) &&
          /id="input-scheduler"/.test(dom) &&
          /id="input-name"/.test(dom) &&
          /id="input-description"/.test(dom) &&
          /id="input-quantum-value"/.test(dom),
        "form control missing"
      );

      check(
        "decision board host present",
        /id="decision-board-host"/.test(dom),
        "decision host missing"
      );

      check(
        "comparison lab controls present",
        /id="input-schedulers-compare"/.test(dom) &&
          /id="btn-run-comparison"/.test(dom) &&
          /id="comparison-container"/.test(dom),
        "comparison controls missing"
      );

      check(
        "inline workload editor present",
        /id="inline-workload-editor"/.test(dom) &&
          /id="btn-add-task"/.test(dom),
        "inline editor missing"
      );

      // ---------------------------------------------------------
      // CONSOLE / JAVASCRIPT ERRORS
      // ---------------------------------------------------------

      const log = stderr || "";

      check(
        "no uncaught JavaScript errors",
        /Uncaught/.test(log) === false,
        log
          .split("\n")
          .filter((line) =>
            /Uncaught|ERROR|error/i.test(line)
          )
          .slice(0, 3)
          .join(" | ")
      );

      console.log("");
      console.log("==================================================");
      console.log("AHS-RTOS PHASE 21 HEADLESS ACCEPTANCE");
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
        console.log("HEADLESS ACCEPTANCE: FAIL");
        process.exitCode = 1;
        return;
      }

      console.log("");
      console.log("HEADLESS ACCEPTANCE: PASS");
    }
  );
}

main();