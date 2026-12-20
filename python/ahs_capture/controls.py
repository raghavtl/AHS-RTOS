"""Opt-in local operator controls for the capture gateway."""

import hmac
import json
import os
import re
import secrets
import subprocess
import sys
import threading
import time
import uuid
from pathlib import Path

from .capture import CaptureError, atomic_json, process_stat
from .live import DEFAULT_JOBS, POLICIES, LiveStore
from .live_work import BLOCK, OPERATIONS
from .registry import configuration
from .workloads import PROFILES

TOOLS = {"sha256sum": (), "gzip": ("-c",), "wc": ("-c",), "cat": ()}


def process_sample(pid, identity=None):
    root = Path(f"/proc/{pid}")
    if root.stat().st_uid != os.getuid():
        raise CaptureError("The process belongs to another Linux account")
    fields = process_stat(pid)
    if len(fields) < 22 or (identity is not None and int(fields[19]) != identity):
        raise FileNotFoundError("The observed process has exited")
    try:
        executable = Path(os.readlink(root / "exe")).name
    except OSError:
        executable = None
    try:
        counters = {key: int(value) for key, value in
                    (line.split(":") for line in (root / "io").read_text().splitlines())}
    except OSError:
        counters = None
    current = process_stat(pid)
    if len(current) < 22 or current[19] != fields[19]:
        raise FileNotFoundError("The observed process has exited")
    rate = os.sysconf("SC_CLK_TCK")
    return {"pid": pid, "start_ticks": int(fields[19]), "state": fields[0].decode("ascii"),
            "executable": executable, "sample_ns": time.monotonic_ns(),
            "cpu_ns": (int(fields[11]) + int(fields[12])) * 1_000_000_000 // rate,
            "resident_bytes": max(0, int(fields[21])) * os.sysconf("SC_PAGE_SIZE"), "io_counters": counters}


def observe(pid, seconds):
    initial = process_sample(pid)
    samples = [initial]
    deadline = time.monotonic() + seconds
    outcome = "observation ended"
    while time.monotonic() < deadline:
        time.sleep(min(.1, max(0, deadline - time.monotonic())))
        try:
            samples.append(process_sample(pid, initial["start_ticks"]))
        except FileNotFoundError:
            outcome = "process no longer observable"
            break
    return {"mode": "read-only process observation", "samples": samples, "outcome": outcome,
            "release_ns": None, "completion_ns": None, "exit_status": None}


class OperatorControls:
    def __init__(self, directory, engine_port, registry, store):
        self.directory = Path(directory)
        self.registry, self.store = registry, store
        self.runs = LiveStore(directory, engine_port)
        self.token = secrets.token_urlsafe(32)
        atomic_json(self.directory / "operator-key.json", self.token)
        self.files = self.directory / "operator-files"
        self.files.mkdir(mode=0o700, exist_ok=True)
        fixture = self.files / "sample.csv"
        try:
            with fixture.open("xb") as output:
                output.write(BLOCK)
        except FileExistsError:
            pass
        self.commands = {}
        self.lock = threading.Lock()

    def authorised(self, header):
        return header.isascii() and hmac.compare_digest(header, "Bearer " + self.token)

    def start(self, port, value):
        identifier = value.get("application")
        if identifier is not None:
            approved = configuration(self.registry.load(identifier))
            program = Path(approved["executable"]).resolve()
            name = program.name
            if program != Path("/usr/bin") / name or name not in TOOLS or approved["releases"] != 1:
                raise CaptureError("This registered configuration is terminal-only")
            arguments = approved["arguments"]
            options = TOOLS[name]
            if len(arguments) != len(options) + 1 or tuple(arguments[:-1]) != options:
                raise CaptureError("Registered arguments are outside the dashboard command allowlist")
            filename = arguments[-1]
            settings = ["--name", approved["name"], "--priority", str(approved["priority"]),
                        "--deadline-ms", str(approved["deadline_ms"]), "--period-ms", str(approved["period_ms"]),
                        "--criticality", approved["criticality"], "--timeout", str(min(approved["timeout"], 15))]
        else:
            name, filename = value.get("program"), value.get("file")
            if not isinstance(name, str) or name not in TOOLS:
                raise CaptureError("Choose an allowlisted Linux command")
            program = Path("/usr/bin") / name
            settings = ["--name", name, "--timeout", "15"]
        if not isinstance(filename, str) or not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._-]{0,63}", filename):
            raise CaptureError("Choose a local sample filename")
        path = self.files / filename
        if path.is_symlink() or not path.is_file() or path.stat().st_size > 4 << 20:
            raise CaptureError("The sample must be a regular local file of at most 4 MiB")
        return self.spawn(port, ["launch", *settings, "--", str(program), *TOOLS[name], "--", str(path)],
                          {"AHS_MANAGED_COMMAND": "1", "AHS_APPROVED_APP_ID": identifier or ""})

    def spawn(self, port, command, environment):
        state = self.store.action("status", {})
        if state["state"] != "capturing":
            raise CaptureError("Start Linux capture before launching a command")
        with self.lock:
            self.commands = {key: item for key, item in self.commands.items() if item.poll() is None}
            if len(self.commands) >= 4:
                raise CaptureError("At most four operator commands may run concurrently")
            key = uuid.uuid4().hex
            verb, *arguments = command
            self.commands[key] = subprocess.Popen([
                sys.executable, "-m", "ahs_capture", verb, "--port", str(port),
                "--data-dir", str(self.directory), *arguments,
            ], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                cwd=self.files, env={**os.environ, **environment,
                                     "AHS_CAPTURE_SESSION": state["capture_id"]})
        return {"command": key, "status": "admitted to local launcher"}

    def action(self, operation, body, port):
        if operation == "options":
            return {"operations": OPERATIONS, "policies": POLICIES, "jobs": DEFAULT_JOBS,
                    "commands": list(TOOLS), "profiles": list(PROFILES), "sample": "sample.csv"}
        if operation == "launch":
            return self.start(port, body)
        if operation == "launch-profile":
            profile = body.get("profile")
            if not isinstance(profile, str) or profile not in PROFILES:
                raise CaptureError("Choose a predefined workload")
            return self.spawn(port, ["run", profile], {})
        if operation == "terminate":
            identifier = body.get("command")
            with self.lock:
                process = self.commands.get(identifier) if isinstance(identifier, str) else None
                if process is None or process.poll() is not None:
                    raise CaptureError("The operator command is no longer active")
                process.terminate()
            return {"cancelling": True}
        return self.runs.action(operation, body)

    def close(self):
        self.runs.cancel.set()
        for process in self.commands.values():
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=4)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=4)
        self.runs.close()
