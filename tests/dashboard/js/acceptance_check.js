// AHS-RTOS Phase 21 — Headless Edge acceptance audit.
//
// Loads the live dashboard in headless Microsoft Edge, lets the
// autostart reference experiment complete, then audits the rendered
// DOM and the browser console:
//
//   * success state reached
//   * lab panels (event console, task lanes, decision board) populated
//   * no error/offline states rendered
//   * no uncaught JavaScript errors in the console log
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

      if (error && error.code !== null) {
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
        "autostart experiment reached success state",
        /id="status-strip"[^>]*data-state="success"/.test(
          dom
        ) ||
          /id="status-strip" data-state="success"/.test(
            dom
          ) ||
          /status-strip[^>]*data-state="success"/.test(
            dom
          ),
        "success state marker missing from" +
          " rendered page"
      );

      check(
        "no error state rendered",
        dom.indexOf("Experiment rejected") === -1 &&
          dom.indexOf("API offline") === -1,
        "error state visible in DOM"
      );

      check(
        "no validation state rendered",
        dom.indexOf("Configuration invalid") === -1,
        "unexpected validation UI"
      );

      // ---------------------------------------------------------
      // LAB PANELS
      // ---------------------------------------------------------

      check(
        "event console populated",
        dom.indexOf("REPLAY — RECORDED RESULT") !== -1 &&
          /data-time="\d+"/.test(dom),
        "console rows missing"
      );

      check(
        "count-only evidence rendered",
        dom.indexOf(
          "ENGINE COUNTS — NO PER-EVENT TIMESTAMPS EXPOSED"
        ) !== -1,
        "aggregate header missing"
      );

      check(
        "task lifecycle lanes populated",
        dom.indexOf("AUTHORITATIVE LIFECYCLE") !== -1,
        "lane panel missing"
      );

      check(
        "decision board populated",
        dom.indexOf("FEASIBILITY") !== -1 &&
          dom.indexOf("WORKLOAD CLASS") !== -1,
        "decision cards missing"
      );

      check(
        "configuration strip reflects the engine run",
        dom.indexOf("Global G-EDF") !== -1,
        "scheduler config missing"
      );

      check(
        "simulator mode badge reflects the run",
        /simulator-mode[^>]*>PHASE17</.test(
          dom
        ),
        "simulator badge missing"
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