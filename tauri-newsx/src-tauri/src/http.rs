use reqwest::Client;
use std::{sync::OnceLock, time::Duration};

// Lazy shared pools: constructing application services does not initialize TLS,
// proxy discovery or connections for features that have not been used.
pub fn api() -> &'static Client {
    static CLIENT: OnceLock<Client> = OnceLock::new();
    CLIENT.get_or_init(|| Client::builder().connect_timeout(Duration::from_secs(4))
        .timeout(Duration::from_secs(12)).pool_idle_timeout(Duration::from_secs(30))
        .pool_max_idle_per_host(2).build().expect("资讯与图表 HTTP client"))
}

pub fn catalog() -> &'static Client {
    static CLIENT: OnceLock<Client> = OnceLock::new();
    CLIENT.get_or_init(|| Client::builder().http1_only().pool_max_idle_per_host(0)
        .connect_timeout(Duration::from_secs(4)).timeout(Duration::from_secs(12))
        .build().expect("证券目录 HTTP client"))
}

pub fn media() -> &'static Client {
    static CLIENT: OnceLock<Client> = OnceLock::new();
    CLIENT.get_or_init(|| Client::builder().connect_timeout(Duration::from_secs(4))
        .timeout(Duration::from_secs(25)).pool_idle_timeout(Duration::from_secs(30))
        .pool_max_idle_per_host(2)
        .redirect(reqwest::redirect::Policy::custom(|attempt| {
            if attempt.previous().len() < 5 && crate::news::media_host(attempt.url()).is_some() {
                attempt.follow()
            } else { attempt.error("无效的媒体重定向") }
        })).build().expect("media client"))
}
