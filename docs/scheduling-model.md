# AHS-RTOS scheduling model

A task has two independent classifications. The compute class uses the sum of its
CPU phase durations divided by the sum of its I/O phase durations. Ratios at or
above 2 are CPU-bound, ratios at or below 0.5 are I/O-bound, and ratios in
between are mixed. A CPU-only task is CPU-bound and an I/O-only task is
I/O-bound. An empty workload has no compute class. The classifier's periodic CPU demand is
unavailable unless each task supplies a positive period. The periodic
analytical budget is the larger of the declared WCET and the sum of CPU
phases. A WCET of zero uses CPU-phase demand. The simulation always
executes the submitted phases. The analytical bounds assume the budget is
a valid upper bound for the application.

Deadline criticality is an application requirement supplied per task.
A hard deadline represents a requirement whose violation is unacceptable.
A soft deadline permits a late result with reduced value. Set Criticality
on the dashboard task card, use `ahsctl task create --criticality hard` or
`--criticality soft`, include `criticality=hard` in a workload file, or supply
`"criticality":"hard"` on an API task. A positive deadline with omitted
criticality is assessed with class UNSPECIFIED. A zero deadline is unassessed.
Period and deadline relationships determine the applicable analysis model.

Validation and classification precede scheduler trials. The simulator tries
each catalog policy on the same task definitions and core count. Auto uses the
configured quantum for the configurable Round Robin trial only. The engine compares
hard deadline misses, all deadline misses, and total soft-deadline tardiness
first. Soft tardiness is the sum of `max(0, completion − arrival − deadline)`
over soft-deadline tasks. For I/O-bound workloads it then compares worst CPU
response, total CPU response, and total turnaround. Other workloads compare
total turnaround, worst CPU response, and total CPU response. Elapsed ticks and
CPU starts follow. Smaller values rank first. Equal results use an applicable analytical proof, input
applicability, and then policy ID. The observed winner is specific to the
submitted workload, scheduler candidates, core count, and selected RR quantum.
At fixed task demand and core count, fewer elapsed ticks also increase utilization.
Use dashboard automatic selection or `ahsctl experiment run --scheduler auto`.

DQRR keeps Round Robin's ready-queue order and recomputes the quantum at each
dispatch. It uses the lower median of the current CPU-burst remainders of the
eligible ready tasks, including the task selected. The CPU event records the
remaining slice budget. An I/O transition ends the slice. Adjacent CPU phases
share it. RR and RR4 continue to use fixed quanta.

Hybrid picks a dispatch policy from the current ready workload. Ready
deadline jobs use earliest absolute deadline, with declared hard jobs first.
CPU-bound work without distinct priorities uses SJF. I/O-bound work uses
DQRR. Other ready sets use the initial workload policy. Deadline arrivals
can preempt less urgent work. CPU-start events record the actual dispatch
policy. Balanced Hybrid retains fixed per-core policies and queue balancing.

Analytical EDF and RM bounds describe a periodic single-core CPU model.
For implicit deadlines, EDF uses U ≤ 1 and RM uses the sufficient bound
n(2^(1/n) − 1). RM response-time analysis is reported separately. For
implicit deadlines, G-EDF uses the sufficient multicore bound
U ≤ m − (m − 1)u_max for m identical processors. For tasks with I/O suspensions, passing a CPU
utilization bound is inconclusive and the CPU-only response-time proof is
unavailable. G-EDF rejects tasks that exceed one core's periodic capacity or
whose own CPU and I/O phases already exceed their relative deadline. An RM
response-time guard limit yields an inconclusive verdict. Observed deadline
results are still recorded. Analysis precedes
final execution. The execution
trace simulates one release per input task and measures completion against
arrival plus relative deadline. Response is first CPU start minus arrival.
Utilization is CPU busy ticks divided by elapsed ticks times core count. CPU
starts and preemptions are event counts. No scheduler time or cache penalty
is charged to the simulated clock.

Turnaround is completion minus arrival. Ready waiting subtracts CPU service
and the modeled I/O delay from turnaround. An I/O-only task has no first CPU
response. Deadline success divides met deadlines by assessed deadlines. It
is unavailable when no task has a positive deadline.

Balanced Hybrid uses per-core policies, keeps ready work with its owner when
possible, and records queue transfers and steals with both core IDs. It
migrates from the heaviest eligible source to the least-loaded core when the
move reduces the load gap without reversing it. An idle core steals queued
READY work after idle owners have had their first dispatch opportunity.
Both can correctly produce zero events. Ordinary shared-queue policies have
no owner queues to steal from. Simulated cores have the same throughput. One event loop owns the per-core queues.
Hardware speed differences, cache behavior, and concurrent lock-free queue
operations are outside the simulation model.

Ordinary multicore execution uses a shared ready set. Balanced Hybrid uses
per-core ready queues. G-EDF uses one global deadline-ordered queue. Execution
records the topology alongside each core's policy. In-system task lifetimes
come from arrival and completion events. Exact historical queue ordering
requires events that identify queue positions.

## Saving and replaying results

New requests use a versioned, length-prefixed format for free-form fields in
the canonical identity. Experiment manifests include a digest of the complete result
document. File-based experiments save their resolved tasks. Replay verifies
the stored result and reruns the workload from the snapshot, so moving the
original file does not change the replay. Old manifests without the document
digest can verify summary values when their input is still available, with
`orderedTraceVerified` set to false.

Result validation reruns recorded API executions with the current engine and
compares classifications, analysis, metrics, and ordered events. Validation
responses disclose their check level. Stored replay checks its saved digests
and may reveal behavioral differences across engine versions. The manifest
reports the build source fingerprint and the build configuration timestamp.
Digests check integrity within the application. Access controls protect stored files.

Benchmark replay defaults to the first saved cell. Select a different cell
with `profile`, `scheduler`, `cores`, `seed`, and `repetition`. Replay checks
the saved workload and metrics, then compares the new result with the saved
canonical result and its ordered events. A failed, incomplete, skipped, or
older cell without a saved trace cannot receive a replay PASS. Scheduler
comparisons use matched cells by profile, workload hash, cores, seed and
repetition for every participating scheduler. The raw run list retains
failed and skipped cells. The average deadline success rate uses assessed
runs as its denominator. It is unavailable for unassessed runs.

The Python research summary reports failed and skipped execution counts separately.
Its all-deadlines-met ratio uses completed runs with at least one assessed deadline.
The aggregate CSV includes nearest-rank p95 and p99 alongside the median and sample
standard deviation for elapsed ticks and the recorded event-count metrics.

```powershell
ahsctl benchmark replay --remote --id BM-EXAMPLE --profile balanced --scheduler phase15 --cores 2 --seed 42 --repetition 1
```

Omit `--remote` and the benchmark ID to compare two fresh executions with
the supplied configuration. A fresh-run PASS does not validate a saved cell.

## Windows installation

From the configured build, install into a directory outside the source tree.
The install includes the API and dashboard assets, the standalone simulator
and its example workloads, and AHS-CTL. MinGW builds link their compiler
runtime into the installed executables.

```powershell
cmake --build build --config Release
cmake --install build --config Release --prefix C:/AHS-RTOS-install
```

Start `C:/AHS-RTOS-install/AHS-RTOS-API.exe 8080` and open
`http://127.0.0.1:8080/`. The simulator and AHS-CTL are in the same install
directory. The API stores new experiments and benchmarks in its working directory.

## Public hosting

Run the API on loopback behind an HTTPS reverse proxy that authenticates all
routes. The example Caddyfile uses a hashed Basic Auth credential and Caddy's
automatic TLS. Set AHS_HOST to the public DNS name, AHS_OPERATOR to a named
operator, and AHS_PASSWORD_HASH to a hash generated by `caddy hash-password`.

Start the API with `AHS_PUBLIC_MODE=1` to require inline workloads for new
experiments and cap benchmark matrices at 128 cells. The simulation bounds
the event loop to 100,000 steps and the trace to approximately 250,000 events.
The API limits request bodies to 8 MiB and uses socket timeouts. Run the API
as a dedicated service account with a separate writable data directory, a
disk quota, and a backup and retention policy. Use a fresh data directory
when publishing. All authenticated operators share access to that instance's
records. Keep host firewall rules restricted to the proxy. Validate proxy
authentication, HTTPS, certificate renewal, request budgets, and storage
failure handling on the target host before enabling access.
