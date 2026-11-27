use regex::Regex;
use reqwest::{header, Client, Url};
use scraper::{ElementRef, Html, Selector};
use serde_json::{json, Value};
use std::{collections::HashSet, sync::Mutex, time::Duration};

pub use tokio::time::sleep;

const DESKTOP: &str = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
const MOBILE: &str = "Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 Version/17.0 Mobile/15E148 Safari/604.1";
const HOT: &str = "https://weibo.com/ajax/statuses/hot_band";
const SNAPSHOT: &str = "https://solarhell.github.io/hot-search-crawler/latest.json";
// MD5 of the lowercase hexadecimal SHA-1 of the exact query parameters.
const HEADLINES: &str = "https://www.cls.cn/v3/depth/home/assembled/1000?appName=CailianpressWeb&os=web&sv=8.7.9&sign=10bdc2da403ad7415bb639aa22dc6cd3";

pub struct News {
    client: Client,
    media: Client,
    visitor: Mutex<String>,
}

impl News {
    pub fn new() -> Self {
        Self {
            client: Client::builder()
                .timeout(Duration::from_secs(12))
                .build()
                .expect("HTTP client"),
            media: Client::builder()
                .timeout(Duration::from_secs(25))
                .redirect(reqwest::redirect::Policy::custom(|attempt| {
                    if attempt.previous().len() < 5 && media_host(attempt.url()).is_some() {
                        attempt.follow()
                    } else {
                        attempt.error("无效的媒体重定向")
                    }
                }))
                .build()
                .expect("media client"),
            visitor: Mutex::new(String::new()),
        }
    }

    async fn get(
        &self,
        url: &str,
        referer: &str,
        cookie: &str,
        mobile: bool,
    ) -> Result<String, String> {
        let mut request = self
            .client
            .get(url)
            .header(header::USER_AGENT, if mobile { MOBILE } else { DESKTOP });
        if !referer.is_empty() {
            request = request.header(header::REFERER, referer);
        }
        if !cookie.is_empty() {
            request = request.header(header::COOKIE, cookie);
        }
        let mut response = request
            .send()
            .await
            .and_then(reqwest::Response::error_for_status)
            .map_err(|e| e.to_string())?;
        let mut bytes = Vec::new();
        while let Some(chunk) = response.chunk().await.map_err(|e| e.to_string())? {
            if bytes.len() + chunk.len() > 5_000_000 {
                return Err("响应内容过大".into());
            }
            bytes.extend_from_slice(&chunk);
        }
        Ok(String::from_utf8_lossy(&bytes).into_owned())
    }

    async fn json(
        &self,
        url: &str,
        referer: &str,
        cookie: &str,
        mobile: bool,
    ) -> Result<Value, String> {
        serde_json::from_str(&self.get(url, referer, cookie, mobile).await?)
            .map_err(|e| e.to_string())
    }

    pub async fn board(&self, platform: &str, custom: &str) -> Result<Value, String> {
        let (items, origin) = if platform == "cls" {
            let root = self
                .json(HEADLINES, "https://www.cls.cn/", "", false)
                .await?;
            let mut seen = HashSet::new();
            let mut rows: Vec<Value> = entries(&root["data"]["top_article"]).chain(entries(&root["data"]["depth_list"]))
                .filter_map(|row| {
                    let id: u64 = text(&row["id"]).parse().ok()?;
                    let title = row["title"].as_str()?.trim();
                    if id == 0 || title.is_empty() || row["is_ad"] == true || !seen.insert(id) { return None; }
                    Some(json!({"id":id,"title":title,"brief":row["brief"],"source":row["source"],
                        "published_at":row["ctime"],"image":first(&row["image"],&row["img"]),
                        "reading_num":row["reading_num"],"url":format!("https://www.cls.cn/detail/{id}")}))
                }).collect();
            rows.sort_by_key(|row| {
                std::cmp::Reverse(text(&row["published_at"]).parse::<u64>().unwrap_or(0))
            });
            rows.truncate(30);
            (rows, "")
        } else {
            let official = self
                .json(HOT, "https://weibo.com/", "", false)
                .await
                .unwrap_or_default();
            let mut seen = HashSet::new();
            let mut rows: Vec<Value> = entries(&official["data"]["band_list"]).filter_map(|row| {
                let rank = text(&row["realpos"]).parse::<u32>().ok()?;
                let word = row["word"].as_str()?.trim();
                let title = word.trim_matches('#');
                if rank == 0 || title.is_empty() || !seen.insert(title) { return None; }
                let url = query("https://s.weibo.com/weibo", &[("q", row["word_scheme"].as_str().unwrap_or(word))]);
                Some(json!({"rank":rank,"title":title,"url":url,"hot":first(&row["raw_hot"],&row["num"]),
                    "tag":first(&row["label_name"],&row["icon_desc"])}))
            }).take(60).collect();
            if rows.is_empty() {
                let hot_url = "https://s.weibo.com/top/summary?cate=realtimehot";
                let html = self
                    .get(hot_url, "https://s.weibo.com/", "", false)
                    .await
                    .unwrap_or_default();
                let doc = Html::parse_document(&html);
                let rank = selector(".td-01");
                let title = selector(".td-02 a");
                let heat = selector(".td-02 span");
                let base = Url::parse(hot_url).unwrap();
                rows = doc.select(&selector("#pl_top_realtimehot tr")).filter_map(|row| {
                    let rank = node_text(row.select(&rank).next()?).parse::<u32>().ok()?;
                    let link = row.select(&title).next()?;
                    let url = base.join(link.attr("href")?).ok()?;
                    if rank == 0 || url.scheme() != "https" { return None; }
                    let hot = row.select(&heat).next().map(node_text).unwrap_or_default();
                    Some(json!({"rank":rank,"title":node_text(link),"url":url.as_str(),"hot":hot}))
                }).take(60).collect();
            }
            if rows.is_empty() {
                let url = if custom.starts_with("https://") && custom != HOT {
                    custom
                } else {
                    SNAPSHOT
                };
                let value = self.json(url, "", "", false).await?;
                let board = entries(&value["boards"]).find(|row| row["platform"] == "weibo");
                (
                    board
                        .map(|row| entries(&row["items"]).take(30).cloned().collect())
                        .unwrap_or_default(),
                    "快照",
                )
            } else {
                (rows, "官方")
            }
        };
        if items.is_empty() {
            return Err("暂未取得可用内容".into());
        }
        Ok(json!({"platform":platform,"items":items,"time":crate::state::now(),"origin":origin}))
    }

    pub async fn article(&self, url: &str) -> Result<Value, String> {
        let url = article_url(url)?;
        let html = self
            .get(url.as_str(), "https://www.cls.cn/", "", false)
            .await?;
        let root = Html::parse_document(&html);
        let script = root
            .select(&selector("script#__NEXT_DATA__"))
            .next()
            .ok_or("正文不可用")?;
        let raw: Value =
            serde_json::from_str(&script.text().collect::<String>()).map_err(|e| e.to_string())?;
        let detail = &raw["props"]["pageProps"]["articleDetail"];
        let content = detail["content"]
            .as_str()
            .filter(|s| !s.is_empty())
            .ok_or("正文不可用")?;
        let doc = Html::parse_fragment(content);
        let mut blocks = Vec::new();
        let mut images = HashSet::new();
        for node in doc.select(&selector("p, img, blockquote, h2, h3")) {
            if node.value().name() == "img" {
                if let Some(url) = node.attr("src").and_then(safe_url) {
                    if images.insert(url.clone()) {
                        blocks.push(json!({"type":"image","url":url}));
                    }
                }
            } else {
                let text = node_text(node);
                if !text.is_empty() {
                    blocks.push(json!({"type":"text","text":text}));
                }
            }
        }
        if !blocks.iter().any(|row| row["type"] == "text") {
            let body = plain(content);
            if !body.is_empty() {
                blocks.insert(0, json!({"type":"text","text":body}));
            }
        }
        for url in entries(&detail["images"])
            .filter_map(|row| row.as_str())
            .filter_map(safe_url)
        {
            if images.insert(url.clone()) {
                blocks.push(json!({"type":"image","url":url}));
            }
        }
        if blocks.is_empty() {
            return Err("财联社未返回可显示的正文".into());
        }
        Ok(
            json!({"title":detail["title"],"source":detail["source"],"published_at":detail["ctime"],"blocks":blocks}),
        )
    }

    async fn visitor(&self) -> String {
        let stored = self.visitor.lock().unwrap().clone();
        if !stored.is_empty() {
            return stored;
        }
        let Ok(text) = self.get("https://visitor.passport.weibo.cn/visitor/genvisitor2?cb=visitor_callback&from=weibo.cn", "", "", true).await else {
            return String::new();
        };
        let parsed: Option<Value> = text
            .find('{')
            .zip(text.rfind('}'))
            .and_then(|(start, end)| serde_json::from_str(&text[start..=end]).ok());
        let token = parsed
            .and_then(|value| {
                Some(format!(
                    "SUB={}; SUBP={}",
                    value["data"]["sub"].as_str()?,
                    value["data"]["subp"].as_str()?
                ))
            })
            .unwrap_or_default();
        *self.visitor.lock().unwrap() = token.clone();
        token
    }

    pub async fn desktop_posts(
        &self,
        keyword: &str,
        page: u32,
        cookie: &str,
    ) -> Result<Value, String> {
        let page = page.to_string();
        let search = query(
            "https://s.weibo.com/weibo",
            &[("q", keyword), ("page", &page)],
        );
        let html = self
            .get(&search, "https://s.weibo.com/", cookie, false)
            .await?;
        let doc = Html::parse_document(&html);
        let mut seen = HashSet::new();
        let mut items = Vec::new();
        for card in doc.select(&selector(".card-wrap[mid]")) {
            let Some(id) = card.attr("mid").filter(|id| seen.insert(*id)) else {
                continue;
            };
            let body = card
                .select(&selector("[node-type=feed_list_content_full]"))
                .next()
                .or_else(|| {
                    card.select(&selector("[node-type=feed_list_content]"))
                        .next()
                });
            let Some(body) = body else { continue };
            let author = body
                .attr("nick-name")
                .map(str::to_owned)
                .or_else(|| card.select(&selector(".name")).next().map(node_text))
                .unwrap_or_default();
            let date = card.select(&selector(".from a")).next();
            let url = date
                .and_then(|element| element.attr("href"))
                .and_then(safe_url)
                .unwrap_or_else(|| format!("https://weibo.com/detail/{id}"));
            let images: Vec<_> = card
                .select(&selector("[action-type=fl_pics] img"))
                .filter_map(|image| {
                    image
                        .attr("src")
                        .or_else(|| image.attr("data-src"))
                        .and_then(safe_url)
                })
                .collect();
            let avatar = card
                .select(&selector(".avator img"))
                .next()
                .and_then(|node| node.attr("src"))
                .and_then(safe_url);
            let count = |selector_text| {
                card.select(&selector(selector_text))
                    .next()
                    .map(node_text)
                    .and_then(|text| text.parse::<u64>().ok())
                    .unwrap_or(0)
            };
            items.push(json!({"id":id,"title":author,"avatar":avatar,"text":node_text(body),"url":url,
                "published_at":date.map(node_text),"images":images,"links":links(&body.inner_html()),
                "reposts_count":count("[action-type=feed_list_forward]"),
                "comments_count":count("[action-type=feed_list_comment]"),
                "attitudes_count":count("[action-type=feed_list_like]"),
                "complete":body.attr("node-type") == Some("feed_list_content_full") ||
                    body.select(&selector("[action-type=fl_unfold]")).next().is_none()}));
        }
        if items.is_empty() {
            return Err("微博电脑端暂未返回可显示内容".into());
        }
        let has_more = doc
            .select(&selector("a.next:not(.disabled)"))
            .next()
            .is_some();
        Ok(json!({"items":items,"hasMore":has_more}))
    }

    pub async fn weibo(
        &self,
        action: &str,
        value: &str,
        page: u32,
        cookie: &str,
    ) -> Result<Value, String> {
        let referer = "https://m.weibo.cn/";
        if action == "account" {
            if cookie.is_empty() {
                return Ok(json!({"loggedIn":false}));
            }
            let root = self
                .json("https://m.weibo.cn/api/config", referer, cookie, true)
                .await?;
            let data = &root["data"];
            let uid = text(&data["uid"]);
            if uid.is_empty() || uid == "0" || data["login"] == false {
                return Ok(json!({"loggedIn":false}));
            }
            let info = self
                .json(
                    &query(
                        "https://m.weibo.cn/api/container/getIndex",
                        &[("type", "uid"), ("value", &uid)],
                    ),
                    referer,
                    cookie,
                    true,
                )
                .await
                .unwrap_or_default();
            return Ok(
                json!({"loggedIn":true,"name":info["data"]["userInfo"]["screen_name"].as_str().unwrap_or(&uid)}),
            );
        }
        let visitor;
        let cookie = if cookie.is_empty() {
            visitor = self.visitor().await;
            &visitor
        } else {
            cookie
        };
        let page = page.max(1).to_string();
        let url = match action {
            "posts" => {
                let term = format!("100103type=1&q=#{value}#");
                query(
                    "https://m.weibo.cn/api/container/getIndex",
                    &[
                        ("containerid", &term),
                        ("page_type", "searchall"),
                        ("t", "31"),
                        ("page", &page),
                    ],
                )
            }
            "comments" if value.bytes().all(|b| b.is_ascii_digit()) => query(
                "https://m.weibo.cn/api/comments/show",
                &[("id", value), ("page", &page)],
            ),
            "extend" if value.bytes().all(|b| b.is_ascii_alphanumeric()) => {
                query("https://m.weibo.cn/statuses/extend", &[("id", value)])
            }
            _ => return Err("微博请求无效".into()),
        };
        let root = self.json(&url, referer, cookie, true).await?;
        if root["ok"] != 1 {
            return Err("微博暂未返回内容，请尝试官方网页或登录".into());
        }
        if action == "comments" {
            let rows: Vec<_> = entries(&root["data"]["data"]).take(10).map(|row| {
                json!({"id":text(&row["id"]),"author":row["user"]["screen_name"],"text":plain(&text(&row["text"])),"published_at":row["created_at"]})
            }).collect();
            return Ok(json!({"items":rows,"hasMore":rows.len()==10}));
        }
        if action == "extend" {
            return Ok(json!({"text":plain(&text(&root["data"]["longTextContent"]))}));
        }
        let mut posts = Vec::new();
        let mut seen = HashSet::new();
        collect_posts(&root["data"]["cards"], &mut posts, &mut seen);
        if posts.is_empty() && page == "1" {
            let term = format!("100103type=61&q=#{value}#");
            let url = query(
                "https://m.weibo.cn/api/container/getIndex",
                &[
                    ("containerid", &term),
                    ("page_type", "searchall"),
                    ("t", "31"),
                    ("page", "1"),
                ],
            );
            let result = self.json(&url, referer, cookie, true).await?;
            collect_posts(&result["data"]["cards"], &mut posts, &mut seen);
        }
        Ok(json!({"items":posts,"hasMore":!posts.is_empty()}))
    }

    pub async fn media(
        &self,
        request: tauri::http::Request<Vec<u8>>,
    ) -> Result<tauri::http::Response<Vec<u8>>, String> {
        use tauri::http::{Method, Response};
        if request.method() != Method::GET {
            return Err("无效的媒体请求".into());
        }
        let query = request.uri().query().ok_or("缺少媒体地址")?;
        let query =
            Url::parse(&format!("http://local.invalid/?{query}")).map_err(|e| e.to_string())?;
        let target: Url = query
            .query_pairs()
            .find(|(name, _)| name == "url")
            .ok_or("缺少媒体地址")?
            .1
            .parse()
            .map_err(|_| "无效的媒体链接")?;
        let referer = media_host(&target).ok_or("未识别的媒体站点")?;
        let mut builder = self
            .media
            .get(target)
            .header(header::REFERER, referer)
            .header(header::USER_AGENT, DESKTOP);
        if let Some(range) = request
            .headers()
            .get(header::RANGE)
            .and_then(|value| value.to_str().ok())
        {
            let (start, end) = range
                .strip_prefix("bytes=")
                .and_then(|value| value.split_once('-'))
                .ok_or("无效的媒体范围")?;
            let bounded = if let Ok(start) = start.parse::<u64>() {
                let end_limit = start.saturating_add(4 * 1024 * 1024 - 1);
                let end = end.parse::<u64>().unwrap_or(end_limit).min(end_limit);
                format!("bytes={start}-{end}")
            } else {
                range.to_owned()
            };
            builder = builder.header(header::RANGE, bounded);
        }
        let mut upstream = builder.send().await.map_err(|err| err.to_string())?;
        let status = upstream.status();
        if !status.is_success() && status.as_u16() != 416 {
            return Err(format!("媒体 HTTP {status}"));
        }
        let mut response = Response::builder().status(status);
        for key in [
            header::CONTENT_TYPE,
            header::CONTENT_RANGE,
            header::ACCEPT_RANGES,
        ] {
            if let Some(value) = upstream.headers().get(&key) {
                response = response.header(key, value);
            }
        }
        let mut bytes = Vec::new();
        while let Some(chunk) = upstream.chunk().await.map_err(|err| err.to_string())? {
            if bytes.len() + chunk.len() > 24 * 1024 * 1024 {
                return Err("媒体内容过大".into());
            }
            bytes.extend_from_slice(&chunk);
        }
        response
            .header(header::CACHE_CONTROL, "private, max-age=600")
            .body(bytes)
            .map_err(|e| e.to_string())
    }
}

pub fn article_url(raw: &str) -> Result<Url, String> {
    let mut url = Url::parse(raw).map_err(|_| "文章链接无效")?;
    let valid_id = url
        .path()
        .strip_prefix("/detail/")
        .is_some_and(|id| !id.is_empty() && id.bytes().all(|c| c.is_ascii_digit()));
    if url.scheme() != "https"
        || url.host_str() != Some("www.cls.cn")
        || !url.username().is_empty()
        || url.password().is_some()
        || url.port().is_some()
        || !valid_id
    {
        return Err("文章链接无效".into());
    }
    url.set_query(None);
    url.set_fragment(None);
    Ok(url)
}

fn media_host(url: &Url) -> Option<&'static str> {
    if url.scheme() != "https"
        || !url.username().is_empty()
        || url.password().is_some()
        || url.port().is_some()
    {
        return None;
    }
    let host = url.host_str()?;
    for (domain, referer) in [
        ("sinaimg.cn", "https://weibo.com/"),
        ("sina.com.cn", "https://weibo.com/"),
        ("weibocdn.com", "https://weibo.com/"),
        ("weibo.com", "https://weibo.com/"),
        ("weibo.cn", "https://m.weibo.cn/"),
        ("cls.cn", "https://www.cls.cn/"),
    ] {
        if host == domain || host.ends_with(&format!(".{domain}")) {
            return Some(referer);
        }
    }
    None
}

fn collect_posts(cards: &Value, posts: &mut Vec<Value>, seen: &mut HashSet<String>) {
    for card in entries(cards) {
        collect_posts(&card["card_group"], posts, seen);
        let row = &card["mblog"];
        let id = text(&row["id"]);
        if id.is_empty() || !seen.insert(id.clone()) {
            continue;
        }
        let bid = row["bid"].as_str().unwrap_or(&id);
        let page = &row["page_info"];
        let images: Vec<_> = entries(&row["pics"])
            .filter_map(|image| {
                image["large"]["url"]
                    .as_str()
                    .or_else(|| image["original"]["url"].as_str())
                    .or_else(|| image["url"].as_str())
                    .and_then(safe_url)
            })
            .collect();
        let body = text(&row["text"]);
        posts.push(json!({"id":id,"title":row["user"]["screen_name"],"avatar":row["user"]["profile_image_url"],
            "text":plain(&body),"links":links(&body),"complete":row["isLongText"]!=true,"images":images,
            "url":format!("https://m.weibo.cn/status/{bid}"),
            "video_url":first(&page["media_info"]["stream_url_hd"],&page["media_info"]["stream_url"]),
            "video_poster":page["page_pic"]["url"],"published_at":row["created_at"],
            "reposts_count":row["reposts_count"],"comments_count":row["comments_count"],"attitudes_count":row["attitudes_count"]}));
    }
}

fn entries(value: &Value) -> impl Iterator<Item = &Value> {
    value.as_array().into_iter().flatten()
}

fn text(value: &Value) -> String {
    value
        .as_str()
        .map(str::to_owned)
        .or_else(|| value.as_number().map(ToString::to_string))
        .unwrap_or_default()
}

fn first(left: &Value, right: &Value) -> String {
    let left = text(left);
    if left.is_empty() {
        text(right)
    } else {
        left
    }
}

fn query(base: &str, pairs: &[(&str, &str)]) -> String {
    let mut url = Url::parse(base).expect("static URL");
    url.query_pairs_mut().extend_pairs(pairs);
    url.into()
}

fn safe_url(raw: &str) -> Option<String> {
    let url = if raw.starts_with("//") {
        format!("https:{raw}")
    } else {
        raw.to_owned()
    };
    Url::parse(&url)
        .ok()
        .filter(|url| matches!(url.scheme(), "https" | "http"))
        .map(Into::into)
}

fn selector(value: &str) -> Selector {
    Selector::parse(value).expect("static selector")
}

fn node_text(node: ElementRef<'_>) -> String {
    node.text().collect::<String>().trim().to_owned()
}

fn links(html: &str) -> Vec<Value> {
    Html::parse_fragment(html)
        .select(&selector("a[href]"))
        .filter_map(|link| {
            let url = safe_url(link.attr("href")?)?;
            let label = node_text(link);
            (!label.is_empty()).then(|| json!({"url":url,"label":label}))
        })
        .take(16)
        .collect()
}

fn plain(html: &str) -> String {
    static BREAKS: std::sync::OnceLock<Regex> = std::sync::OnceLock::new();
    let expanded = BREAKS
        .get_or_init(|| Regex::new(r"(?i)<br\s*/?>|</p>").unwrap())
        .replace_all(html, "\n");
    node_text(Html::parse_fragment(&expanded).root_element())
}
