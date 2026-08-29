/*
 * AHS-RTOS Phase 23 — Benchmark Center Client Logic
 *
 * Responsibilities:
 *   - Normalize benchmark API JSON into display models.
 *   - Render benchmark panels (config, raw metrics, comparison, validation).
 *   - Drive benchmark lifecycle via AhsApi (POST /benchmarks, replay, etc.).
 *
 * Non-responsibilities:
 *   - No engine, scheduler, workload generation, scoring duplication.
 *   - All numbers originate from the authoritative benchmark API (which
 *     itself delegates to the real C++ BenchmarkRunner + engine).
 */

(function (global) {
  "use strict";

  var NA = "N/A";

  function isObject(v) { return v && typeof v === "object" && !Array.isArray(v); }
  function safeObject(v) { return isObject(v) ? v : {}; }
  function str(obj) {
    var path = Array.prototype.slice.call(arguments, 1);
    var cur = obj;
    for (var i=0;i<path.length;i++) { if (!isObject(cur)) return null; cur = cur[path[i]]; }
    return (typeof cur === "string" && cur.length>0) ? cur : null;
  }
  function num(obj) {
    var path = Array.prototype.slice.call(arguments, 1);
    var cur = obj;
    for (var i=0;i<path.length;i++) { if (!isObject(cur)) return null; cur = cur[path[i]]; }
    return (typeof cur === "number" && isFinite(cur)) ? cur : null;
  }
  function bool(obj) {
    var path = Array.prototype.slice.call(arguments, 1);
    var cur = obj;
    for (var i=0;i<path.length;i++) { if (!isObject(cur)) return null; cur = cur[path[i]]; }
    return (typeof cur === "boolean") ? cur : null;
  }
  function arr(obj) {
    var path = Array.prototype.slice.call(arguments, 1);
    var cur = obj;
    for (var i=0;i<path.length;i++) { if (!isObject(cur)) return []; cur = cur[path[i]]; }
    return Array.isArray(cur) ? cur : [];
  }

  function formatNumber(value, digits) {
    if (value === null || value === undefined || !isFinite(value)) return NA;
    if (digits === undefined || digits === null) digits = 2;
    return String(Number(value.toFixed(digits)));
  }

  // ------------------------------------------------------------------
  // Model normalization
  // ------------------------------------------------------------------
  function normalizeBenchmark(raw) {
    raw = safeObject(raw);
    var config = safeObject(raw.config);
    var summary = safeObject(raw.summary);
    var comparison = arr(raw, "comparison");
    var runs = arr(raw, "runs");
    return {
      benchmarkId: str(raw, "benchmark_id") || NA,
      generatedAt: str(raw, "generated_at") || NA,
      softwareVersion: str(raw, "software_version") || NA,
      toolVersion: str(raw, "tool_version") || NA,
      config: {
        profiles: arr(config, "profiles"),
        schedulers: arr(config, "schedulers"),
        cores: arr(config, "cores"),
        seeds: arr(config, "seeds"),
        taskCount: num(config, "task_count"),
        repetitions: num(config, "repetitions"),
        totalRuns: num(config, "total_runs"),
        utilizationTarget: num(config, "utilization_target"),
        canonical: str(config, "canonical") || NA
      },
      summary: {
        totalRuns: num(summary, "total_runs"),
        validRuns: num(summary, "valid_runs"),
        failedRuns: num(summary, "failed_runs")
      },
      comparison: comparison.map(function (row) {
        row = safeObject(row);
        return {
          scheduler: str(row, "scheduler") || NA,
          display: str(row, "display") || str(row, "scheduler") || NA,
          runs: num(row, "runs"),
          meanTotalTime: num(row, "mean_total_time"),
          meanMissed: num(row, "mean_missed"),
          meanUtilization: num(row, "mean_utilization"),
          meanMigrations: num(row, "mean_migrations"),
          score: num(row, "score"),
          suitability: str(row, "suitability") || NA
        };
      }),
      runs: runs.map(function (r) {
        r = safeObject(r);
        var m = safeObject(r.metrics);
        return {
          workloadId: str(r, "workload_id"),
          workloadHash: str(r, "workload_hash"),
          profile: str(r, "profile"),
          scheduler: str(r, "scheduler"),
          schedulerDisplay: str(r, "scheduler_display"),
          cores: num(r, "cores"),
          seed: num(r, "seed"),
          repetition: num(r, "repetition"),
          valid: bool(r, "valid"),
          stale: bool(r, "stale"),
          issues: arr(r, "issues"),
          metrics: {
            totalTime: num(m, "total_time"),
            busyTime: num(m, "busy_time"),
            idleTime: num(m, "idle_time"),
            capacityUtilization: num(m, "capacity_utilization"),
            allCompleted: bool(m, "all_completed"),
            completedCount: num(m, "completed_count"),
            missedDeadlines: num(m, "missed_deadlines"),
            metCount: num(m, "met_count"),
            contextSwitches: num(m, "context_switches"),
            preemptions: num(m, "preemptions"),
            migrations: num(m, "migrations"),
            steals: num(m, "steals"),
            queueMode: str(m, "queue_mode"),
            maxReady: num(m, "max_ready"),
            successfulEnqueues: num(m, "successful_enqueues"),
            cpuDemand: num(m, "cpu_demand"),
            ioDemand: num(m, "io_demand"),
            edfStatus: str(m, "edf_status"),
            rmStatus: str(m, "rm_status"),
            gedfStatus: str(m, "gedf_status"),
            feasibility: str(m, "feasibility"),
            derivedThroughput: num(m, "derived_throughput_DERIVED"),
            derivedSuccessRate: num(m, "derived_success_rate_DERIVED")
          },
          configHash: str(r, "config_hash"),
          timestamp: str(r, "timestamp")
        };
      }),
      persisted: bool(raw, "persisted"),
      persistencePath: str(raw, "persistence_path"),
      // Validation issues (if dataset had issues)
      validationIssues: arr(raw, "validation_issues")
    };
  }

  function normalizeProfiles(raw) {
    raw = safeObject(raw);
    var profiles = arr(raw, "profiles");
    return profiles.map(function (p) {
      p = safeObject(p);
      return {
        id: str(p, "id") || NA,
        display: str(p, "display") || NA,
        description: str(p, "description") || NA,
        kind: str(p, "kind") || NA
      };
    });
  }

  function normalizeBenchmarkList(raw) {
    raw = safeObject(raw);
    var list = arr(raw, "benchmarks");
    var count = num(raw, "count");
    return { benchmarks: list, count: count };
  }

  function normalizeReplay(raw) {
    raw = safeObject(raw);
    return {
      benchmarkId: str(raw, "benchmark_id") || NA,
      profile: str(raw, "profile") || NA,
      scheduler: str(raw, "scheduler") || NA,
      cores: num(raw, "cores"),
      seed: num(raw, "seed"),
      workloadIdentical: str(raw, "workload_identical") || NA,
      engineDeterministic: str(raw, "engine_deterministic") || NA,
      overall: str(raw, "overall") || NA,
      passed: bool(raw, "passed"),
      details: str(raw, "details") || NA,
      workloadHash1: str(raw, "workload_hash_1") || NA,
      workloadHash2: str(raw, "workload_hash_2") || NA
    };
  }

  // ------------------------------------------------------------------
  // Render helpers
  // ------------------------------------------------------------------
  function el(tag, cls, text) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined && text !== null) e.textContent = text;
    return e;
  }

  function renderProfiles(profiles) {
    var container = el("div", "benchmark-profiles");
    if (!profiles || profiles.length === 0) {
      container.appendChild(el("div", "empty-note", "NO PROFILES"));
      return container;
    }
    profiles.forEach(function (p) {
      var card = el("div", "profile-card");
      var title = el("div", "profile-title", p.id + " — " + p.display);
      var desc = el("div", "profile-desc", p.description);
      var kind = el("div", "profile-kind", "kind: " + p.kind);
      card.appendChild(title);
      card.appendChild(desc);
      card.appendChild(kind);
      container.appendChild(card);
    });
    return container;
  }

  function renderConfigSummary(model) {
    var wrap = el("div", "benchmark-config-summary");
    if (!model || !model.config) {
      wrap.appendChild(el("div", "empty-note", "NO BENCHMARK CONFIG"));
      return wrap;
    }
    var cfg = model.config;
    var items = [
      ["Profiles", (cfg.profiles || []).join(", ") || NA],
      ["Schedulers", (cfg.schedulers || []).join(", ") || NA],
      ["Cores", (cfg.cores || []).join(", ") || NA],
      ["Seeds", (cfg.seeds || []).join(", ") || NA],
      ["Tasks", cfg.taskCount !== null ? String(cfg.taskCount) : NA],
      ["Repetitions", cfg.repetitions !== null ? String(cfg.repetitions) : NA],
      ["Canonical", cfg.canonical || NA]
    ];
    items.forEach(function (kv) {
      var row = el("div", "benchmark-config-row");
      row.appendChild(el("span", "benchmark-config-label", kv[0]));
      row.appendChild(el("span", "benchmark-config-value", kv[1]));
      wrap.appendChild(row);
    });
    return wrap;
  }

  function renderRawMetrics(model) {
    var wrap = el("div", "benchmark-raw-metrics");
    if (!model || !model.runs || model.runs.length === 0) {
      wrap.appendChild(el("div", "empty-note", "NO RAW METRICS"));
      return wrap;
    }
    var table = el("table", "benchmark-table");
    var thead = el("thead");
    var hrow = el("tr");
    ["Workload", "Scheduler", "Cores", "Seed", "Time", "Busy", "Util", "Miss", "Migr", "Steal", "Valid"].forEach(function (h) {
      hrow.appendChild(el("th", null, h));
    });
    thead.appendChild(hrow);
    table.appendChild(thead);
    var tbody = el("tbody");
    model.runs.forEach(function (r) {
      var tr = el("tr");
      tr.appendChild(el("td", null, r.profile + " / " + r.workloadId));
      tr.appendChild(el("td", null, r.schedulerDisplay || r.scheduler));
      tr.appendChild(el("td", null, r.cores !== null ? String(r.cores) : NA));
      tr.appendChild(el("td", null, r.seed !== null ? String(r.seed) : NA));
      var m = r.metrics;
      tr.appendChild(el("td", null, m.totalTime !== null ? String(m.totalTime) : NA));
      tr.appendChild(el("td", null, m.busyTime !== null ? String(m.busyTime) : NA));
      tr.appendChild(el("td", null, m.capacityUtilization !== null ? formatNumber(m.capacityUtilization*100,1)+"%" : NA));
      tr.appendChild(el("td", null, m.missedDeadlines !== null ? String(m.missedDeadlines) : NA));
      tr.appendChild(el("td", null, m.migrations !== null ? String(m.migrations) : NA));
      tr.appendChild(el("td", null, m.steals !== null ? String(m.steals) : NA));
      tr.appendChild(el("td", null, r.valid ? "YES" : "NO"));
      tbody.appendChild(tr);
    });
    table.appendChild(tbody);
    wrap.appendChild(table);
    return wrap;
  }

  function renderComparison(model) {
    var wrap = el("div", "benchmark-comparison");
    if (!model || !model.comparison || model.comparison.length === 0) {
      wrap.appendChild(el("div", "empty-note", "NO COMPARISON"));
      return wrap;
    }
    var table = el("table", "benchmark-table");
    var thead = el("thead");
    var hrow = el("tr");
    ["Scheduler", "Runs", "Mean Time", "Mean Miss", "Util", "Migr", "Score", "Suitability"].forEach(function (h) {
      hrow.appendChild(el("th", null, h));
    });
    thead.appendChild(hrow);
    table.appendChild(thead);
    var tbody = el("tbody");
    model.comparison.forEach(function (row) {
      var tr = el("tr");
      tr.appendChild(el("td", null, row.display || row.scheduler));
      tr.appendChild(el("td", null, row.runs !== null ? String(row.runs) : NA));
      tr.appendChild(el("td", null, row.meanTotalTime !== null ? formatNumber(row.meanTotalTime,1) : NA));
      tr.appendChild(el("td", null, row.meanMissed !== null ? formatNumber(row.meanMissed,1) : NA));
      tr.appendChild(el("td", null, row.meanUtilization !== null ? formatNumber(row.meanUtilization*100,1)+"%" : NA));
      tr.appendChild(el("td", null, row.meanMigrations !== null ? formatNumber(row.meanMigrations,1) : NA));
      tr.appendChild(el("td", null, row.score !== null ? formatNumber(row.score,1) : NA));
      var suitCell = el("td", null, row.suitability);
      if (row.suitability === "BEST") suitCell.className = "suitability-best";
      else if (row.suitability === "SUITABLE") suitCell.className = "suitability-suitable";
      else if (row.suitability === "UNSUITABLE") suitCell.className = "suitability-unsuitable";
      tr.appendChild(suitCell);
      tbody.appendChild(tr);
    });
    table.appendChild(tbody);
    wrap.appendChild(table);
    // note about scoring
    var note = el("div", "benchmark-note", "Suitability is a deterministic workload-specific comparison (0-100, lower raw score better). Derived from authoritative engine results only.");
    wrap.appendChild(note);
    return wrap;
  }

  function renderValidation(model) {
    var wrap = el("div", "benchmark-validation");
    if (!model) { wrap.appendChild(el("div", "empty-note", "NO VALIDATION DATA")); return wrap; }
    var summary = model.summary;
    var issues = model.validationIssues || [];
    var status = el("div", "benchmark-validation-status");
    if (summary.validRuns === summary.totalRuns) {
      status.textContent = "VALIDATION: PASS — " + summary.validRuns + "/" + summary.totalRuns + " valid, no stale results";
      status.className = "benchmark-validation-status pass";
    } else {
      status.textContent = "VALIDATION: FAIL — " + summary.validRuns + "/" + summary.totalRuns + " valid";
      status.className = "benchmark-validation-status fail";
      if (issues.length > 0) {
        var list = el("ul", "benchmark-issues");
        issues.forEach(function (iss) { list.appendChild(el("li", null, iss)); });
        status.appendChild(list);
      }
    }
    wrap.appendChild(status);
    // Per-run issue detail
    var failed = (model.runs || []).filter(function (r) { return !r.valid; });
    if (failed.length > 0) {
      var detail = el("div", "benchmark-failed-runs");
      detail.appendChild(el("strong", null, "Failed runs:"));
      failed.forEach(function (r) {
        var line = el("div", "benchmark-failed-line", r.profile + " " + r.scheduler + " c" + r.cores + " s" + r.seed + ": " + (r.issues||[]).join("; "));
        detail.appendChild(line);
      });
      wrap.appendChild(detail);
    } else {
      wrap.appendChild(el("div", "benchmark-validation-detail", "All runs validated: per-core busy/idle == total_time, capacity_utilization in [0,1], queue stats non-negative, no duplicate keys."));
    }
    return wrap;
  }

  function renderReproducibility(report) {
    var wrap = el("div", "benchmark-reproducibility");
    if (!report) { wrap.appendChild(el("div", "empty-note", "NO REPRODUCIBILITY DATA")); return wrap; }
    var overall = el("div", "reproducibility-overall", "OVERALL: " + report.overall);
    overall.className += report.passed ? " pass" : " fail";
    wrap.appendChild(overall);
    var rows = [
      ["Workload identical", report.workloadIdentical],
      ["Engine deterministic", report.engineDeterministic],
      ["Profile", report.profile],
      ["Scheduler", report.scheduler],
      ["Cores", report.cores !== null ? String(report.cores) : NA],
      ["Seed", report.seed !== null ? String(report.seed) : NA],
      ["Details", report.details]
    ];
    rows.forEach(function (kv) {
      var row = el("div", "reproducibility-row");
      row.appendChild(el("span", "repro-label", kv[0]));
      row.appendChild(el("span", "repro-value", kv[1]));
      wrap.appendChild(row);
    });
    return wrap;
  }

  function renderHistory(listModel) {
    var wrap = el("div", "benchmark-history");
    if (!listModel || !listModel.benchmarks || listModel.benchmarks.length === 0) {
      wrap.appendChild(el("div", "empty-note", "NO STORED BENCHMARKS"));
      return wrap;
    }
    var title = el("div", "benchmark-history-title", "STORED BENCHMARKS (" + listModel.count + ")");
    wrap.appendChild(title);
    var ul = el("ul", "benchmark-history-list");
    listModel.benchmarks.forEach(function (id) {
      var li = el("li", null, id);
      ul.appendChild(li);
    });
    wrap.appendChild(ul);
    return wrap;
  }

  function renderExportLinks(model) {
    var wrap = el("div", "benchmark-exports");
    if (!model || !model.benchmarkId || model.benchmarkId === NA) {
      wrap.appendChild(el("div", "empty-note", "NO EXPORT DATA"));
      return wrap;
    }
    var base = "/benchmarks/" + model.benchmarkId;
    var links = [
      ["Manifest", base],
      ["Summary", base + "/summary"],
      ["Raw", base + "/raw"],
      ["CSV", base + "/csv"]
    ];
    var title = el("div", "benchmark-exports-title", "PERSISTED ARTIFACTS — " + model.persistencePath);
    wrap.appendChild(title);
    links.forEach(function (kv) {
      var row = el("div", "benchmark-export-row");
      var a = el("a", "benchmark-export-link", kv[0] + ": " + kv[1]);
      a.href = kv[1];
      a.target = "_blank";
      row.appendChild(a);
      wrap.appendChild(row);
    });
    return wrap;
  }

  // ------------------------------------------------------------------
  // Public namespace
  // ------------------------------------------------------------------
  global.AhsBenchmark = {
    NA: NA,
    normalizeBenchmark: normalizeBenchmark,
    normalizeProfiles: normalizeProfiles,
    normalizeBenchmarkList: normalizeBenchmarkList,
    normalizeReplay: normalizeReplay,
    renderProfiles: renderProfiles,
    renderConfigSummary: renderConfigSummary,
    renderRawMetrics: renderRawMetrics,
    renderComparison: renderComparison,
    renderValidation: renderValidation,
    renderReproducibility: renderReproducibility,
    renderHistory: renderHistory,
    renderExportLinks: renderExportLinks,
    formatNumber: formatNumber
  };

})(window);
