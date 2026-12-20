"""Launch one locally authorised Linux application per captured release."""

import ctypes
import os
import signal
import socket
import sys
import time
import uuid
from functools import partial
from pathlib import Path

from .capture import CaptureError, IO_COUNTERS, command_registration, process_stat
from .workloads import optional_counter

LIBC = ctypes.CDLL(None, use_errno=True)
PTRACE_SEIZE = 0x4206
PTRACE_CONT = 7
PTRACE_LISTEN = 0x4208
PTRACE_O_TRACEEXIT = 1 << 6
PTRACE_O_EXITKILL = 1 << 20
PTRACE_EVENT_EXIT = 6
PTRACE_EVENT_STOP = 128


def wait_accounting_enabled():
    try:
        return Path("/proc/sys/kernel/task_delayacct").read_text().strip() == "1"
    except OSError:
        return False


def process_cpu_ns(pid):
    # Python exposes clock_gettime_ns but no clock_getcpuclockid for another process.
    clock_id = ctypes.c_int()
    error = LIBC.clock_getcpuclockid(pid, ctypes.byref(clock_id))
    if error:
        raise OSError(error, os.strerror(error))
    return time.clock_gettime_ns(clock_id.value)


def block_io_ticks(fields):
    try:
        return int(fields[39])  # /proc/PID/stat field 42, after pid and comm.
    except (IndexError, ValueError):
        return None


def io_counters(pid):
    try:
        counters = dict(line.split(":") for line in Path(f"/proc/{pid}/io").read_text().splitlines())
        return {name: int(counters[name]) for name in IO_COUNTERS}
    except (OSError, KeyError, ValueError):
        return None


def runnable_wait_ns(pid):
    try:
        if Path("/proc/sys/kernel/sched_schedstats").read_text().strip() == "1":
            return optional_counter(f"/proc/{pid}/schedstat", 1)
    except OSError:
        pass
    return None


def counter_delta(before, after):
    return after - before if before is not None and after is not None and after >= before else None


def ptrace(operation, pid, data=0):
    return LIBC.ptrace(operation, pid, None, ctypes.c_void_p(data)) == 0


def collect_exit(pid, deadline, traced):
    observed_exit, final_io, final_stat, final_wait = None, None, [], None
    while True:
        ready, status, usage = os.wait4(pid, os.WNOHANG)
        if ready:
            observed = time.monotonic_ns()
            if not os.WIFSTOPPED(status):
                return status, usage, observed_exit or observed, final_io, final_stat, final_wait
            event = status >> 16
            sig = os.WSTOPSIG(status)
            if traced and event == PTRACE_EVENT_EXIT:
                fields = process_stat(pid)
                # A leader can exit while other threads are still doing work.
                if len(fields) > 17 and fields[17] == b"1":
                    observed_exit, final_io, final_stat = observed, io_counters(pid), fields
                    final_wait = runnable_wait_ns(pid)
            if event == PTRACE_EVENT_STOP and sig != signal.SIGTRAP:
                ptrace(PTRACE_LISTEN, pid)
            else:
                ptrace(PTRACE_CONT, pid, 0 if event else sig)
        remaining = deadline - time.monotonic_ns()
        if remaining <= 0:
            return None
        signal.sigtimedwait({signal.SIGCHLD}, remaining / 1_000_000_000)


def exec_child(argv, cwd, gate, signal_mask):
    try:
        os.setpgid(0, 0)
        os.chdir(cwd)
        if os.environ.get("AHS_MANAGED_COMMAND") == "1":
            import resource
            resource.setrlimit(resource.RLIMIT_CPU, (15, 16))
            resource.setrlimit(resource.RLIMIT_FSIZE, (8 << 20, 8 << 20))
            resource.setrlimit(resource.RLIMIT_AS, (256 << 20, 256 << 20))
        for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGPIPE):
            signal.signal(sig, signal.SIG_DFL)
        signal.pthread_sigmask(signal.SIG_SETMASK, signal_mask)
        gate.sendall(b"R")
        if gate.recv(1) != b"G":
            os._exit(126)
        gate.close()
        os.execvp(argv[0], argv)
    except OSError as error:
        print(f"Could not execute {argv[0]}: {error.strerror}", file=sys.stderr, flush=True)
        os._exit(127 if isinstance(error, FileNotFoundError) else 126)
    finally:
        os._exit(126)


def terminate_child(pid):
    try:
        state = os.waitid(os.P_PID, pid, os.WEXITED | os.WNOHANG | os.WNOWAIT)
    except ChildProcessError:
        return
    if state is None:
        try:
            os.killpg(pid, signal.SIGKILL)
        except ProcessLookupError:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
    while True:
        _, status, usage = os.wait4(pid, 0)
        if not os.WIFSTOPPED(status):
            return status, usage, time.monotonic_ns(), None, [], None
        ptrace(PTRACE_CONT, pid)


def command_measurements(result, release, baseline_cpu, before_io, before_block, before_wait):
    status, usage, completion, after_io, final_stat, final_wait = result
    user_ns = round(usage.ru_utime * 1_000_000_000)
    system_ns = round(usage.ru_stime * 1_000_000_000)
    io_delta = None
    if before_io is not None and after_io is not None:
        io_delta = {name: after_io[name] - before_io[name] for name in IO_COUNTERS}
    after_block = block_io_ticks(final_stat) if wait_accounting_enabled() else None
    block_ticks = counter_delta(before_block, after_block)
    return {
        "start_ns": release, "completion_ns": completion,
        "process_cpu_ns": max(0, user_ns + system_ns - baseline_cpu),
        "user_cpu_ns": user_ns, "system_cpu_ns": system_ns, "pre_release_cpu_ns": baseline_cpu,
        "voluntary_context_switches": usage.ru_nvcsw, "involuntary_context_switches": usage.ru_nivcsw,
        "peak_rss_kib": usage.ru_maxrss,
        "exit_status": os.waitstatus_to_exitcode(status), "io_counters": io_delta,
        "block_io_wait_ns": None if block_ticks is None else block_ticks * 1_000_000_000 // os.sysconf("SC_CLK_TCK"),
        "runnable_wait_ns": counter_delta(before_wait, final_wait),
    }


def launch_one(args, argv, cwd, registration, request, token):
    send = partial(request, args.port, token=token)
    account_block_io = wait_accounting_enabled()
    launch = time.monotonic_ns()
    parent_gate, child_gate = socket.socketpair()
    previous_mask = signal.pthread_sigmask(signal.SIG_BLOCK, (signal.SIGINT, signal.SIGTERM, signal.SIGCHLD))
    pid, lease, release = None, None, None
    try:
        pid = os.fork()
        if pid == 0:
            parent_gate.close()
            exec_child(argv, cwd, child_gate, previous_mask)
        child_gate.close()
        signal.pthread_sigmask(signal.SIG_SETMASK, previous_mask | {signal.SIGCHLD})
        parent_gate.settimeout(10)
        if parent_gate.recv(1) != b"R":
            raise CaptureError("Application could not reach the registration gate")

        # Observe only the direct child at exit, before Linux restricts /proc/PID/io.
        # No syscall stops or descendant tracing are required.
        traced = ptrace(PTRACE_SEIZE, pid, PTRACE_O_TRACEEXIT | PTRACE_O_EXITKILL)
        fields = process_stat(pid)
        if len(fields) > 19:
            registration["pid_start_ticks"] = int(fields[19])
        before_io = io_counters(pid)
        before_block = block_io_ticks(fields) if account_block_io else None
        # Keep the admission and receipt of its lease together so an interrupt
        # can close the job before releasing the application.
        registration_mask = signal.pthread_sigmask(signal.SIG_BLOCK, (signal.SIGINT, signal.SIGTERM))
        try:
            lease = send("jobs/begin", {**registration, "pid": pid, "launch_ns": launch})
        finally:
            signal.pthread_sigmask(signal.SIG_SETMASK, registration_mask)
        baseline_cpu = process_cpu_ns(pid)
        before_wait = runnable_wait_ns(pid)
        release = time.monotonic_ns()
        parent_gate.sendall(b"G")
        result = collect_exit(pid, release + args.timeout * 1_000_000_000, traced)
        if result is None:
            raise CaptureError(f"Application timed out after {args.timeout} seconds")
        pid_for_report, pid = pid, None
        measurements = command_measurements(result, release, baseline_cpu, before_io, before_block, before_wait)
        outcome = send("jobs/finish", {**lease, "release_ns": release, "measurements": measurements})
    except (CaptureError, OSError, KeyboardInterrupt) as error:
        if lease:
            try:
                failure = {**lease, "error": str(error) or "launcher interrupted"}
                if pid and release is not None:
                    result = terminate_child(pid)
                    pid = None
                    if result is not None:
                        failure.update(release_ns=release, measurements=command_measurements(
                            result, release, baseline_cpu, before_io, before_block, before_wait))
                send("jobs/finish", failure)
            except (CaptureError, OSError) as report_error:
                print(f"Capture could not record the application failure: {report_error}", file=sys.stderr)
        raise
    finally:
        parent_gate.close()
        child_gate.close()
        if pid:
            terminate_child(pid)
        signal.pthread_sigmask(signal.SIG_SETMASK, previous_mask)

    exit_status = measurements["exit_status"]
    elapsed = measurements["completion_ns"] - release
    print(f"Capture job {outcome['id']} PID {pid_for_report} {outcome['status']}  "
          f"CPU {measurements['process_cpu_ns'] / 1_000_000:.3f} ms  elapsed {elapsed / 1_000_000:.3f} ms  "
          f"exit {exit_status}", file=sys.stderr, flush=True)
    if exit_status < 0:
        exit_status = 128 - exit_status
    return exit_status or int(outcome["status"] != "completed"), release


def launch_jobs(args, request, registered=None):
    if registered is None:
        if len(args.argv) < 2 or args.argv[0] != "--" or not args.argv[1]:
            raise CaptureError("Specify the application as launch [options] -- PROGRAM [ARG ...]")
        argv = args.argv[1:]
        cwd = Path.cwd()
        name = args.name if args.name is not None else Path(argv[0]).name
        timing = {key: getattr(args, key) for key in ("priority", "deadline_ms", "period_ms", "criticality")}
        releases = args.releases
        approved_id = os.environ.get("AHS_APPROVED_APP_ID")
        identifier = {"id": approved_id} if approved_id else {}
    else:
        argv = [registered["executable"], *registered["arguments"]]
        cwd = Path(registered["cwd"])
        name = registered["name"]
        timing = registered
        releases = registered["releases"]
        args.timeout = registered["timeout"]
        identifier = {"id": registered["id"]}
    if not cwd.is_dir() or not os.access(cwd, os.X_OK):
        raise CaptureError("Working directory is not accessible")
    program = Path(argv[0]).name
    configuration, application = command_registration({
        "configuration": timing,
        "application": {"name": name, "program": program, **identifier},
    })
    if releases > 1 and not configuration["period_ms"]:
        raise CaptureError("Multiple releases require --period-ms")
    token = (args.data_dir / "worker-token").read_text(encoding="ascii").strip()
    state = request(args.port, "status")
    if state["state"] != "capturing":
        raise CaptureError("Start capture before launching registered workloads")
    expected = os.environ.get("AHS_CAPTURE_SESSION")
    if expected and expected != state["capture_id"]:
        raise CaptureError("The capture session changed before the application started")
    registration = {"profile": "command", "expected_capture_id": state["capture_id"],
                    "configuration": configuration, "application": application,
                    "invocation": uuid.uuid4().hex, "release_count": releases}
    origin = None
    failure = 0
    for repetition in range(releases):
        scheduled = None
        if origin is not None:
            scheduled = origin + repetition * configuration["period_ms"] * 1_000_000
            delay = scheduled - time.monotonic_ns()
            if delay > 0:
                time.sleep(delay / 1_000_000_000)
        code, release = launch_one(args, argv, cwd, {
            **registration, "release_index": repetition + 1, "scheduled_ns": scheduled,
        }, request, token)
        failure = failure or code
        if origin is None:
            origin = release
    return failure
