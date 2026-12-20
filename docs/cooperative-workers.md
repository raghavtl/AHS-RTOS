# Real Linux workloads and cooperative workers

The [build and capture guide](ubuntu-capture.md) gives the Windows and Ubuntu build commands. Build this checkout before following this guide. The native Windows dashboard and terminal continue to provide the deterministic simulator. Ubuntu 24.04 on WSL 2 hosts the Linux capture and worker modes.

## Start the services

In PowerShell, open Ubuntu with `wsl -d Ubuntu`. Run the C++ API in one Ubuntu terminal.

```bash
export AHS_INSTALL="$HOME/.local/ahs-phase1"
mkdir -p "$HOME/ahs-worker-demo"
cd "$HOME/ahs-worker-demo"
"$AHS_INSTALL/AHS-RTOS-API" 8080
```

Start the opt-in loopback gateway in a second Ubuntu terminal.

```bash
export AHS_INSTALL="$HOME/.local/ahs-phase1"
export PYTHONPATH="$AHS_INSTALL/python"
export AHS_DATA="$HOME/ahs-worker-demo/capture"
python3 -m ahs_capture serve --engine-port 8080 --port 8081 \
  --data-dir "$AHS_DATA" --worker-control
```

In a third Ubuntu terminal, set up the command helper. The operator key is local to this gateway and changes each time it starts.

```bash
export PYTHONPATH="$HOME/.local/ahs-phase1/python"
export AHS_DATA="$HOME/ahs-worker-demo/capture"
capture() {
  local verb="$1"; shift
  python3 -m ahs_capture "$verb" --port 8081 --data-dir "$AHS_DATA" "$@"
}
capture operator-key
```

Open [the local dashboard](http://127.0.0.1:8081/). Under **Tasks → Linux Workload Capture**, expand **Linux application execution and worker experiments**, paste the operator key and click **Connect**. The operator routes require the key and the loopback gateway. Keep the key private.

## Standard Linux commands and capture

1. Start a normal capture and choose a predefined profile, or select an approved command such as `gzip` with the default `sample.csv`. Run it and inspect the capture job table.
2. For a registered dashboard command, register a local manifest with the full `/usr/bin` executable path. Supported examples are `/usr/bin/gzip` with arguments `["-c","sample.csv"]`, `/usr/bin/wc` with `["-c","sample.csv"]`, and `/usr/bin/sha256sum` or `/usr/bin/cat` with `["sample.csv"]`. Select the approved registration in the capture workspace, then click **Run selected registration**. The approved command reads only a named regular file inside `$AHS_DATA/operator-files`, with a 4 MiB input limit and a bounded process lifetime. One approved command can be cancelled from the panel. The terminal launcher remains available for other locally authorised programs and full argument arrays.
3. For manual terminal execution, the following use the existing registered process pipeline. Stop and convert the capture after the jobs complete.

```bash
capture run python_cpu
capture run io_task
capture run mixed
files=$(mktemp -d "$HOME/ahs-worker-demo/files.XXXXXX")
capture launch --name writer -- dd if=/dev/zero of="$files/sample.bin" bs=1M count=2 conv=fsync status=none
capture launch --name copier -- cp "$files/sample.bin" "$files/copy.bin"
capture launch --name gzip -- gzip -c "$files/copy.bin" > "$files/copy.bin.gz"
gzip -t "$files/copy.bin.gz"
capture status
```

Use `capture observe PID --seconds 3` for local read-only observation of a Linux process owned by the current account. The sampler checks kernel process identity and reports its CPU counter, sampled memory, state and available I/O counters. An independent observer has no reliable release, exit or completion record. Its observations are separate from convertible launcher results.

## Compare the same work in two execution modes

Enter the following applications in the worker panel or save the full request in Ubuntu as `$HOME/ahs-worker-demo/live.json`.

```json
{
  "mode": "live",
  "scheduler": "dqrr",
  "workers": 2,
  "quantum": 2,
  "balance": "both",
  "jobs": [
    {"operation": "compute", "steps": 11, "home_worker": 0},
    {"operation": "mixed", "steps": 4, "home_worker": 0},
    {"operation": "compress", "steps": 6, "home_worker": 0},
    {"operation": "hash", "steps": 6, "home_worker": 0}
  ]
}
```

The dashboard JSON field takes the `jobs` array. Set the mode, policy and worker count in the adjacent selectors. Supported operations are `compute`, `read`, `write`, `copy`, `parse`, `compress`, `hash` and `mixed`. Optional job fields include `priority`, `offset_ms`, `period_ms`, `deadline_ms`, `criticality` and `releases`.

Run the same job list once in **Standard Linux applications** and once in **AHS-RTOS cooperative workers**. Standard mode assigns each released application to an available worker and lets each job run through its checkpoints without application-level rescheduling. AHS-RTOS selects and reassigns application work at checkpoints. Linux schedules the worker processes in both cases. The result panels show actual worker PIDs, timeline, elapsed time, CPU service, ready wait, deadline adherence and dispatch overhead. **Compare measured runs** requires equal jobs and worker counts. Its elapsed percentage describes the two recorded runs. **Import measured work for simulation** stages the converted phases and actual release timestamps of the completed jobs in the existing task editor.

Use manual DQRR to inspect its dynamic slice, calculated by the existing engine from the lower median of estimated remaining CPU work in the eligible queue. Each worker can yield only at a checkpoint. Choose **Auto** to evaluate all supported C++ policies with the same calibrated workload before assigning any job. For a balancing fixture, choose **Hybrid (Balanced)**, three workers, and at least four simultaneous compute jobs with `home_worker: 0`. Use either **Migration** or **Stealing** so the corresponding transfers can be checked separately.

To start and inspect the worker run from the terminal:

```bash
cd "$HOME/ahs-worker-demo"
capture operator start --request live.json
capture operator status
capture operator list
capture operator result --id RUN_ID
capture operator replay --id RUN_ID
```

Use `capture operator cancel` to stop an active worker run. For a terminal comparison, pass a JSON request with the `baseline` standard-run ID and `live` cooperative-run ID to `capture operator compare --request comparison.json`.
Worker startup and calibration share the configured timeout. The measured execution has its own budget of the same duration, beginning at the release clock. Cancellation also applies during setup.

## Measurement and scheduling boundaries

- The deterministic engine remains the authority for comparison and policy decisions. Calibration runs measure real application stages, feed the existing capture conversion, and scale them to the requested work. Candidate timing and analytical results are predictions for that model. The cooperative dispatcher submits its actual ready snapshot to the C++ API at selection points.
- The predicted deadline filter is available for cooperative execution with either Auto or a manually selected policy. It admits a run only after a complete comparison predicts that the selected policy will meet every assessed deadline. Live deadline observations are recorded separately.
- The worker manager owns the queues and release clock. Separate Linux processes perform bounded application work. Per-worker transfers are recorded at actual queue moves, and preemption is recorded when a running application yields at a software checkpoint. A worker may exceed a predicted quantum before reaching its next checkpoint. The elapsed time includes coordination and is independent of the simulator clock.
- Worker records include real operation timestamps, process CPU service, available syscall I/O counters and the worker's observed peak resident memory. The conversion estimates I/O time only inside instrumented file stages. File activity counters from an opaque command do not identify blocking time. The live release monitor compares completion with the planned release plus its configured relative deadline, so it includes release jitter.
- The replay repeats saved inputs with the saved effective policy and verifies reproduced application outputs. OS timing, PIDs and queue event timing can vary. Live results and calibration do not establish WCET or kernel-level hard real-time guarantees.

The integration suite runs actual workers when `AHS_API_BINARY` points to the built API. The cross-platform [regression commands](ubuntu-capture.md#regression-commands) still verify deterministic parity.
