"""Linux-only registered capture commands and same-origin dashboard gateway."""

import argparse
import hmac
import http.client
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import uuid
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

from .capture import CaptureError, CaptureStore
from .cpu_trace import trace_cpu
from .workloads import PROFILES, execute

DEFAULT_PORT = 8081
MAX_BODY = 8 * 1024 * 1024
DEMO_PROFILES = tuple(PROFILES)


def interrupt_worker(_signal, _frame):
    raise KeyboardInterrupt


def default_directory():
    state_root = os.environ.get("XDG_STATE_HOME") or Path.home() / ".local/state"
    return Path(state_root) / "ahs-capture"


def request(port, action, body=None, token=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    message = urllib.request.Request(f"http://127.0.0.1:{port}/capture/{action}",
                                    json.dumps(body).encode() if body is not None else None,
                                    headers=headers)
    try:
        with urllib.request.urlopen(message, timeout=10) as reply:
            return json.load(reply)
    except urllib.error.HTTPError as error:
        reply = json.load(error)
        raise CaptureError(reply.get("error", str(error))) from error
    except urllib.error.URLError as error:
        raise CaptureError(f"Capture service unavailable at port {port}: {error.reason}") from error


def run_jobs(args):
    token = (args.data_dir / "worker-token").read_text(encoding="ascii").strip()
    trace = os.environ.get("AHS_CAPTURE_IO_TRACE", "")
    origin = 0
    capture_id = os.environ.get("AHS_CAPTURE_SESSION")
    period = PROFILES[args.profile]["period_ms"] * 1_000_000
    if args.releases > 1 and period <= 0:
        raise CaptureError("Multiple releases require a profile with a configured period")
    for repetition in range(args.releases):
        lease = request(args.port, "jobs/begin", {
            "profile": args.profile, "launch_ns": time.monotonic_ns(), "pid": os.getpid(),
            "io_trace": trace, "expected_capture_id": capture_id,
            "cpu_trace": os.environ.get("AHS_CAPTURE_CPU_TRACE", ""),
        }, token)
        capture_id = lease["capture_id"]
        try:
            if repetition:
                delay = origin + repetition * period - time.monotonic_ns()
                if delay > 0:
                    time.sleep(delay / 1_000_000_000)
            released = time.monotonic_ns()
            if not repetition:
                origin = released
            measurement = execute(args.profile, args.data_dir)
            ended = request(args.port, "jobs/finish", {
                **lease, "release_ns": released, "measurements": measurement,
            }, token)
        except (CaptureError, OSError, KeyboardInterrupt) as error:
            try:
                request(args.port, "jobs/finish", {**lease, "error": str(error) or "worker interrupted"}, token)
            except (CaptureError, OSError) as report_error:
                print(f"Capture could not record the worker failure: {report_error}", file=sys.stderr)
            raise
        print(f"{args.profile} job {ended['id']} completed  "
              f"CPU {measurement['process_cpu_ns']/1_000_000:.3f} ms  "
              f"elapsed {(measurement['completion_ns']-released)/1_000_000:.3f} ms", flush=True)


def trace_jobs(args):
    tracer = shutil.which("strace")
    if tracer is None:
        raise CaptureError("Optional syscall tracing requires strace")
    if not (args.data_dir / "worker-token").is_file():
        raise CaptureError("Start the capture gateway before launching traced workloads")
    name = f"io-{uuid.uuid4().hex}.log"
    destination = args.data_dir / name
    with destination.open("x"):
        destination.chmod(0o600)
    environment = {**os.environ, "AHS_CAPTURE_IO_TRACE": name}
    command = [
        tracer, "-f", "-ttt", "-T", "-s", "0", "-o", str(destination), "-e",
        "trace=read,write,pread64,pwrite64,fsync,fdatasync",
        sys.executable, "-m", "ahs_capture", "run", args.profile,
        "--port", str(args.port), "--data-dir", str(args.data_dir),
        "--releases", str(args.releases),
    ]
    code = subprocess.run(command, env=environment).returncode
    print(f"Syscall trace: {destination}")
    return code


def demo(args):
    def run(profile):
        return subprocess.run([sys.executable, "-m", "ahs_capture", "run", profile,
                               "--port", str(args.port), "--data-dir", str(args.data_dir)]).returncode

    with ThreadPoolExecutor(max_workers=len(DEMO_PROFILES)) as pool:
        codes = list(pool.map(run, DEMO_PROFILES))
    return 1 if any(codes) else 0


class Gateway(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, port, engine_port, store):
        self.engine_port = engine_port
        self.store = store
        self.demo_lock = threading.Lock()
        self.demo_process = None
        super().__init__(("127.0.0.1", port), Handler)

    def launch_demo(self):
        with self.demo_lock:
            if self.demo_process and self.demo_process.poll() is None:
                raise CaptureError("The demo workload batch is already running")
            state = self.store.action("status", {})
            if state["state"] != "capturing":
                raise CaptureError("Start capture first")
            self.demo_process = subprocess.Popen([
                sys.executable, "-m", "ahs_capture", "demo", "--port",
                str(self.server_port), "--data-dir", str(self.store.directory),
            ], env={**os.environ, "AHS_CAPTURE_SESSION": state["capture_id"]})
        return {"started": list(DEMO_PROFILES)}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    timeout = 15

    def log_message(self, format, *args):
        # The application prints completed workloads on the terminal.
        pass

    def send_json(self, status, value):
        self.send_content(status, "application/json; charset=utf-8", json.dumps(value).encode())

    def send_content(self, status, kind, body, extra=()):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        for key, value in extra:
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)

    def read_body(self):
        length = self.headers.get("Content-Length", "0")
        if self.headers.get("Transfer-Encoding") or not length.isascii() or not length.isdigit() or len(length) > 9:
            raise CaptureError("A supported Content-Length is required")
        size = int(length)
        if size > MAX_BODY:
            raise CaptureError("Request body is too large")
        body = self.rfile.read(size)
        if len(body) != size:
            raise CaptureError("Incomplete request body")
        return body

    def do_GET(self):
        self.dispatch()

    def do_POST(self):
        self.dispatch()

    def do_OPTIONS(self):
        self.dispatch()

    def dispatch(self):
        allowed = {f"{host}:{self.server.server_port}" for host in ("127.0.0.1", "localhost")}
        if self.server.server_port == 80:
            allowed.update(("127.0.0.1", "localhost"))
        origin = self.headers.get("Origin")
        if (self.headers.get("Host") not in allowed or
                (origin is not None and not any(origin == f"http://{host}" for host in allowed))):
            self.send_json(403, {"error": "Use this localhost dashboard directly"})
            return
        path = urlsplit(self.path).path
        if not self.path.startswith("/") or self.path.startswith("//"):
            self.send_json(400, {"error": "An origin-relative request is required"})
            return
        try:
            if path.startswith("/capture/"):
                self.handle_capture(path.removeprefix("/capture/"))
            else:
                self.forward()
        except (BrokenPipeError, ConnectionResetError, socket.timeout):
            self.close_connection = True
        except (CaptureError, ValueError) as error:
            self.send_json(400, {"error": str(error)})
        except OSError:
            self.send_json(500, {"error": "Could not read or save the capture"})

    def handle_capture(self, action):
        if action == "status" and self.command == "GET":
            state = self.server.store.action("status", {})
            self.send_json(200, {**state, "profiles": list(PROFILES)})
            return
        if self.command == "GET" and action.startswith("artifacts/"):
            name = action.removeprefix("artifacts/")
            if not re.fullmatch(r"(?:[0-9a-f]{24}-[0-9]{4,9}ns|cpu-[0-9a-f]{32})\.json", name):
                self.send_json(404, {"error": "Unknown capture artifact"})
                return
            artifact = self.server.store.directory / name
            if not artifact.is_file():
                self.send_json(404, {"error": "Capture artifact was not found"})
                return
            self.send_content(200, "application/json; charset=utf-8", artifact.read_bytes(),
                              [("Content-Disposition", f'attachment; filename="{name}"')])
            return
        if self.command != "POST" or action not in {
            "start", "stop", "convert", "demo", "jobs/begin", "jobs/finish",
        }:
            self.send_json(404, {"error": "Unknown capture operation"})
            return
        if self.headers.get_content_type() != "application/json":
            self.send_json(415, {"error": "Capture actions require application/json"})
            return
        data = json.loads(self.read_body())
        if not isinstance(data, dict):
            raise CaptureError("Expected a JSON object")
        if action.startswith("jobs/"):
            actual = self.headers.get("Authorization", "")
            expected = "Bearer " + self.server.store.token
            if not actual.isascii() or not hmac.compare_digest(actual, expected):
                self.send_json(403, {"error": "Register using the local workload runner"})
                return
            action = action.split("/")[1]
        result = (self.server.launch_demo() if action == "demo"
                  else self.server.store.action(action, data))
        self.send_json(200, result)

    def forward(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.server.engine_port, timeout=120)
        body = self.read_body() if self.command == "POST" else None
        headers = {"Connection": "close"}
        if self.headers.get("Content-Type"):
            headers["Content-Type"] = self.headers["Content-Type"]
        try:
            conn.request(self.command, self.path, body=body, headers=headers)
            reply = conn.getresponse()
            result = reply.read()
            extra = [(key, value) for key, value in reply.getheaders()
                     if key.lower() in {"location", "allow", "x-experiment-id", "content-disposition"}]
        except (OSError, http.client.HTTPException):
            self.send_json(502, {"error": {
                "code": "engine_unavailable", "message": "The local AHS-RTOS API did not respond",
            }})
            return
        finally:
            conn.close()
        self.send_content(reply.status, reply.getheader("Content-Type", "application/octet-stream"), result, extra)


def number(low, high):
    def parse(value):
        result = int(value)
        if not low <= result <= high:
            raise argparse.ArgumentTypeError(f"Expected an integer from {low} through {high}")
        return result
    return parse


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    for verb in ("serve", "run", "demo"):
        command = sub.add_parser(verb)
        command.add_argument("--port", type=number(1, 65535), default=DEFAULT_PORT)
        command.add_argument("--data-dir", type=Path, default=default_directory())
        if verb == "serve":
            command.add_argument("--engine-port", type=number(1, 65535), default=8080)
        if verb == "run":
            command.add_argument("profile", choices=tuple(PROFILES))
            command.add_argument("--releases", type=number(1, 20), default=1)
            tracing = command.add_mutually_exclusive_group()
            tracing.add_argument("--trace-io", action="store_true", help="save a task-scoped strace syscall trace")
            tracing.add_argument("--trace-cpu", action="store_true", help="save task-scoped perf switch events")
    args = parser.parse_args()
    if not sys.platform.startswith("linux"):
        parser.error("The workload collector must run in Linux or Ubuntu under WSL 2")
    try:
        if args.command == "serve":
            import fcntl

            if args.port == args.engine_port:
                raise CaptureError("The dashboard gateway and engine require different ports")
            args.data_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
            with (args.data_dir / ".capture-lock").open("a") as lock:
                try:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                except BlockingIOError as error:
                    raise CaptureError("A capture gateway already owns this data directory") from error
                with Gateway(args.port, args.engine_port, CaptureStore(args.data_dir)) as server:
                    print(f"AHS-RTOS capture dashboard at http://127.0.0.1:{server.server_port}/", flush=True)
                    server.serve_forever()
        elif args.command == "run":
            if args.trace_io:
                return trace_jobs(args)
            if args.trace_cpu:
                return trace_cpu(args)
            signal.signal(signal.SIGTERM, interrupt_worker)
            run_jobs(args)
        else:
            return demo(args)
    except KeyboardInterrupt:
        return 130
    except (CaptureError, OSError) as error:
        print(f"Capture: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
