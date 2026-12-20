"""Application configurations approved by the account running the local launcher."""

import json
import os
import shutil
import stat
from pathlib import Path

from .capture import CaptureError, application_id, atomic_json, command_registration, integer


def executable(program, cwd):
    if not isinstance(program, str) or not program.strip() or "\0" in program:
        raise CaptureError("An executable path or program name is required")
    path = cwd / program if "/" in program else shutil.which(program)
    if path is None:
        raise CaptureError(f"Executable not found: {program}")
    resolved = Path(path).resolve()
    if not resolved.is_file() or not os.access(resolved, os.X_OK):
        raise CaptureError(f"Executable is not a runnable file: {program}")
    if resolved.stat().st_mode & (stat.S_ISUID | stat.S_ISGID):
        raise CaptureError("Applications that change execution privileges are unsupported")
    return os.path.abspath(path)


def configuration(value):
    if not isinstance(value, dict):
        raise CaptureError("Application configuration must be a JSON object")
    identifier = application_id(value.get("id"))
    directory = value.get("cwd")
    if directory is not None and (not isinstance(directory, str) or "\0" in directory):
        raise CaptureError("Invalid working directory")
    cwd = Path(directory).expanduser().resolve() if directory else Path.cwd()
    if not cwd.is_dir() or not os.access(cwd, os.X_OK):
        raise CaptureError("Working directory is not accessible")
    program = executable(value.get("executable"), cwd)
    argv = value.get("arguments", [])
    if not isinstance(argv, list) or not all(isinstance(arg, str) and "\0" not in arg for arg in argv):
        raise CaptureError("Arguments must be a JSON array of strings")
    timing, labels = command_registration({
        "configuration": {
            "priority": value.get("priority", 0), "deadline_ms": value.get("deadline_ms", 0),
            "period_ms": value.get("period_ms", 0), "criticality": value.get("criticality", "unspecified"),
        },
        "application": {"name": value.get("name") or identifier, "program": Path(program).name},
    })
    releases = integer({"releases": value.get("releases", 1)}, "releases", 1, 20)
    timeout = integer({"timeout": value.get("timeout", 30)}, "timeout", 1, 100)
    if releases > 1 and not timing["period_ms"]:
        raise CaptureError("Multiple releases require a positive period")
    return {"id": identifier, "name": labels["name"], "executable": program, "arguments": argv,
            "cwd": str(cwd), "releases": releases, "timeout": timeout, **timing}


class ApplicationRegistry:
    def __init__(self, directory):
        self.directory = Path(directory) / "applications"

    def register(self, value):
        record = configuration(value)
        self.directory.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        self.directory.mkdir(mode=0o700, exist_ok=True)
        try:
            atomic_json(self.directory / (record["id"] + ".json"), record, create_only=True)
        except FileExistsError as error:
            raise CaptureError(f"Application already registered: {record['id']}") from error
        return self.summary(record)

    def load(self, identifier):
        identifier = application_id(identifier)
        try:
            path = self.directory / (identifier + ".json")
            record = json.loads(path.read_text(encoding="utf-8"))
            if not isinstance(record, dict) or record.get("id") != identifier:
                raise CaptureError(f"Registration ID does not match: {identifier}")
            return record
        except FileNotFoundError as error:
            raise CaptureError(f"Application is not registered: {identifier}") from error
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise CaptureError(f"Invalid application registration: {identifier}") from error

    def list(self):
        return [self.summary(self.load(path.stem)) for path in sorted(self.directory.glob("*.json"))]

    @staticmethod
    def summary(record):
        keys = ("id", "name", "priority", "deadline_ms", "period_ms", "criticality", "releases", "timeout")
        return {key: record[key] for key in keys} | {"program": Path(record["executable"]).name}
