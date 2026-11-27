@echo off
setlocal
cd /d "%~dp0"
call npm.cmd ci --no-audit --no-fund
if errorlevel 1 exit /b 1
call npm.cmd run build
if errorlevel 1 exit /b 1
call build-worker.cmd
if errorlevel 1 exit /b 1
cargo build --locked --release --manifest-path src-tauri\Cargo.toml
