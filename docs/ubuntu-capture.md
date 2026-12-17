# AHS-RTOS Ubuntu and WSL 2 faculty demonstration

Use the same C++ source tree for the Windows simulator and the Ubuntu simulator, API, and AHS-CTL. The optional Ubuntu capture service measures registered applications and passes the resulting task definitions to the existing C++ API. Its dashboard is served on loopback.

## 1. Build and install

Open Ubuntu in WSL 2 and open the release source folder. From the project root in Ubuntu, use:

```bash
cd build/ahs-release-source
sudo apt update
sudo apt install build-essential cmake ninja-build python3 strace
export AHS_SOURCE="$PWD"
export AHS_BUILD="$HOME/.cache/ahs-phase1-build"
export AHS_INSTALL="$HOME/.local/ahs-phase1"
cmake -S "$AHS_SOURCE" -B "$AHS_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build "$AHS_BUILD" --parallel 8
cmake --install "$AHS_BUILD" --prefix "$AHS_INSTALL"
```

Build outputs and capture data work best on the Ubuntu filesystem. From Windows PowerShell, `wsl --list --verbose` identifies the installed distribution and shows its WSL version. The same source also builds with the existing Windows CMake/MinGW toolchain.

```powershell
$env:Path = 'C:\msys64\mingw64\bin;' + $env:Path
cmake -S build/ahs-release-source -B build/ahs-phase1-win-build -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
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

## 4. Review, import, and run the simulator

1. Click **Stop Capture**. The service stops accepting releases and waits for already-registered jobs to finish.
2. Click **Review Captured Tasks**. Inspect the release timestamp, start, completion, process CPU time, each application stage, and the recorded file byte counts. Take note of any failed jobs. Conversion uses completed jobs.
3. Set **Microseconds per tick**, for example `1000`. Click **Convert & Import**, review the draft, then download its conversion artifact if you want a portable input record. This action replaces the current draft.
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

## Regression commands

The C++ test configuration fetches GoogleTest. For an offline build, pass `-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/path/to/googletest` to CMake with a local copy of the test dependency.

```bash
sudo apt install nodejs python3-pytest python3-matplotlib
cmake -S "$AHS_SOURCE" -B "$AHS_BUILD" -DBUILD_TESTING=ON
cmake --build "$AHS_BUILD" --parallel 8
ctest --test-dir "$AHS_BUILD" -j 6 --output-on-failure
AHS_RTOS_BINARY="$AHS_BUILD/AHS-RTOS" PYTHONPATH="$AHS_SOURCE/python" \
  python3 -B -m pytest -q -p no:cacheprovider "$AHS_SOURCE/python/tests"
node "$AHS_SOURCE/tests/dashboard/js/unit_tests.js"
python3 -B "$AHS_SOURCE/tests/simulation_parity.py" \
  "$AHS_INSTALL/AHS-RTOS-API" ubuntu-parity.json
```

Run `tests/simulation_parity.py` with the Windows `AHS-RTOS-API.exe` and compare the two JSON files. The parity runner creates an isolated server working directory when invoked with an executable. It compares simulated data and excludes machine-specific software identity and physical capture measurements.

The included fixtures exercise all 13 policies across 33 workloads. For an independent periodic check, the EDF, RM and G-EDF fixture has utilization `2/5 + 1/10 + 1/20 = 0.55`. That is below the implicit-deadline single-core EDF limit of 1 and the three-task RM bound of about 0.779763. The two-core G-EDF bound is `2 − (2 − 1) × 0.4 = 1.6`. All three analyzers reported schedulable in their respective models. The separate four-core migration and two-core stealing fixtures recorded two migration events and one steal, respectively, when executed under Balanced Hybrid.

## Changed source files

- **Port and packaging** — `CMakeLists.txt`, `main.cpp`, `src/api/HttpServer.cpp`, `src/api/ServerMain.cpp`, `src/api/SocketPlatform.h`, `src/api/StaticAssets.cpp`, `src/core/ExecutablePath.h`, `src/application/adapters/WorkloadAdapter.cpp`, `src/validation/ExperimentValidator.cpp`.
- **Capture and existing entry points** — `python/ahs_capture/{__init__,__main__,capture,workloads}.py`, `dashboard/index.html`, `dashboard/js/main.js`, `tools/ahsctl/{main.cpp,benchmark.cpp,util.h}`.
- **Tests and fixtures** — `python/tests/test_capture.py`, `tests/simulation_parity.py`, `tests/phase1_faculty_workloads.json`, `tests/ProcessCapture.h`, `tests/api/ApiHttpTest.cpp`, `tests/benchmark/{BenchmarkApiTest,BenchmarkCliTest}.cpp`, `tests/cli/{AhsCtlTest,CliHelpTest}.cpp`, `tests/dashboard/DashboardHttpTest.cpp`.
