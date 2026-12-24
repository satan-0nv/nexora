//! The window of NEXORA Antivirus. It decides nothing: it shows what
//! nexora-antivirus and nexora-shield say, and passes on what the person chooses.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod orders;

use serde::Serialize;
use std::io::{BufRead, BufReader};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::Mutex;
use tauri::{AppHandle, Emitter, LogicalSize, Manager, RunEvent, State, WebviewWindow};
use tauri_plugin_dialog::DialogExt;

#[derive(Default)]
struct Scan {
    process: Mutex<Option<u32>>,
}

#[derive(Serialize)]
struct Answer {
    code: i32,
    out: String,
    err: String,
}

fn address(path: &Path) -> String {
    #[cfg(unix)]
    {
        use std::os::unix::ffi::OsStrExt;
        orders::uri(path.as_os_str().as_bytes())
    }
    #[cfg(not(unix))]
    orders::uri(path.to_string_lossy().as_bytes())
}

/// Starts one of the allowed programs and waits for its answer.
#[tauri::command]
async fn order(name: String, values: Vec<String>) -> Result<Answer, String> {
    let words = orders::command(&name, &values).ok_or("Ordre refusé.")?;
    tauri::async_runtime::spawn_blocking(move || {
        let done = Command::new(&words[0]).args(&words[1..]).stdin(Stdio::null()).output().map_err(|error| error.to_string())?;
        Ok(Answer {
            code: done.status.code().unwrap_or(1),
            out: String::from_utf8_lossy(&done.stdout).into(),
            err: String::from_utf8_lossy(&done.stderr).into(),
        })
    })
    .await
    .map_err(|error| error.to_string())?
}

/// Reads files for viruses. The page receives each line as soon as it is written.
#[tauri::command]
async fn scan(app: AppHandle, kind: String, files: Vec<String>) -> Result<i32, String> {
    let words = orders::scan(&kind, &files).ok_or("Analyse refusée.")?;
    tauri::async_runtime::spawn_blocking(move || {
        let state: State<Scan> = app.state();
        let mut child = {
            let mut process = state.process.lock().unwrap();
            if process.is_some() {
                return Err("Une analyse est déjà en cours.".into());
            }
            let mut command = Command::new(&words[0]);
            command.args(&words[1..]).stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null());
            let child = command.spawn().map_err(|error| error.to_string())?;
            *process = Some(child.id());
            child
        };
        for line in BufReader::new(child.stdout.take().unwrap()).split(b'\n').map_while(Result::ok) {
            let _ = app.emit("scan", String::from_utf8_lossy(&line));
        }
        // Forgotten before it is collected: its number cannot serve again until then.
        *state.process.lock().unwrap() = None;
        child.wait().map(|status| status.code().unwrap_or(-1)).map_err(|error| error.to_string())
    })
    .await
    .map_err(|error| error.to_string())?
}

fn stop_scan(state: &Scan) {
    #[cfg(unix)]
    if let Some(pid) = *state.process.lock().unwrap() {
        // Nobody has collected it yet, so this number is still its own.
        unsafe { libc::kill(pid as i32, libc::SIGTERM) };
    }
    #[cfg(not(unix))]
    let _ = state;
}

#[tauri::command]
fn cancel(state: State<Scan>) {
    stop_scan(&state);
}

/// Lets the person choose what to scan, with the dialog of the system.
#[tauri::command]
async fn choose(app: AppHandle, folder: bool) -> Vec<String> {
    let dialog = app.dialog().file();
    let chosen = if folder {
        dialog.set_title("Dossier ou clé à analyser").blocking_pick_folder().map(|item| vec![item])
    } else {
        dialog.set_title("Fichiers à analyser").blocking_pick_files()
    };
    chosen.unwrap_or_default().into_iter().filter_map(|item| item.into_path().ok()).map(|path| address(&path)).collect()
}

fn existing(here: &Path, names: impl Iterator<Item = PathBuf>) -> Vec<String> {
    names.map(|name| here.join(name)).filter(|path| path.exists()).map(|path| address(&path)).collect()
}

/// What the file manager gave: "nexora-antivirus-app FILE...".
#[tauri::command]
fn given() -> Vec<String> {
    existing(&std::env::current_dir().unwrap_or_default(), std::env::args_os().skip(1).map(PathBuf::from))
}

/// Never larger than the screen: the panels and the title need room too on a
/// 1366 x 768 laptop.
fn fit(window: &WebviewWindow, wide: f64, high: f64) -> tauri::Result<()> {
    let screen = match window.primary_monitor()? {
        Some(screen) => Some(screen),
        None => window.available_monitors()?.into_iter().next(),
    };
    if let Some(screen) = screen {
        let room = screen.size().to_logical::<f64>(screen.scale_factor());
        window.set_size(LogicalSize::new(wide.min(room.width * 0.94), high.min(room.height * 0.86)))?;
    }
    Ok(())
}

fn main() {
    // On NVIDIA cards, the fast path of WebKit shows an empty window.
    #[cfg(target_os = "linux")]
    if std::env::var_os("WEBKIT_DISABLE_DMABUF_RENDERER").is_none() {
        std::env::set_var("WEBKIT_DISABLE_DMABUF_RENDERER", "1");
    }
    tauri::Builder::default()
        // First of all: a second window would not know what the first one is doing.
        .plugin(tauri_plugin_single_instance::init(|app, names, here| {
            let files = existing(Path::new(&here), names.into_iter().skip(1).map(PathBuf::from));
            let _ = app.emit("given", files);
            if let Some(window) = app.get_webview_window("main") {
                let _ = window.unminimize();
                let _ = window.set_focus();
            }
        }))
        .plugin(tauri_plugin_dialog::init())
        .manage(Scan::default())
        .invoke_handler(tauri::generate_handler![order, scan, cancel, choose, given])
        .build(tauri::generate_context!())
        .expect("the window could not open")
        .run(|app, event| {
            if let RunEvent::Ready = event {
                if let Some(window) = app.get_webview_window("main") {
                    // Too large is better than not shown.
                    let wanted = &app.config().app.windows[0];
                    let _ = fit(&window, wanted.width, wanted.height);
                    let _ = window.show();
                }
            }
            // A scan that nobody looks at any more would only heat the PC.
            if let RunEvent::Exit = event {
                stop_scan(&app.state::<Scan>());
            }
        });
}
