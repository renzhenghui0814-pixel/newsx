use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::{
    fs,
    path::PathBuf,
    time::{SystemTime, UNIX_EPOCH},
};

#[derive(Clone, Serialize, Deserialize)]
pub struct Watch {
    pub symbol: String,
    #[serde(default = "on")]
    pub followed: bool,
}

fn on() -> bool {
    true
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct Config {
    pub theme: String,
    pub opacity: f64,
    pub always_on_top: bool,
    pub window_mode: String,
    pub minimal_card: String,
    pub x: i32,
    pub y: i32,
    pub width: u32,
    pub height: u32,
    pub symbols: Vec<Watch>,
    pub tora_front: String,
    pub chart_source: String,
    pub hot_url: String,
    pub hot_refresh_minutes: u64,
    pub headline_refresh_minutes: u64,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            theme: "dark".into(),
            opacity: 0.86,
            always_on_top: true,
            window_mode: "normal".into(),
            minimal_card: "stocks".into(),
            x: -1,
            y: -1,
            width: 332,
            height: 390,
            symbols: ["SH600519", "SZ000001"]
                .map(|symbol| Watch {
                    symbol: symbol.into(),
                    followed: true,
                })
                .to_vec(),
            tora_front: String::new(),
            chart_source: "auto".into(),
            hot_url: String::new(),
            hot_refresh_minutes: 10,
            headline_refresh_minutes: 10,
        }
    }
}

pub fn legacy_dir() -> PathBuf {
    std::env::var_os("APPDATA")
        .map(PathBuf::from)
        .unwrap_or_default()
        .join("NewsXWidget")
}

pub fn data_dir() -> PathBuf {
    legacy_dir().with_file_name("NewsXTauri")
}

pub fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs()
}

pub fn store<T: Serialize>(name: &str, data: &T) -> Result<(), String> {
    let dir = data_dir();
    fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    let file = dir.join(name);
    let temporary = file.with_extension("tmp");
    fs::write(
        &temporary,
        serde_json::to_vec(data).map_err(|e| e.to_string())?,
    )
    .map_err(|e| e.to_string())?;
    fs::rename(temporary, file).map_err(|e| e.to_string())
}

fn read(name: &str) -> Value {
    fs::read(data_dir().join(name))
        .or_else(|_| fs::read(legacy_dir().join(name)))
        .ok()
        .and_then(|bytes| serde_json::from_slice(&bytes).ok())
        .unwrap_or_default()
}

pub fn load_config() -> Config {
    let mut raw = read("config.json");
    if let Some(object) = raw.as_object_mut() {
        if !object.contains_key("window_mode")
            && object.get("minimal_mode").and_then(Value::as_bool) == Some(true)
        {
            object.insert("window_mode".into(), json!("minimal"));
        }
        let followed = object
            .get("followed_symbols")
            .and_then(Value::as_array)
            .cloned();
        if let Some(symbols) = object.get_mut("symbols").and_then(Value::as_array_mut) {
            for row in symbols {
                if let Some(s) = row.as_str() {
                    let on = followed
                        .as_ref()
                        .is_none_or(|list| list.iter().any(|item| item == s));
                    *row = json!({"symbol": s, "followed": on});
                }
            }
        }
    }
    let mut config: Config = serde_json::from_value(raw).unwrap_or_default();
    config.width = config.width.clamp(332, 900);
    config.height = config.height.clamp(390, 1040);
    config.opacity = config.opacity.clamp(0.45, 1.0);
    config.hot_refresh_minutes = config.hot_refresh_minutes.clamp(1, 1440);
    config.headline_refresh_minutes = config.headline_refresh_minutes.clamp(1, 1440);
    config.symbols.retain_mut(|row| {
        if let Some(valid) = normalize(&row.symbol) {
            row.symbol = valid;
            true
        } else {
            false
        }
    });
    config
}

pub fn normalize(raw: &str) -> Option<String> {
    let raw = raw.trim().to_uppercase();
    if !raw.is_ascii() {
        return None;
    }
    let (prefix, digits) = match raw.len() {
        8 => raw.split_at(2),
        9 if raw.as_bytes()[6] == b'.' => (&raw[7..], &raw[..6]),
        6 => (
            match raw.as_bytes()[0] {
                b'6' => "SH",
                b'0' | b'3' => "SZ",
                b'4' | b'8' | b'9' => "BJ",
                _ => return None,
            },
            raw.as_str(),
        ),
        _ => return None,
    };
    (matches!(prefix, "SH" | "SZ" | "BJ") && digits.bytes().all(|b| b.is_ascii_digit()))
        .then(|| format!("{prefix}{digits}"))
}

pub fn clean_fronts(raw: &str) -> Option<String> {
    if raw.trim().is_empty() {
        return Some(String::new());
    }
    let mut fronts = Vec::new();
    for item in raw.split(',').map(str::trim) {
        let (host, port) = item.strip_prefix("tcp://")?.rsplit_once(':')?;
        if host.is_empty()
            || !host
                .bytes()
                .all(|c| c.is_ascii_alphanumeric() || b"_.-".contains(&c))
            || port.parse::<u16>().ok()? == 0
        {
            return None;
        }
        fronts.push(item);
    }
    Some(fronts.join(","))
}

pub fn load_cache() -> Vec<Value> {
    read("cache.json").as_array().cloned().unwrap_or_default()
}
