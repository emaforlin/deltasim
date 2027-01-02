//! The Companion's log on disk: `companion.log`, and `companion.1.log` (the newest) to
//! `companion.4.log`.

use std::fs::{self, File, OpenOptions};
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::sync::Mutex;

const MAX_BYTES: u64 = 1024 * 1024;
const FILES: u32 = 5;

pub struct LogFile {
    dir: PathBuf,
    max_bytes: u64,
    open: Mutex<Option<(File, u64)>>,
}

impl LogFile {
    /// Creates `dir`. A log that cannot be written is not a reason to stop: `write` drops
    /// the lines then.
    pub fn new(dir: impl Into<PathBuf>) -> Self {
        Self::with_max_bytes(dir, MAX_BYTES)
    }

    fn with_max_bytes(dir: impl Into<PathBuf>, max_bytes: u64) -> Self {
        let dir = dir.into();
        let open = Self::open(&dir).ok();
        Self {
            dir,
            max_bytes,
            open: Mutex::new(open),
        }
    }

    pub fn dir(&self) -> &Path {
        &self.dir
    }

    pub fn write(&self, source: &str, text: &str) {
        let stamp = chrono::Local::now().format("%Y-%m-%d %H:%M:%S%.3f");
        let line = format!("{stamp} [{source}] {}\n", text.trim_end());
        let mut open = self.open.lock().unwrap();
        if open
            .as_ref()
            .is_some_and(|(_, size)| *size + line.len() as u64 > self.max_bytes)
        {
            *open = None; // Windows does not rename an open file
            self.rotate();
        }
        if open.is_none() {
            *open = Self::open(&self.dir).ok();
        }
        if let Some((file, size)) = open.as_mut() {
            if file.write_all(line.as_bytes()).is_ok() {
                *size += line.len() as u64;
            }
        }
    }

    fn open(dir: &Path) -> io::Result<(File, u64)> {
        fs::create_dir_all(dir)?;
        let file = OpenOptions::new()
            .create(true)
            .append(true)
            .open(dir.join("companion.log"))?;
        let size = file.metadata()?.len();
        Ok((file, size))
    }

    fn path(&self, number: u32) -> PathBuf {
        match number {
            0 => self.dir.join("companion.log"),
            n => self.dir.join(format!("companion.{n}.log")),
        }
    }

    fn rotate(&self) {
        for number in (0..FILES - 1).rev() {
            let _ = fs::rename(self.path(number), self.path(number + 1));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rotates_and_keeps_five_files() {
        let dir = tempfile::tempdir().unwrap();
        let log = LogFile::with_max_bytes(dir.path().join("logs"), 100);
        for i in 0..20 {
            log.write("test", &format!("line {i} {}", "x".repeat(50)));
        }
        let mut names: Vec<_> = fs::read_dir(log.dir())
            .unwrap()
            .map(|entry| entry.unwrap().file_name().into_string().unwrap())
            .collect();
        names.sort();
        assert_eq!(
            names,
            [
                "companion.1.log",
                "companion.2.log",
                "companion.3.log",
                "companion.4.log",
                "companion.log"
            ]
        );
        let newest = fs::read_to_string(log.dir().join("companion.log")).unwrap();
        let previous = fs::read_to_string(log.dir().join("companion.1.log")).unwrap();
        assert!(newest.contains("line 19 ") && previous.contains("line 18 "));
    }

    #[test]
    fn appends_to_the_log_of_the_last_run() {
        let dir = tempfile::tempdir().unwrap();
        LogFile::new(dir.path()).write("test", "first run");
        LogFile::new(dir.path()).write("test", "second run\r\n");
        let text = fs::read_to_string(dir.path().join("companion.log")).unwrap();
        assert!(text.contains("first run\n") && text.ends_with("[test] second run\n"));
    }
}
