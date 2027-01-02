//! The client against the telemetry_exporter of the same commit. Windows only, and it needs
//! the program: `DELTA_EXPORTER=<exe> cargo test -p exporter-client -- --ignored`.
//! The settings go to a temporary APPDATA, never to the user's.
#![cfg(windows)]

use std::sync::mpsc;
use std::time::Duration;

use exporter_client::{Client, LogFile, Options, Timing};
use serde_json::json;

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
    client.stop().unwrap();
    client.quit();

    let (client, settings) = run();
    assert_eq!(settings["game"], "iracing");
    assert_eq!(settings["record_path"], "C:\\laps\\a.trec");
    client.quit();

    let log = std::fs::read_to_string(dir.path().join("logs/companion.log")).unwrap();
    assert_eq!(
        log.matches("The exporter quit (exit code: 0).").count(),
        2,
        "{log}"
    );
}
