//! The client against a fake exporter (../fake-exporter/main.rs).

use std::fs;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

use exporter_client::{CaptureTarget, Client, DashCommand, LogFile, Options, Timing};
use serde_json::{json, Value};
use tempfile::TempDir;

struct Bench {
    client: Client, // dropped first: its process uses the directory until it ends
    events: Arc<Mutex<Vec<Value>>>,
    dir: TempDir,
}

fn bench(mode: &str, settings: Value) -> Bench {
    let dir = tempfile::tempdir().unwrap();
    fs::write(dir.path().join("settings.json"), settings.to_string()).unwrap();
    launch(
        dir,
        mode,
        PathBuf::from(env!("CARGO_BIN_EXE_fake-exporter")),
    )
}

fn launch(dir: TempDir, mode: &str, exe: PathBuf) -> Bench {
    let events = Arc::new(Mutex::new(Vec::new()));
    let options = Options {
        exe,
        args: vec![dir.path().to_str().unwrap().to_owned(), mode.to_owned()],
        log: LogFile::new(dir.path().join("logs")),
        timing: Timing {
            // Long enough for a loaded machine, unless the test waits for it to run out.
            answer: if matches!(mode, "silent" | "mute" | "late_settings") {
                Duration::from_millis(700)
            } else {
                Duration::from_secs(10)
            },
            backoff: vec![Duration::from_millis(20)],
            stable: Duration::from_secs(60),
            quit: Duration::from_millis(if matches!(mode, "stuck" | "sending" | "mute") {
                300
            } else {
                10_000
            }),
        },
    };
    let client = Client::launch(options, {
        let events = events.clone();
        move |event| events.lock().unwrap().push(event.clone())
    });
    Bench {
        dir,
        events,
        client,
    }
}

fn until(what: &str, mut done: impl FnMut() -> bool) {
    let began = Instant::now();
    while !done() {
        assert!(
            began.elapsed() < Duration::from_secs(15),
            "timed out waiting for {what}"
        );
        thread::sleep(Duration::from_millis(5));
    }
}

impl Bench {
    fn count(&self, matches: impl Fn(&Value) -> bool) -> usize {
        self.events
            .lock()
            .unwrap()
            .iter()
            .filter(|event| matches(event))
            .count()
    }

    fn until_event(&self, what: &str, matches: impl Fn(&Value) -> bool) {
        until(what, || self.count(&matches) > 0);
    }

    /// The client's first requests are done when the settings are out.
    fn ready(&self) {
        self.until_event("the settings", |event| event["event"] == "settings");
    }

    fn commands(&self) -> Vec<String> {
        let text = fs::read_to_string(self.dir.path().join("commands")).unwrap_or_default();
        text.lines().map(str::to_owned).collect()
    }

    fn log(&self) -> String {
        fs::read_to_string(self.dir.path().join("logs/companion.log")).unwrap_or_default()
    }
}

fn link(status: &'static str) -> impl Fn(&Value) -> bool {
    move |event| event["event"] == "link" && event["status"] == status
}

#[test]
fn answers_go_to_whoever_asked() {
    let bench = bench("", json!({"port": ""}));
    bench.ready();
    thread::scope(|scope| {
        for _ in 0..8 {
            scope.spawn(|| {
                let ports = bench.client.list_ports().unwrap();
                assert_eq!(ports[0]["port"], "COM5");
                bench.client.set_settings(json!({"game": "acc"})).unwrap();
            });
        }
    });
    let settings = bench.client.set_settings(json!({"port": "COM5"})).unwrap();
    assert_eq!(settings, json!({"port": "COM5", "game": "acc"}));
}

#[test]
fn the_controls_requests_reach_the_exporter() {
    let bench = bench("", json!({}));
    bench.ready();
    assert_eq!(
        bench.client.list_joysticks().unwrap(),
        json!([{"id": 0, "name": "Wheel"}])
    );
    bench.client.send(&DashCommand::Page { index: 3 }).unwrap();
    bench.client.capture(CaptureTarget::Button).unwrap();
    bench.client.cancel_capture().unwrap();
    bench.until_event("the press", |event| {
        event["event"] == "captured" && event["target"] == "button" && event["key"] == "F9"
    });
    let asked = bench.commands();
    for command in [
        "list_joysticks",
        "send page 3",
        "capture button",
        "cancel_capture",
    ] {
        assert!(asked.iter().any(|c| c == command), "{command}: {asked:?}");
    }
}

#[test]
fn the_exporters_refusal_reaches_the_caller() {
    let bench = bench("refuse", json!({}));
    bench.ready();
    let error = bench.client.start().unwrap_err();
    assert_eq!(
        (error.code.as_str(), error.message.as_str()),
        ("start_failed", "refused: start_failed")
    );
}

#[test]
fn what_is_not_a_message_goes_to_the_log_file() {
    let bench = bench("noisy", json!({}));
    bench.ready();
    assert!(bench.client.list_ports().is_ok());
    until("the log", || bench.log().contains("something on stderr"));
    assert!(bench
        .log()
        .contains("Not a message of the exporter: not json"));
    assert_eq!(bench.count(link("restarting")), 0);
}

#[test]
fn a_missing_answer_times_out() {
    let bench = bench("silent", json!({}));
    bench.ready();
    assert_eq!(bench.client.list_ports().unwrap_err().code, "timeout");
    assert!(bench.client.set_settings(json!({"port": "COM5"})).is_ok());
}

#[test]
fn settings_the_exporter_could_not_save_are_shown_as_it_has_them() {
    let bench = bench("unsaved", json!({"port": "COM4"}));
    bench.ready();
    let error = bench
        .client
        .set_settings(json!({"port": "COM5"}))
        .unwrap_err();
    assert_eq!(error.code, "save_failed");
    let last = bench
        .events
        .lock()
        .unwrap()
        .iter()
        .rev()
        .find(|event| event["event"] == "settings")
        .cloned()
        .unwrap();
    assert_eq!(last["settings"]["port"], "COM5");
}

#[test]
fn settings_that_do_not_come_are_asked_for_again() {
    let bench = bench("late_settings", json!({"port": "COM5"}));
    bench.ready();
    assert!(
        bench.count(|event| {
            event["event"] == "log"
                && event["level"] == "error"
                && event["text"]
                    .as_str()
                    .is_some_and(|text| text.starts_with("Could not read the exporter's settings"))
        }) == 1
    );
    let asked = bench.commands();
    assert_eq!(asked.iter().filter(|c| *c == "get_settings").count(), 2);
}

#[test]
fn streams_at_launch_only_if_the_settings_say_so() {
    let on = bench("", json!({"autostart_streaming": true}));
    on.until_event("a session", |event| event["running"] == true);
    let off = bench("", json!({"autostart_streaming": false}));
    off.ready();
    off.client.list_ports().unwrap();
    assert!(!off.commands().contains(&"start".to_owned()));
}

#[test]
fn a_session_that_cannot_start_at_launch_is_told() {
    let bench = bench("refuse", json!({"autostart_streaming": true}));
    bench.until_event("the error", |event| {
        event["event"] == "start_error" && event["message"] == "refused: start_failed"
    });
}

#[test]
fn a_dead_exporter_is_restarted_and_streams_again() {
    let bench = bench("", json!({}));
    bench.ready();
    bench.client.start().unwrap();
    let error = bench
        .client
        .set_settings(json!({"port": "die"}))
        .unwrap_err();
    assert_eq!(error.code, "not_connected");
    bench.until_event("the restart", link("restarting"));
    until("the second session", || {
        bench.count(|event| event["event"] == "state" && event["running"] == true) == 2
    });
    assert_eq!(
        bench
            .commands()
            .iter()
            .filter(|command| *command == "hello")
            .count(),
        2
    );
}

#[test]
fn a_stopped_session_stays_stopped_after_a_restart() {
    let bench = bench("", json!({"autostart_streaming": true}));
    bench.until_event("a session", |event| event["running"] == true);
    // start() may still be waiting for its reply; stop() takes its turn after it.
    bench.client.stop().unwrap();
    bench
        .client
        .set_settings(json!({"port": "die"}))
        .unwrap_err();
    until("the second process", || {
        bench.count(|event| event["event"] == "settings") == 2
    });
    bench.client.list_ports().unwrap();
    assert_eq!(
        bench
            .commands()
            .iter()
            .filter(|command| *command == "start")
            .count(),
        1
    );
}

#[test]
fn another_protocol_is_final() {
    let bench = bench("future", json!({}));
    bench.until_event("the failure", link("failed"));
    thread::sleep(Duration::from_millis(200));
    assert_eq!(bench.commands(), ["hello"]);
    assert_eq!(bench.client.start().unwrap_err().code, "not_connected");
    bench.client.quit();
}

#[test]
fn an_exporter_that_says_nothing_is_restarted() {
    let bench = bench("mute", json!({}));
    until("a second try", || bench.count(link("starting")) >= 2);
}

#[test]
fn a_missing_exporter_is_told_and_tried_again() {
    let bench = launch(
        tempfile::tempdir().unwrap(),
        "",
        Path::new("/no/such/exporter").into(),
    );
    until("a third try", || bench.count(link("starting")) >= 3);
    bench.until_event("why", |event| {
        event["message"]
            .as_str()
            .is_some_and(|message| message.contains("could not be started"))
    });
}

#[test]
fn quit_lets_it_end_by_itself() {
    let bench = bench("", json!({}));
    bench.ready();
    bench.client.quit();
    assert_eq!(bench.commands().last().unwrap(), "end");
    assert_eq!(bench.count(link("ended")), 1);
    assert_eq!(bench.count(link("restarting")), 0);
    assert_eq!(bench.client.list_ports().unwrap_err().code, "not_connected");
}

#[test]
fn quit_kills_one_that_hangs() {
    let bench = bench("stuck", json!({}));
    bench.ready();
    let began = Instant::now();
    bench.client.quit();
    assert!(began.elapsed() < Duration::from_secs(10));
    assert!(bench.log().contains("was killed"));
}

#[test]
fn quit_waits_for_a_firmware_transfer() {
    let bench = bench("sending", json!({}));
    bench.ready();
    bench.client.quit();
    assert_eq!(bench.commands().last().unwrap(), "end");
    assert!(!bench.log().contains("was killed"));
}

#[test]
fn a_start_keeps_the_previous_recording() {
    let dir = tempfile::tempdir().unwrap();
    let path = dir.path().join("lap.trec");
    fs::write(&path, "an earlier lap").unwrap();
    let bench = bench("", json!({"record_enabled": true, "record_path": path}));
    bench.ready();
    bench.client.start().unwrap();
    assert!(!path.exists());
    let kept: Vec<_> = fs::read_dir(dir.path())
        .unwrap()
        .map(|entry| entry.unwrap().path())
        .collect();
    assert_eq!(kept.len(), 1);
    assert_eq!(fs::read_to_string(&kept[0]).unwrap(), "an earlier lap");
}

#[test]
fn a_recording_that_cannot_be_kept_stops_the_start() {
    let dir = tempfile::tempdir().unwrap();
    let bench = bench(
        "",
        json!({"record_enabled": true, "record_path": dir.path()}),
    );
    bench.ready();
    assert_eq!(bench.client.start().unwrap_err().code, "recording_kept");
    assert!(!bench.commands().contains(&"start".to_owned()));
}

#[test]
fn a_late_window_gets_what_it_missed() {
    let bench = bench("", json!({"port": "COM5"}));
    bench.ready();
    let snapshot = bench.client.snapshot();
    let has = |name: &str| snapshot.events.iter().any(|event| event["event"] == name);
    assert!(has("link") && has("state") && has("settings"));
    assert!(snapshot
        .events
        .iter()
        .all(|event| event["seq"].as_u64().unwrap() <= snapshot.seq));
}
