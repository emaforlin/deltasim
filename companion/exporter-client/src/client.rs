//! The child process: starting it, requests and answers, restarting and ending it.

use std::collections::HashMap;
use std::fmt;
use std::io::{self, BufRead, BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::mpsc::{self, Receiver, RecvTimeoutError, Sender};
use std::sync::{Arc, Condvar, Mutex};
use std::thread::{self, JoinHandle};
use std::time::{Duration, Instant};

use serde_json::{json, Value};

use crate::dash_command::{CaptureTarget, DashCommand};
use crate::log_file::LogFile;
use crate::recording;
use crate::view::{Snapshot, View};

/// The `protocol` of `hello` this client speaks.
pub const IPC_PROTOCOL: u64 = 1;

/// How often the process is checked besides waiting for its output to end.
const POLL: Duration = Duration::from_millis(100);

pub struct Options {
    pub exe: PathBuf,
    /// After `--ipc`.
    pub args: Vec<String>,
    pub log: LogFile,
    pub timing: Timing,
}

pub struct Timing {
    /// For `hello`, and for each answer.
    pub answer: Duration,
    /// Waits before each restart; the last one repeats.
    pub backoff: Vec<Duration>,
    /// A process that lived this long starts the waits over.
    pub stable: Duration,
    /// From `quit` to killing it.
    pub quit: Duration,
}

impl Default for Timing {
    fn default() -> Self {
        Self {
            answer: Duration::from_secs(10),
            backoff: [1, 2, 5, 10, 30].map(Duration::from_secs).to_vec(),
            stable: Duration::from_secs(60),
            quit: Duration::from_secs(5),
        }
    }
}

/// `code` is the exporter's, or `not_connected`, `timeout`, `recording_kept`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RequestError {
    pub code: String,
    pub message: String,
}

impl RequestError {
    fn new(code: &str, message: impl Into<String>) -> Self {
        Self {
            code: code.to_owned(),
            message: message.into(),
        }
    }

    fn not_connected() -> Self {
        Self::new("not_connected", "The exporter is not running.")
    }
}

impl fmt::Display for RequestError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} ({})", self.message, self.code)
    }
}

impl std::error::Error for RequestError {}

type Answer = Result<Value, RequestError>;

/// What the supervisor of one process waits for.
enum Notice {
    Hello(Value),
    OutputEnded,
    Quit,
}

#[derive(Default)]
struct State {
    /// Present once `hello` was accepted, until the process ends.
    stdin: Option<ChildStdin>,
    next_id: u32,
    pending: HashMap<u32, Sender<Answer>>,
    supervisor: Option<Sender<Notice>>,
    /// The user wants a session: a restarted exporter starts one again.
    streaming: bool,
    quitting: bool,
}

struct Shared {
    options: Options,
    view: View,
    state: Mutex<State>,
    quitting: Condvar,
    /// Held by what takes several requests (start and stop), so they do not mix.
    session: Mutex<()>,
}

pub struct Client {
    shared: Arc<Shared>,
    supervisor: Mutex<Option<JoinHandle<()>>>,
}

impl Client {
    /// Starts the exporter and keeps it running until `quit`. `sink` gets every event, in
    /// order, from several threads; it must not call the client.
    ///
    /// Besides the exporter's own events there are two:
    /// `{"event":"link","status":..,"message":..}`, with `status` one of `starting`,
    /// `running`, `restarting`, `failed` (it will not be tried again) and `ended`; and
    /// `{"event":"start_error","message":..}`, for a session the client started by itself,
    /// null once one starts.
    pub fn launch(options: Options, sink: impl Fn(&Value) + Send + 'static) -> Self {
        let shared = Arc::new(Shared {
            options,
            view: View::new(Box::new(sink)),
            state: Mutex::default(),
            quitting: Condvar::new(),
            session: Mutex::new(()),
        });
        let supervisor = thread::spawn({
            let shared = shared.clone();
            move || shared.supervise()
        });
        Self {
            shared,
            supervisor: Mutex::new(Some(supervisor)),
        }
    }

    pub fn snapshot(&self) -> Snapshot {
        self.shared.view.snapshot()
    }

    pub fn log_dir(&self) -> &Path {
        self.shared.options.log.dir()
    }

    /// Starts a session with the saved settings. An earlier recording is kept.
    pub fn start(&self) -> Result<(), RequestError> {
        self.shared.start_session()
    }

    pub fn stop(&self) -> Result<(), RequestError> {
        let _session = self.shared.session.lock().unwrap();
        // First, so that an exporter that dies meanwhile is not started streaming.
        let before = std::mem::replace(&mut self.shared.state.lock().unwrap().streaming, false);
        let answer = self.shared.request(json!({"cmd": "stop"}));
        if answer.as_ref().is_err_and(|error| error.code == "busy") {
            self.shared.state.lock().unwrap().streaming = before;
        }
        answer.map(drop)
    }

    /// Changes only the members given. @return all the settings, which are also emitted.
    pub fn set_settings(&self, patch: Value) -> Answer {
        let answer = self
            .shared
            .request(json!({"cmd": "set_settings", "settings": patch}));
        match answer {
            Ok(reply) => Ok(self.shared.emit_settings(&reply)),
            Err(error) => {
                if error.code == "save_failed" {
                    // Not saved, but changed in memory, and the next start uses it: the
                    // window must show what the exporter has, not what the file has.
                    if let Ok(reply) = self.shared.request(json!({"cmd": "get_settings"})) {
                        self.shared.emit_settings(&reply);
                    }
                }
                Err(error)
            }
        }
    }

    /// `[{"port":"COM5","description":".."}]`
    pub fn list_ports(&self) -> Answer {
        Ok(self.shared.request(json!({"cmd": "list_ports"}))?["ports"].take())
    }

    /// `[{"id":0,"name":".."}]`
    pub fn list_joysticks(&self) -> Answer {
        Ok(self.shared.request(json!({"cmd": "list_joysticks"}))?["joysticks"].take())
    }

    /// Sends the dash a command; the session has to be running.
    pub fn send(&self, command: &DashCommand) -> Result<(), RequestError> {
        self.shared
            .request(json!({"cmd": "send", "line": command.line()}))
            .map(drop)
    }

    /// Waits for the next press; it comes later, as a `captured` event.
    pub fn capture(&self, target: CaptureTarget) -> Result<(), RequestError> {
        let target = match target {
            CaptureTarget::Key => "key",
            CaptureTarget::Button => "button",
        };
        self.shared
            .request(json!({"cmd": "capture", "target": target}))
            .map(drop)
    }

    /// Ends a capture as cancelled; fine when none runs.
    pub fn cancel_capture(&self) -> Result<(), RequestError> {
        self.shared
            .request(json!({"cmd": "cancel_capture"}))
            .map(drop)
    }

    /// Ends the exporter and waits for it: for `Timing::quit` at most, unless it is sending
    /// a firmware image, which is never cut.
    pub fn quit(&self) {
        {
            let mut state = self.shared.state.lock().unwrap();
            state.quitting = true;
            if let Some(supervisor) = &state.supervisor {
                let _ = supervisor.send(Notice::Quit);
            }
            state.fail_pending();
        }
        self.shared.quitting.notify_all();
        if let Some(supervisor) = self.supervisor.lock().unwrap().take() {
            let _ = supervisor.join();
        }
    }
}

impl Drop for Client {
    fn drop(&mut self) {
        self.quit();
    }
}

impl State {
    fn fail_pending(&mut self) {
        for (_, answer) in self.pending.drain() {
            let _ = answer.send(Err(RequestError::not_connected()));
        }
    }
}

impl Shared {
    fn request(&self, mut command: Value) -> Answer {
        let (answer, answered) = mpsc::channel();
        let id = {
            let mut state = self.state.lock().unwrap();
            if state.quitting {
                return Err(RequestError::not_connected());
            }
            let id = state.next_id;
            state.next_id = (id + 1) % (i32::MAX as u32);
            command["id"] = json!(id);
            let stdin = state
                .stdin
                .as_mut()
                .ok_or_else(RequestError::not_connected)?;
            if stdin.write_all(format!("{command}\n").as_bytes()).is_err() {
                return Err(RequestError::not_connected());
            }
            state.pending.insert(id, answer);
            id
        };
        answered
            .recv_timeout(self.options.timing.answer)
            .unwrap_or_else(|_| {
                self.state.lock().unwrap().pending.remove(&id);
                Err(RequestError::new("timeout", "The exporter did not answer."))
            })
    }

    fn emit_settings(&self, reply: &Value) -> Value {
        let settings = reply["settings"].clone();
        self.view
            .emit(json!({"event": "settings", "settings": settings}));
        settings
    }

    fn start_session(&self) -> Result<(), RequestError> {
        let _session = self.session.lock().unwrap();
        if self
            .view
            .last("state")
            .is_some_and(|state| state["running"] == true)
        {
            // `start` would restart it by itself, but it holds the recording open.
            self.request(json!({"cmd": "stop"}))?;
        }
        let mut reply = self.request(json!({"cmd": "get_settings"}))?;
        let settings = reply["settings"].take();
        let path = settings["record_path"].as_str().unwrap_or_default();
        if settings["record_enabled"] == true && !path.is_empty() {
            match recording::set_aside(Path::new(path)) {
                Ok(None) => {}
                Ok(Some(kept)) => {
                    self.say(
                        "info",
                        &format!("The previous recording is now {}", kept.display()),
                    );
                }
                Err(error) => {
                    let message =
                        format!("The previous recording, {path}, could not be renamed: {error}");
                    return Err(RequestError::new("recording_kept", message));
                }
            }
        }
        self.request(json!({"cmd": "start"}))?;
        self.state.lock().unwrap().streaming = true;
        self.view
            .emit(json!({"event": "start_error", "message": null}));
        Ok(())
    }

    /// A line of the Companion's own, in the window's log and in the file.
    fn say(&self, level: &str, text: &str) {
        self.options.log.write("companion", text);
        self.view
            .emit(json!({"event": "log", "level": level, "text": text}));
    }

    fn link(&self, status: &str, message: Option<&str>) {
        self.view
            .emit(json!({"event": "link", "status": status, "message": message}));
    }

    /* ── The supervisor thread ─────────────────────────────────────────────── */

    fn supervise(self: Arc<Self>) {
        let mut failures = 0;
        let mut first = true;
        loop {
            self.link("starting", None);
            let began = Instant::now();
            let end = self.run_once(&mut first);
            let why = match end {
                End::Quit => break,
                End::Incompatible(why) => {
                    self.say("error", &why);
                    self.link("failed", Some(&why));
                    return;
                }
                End::Died(why) => why,
            };
            if began.elapsed() >= self.options.timing.stable {
                failures = 0;
            }
            let backoff = &self.options.timing.backoff;
            let wait = backoff[failures.min(backoff.len() - 1)];
            failures += 1;
            self.say(
                "error",
                &format!("{why} Restarting it in {} s.", wait.as_secs()),
            );
            self.link("restarting", Some(&why));

            let state = self.state.lock().unwrap();
            let (state, _) = self
                .quitting
                .wait_timeout_while(state, wait, |state| !state.quitting)
                .unwrap();
            if state.quitting {
                break;
            }
        }
        self.link("ended", None);
    }

    fn run_once(self: &Arc<Self>, first: &mut bool) -> End {
        let mut child = match self.spawn() {
            Ok(child) => child,
            Err(error) => {
                let exe = self.options.exe.display();
                return End::Died(format!(
                    "The exporter ({exe}) could not be started: {error}."
                ));
            }
        };
        let (notify, notices) = mpsc::channel();
        let stdin = child.stdin.take();
        self.read_output(child.stdout.take().unwrap(), notify.clone());
        self.read_errors(child.stderr.take().unwrap());
        {
            let mut state = self.state.lock().unwrap();
            state.supervisor = Some(notify);
            if state.quitting {
                drop(state);
                drop(stdin);
                return self.finish(child, &notices);
            }
        }

        match self.wait(&mut child, &notices, Some(self.options.timing.answer)) {
            Waited::Notice(Notice::Hello(hello)) => {
                if hello["protocol"] != IPC_PROTOCOL {
                    let _ = child.kill();
                    let _ = child.wait();
                    return End::Incompatible(format!(
                        "This exporter speaks version {} of the Companion's messages, not {IPC_PROTOCOL}. \
                         Install the exporter and the Companion of the same version.",
                        hello["protocol"]
                    ));
                }
            }
            Waited::Notice(Notice::Quit) => {
                drop(stdin);
                return self.finish(child, &notices);
            }
            Waited::Notice(Notice::OutputEnded) | Waited::Exited => return self.died(child),
            Waited::TimedOut => {
                let _ = child.kill();
                let _ = child.wait();
                return End::Died("The exporter started but said nothing.".to_owned());
            }
        }
        self.state.lock().unwrap().stdin = stdin;
        self.link("running", None);

        // On its own thread: this one must see the process die, or a quit, meanwhile.
        let launch = std::mem::replace(first, false);
        let begin = thread::spawn({
            let shared = self.clone();
            move || shared.begin(launch)
        });

        let end = loop {
            match self.wait(&mut child, &notices, None) {
                Waited::Notice(Notice::Hello(_)) | Waited::TimedOut => {}
                Waited::Notice(Notice::Quit) => break self.finish(child, &notices),
                Waited::Notice(Notice::OutputEnded) | Waited::Exited => break self.died(child),
            }
        };
        let _ = begin.join();
        end
    }

    /// The first requests to a process: the settings for the window, and a session if the
    /// user wants one at launch or had one when the last process died.
    fn begin(&self, launch: bool) {
        let Some(settings) = self.first_settings() else {
            return;
        };
        let wanted = self.state.lock().unwrap().streaming;
        if !wanted && !(launch && settings["autostart_streaming"] == true) {
            return;
        }
        if let Err(error) = self.start_session() {
            if error.code != "not_connected" {
                self.say(
                    "error",
                    &format!("Could not start streaming: {}", error.message),
                );
                self.view
                    .emit(json!({"event": "start_error", "message": error.message}));
            }
        }
    }

    /// Without the settings the window can do nothing, so a `get_settings` that times out is
    /// sent again, as long as the process lives; each try waits `Timing::answer`. The first
    /// failure is told in the window's log.
    fn first_settings(&self) -> Option<Value> {
        let mut told = false;
        loop {
            let error = match self.request(json!({"cmd": "get_settings"})) {
                Ok(reply) => return Some(self.emit_settings(&reply)),
                Err(error) if error.code == "not_connected" => return None,
                Err(error) => error,
            };
            if !told {
                self.say(
                    "error",
                    &format!("Could not read the exporter's settings: {}", error.message),
                );
                told = true;
            }
            if error.code != "timeout" {
                return None;
            }
        }
    }

    fn spawn(&self) -> io::Result<Child> {
        let mut command = Command::new(&self.options.exe);
        command
            .arg("--ipc")
            .args(&self.options.args)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped());
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            const CREATE_NO_WINDOW: u32 = 0x0800_0000;
            command.creation_flags(CREATE_NO_WINDOW);
        }
        command.spawn()
    }

    /// The process's own exit counts as well as the end of its output: another program
    /// started at the same moment can hold a copy of the pipe open.
    fn wait(
        &self,
        child: &mut Child,
        notices: &Receiver<Notice>,
        limit: Option<Duration>,
    ) -> Waited {
        let began = Instant::now();
        loop {
            match notices.recv_timeout(POLL) {
                Ok(notice) => return Waited::Notice(notice),
                Err(RecvTimeoutError::Disconnected) => return Waited::Exited,
                Err(RecvTimeoutError::Timeout) => {}
            }
            if !matches!(child.try_wait(), Ok(None)) {
                // What it said last may still be on its way.
                return notices.try_recv().map_or(Waited::Exited, Waited::Notice);
            }
            if limit.is_some_and(|limit| began.elapsed() >= limit) {
                return Waited::TimedOut;
            }
        }
    }

    /// Its output ended, or it did. One that closed its output and stays is of no use.
    fn died(&self, mut child: Child) -> End {
        self.disconnect();
        if !wait_exit(&mut child, Duration::from_secs(1)) {
            let _ = child.kill();
        }
        match child.wait() {
            Ok(status) => End::Died(format!("The exporter stopped ({status}).")),
            Err(error) => End::Died(format!("The exporter was lost: {error}.")),
        }
    }

    /// Ends the process for a `quit`.
    fn finish(&self, mut child: Child, notices: &Receiver<Notice>) -> End {
        // Read before the link is cut: what it is doing decides whether it may be killed.
        if let Some(mut stdin) = self.state.lock().unwrap().stdin.take() {
            let _ = stdin.write_all(b"{\"cmd\":\"quit\"}\n");
        } // closed here, which means quit as well
        let began = Instant::now();
        let killed = loop {
            if !matches!(child.try_wait(), Ok(None)) {
                break false;
            }
            let sending = self
                .view
                .last("firmware")
                .is_some_and(|f| f["phase"] == "sending");
            if began.elapsed() >= self.options.timing.quit && !sending {
                let _ = child.kill();
                break true;
            }
            let _ = notices.recv_timeout(POLL);
        };
        let status = child.wait();
        self.disconnect();
        let how = if killed {
            "did not quit in time and was killed"
        } else {
            "quit"
        };
        let status = status.map_or_else(|error| error.to_string(), |status| status.to_string());
        self.options
            .log
            .write("companion", &format!("The exporter {how} ({status})."));
        End::Quit
    }

    fn disconnect(&self) {
        let mut state = self.state.lock().unwrap();
        state.stdin = None;
        state.supervisor = None;
        state.fail_pending();
    }

    /* ── The reader threads ────────────────────────────────────────────────── */

    /// Never waits for the window or for a request, so the exporter never blocks on a full
    /// pipe. Ends with the process.
    fn read_output(self: &Arc<Self>, output: impl Read + Send + 'static, notify: Sender<Notice>) {
        let shared = self.clone();
        thread::spawn(move || {
            for_each_line(output, |line| shared.receive(line, &notify));
            let _ = notify.send(Notice::OutputEnded);
        });
    }

    fn read_errors(self: &Arc<Self>, errors: impl Read + Send + 'static) {
        let shared = self.clone();
        thread::spawn(move || {
            for_each_line(errors, |line| shared.options.log.write("stderr", line));
        });
    }

    fn receive(&self, line: &str, notify: &Sender<Notice>) {
        let message: Value = serde_json::from_str(line).unwrap_or_default();
        let Some(event) = message["event"].as_str() else {
            self.options.log.write(
                "companion",
                &format!("Not a message of the exporter: {line}"),
            );
            return;
        };
        match event {
            "reply" | "error" => self.receive_answer(message),
            "hello" => {
                let _ = notify.send(Notice::Hello(message));
            }
            "log" => {
                let level = message["level"].as_str().unwrap_or("info");
                let text = message["text"].as_str().unwrap_or_default();
                self.options.log.write(&format!("exporter {level}"), text);
                self.view.emit(message);
            }
            _ => self.view.emit(message),
        }
    }

    fn receive_answer(&self, message: Value) {
        let id = message["id"].as_u64().and_then(|id| u32::try_from(id).ok());
        let waiting = id.and_then(|id| self.state.lock().unwrap().pending.remove(&id));
        let Some(waiting) = waiting else {
            // The reply to `quit`, or one that came after its timeout.
            if message["event"] == "error" {
                self.options.log.write(
                    "companion",
                    &format!("Nobody waits for this answer: {message}"),
                );
            }
            return;
        };
        let _ = waiting.send(if message["event"] == "reply" {
            Ok(message)
        } else {
            Err(RequestError::new(
                message["code"].as_str().unwrap_or("unknown"),
                message["message"]
                    .as_str()
                    .unwrap_or("The exporter refused."),
            ))
        });
    }
}

enum Waited {
    Notice(Notice),
    Exited,
    TimedOut,
}

/// How one process ended.
enum End {
    Quit,
    Died(String),
    Incompatible(String),
}

fn wait_exit(child: &mut Child, limit: Duration) -> bool {
    let began = Instant::now();
    while matches!(child.try_wait(), Ok(None)) {
        if began.elapsed() >= limit {
            return false;
        }
        thread::sleep(Duration::from_millis(10));
    }
    true
}

fn for_each_line(input: impl Read, mut each: impl FnMut(&str)) {
    let mut input = BufReader::new(input);
    let mut bytes = Vec::new();
    while matches!(input.read_until(b'\n', &mut bytes), Ok(n) if n > 0) {
        let line = String::from_utf8_lossy(&bytes);
        let line = line.trim_end();
        if !line.is_empty() {
            each(line);
        }
        bytes.clear();
    }
}
