//! Delta Companion: the window, and the commands its views call. The exporter does the
//! work (`exporter-client`); see docs/architecture/companion.md.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::path::{Path, PathBuf};

use exporter_client::{CaptureTarget, Client, DashCommand, LogFile, Options, RequestError, Timing};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use tauri::{AppHandle, Emitter, Manager, RunEvent, State};
use tauri_plugin_dialog::DialogExt;
use tauri_plugin_opener::OpenerExt;

/// The one event the window listens to; the exporter's message is its payload.
const EVENT: &str = "exporter";

/// What a failed command gives the window.
#[derive(Serialize)]
struct Failure {
    code: String,
    message: String,
}

impl From<RequestError> for Failure {
    fn from(error: RequestError) -> Self {
        Self {
            code: error.code,
            message: error.message,
        }
    }
}

impl Failure {
    fn of(code: &str, error: impl ToString) -> Self {
        Self {
            code: code.to_owned(),
            message: error.to_string(),
        }
    }
}

#[derive(Serialize)]
struct Snapshot {
    seq: u64,
    events: Vec<Value>,
}

/// The settings the views may change. The recording's path comes from the file dialog.
#[derive(Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct SettingsPatch {
    #[serde(skip_serializing_if = "Option::is_none")]
    port: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    game: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    autostart_streaming: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    record_enabled: Option<bool>,
    #[serde(skip_serializing_if = "Option::is_none")]
    bindings: Option<BindingsPatch>,
}

/// The exporter merges these member by member: only what changes is sent.
#[derive(Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct BindingsPatch {
    #[serde(skip_serializing_if = "Option::is_none")]
    key_next: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    key_prev: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    button_next: Option<u8>,
    #[serde(skip_serializing_if = "Option::is_none")]
    button_prev: Option<u8>,
    #[serde(skip_serializing_if = "Option::is_none")]
    joystick: Option<i8>,
}

/* (async): off the main thread, which has to keep the window alive while they wait. */

#[tauri::command]
fn get_snapshot(client: State<Client>) -> Snapshot {
    let snapshot = client.snapshot();
    Snapshot {
        seq: snapshot.seq,
        events: snapshot.events,
    }
}

#[tauri::command(async)]
fn start_streaming(client: State<Client>) -> Result<(), Failure> {
    Ok(client.start()?)
}

#[tauri::command(async)]
fn stop_streaming(client: State<Client>) -> Result<(), Failure> {
    Ok(client.stop()?)
}

#[tauri::command(async)]
fn set_settings(client: State<Client>, patch: SettingsPatch) -> Result<(), Failure> {
    client.set_settings(json!(patch))?;
    Ok(())
}

#[tauri::command(async)]
fn list_ports(client: State<Client>) -> Result<Value, Failure> {
    Ok(client.list_ports()?)
}

#[tauri::command(async)]
fn list_joysticks(client: State<Client>) -> Result<Value, Failure> {
    Ok(client.list_joysticks()?)
}

#[tauri::command(async)]
fn send_command(client: State<Client>, command: DashCommand) -> Result<(), Failure> {
    Ok(client.send(&command)?)
}

#[tauri::command(async)]
fn capture(client: State<Client>, target: CaptureTarget) -> Result<(), Failure> {
    Ok(client.capture(target)?)
}

#[tauri::command(async)]
fn cancel_capture(client: State<Client>) -> Result<(), Failure> {
    Ok(client.cancel_capture()?)
}

/// Asks where to record and turns recording on. Changes nothing if the user cancels.
#[tauri::command(async)]
fn choose_record_file(
    app: AppHandle,
    client: State<Client>,
    current: String,
) -> Result<(), Failure> {
    let mut dialog = app
        .dialog()
        .file()
        .set_title("Record telemetry to")
        .add_filter("Telemetry recording", &["trec"])
        .set_file_name(
            Path::new(&current)
                .file_name()
                .map_or("telemetry.trec".into(), |name| name.to_string_lossy()),
        );
    if let Some(folder) = Path::new(&current)
        .parent()
        .filter(|folder| folder.is_dir())
    {
        dialog = dialog.set_directory(folder);
    }
    if let Some(window) = app.get_webview_window("main") {
        dialog = dialog.set_parent(&window);
    }
    let Some(file) = dialog.blocking_save_file() else {
        return Ok(());
    };
    let path = file
        .into_path()
        .map_err(|error| Failure::of("bad_path", error))?;
    client.set_settings(json!({"record_path": path.to_string_lossy(), "record_enabled": true}))?;
    Ok(())
}

#[tauri::command(async)]
fn open_log_folder(app: AppHandle, client: State<Client>) -> Result<(), Failure> {
    app.opener()
        .open_path(client.log_dir().to_string_lossy(), None::<&str>)
        .map_err(|error| Failure::of("open_failed", error))
}

/// `DELTA_EXPORTER`, for development, or the one installed next to this program.
fn exporter_path() -> PathBuf {
    if let Some(path) = std::env::var_os("DELTA_EXPORTER") {
        return path.into();
    }
    let name = format!("telemetry_exporter{}", std::env::consts::EXE_SUFFIX);
    std::env::current_exe().map_or_else(|_| PathBuf::from(&name), |exe| exe.with_file_name(&name))
}

fn main() {
    let app = tauri::Builder::default()
        // First, so that a second copy ends before it starts an exporter.
        .plugin(tauri_plugin_single_instance::init(|app, _, _| {
            if let Some(window) = app.get_webview_window("main") {
                let _ = window.unminimize();
                let _ = window.show();
                let _ = window.set_focus();
            }
        }))
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .setup(|app| {
            let options = Options {
                exe: exporter_path(),
                args: Vec::new(),
                log: LogFile::new(app.path().app_log_dir()?),
                timing: Timing::default(),
            };
            let handle = app.handle().clone();
            app.manage(Client::launch(options, move |event| {
                let _ = handle.emit(EVENT, event);
            }));
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            get_snapshot,
            start_streaming,
            stop_streaming,
            set_settings,
            list_ports,
            list_joysticks,
            send_command,
            capture,
            cancel_capture,
            choose_record_file,
            open_log_folder,
        ])
        .build(tauri::generate_context!())
        .expect("the app could not be built");

    app.run(|app, event| {
        // The window is gone by now. Not left to Drop: the process exits without it.
        if let RunEvent::Exit = event {
            app.state::<Client>().quit();
        }
    });
}
