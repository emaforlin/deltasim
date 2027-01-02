//! What the window needs to draw itself: the events, numbered, and the last of each kind
//! for a window that loads after they were sent.

use std::collections::{BTreeMap, VecDeque};
use std::sync::Mutex;

use serde_json::{json, Value};

pub const LOG_LINES: usize = 500;

/// Gone with the process that sent them.
const OF_THE_PROCESS: [&str; 4] = ["state", "telemetry", "firmware", "progress"];

type Sink = Box<dyn Fn(&Value) + Send>;

/// `seq` is the number of the last event folded into it: a window skips the events it
/// receives with that number or a lower one.
#[derive(Debug, Clone)]
pub struct Snapshot {
    pub seq: u64,
    pub events: Vec<Value>,
}

pub struct View {
    inner: Mutex<Inner>,
}

struct Inner {
    seq: u64,
    last: BTreeMap<String, Value>,
    log: VecDeque<Value>,
    sink: Sink,
}

impl View {
    pub fn new(sink: Sink) -> Self {
        Self {
            inner: Mutex::new(Inner {
                seq: 0,
                last: BTreeMap::new(),
                log: VecDeque::new(),
                sink,
            }),
        }
    }

    /// Numbers `event`, keeps it and hands it to the sink, in that order for every thread:
    /// the sink runs under the lock and must not call back into the view.
    pub fn emit(&self, mut event: Value) {
        let Some(name) = event["event"].as_str().map(str::to_owned) else {
            return;
        };
        let mut inner = self.inner.lock().unwrap();
        inner.seq += 1;
        event["seq"] = json!(inner.seq);
        if name == "log" {
            event["time"] = json!(chrono::Local::now().timestamp_millis());
            inner.log.push_back(event.clone());
            if inner.log.len() > LOG_LINES {
                inner.log.pop_front();
            }
        } else {
            if name == "link" && event["status"] != "running" {
                inner
                    .last
                    .retain(|name, _| !OF_THE_PROCESS.contains(&name.as_str()));
            }
            inner.last.insert(name, event.clone());
        }
        (inner.sink)(&event);
    }

    /// The last event called `name`, if it still holds.
    pub fn last(&self, name: &str) -> Option<Value> {
        self.inner.lock().unwrap().last.get(name).cloned()
    }

    pub fn snapshot(&self) -> Snapshot {
        let inner = self.inner.lock().unwrap();
        let mut events: Vec<Value> = inner.last.values().chain(&inner.log).cloned().collect();
        events.sort_by_key(|event| event["seq"].as_u64());
        Snapshot {
            seq: inner.seq,
            events,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_snapshot_has_the_last_of_each_kind_in_order() {
        let view = View::new(Box::new(|_| {}));
        view.emit(json!({"event": "link", "status": "running"}));
        view.emit(json!({"event": "state", "running": false}));
        view.emit(json!({"event": "log", "level": "info", "text": "a"}));
        view.emit(json!({"event": "state", "running": true}));
        view.emit(json!({"event": "log", "level": "info", "text": "b"}));
        let snapshot = view.snapshot();
        assert_eq!(snapshot.seq, 5);
        let seqs: Vec<_> = snapshot
            .events
            .iter()
            .map(|e| e["seq"].as_u64().unwrap())
            .collect();
        assert_eq!(seqs, [1, 3, 4, 5]);
    }

    #[test]
    fn what_a_dead_process_said_is_dropped() {
        let view = View::new(Box::new(|_| {}));
        view.emit(json!({"event": "state", "running": true}));
        view.emit(json!({"event": "settings", "settings": {}}));
        view.emit(json!({"event": "link", "status": "restarting"}));
        assert!(view.last("state").is_none());
        assert!(view.last("settings").is_some());
    }

    #[test]
    fn the_log_is_bounded() {
        let view = View::new(Box::new(|_| {}));
        for i in 0..LOG_LINES + 10 {
            view.emit(json!({"event": "log", "level": "info", "text": i.to_string()}));
        }
        let events = view.snapshot().events;
        assert_eq!(events.len(), LOG_LINES);
        assert_eq!(events[0]["text"], "10");
    }
}
