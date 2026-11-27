use crate::{local, state};
use reqwest::{header, Client};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::{collections::{BTreeMap, BTreeSet}, error::Error, sync::Mutex, time::{Duration, Instant}};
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
}

#[derive(Clone, Serialize)]
pub struct Snapshot {
    #[serde(flatten)] catalog: Catalog,
    refreshing: bool, error: Option<String>, progress: Option<String>,
}

struct PartialGroup {
    started: Instant, total: usize, pages: BTreeMap<usize, Vec<Value>>,
}

pub struct Securities {
    client: Client,
    catalog: Mutex<Catalog>,
    partial: Mutex<BTreeMap<String, PartialGroup>>,
    completed: Mutex<BTreeMap<String, Instant>>,
    diagnostics: Mutex<Vec<String>>,
}

fn cached(name: &str) -> Option<Catalog> {
    std::fs::read(state::data_dir().join(name)).ok()
        .and_then(|raw| serde_json::from_slice::<Catalog>(&raw).ok())
        .filter(|data| !data.items.is_empty() && data.items.len() <= MAX_ITEMS
            && data.items.iter().all(|item| state::normalize(&item.symbol).as_deref() == Some(item.symbol.as_str())
                && !item.name.trim().is_empty() && matches!(item.kind.as_str(), "stock" | "index")))
}

impl Securities {
    pub fn load() -> Self {
        let mut catalog = cached(CACHE_FILE).unwrap_or_default();
        let mut items: BTreeMap<_, _> = catalog.items.into_iter().map(|item| (item.symbol.clone(), item)).collect();
        let original_time = catalog.updated_at;
        // A completed group survives even if the other group failed on the
        // previous launch. Never replace a good group with an incomplete page.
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
        Self {
            // Do not reuse upstream sockets that the quote service may have
            // already closed. Preserve normal system proxy behavior.
            client: Client::builder().http1_only().pool_max_idle_per_host(0)
                .connect_timeout(Duration::from_secs(4)).timeout(Duration::from_secs(12))
                .build().expect("证券目录 HTTP client"),
            catalog: Mutex::new(catalog), partial: Mutex::new(BTreeMap::new()),
            completed: Mutex::new(BTreeMap::new()), diagnostics: Mutex::new(Vec::new()),
        }
    }

    fn snapshot(&self) -> Snapshot {
        let catalog = self.catalog.lock().unwrap();
        Snapshot { catalog: catalog.clone(), refreshing: catalog.refreshing,
            error: catalog.error.clone(), progress: catalog.progress.clone() }
    }

    fn publish(&self, app: &AppHandle) { let _ = app.emit_to("main", "newsx:securities", self.snapshot()); }

    fn progress(&self, app: &AppHandle, kind: &str, page: usize, pages: usize) {
        let name = if kind == "stock" { "股票" } else { "指数" };
        let progress = format!("{name} {page}/{pages} 页");
        self.catalog.lock().unwrap().progress = Some(progress.clone());
        let _ = app.emit_to("main", "newsx:securities-progress", json!({ "progress": progress }));
    }

    fn diagnostic(&self, detail: String) {
        let mut entries = self.diagnostics.lock().unwrap();
        if entries.len() >= 30 { entries.remove(0); }
        entries.push(detail);
    }

    pub async fn refresh(&self, app: &AppHandle) {
        {
            let mut catalog = self.catalog.lock().unwrap();
            if catalog.refreshing { return; }
            catalog.refreshing = true; catalog.error = None; catalog.progress = Some("准备更新目录".into());
        }
        self.diagnostics.lock().unwrap().clear(); self.publish(app);
        let mut errors = Vec::new();
        for (kind, filter) in GROUPS {
            // Retrying resumes the failed group, keeping successful downloads.
            let recent = self.completed.lock().unwrap().get(kind).is_some_and(|at| at.elapsed() < Duration::from_secs(600));
            if recent { continue; }
            let result = tokio::time::timeout(Duration::from_secs(180), self.download(app, kind, filter)).await;
            match result {
                Ok(Ok(items)) => {
                    let group = Catalog { items, updated_at: state::now(), source: "东方财富".into(), ..Catalog::default() };
                    if let Err(error) = state::store(&format!("securities-{kind}.json"), &group) {
                        self.diagnostic(format!("{kind} 缓存保存失败：{error}"));
                    }
                    {
                        let mut catalog = self.catalog.lock().unwrap();
                        catalog.items.retain(|item| item.kind != kind);
                        catalog.items.extend(group.items);
                        catalog.items.sort_by(|left, right| left.symbol.cmp(&right.symbol));
                        catalog.updated_at = group.updated_at; catalog.source = group.source;
                    }
                    self.completed.lock().unwrap().insert(kind.into(), Instant::now());
                    self.publish(app);
                }
                Ok(Err(error)) => errors.push(format!("{}：{error}", if kind == "stock" { "股票目录" } else { "指数目录" })),
                Err(_) => errors.push(format!("{}更新超时，点击重试可继续下载", if kind == "stock" { "股票目录" } else { "指数目录" })),
            }
        }
        {
            let mut catalog = self.catalog.lock().unwrap();
            catalog.refreshing = false; catalog.progress = None;
            if errors.is_empty() {
                if let Err(error) = state::store(CACHE_FILE, &*catalog) {
                    catalog.error = Some(format!("目录已加载，本地缓存保存失败：{error}"));
                }
            } else { catalog.error = Some(errors.join("；")); }
        }
        let snapshot = self.snapshot();
        let _ = state::store("securities-status.json", &json!({
            "count": snapshot.catalog.items.len(), "updated_at": snapshot.catalog.updated_at,
            "checked_at": state::now(), "error": snapshot.error,
            "diagnostics": &*self.diagnostics.lock().unwrap(),
        }));
        self.publish(app);
    }

    async fn download(&self, app: &AppHandle, kind: &str, filter: &str) -> Result<Vec<Security>, String> {
        let resume = self.partial.lock().unwrap().get(kind)
            .filter(|group| group.started.elapsed() < Duration::from_secs(600)).map(|group| group.total);
        let total = if let Some(total) = resume { total } else {
            self.progress(app, kind, 0, 1);
            let (total, first) = self.page(filter, 1).await?;
            self.partial.lock().unwrap().insert(kind.into(), PartialGroup {
                started: Instant::now(), total, pages: BTreeMap::from([(1, first)]),
            });
            total
        };
        let pages = total.div_ceil(PAGE_SIZE);
        for number in 1..=pages {
            if self.partial.lock().unwrap().get(kind).is_some_and(|group| group.pages.contains_key(&number)) { continue; }
            self.progress(app, kind, number - 1, pages);
            // Serial, paced requests avoid bursts against the quote endpoint.
            tokio::time::sleep(Duration::from_millis(180)).await;
            let (page_total, rows) = self.page(filter, number).await?;
            if page_total != total {
                self.partial.lock().unwrap().remove(kind);
                return Err("目录内容已变化，请重试以获取最新分页".into());
            }
            self.partial.lock().unwrap().get_mut(kind).unwrap().pages.insert(number, rows);
        }
        let rows: Vec<Value> = self.partial.lock().unwrap().get(kind).unwrap().pages.values().flatten().cloned().collect();
        let mut group = BTreeMap::new(); let mut received = BTreeSet::new();
        for row in rows {
            let code = row["f12"].as_str().ok_or("证券目录缺少代码")?;
            let market = row["f13"].as_u64().ok_or("证券目录缺少交易所")?;
            received.insert((market, code.to_owned()));
            // Eight-digit derived indices exceed the worker's code format.
            if code.len() != 6 || !code.bytes().all(|c| c.is_ascii_digit()) { continue; }
            let name = row["f14"].as_str().filter(|name| !name.trim().is_empty()).ok_or("证券目录缺少名称")?;
            let prefix = match market {
                1 => "SH",
                0 if (kind == "index" && code.starts_with("899"))
                    || (kind == "stock" && code.starts_with(['4', '8', '9'])) => "BJ",
                0 => "SZ",
                _ => return Err("证券目录交易所无效".into()),
            };
            let symbol = format!("{prefix}{code}");
            group.insert(symbol.clone(), Security { symbol, name: name.trim().into(), kind: kind.into() });
        }
        if received.len() != total {
            self.partial.lock().unwrap().remove(kind);
            return Err("证券目录分页不完整，请重试".into());
        }
        if group.is_empty() { return Err("目录未提供当前支持的六位证券代码".into()); }
        self.partial.lock().unwrap().remove(kind);
        self.progress(app, kind, pages, pages);
        Ok(group.into_values().collect())
    }

    async fn page(&self, filter: &str, number: usize) -> Result<(usize, Vec<Value>), String> {
        // Fail over at the failed page, not at the whole-directory level.
        for attempt in 0..6 {
            let host = HOSTS[attempt % HOSTS.len()];
            match page_once(&self.client, host, filter, number).await {
                Ok(data) => return Ok(data),
                Err(error) => self.diagnostic(format!("{host} 第{number}页，第{}次：{error}", attempt + 1)),
            }
            if attempt < 5 { tokio::time::sleep(Duration::from_millis(400 * (attempt as u64 + 1))).await; }
        }
        Err(format!("第 {number} 页暂时无法下载，点击重试可继续"))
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
pub fn security_catalog(view: Webview, app: AppHandle) -> Result<Snapshot, String> {
    local(&view)?;
    Ok(app.state::<Securities>().snapshot())
}

#[tauri::command]
pub async fn refresh_security_catalog(view: Webview, app: AppHandle) -> Result<Snapshot, String> {
    local(&view)?;
    let service = app.state::<Securities>();
    service.refresh(&app).await;
    Ok(service.snapshot())
}
