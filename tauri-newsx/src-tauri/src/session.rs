use base64::{engine::general_purpose::STANDARD, Engine};
use serde_json::Value;
use std::{fs, io, sync::Mutex};
use windows_sys::Win32::{
    Foundation::LocalFree,
    Security::Cryptography::{
        CryptProtectData, CryptUnprotectData, CRYPTPROTECT_UI_FORBIDDEN, CRYPT_INTEGER_BLOB,
    },
};

#[derive(Default)]
pub struct Session(Mutex<String>);
const FILE: &str = "weibo-session.dat";

impl Session {
    pub fn load() -> Self {
        let path = crate::state::data_dir().join(FILE);
        let current = fs::read(path)
            .ok()
            .and_then(|data| crypt(data, false).ok())
            .and_then(|value| String::from_utf8(value).ok());
        let cookie = current.unwrap_or_else(legacy);
        Self(Mutex::new(cookie))
    }

    pub fn header(&self) -> String {
        self.0.lock().unwrap().clone()
    }

    pub fn save(&self, cookie: String) -> io::Result<()> {
        let mut stored = self.0.lock().unwrap();
        if cookie == *stored && !cookie.is_empty() {
            return Ok(());
        }
        let output = crypt(cookie.as_bytes().to_vec(), true)?;
        let file = crate::state::data_dir().join(FILE);
        let temporary = file.with_extension("tmp");
        fs::write(&temporary, output)?;
        fs::rename(temporary, file)?;
        *stored = cookie;
        Ok(())
    }
}

fn legacy() -> String {
    let Some(data) = fs::read(crate::state::legacy_dir().join(FILE)).ok() else {
        return String::new();
    };
    let Some(plain) = crypt(data, false).ok() else {
        return String::new();
    };
    let Ok(dec) = serde_json::from_slice::<Value>(&plain) else {
        return String::new();
    };
    dec.as_array()
        .or_else(|| dec["cookies"].as_array())
        .into_iter()
        .flatten()
        .filter_map(|value| STANDARD.decode(value.as_str()?).ok())
        .filter_map(|raw| String::from_utf8(raw).ok())
        .filter_map(|cookie| {
            let (pair, attributes) = cookie.split_once(';')?;
            let domain = attributes
                .split(';')
                .map(str::trim)
                .find_map(|part| part.strip_prefix("domain="))?
                .trim_start_matches('.');
            if (domain == "weibo.cn" || domain == "m.weibo.cn") && pair.contains('=') {
                Some(pair.to_owned())
            } else {
                None
            }
        })
        .collect::<Vec<_>>()
        .join("; ")
}

fn crypt(mut input: Vec<u8>, encrypt: bool) -> io::Result<Vec<u8>> {
    if input.len() > 1_000_000 {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let mut output = CRYPT_INTEGER_BLOB::default();
    let input = CRYPT_INTEGER_BLOB {
        cbData: input.len() as u32,
        pbData: input.as_mut_ptr(),
    };
    use std::ptr::{null, null_mut};
    let result = unsafe {
        if encrypt {
            CryptProtectData(
                &input,
                null(),
                null(),
                null(),
                null(),
                CRYPTPROTECT_UI_FORBIDDEN,
                &mut output,
            )
        } else {
            CryptUnprotectData(
                &input,
                null_mut(),
                null(),
                null(),
                null(),
                CRYPTPROTECT_UI_FORBIDDEN,
                &mut output,
            )
        }
    };
    if result == 0 {
        return Err(io::Error::last_os_error());
    }
    if output.pbData.is_null() {
        return Ok(Vec::new());
    }
    let result = unsafe {
        let output_bytes = std::slice::from_raw_parts_mut(output.pbData, output.cbData as usize);
        let result = output_bytes.to_vec();
        output_bytes.fill(0);
        LocalFree(output.pbData.cast());
        result
    };
    Ok(result)
}
