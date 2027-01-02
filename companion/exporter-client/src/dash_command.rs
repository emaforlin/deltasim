//! The commands the window may send the dash, as the exporter's console takes them.
//!
//! A closed list: `send` also accepts `update-fw <file>`, which the window must not reach.

use serde::Deserialize;

/// `{"do":"page","index":2}`. Sending firmware is not one of them.
#[derive(Debug, Clone, PartialEq, Eq, Deserialize)]
#[serde(tag = "do", rename_all = "snake_case")]
pub enum DashCommand {
    NextPage,
    PreviousPage,
    Page { index: u8 },
    Skin { name: String },
    ReloadSkin,
    Backlight { on: bool },
    Overlay { mode: OverlayMode },
    Reboot,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum OverlayMode {
    Show,
    Hide,
    Toggle,
}

impl DashCommand {
    pub(crate) fn line(&self) -> String {
        match self {
            Self::NextPage => "next".to_owned(),
            Self::PreviousPage => "prev".to_owned(),
            Self::Page { index } => format!("page {index}"),
            Self::Skin { name } => format!("skin {name}"),
            Self::ReloadSkin => "reload".to_owned(),
            Self::Backlight { on: true } => "backlight on".to_owned(),
            Self::Backlight { on: false } => "backlight off".to_owned(),
            Self::Overlay { mode } => match mode {
                OverlayMode::Show => "overlay show".to_owned(),
                OverlayMode::Hide => "overlay hide".to_owned(),
                OverlayMode::Toggle => "overlay toggle".to_owned(),
            },
            Self::Reboot => "reboot".to_owned(),
        }
    }
}

/// What `capture` waits for.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum CaptureTarget {
    Key,
    Button,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn each_command_has_its_console_line() {
        for (json, line) in [
            (r#"{"do":"next_page"}"#, "next"),
            (r#"{"do":"previous_page"}"#, "prev"),
            (r#"{"do":"page","index":0}"#, "page 0"),
            (r#"{"do":"page","index":255}"#, "page 255"),
            (r#"{"do":"skin","name":"gt3"}"#, "skin gt3"),
            (r#"{"do":"reload_skin"}"#, "reload"),
            (r#"{"do":"backlight","on":true}"#, "backlight on"),
            (r#"{"do":"backlight","on":false}"#, "backlight off"),
            (r#"{"do":"overlay","mode":"show"}"#, "overlay show"),
            (r#"{"do":"overlay","mode":"hide"}"#, "overlay hide"),
            (r#"{"do":"overlay","mode":"toggle"}"#, "overlay toggle"),
            (r#"{"do":"reboot"}"#, "reboot"),
        ] {
            let command: DashCommand = serde_json::from_str(json).unwrap();
            assert_eq!(command.line(), line, "{json}");
        }
    }

    #[test]
    fn nothing_else_is_a_command() {
        for json in [
            r#"{"do":"update_fw","path":"x"}"#,
            r#"{"do":"page","index":256}"#,
            r#""next""#,
        ] {
            assert!(serde_json::from_str::<DashCommand>(json).is_err(), "{json}");
        }
    }
}
