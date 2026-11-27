#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod charts;
mod http;
mod news;
mod securities;
mod session;
mod state;
mod window;
mod worker;

use serde_json::{json, Value};
use state::{Config, Watch};
use std::{collections::BTreeMap, sync::Mutex, time::Duration};
use tauri::{AppHandle, Emitter, Manager, Webview};
use worker::Worker;

struct Model {
    config: Config,
    cache: Vec<Value>,
    quotes: BTreeMap<String, Value>,
    trading_day: String,
    market_status: String,
    market_time: Value,
    last_save: u64,
}

impl Model {
    fn load() -> Self {
        let config = state::load_config();
        let cache = state::load_cache();
        let stocks = cache
            .iter()
            .find(|row| row["platform"] == "stocks")
            .cloned()
            .unwrap_or_default();
        let quotes = stocks["items"]
            .as_array()
            .into_iter()
            .flatten()
            .filter_map(|row| Some((row["symbol"].as_str()?.to_owned(), row.clone())))
            .collect();
        let market_status = if config.tora_front.is_empty() {
            "idle"
        } else {
            "connecting"
        }
        .into();
        Self {
            config,
            cache,
            quotes,
            trading_day: stocks["trading_day"].as_str().unwrap_or("").into(),
            market_status,
            market_time: stocks["time"].clone(),
            last_save: 0,
        }
    }

    fn rows(&self) -> Vec<Value> {
        self.config
            .symbols
            .iter()
            .map(|watch| {
                self.quotes
                    .get(&watch.symbol)
                    .cloned()
                    .unwrap_or_else(|| json!({"symbol": watch.symbol}))
            })
            .collect()
    }

    fn snapshot(&self) -> Value {
        json!({
            "config":self.config, "stocks":self.rows(), "tradingDay":self.trading_day,
            "marketStatus":self.market_status, "marketTime":self.market_time, "boards":self.cache
        })
    }

    fn put_cache(&mut self, row: Value) -> Result<(), String> {
        self.cache.retain(|old| old["platform"] != row["platform"]);
        self.cache.push(row);
        state::store("cache.json", &self.cache)
    }

    fn save_market(&mut self) -> Result<(), String> {
        self.put_cache(json!({"platform":"stocks","items":self.rows(),"trading_day":self.trading_day,"time":self.market_time}))
    }
}

type Shared = Mutex<Model>;

fn market_update(app: &AppHandle, packet: Value) {
    let visible = window::present(app);
    let event = {
        let shared = app.state::<Shared>();
        let mut model = shared.lock().unwrap();
        if let Some(status) = packet["status"].as_str() {
            model.market_status = status.into();
        }
        let day = packet["trading_day"].as_str().unwrap_or("");
        let reset = day > model.trading_day.as_str();
        if reset {
            model.trading_day = day.into();
            model.quotes.clear();
        }
        let mut changed = Vec::new();
        let mut received = false;
        for quote in packet["quotes"].as_array().into_iter().flatten() {
            let Some(symbol) = quote["symbol"].as_str() else {
                continue;
            };
            if model.config.symbols.iter().any(|row| row.symbol == symbol)
                && (day.is_empty() || day == model.trading_day)
            {
                model.quotes.insert(symbol.into(), quote.clone());
                received = true;
                if visible { changed.push(quote.clone()); }
            }
        }
        if reset || received {
            let now = state::now();
            model.market_time = json!(now);
            if reset || now.saturating_sub(model.last_save) >= 10 {
                if model.save_market().is_ok() {
                    model.last_save = now;
                }
            }
        }
        if !visible { return; }
        json!({"reset":reset,"quotes":changed,"marketStatus":model.market_status,
            "marketTime":model.market_time,"tradingDay":model.trading_day})
    };
    if window::present(app) {
        let _ = app.emit_to("main", "newsx:market", event);
    }
}

fn local(view: &Webview) -> Result<(), String> {
    let url = view.url().map_err(|e| e.to_string())?;
    if view.label() == "main" && url.host_str() == Some("tauri.localhost") {
        Ok(())
    } else {
        Err("此 WebView 无权调用 NewsX".into())
    }
}

#[tauri::command]
fn snapshot(view: Webview, model: tauri::State<'_, Shared>) -> Result<Value, String> {
    local(&view)?;
    Ok(model.lock().unwrap().snapshot())
}

#[tauri::command]
async fn change(
    view: Webview,
    app: AppHandle,
    action: String,
    value: Value,
) -> Result<Config, String> {
    local(&view)?;
    tauri::async_runtime::spawn_blocking(move || {
        let shared = app.state::<Shared>();
        let mut model = shared.lock().unwrap();
        let mut config = model.config.clone();
        let text = value.as_str().unwrap_or("");
        let mut subscription = None;
        match action.as_str() {
            "theme" => {
                if !["dark", "dark-ocean", "dark-plum", "light", "light-jade", "light-rose"].contains(&text) {
                    return Err("主题无效".into());
                }
                config.theme = text.into();
            }
            "top" => config.always_on_top = value.as_bool().ok_or("置顶选项无效")?,
            "mode" if matches!(text, "normal" | "minimal" | "hidden") => {
                config.window_mode = text.into()
            }
            "card" if matches!(text, "stocks" | "weibo" | "cls") => {
                config.minimal_card = text.into()
            }
            "geometry" => {
                config.x = value["x"].as_i64().ok_or("缺少窗口横坐标")? as i32;
                config.y = value["y"].as_i64().ok_or("缺少窗口纵坐标")? as i32;
                config.width = value["width"].as_u64().unwrap_or(332).clamp(332, 900) as u32;
                config.height = value["height"].as_u64().unwrap_or(390).clamp(390, 1040) as u32;
            }
            "add" => {
                let symbol = state::normalize(text).ok_or("股票代码无效")?;
                if config.symbols.iter().any(|row| row.symbol == symbol) {
                    return Err("该股票已添加".into());
                }
                config.symbols.push(Watch {
                    symbol: symbol.clone(),
                    followed: true,
                });
                subscription = Some(("add", symbol));
            }
            "remove" => {
                config.symbols.retain(|row| row.symbol != text);
                subscription = Some(("remove", text.into()));
            }
            "follow" => {
                let row = config
                    .symbols
                    .iter_mut()
                    .find(|row| row.symbol == text)
                    .ok_or("该股票未添加")?;
                row.followed = !row.followed;
            }
            "front" => {
                config.tora_front = state::clean_fronts(text).ok_or("地址格式：tcp://主机:端口")?
            }
            "chartSource" => {
                if !matches!(text, "auto" | "tencent" | "eastmoney") { return Err("图表数据源无效".into()); }
                config.chart_source = text.into();
            }
            "hotMinutes" => {
                config.hot_refresh_minutes =
                    value.as_u64().ok_or("请输入 1–1440 分钟")?.clamp(1, 1440)
            }
            "headlineMinutes" => {
                config.headline_refresh_minutes =
                    value.as_u64().ok_or("请输入 1–1440 分钟")?.clamp(1, 1440)
            }
            _ => return Err("设置无效".into()),
        }
        state::store("config.json", &config)?;
        model.config = config.clone();
        if action == "remove" {
            model.quotes.remove(text);
        }
        if action == "front" {
            model.market_status = if config.tora_front.is_empty() {
                "idle"
            } else {
                "connecting"
            }
            .into();
        }
        drop(model);
        if let Some((verb, symbol)) = subscription {
            app.state::<Worker>().subscription(verb, &symbol)?;
        }
        if action == "front" {
            app.state::<Worker>().configure(&app, &config)?;
        }
        if matches!(action.as_str(), "top" | "mode") {
            window::apply(&app, &config);
        }
        if action == "theme" {
            window::official_theme(&app);
        }
        Ok(config)
    })
    .await
    .map_err(|e| e.to_string())?
}

#[tauri::command]
fn reconnect(view: Webview, app: AppHandle) -> Result<(), String> {
    local(&view)?;
    let config = app.state::<Shared>().lock().unwrap().config.clone();
    app.state::<Worker>().configure(&app, &config)
}

async fn refresh(app: &AppHandle, platform: &str) -> Result<Value, String> {
    let service = app.state::<news::News>();
    let config = app.state::<Shared>().lock().unwrap().config.clone();
    let value = window::while_visible(app, service.board(platform, &config.hot_url)).await?;
    app.state::<Shared>()
        .lock()
        .unwrap()
        .put_cache(value.clone())?;
    if window::present(app) {
        let _ = app.emit_to("main", "newsx:board", &value);
    }
    Ok(value)
}

#[tauri::command]
async fn fetch_news(
    view: Webview,
    app: AppHandle,
    action: String,
    value: String,
    page: Option<u32>,
) -> Result<Value, String> {
    local(&view)?;
    match action.as_str() {
        "weibo" | "cls" => refresh(&app, &action).await,
        "article" => app.state::<news::News>().article(&value).await,
        "posts" | "comments" | "extend" | "account" => {
            let fresh = window::weibo_cookie(&app, "https://m.weibo.cn/").await;
            let session = app.state::<session::Session>();
            let stored = session.header();
            let service = app.state::<news::News>();
            let page = page.unwrap_or(1);
            if action == "account" {
                if !fresh.is_empty() {
                    let result = service.weibo(&action, &value, page, &fresh).await;
                    if let Ok(result) = &result {
                        if result["loggedIn"] == true {
                            let _ = session.save(fresh);
                            return Ok(result.clone());
                        }
                    }
                    if stored.is_empty() || stored == fresh {
                        return result;
                    }
                }
                return service.weibo(&action, &value, page, &stored).await;
            }
            let cookie = if stored.is_empty() { fresh } else { stored };
            let desktop = if action == "posts" {
                window::weibo_cookie(&app, "https://s.weibo.com/").await
            } else {
                String::new()
            };
            if !desktop.is_empty() {
                if let Ok(result) = service.desktop_posts(&value, page, &desktop).await {
                    return Ok(result);
                }
            }
            let mobile = service.weibo(&action, &value, page, &cookie).await;
            let has_mobile_posts = mobile.as_ref().is_ok_and(|result| {
                result["items"]
                    .as_array()
                    .is_some_and(|items| !items.is_empty())
            });
            let result = if action == "posts" && desktop.is_empty() && !has_mobile_posts {
                service.desktop_posts(&value, page, "").await.or(mobile)?
            } else {
                mobile?
            };
            Ok(result)
        }
        _ => Err("资讯指令无效".into()),
    }
}

fn main() {
    let model = Model::load();
    let _ = std::fs::create_dir_all(state::data_dir());
    tauri::Builder::default()
        .manage(Mutex::new(model))
        .manage(Worker::default())
        .manage(window::Native::default())
        .manage(session::Session::load())
        .manage(news::News::new())
        .manage(charts::Charts::new())
        .manage(securities::Securities::load())
        .register_asynchronous_uri_scheme_protocol("newsx-media", |context, request, responder| {
            if context.webview_label() != "main" {
                responder.respond(
                    tauri::http::Response::builder()
                        .status(403)
                        .body(Vec::new())
                        .unwrap(),
                );
                return;
            }
            let app = context.app_handle().clone();
            tauri::async_runtime::spawn(async move {
                let response = app
                    .state::<news::News>()
                    .media(request)
                    .await
                    .unwrap_or_else(|error| {
                        tauri::http::Response::builder()
                            .status(502)
                            .body(error.into_bytes())
                            .unwrap()
                    });
                responder.respond(response);
            });
        })
        .on_menu_event(window::on_menu)
        .setup(|app| {
            let handle = app.handle().clone();
            let config = app.state::<Shared>().lock().unwrap().config.clone();
            window::create(app.handle(), &config)?;
            tauri::async_runtime::spawn(async move {
                if let Err(e) = handle.state::<Worker>().configure(&handle, &config) {
                    market_update(&handle, json!({"status":e}));
                }
                let mut next_hot = 0;
                let mut next_cls = 0;
                let mut previous_intervals = (0, 0);
                let mut was_visible = false;
                let mut last_activity = window::activity_epoch(&handle);
                loop {
                    if !window::present(&handle) {
                        was_visible = false;
                        window::wait_for_activity(&handle, Duration::from_secs(3600)).await;
                        continue;
                    }
                    let activity = window::activity_epoch(&handle);
                    if !was_visible || last_activity != activity {
                        next_hot = 0; next_cls = 0; was_visible = true; last_activity = activity;
                    }
                    let config = handle.state::<Shared>().lock().unwrap().config.clone();
                    let now = state::now();
                    if previous_intervals.0 != 0
                        && previous_intervals.0 != config.hot_refresh_minutes
                    {
                        next_hot = now + config.hot_refresh_minutes * 60;
                    }
                    if previous_intervals.1 != 0
                        && previous_intervals.1 != config.headline_refresh_minutes
                    {
                        next_cls = now + config.headline_refresh_minutes * 60;
                    }
                    previous_intervals =
                        (config.hot_refresh_minutes, config.headline_refresh_minutes);
                    for (platform, next, interval) in [
                        ("weibo", &mut next_hot, previous_intervals.0),
                        ("cls", &mut next_cls, previous_intervals.1),
                    ] {
                        if now >= *next {
                            *next = now + interval * 60;
                            let app = handle.clone();
                            tauri::async_runtime::spawn(async move {
                                if let Err(error) = refresh(&app, platform).await {
                                    if window::present(&app) && error != "组件已隐藏，请求已暂停" {
                                        let _ = app.emit_to("main", "newsx:news-error", json!({"platform":platform,"error":error}));
                                    }
                                }
                            });
                        }
                    }
                    window::wait_for_activity(&handle, Duration::from_secs(10)).await;
                }
            });
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            snapshot,
            change,
            reconnect,
            fetch_news,
            charts::stock_chart,
            charts::index_breadth,
            securities::security_catalog,
            securities::refresh_security_catalog,
            securities::release_security_catalog,
            window::control,
            window::website,
            window::external,
        ])
        .build(tauri::generate_context!())
        .expect("无法启动 NewsX")
        .run(|app, event| {
            if matches!(event, tauri::RunEvent::Exit) {
                app.state::<Worker>().stop();
                let _ = app.state::<Shared>().lock().unwrap().save_market();
            }
        });
}
