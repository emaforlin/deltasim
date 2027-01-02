# Delta Companion

The desktop app of the Delta D0 dash: its status, the live telemetry and the settings. It
runs [`telemetry_exporter --ipc`](../docs/architecture/exporter-ipc.md) as a child process;
the games and the serial port stay there. How it works:
[docs/architecture/companion.md](../docs/architecture/companion.md).

| Folder | What is there |
| --- | --- |
| `exporter-client/` | Rust, no Tauri: the child process, its messages, restarts, log files |
| `src-tauri/` | Rust: the window and the commands the views call |
| `src/`, `tests/` | The views, in React and TypeScript, and their tests |

## Build

It needs Node 22 and [rustup](https://rustup.rs), which installs the Rust version in
`rust-toolchain.toml`. On Windows, also the Visual Studio C++ build tools; on Linux,
[Tauri's packages](https://tauri.app/start/prerequisites/#linux).

```bash
cd companion
npm ci
npm test && npm run typecheck
cargo test -p exporter-client
npx tauri build --no-bundle    # target/release/delta-companion.exe
```

The app starts the `telemetry_exporter.exe` next to itself. The `companion-<sha>` artifact of
CI has both. To run one from somewhere else, set `DELTA_EXPORTER`:

```powershell
$env:DELTA_EXPORTER = "..\build\exporter\bin\telemetry_exporter.exe"
npx tauri dev
```

With `DELTA_EXPORTER` set, `cargo test -p exporter-client -- --include-ignored` also runs the
client against that exporter (Windows only).

After a change in `Cargo.lock` or `package-lock.json`, run `npm run licenses`.
