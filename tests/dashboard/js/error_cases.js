"use strict";
const cases = [
  ['{"workload":{}}', "missing_scheduler"],
  ['{"scheduler":"lol","workload":{}}', "invalid_scheduler"],
  ['{"scheduler":"fcfs","workload":{},"cores":0}', "core_count_too_small"],
  ['{"scheduler":"fcfs","workload":{},"cores":65}', "core_count_too_large"],
  ['{"scheduler":"fcfs"}', "missing_workload"],
  ['{"scheduler":"fcfs","workload":{},"bogus":1}', "unknown_field"],
  ['{bad', "malformed_json"]
];
(async () => {
  for (const [body, expected] of cases) {
    const r = await fetch("http://127.0.0.1:8899/experiments", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body
    });
    const j = await r.json();
    const code = j.error ? j.error.code : "(no error object)";
    const hit = code === expected ? "OK" : "MISMATCH";
    console.log("  " + expected + " -> HTTP " + r.status + " code=" + code + " " + hit);
  }
})();