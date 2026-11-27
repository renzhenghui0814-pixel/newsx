use crate::{
    local,
    state::{data_dir, legacy_dir, Config},
};
use serde::Deserialize;
use serde_json::{json, Value};
use std::{
    collections::BTreeMap,
    ffi::OsStr,
    iter::once,
    os::windows::ffi::OsStrExt,
    path::PathBuf,
    sync::{
        atomic::{AtomicBool, AtomicI64, AtomicU64, Ordering},
        Arc, Mutex,
    },
    time::{Duration, Instant},
};
use tauri::{
    menu::{ContextMenu, Menu, MenuItem},
    tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent},
    webview::{NewWindowResponse, WebviewBuilder},
    AppHandle, Emitter, LogicalPosition, LogicalSize, Manager, PhysicalPosition, Rect, Url,
    Webview, WebviewUrl, WebviewWindowBuilder, WindowEvent,
};
use tauri_runtime::ResizeDirection;
use webview2_com::{
    AcceleratorKeyPressedEventHandler, AddScriptToExecuteOnDocumentCreatedCompletedHandler, ExecuteScriptCompletedHandler,
    Microsoft::Web::WebView2::Win32::{
        ICoreWebView2NavigationCompletedEventArgs2, ICoreWebView2_3, COREWEBVIEW2_KEY_EVENT_KIND,
        COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN, COREWEBVIEW2_WEB_ERROR_STATUS,
        COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED,
    },
    NavigationCompletedEventHandler, NavigationStartingEventHandler, TrySuspendCompletedHandler,
    WebMessageReceivedEventHandler,
};
use windows_core::Interface;
use windows_sys::Win32::{
    Foundation::{HWND, POINT, RECT},
    Graphics::Dwm::{DwmEnableBlurBehindWindow, DWM_BLURBEHIND, DWM_BB_BLURREGION, DWM_BB_ENABLE},
    Graphics::Gdi::{
        CombineRgn, CreateRectRgn, CreateRoundRectRgn, DeleteObject, EqualRgn, GetMonitorInfoW,
        GetWindowRgn, MonitorFromWindow, RedrawWindow, SetWindowRgn, MONITORINFO,
        MONITOR_DEFAULTTONEAREST, RDW_ALLCHILDREN, RDW_INVALIDATE, RDW_UPDATENOW, RGN_AND, RGN_DIFF,
    },
    UI::{
        Input::KeyboardAndMouse::{GetAsyncKeyState, GetKeyState, VK_CONTROL, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON},
        Shell::ShellExecuteW,
        WindowsAndMessaging::{
            GetClientRect, GetCursorPos, GetWindowLongW, GetWindowRect, IsWindowVisible,
            SetLayeredWindowAttributes, SetWindowLongW, SetWindowPos, GWL_EXSTYLE, GWL_STYLE,
            HWND_TOP, LWA_ALPHA, SWP_NOACTIVATE, SWP_NOMOVE, SWP_NOSIZE, SWP_NOZORDER, SWP_FRAMECHANGED,
            SW_SHOWNORMAL, WS_CAPTION, WS_CLIPSIBLINGS, WS_EX_LAYERED,
        },
    },
};

#[derive(Default)]
pub struct Native {
    hidden_to_tray: AtomicBool,
    dock: AtomicBool,
    dock_thread: AtomicBool,
    docked: AtomicBool,
    blocked: AtomicBool,
    site_epoch: AtomicU64,
    height_epoch: AtomicU64,
    popup_id: AtomicU64,
    popup_watch: Mutex<PopupMonitor>,
    site: Mutex<Option<Website>>,
    parked_site: Mutex<Option<Website>>,
    active_site: AtomicU64,
    theme_scripts: Mutex<BTreeMap<String, (usize, String, Option<String>)>>,
    site_lock: Mutex<()>,
}

struct Website {
    site: String,
    target: String,
    visible: bool,
    request: u32,
    events: Arc<SiteEvents>,
}

#[derive(Default)]
struct SiteEvents {
    navigation: AtomicU64,
    starting: AtomicI64,
    completed: AtomicI64,
    message: AtomicI64,
    loaded: AtomicBool,
    content_ready: AtomicBool,
    ready: AtomicBool,
    hovered: AtomicBool,
    last_message: Mutex<Option<Instant>>,
}

#[derive(Clone, Copy, Deserialize)]
pub struct Bounds {
    x: f64,
    y: f64,
    width: f64,
    height: f64,
}

#[derive(Clone, Copy, Deserialize)]
pub struct PopupOverlay {
    bounds: Bounds,
    radius: f64,
}

#[derive(Clone, Copy, Deserialize)]
struct PopupWatch {
    session: u64,
    popup: Bounds,
    website: Option<Bounds>,
}

#[derive(Default)]
struct PopupMonitor {
    active: Option<PopupWatch>,
    running: bool,
}

impl Bounds {
    fn rect(self) -> Rect {
        Rect {
            position: LogicalPosition::new(self.x, self.y).into(),
            size: LogicalSize::new(self.width.max(1.0), self.height.max(1.0)).into(),
        }
    }
}

// Match #shell's 19 CSS-pixel radius at the native window boundary too.
// Alpha composition can be lost while restoring/layering a WebView window;
// keep its rectangular backing surface outside the rounded panel clipped even
// then. Docking intersects this shape with the monitor's work area.
fn set_panel_region(hwnd: HWND, rect: RECT, scale: f64, work: Option<RECT>) {
    let width = rect.right - rect.left;
    let height = rect.bottom - rect.top;
    if width <= 0 || height <= 0 { return; }
    let clipped = work.filter(|work| rect.left < work.left || rect.top < work.top
        || rect.right > work.right || rect.bottom > work.bottom);
    unsafe {
        let current = CreateRectRgn(0, 0, 0, 0);
        if current.is_null() { return; }
        let has_region = GetWindowRgn(hwnd, current) != 0;
        let diameter = (38.0 * scale).round().max(1.0) as i32;
        let diameter = diameter.min(width).min(height);
        let region = CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter);
        if region.is_null() { DeleteObject(current); return; }
        if let Some(work) = clipped {
            let boundary = CreateRectRgn(
                (work.left - rect.left).clamp(0, width),
                (work.top - rect.top).clamp(0, height),
                (work.right - rect.left).clamp(0, width),
                (work.bottom - rect.top).clamp(0, height),
            );
            if boundary.is_null() { DeleteObject(current); DeleteObject(region); return; }
            let combined = CombineRgn(region, region, boundary, RGN_AND);
            DeleteObject(boundary);
            if combined == 0 { DeleteObject(current); DeleteObject(region); return; }
        }
        let unchanged = has_region && EqualRgn(current, region) != 0;
        DeleteObject(current);
        if unchanged { DeleteObject(region); return; }
        if SetWindowRgn(hwnd, region, 1) == 0 { DeleteObject(region); }
    }
}

// Restore the transparent DWM surface after native style/opacity updates.
// An empty blur region enables alpha composition without blurring the desktop.
fn enable_alpha_composition(hwnd: HWND) -> Result<(), String> {
    unsafe {
        let region = CreateRectRgn(0, 0, -1, -1);
        if region.is_null() { return Err(std::io::Error::last_os_error().to_string()); }
        let blur = DWM_BLURBEHIND {
            dwFlags: DWM_BB_ENABLE | DWM_BB_BLURREGION,
            fEnable: 1,
            hRgnBlur: region,
            fTransitionOnMaximized: 0,
        };
        let result = DwmEnableBlurBehindWindow(hwnd, &blur);
        DeleteObject(region);
        if result < 0 { return Err(format!("透明合成设置失败（HRESULT {result:#x}）")); }
    }
    Ok(())
}

fn update_panel_region(app: &AppHandle) {
    if app.state::<Native>().docked.load(Ordering::Relaxed) { return; }
    let Some(window) = app.get_window("main") else { return };
    let Ok(handle) = window.hwnd() else { return };
    let hwnd = handle.0 as HWND;
    let mut rect = RECT::default();
    if unsafe { GetWindowRect(hwnd, &mut rect) } != 0 {
        set_panel_region(hwnd, rect, window.scale_factor().unwrap_or(1.0), None);
    }
}

fn show(app: &AppHandle) {
    let Some(window) = app.get_window("main") else {
        return;
    };
    app.state::<Native>()
        .hidden_to_tray
        .store(false, Ordering::Relaxed);
    update_panel_region(app);
    let _ = window.show();
    if let Ok(handle) = window.hwnd() {
        let _ = enable_alpha_composition(handle.0 as HWND);
    }
    let _ = window.set_focus();
    let _ = app.emit_to("main", "newsx:wake", ());
}

fn hide(app: &AppHandle) {
    if let Some(window) = app.get_window("main") {
        app.state::<Native>()
            .hidden_to_tray
            .store(true, Ordering::Relaxed);
        let _ = app.emit_to("main", "newsx:sleep", ());
        let _ = window.hide();
        let handle = app.clone();
        tauri::async_runtime::spawn_blocking(move || {
            let native = handle.state::<Native>();
            let _serial = native.site_lock.lock().unwrap();
            hide_site(&handle);
        });
    }
}

pub fn present(app: &AppHandle) -> bool {
    let native = app.state::<Native>();
    !native.hidden_to_tray.load(Ordering::Relaxed) && !native.docked.load(Ordering::Relaxed)
}

pub fn create(app: &AppHandle, config: &Config) -> tauri::Result<()> {
    let window = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
        .title("NewsX")
        .decorations(false)
        .transparent(true)
        .background_color(tauri::window::Color(0, 0, 0, 0))
        .shadow(false)
        .skip_taskbar(true)
        .always_on_top(config.always_on_top)
        .inner_size(config.width.into(), config.height.into())
        .min_inner_size(332.0, 1.0)
        .max_inner_size(900.0, 1040.0)
        .visible(false)
        .on_navigation(|url| url.host_str() == Some("tauri.localhost"))
        .build()?;
    if let Some(monitor) = window.primary_monitor()? {
        let dpi = monitor.scale_factor();
        let work = monitor.work_area();
        let default_x =
            work.position.x + work.size.width as i32 - ((config.width + 36) as f64 * dpi) as i32;
        let default_y = work.position.y + (60.0 * dpi) as i32;
        let point = if config.x == -1 && config.y == -1 {
            PhysicalPosition::new(default_x, default_y)
        } else {
            PhysicalPosition::new(config.x, config.y)
        };
        let contained = window.available_monitors()?.iter().any(|screen| {
            let area = screen.work_area();
            point.x >= area.position.x
                && point.y >= area.position.y
                && point.x < area.position.x + area.size.width as i32
                && point.y < area.position.y + area.size.height as i32
        });
        window.set_position(if contained {
            point
        } else {
            PhysicalPosition::new(default_x, default_y)
        })?;
    }
    let handle = app.clone();
    window.on_window_event(move |event| {
        match event {
            WindowEvent::CloseRequested { api, .. } => {
                api.prevent_close();
                hide(&handle);
            }
            WindowEvent::Resized(_) | WindowEvent::ScaleFactorChanged { .. } => update_panel_region(&handle),
            _ => {}
        }
    });
    let show_item = MenuItem::with_id(app, "show", "显示组件", true, None::<&str>)?;
    let hide_item = MenuItem::with_id(app, "hide", "隐藏组件", true, None::<&str>)?;
    let quit = MenuItem::with_id(app, "quit", "退出 NewsX", true, None::<&str>)?;
    let menu = Menu::with_items(app, &[&show_item, &hide_item, &quit])?;
    let mut tray = TrayIconBuilder::with_id("newsx")
        .menu(&menu)
        .tooltip("NewsX")
        .show_menu_on_left_click(false);
    if let Some(icon) = app.default_window_icon() {
        tray = tray.icon(icon.clone());
    }
    tray.on_menu_event(|app, event| match event.id().as_ref() {
        "show" => show(app),
        "hide" => hide(app),
        "quit" => app.exit(0),
        _ => {}
    })
    .on_tray_icon_event(|tray, event| {
        if matches!(
            event,
            TrayIconEvent::Click {
                button: MouseButton::Left,
                button_state: MouseButtonState::Up,
                ..
            }
        ) {
            let app = tray.app_handle();
            if app.state::<Native>().hidden_to_tray.load(Ordering::Relaxed) {
                show(app);
            } else {
                hide(app);
            }
        }
    })
    .build(app)?;
    apply(app, config);
    Ok(())
}

fn set_opacity(app: &AppHandle, opacity: f64) -> Result<(), String> {
    let window = app.get_window("main").ok_or("窗口不可用")?;
    let handle = window.hwnd().map_err(|error| error.to_string())?;
    let hwnd = handle.0 as HWND;
    unsafe {
        // Keep Windows' non-client caption hidden when changing window opacity.
        // Keep the resize style; all visible chrome belongs to the web interface.
        let frame = GetWindowLongW(hwnd, GWL_STYLE);
        if frame as u32 & WS_CAPTION != 0 {
            SetWindowLongW(hwnd, GWL_STYLE, frame & !(WS_CAPTION as i32));
            SetWindowPos(hwnd, std::ptr::null_mut(), 0, 0, 0, 0,
                SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        let style = GetWindowLongW(hwnd, GWL_EXSTYLE);
        if opacity >= 1.0 {
            // Return to the direct DWM alpha surface after an opacity preview.
            if style as u32 & WS_EX_LAYERED != 0 {
                SetWindowLongW(hwnd, GWL_EXSTYLE, style & !(WS_EX_LAYERED as i32));
                SetWindowPos(hwnd, std::ptr::null_mut(), 0, 0, 0, 0,
                    SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        } else {
            SetWindowLongW(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED as i32);
            if SetLayeredWindowAttributes(hwnd, 0, (opacity * 255.0).round() as u8, LWA_ALPHA) == 0 {
                return Err(std::io::Error::last_os_error().to_string());
            }
        }
    }
    enable_alpha_composition(hwnd)?;
    update_panel_region(app);
    Ok(())
}

pub fn apply(app: &AppHandle, config: &Config) {
    let Some(window) = app.get_window("main") else {
        return;
    };
    if let Some(view) = app.get_webview("main") {
        let _ = view.set_background_color(Some(tauri::webview::Color(0, 0, 0, 0)));
    }
    let _ = window.set_always_on_top(config.always_on_top);
    update_panel_region(app);
    let _ = set_opacity(app, config.opacity);
    let native = app.state::<Native>();
    native
        .dock
        .store(config.window_mode == "hidden", Ordering::Release);
    if config.window_mode == "hidden" && !native.dock_thread.swap(true, Ordering::AcqRel) {
        let app = app.clone();
        std::thread::spawn(move || dock_loop(app));
    }
}

// Observe native mouse presses because official sibling WebViews do not bubble
// DOM events to the local UI (and may replace or cover an injected DOM shield).
fn watch_popup(app: &AppHandle, active: Option<PopupWatch>) {
    let native = app.state::<Native>();
    let mut monitor = native.popup_watch.lock().unwrap();
    monitor.active = active;
    if monitor.running || active.is_none() { return; }
    monitor.running = true;
    drop(monitor);
    let app = app.clone();
    std::thread::spawn(move || {
        let down = || unsafe {
            [VK_LBUTTON, VK_RBUTTON, VK_MBUTTON].iter().any(|key| GetAsyncKeyState(*key as i32) < 0)
        };
        let mut pressed = down();
        loop {
            let watch = {
                let native = app.state::<Native>();
                let mut monitor = native.popup_watch.lock().unwrap();
                match monitor.active {
                    Some(watch) => watch,
                    None => { monitor.running = false; return; }
                }
            };
            let now = down();
            if now && !pressed {
                if let Some(window) = app.get_window("main") {
                    if let Ok(handle) = window.hwnd() {
                        let mut point = POINT::default();
                        let mut rect = RECT::default();
                        if unsafe { GetCursorPos(&mut point) != 0 && GetWindowRect(handle.0 as HWND, &mut rect) != 0 } {
                            let scale = window.scale_factor().unwrap_or(1.0);
                            let origin = window.inner_position().unwrap_or(PhysicalPosition::new(rect.left, rect.top));
                            let x = f64::from(point.x - origin.x) / scale;
                            let y = f64::from(point.y - origin.y) / scale;
                            let contains = |bounds: Bounds| x >= bounds.x && y >= bounds.y
                                && x < bounds.x + bounds.width && y < bounds.y + bounds.height;
                            let outside_window = point.x < rect.left || point.x >= rect.right
                                || point.y < rect.top || point.y >= rect.bottom;
                            // Local UI presses use its capture handler, preserving toolbar toggles.
                            let on_website = watch.website.is_some_and(contains);
                            if !contains(watch.popup) && (outside_window || on_website) {
                                let native = app.state::<Native>();
                                let mut monitor = native.popup_watch.lock().unwrap();
                                if monitor.active.is_some_and(|active| active.session == watch.session) {
                                    monitor.active = None;
                                    let _ = app.emit_to("main", "newsx:popup-outside", watch.session);
                                }
                            }
                        }
                    }
                }
            }
            pressed = now;
            std::thread::sleep(Duration::from_millis(8));
        }
    });
}

#[tauri::command]
pub fn control(
    view: Webview,
    app: AppHandle,
    action: String,
    value: Value,
) -> Result<Value, String> {
    local(&view)?;
    let win = app.get_window("main").ok_or("窗口不可用")?;
    match action.as_str() {
        "popupWatch" => {
            let watch = if value.is_null() { None } else {
                Some(serde_json::from_value::<PopupWatch>(value).map_err(|e| e.to_string())?)
            };
            watch_popup(&app, watch);
        }
        "opacityPreview" => {
            let opacity = value.as_f64().filter(|value| value.is_finite()).ok_or("透明度无效")?;
            set_opacity(&app, opacity.clamp(0.45, 1.0))?;
        }
        "ready" => show(&app),
        "hide" => hide(&app),
        "drag" => win.start_dragging().map_err(|e| e.to_string())?,
        "resize" => {
            let direction = match value.as_str() {
                Some("south") => ResizeDirection::South,
                Some("east") => ResizeDirection::East,
                Some("west") => ResizeDirection::West,
                Some("south-east") => ResizeDirection::SouthEast,
                Some("south-west") => ResizeDirection::SouthWest,
                _ => return Err("窗口调整方向无效".into()),
            };
            app.get_window("main")
                .ok_or("窗口不可用")?
                .start_resize_dragging(direction)
                .map_err(|e| e.to_string())?;
        }
        "height" => {
            let scale = win.scale_factor().map_err(|e| e.to_string())?;
            let size = win.inner_size().map_err(|e| e.to_string())?;
            let width = f64::from(size.width) / scale;
            let current = f64::from(size.height) / scale;
            let height = value.as_f64().unwrap_or(390.).clamp(65., 1040.);
            let native = app.state::<Native>();
            let epoch = native.height_epoch.fetch_add(1, Ordering::Relaxed) + 1;
            if (height - current).abs() > 1.0 {
                std::thread::spawn(move || {
                    let native = app.state::<Native>();
                    for step in 1..=12 {
                        if native.height_epoch.load(Ordering::Relaxed) != epoch {
                            break;
                        }
                        let progress = 1.0 - (1.0 - f64::from(step) / 12.0).powi(3);
                        if win
                            .set_size(LogicalSize::new(
                                width,
                                current + (height - current) * progress,
                            ))
                            .is_err()
                        {
                            break;
                        }
                        if step < 12 {
                            std::thread::sleep(Duration::from_millis(15));
                        }
                    }
                });
            }
        }
        "block" => app
            .state::<Native>()
            .blocked
            .store(value.as_bool().unwrap_or(false), Ordering::Relaxed),
        "geometry" => {
            if !present(&app) {
                return Ok(Value::Null);
            }
            let pos = win.outer_position().map_err(|e| e.to_string())?;
            let size = win.inner_size().map_err(|e| e.to_string())?;
            let scale = win.scale_factor().map_err(|e| e.to_string())?;
            return Ok(
                json!({"x":pos.x,"y":pos.y,"width":(f64::from(size.width)/scale).round() as u32,
                "height":(f64::from(size.height)/scale).round() as u32}),
            );
        }
        "modeMenu" => {
            let items = [
                MenuItem::with_id(&app, "mode-normal", "常规模式", true, None::<&str>),
                MenuItem::with_id(&app, "mode-minimal", "极简模式", true, None::<&str>),
                MenuItem::with_id(&app, "mode-hidden", "隐藏模式", true, None::<&str>),
            ]
            .into_iter()
            .collect::<tauri::Result<Vec<_>>>()
            .map_err(|e| e.to_string())?;
            let menu = Menu::with_items(&app, &[&items[0], &items[1], &items[2]])
                .map_err(|e| e.to_string())?;
            let window = app.get_window("main").ok_or("窗口不可用")?;
            app.state::<Native>().blocked.store(true, Ordering::Relaxed);
            let result = menu.popup(window).map_err(|e| e.to_string());
            app.state::<Native>()
                .blocked
                .store(false, Ordering::Relaxed);
            result?;
        }
        _ => return Err("窗口指令无效".into()),
    }
    Ok(Value::Null)
}

pub fn on_menu(app: &AppHandle, event: tauri::menu::MenuEvent) {
    if let Some(mode) = event.id().as_ref().strip_prefix("mode-") {
        let _ = app.emit_to("main", "newsx:mode", mode);
    }
}

#[tauri::command]
pub fn external(view: Webview, url: String) -> Result<(), String> {
    local(&view)?;
    let target = Url::parse(&url).map_err(|e| e.to_string())?;
    if !matches!(target.scheme(), "http" | "https") {
        return Err("链接协议无效".into());
    }
    let target: Vec<u16> = OsStr::new(target.as_str())
        .encode_wide()
        .chain(once(0))
        .collect();
    let result = unsafe {
        ShellExecuteW(
            std::ptr::null_mut(),
            std::ptr::null(),
            target.as_ptr(),
            std::ptr::null(),
            std::ptr::null(),
            SW_SHOWNORMAL,
        )
    };
    if result as isize <= 32 {
        Err("无法打开默认浏览器".into())
    } else {
        Ok(())
    }
}

fn site_label(site: &str) -> String { format!("official-{site}") }

fn site_view(app: &AppHandle) -> Option<Webview> {
    let site = match app.state::<Native>().active_site.load(Ordering::Acquire) {
        1 => "xiaohongshu",
        2 => "cls",
        _ => "weibo",
    };
    app.get_webview(&site_label(site))
}

fn profile(site: &str) -> PathBuf {
    if site == "cls" {
        return data_dir().join("cls-webview");
    }
    let name = if site == "xiaohongshu" {
        "xiaohongshu-webview"
    } else {
        "weibo-webview"
    };
    let existing = legacy_dir().join(name);
    if existing.is_dir() {
        existing
    } else {
        data_dir().join(name)
    }
}

fn hide_site(app: &AppHandle) {
    let native = app.state::<Native>();
    let mut state = native.site.lock().unwrap();
    let Some(s) = state.as_mut() else { return };
    if !s.visible {
        return;
    }
    s.visible = false;
    let epoch = native.site_epoch.fetch_add(1, Ordering::Relaxed) + 1;
    if let Some(view) = site_view(&app) {
        let _ = view.hide();
        // Remove the hidden sibling's footprint before repainting the main WebView.
        let _ = view.set_bounds(Rect {
            position: LogicalPosition::new(0.0, 0.0).into(),
            size: LogicalSize::new(1.0, 1.0).into(),
        });
        let _ = view.with_webview(|view| unsafe {
            let controller = view.controller();
            if let Ok(web) = controller
                .CoreWebView2()
                .and_then(|web| web.cast::<ICoreWebView2_3>())
            {
                let _ =
                    web.TrySuspend(&TrySuspendCompletedHandler::create(Box::new(|_, _| Ok(()))));
            }
        });
    }
    if let Some(main) = app.get_webview("main") {
        let _ = configure_sibling(&main, true);
    }
    let app = app.clone();
    tauri::async_runtime::spawn(async move {
        crate::news::sleep(Duration::from_secs(90)).await;
        let native = app.state::<Native>();
        let _serial = native.site_lock.lock().unwrap();
        if native.site_epoch.load(Ordering::Relaxed) == epoch {
            if let Some(view) = site_view(&app) {
                let _ = view.close();
            }
            native.site.lock().unwrap().take();
            if let Some(parked) = native.parked_site.lock().unwrap().take() {
                if let Some(view) = app.get_webview(&site_label(&parked.site)) { let _ = view.close(); }
            }
        }
    });
}

#[tauri::command]
pub async fn website(
    view: Webview,
    app: AppHandle,
    action: String,
    site: Option<String>,
    url: Option<String>,
    bounds: Option<Bounds>,
    request: Option<u32>,
    reload: Option<bool>,
    offset: Option<f64>,
    overlay: Option<PopupOverlay>,
) -> Result<(), String> {
    local(&view)?;
    tauri::async_runtime::spawn_blocking(move || {
        let native = app.state::<Native>();
        let _guard = native.site_lock.lock().unwrap();
        match action.as_str() {
            "warm" => {
                let site = site.ok_or("缺少站点")?;
                if !matches!(site.as_str(), "weibo" | "xiaohongshu") { return Err("站点无效".into()); }
                // Prepare only the browser/profile, without navigating or changing the active page.
                if !present(&app) || native.site.lock().unwrap().is_some()
                    || app.get_webview(&site_label(&site)).is_some() { return Ok(()); }
                create_site_view(&app, &site, Bounds { x: 0.0, y: 0.0, width: 304.0, height: 320.0 })?;
                let handle = app.clone();
                tauri::async_runtime::spawn(async move {
                    crate::news::sleep(Duration::from_secs(90)).await;
                    tauri::async_runtime::spawn_blocking(move || {
                        let native = handle.state::<Native>();
                        let _guard = native.site_lock.lock().unwrap();
                        let used = native.site.lock().unwrap().as_ref().is_some_and(|page| page.site == site)
                            || native.parked_site.lock().unwrap().as_ref().is_some_and(|page| page.site == site);
                        if !used {
                            if let Some(view) = handle.get_webview(&site_label(&site)) { let _ = view.close(); }
                        }
                    });
                });
            }
            "hide" => {
                set_site_overlay(&app, None, None)?;
                hide_site(&app);
            }
            "overlay" => set_site_overlay(&app, bounds, overlay)?,
            "bounds" => {
                let visible = native.site.lock().unwrap().as_ref().is_some_and(|page|
                    page.visible && page.events.ready.load(Ordering::Acquire));
                if visible {
                    if let (Some(view), Some(bounds)) = (site_view(&app), bounds) {
                        view.set_bounds(bounds.rect()).map_err(|e| e.to_string())?;
                    }
                }
            }
            "scroll" => {
                let offset = offset.filter(|value| value.is_finite()).ok_or("滚动位置无效")?.clamp(0.0, 1e9);
                if native.site.lock().unwrap().as_ref().is_some_and(|page| page.visible && page.events.ready.load(Ordering::Acquire)) {
                    if let Some(view) = site_view(&app) {
                        view.eval(format!("window.__newsxPage?.scrollTo({offset})")).map_err(|e| e.to_string())?;
                    }
                }
            }
            "back" => {
                if let Some(view) = site_view(&app) {
                    view.eval("history.back()").map_err(|e| e.to_string())?;
                }
            }
            "reveal" => {
                let saved = native.site.lock().unwrap();
                if !saved.as_ref().is_some_and(|page| page.visible && Some(page.request) == request
                    && page.events.ready.load(Ordering::Acquire)) {
                    return Err("网页已切换，请重新打开".into());
                }
                let view = site_view(&app).ok_or("网页容器不可用")?;
                let bounds = bounds.ok_or("缺少网页区域")?;
                view.set_bounds(bounds.rect()).map_err(|e| e.to_string())?;
                resume_official(&view)?;
                view.show().map_err(|e| e.to_string())?;
                raise_official(&view)?;
                view.eval("if(!matchMedia('(prefers-reduced-motion: reduce)').matches){document.documentElement.animate([{opacity:.35},{opacity:1}],{duration:300,easing:'cubic-bezier(.16,1,.3,1)'});}").map_err(|e| e.to_string())?;
                view.eval("window.__newsxPage?.report(true)").map_err(|e| e.to_string())?;
            }
            "logout" => {
                let state = native.site.lock().unwrap();
                if state.as_ref().is_some_and(|s| s.site == "weibo") {
                    if let Some(view) = site_view(&app) {
                        view.clear_all_browsing_data().map_err(|e| e.to_string())?;
                    }
                } else {
                    let owner = app.get_window("main").ok_or("窗口不可用")?.hwnd().map_err(|e| e.to_string())?;
                    let clear = WebviewWindowBuilder::new(&app, "clear-weibo", WebviewUrl::External("about:blank".parse().unwrap()))
                        .owner_raw(owner)
                        .visible(false).data_directory(profile("weibo")).build().map_err(|e| e.to_string())?;
                    let result = clear.clear_all_browsing_data().map_err(|e| e.to_string());
                    let _ = clear.close();
                    result?;
                }
                app.state::<crate::session::Session>().save(String::new()).map_err(|e| e.to_string())?;
            }
            "open" => {
                let site = site.ok_or("缺少站点")?;
                let url: Url = url.ok_or("缺少链接")?.parse().map_err(|_| "无效链接")?;
                let host = url.host_str().unwrap_or("");
                let matches = |domain: &str| host == domain || host.ends_with(&format!(".{domain}"));
                let valid = match site.as_str() {
                    "weibo" => matches("weibo.com") || matches("weibo.cn"),
                    "xiaohongshu" => matches("xiaohongshu.com"),
                    "cls" => crate::news::article_url(url.as_str()).is_ok(),
                    _ => false,
                };
                if !valid || url.scheme() != "https" { return Err("官方站点链接无效".into()); }
                let bounds = bounds.ok_or("缺少网页区域")?;
                let request = request.ok_or("缺少导航编号")?;
                let reload = reload.unwrap_or(false);
                native.site_epoch.fetch_add(1, Ordering::Relaxed);
                let mut saved = native.site.lock().unwrap();
                if saved.as_ref().map_or(true, |old| old.site != site) {
                    if let Some(view) = site_view(&app) {
                        let _ = view.hide();
                    }
                    let mut parked = native.parked_site.lock().unwrap();
                    let incoming = parked.take();
                    let outgoing = saved.take().map(|mut old| { old.visible = false; old });
                    if let Some(incoming) = incoming {
                        if incoming.site == site {
                            *saved = Some(incoming);
                        } else if let Some(view) = app.get_webview(&site_label(&incoming.site)) {
                            let _ = view.close();
                        }
                    }
                    *parked = outgoing;
                    native.active_site.store(match site.as_str() { "xiaohongshu" => 1, "cls" => 2, _ => 0 }, Ordering::Release);
                }
                if let Some(view) = site_view(&app) {
                    if let Some(old) = saved.as_mut().filter(|old| old.site == site) {
                        old.request = request;
                        old.visible = true;
                        let same_target = old.target == url.as_str();
                        observe_navigation(&app, &view, &site, request, old.events.clone())?;
                        if same_target && !reload && old.events.ready.load(Ordering::Acquire) {
                            website_event(&app, &site, request, None);
                        } else if same_target && !reload {
                            // Resume an in-flight navigation instead of restarting its requests.
                            view.set_bounds(parked_bounds(bounds)).map_err(|e| e.to_string())?;
                            resume_official(&view)?;
                            view.show().map_err(|e| e.to_string())?;
                            view.eval("window.__newsxPage?.report(true)").map_err(|e| e.to_string())?;
                        } else {
                            old.events.ready.store(false, Ordering::Release);
                            view.set_bounds(parked_bounds(bounds)).map_err(|e| e.to_string())?;
                            view.hide().map_err(|e| e.to_string())?;
                            resume_official(&view)?;
                            view.eval("window.__newsxPage?.loading()").map_err(|e| e.to_string())?;
                            view.show().map_err(|e| e.to_string())?;
                            if let Some(main) = app.get_webview("main") { configure_sibling(&main, true)?; }
                            if same_target && reload {
                                view.reload().map_err(|e| e.to_string())?;
                            } else {
                                view.navigate(url.clone()).map_err(|e| e.to_string())?;
                            }
                            old.target = url.to_string();
                        }
                        poll_page_state(&app, request);
                        return Ok(());
                    }
                }
                let official = match app.get_webview(&site_label(&site)) {
                    Some(view) => { view.set_bounds(parked_bounds(bounds)).map_err(|e| e.to_string())?; view },
                    None => create_site_view(&app, &site, bounds)?,
                };
                official.hide().map_err(|e| e.to_string())?;
                let events = Arc::new(SiteEvents::default());
                observe_navigation(&app, &official, &site, request, events.clone())?;
                if let Some(main) = app.get_webview("main") { configure_sibling(&main, false)?; }
                accelerators(&app, &official);
                official_theme(&app);
                *saved = Some(Website { site, target: url.to_string(), visible: true, request, events });
                // Initialize outside the visible panel so the local loading surface stays intact.
                official.show().map_err(|e| e.to_string())?;
                if let Some(main) = app.get_webview("main") { configure_sibling(&main, true)?; }
                official.navigate(url).map_err(|e| e.to_string())?;
                poll_page_state(&app, request);
            }
            _ => return Err("网页指令无效".into()),
        }
        Ok(())
    }).await.map_err(|e| e.to_string())?
}

fn create_site_view(app: &AppHandle, site: &str, bounds: Bounds) -> Result<Webview, String> {
    let host_window = app.get_window("main").ok_or("窗口不可用")?;
    let popup_app = app.clone();
    let theme = app.state::<crate::Shared>().lock().unwrap().config.theme.clone();
    let mut builder = WebviewBuilder::new(site_label(site), WebviewUrl::External("about:blank".parse().unwrap()))
        .background_color(site_background(&theme))
        .initialization_script(page_script(&theme))
        .data_directory(profile(site))
        .on_navigation(|url| matches!(url.scheme(), "http" | "https" | "about"))
        .on_new_window(move |url, features| {
            if !matches!(url.scheme(), "http" | "https" | "about") { return NewWindowResponse::Deny; }
            let Some(owner) = popup_app.get_window("main").and_then(|window| window.hwnd().ok()) else { return NewWindowResponse::Deny; };
            let id = popup_app.state::<Native>().popup_id.fetch_add(1, Ordering::Relaxed);
            let builder = WebviewWindowBuilder::new(&popup_app, format!("official-popup-{id}"),
                WebviewUrl::External("about:blank".parse().unwrap()))
                .title("NewsX").inner_size(580.0, 660.0).window_features(features).owner_raw(owner);
            match builder.build() {
                Ok(window) => NewWindowResponse::Create { window },
                Err(_) => NewWindowResponse::Deny,
            }
        });
    if site == "weibo" {
        builder = builder.user_agent("Mozilla/5.0 (Linux; Android 13) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Mobile Safari/537.36");
    }
    let official = host_window.add_child(builder, LogicalPosition::new(-bounds.width - 32.0, -bounds.height - 32.0),
        LogicalSize::new(bounds.width.max(1.0), bounds.height.max(1.0))).map_err(|e| e.to_string())?;
    official.hide().map_err(|e| e.to_string())?;
    Ok(official)
}

// The official site and local UI are sibling HWNDs. Cut only the popup's
// footprint out of the foreground site, preserving its live page everywhere else.
fn set_site_overlay(app: &AppHandle, bounds: Option<Bounds>, overlay: Option<PopupOverlay>) -> Result<(), String> {
    let Some(view) = site_view(app) else { return Ok(()) };
    let scale = app.get_window("main").and_then(|window| window.scale_factor().ok()).unwrap_or(1.0);
    let cutout = bounds.zip(overlay);
    view.with_webview(move |native| unsafe {
        let mut parent = Default::default();
        if native.controller().ParentWindow(&mut parent).is_err() { return; }
        let hwnd = parent.0 as HWND;
        if hwnd.is_null() { return; }
        if let Some((site, popup)) = cutout {
            let mut client = RECT::default();
            if GetClientRect(hwnd, &mut client) == 0 { return; }
            let region = CreateRectRgn(0, 0, client.right, client.bottom);
            let left = ((popup.bounds.x - site.x) * scale).floor() as i32;
            let top = ((popup.bounds.y - site.y) * scale).floor() as i32;
            let right = ((popup.bounds.x + popup.bounds.width - site.x) * scale).ceil() as i32;
            let bottom = ((popup.bounds.y + popup.bounds.height - site.y) * scale).ceil() as i32;
            let diameter = (popup.radius.max(0.0) * 2.0 * scale).round() as i32;
            let hole = CreateRoundRectRgn(left, top, right + 1, bottom + 1, diameter, diameter);
            if region.is_null() || hole.is_null() {
                if !region.is_null() { DeleteObject(region); }
                if !hole.is_null() { DeleteObject(hole); }
                return;
            }
            let combined = CombineRgn(region, region, hole, RGN_DIFF);
            DeleteObject(hole);
            if combined == 0 || SetWindowRgn(hwnd, region, 1) == 0 { DeleteObject(region); }
        } else {
            SetWindowRgn(hwnd, std::ptr::null_mut(), 1);
        }
        RedrawWindow(hwnd, std::ptr::null(), std::ptr::null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }).map_err(|e| e.to_string())?;
    if let Some(main) = app.get_webview("main") {
        main.with_webview(|native| unsafe {
            let mut parent = Default::default();
            if native.controller().ParentWindow(&mut parent).is_ok() {
                RedrawWindow(parent.0 as HWND, std::ptr::null(), std::ptr::null_mut(), RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            }
        }).map_err(|e| e.to_string())?;
    }
    Ok(())
}

fn raise_official(view: &Webview) -> Result<(), String> {
    configure_sibling(view, true)
}

fn resume_official(view: &Webview) -> Result<(), String> {
    view.with_webview(|native| unsafe {
        if let Ok(web) = native
            .controller()
            .CoreWebView2()
            .and_then(|web| web.cast::<ICoreWebView2_3>())
        {
            let _ = web.Resume();
        }
    })
    .map_err(|e| e.to_string())
}

fn configure_sibling(view: &Webview, raise: bool) -> Result<(), String> {
    view.with_webview(move |native| unsafe {
        let mut parent = Default::default();
        if native.controller().ParentWindow(&mut parent).is_ok() {
            let hwnd = parent.0 as HWND;
            if !hwnd.is_null() {
                let style = GetWindowLongW(hwnd, GWL_STYLE);
                SetWindowLongW(hwnd, GWL_STYLE, style | WS_CLIPSIBLINGS as i32);
                if raise {
                    SetWindowPos(
                        hwnd,
                        HWND_TOP,
                        0,
                        0,
                        0,
                        0,
                        SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE,
                    );
                    RedrawWindow(hwnd, std::ptr::null(), std::ptr::null_mut(),
                        RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
                }
            }
        }
    })
    .map_err(|e| e.to_string())
}

fn process_page_state(app: &AppHandle, site: &str, request: u32, events: &SiteEvents, value: &Value) {
    let current = app.state::<Native>().site.lock().unwrap().as_ref().is_some_and(|page|
        page.visible && page.request == request && page.site == site);
    if !current { return; }
    if value["kind"] != "newsx:page" { return; }
    let Some(url) = value["url"].as_str().and_then(|url| Url::parse(url).ok()) else { return };
    let host = url.host_str().unwrap_or("");
    let domain = |name: &str| host == name || host.ends_with(&format!(".{name}"));
    let allowed = match site {
        "weibo" => domain("weibo.com") || domain("weibo.cn") || host == "login.sina.com.cn",
        "xiaohongshu" => domain("xiaohongshu.com"),
        "cls" => domain("cls.cn"),
        _ => false,
    };
    if !allowed || url.scheme() != "https" { return; }
    let number = |key: &str| value[key].as_f64().filter(|n| n.is_finite() && *n >= 0.0 && *n <= 1e9);
    let (Some(top), Some(height), Some(total)) = (number("top"), number("height"), number("total")) else { return };
    if height <= 0.0 { return; }
    events.content_ready.store(value["ready"] == true, Ordering::Release);
    events.hovered.store(value["hovered"] == true, Ordering::Relaxed);
    // Readable content is sufficient; slow media must not keep a working page in loading state.
    if events.content_ready.load(Ordering::Acquire) && !events.ready.swap(true, Ordering::AcqRel) {
        website_event(app, site, request, None);
    }
    let _ = app.emit_to("main", "newsx:website-scroll", json!({
        "site":site, "request":request, "top":top, "height":height,
        "total":total, "hovered":value["hovered"] == true, "sampledAt":value["sampledAt"]
    }));
}

fn poll_page_state(app: &AppHandle, request: u32) {
    let app = app.clone();
    tauri::async_runtime::spawn(async move {
        let mut delay = 50;
        loop {
            crate::news::sleep(Duration::from_millis(delay)).await;
            let page = {
                let native = app.state::<Native>();
                let state = native.site.lock().unwrap();
                state.as_ref().filter(|page| page.visible && page.request == request)
                    .map(|page| (page.site.clone(), page.events.clone()))
            };
            let Some((site, events)) = page else { break };
            delay = if !events.ready.load(Ordering::Acquire) { 100 }
                else if events.hovered.load(Ordering::Relaxed) { 32 } else { 500 };
            if events.last_message.lock().unwrap().is_some_and(|time| time.elapsed() < Duration::from_millis(120)) { continue; }
            let Some(view) = site_view(&app) else { break };
            let callback_app = app.clone();
            let _ = view.with_webview(move |native| unsafe {
                let Ok(browser) = native.controller().CoreWebView2() else { return };
                let handler = ExecuteScriptCompletedHandler::create(Box::new(move |result, raw| {
                    if result.is_ok() && raw.len() <= 2048 {
                        if let Ok(value) = serde_json::from_str::<Value>(&raw) {
                            process_page_state(&callback_app, &site, request, &events, &value);
                        }
                    }
                    Ok(())
                }));
                let script = webview2_com::CoTaskMemPWSTR::from("window.__newsxPage?.snapshot()");
                let _ = browser.ExecuteScript(*script.as_ref().as_pcwstr(), &handler);
            });
        }
    });
}

fn parked_bounds(bounds: Bounds) -> Rect {
    Rect {
        position: LogicalPosition::new(-bounds.width - 32.0, -bounds.height - 32.0).into(),
        size: LogicalSize::new(bounds.width.max(1.0), bounds.height.max(1.0)).into(),
    }
}

fn website_event(app: &AppHandle, site: &str, request: u32, error: Option<String>) {
    let _ = app.emit_to(
        "main",
        "newsx:website",
        json!({"site":site,"request":request,"error":error}),
    );
}

fn observe_navigation(
    app: &AppHandle,
    view: &Webview,
    site: &str,
    request: u32,
    events: Arc<SiteEvents>,
) -> Result<(), String> {
    let app = app.clone();
    let site = site.to_owned();
    view.with_webview(move |native| unsafe {
        let Ok(browser) = native.controller().CoreWebView2() else {
            website_event(&app, &site, request, Some("WebView2 控制器不可用".into()));
            return;
        };
        let _ = browser.remove_NavigationStarting(events.starting.swap(0, Ordering::Relaxed));
        let _ = browser.remove_NavigationCompleted(events.completed.swap(0, Ordering::Relaxed));
        let _ = browser.remove_WebMessageReceived(events.message.swap(0, Ordering::Relaxed));
        let page_app = app.clone();
        let page_site = site.clone();
        let page_events = events.clone();
        let mut message_entry = 0;
        let registered = browser.add_WebMessageReceived(
            &WebMessageReceivedEventHandler::create(Box::new(move |_, args| {
                let Some(args) = args else { return Ok(()) };
                let mut source = Default::default();
                args.Source(&mut source)?;
                let source = webview2_com::take_pwstr(source);
                let Ok(url) = Url::parse(&source) else { return Ok(()) };
                let host = url.host_str().unwrap_or("");
                let domain = |value: &str| host == value || host.ends_with(&format!(".{value}"));
                let allowed = match page_site.as_str() {
                    "weibo" => domain("weibo.com") || domain("weibo.cn") || host == "login.sina.com.cn",
                    "xiaohongshu" => domain("xiaohongshu.com"),
                    "cls" => domain("cls.cn"),
                    _ => false,
                };
                if !allowed || url.scheme() != "https" { return Ok(()) }
                let mut raw = Default::default();
                args.WebMessageAsJson(&mut raw)?;
                let raw = webview2_com::take_pwstr(raw);
                if raw.len() > 2048 { return Ok(()) }
                let Ok(value) = serde_json::from_str::<Value>(&raw) else { return Ok(()) };
                if value["kind"] != "newsx:page" { return Ok(()) }
                *page_events.last_message.lock().unwrap() = Some(Instant::now());
                process_page_state(&page_app, &page_site, request, &page_events, &value);
                Ok(())
            })), &mut message_entry,
        );
        if let Err(error) = registered {
            website_event(&app, &site, request, Some(error.to_string()));
            return;
        }
        events.message.store(message_entry, Ordering::Relaxed);
        let navigation = events.clone();
        let started = navigation.clone();
        let loading = events.clone();
        let mut start_entry = 0;
        let registered = browser.add_NavigationStarting(
            &NavigationStartingEventHandler::create(Box::new(move |_, args| {
                let Some(args) = args else { return Ok(()) };
                let mut uri = Default::default();
                args.Uri(&mut uri)?;
                if webview2_com::take_pwstr(uri) != "about:blank" {
                    let mut id = 0;
                    args.NavigationId(&mut id)?;
                    started.navigation.store(id, Ordering::Release);
                    loading.loaded.store(false, Ordering::Release);
                    loading.content_ready.store(false, Ordering::Release);
                    loading.ready.store(false, Ordering::Release);
                }
                Ok(())
            })),
            &mut start_entry,
        );
        if let Err(error) = registered {
            website_event(&app, &site, request, Some(error.to_string()));
            return;
        }
        events.starting.store(start_entry, Ordering::Relaxed);
        let mut entry = 0;
        let event_app = app.clone();
        let event_site = site.clone();
        let ready = events.clone();
        let registered = browser.add_NavigationCompleted(
            &NavigationCompletedEventHandler::create(Box::new(move |_, args| {
                let Some(args) = args else { return Ok(()) };
                let expected = navigation.navigation.load(Ordering::Acquire);
                let mut id = 0;
                args.NavigationId(&mut id)?;
                if expected == 0 || expected != id {
                    return Ok(());
                }
                let current = event_app.state::<Native>().site.lock().unwrap().as_ref().is_some_and(|page|
                    page.visible && page.request == request && page.site == event_site);
                if !current { return Ok(()); }
                let mut success = false.into();
                args.IsSuccess(&mut success)?;
                let mut status = COREWEBVIEW2_WEB_ERROR_STATUS(0);
                args.WebErrorStatus(&mut status)?;
                if status == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED {
                    return Ok(());
                }
                let mut http = 0;
                if let Ok(args) = args.cast::<ICoreWebView2NavigationCompletedEventArgs2>() {
                    let _ = args.HttpStatusCode(&mut http);
                }
                let error = if http >= 400 {
                    Some(format!("网站返回 HTTP {http}"))
                } else if !success.as_bool() {
                    Some(format!("网页加载失败（WebView2 错误 {}）", status.0))
                } else {
                    None
                };
                ready.loaded.store(error.is_none(), Ordering::Release);
                if let Some(error) = error {
                    if !ready.content_ready.load(Ordering::Acquire) {
                        ready.ready.store(false, Ordering::Release);
                        website_event(&event_app, &event_site, request, Some(error));
                    }
                } else {
                    official_theme(&event_app);
                    if let Some(view) = site_view(&event_app) {
                        let _ = view.eval("window.__newsxPage?.navigationComplete()");
                    }
                    if ready.content_ready.load(Ordering::Acquire) && !ready.ready.swap(true, Ordering::AcqRel) {
                        website_event(&event_app, &event_site, request, None);
                    }
                }
                Ok(())
            })),
            &mut entry,
        );
        match registered {
            Ok(()) => events.completed.store(entry, Ordering::Relaxed),
            Err(error) => website_event(&app, &site, request, Some(error.to_string())),
        }
    })
    .map_err(|e| e.to_string())
}

fn theme_palette(id: &str) -> Value {
    let themes: Vec<Value> = serde_json::from_str(include_str!("../../frontend/themes.json")).expect("内置主题数据无效");
    themes.iter().find(|theme| theme["id"].as_str() == Some(id)).unwrap_or(&themes[0]).clone()
}

fn page_script(id: &str) -> String {
    let palette = theme_palette(id);
    let theme = json!({
        "dark": palette["dark"], "hideBack": true, "loginOnly": true,
        "bg": palette["surface"], "surface": palette["surface"], "raised": palette["raised"],
        "fg": palette["fg"], "secondary": palette["secondary"], "border": palette["border"], "link": palette["link"]
    });
    let loading_css = serde_json::to_string(include_str!("../../frontend/loading.css")).unwrap();
    format!("if(window===window.top){{window.__newsxTheme={theme};window.__newsxLoadingCss={loading_css};\n{}\n{}\n{}}}",
        include_str!("website-base.js"), include_str!("weibo-appearance.js"), include_str!("website-page.js"))
}

fn site_background(id: &str) -> tauri::webview::Color {
    palette_background(id, "surface")
}

fn palette_background(id: &str, key: &str) -> tauri::webview::Color {
    let palette = theme_palette(id);
    let hex = palette[key].as_str().unwrap_or("#171717");
    let rgb = u32::from_str_radix(&hex[1..], 16).unwrap_or(0x171717);
    tauri::webview::Color((rgb >> 16) as u8, (rgb >> 8) as u8, rgb as u8, 255)
}

pub fn official_theme(app: &AppHandle) {
    let theme = app.state::<crate::Shared>().lock().unwrap().config.theme.clone();
    let dark = theme_palette(&theme)["dark"].as_bool().unwrap_or(true);
    if let Some(view) = app.get_webview("main") {
        let _ = view.set_background_color(Some(tauri::webview::Color(0, 0, 0, 0)));
    }
    update_panel_region(app);
    use webview2_com::Microsoft::Web::WebView2::Win32::{
        ICoreWebView2_13, COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK,
        COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT,
    };
    for site in ["weibo", "xiaohongshu", "cls"] {
        let Some(view) = app.get_webview(&site_label(site)) else { continue };
        let _ = view.set_background_color(Some(site_background(&theme)));
        let script = page_script(&theme);
        let _ = view.eval(&script);
        let label = view.label().to_owned();
        let app = app.clone();
        let preset = theme.clone();
        let _ = view.with_webview(move |native| unsafe {
            let controller = native.controller();
            if let Ok(browser) = controller.CoreWebView2() {
                let identity = browser.as_raw() as usize;
                let state = app.state::<Native>();
                let mut scripts = state.theme_scripts.lock().unwrap();
                let unchanged = scripts.get(&label).is_some_and(|(id, old_dark, _)| *id == identity && *old_dark == preset);
                if !unchanged {
                    if let Some((old_id, _, Some(old))) = scripts.remove(&label) {
                        if old_id == identity {
                            let old = webview2_com::CoTaskMemPWSTR::from(old.as_str());
                            let _ = browser.RemoveScriptToExecuteOnDocumentCreated(*old.as_ref().as_pcwstr());
                        }
                    }
                    scripts.insert(label.clone(), (identity, preset.clone(), None));
                    drop(scripts);
                    let callback_app = app.clone();
                    let callback_browser = browser.clone();
                    let handler = AddScriptToExecuteOnDocumentCreatedCompletedHandler::create(Box::new(move |result, id| {
                        let state = callback_app.state::<Native>();
                        let mut scripts = state.theme_scripts.lock().unwrap();
                        if result.is_ok() {
                            if let Some(entry) = scripts.get_mut(&label).filter(|entry| entry.0 == identity && entry.1 == preset) {
                                entry.2 = Some(id);
                            } else {
                                let id = webview2_com::CoTaskMemPWSTR::from(id.as_str());
                                let _ = callback_browser.RemoveScriptToExecuteOnDocumentCreated(*id.as_ref().as_pcwstr());
                            }
                        } else { scripts.remove(&label); }
                        Ok(())
                    }));
                    let script = webview2_com::CoTaskMemPWSTR::from(script.as_str());
                    let _ = browser.AddScriptToExecuteOnDocumentCreated(*script.as_ref().as_pcwstr(), &handler);
                }
            }
            if let Ok(profile) = controller
                .CoreWebView2()
                .and_then(|web| web.cast::<ICoreWebView2_13>())
                .and_then(|web| web.Profile())
            {
                let scheme = if dark {
                    COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK
                } else {
                    COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT
                };
                let _ = profile.SetPreferredColorScheme(scheme);
            }
        });
    }
}

fn accelerators(app: &AppHandle, view: &Webview) {
    let app = app.clone();
    let _ = view.with_webview(move |native| unsafe {
        let handler = AcceleratorKeyPressedEventHandler::create(Box::new(move |_, args| {
            if let Some(args) = args {
                let mut kind = COREWEBVIEW2_KEY_EVENT_KIND(0);
                let mut key = 0;
                args.KeyEventKind(&mut kind)?;
                args.VirtualKey(&mut key)?;
                if kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN {
                    let ctrl = GetKeyState(VK_CONTROL.into()) < 0;
                    let hotkey = match (ctrl, key) {
                        (true, 49..=53) => char::from_u32(key).map(|c| c.to_string()),
                        (true, 82) => Some("r".into()),
                        (_, 27) => Some("Escape".into()),
                        _ => None,
                    };
                    if let Some(hotkey) = hotkey {
                        args.SetHandled(true)?;
                        let handle = app.clone();
                        let _ = app.run_on_main_thread(move || {
                            let _ = handle.emit_to("main", "newsx:key", hotkey);
                        });
                    }
                }
            }
            Ok(())
        }));
        let mut token = 0;
        let _ = native
            .controller()
            .add_AcceleratorKeyPressed(&handler, &mut token);
    });
}

pub async fn weibo_cookie(app: &AppHandle, url: &str) -> String {
    let app = app.clone();
    let url = url.to_owned();
    tauri::async_runtime::spawn_blocking(move || {
        let active = app
            .state::<Native>()
            .site
            .lock()
            .unwrap()
            .as_ref()
            .is_some_and(|s| s.site == "weibo");
        if !active {
            return String::new();
        }
        site_view(&app)
            .and_then(|view| view.cookies_for_url(url.parse().ok()?).ok())
            .map(|cookies| {
                cookies
                    .into_iter()
                    .map(|c| format!("{}={}", c.name(), c.value()))
                    .collect::<Vec<_>>()
                    .join("; ")
            })
            .unwrap_or_default()
    })
    .await
    .unwrap_or_default()
}

fn contains(rect: RECT, point: POINT) -> bool {
    point.x >= rect.left && point.x < rect.right && point.y >= rect.top && point.y < rect.bottom
}

#[derive(Clone, Copy, PartialEq)]
enum Edge {
    Left,
    Right,
    Top,
    Bottom,
}

// Keep the revealed panel flush with its trigger edge, as in the native app.
fn dock_rects(rect: RECT, work: RECT, edge: Edge, tab: i32) -> (RECT, RECT, RECT) {
    let width = rect.right - rect.left;
    let height = rect.bottom - rect.top;
    let mut x = rect.left.clamp(work.left, (work.right - width).max(work.left));
    let mut y = rect.top.clamp(work.top, (work.bottom - height).max(work.top));
    match edge {
        Edge::Left => x = work.left,
        Edge::Right => x = work.right - width,
        Edge::Top => y = work.top,
        Edge::Bottom => y = work.bottom - height,
    }
    let shown = RECT { left: x, top: y, right: x + width, bottom: y + height };
    match edge {
        Edge::Left => x = work.left - width + tab,
        Edge::Right => x = work.right - tab,
        Edge::Top => y = work.top - height + tab,
        Edge::Bottom => y = work.bottom - tab,
    }
    let hidden = RECT { left: x, top: y, right: x + width, bottom: y + height };
    let trigger = RECT {
        left: hidden.left.max(work.left),
        top: hidden.top.max(work.top),
        right: hidden.right.min(work.right),
        bottom: hidden.bottom.min(work.bottom),
    };
    (shown, hidden, trigger)
}

fn dock_loop(app: AppHandle) {
    let native = app.state::<Native>();
    let mut expanded: Option<RECT> = None;
    let mut dock_area: Option<(RECT, RECT)> = None;
    let mut away = None;
    // A newly selected mode waits for the pointer to enter, then leave the panel.
    let mut armed = false;
    let mut edge = Edge::Right;
    while let Some(window) = app.get_window("main") {
        let Ok(handle) = window.hwnd() else { break };
        let hwnd = handle.0 as HWND;
        if !native.dock.load(Ordering::Acquire) || native.hidden_to_tray.load(Ordering::Relaxed) {
            if let Some(original) = expanded.take() {
                let mut current = original;
                unsafe { GetWindowRect(hwnd, &mut current) };
                slide(hwnd, current, original, None, window.scale_factor().unwrap_or(1.0));
            }
            if native.docked.swap(false, Ordering::Relaxed)
                && !native.hidden_to_tray.load(Ordering::Relaxed)
            {
                let _ = app.emit_to("main", "newsx:wake", ());
            }
            away = None;
            dock_area = None;
            armed = false;
            if !native.dock.load(Ordering::Acquire) {
                break;
            }
            std::thread::sleep(Duration::from_millis(350));
            continue;
        }
        let mut rect = RECT::default();
        let mut point = POINT::default();
        let mut monitor = MONITORINFO {
            cbSize: std::mem::size_of::<MONITORINFO>() as u32,
            ..Default::default()
        };
        let ready = unsafe {
            IsWindowVisible(hwnd) != 0
                && GetWindowRect(hwnd, &mut rect) != 0
                && GetCursorPos(&mut point) != 0
                && GetMonitorInfoW(
                    MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST),
                    &mut monitor,
                ) != 0
        };
        if ready {
            // A hidden window can straddle another monitor; retain its original work area.
            let work = dock_area.map(|(work, _)| work).unwrap_or(monitor.rcWork);
            let over = contains(rect, point) && contains(work, point);
            let pressed = unsafe { GetAsyncKeyState(VK_LBUTTON.into()) } < 0;
            let blocked = native.blocked.load(Ordering::Relaxed)
                || app.webview_windows().iter().any(|(label, popup)| {
                    label.starts_with("official-popup-") && popup.is_visible().unwrap_or(false)
                });
            if let Some(original) = expanded {
                let on_trigger = dock_area.is_some_and(|(_, trigger)| contains(trigger, point));
                if on_trigger || blocked {
                    slide(hwnd, rect, original, Some(work), window.scale_factor().unwrap_or(1.0));
                    expanded = None;
                    dock_area = None;
                    native.docked.store(false, Ordering::Relaxed);
                    let _ = app.emit_to("main", "newsx:wake", ());
                    away = None;
                }
            } else if over || blocked || pressed {
                armed |= over;
                away = None;
            } else if armed
                && away.get_or_insert_with(Instant::now).elapsed() >= Duration::from_millis(300)
            {
                let gaps = [
                    (rect.left - work.left, Edge::Left),
                    (work.right - rect.right, Edge::Right),
                    (rect.top - work.top, Edge::Top),
                    (work.bottom - rect.bottom, Edge::Bottom),
                ];
                let minimum = gaps.iter().map(|(gap, _)| (*gap).max(0)).min().unwrap_or(0);
                if !gaps
                    .iter()
                    .any(|(gap, side)| (*gap).max(0) == minimum && *side == edge)
                {
                    edge = gaps
                        .iter()
                        .find(|(gap, _)| (*gap).max(0) == minimum)
                        .unwrap()
                        .1;
                }
                let dpi = window.scale_factor().unwrap_or(1.0);
                let tab = (5.0 * dpi).round() as i32;
                let (shown, target, trigger) = dock_rects(rect, work, edge, tab);
                expanded = Some(shown);
                dock_area = Some((work, trigger));
                native.docked.store(true, Ordering::Relaxed);
                let _ = app.emit_to("main", "newsx:sleep", ());
                slide(hwnd, rect, target, Some(work), dpi);
            }
        }
        std::thread::sleep(Duration::from_millis(45));
    }
    native.dock_thread.store(false, Ordering::Release);
    if native.dock.load(Ordering::Acquire)
        && app.get_window("main").is_some()
        && !native.dock_thread.swap(true, Ordering::AcqRel)
    {
        let app = app.clone();
        std::thread::spawn(move || dock_loop(app));
    }
}

fn slide(hwnd: HWND, from: RECT, target: RECT, work: Option<RECT>, scale: f64) {
    let width = from.right - from.left;
    let height = from.bottom - from.top;
    let steps = if from.left == target.left && from.top == target.top {
        1
    } else {
        13
    };
    for step in 1..=steps {
        let ease = 1.0 - (1.0 - f64::from(step) / f64::from(steps)).powi(3);
        let x = from.left + (f64::from(target.left - from.left) * ease).round() as i32;
        let y = from.top + (f64::from(target.top - from.top) * ease).round() as i32;
        unsafe {
            SetWindowPos(
                hwnd,
                std::ptr::null_mut(),
                x,
                y,
                0,
                0,
                SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE,
            );
        }
        set_panel_region(hwnd, RECT { left: x, top: y, right: x + width, bottom: y + height }, scale, work);

        if step != steps {
            std::thread::sleep(Duration::from_millis(15));
        }
    }
}
