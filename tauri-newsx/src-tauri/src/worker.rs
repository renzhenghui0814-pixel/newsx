use serde_json::Value;
use std::{
    io::{BufRead, BufReader, Write},
    os::windows::process::CommandExt,
    process::{Child, ChildStdin, Command, Stdio},
    sync::Mutex,
    time::Duration,
};
use tauri::{AppHandle, Manager};

use crate::{market_update, state::Config};

#[derive(Default)]
pub struct Worker(Mutex<Option<Process>>);

struct Process {
    input: Option<ChildStdin>,
    child: Child,
}

impl Drop for Process {
    fn drop(&mut self) {
        self.input.take();
        for _ in 0..20 {
            if matches!(self.child.try_wait(), Ok(Some(_))) {
                return;
            }
            std::thread::sleep(Duration::from_millis(25));
        }
        let _ = self.child.kill();
        let _ = self.child.wait();
    }
}

impl Worker {
    pub fn configure(&self, app: &AppHandle, config: &Config) -> Result<(), String> {
        let mut slot = self.0.lock().map_err(|e| e.to_string())?;
        if config.tora_front.is_empty() {
            slot.take();
            return Ok(());
        }
        if slot.is_none() {
            let executable = std::env::current_exe()
                .map_err(|e| e.to_string())?
                .with_file_name("worker")
                .join("newsx-worker.exe");
            let mut child = Command::new(&executable)
                .current_dir(crate::state::data_dir())
                .creation_flags(0x08000000)
                .stdin(Stdio::piped())
                .stdout(Stdio::piped())
                .stderr(Stdio::null())
                .spawn()
                .map_err(|e| format!("无法启动 {}：{e}", executable.display()))?;
            let pid = child.id();
            let output = child.stdout.take().expect("piped stdout");
            let input = child.stdin.take();
            *slot = Some(Process { input, child });
            let app = app.clone();
            std::thread::spawn(move || {
                for line in BufReader::new(output).lines().map_while(Result::ok) {
                    if let Ok(packet) = serde_json::from_str::<Value>(&line) {
                        market_update(&app, packet);
                    }
                }
                let worker = app.state::<Self>();
                let mut slot = worker.0.lock().unwrap();
                if slot.as_ref().is_some_and(|p| p.child.id() == pid) {
                    slot.take();
                    market_update(&app, serde_json::json!({"status":"worker-exited"}));
                }
            });
        }
        let symbols = config
            .symbols
            .iter()
            .map(|row| row.symbol.as_str())
            .collect::<Vec<_>>()
            .join(",");
        let input = slot
            .as_mut()
            .and_then(|p| p.input.as_mut())
            .ok_or("行情进程未运行")?;
        writeln!(input, "configure\t{}\t{symbols}", config.tora_front).map_err(|e| e.to_string())
    }

    pub fn subscription(&self, action: &str, symbol: &str) -> Result<(), String> {
        if let Some(input) = self
            .0
            .lock()
            .map_err(|e| e.to_string())?
            .as_mut()
            .and_then(|p| p.input.as_mut())
        {
            writeln!(input, "{action}\t{symbol}").map_err(|e| e.to_string())?;
        }
        Ok(())
    }

    pub fn stop(&self) {
        self.0.lock().unwrap().take();
    }
}
