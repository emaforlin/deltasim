//! The exporter truncates the recording file on every `start`, and the Companion starts
//! sessions on its own (at launch, and after the exporter died). So the previous recording
//! is moved aside first.

use std::fs;
use std::io;
use std::path::{Path, PathBuf};

use chrono::{DateTime, Local};

/// Renames `path` to `<name>-<date of its last write>.<extension>` and returns the new
/// path, or `None` if there was no recording there.
pub fn set_aside(path: &Path) -> io::Result<Option<PathBuf>> {
    let metadata = match fs::metadata(path) {
        Ok(metadata) => metadata,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(error) => return Err(error),
    };
    if !metadata.is_file() {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "it is not a file",
        ));
    }
    let written: DateTime<Local> = metadata.modified()?.into();
    let stamp = written.format("%Y%m%d-%H%M%S").to_string();
    let target = free_name(path, &stamp);
    fs::rename(path, &target)?;
    Ok(Some(target))
}

fn free_name(path: &Path, stamp: &str) -> PathBuf {
    let stem = path.file_stem().unwrap_or_default().to_string_lossy();
    let extension = path
        .extension()
        .map(|e| format!(".{}", e.to_string_lossy()))
        .unwrap_or_default();
    let named = |suffix: &str| path.with_file_name(format!("{stem}-{stamp}{suffix}{extension}"));
    let mut target = named("");
    let mut number = 2;
    while target.exists() {
        target = named(&format!("-{number}"));
        number += 1;
    }
    target
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn nothing_to_set_aside() {
        let dir = tempfile::tempdir().unwrap();
        assert_eq!(set_aside(&dir.path().join("lap.trec")).unwrap(), None);
    }

    #[test]
    fn never_overwrites_an_earlier_one() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("lap.trec");
        let when = std::time::SystemTime::now();
        let mut kept = Vec::new();
        for content in ["one", "two", "three"] {
            fs::write(&path, content).unwrap();
            fs::File::options()
                .write(true)
                .open(&path)
                .unwrap()
                .set_modified(when)
                .unwrap();
            kept.push((set_aside(&path).unwrap().unwrap(), content));
            assert!(!path.exists());
        }
        for (path, content) in kept {
            assert_eq!(fs::read_to_string(&path).unwrap(), content);
            assert_eq!(path.extension().unwrap(), "trec");
        }
    }

    #[test]
    fn a_directory_is_an_error() {
        let dir = tempfile::tempdir().unwrap();
        assert!(set_aside(dir.path()).is_err());
    }
}
