//! Runs `telemetry_exporter --ipc` as a child process and talks to it.
//!
//! The messages are `docs/architecture/exporter-ipc.md`; how this side behaves is
//! `docs/architecture/companion.md`. Nothing here knows about Tauri, so the tests run on
//! any desktop, against a fake exporter.

mod client;
mod dash_command;
mod log_file;
mod recording;
mod view;

pub use client::{Client, Options, RequestError, Timing, IPC_PROTOCOL};
pub use dash_command::{CaptureTarget, DashCommand, OverlayMode};
pub use log_file::LogFile;
pub use view::{Snapshot, LOG_LINES};
