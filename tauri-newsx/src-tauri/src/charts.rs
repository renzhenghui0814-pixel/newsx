use crate::{local, state};
use reqwest::header;
use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::{collections::HashMap, sync::{Mutex, atomic::{AtomicU64, Ordering}}, time::{Duration, Instant}};
use tauri::{AppHandle, Manager, Webview};

#[derive(Clone, Serialize, Deserialize)]
pub struct Point {
    time: String, open: f64, high: f64, low: f64, close: f64,
    volume: f64, amount: Option<f64>, average: Option<f64>,
}
#[derive(Clone, Serialize, Deserialize)]
pub struct ChartData {
    symbol: String, name: String, period: String, date: String,
    previous_close: Option<f64>, points: Vec<Point>, source: String,
    source_url: String, fetched_at: u64, adjustment: String,
}
pub struct Charts {
    memory_epoch: AtomicU64,
    cache: Mutex<HashMap<String, (Instant, ChartData)>>,
    breadth: Mutex<HashMap<String, (Instant, IndexBreadth)>>,
}
#[derive(Clone, Serialize)]
pub struct IndexBreadth {
    symbol: String,
    up: Option<u64>,
    flat: Option<u64>,
    down: Option<u64>,
    source: &'static str,
    fetched_at: u64,
    market_time: Option<u64>,
}
fn num(value: &Value) -> Option<f64> {
    value.as_f64().or_else(|| value.as_str()?.parse().ok()).filter(|n| n.is_finite())
}
fn positive(value: &Value) -> Option<f64> { num(value).filter(|n| *n > 0.0) }
fn compact(value: &str) -> String { value.chars().filter(|c| c.is_ascii_digit()).collect() }
fn date_parts(value: &str) -> Option<(i32, u32, u32)> {
    if value.len() != 8 || !value.bytes().all(|c| c.is_ascii_digit()) { return None; }
    let y: i32 = value[..4].parse().ok()?;
    let m: u32 = value[4..6].parse().ok()?;
    let d: u32 = value[6..].parse().ok()?;
    if !(1900..=2200).contains(&y) || !(1..=12).contains(&m) || d == 0 || d > month_days(y, m) { return None; }
    Some((y, m, d))
}
fn month_days(y: i32, m: u32) -> u32 {
    match m { 4 | 6 | 9 | 11 => 30, 2 if y % 4 == 0 && (y % 100 != 0 || y % 400 == 0) => 29, 2 => 28, _ => 31 }
}
fn previous_date(value: &str) -> Option<String> {
    let (mut y, mut m, mut d) = date_parts(value)?;
    if d > 1 { d -= 1; } else { if m > 1 { m -= 1; } else { y -= 1; m = 12; } d = month_days(y, m); }
    Some(format!("{y:04}-{m:02}-{d:02}"))
}
fn session(time: &str) -> bool {
    if time.len() != 4 || !time.bytes().all(|c| c.is_ascii_digit()) { return false; }
    let n = time.parse::<u32>().unwrap_or(9999);
    n % 100 < 60 && ((930..=1130).contains(&n) || (1300..=1500).contains(&n))
}
fn valid(point: &Point) -> bool {
    point.low > 0.0 && point.low <= point.open.min(point.close) && point.high >= point.open.max(point.close) && point.high >= point.low
}
fn lot_size(symbol: &str) -> f64 {
    if symbol.starts_with("SH11") || symbol.starts_with("SZ12") { 10.0 } else { 100.0 }
}
fn ordered(points: &mut Vec<Point>) {
    points.sort_by(|a, b| a.time.cmp(&b.time));
    points.dedup_by(|a, b| a.time == b.time);
}
fn aggregate(points: &[Point], period: &str) -> Vec<Point> {
    if period == "day" { return points.to_vec(); }
    let mut rows: Vec<Point> = Vec::new();
    let mut previous = String::new();
    for point in points {
        let Some((y, m, d)) = date_parts(&point.time) else { continue };
        let key = if period == "month" { point.time[..6].to_owned() } else {
            let year = y - 1;
            let ordinal = year * 365 + year / 4 - year / 100 + year / 400 + (1..m).map(|month| month_days(y, month) as i32).sum::<i32>() + d as i32;
            ((ordinal - 1) / 7).to_string()
        };
        if key != previous { rows.push(point.clone()); previous = key; }
        else if let Some(row) = rows.last_mut() {
            row.time = point.time.clone(); row.high = row.high.max(point.high); row.low = row.low.min(point.low);
            row.close = point.close; row.volume += point.volume;
            row.amount = row.amount.zip(point.amount).map(|(left, right)| left + right);
        }
    }
    rows
}
impl Charts {
    pub fn new() -> Self {
        Self { memory_epoch: AtomicU64::new(0), cache: Mutex::new(HashMap::new()), breadth: Mutex::new(HashMap::new()) }
    }
    pub fn release_memory(&self) {
        self.memory_epoch.fetch_add(1, Ordering::Relaxed);
        self.cache.lock().unwrap().clear();
        self.breadth.lock().unwrap().clear();
    }
    async fn index_breadth(&self, raw_symbol: &str) -> Result<IndexBreadth, String> {
        let epoch = self.memory_epoch.load(Ordering::Relaxed);
        let symbol = state::normalize(raw_symbol).ok_or("指数代码无效")?;
        if !(symbol.starts_with("SH000") || symbol.starts_with("SZ399") || symbol.starts_with("BJ899")) {
            return Err("该证券不是常规沪深京指数".into());
        }
        if let Some((at, data)) = self.breadth.lock().unwrap().get(&symbol) {
            if at.elapsed() < Duration::from_secs(30) { return Ok(data.clone()); }
        }
        let market = if symbol.starts_with("SH") { 1 } else { 0 };
        let secid = format!("{market}.{}", &symbol[2..]);
        let mut errors = Vec::new();
        for host in ["push2.eastmoney.com", "push2delay.eastmoney.com"] {
            let url = format!("https://{host}/api/qt/stock/get?secid={secid}&fields=f57,f58,f86,f113,f114,f115&_={}", state::now());
            let result = self.json(&url, "https://quote.eastmoney.com/").await;
            let root = match result { Ok(root) => root, Err(error) => { errors.push(error); continue; } };
            let data = &root["data"];
            if data["f57"].as_str() != Some(&symbol[2..]) { errors.push("指数统计代码不匹配".into()); continue; }
            // Missing/unsupported fields must remain unknown, not become zero.
            let count = |key: &str| num(&data[key]).filter(|n| *n >= 0.0 && *n <= 100_000.0 && n.fract() == 0.0).map(|n| n as u64);
            // stock/get uses f113/f114/f115 for rising/falling/unchanged
            // counts. f104/f105/f106 belong to other quote attributes here.
            let (up, flat, down) = (count("f113"), count("f115"), count("f114"));
            if up.is_none() && flat.is_none() && down.is_none() { errors.push("数据源未提供该指数的涨跌平家数".into()); continue; }
            let value = IndexBreadth { symbol: symbol.clone(), up, flat, down, source: "东方财富", fetched_at: state::now(), market_time: num(&data["f86"]).filter(|n| *n > 0.0).map(|n| n as u64) };
            let mut cache = self.breadth.lock().unwrap();
            if self.memory_epoch.load(Ordering::Relaxed) != epoch { return Err("组件已隐藏，请求已暂停".into()); }
            cache.retain(|_, (at, _)| at.elapsed() < Duration::from_secs(3600));
            cache.insert(symbol, (Instant::now(), value.clone()));
            return Ok(value);
        }
        Err(errors.join("；"))
    }
    fn cached(&self, key: &str, ttl: u64, force: bool) -> Option<ChartData> {
        if force { return None; }
        self.cache.lock().unwrap().get(key).filter(|(at, _)| at.elapsed() < Duration::from_secs(ttl)).map(|(_, data)| data.clone())
    }
    fn remember(&self, key: String, data: ChartData, epoch: u64) -> ChartData {
        let mut cache = self.cache.lock().unwrap();
        if self.memory_epoch.load(Ordering::Relaxed) != epoch { return data; }
        cache.retain(|_, (at, _)| at.elapsed() < Duration::from_secs(3600));
        cache.insert(key, (Instant::now(), data.clone()));
        // Retain raw histories/time data for at most five securities. Derived
        // day/week/month responses are returned without another cached copy.
        while cache.values().map(|(_, data)| &data.symbol).collect::<std::collections::HashSet<_>>().len() > 5 {
            let oldest = cache.values().min_by_key(|(at, _)| *at).map(|(_, data)| data.symbol.clone());
            if let Some(symbol) = oldest { cache.retain(|_, (_, data)| data.symbol != symbol); }
        }
        data
    }
    async fn fetch(&self, symbol: &str, period: &str, force: bool, trading_date: &str, selection: &str) -> Result<ChartData, String> {
        let epoch = self.memory_epoch.load(Ordering::Relaxed);
        let symbol = state::normalize(symbol).ok_or("证券代码无效")?;
        if !matches!(period, "time" | "day" | "week" | "month") { return Err("图表周期无效".into()); }
        if date_parts(trading_date).is_none() { return Err("图表日期无效，请重新打开行情页".into()); }
        let key = format!("{selection}:{symbol}:{period}:{trading_date}");
        if let Some(data) = self.cached(&key, if period == "time" { 55 } else { 300 }, force) { return Ok(data); }
        let providers: &[&str] = match selection { "tencent" => &["tencent"], "eastmoney" => &["eastmoney"], _ => &["tencent", "eastmoney"] };
        let mut errors = Vec::new();
        for provider in providers {
            let result = if period == "time" {
                if *provider == "tencent" { self.tencent_time(&symbol, trading_date).await } else { self.eastmoney(&symbol, true, trading_date).await }
            } else { self.daily(&symbol, provider, force).await };
            match result {
                Ok(mut data) => {
                    if period != "time" { data.points = aggregate(&data.points, period); data.period = period.into(); }
                    return Ok(if period == "time" { self.remember(key, data, epoch) } else { data });
                }
                Err(error) => errors.push(format!("{}：{error}", if *provider == "tencent" { "腾讯" } else { "东方财富" })),
            }
        }
        Err(errors.join("；"))
    }
    async fn daily(&self, symbol: &str, provider: &str, force: bool) -> Result<ChartData, String> {
        let epoch = self.memory_epoch.load(Ordering::Relaxed);
        let key = format!("{provider}:{symbol}:daily");
        if let Some(data) = self.cached(&key, 300, force) { return Ok(data); }
        let data = if provider == "tencent" { self.tencent_daily(symbol).await? } else { self.eastmoney(symbol, false, "").await? };
        // Only a successfully completed full history is persisted. Incomplete
        // downloads never overwrite it and providers never share histories.
        let _ = state::store(&format!("chart-{provider}-{symbol}.json"), &data);
        Ok(self.remember(key, data, epoch))
    }
    async fn tencent_time(&self, symbol: &str, today: &str) -> Result<ChartData, String> {
        let code = symbol.to_ascii_lowercase();
        let url = format!("https://web.ifzq.gtimg.cn/appstock/app/minute/query?code={code}&_={}", state::now());
        let root = self.json(&url, "https://gu.qq.com/").await?;
        let node = &root["data"][&code];
        let data = &node["data"];
        let date = compact(data["date"].as_str().unwrap_or(""));
        if date != today { return Err(format!("当日分时尚未发布（来源日期 {date}）")); }
        let rows = data["data"].as_array().ok_or("缺少分时数据")?;
        let mut points = Vec::new();
        let mut last_volume = 0.0; let mut last_amount = 0.0;
        for row in rows {
            let fields: Vec<_> = row.as_str().unwrap_or("").split_whitespace().collect();
            let number = |index: usize| fields.get(index)?.parse::<f64>().ok().filter(|n| n.is_finite());
            let Some(time) = fields.first() else { continue };
            let Some(close) = number(1).filter(|n| *n > 0.0) else { continue };
            let cumulative = number(2).unwrap_or(last_volume);
            let cumulative_amount = number(3);
            let volume = (cumulative - last_volume).max(0.0) * lot_size(symbol);
            let amount = cumulative_amount.map(|n| (n - last_amount).max(0.0));
            last_volume = cumulative;
            if let Some(n) = cumulative_amount { last_amount = n; }
            if !session(time) { continue; }
            points.push(Point { time: (*time).into(), open: close, high: close, low: close, close, volume, amount, average: None });
        }
        ordered(&mut points);
        if points.is_empty() { return Err("当日尚无交易时段分时数据".into()); }
        let quote = &node["qt"][&code];
        let previous_close = positive(&node["prec"]).or_else(|| positive(&quote[4]));
        if previous_close.is_none() { return Err("分时缺少有效昨收价".into()); }
        Ok(ChartData { symbol: symbol.into(), name: quote[1].as_str().unwrap_or(symbol).into(), period: "time".into(), date,
            previous_close, points, source: "腾讯财经".into(), source_url: url, fetched_at: state::now(), adjustment: "".into() })
    }
    async fn tencent_daily(&self, symbol: &str) -> Result<ChartData, String> {
        let code = symbol.to_ascii_lowercase();
        let stored: Option<ChartData> = std::fs::read(state::data_dir().join(format!("chart-tencent-{symbol}.json"))).ok().and_then(|raw| serde_json::from_slice(&raw).ok())
            .filter(|data: &ChartData| data.symbol == symbol && data.period == "day" && data.source == "腾讯财经" && !data.points.is_empty() && data.points.iter().all(|p| valid(p) && date_parts(&p.time).is_some()));
        let mut points = Vec::new(); let mut cursor = String::new(); let mut source_url = String::new(); let mut name = symbol.to_owned();
        for page in 0..80 {
            let param = format!("{code},day,,{cursor},640,");
            let mut url = reqwest::Url::parse("https://web.ifzq.gtimg.cn/appstock/app/fqkline/get").unwrap();
            url.query_pairs_mut().append_pair("param", &param).append_pair("_", &state::now().to_string());
            let root = self.json(url.as_str(), "https://gu.qq.com/").await?;
            let node = &root["data"][&code];
            if page == 0 { source_url = url.to_string(); name = node["qt"][&code][1].as_str().unwrap_or(symbol).into(); }
            let rows = node["day"].as_array().ok_or("缺少不复权日 K 数据")?;
            if rows.is_empty() { if page == 0 { return Err("暂无历史 K 线".into()); } break; }
            let mut batch = Vec::new();
            for row in rows {
                let time = compact(row[0].as_str().unwrap_or(""));
                if date_parts(&time).is_none() { continue; }
                let (Some(open), Some(close), Some(high), Some(low)) = (positive(&row[1]), positive(&row[2]), positive(&row[3]), positive(&row[4])) else { continue };
                let point = Point { time, open, high, low, close, volume: num(&row[5]).unwrap_or(0.0).max(0.0) * lot_size(symbol), amount: None, average: None };
                if valid(&point) { batch.push(point); }
            }
            ordered(&mut batch);
            let earliest = batch.first().ok_or("历史 K 线格式无效")?.time.clone();
            if !cursor.is_empty() && earliest >= compact(&cursor) { return Err("历史分页未前进，已停止加载以避免截断数据".into()); }
            if page == 0 {
                if let Some(old) = &stored {
                    let last = &old.points.last().unwrap().time;
                    if earliest <= *last {
                        let mut merged: Vec<_> = old.points.iter().filter(|p| p.time < earliest).cloned().collect();
                        merged.extend(batch); points = merged; break;
                    }
                }
            }
            points.extend(batch);
            if rows.len() < 640 || earliest.as_str() <= "19900101" { break; }
            cursor = previous_date(&earliest).ok_or("历史分页日期无效")?;
            if page == 79 { return Err("历史记录超过分页上限".into()); }
        }
        ordered(&mut points);
        let date = points.last().ok_or("暂无有效 K 线")?.time.clone();
        Ok(ChartData { symbol: symbol.into(), name, period: "day".into(), date, previous_close: None,
            points, source: "腾讯财经".into(), source_url, fetched_at: state::now(), adjustment: "不复权".into() })
    }
    async fn eastmoney(&self, symbol: &str, intraday: bool, today: &str) -> Result<ChartData, String> {
        let market = if symbol.starts_with("SH") { 1 } else { 0 };
        let secid = format!("{market}.{}", &symbol[2..]);
        let endpoint = if intraday { "trends2/get" } else { "kline/get" };
        let mut url = reqwest::Url::parse(&format!("https://push2his.eastmoney.com/api/qt/stock/{endpoint}")).unwrap();
        url.query_pairs_mut().append_pair("secid", &secid).append_pair("fields1", "f1,f2,f3,f4,f5,f6,f7,f8,f9,f10,f11")
            .append_pair("fields2", "f51,f52,f53,f54,f55,f56,f57,f58").append_pair("_", &state::now().to_string());
        if intraday { url.query_pairs_mut().append_pair("ndays", "1").append_pair("iscr", "0").append_pair("iscca", "0"); }
        else { url.query_pairs_mut().append_pair("klt", "101").append_pair("fqt", "0").append_pair("beg", "0").append_pair("end", "20500101").append_pair("lmt", "100000"); }
        let root = self.json(url.as_str(), "https://quote.eastmoney.com/").await?;
        let data = &root["data"];
        let rows = data[if intraday { "trends" } else { "klines" }].as_array().ok_or("暂无图表数据")?;
        let mut points = Vec::new();
        for row in rows {
            let fields: Vec<_> = row.as_str().unwrap_or("").split(',').collect();
            let Some(raw_time) = fields.first() else { continue };
            let digits = compact(raw_time);
            let number = |index: usize| fields.get(index)?.parse::<f64>().ok().filter(|n| n.is_finite());
            let (Some(open), Some(close), Some(high), Some(low)) = (number(1), number(2), number(3), number(4)) else { continue };
            let time = if intraday {
                if digits.len() < 12 { continue; }
                if &digits[..8] != today { return Err(format!("当日分时尚未发布（来源日期 {}）", &digits[..8])); }
                if !session(&digits[8..12]) { continue; }
                digits[8..12].to_owned()
            } else { if date_parts(&digits).is_none() { continue; } digits };
            let point = Point { time, open, high, low, close, volume: number(5).unwrap_or(0.0).max(0.0) * lot_size(symbol), amount: number(6), average: if intraday { number(7) } else { None } };
            if valid(&point) { points.push(point); }
        }
        ordered(&mut points);
        if points.is_empty() { return Err("暂无有效交易数据".into()); }
        let previous_close = positive(&data["preClose"]);
        if intraday && previous_close.is_none() { return Err("分时缺少有效昨收价".into()); }
        let date = if intraday { today.into() } else { points.last().unwrap().time.clone() };
        Ok(ChartData { symbol: symbol.into(), name: data["name"].as_str().unwrap_or(symbol).into(), period: if intraday { "time" } else { "day" }.into(), date,
            previous_close, points, source: "东方财富".into(), source_url: url.to_string(), fetched_at: state::now(), adjustment: if intraday { "" } else { "不复权" }.into() })
    }
    async fn json(&self, url: &str, referer: &str) -> Result<Value, String> {
        // Fail over to the independent provider promptly instead of repeatedly
        // hitting the same failing upstream. Single-source mode reports its error.
        let mut response = crate::http::api().get(url).timeout(Duration::from_secs(9)).header(header::USER_AGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36")
            .header(header::REFERER, referer).send().await.map_err(|e| format!("图表请求失败：{e}"))?
            .error_for_status().map_err(|e| format!("图表接口暂不可用：{e}"))?;
        let mut bytes = Vec::new();
        while let Some(chunk) = response.chunk().await.map_err(|e| e.to_string())? {
            if bytes.len() + chunk.len() > 8_000_000 { return Err("图表响应过大".into()); }
            bytes.extend_from_slice(&chunk);
        }
        serde_json::from_slice(&bytes).map_err(|_| "图表数据格式无效".into())
    }
}
#[tauri::command]
pub async fn stock_chart(view: Webview, app: AppHandle, symbol: String, period: String, force: Option<bool>, trading_date: Option<String>) -> Result<ChartData, String> {
    local(&view)?;
    let selection = app.state::<crate::Shared>().lock().unwrap().config.chart_source.clone();
    let charts = app.state::<Charts>();
    crate::window::while_visible(&app, charts.fetch(&symbol, &period, force.unwrap_or(false), trading_date.as_deref().unwrap_or(""), &selection)).await
}

#[tauri::command]
pub async fn index_breadth(view: Webview, app: AppHandle, symbol: String) -> Result<IndexBreadth, String> {
    local(&view)?;
    let charts = app.state::<Charts>();
    crate::window::while_visible(&app, charts.index_breadth(&symbol)).await
}
