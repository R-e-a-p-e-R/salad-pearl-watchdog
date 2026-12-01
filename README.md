# SaladCloud Pearl Miner Watchdog & Fleet Dashboard (C++20)

Real-time C++20 watchdog and desktop dashboard for monitoring **ForgeMiner** (`hashraptor/forge:latest`) workers mining **Pearl (`pearlhash`)** on **Kryptex Pool** across **SaladCloud** Lowest Priority (`batch`) GPU nodes.

## Architecture

- **`salad-agent`** (`src/agent/main.cpp`, Linux): Container entrypoint for `hashraptor/forge:latest`. Detects GPU via `nvidia-smi`, builds `<GPU>_<ID12>` worker names, supervises `forge` via `pipe()`/`fork()`/`execvp()`, tees logs to `stdout`, pushes telemetry every 15s to `DASHBOARD_URL/api/heartbeat`, and supports standalone local reallocation if `DASHBOARD_URL` is unreachable.
- **`salad-monitor-ui`** (`src/ui/main.cpp`, `src/ui/dashboard_app.cpp`): DirectX 11 (Windows) / OpenGL3 (Linux) Dear ImGui desktop dashboard with an embedded `cpp-httplib` `/api/heartbeat` server, live Kryptex Pearl yield polling, SaladCloud `gpu-classes` & `instances` API integration, sortable worker table, KPI summary cards, settings persisted to `config.json`, and automated Watchdog reallocation.
- **`salad_core`** (`src/core/`): Shared C++20 library for ForgeMiner ANSI/unit log parsing, GPU name sanitization & Salad price matching, profitability & watchdog state machine, and `libcurl` API clients.

## Build (Windows — MSVC + Ninja)

```powershell
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_UI=ON -DBUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## Run Desktop Watchdog

```powershell
.\build\salad-monitor-ui.exe
```

Configure `SALAD_API_KEY`, `SALAD_ORG`, `SALAD_PROJECT`, `SALAD_GROUP`, and `LISTEN_PORT` under the **SaladCloud API** tab (saved to `config.json`), and point `salad-agent` containers' `DASHBOARD_URL` to `http://<your-host>:8080`.

## Docker Build (`salad-agent`)

```bash
docker build -t salad-pearl-agent:latest .
```

Environment variables supported by `salad-agent`:
- `DASHBOARD_URL` — e.g. `http://your-dashboard-host:8080`
- `SALAD_MACHINE_ID` — injected automatically by SaladCloud (falls back to `hostname`)
- `FORGE_WALLET` — defaults to `krxXWQJQPQ`
- `SALAD_API_KEY`, `SALAD_ORG`, `SALAD_PROJECT`, `SALAD_GROUP` — optional for standalone local failsafe reallocation
