/*
 * AHS-RTOS Phase 24 — Reproducibility Dashboard Helpers
 *
 * Provides rendering for software version, experiment manifests,
 * validation reports and replay results. All data comes from
 * the authoritative API (GET /version, /experiments, /experiments/{id}/manifest, etc.).
 * No scheduling or validation logic is duplicated here.
 */

(function (global) {
  "use strict";

  function el(tag, cls, text) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined && text !== null) e.textContent = text;
    return e;
  }

  function renderVersion(info) {
    var wrap = el("div", "repro-version");
    if (!info || typeof info !== "object") {
      wrap.appendChild(el("div", "empty-note", "NO VERSION INFO"));
      return wrap;
    }
    var fields = [
      ["ProjectVersion", info.projectVersion],
      ["GitCommit", info.gitCommit],
      ["SourceFingerprint", info.sourceFingerprint],
      ["BuildTimestamp", info.buildTimestamp],
      ["BuildType", info.buildType],
      ["Compiler", info.compiler],
      ["CppStandard", info.cppStandard],
      ["OS", info.os],
      ["SchemaVersion", info.schemaVersion],
      ["ApiVersion", info.apiVersion]
    ];
    fields.forEach(function (kv) {
      var row = el("div", "repro-row");
      row.appendChild(el("span", "repro-label", kv[0]));
      row.appendChild(el("span", "repro-value", String(kv[1] !== undefined ? kv[1] : "unknown")));
      wrap.appendChild(row);
    });
    return wrap;
  }

  function renderExperimentList(list, selected, onSelect) {
    var wrap = el("div", "repro-experiment-list");
    if (!list || !Array.isArray(list.experiments) || list.experiments.length === 0) {
      wrap.appendChild(el("div", "empty-note", "NO STORED EXPERIMENTS"));
      return wrap;
    }
    var title = el("div", "repro-title", "STORED EXPERIMENTS (" + list.count + ")");
    wrap.appendChild(title);
    var ul = el("ul", "repro-list");
    ul.style.maxHeight = "18rem";
    ul.style.overflowY = "auto";
    list.experiments.slice().sort(function (left, right) {
      return right.localeCompare(left, undefined, {numeric: true});
    }).forEach(function (id) {
      var li = el("li", "repro-list-item");
      var button = el("button", id === selected ? "btn-primary" : "btn-secondary", id);
      button.type = "button";
      button.setAttribute("aria-pressed", String(id === selected));
      if (onSelect) button.addEventListener("click", function () { onSelect(id); });
      li.appendChild(button);
      ul.appendChild(li);
    });
    wrap.appendChild(ul);
    return wrap;
  }

  function renderManifest(manifest) {
    var wrap = el("div", "repro-manifest");
    if (!manifest || typeof manifest !== "object") {
      wrap.appendChild(el("div", "empty-note", "NO MANIFEST"));
      return wrap;
    }
    var fields = [
      ["ExperimentId", manifest.experimentId],
      ["ConfigHash", manifest.configHash],
      ["WorkloadHash", manifest.workloadHash],
      ["ResultHash", manifest.resultHash],
      ["Scheduler", manifest.scheduler],
      ["CoreCount", manifest.coreCount],
      ["TotalTime", manifest.totalTime],
      ["Validated", manifest.validated ? "YES" : "NO"]
    ];
    fields.forEach(function (kv) {
      var row = el("div", "repro-row");
      row.appendChild(el("span", "repro-label", kv[0]));
      row.appendChild(el("span", "repro-value", String(kv[1] !== undefined ? kv[1] : "N/A")));
      wrap.appendChild(row);
    });
    if (manifest.software) {
      var swTitle = el("div", "repro-subtitle", "Software Identity");
      wrap.appendChild(swTitle);
      var swFields = [
        ["ProjectVersion", manifest.software.projectVersion],
        ["GitCommit", manifest.software.gitCommit],
        ["Compiler", manifest.software.compiler]
      ];
      swFields.forEach(function (kv) {
        var row = el("div", "repro-row");
        row.appendChild(el("span", "repro-label", kv[0]));
        row.appendChild(el("span", "repro-value", String(kv[1] !== undefined ? kv[1] : "unknown")));
        wrap.appendChild(row);
      });
    }
    if (Array.isArray(manifest.validationErrors) && manifest.validationErrors.length > 0) {
      var errTitle = el("div", "repro-subtitle", "Validation Errors");
      wrap.appendChild(errTitle);
      manifest.validationErrors.forEach(function (e) {
        wrap.appendChild(el("div", "repro-error", e));
      });
    }
    return wrap;
  }

  function renderReplay(replay) {
    var wrap = el("div", "repro-replay");
    if (!replay || typeof replay !== "object") {
      wrap.appendChild(el("div", "empty-note", "NO REPLAY RESULT"));
      return wrap;
    }
    var status = el("div", "repro-replay-status " + (replay.identical ? "pass" : "fail"),
      "Identical: " + (replay.identical ? "YES" : "NO") + " | Success: " + (replay.success ? "YES" : "NO") +
      " | Ordered trace: " + (replay.orderedTraceVerified === true ? "VERIFIED" : "NOT VERIFIED"));
    wrap.appendChild(status);
    if (replay.diff) wrap.appendChild(el("div", "repro-diff", replay.diff));
    if (replay.error) wrap.appendChild(el("div", "repro-error", replay.error));
    return wrap;
  }

  function renderValidation(report) {
    var wrap = el("div", "repro-validation");
    if (!report || typeof report !== "object") {
      wrap.appendChild(el("div", "empty-note", "NO VALIDATION REPORT"));
      return wrap;
    }
    var status = el("div", "repro-validation-status " + (report.valid ? "pass" : "fail"),
      report.valid ? "VALIDATION PASS" : "VALIDATION FAIL");
    wrap.appendChild(status);
    if (Array.isArray(report.errors) && report.errors.length > 0) {
      report.errors.forEach(function (e) { wrap.appendChild(el("div", "repro-error", e)); });
    }
    return wrap;
  }

  global.AhsRepro = {
    renderVersion: renderVersion,
    renderExperimentList: renderExperimentList,
    renderManifest: renderManifest,
    renderReplay: renderReplay,
    renderValidation: renderValidation
  };

})(window);
