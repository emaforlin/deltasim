//! The client against the telemetry_exporter of the same commit. Windows only, and it needs
//! the program: `DELTA_EXPORTER=<exe> cargo test -p exporter-client -- --ignored`.
//! The settings go to a temporary APPDATA, never to the user's.
#![cfg(windows)]

use std::sync::mpsc;
use std::thread;
use std::time::{Duration, Instant};

use exporter_client::{CaptureTarget, Client, DashCommand, LogFile, Options, OverlayMode, Timing};
use serde_json::json;

fn until(what: &str, mut done: impl FnMut() -> bool) {
    let began = Instant::now();
    while !done() {
        assert!(
            began.elapsed() < Duration::from_secs(10),
            "timed out waiting for {what}"
        );
        thread::sleep(Duration::from_millis(20));
    }
}

#[test]
#[ignore = "needs DELTA_EXPORTER"]
fn settings_survive_a_restart_and_it_quits() {
    let exe = std::env::var("DELTA_EXPORTER")
        .expect("DELTA_EXPORTER is the path of telemetry_exporter.exe");
    let dir = tempfile::tempdir().unwrap();
    std::env::set_var("APPDATA", dir.path());

    let run = || {
        let (sender, events) = mpsc::channel();
        let client = Client::launch(
            Options {
                exe: exe.clone().into(),
                args: Vec::new(),
                log: LogFile::new(dir.path().join("logs")),
                timing: Timing::default(),
            },
            move |event| drop(sender.send(event.clone())),
        );
        let settings = loop {
            let event = events
                .recv_timeout(Duration::from_secs(30))
                .expect("no settings");
            if event["event"] == "settings" {
                break event["settings"].clone();
            }
        };
        (client, settings)
    };

    let (client, settings) = run();
    for key in [
        "port",
        "game",
        "record_enabled",
        "record_path",
        "autostart_streaming",
        "bindings",
        "recent_skins",
    ] {
        assert!(
            settings.get(key).is_some(),
            "the exporter's settings have no {key}"
        );
    }
    client.list_ports().unwrap();
    client
        .set_settings(json!({"game": "iracing", "record_path": "C:\\laps\\a.trec"}))
        .unwrap();
    assert_eq!(
        client
            .set_settings(json!({"game": "chess"}))
            .unwrap_err()
            .code,
        "bad_settings"
    );

    // The Controls view's requests.
    assert_eq!(
        client.send(&DashCommand::NextPage).unwrap_err().code,
        "not_running"
    );
    client
        .set_settings(json!({"bindings": {"key_next": "F9", "button_next": 5, "joystick": 1}}))
        .unwrap();
    client.list_joysticks().unwrap();
    client.capture(CaptureTarget::Button).unwrap();
    client.cancel_capture().unwrap();
    until("the capture to be cancelled", || {
        client
            .snapshot()
            .events
            .iter()
            .any(|event| event["event"] == "captured" && event["cancelled"] == true)
    });
    // With no port it runs and sends nothing, but logs what it was told to send.
    client.start().unwrap();
    for command in [
        DashCommand::NextPage,
        DashCommand::PreviousPage,
        DashCommand::Page { index: 2 },
        DashCommand::Skin { name: "gt3".into() },
        DashCommand::ReloadSkin,
        DashCommand::Backlight { on: true },
        DashCommand::Backlight { on: false },
        DashCommand::Overlay {
            mode: OverlayMode::Show,
        },
        DashCommand::Overlay {
            mode: OverlayMode::Hide,
        },
        DashCommand::Overlay {
            mode: OverlayMode::Toggle,
        },
        DashCommand::Reboot,
    ] {
        client.send(&command).unwrap();
    }
    let log = || std::fs::read_to_string(dir.path().join("logs/companion.log")).unwrap_or_default();
    until("the last command", || log().contains("ipc: REBOOT"));
    let sent = log();
    for line in [
        "CYCLE_SCREEN +1",
        "CYCLE_SCREEN -1",
        "SET_SCREEN ",
        "SET_SKIN gt3",
        "RELOAD_SKIN",
        "SET_BACKLIGHT 100%",
        "SET_BACKLIGHT 0%",
        "DEBUG_OVERLAY show",
        "DEBUG_OVERLAY hide",
        "DEBUG_OVERLAY toggle",
    ] {
        assert!(sent.contains(&format!("ipc: {line}")), "{line}: {sent}");
    }
    client.stop().unwrap();
    client.quit();

    let (client, settings) = run();
    assert_eq!(settings["game"], "iracing");
    assert_eq!(settings["record_path"], "C:\\laps\\a.trec");
    assert_eq!(settings["bindings"]["key_next"], "F9");
    assert_eq!(settings["bindings"]["button_next"], 5);
    assert_eq!(settings["bindings"]["joystick"], 1);
    assert_eq!(settings["recent_skins"], json!(["gt3"]));
    client.quit();

    let log = std::fs::read_to_string(dir.path().join("logs/companion.log")).unwrap();
    assert_eq!(
        log.matches("The exporter quit (exit code: 0).").count(),
        2,
        "{log}"
    );
}
