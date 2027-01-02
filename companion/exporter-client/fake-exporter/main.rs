//! Stands in for `telemetry_exporter --ipc` in client.rs: `fake-exporter --ipc <dir> [mode]`.
//!
//! `<dir>/settings.json` plays the part of exporter.json, and each command it gets is added
//! to `<dir>/commands`, `hello` marking each new process. The modes are misbehaviours.

use std::fs::{self, OpenOptions};
use std::io::{BufRead, Write};
use std::path::PathBuf;
use std::time::Duration;

use serde_json::{json, Value};

fn say(message: Value) {
    let mut out = std::io::stdout().lock();
    writeln!(out, "{message}").unwrap();
    out.flush().unwrap();
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    assert_eq!(args[0], "--ipc");
    let dir = PathBuf::from(&args[1]);
    let mode = args.get(2).map_or("", String::as_str);
    let note = |text: &str| {
        let mut file = OpenOptions::new()
            .create(true)
            .append(true)
            .open(dir.join("commands"))
            .unwrap();
        writeln!(file, "{text}").unwrap();
    };
    let settings_path = dir.join("settings.json");
    let mut settings: Value = fs::read_to_string(&settings_path)
        .ok()
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or_else(|| json!({"port": "", "autostart_streaming": false}));

    note("hello");
    if mode == "mute" {
        std::thread::sleep(Duration::from_secs(600));
    }
    if mode == "noisy" {
        println!("not json");
        println!("[1, 2]");
        std::io::stdout()
            .write_all(b"\xff\xfe broken \xff\n\n")
            .unwrap();
        eprintln!("something on stderr");
    }
    say(
        json!({"event": "hello", "protocol": if mode == "future" { 2 } else { 1 }, "dash_protocol": "1.1"}),
    );
    say(json!({"event": "state", "running": false}));
    if mode == "sending" {
        say(json!({"event": "firmware", "phase": "sending", "offer": null, "error": null}));
    }

    let mut settings_asked = 0;
    for line in std::io::stdin().lock().lines() {
        let command: Value = serde_json::from_str(&line.unwrap()).unwrap();
        let name = command["cmd"].as_str().unwrap();
        match name {
            "send" => note(&format!("send {}", command["line"].as_str().unwrap())),
            "capture" => note(&format!("capture {}", command["target"].as_str().unwrap())),
            _ => note(name),
        }
        if name == "get_settings" {
            settings_asked += 1;
        }
        let mut reply = json!({"event": "reply", "cmd": name, "id": command["id"]});
        let refuse = |code: &str| json!({"event": "error", "cmd": name, "id": command["id"], "code": code, "message": format!("refused: {code}")});
        match name {
            "start" if mode == "refuse" => reply = refuse("start_failed"),
            "start" => say(json!({"event": "state", "running": true})),
            "stop" => say(json!({"event": "state", "running": false})),
            "get_settings" if mode == "late_settings" && settings_asked == 1 => continue,
            "get_settings" => reply["settings"] = settings.clone(),
            "set_settings" => {
                for (key, value) in command["settings"].as_object().unwrap() {
                    settings[key] = value.clone();
                }
                if settings["port"] == "die" {
                    std::process::exit(3);
                }
                if mode == "unsaved" {
                    // As the exporter: kept in memory, not in the file.
                    reply = refuse("save_failed");
                } else {
                    fs::write(&settings_path, settings.to_string()).unwrap();
                    reply["settings"] = settings.clone();
                }
            }
            "list_ports" if mode == "silent" => continue,
            "list_ports" => {
                // An answer nobody asked for, first.
                say(json!({"event": "reply", "cmd": "list_ports", "id": 99999, "ports": []}));
                reply["ports"] = json!([{"port": "COM5", "description": "CH340 (COM5)"}]);
            }
            "list_joysticks" => reply["joysticks"] = json!([{"id": 0, "name": "Wheel"}]),
            "send" | "cancel_capture" => {}
            "capture" => {
                say(reply);
                say(json!({"event": "captured", "target": command["target"], "key": "F9"}));
                continue;
            }
            "quit" => break,
            _ => reply = refuse("unknown_command"),
        }
        say(reply);
    }
    match mode {
        "stuck" => std::thread::sleep(Duration::from_secs(600)),
        "sending" => std::thread::sleep(Duration::from_millis(900)),
        _ => {}
    }
    note("end");
}
