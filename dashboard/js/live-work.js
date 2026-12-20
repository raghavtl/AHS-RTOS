/* Local gateway worker controls. Text from the service is displayed as data. */
(function () {
  "use strict";

  const get = id => document.getElementById("operator-" + id);
  if (!get("panel")) return;
  let poll;
  let commandId;
  let pendingRun;
  const labels = {
    fcfs: "FCFS", sjf: "SJF", priority: "Priority", rr: "Round Robin", rr4: "Round Robin (Q=4)",
    dqrr: "Dynamic Quantum Round Robin", rm: "Rate Monotonic", edf: "EDF", gedf: "G-EDF",
    adaptive: "Adaptive", hybrid: "Hybrid", "balanced-hybrid": "Hybrid (Balanced)", lowestid: "Lowest task ID"
  };

  function text(tag, value) {
    const node = document.createElement(tag);
    node.textContent = value;
    return node;
  }

  async function call(action, body = {}) {
    const reply = await fetch("/capture/operator/" + action, {
      method: "POST",
      headers: {"Content-Type": "application/json", "Authorization": "Bearer " + get("key").value},
      body: JSON.stringify(body)
    });
    if (reply.status === 404) throw Error("Open the local gateway with --worker-control.");
    const data = await reply.json();
    if (!reply.ok) throw Error(data.error || "Worker operation failed.");
    return data;
  }

  function table(columns, rows) {
    const wrapper = document.createElement("div");
    wrapper.className = "table-wrap";
    const node = document.createElement("table");
    node.className = "data-table";
    const heading = node.createTHead().insertRow();
    columns.forEach(name => heading.append(text("th", name)));
    const body = node.createTBody();
    rows.forEach(row => {
      const line = body.insertRow();
      row.forEach(value => line.append(text("td", value ?? "N/A")));
    });
    wrapper.append(node);
    return wrapper;
  }

  const ms = value => Number.isFinite(value) ? (value / 1e6).toFixed(3) : "N/A";

  function showTimeline(output, run) {
    const elapsed = run.metrics?.elapsed_ns;
    if (!elapsed || !run.worker_pids?.length) return;
    output.append(text("h3", "Measured worker timeline"));
    run.worker_pids.forEach((pid, worker) => {
      const lane = document.createElement("div");
      lane.className = "operator-lane";
      const track = document.createElement("div");
      track.className = "operator-track";
      run.jobs.forEach(job => (job.samples || []).filter(sample => sample.worker_pid === pid)
        .forEach(sample => {
          const span = document.createElement("span");
          span.title = "Job " + job.id + " · " + job.operation + " · " +
            ms(sample.completion_ns - sample.start_ns) + " ms";
          span.style.left = Math.max(0, 100 * (sample.start_ns - run.started_ns) / elapsed) + "%";
          span.style.width = Math.max(0, 100 * (sample.completion_ns - sample.start_ns) / elapsed) + "%";
          track.append(span);
        }));
      lane.append(text("strong", "Worker " + worker + " · PID " + pid), track);
      output.append(lane);
    });
  }

  function showRun(run) {
    if (!run.id) return;
    get("message").textContent = run.id + " · " + run.state + (run.error ? " · " + run.error : "");
    const output = get("output");
    output.replaceChildren(text("h3", "Measured application execution"));
    const mode = run.config.mode === "standard" ? "Standard Linux" : "AHS-RTOS cooperative workers";
    output.append(text("p", mode + " · " + (labels[run.selected_policy] || run.selected_policy || "Policy pending") +
      (run.topology ? " · " + run.topology : "")));
    if (run.jobs.length) {
      output.append(table(["Job", "Application", "Status", "Worker", "PID", "Checkpoints", "CPU (ms)", "Peak RSS (KiB)", "Deadline"],
        run.jobs.map(job => [job.id, job.operation, job.status, job.worker, job.worker_pid,
          job.step + " / " + job.steps, ms(job.cpu_ns), job.samples?.length
            ? Math.max(...job.samples.map(sample => sample.worker_peak_rss_kib)) : null,
          job.deadline_met === true ? "Met" : job.deadline_met === false ? "Missed" : "N/A"])));
    }
    if (run.metrics) {
      const m = run.metrics;
      output.append(table(["Elapsed (ms)", "Mean turnaround (ms)", "Mean ready wait (ms)", "Mean response (ms)",
        "Policy API (ms)", "Migrations", "Steals", "Preemptions"], [[ms(m.elapsed_ns),
        ms(m.mean_turnaround_ns), ms(m.mean_ready_wait_ns), ms(m.mean_response_ns), ms(m.dispatch_api_ns),
        m.migrations, m.steals, m.preemptions]]));
      if (run.replay) output.append(text("p", "Repeated workload output " +
        (run.replay.same_output ? "matched." : "differed.")));
      showTimeline(output, run);
      if (run.observed_workload) {
        if (run.observed_classification) output.append(text("p", "Observed workload classification · " +
          run.observed_classification.compute_mix));
        const importButton = text("button", "Import measured work for simulation");
        importButton.className = "btn-secondary";
        importButton.type = "button";
        importButton.addEventListener("click", () => {
          try { window.AhsMain.loadMeasuredWorkload(run.observed_workload, run.id); }
          catch (error) { statusError(error); }
        });
        output.append(importButton);
      }
      if (run.observed_conversion_error) output.append(text("p", run.observed_conversion_error));
    }
    if (run.events.length) {
      output.append(text("h3", "Worker event log"));
      output.append(table(["Elapsed (ms)", "Event", "Job", "Worker", "From worker", "Quantum (ticks)"],
        run.events.slice(-50).map(event => [ms(event.time_ns - run.started_ns), event.type, event.job,
          event.worker, event.source_worker, event.quantum])));
    }
    if (run.comparison) {
      const comparison = run.comparison;
      output.append(text("h3", "Predicted scheduler comparison"));
      output.append(text("p", "Workload classification " + comparison.classification.compute_mix +
        " · Recommended policy " + (labels[comparison.recommended] || "None")));
      output.append(text("p", "Rank order · " + comparison.criteria.join(" · ")));
      output.append(table(["Policy", "Eligible", "Calculated rank", "Decision"],
        Object.entries(comparison.policies).map(([name, row]) => [
          labels[name] || name, row.eligible ? "Yes" : "No", row.key?.join(", "), row.reason
        ])));
    }
  }

  async function history(restoreComparison = false) {
    const {runs} = await call("list");
    const selection = get("history");
    const previous = selection.value;
    selection.replaceChildren(...runs.map(run => new Option(
      run.id + " · " + run.mode + " · " + run.state, run.id)));
    if (runs.some(run => run.id === previous)) selection.value = previous;
    if (restoreComparison) {
      for (const [mode, field] of [["standard", "baseline"], ["live", "live-id"]]) {
        const saved = runs.find(run => run.mode === mode && run.state === "completed");
        if (saved && !get(field).value) get(field).value = saved.id;
      }
    }
  }

  async function update(initialRun) {
    clearTimeout(poll);
    let run = initialRun || await call("status");
    // A new operator action can replace the gateway's current status. Finish
    // tracking the exact run started by this dashboard using its saved result.
    if (pendingRun && run.id !== pendingRun.id) {
      run = await call("result", {id: pendingRun.id});
    }
    const busy = ["calibrating", "running"].includes(run.state);
    get("start").disabled = get("replay").disabled = busy || Boolean(pendingRun);
    get("cancel").disabled = !busy;
    if (run.id && !busy) {
      const result = await call("result", {id: run.id});
      if (result.id === pendingRun?.id) {
        const {mode} = pendingRun;
        pendingRun = undefined;
        if (result.state === "completed" && result.config.mode === mode) {
          get(mode === "standard" ? "baseline" : "live-id").value = result.id;
        }
      }
      get("start").disabled = get("replay").disabled = false;
      showRun(result);
      await history();
    } else {
      showRun(run);
    }
    if (busy) poll = setTimeout(() => update().catch(statusError), 650);
  }

  async function follow(action, body) {
    get("start").disabled = get("replay").disabled = true;
    let run;
    try {
      run = await call(action, body);
    } catch (error) {
      get("start").disabled = get("replay").disabled = false;
      throw error;
    }
    pendingRun = {id: run.id, mode: run.config.mode};
    await update(run);
  }

  function statusError(error) {
    get("message").textContent = error.message;
  }

  function bind(id, action) {
    get(id).addEventListener("click", () => action().catch(statusError));
  }

  bind("connect", async () => {
    const data = await call("options");
    get("controls").hidden = false;
    get("message").textContent = "Local operator connected.";
    get("policy").replaceChildren(new Option("Auto", "auto"),
      ...data.policies.map(policy => new Option(labels[policy] || policy, policy)));
    get("program").replaceChildren(...data.commands.map(command => new Option(command)));
    get("profile").replaceChildren(...data.profiles.map(profile => new Option(profile)));
    if (!get("jobs").value) get("jobs").value = JSON.stringify(data.jobs, null, 2);
    get("operations").textContent = "Available applications · " + data.operations.join(", ");
    await history(true);
    await update();
  });

  function rememberCommand(data) {
    commandId = data.command;
    get("terminate").disabled = false;
    get("message").textContent = "Local command submitted. Check the capture job table.";
  }

  bind("launch", async () => rememberCommand(await call("launch", {
    program: get("program").value, file: get("file").value
  })));
  bind("run-profile", async () => rememberCommand(await call("launch-profile", {profile: get("profile").value})));
  bind("run-registration", async () => {
    const selected = document.getElementById("capture-app-list").value;
    if (!selected) throw Error("Select a registered application first.");
    rememberCommand(await call("launch", {application: selected}));
  });
  bind("terminate", async () => {
    await call("terminate", {command: commandId});
    get("terminate").disabled = true;
    get("message").textContent = "Cancellation requested.";
  });
  const updateDeadlineFilter = () => {
    get("required").disabled = get("mode").value === "standard";
  };
  get("mode").addEventListener("change", updateDeadlineFilter);
  updateDeadlineFilter();
  bind("start", async () => {
    await follow("start", {
      mode: get("mode").value, scheduler: get("policy").value, workers: +get("workers").value,
      quantum: +get("quantum").value, balance: get("balance").value,
      require_deadlines: get("mode").value === "live" && get("required").value === "true",
      jobs: JSON.parse(get("jobs").value)
    });
  });
  bind("cancel", async () => {
    await call("cancel");
    get("message").textContent = "Worker cancellation requested.";
  });
  bind("load", async () => showRun(await call("result", {id: get("history").value})));
  bind("replay", () => follow("replay", {id: get("history").value}));
  bind("compare", async () => {
    const baseline = get("baseline").value.trim();
    const live = get("live-id").value.trim();
    for (const [name, id] of [["Standard Linux", baseline], ["Cooperative", live]]) {
      if (!id) throw Error(`Complete a ${name} run or enter its saved run ID.`);
      if (!/^[0-9a-f]{24}$/.test(id)) throw Error(`Enter a valid ${name} run ID (24 hexadecimal characters).`);
    }
    const result = await call("compare", {baseline, live});
    get("message").textContent = "Compared " + result.standard_id + " and " + result.live_id + ".";
    const output = get("output");
    output.replaceChildren(text("h3", "Measured performance for matched workloads"));
    output.append(text("p", "Application outputs " + (result.same_output ? "matched." : "differed.")));
    output.append(text("p", "Elapsed reduction for these runs · " + result.elapsed_reduction_percent.toFixed(2) + "%"));
    output.append(table(["Mode", "Elapsed (ms)", "CPU service (ms)", "Deadlines met", "Assessed"],
      [["Standard Linux", result.standard], ["Cooperative", result.live]]
        .map(([name, m]) => [name, ms(m.elapsed_ns), ms(m.cpu_ns), m.deadline_met, m.deadline_assessed])));
    const max = Math.max(result.standard.elapsed_ns, result.live.elapsed_ns);
    for (const [name, metrics] of [["Standard Linux", result.standard], ["Cooperative", result.live]]) {
      const row = text("p", name + " · " + ms(metrics.elapsed_ns) + " ms ");
      const meter = document.createElement("meter");
      meter.className = "operator-measure";
      meter.max = max;
      meter.value = metrics.elapsed_ns;
      meter.setAttribute("aria-label", name + " elapsed time");
      row.append(meter);
      output.append(row);
    }
  });
})();
