use crate::{local, state};
use reqwest::{header, Client};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::{collections::{BTreeMap, BTreeSet}, error::Error, sync::Mutex, time::Duration};
use tauri::{AppHandle, Emitter, Manager, Webview};

const CACHE_FILE: &str = "securities.json";
const PAGE_SIZE: usize = 100;
const MAX_ITEMS: usize = 50_000;
const HOSTS: [&str; 3] = ["push2.eastmoney.com", "82.push2.eastmoney.com", "push2delay.eastmoney.com"];
// Live A/B shares, Shanghai/Shenzhen indices and the separately listed BJ50.
const GROUPS: [(&str, &str); 2] = [
    ("stock", "m:0+t:6+f:!2,m:0+t:80+f:!2,m:1+t:2+f:!2,m:1+t:23+f:!2,m:0+t:81+s:262144+f:!2,m:0+t:7+f:!2,m:1+t:3+f:!2"),
    ("index", "m:1+t:1,m:0+t:5,i:0.899050"),
];


#[derive(Clone, Deserialize, Serialize)]
pub struct Security { symbol: String, name: String, kind: String }

#[derive(Clone, Default, Deserialize, Serialize)]
pub struct Catalog {
    items: Vec<Security>, updated_at: u64, source: String,
    #[serde(skip)] refreshing: bool,
    #[serde(skip)] error: Option<String>,
    #[serde(skip)] progress: Option<String>,
    #[serde(skip)] session: Option<String>,
}

#[derive(Clone, Serialize)]
pub struct Snapshot {
    #[serde(flatten)] catalog: Catalog,
    refreshing: bool, error: Option<String>, progress: Option<String>, session: Option<String>,
}

pub struct Securities { catalog: Mutex<Catalog> }

fn cached(name: &str) -> Option<Catalog> {
    std::fs::read(state::data_dir().join(name)).ok()
        .and_then(|raw| serde_json::from_slice::<Catalog>(&raw).ok())
        .filter(|data| !data.items.is_empty() && data.items.len() <= MAX_ITEMS
            && data.items.iter().all(|item| state::normalize(&item.symbol).as_deref() == Some(item.symbol.as_str())
                && !item.name.trim().is_empty() && matches!(item.kind.as_str(), "stock" | "index")))
}


fn load_cache() -> Catalog {
    let mut catalog = cached(CACHE_FILE).unwrap_or_default();
    let mut items: BTreeMap<_, _> = catalog.items.into_iter().map(|item| (item.symbol.clone(), item)).collect();
    let original_time = catalog.updated_at;
    for (kind, _) in GROUPS {
        if let Some(group) = cached(&format!("securities-{kind}.json")) {
            if group.updated_at >= original_time && group.items.iter().all(|item| item.kind == kind) {
                items.retain(|_, item| item.kind != kind);
                items.extend(group.items.into_iter().map(|item| (item.symbol.clone(), item)));
                catalog.updated_at = catalog.updated_at.max(group.updated_at);
            }
        }
    }
    catalog.items = items.into_values().collect();
    if !catalog.items.is_empty() { catalog.source = "东方财富".into(); }
    catalog
}

impl Securities {
    pub fn load() -> Self {
        Self {
            // Do not read or download the catalog until the add dialog opens.
            catalog: Mutex::new(Catalog::default()),
        }
    }

    fn snapshot(&self) -> Snapshot {
        let catalog = self.catalog.lock().unwrap();
        Snapshot { catalog: catalog.clone(), refreshing: catalog.refreshing,
            error: catalog.error.clone(), progress: catalog.progress.clone(), session: catalog.session.clone() }
    }

    fn active(&self, session: &str) -> bool {
        self.catalog.lock().unwrap().session.as_deref() == Some(session)
    }

    fn open(&self, session: String) -> Snapshot {
        let mut catalog = self.catalog.lock().unwrap();
        if catalog.session.as_ref() != Some(&session) {
            *catalog = load_cache();
            catalog.session = Some(session);
        }
        drop(catalog);
        self.snapshot()
    }

    fn release(&self, session: &str) {
        let mut catalog = self.catalog.lock().unwrap();
        if catalog.session.as_deref() == Some(session) { *catalog = Catalog::default(); }
    }

    fn publish(&self, app: &AppHandle, session: &str) {
        let snapshot = self.snapshot();
        if snapshot.session.as_deref() == Some(session) {
            let _ = app.emit_to("main", "newsx:securities", snapshot);
        }
    }

    fn progress(&self, app: &AppHandle, session: &str, message: String) {
        let mut catalog = self.catalog.lock().unwrap();
        if catalog.session.as_deref() != Some(session) { return; }
        catalog.progress = Some(message.clone());
        let _ = app.emit_to("main", "newsx:securities-progress", json!({ "progress": message, "session": session }));
    }

    pub async fn refresh(&self, app: &AppHandle, session: &str) {
        {
            let mut catalog = self.catalog.lock().unwrap();
            if catalog.session.as_deref() != Some(session) || catalog.refreshing { return; }
            catalog.refreshing = true; catalog.error = None;
            catalog.progress = Some("准备下载证券列表".into());
        }
        self.publish(app, session);
        let mut errors = Vec::new();
        for (kind, filter) in GROUPS {
            // All page buffers belong to this future. Closing the dialog drops
            // the request and buffers within one cancellation interval.
            let mut download = Box::pin(self.download(app, session, kind, filter));
            let result = loop {
                if !self.active(session) { return; }
                if let Ok(result) = tokio::time::timeout(Duration::from_millis(100), download.as_mut()).await { break result; }
            };
            match result {
                Ok(items) => {
                    let group = Catalog { items, updated_at: state::now(), source: "东方财富".into(), ..Catalog::default() };
                    let mut catalog = self.catalog.lock().unwrap();
                    if catalog.session.as_deref() != Some(session) { return; }
                    if let Err(error) = state::store(&format!("securities-{kind}.json"), &group) {
                        errors.push(format!("缓存保存失败：{error}"));
                    }
                    catalog.items.retain(|item| item.kind != kind);
                    catalog.items.extend(group.items);
                    catalog.items.sort_by(|left, right| left.symbol.cmp(&right.symbol));
                    catalog.updated_at = group.updated_at; catalog.source = group.source;
                    drop(catalog);
                    self.publish(app, session);
                }
                Err(error) => {
                    errors.push(format!("{}：{error}", if kind == "stock" { "股票目录" } else { "指数目录" }));
                    break;
                }
            }
        }
        {
            let mut catalog = self.catalog.lock().unwrap();
            if catalog.session.as_deref() != Some(session) { return; }
            catalog.refreshing = false; catalog.progress = None;
            if errors.is_empty() {
                if let Err(error) = state::store(CACHE_FILE, &*catalog) { errors.push(format!("缓存保存失败：{error}")); }
            }
            if !errors.is_empty() { catalog.error = Some(errors.join("；")); }
        }
        self.publish(app, session);
    }

    async fn download(&self, app: &AppHandle, session: &str, kind: &str, filter: &str) -> Result<Vec<Security>, String> {
        let name = if kind == "stock" { "股票" } else { "指数" };
        let (total, first) = self.page(app, session, name, filter, 1, None).await?;
        let pages = total.div_ceil(PAGE_SIZE);
        let mut rows = first;
        self.progress(app, session, format!("{name} 1/{pages} 页"));
        for number in 2..=pages {
            tokio::time::sleep(Duration::from_millis(180)).await;
            let (page_total, page_rows) = self.page(app, session, name, filter, number, Some(pages)).await?;
            if page_total != total { return Err("目录内容已变化，请刷新以获取最新分页".into()); }
            rows.extend(page_rows);
            self.progress(app, session, format!("{name} {number}/{pages} 页"));
        }
        let mut group = BTreeMap::new(); let mut received = BTreeSet::new();
        for row in rows {
            let code = row["f12"].as_str().ok_or("证券目录缺少代码")?;
            let market = row["f13"].as_u64().ok_or("证券目录缺少交易所")?;
            received.insert((market, code.to_owned()));
            if code.len() != 6 || !code.bytes().all(|c| c.is_ascii_digit()) { continue; }
            let name = row["f14"].as_str().filter(|name| !name.trim().is_empty()).ok_or("证券目录缺少名称")?;
            let prefix = match market {
                1 => "SH",
                0 if (kind == "index" && code.starts_with("899")) || (kind == "stock" && code.starts_with(['4', '8', '9'])) => "BJ",
                0 => "SZ",
                _ => return Err("证券目录交易所无效".into()),
            };
            let symbol = format!("{prefix}{code}");
            group.insert(symbol.clone(), Security { symbol, name: name.trim().into(), kind: kind.into() });
        }
        if received.len() != total { return Err("证券目录分页不完整，请重新刷新".into()); }
        if group.is_empty() { return Err("目录未提供当前支持的六位证券代码".into()); }
        Ok(group.into_values().collect())
    }

    async fn page(&self, app: &AppHandle, session: &str, name: &str, filter: &str, number: usize, pages: Option<usize>) -> Result<(usize, Vec<Value>), String> {
        let location = pages.map_or_else(|| format!("{name} 第 {number} 页"), |pages| format!("{name} {number}/{pages} 页"));
        self.progress(app, session, location);
        let mut last_error = String::new();
        for attempt in 0..5 {
            match page_once(crate::http::catalog(), HOSTS[attempt % HOSTS.len()], filter, number).await {
                Ok(data) => return Ok(data),
                Err(error) => last_error = error,
            }
            if attempt < 4 {
                let delay = 1 + attempt as u64 % 3;
                tokio::time::sleep(Duration::from_secs(delay)).await;
            }
        }
        Err(format!("第 {number} 页尝试 5 次均失败，请点击刷新数据源重试。{last_error}"))
    }
}

fn network_error(error: reqwest::Error) -> String {
    let mut message = error.to_string(); let mut cause = error.source();
    while let Some(error) = cause {
        message.push_str("；"); message.push_str(&error.to_string()); cause = error.source();
    }
    message
}

async fn page_once(client: &Client, host: &str, filter: &str, number: usize) -> Result<(usize, Vec<Value>), String> {
    let mut url = reqwest::Url::parse(&format!("https://{host}/api/qt/clist/get")).unwrap();
    url.query_pairs_mut().append_pair("pn", &number.to_string()).append_pair("pz", &PAGE_SIZE.to_string())
        .append_pair("po", "0").append_pair("np", "1").append_pair("fid", "f12")
        .append_pair("fs", filter).append_pair("fields", "f12,f13,f14");
    let mut response = client.get(url).header(header::REFERER, "https://quote.eastmoney.com/")
        .header(header::CONNECTION, "close")
        .header(header::USER_AGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36")
        .send().await.map_err(network_error)?.error_for_status().map_err(network_error)?;
    let mut bytes = Vec::new();
    while let Some(chunk) = response.chunk().await.map_err(network_error)? {
        if bytes.len() + chunk.len() > 1_000_000 { return Err("证券目录分页响应过大".into()); }
        bytes.extend_from_slice(&chunk);
    }
    let root: Value = serde_json::from_slice(&bytes).map_err(|_| "证券目录响应格式无效")?;
    let data = &root["data"];
    let total = data["total"].as_u64().filter(|n| *n > 0 && *n <= MAX_ITEMS as u64).ok_or("证券目录总数无效")? as usize;
    let rows = data["diff"].as_array().ok_or("证券目录缺少分页数据")?;
    let expected = PAGE_SIZE.min(total.saturating_sub((number - 1) * PAGE_SIZE));
    if rows.len() != expected { return Err("证券目录分页数量不完整".into()); }
    Ok((total, rows.clone()))
}


#[tauri::command]
pub fn security_catalog(view: Webview, app: AppHandle, session: String) -> Result<Snapshot, String> {
    local(&view)?;
    Ok(app.state::<Securities>().open(session))
}

#[tauri::command]
pub fn release_security_catalog(view: Webview, app: AppHandle, session: String) -> Result<(), String> {
    local(&view)?;
    app.state::<Securities>().release(&session);
    Ok(())
}

#[tauri::command]
pub async fn refresh_security_catalog(view: Webview, app: AppHandle, session: String) -> Result<Snapshot, String> {
    local(&view)?;
    let service = app.state::<Securities>();
    service.refresh(&app, &session).await;
    Ok(service.snapshot())
}
