//! The FootPedal Helper (macOS only, mac-helper/): adds the pedal's held
//! Shift, Control, Option and Command to keys from any keyboard. The app
//! drives it by running its executable with one argument and reading the one
//! JSON line it prints. On other systems the commands report "not available".

use std::path::{Path, PathBuf};

use serde::{Deserialize, Serialize};

pub const NOT_UNDERSTOOD: &str = "The helper gave an answer this app does not understand.";

#[derive(Debug, Default, Clone, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct HelperStatus {
    #[serde(default)]
    pub available: bool,
    pub enabled: bool,
    pub running: bool,
    pub input_monitoring: bool,
    pub accessibility: bool,
    pub pedal_seen: bool,
}

/// Where the helper lives inside the app bundle, from the app's own executable
/// (`FootPedal.app/Contents/MacOS/FootPedal`).
pub fn helper_executable(current_exe: &Path) -> PathBuf {
    let contents = current_exe.parent().and_then(Path::parent).unwrap_or(Path::new(""));
    contents.join("Library/LoginItems/FootPedal Helper.app/Contents/MacOS/FootPedalHelper")
}

/// One line of helper output → status, or the helper's own error text.
pub fn parse_status(line: &str) -> Result<HelperStatus, String> {
    let value: serde_json::Value = serde_json::from_str(line.trim()).map_err(|_| NOT_UNDERSTOOD.to_string())?;
    if let Some(err) = value.get("error").and_then(|e| e.as_str()) {
        return Err(err.to_string());
    }
    let mut s: HelperStatus = serde_json::from_value(value).map_err(|_| NOT_UNDERSTOOD.to_string())?;
    s.available = true;
    Ok(s)
}

/// The System Settings page for one of the two permissions.
pub fn settings_url(pane: &str) -> Result<&'static str, String> {
    match pane {
        "input-monitoring" => Ok("x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"),
        "accessibility" => Ok("x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"),
        _ => Err(format!("Internal error: unknown settings page \"{pane}\".")),
    }
}

/// Runs the helper with one argument. A copy of the app without the helper
/// (a development run) gives `available: false` instead of an error.
fn run_helper(arg: &str) -> Result<HelperStatus, String> {
    if !cfg!(target_os = "macos") {
        return Ok(HelperStatus::default());
    }
    let exe = std::env::current_exe().map_err(|e| format!("Internal error: {e}"))?;
    let helper = helper_executable(&exe);
    if !helper.is_file() {
        return Ok(HelperStatus::default());
    }
    let out = std::process::Command::new(&helper)
        .arg(arg)
        .output()
        .map_err(|e| format!("Could not start the FootPedal Helper: {e}."))?;
    let text = String::from_utf8_lossy(&out.stdout);
    parse_status(text.lines().last().unwrap_or(""))
}

async fn blocking<T: Send + 'static>(f: impl FnOnce() -> Result<T, String> + Send + 'static) -> Result<T, String> {
    tauri::async_runtime::spawn_blocking(f).await.map_err(|e| format!("Internal error: {e}"))?
}

#[tauri::command]
pub async fn helper_status() -> Result<HelperStatus, String> {
    blocking(|| run_helper("--status")).await
}

#[tauri::command]
pub async fn helper_set_enabled(on: bool) -> Result<HelperStatus, String> {
    blocking(move || run_helper(if on { "--enable" } else { "--disable" })).await
}

#[tauri::command]
pub async fn helper_request_permissions() -> Result<HelperStatus, String> {
    blocking(|| run_helper("--request-permissions")).await
}

#[tauri::command]
pub async fn helper_open_settings(pane: String) -> Result<(), String> {
    if !cfg!(target_os = "macos") {
        return Err("Only needed on a Mac.".into());
    }
    let url = settings_url(&pane)?;
    blocking(move || {
        let ok = std::process::Command::new("/usr/bin/open")
            .arg(url)
            .status()
            .map(|s| s.success())
            .unwrap_or(false);
        if ok { Ok(()) } else { Err("Could not open System Settings.".into()) }
    })
    .await
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::Path;

    const LINE: &str = r#"{"enabled":true,"running":false,"inputMonitoring":true,"accessibility":false,"pedalSeen":true}"#;

    #[test]
    fn parses_status_line() {
        let s = parse_status(LINE).unwrap();
        assert!(s.available && s.enabled && !s.running && s.input_monitoring && !s.accessibility && s.pedal_seen);
    }

    #[test]
    fn error_line_becomes_its_text() {
        assert_eq!(parse_status(r#"{"error":"macOS could not start the helper."}"#).unwrap_err(), "macOS could not start the helper.");
    }

    #[test]
    fn garbage_is_not_understood() {
        assert_eq!(parse_status("garbage").unwrap_err(), NOT_UNDERSTOOD);
        assert_eq!(parse_status("").unwrap_err(), NOT_UNDERSTOOD);
    }

    #[test]
    fn finds_helper_inside_app_bundle() {
        assert_eq!(
            helper_executable(Path::new("/A/FootPedal.app/Contents/MacOS/FootPedal")),
            Path::new("/A/FootPedal.app/Contents/Library/LoginItems/FootPedal Helper.app/Contents/MacOS/FootPedalHelper")
        );
    }

    #[test]
    fn settings_panes() {
        assert_eq!(settings_url("input-monitoring").unwrap(), "x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent");
        assert_eq!(settings_url("accessibility").unwrap(), "x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility");
        assert!(settings_url("camera").is_err());
    }
}
