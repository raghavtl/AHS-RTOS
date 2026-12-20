# AHS-RTOS

AHS-RTOS is a deterministic scheduling simulator with a REST API, web dashboard, and AHS-CTL terminal interface. It compares 13 policies, records multicore schedules, and saves runs for validation and replay. The optional Ubuntu gateway also captures registered applications and runs cooperative worker experiments with real Linux processes.

## Build and run on Windows

Install CMake and a MinGW-w64 toolchain with `g++` and `mingw32-make` on `PATH`. Open PowerShell in the downloaded project folder.

```powershell
cmake -S . -B build -G 'MinGW Makefiles' -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build --parallel
cmake --install build --prefix build/install
& '.\build\install\AHS-RTOS-API.exe' 8080
```

Leave the API running and open [the Windows dashboard](http://127.0.0.1:8080/). In a second terminal from the project folder, use `.\build\install\AHS-CTL.exe status` to check the API. The dashboard can load a four-task example from its Task Editor.

## Build and run on Ubuntu or WSL 2

Follow the [Ubuntu build and capture guide](docs/ubuntu-capture.md) for prerequisites, build and install commands, the three-terminal capture workflow, and tests. To use Linux capture from a Windows browser, open the dashboard through the Ubuntu gateway at [port 8081](http://127.0.0.1:8081/) after following the guide. See the [cooperative worker guide](docs/cooperative-workers.md) for the live Standard Linux and AHS-RTOS comparison.

## Tests and results

Configure with `-DBUILD_TESTING=ON`, build the project, and run `ctest --test-dir build --output-on-failure`. The [regression commands](docs/ubuntu-capture.md#regression-commands) explain the Python and JavaScript test dependencies and cross-platform simulation comparison.

The API stores experiments and benchmarks under its working directory. The [scheduling model](docs/scheduling-model.md) defines metrics, analytical assumptions, and replay. Live worker timings describe the measured application execution under the host Linux scheduler.
