# AHS-RTOS Ubuntu and WSL 2 faculty demonstration

Use the same C++ source tree for the Windows simulator and the Ubuntu simulator, API, and AHS-CTL. The optional Ubuntu capture service measures registered applications and passes the resulting task definitions to the existing C++ API. Its dashboard is served on loopback.

For authenticated dashboard command execution, cooperative worker experiments and a matched comparison, see [Linux application execution and cooperative workers](cooperative-workers.md).

## 1. Build and install

The verification environment uses Ubuntu 24.04 LTS on WSL 2. From Windows PowerShell, run `wsl --list --verbose` to confirm the distribution is installed with version 2, then open it with `wsl -d Ubuntu`. If Ubuntu has yet to be installed, use `wsl --install -d Ubuntu` from an administrator PowerShell and initialise the Ubuntu account when prompted. Use the listed distribution name if it differs.

In Ubuntu, install the build and capture tools:

```bash
sudo apt update
sudo apt install git build-essential cmake ninja-build python3 strace
```

Change to the root of your AHS-RTOS checkout, where `CMakeLists.txt` is located. For a fresh checkout, run `git clone https://github.com/raghavtl/AHS-RTOS.git` and `cd AHS-RTOS`. Then run:

```bash
export AHS_SOURCE="$PWD"
export AHS_BUILD="$HOME/.cache/ahs-phase1-build"
export AHS_INSTALL="$HOME/.local/ahs-phase1"
cmake -S "$AHS_SOURCE" -B "$AHS_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build "$AHS_BUILD" --parallel 8
cmake --install "$AHS_BUILD" --prefix "$AHS_INSTALL"
```

Build outputs and capture data work best on the Ubuntu filesystem. From Windows PowerShell, `wsl --list --verbose` identifies the installed distribution and shows its WSL version. To build the same source on Windows, run the following from the checkout root with MinGW's compiler and `mingw32-make` available on `PATH`. If Make is installed separately, pass `-DCMAKE_MAKE_PROGRAM=<path-to-mingw32-make.exe>` to the configure command.

```powershell
$env:Path = 'C:\msys64\mingw64\bin;' + $env:Path
cmake -S . -B build/ahs-phase1-win-build -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/ahs-phase1-win-build --parallel 8
cmake --install build/ahs-phase1-win-build --prefix build/ahs-phase1-windows
```

## 2. Start the Ubuntu API and dashboard

In the first Ubuntu terminal, choose a working directory for the experiment records.

```bash
mkdir -p "$HOME/ahs-phase1-demo"
cd "$HOME/ahs-phase1-demo"
"$HOME/.local/ahs-phase1/AHS-RTOS-API" 8080
```

In the second Ubuntu terminal, run the capture gateway.

```bash
export PYTHONPATH="$HOME/.local/ahs-phase1/python"
python3 -m ahs_capture serve --engine-port 8080 --port 8081
```

Open [the Ubuntu capture dashboard](http://127.0.0.1:8081/) from Windows. In **Tasks → Workload input**, select **Linux Workload Capture**, then click **Start Capture**. The status must show `capturing` before the jobs launch. These processes remain local to the demonstration machine.

## 3. Launch registered application jobs

In a third Ubuntu terminal, run the following commands during the active capture.

```bash
export PYTHONPATH="$HOME/.local/ahs-phase1/python"
python3 -m ahs_capture run cpu
python3 -m ahs_capture run io --trace-io
python3 -m ahs_capture run mixed
python3 -m ahs_capture run soft
python3 -m ahs_capture run hard
python3 -m ahs_capture run periodic --releases 3
```

This produces eight observed jobs. **Run Demo Workloads** launches one job per profile concurrently and can be used during a separate capture. `--trace-io` is optional, requires `strace`, and records syscall times for the launched registered application. The terminal prints the saved trace path. Linux scheduling, disk behavior, and shell delays affect the measurements.

For kernel CPU residency evidence, install Ubuntu's `linux-tools-generic` and run `python3 -m ahs_capture run periodic --releases 3 --trace-cpu` during an active capture. If the `perf` launcher expects an Ubuntu kernel package matching the Microsoft WSL kernel name, set `AHS_CAPTURE_PERF` to the installed binary under `/usr/lib/linux-tools/<version>-generic/perf`. The runner measures only the launched worker. It saves nanosecond context-switch events and pairs observed switch-ins and switch-outs. Unmatched endpoints are counted. If perf is unavailable, denied, or reports event loss, the runner identifies the gap. Each capture needs separate invocations for syscall tracing and CPU residency. [Linux perf record manual](https://www.man7.org/linux/man-pages/man1/perf-record.1.html)

| Profile | Actual application work | Priority | Relative deadline | Period | Criticality |
|---|---|---:|---:|---:|---|
| `cpu` | 55 ms thread-CPU budget | 1 | Unspecified | Unspecified | Unspecified |
| `io` | Write and synchronize 48 × 64 KiB blocks, then read the file | 2 | Unspecified | Unspecified | Unspecified |
| `mixed` | 100 ms of CPU work on either side of an instrumented file operation | 3 | Unspecified | Unspecified | Unspecified |
| `periodic` | 12 ms thread-CPU budget per released job | 4 | 160 ms | 200 ms | Unspecified |
| `soft` | Compute and synchronized file I/O | 5 | 100 ms | 160 ms | Soft |
| `hard` | 8 ms CPU budget, explicit experimental hard deadline | 6 | 60 ms | 120 ms | Hard |

### Capture your own applications

Use the same Linux account, capture port, and state directory as the gateway. In **Tasks → Linux Workload Capture → Register and select a local application**, enter the executable, arguments as a JSON array, working directory, timing parameters and release count. **Download configuration** prepares a JSON file. Approve that file from the Ubuntu terminal using `register`. The gateway lists approved application names and timing metadata. Only the Ubuntu launcher can start a user-selected command. The executable, arguments and working directory stay in a private local registration file, and argument values are omitted from capture records.

For example, create this registration in the third Ubuntu terminal, or use the equivalent dashboard form:

```bash
export PYTHONPATH="$HOME/.local/ahs-phase1/python"
cat > primes.json <<'EOF'
{
  "id": "prime-count",
  "name": "Periodic prime count",
  "executable": "python3",
  "arguments": ["-c", "print(sum(1 for n in range(2,12000) if all(n%d for d in range(2,int(n**.5)+1))))"],
  "priority": 5,
  "deadline_ms": 200,
  "period_ms": 400,
  "criticality": "soft",
  "releases": 3
}
EOF
python3 -m ahs_capture register primes.json
python3 -m ahs_capture list-apps
```

Each release in this example prints `1438`. In the dashboard, refresh the approved list, select **Periodic prime count**, and click **Start Capture**. Then execute:

```bash
python3 -m ahs_capture run-app prime-count
python3 -m ahs_capture status
```

The dashboard shows the observed PIDs, release indices, job status, and CPU service. If you prefer to drive capture entirely from Ubuntu, use `python3 -m ahs_capture start`, `python3 -m ahs_capture run-app prime-count`, `python3 -m ahs_capture stop`, and `python3 -m ahs_capture convert --tick-us 1000`. A second registration needs a different ID. A relative working directory is resolved in the terminal at registration. Use an absolute Ubuntu path for dashboard-prepared configurations when the directory matters.

For a one-off command, use `launch [options] -- PROGRAM [ARG ...]`. This existing command admits the real child PID to the active capture before the program starts. For a custom gateway, provide `--port PORT --data-dir DIRECTORY` on terminal commands. For `launch`, put both options before `--`.

```bash
export PYTHONPATH="$HOME/.local/ahs-phase1/python"
DEMO_DIR=$(mktemp -d "$HOME/ahs-apps.XXXXXX")

python3 -m ahs_capture launch --name compute --priority 2 -- \
  python3 -c 'print(sum(n*n for n in range(2500000)))'

python3 -m ahs_capture launch --name file-write --priority 3 -- \
  dd if=/dev/zero of="$DEMO_DIR/payload.bin" bs=1M count=16 conv=fsync status=none

python3 -m ahs_capture launch --name compression --priority 4 -- \
  gzip -c "$DEMO_DIR/payload.bin" > "$DEMO_DIR/payload.bin.gz"
gzip -t "$DEMO_DIR/payload.bin.gz"

python3 -m ahs_capture launch --name periodic-checksum --priority 5 \
  --period-ms 400 --deadline-ms 250 --criticality soft --releases 3 -- \
  sha256sum "$DEMO_DIR/payload.bin"

python3 -m ahs_capture launch --name hard-deadline-check --priority 6 \
  --deadline-ms 250 --criticality hard -- \
  python3 -c 'print(sum(n*n for n in range(100000)))'
```

The commands register seven jobs. Jobs print the task ID, PID, CPU service, elapsed time and exit status to stderr so program output can be redirected normally. Use one launcher invocation per concurrent application. `--releases` runs sequential activations at the configured period when possible. An overrun delays the next activation. Each admitted job retains its actual release, release index, and the scheduled time for repeats. A nonzero exit records a failed release. Interruption or timeout ends that launcher invocation. Use foreground applications that wait for their own workers. Detached processes fall outside the measurement. By default a running job has 30 seconds to finish. Set `--timeout` to 1–100 seconds per activation when needed. Failed releases remain in review and are excluded from import.

## 4. Review, import, and run the simulator

1. Click **Stop Capture**. The service stops accepting releases and waits for already-registered jobs to finish.
2. Click **Review Captured Tasks**. Inspect the release timestamp, start, completion, process CPU time, each application stage, and the recorded file byte counts. Take note of any failed jobs. Conversion uses completed jobs.
3. Set **Microseconds per tick**, for example `1000`. Click **Convert & Import**, review the draft, then download its conversion artifact if you want a portable input record. This action replaces the current draft. Simulation tasks use numeric IDs. The artifact links each ID to its measured PID, application ID and release index when available.
4. Select **Auto** and **4 cores**, use **Validate & Submit**, then execute the experiment. The engine classifies and compares the same converted tasks across its scheduler catalog. **Analysis** highlights the selected policy. **Execution** and **Results** show the effective policy and all four simulated cores.
5. Use the Results replay action to compare the saved run with a deterministic rerun of that captured workload.

For the terminal equivalent, point AHS-CTL to the same API and convert/import the same artifact. `CAPTURE_FILE` is the file whose name appears on the dashboard download link. The default artifact directory is `~/.local/state/ahs-capture`, or `$XDG_STATE_HOME/ahs-capture` if that variable is set.

```bash
export AHS_CTL="$HOME/.local/ahs-phase1/AHS-CTL"
export CAPTURE_FILE="$HOME/.local/state/ahs-capture/REPLACE-WITH-ARTIFACT-NAME.json"
"$AHS_CTL" --api-url http://127.0.0.1:8081 task import "$CAPTURE_FILE"
"$AHS_CTL" --api-url http://127.0.0.1:8081 task list
"$AHS_CTL" --api-url http://127.0.0.1:8081 workload classify --cores 4
"$AHS_CTL" --api-url http://127.0.0.1:8081 experiment run --scheduler auto --cores 4 --quantum 2
```

The staged task list can include the session's current configuration. For the automatic result, read **Best for this workload** and the selected scheduler in the completed terminal report.

### Troubleshooting

- If Start Capture is disabled or unavailable, check that you opened port 8081, the capture gateway, and that the API is running on port 8080. Use the startup ports you configured if they differ.
- If the launcher cannot find its worker token, run it as the gateway's Ubuntu account and use the same `--data-dir`. Apply `--port` consistently when using a non-default gateway port.
- If a registered executable fails validation, check its path and execute permission in Ubuntu. A dashboard download created on Windows is normally accessible under `/mnt/c/Users/<Windows-user>/Downloads`.
- If conversion rejects a positive deadline or period as too coarse, choose a smaller tick duration. If a command produced an I/O byte count with unavailable block delay, review the raw counters alongside the simulated CPU phases.

### Archived Part 1 capture example

Capture `0ae28ce4b9eeaac4665559ee` ran on Ubuntu under WSL 2 with 1,000 microseconds per tick in the earlier Part 1 run. The saved conversion artifact retains those input values and remains replayable.

| Task | Profile | Arrival | CPU ticks | I/O ticks | Relative deadline | Period |
|---|---|---:|---:|---:|---:|---:|
| 1 | CPU | 10,370 | 56 | 0 | 0 | 0 |
| 2 | I/O | 24,745 | 60 | 1,586 | 0 | 0 |
| 3 | Mixed application | 33,625 | 34 | 376 | 0 | 0 |
| 4 | Soft real-time | 42,395 | 43 | 575 | 100 | 160 |
| 5 | Hard-deadline experiment | 52,003 | 15 | 0 | 60 | 120 |
| 6 | Periodic release 1 | 61,168 | 15 | 0 | 160 | 200 |
| 7 | Periodic release 2 | 61,369 | 16 | 0 | 160 | 200 |
| 8 | Periodic release 3 | 61,568 | 13 | 0 | 160 | 200 |

The engine reported an I/O-bound compute mix because 2 × 252 CPU ticks is less than 2,537 I/O ticks. The mixed application executed both CPU and file stages, and its measured ratio in this capture was also I/O-bound. The I/O job successfully transferred 3,145,728 bytes in each direction, and its scoped trace contained 48 successful sync calls.

The four-core dashboard and AHS-CTL runs independently evaluated all 13 policies and selected DQRR. Both saved simulations replayed with the same ordered trace. Eight tasks completed, and four of the five assessed deadlines were met. The soft deadline missed in both the captured application execution and the simulation. With 252 busy core-ticks over 61,581 elapsed ticks, modeled capacity utilization was 252 ÷ (4 × 61,581), or about 0.1023%. The elapsed interval includes the time before the first captured release and gaps between commands.

## Measurement and model

The collector uses a monotonic clock for elapsed time and application phase boundaries, and process/thread CPU clocks for actual CPU time. A job registers before release. The artifact records registration separately so gateway admission and file logging do not count against the application's measured deadline. Successful synchronous file operations report transferred bytes and Linux `/proc/thread-self/io` deltas when available. A read may hit the page cache. An I/O phase uses the non-CPU portion of a verified file stage, less runnable wait when Linux scheduler statistics are available. This is an estimate and can include residual OS delay. Unattributed gaps and missing measurements are recorded or excluded as appropriate. CPU clock totals measure the application CPU time used for conversion. Optional scoped perf traces independently record kernel CPU residency as a companion to those clock measurements.

Arrival is floored relative to capture start. Configured relative deadline and period are floored, with a conversion error if a positive value would disappear. Contiguous modeled intervals of the same type are combined before rounding up. This retains operation-level nanosecond measurements and avoids extra scheduler boundaries for consecutive CPU activity. Within a file stage the CPU portion precedes the estimated blocked portion in the model. The artifact records the conversion tick, signed rounding errors, application requirements, unavailable counters, and discrepancies between the independent CPU and wall clocks. A nonpositive wall-minus-CPU remainder provides zero estimated I/O wait.

Ctrl+C or SIGTERM marks a registered job failed when its worker can report the interruption. A worker that cannot report expires after 120 seconds, and a service restart closes any abandoned capture. Completed measurements remain convertible after stopping. A demo batch or subsequent periodic release stays tied to the capture that admitted it.

Linux observed response can be calculated as `completion_ns − release_ns` and compared with the configured relative deadline. In the C++ model, total capacity utilization is busy ticks divided by the configured cores times elapsed ticks. Selected policy, deadline outcomes, migration, and work stealing are modeled outcomes. A captured execution duration does not establish WCET. If several measured activations of the same periodic application are imported, each activation is a separate one-release simulation task. The periodic analysis in that experiment applies to the resulting modeled task set. Rerunning a capture can yield different task values and results. Replaying a saved conversion preserves its submitted input and simulation configuration.

For user-selected applications, the collector takes aggregate CPU service from `wait4` user and system time after subtracting CPU used before release. Average CPU use is CPU service divided by observed wall time, expressed as a percentage of one core, and can exceed 100% for parallel applications. Context-switch totals come from `wait4` and can include launch activity and waited-for workers. The dashboard samples the process leader's live Linux state and checks PID identity against the kernel start time. The collector uses an exit-only trace to read `/proc/PID/io` before the kernel restricts access to the exited process. Cached reads and pipes can contribute to the syscall character counts. These counters do not establish a blocking duration. The trace is scoped to the launched process and requires no elevated privileges on a standard Ubuntu installation. If the kernel denies tracing or the process leader exits ahead of its threads, the affected counters can be unavailable. Use foreground applications under your own account that do not require privilege changes or an attached debugger. [Linux process I/O counters](https://man7.org/linux/man-pages/man5/proc_pid_io.5.html), [Linux wait4 accounting](https://man7.org/linux/man-pages/man2/wait4.2.html), [Linux exit tracing](https://man7.org/linux/man-pages/man2/ptrace.2.html)

When Linux task delay accounting is enabled before launch and exposes a usable counter, the converter can use the process leader's aggregate synchronous block I/O delay. Check `cat /proc/sys/kernel/task_delayacct` to see whether the current kernel enables it. The collector leaves the delay unavailable when the kernel lacks or disables accounting. It records runnable delay separately when Linux scheduler statistics are enabled. Sleep, unclassified off-CPU time and runnable delay are excluded from simulated I/O. The command model places aggregate CPU service before any measured block I/O delay. It does not recover the actual phase order or model parallel execution within an application. [Linux kernel delay accounting](https://docs.kernel.org/accounting/delay-accounting.html), [Linux process statistics](https://man7.org/linux/man-pages/man5/proc_pid_stat.5.html)

## Regression commands

The C++ test configuration fetches GoogleTest. For an offline build, pass `-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/path/to/googletest` to CMake with a local copy of the test dependency.

```bash
sudo apt install nodejs python3-pytest python3-matplotlib
cmake -S "$AHS_SOURCE" -B "$AHS_BUILD" -DBUILD_TESTING=ON
cmake --build "$AHS_BUILD" --parallel 8
ctest --test-dir "$AHS_BUILD" -j 6 --output-on-failure
AHS_API_BINARY="$AHS_BUILD/AHS-RTOS-API" AHS_RTOS_BINARY="$AHS_BUILD/AHS-RTOS" \
  PYTHONPATH="$AHS_SOURCE/python" \
  python3 -B -m pytest -q -p no:cacheprovider "$AHS_SOURCE/python/tests"
node "$AHS_SOURCE/tests/dashboard/js/unit_tests.js"
python3 -B "$AHS_SOURCE/tests/simulation_parity.py" \
  "$AHS_INSTALL/AHS-RTOS-API" ubuntu-parity.json
```

Run `tests/simulation_parity.py` with the Windows `AHS-RTOS-API.exe` and compare the two JSON files. The parity runner creates an isolated server working directory when invoked with an executable. It compares simulated data and excludes machine-specific software identity and physical capture measurements.

The included fixtures exercise all 13 policies across 33 workloads. For an independent periodic check, the EDF, RM and G-EDF fixture has utilization `2/5 + 1/10 + 1/20 = 0.55`. That is below the implicit-deadline single-core EDF limit of 1 and the three-task RM bound of about 0.779763. The two-core G-EDF bound is `2 − (2 − 1) × 0.4 = 1.6`. All three analyzers reported schedulable in their respective models. The separate four-core migration and two-core stealing fixtures recorded two migration events and one steal, respectively, when executed under Balanced Hybrid.

## Changed source files

- **Port and packaging** — `CMakeLists.txt`, `main.cpp`, `src/api/HttpServer.cpp`, `src/api/ServerMain.cpp`, `src/api/SocketPlatform.h`, `src/api/StaticAssets.cpp`, `src/core/ExecutablePath.h`, `src/application/adapters/WorkloadAdapter.cpp`, `src/validation/ExperimentValidator.cpp`.
- **Capture and existing entry points** — `python/ahs_capture/{__init__,__main__,capture,launcher,registry,workloads}.py`, `dashboard/index.html`, `dashboard/js/main.js`, `tools/ahsctl/{main.cpp,benchmark.cpp,util.h}`.
- **Tests and fixtures** — `python/tests/{test_capture,test_command_capture}.py`, `tests/simulation_parity.py`, `tests/phase1_faculty_workloads.json`, `tests/ProcessCapture.h`, `tests/api/ApiHttpTest.cpp`, `tests/benchmark/{BenchmarkApiTest,BenchmarkCliTest}.cpp`, `tests/cli/{AhsCtlTest,CliHelpTest}.cpp`, `tests/dashboard/DashboardHttpTest.cpp`.
