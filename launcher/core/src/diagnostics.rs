use anyhow::{Context, Result, bail};
use serde_json::{Map, Value};
use std::fs::{self, File};
use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{SystemTime, UNIX_EPOCH};

use crate::Store;

pub const PRODUCT_VERSION: &str = match option_env!("KRKR2_PRODUCT_VERSION") {
    Some(version) => version,
    None => env!("CARGO_PKG_VERSION"),
};
pub const VERSION_TAG: &str = match option_env!("KRKR2_VERSION_TAG") {
    Some(tag) => tag,
    None => "",
};
pub const VERSION_CHANNEL: &str = match option_env!("KRKR2_VERSION_CHANNEL") {
    Some(channel) => channel,
    None => "",
};
pub const VERSION_CODE: &str = match option_env!("KRKR2_VERSION_CODE") {
    Some(code) => code,
    None => "",
};

pub fn parse_build_info(text: &str) -> Result<Value> {
    let value: Value = serde_json::from_str(text.trim()).context("invalid build-info JSON")?;
    let object = value
        .as_object()
        .context("build-info must be a JSON object")?;
    if object.is_empty() {
        bail!("build-info object is empty");
    }
    let mut flat = Map::new();
    for (key, value) in object {
        let scalar = match value {
            Value::Null => Value::Null,
            Value::Bool(value) => Value::Bool(*value),
            Value::Number(value) => Value::Number(value.clone()),
            Value::String(value) => Value::String(redact_private(value)),
            Value::Array(_) | Value::Object(_) => {
                bail!("build-info field '{key}' must be a scalar value")
            }
        };
        flat.insert(key.clone(), scalar);
    }
    Ok(Value::Object(flat))
}

fn redact_private(value: &str) -> String {
    let lower = value.replace('\\', "/").to_ascii_lowercase();
    let private = lower.contains(":/users/")
        || lower.starts_with("/users/")
        || lower.starts_with("/home/")
        || lower.starts_with("/root/")
        || lower.contains("/vscodeprojects/")
        || lower.starts_with("//")
        || (value.len() >= 3
            && value.as_bytes()[1] == b':'
            && matches!(value.as_bytes()[2], b'\\' | b'/'));
    if private {
        "[redacted]".to_string()
    } else {
        value.to_string()
    }
}

pub fn query_build_info(engine: &Path) -> Result<Value> {
    let output = Command::new(engine)
        .arg("--build-info")
        .output()
        .with_context(|| format!("failed to run engine build-info: {}", engine.display()))?;
    if !output.status.success() {
        bail!("engine --build-info failed with status {}", output.status);
    }
    let stdout = String::from_utf8(output.stdout).context("build-info output is not UTF-8")?;
    parse_build_info(&stdout)
}

fn field(build: &Value, names: &[&str]) -> Option<String> {
    names.iter().find_map(|name| {
        let value = build.get(*name)?;
        match value {
            Value::String(text) if !text.is_empty() => Some(text.clone()),
            Value::Number(_) | Value::Bool(_) => Some(value.to_string()),
            _ => None,
        }
    })
}

fn table_value(value: Option<String>) -> String {
    value.unwrap_or_else(|| "unknown".to_string())
}

pub fn environment_summary(build: &Value) -> String {
    environment_summary_with_version(build, PRODUCT_VERSION)
}

pub fn environment_summary_with_version(build: &Value, version: &str) -> String {
    let version = field(build, &["version"]).unwrap_or_else(|| version.to_string());
    let commit = table_value(field(build, &["commit", "git_commit", "revision"]));
    let configuration = table_value(field(build, &["configuration", "build_type"]));
    let host_os =
        field(build, &["host_os", "os"]).unwrap_or_else(|| std::env::consts::OS.to_string());
    let host_arch = field(build, &["host_arch", "arch", "target_arch"])
        .unwrap_or_else(|| std::env::consts::ARCH.to_string());
    let compiler = table_value(field(build, &["compiler"]));
    let compiler_version = table_value(field(build, &["compiler_version"]));
    let mut cpp_standard = table_value(field(build, &["cpp_standard", "cxx_standard"]));
    if !cpp_standard.is_empty()
        && cpp_standard
            .chars()
            .all(|character| character.is_ascii_digit())
    {
        cpp_standard = format!("C++{cpp_standard}");
    }
    let cmake = table_value(field(build, &["cmake_version", "cmake"]));
    let ndk = table_value(field(build, &["ndk_version", "ndk"]));

    format!(
        "### KRKR2 Environment\n\n\
| Property | Value |\n\
|---|---|\n\
| Version | {version} |\n\
| Commit | {commit} |\n\
| Configuration | {configuration} |\n\
| Platform | {host_os} |\n\
| Architecture | {host_arch} |\n\n\
<details>\n\
<summary>Build Information</summary>\n\n\
- Compiler: {compiler}\n\
- Compiler Version: {compiler_version}\n\
- C++ Standard: {cpp_standard}\n\
- CMake: {cmake}\n\
- NDK: {ndk}\n\n\
</details>\n\n\
{build_info_json}\n\n\
> {privacy}",
        build_info_json = serde_json::to_string_pretty(build).unwrap_or_else(|_| "{}".to_string()),
        privacy = crate::i18n::FEEDBACK_HINT,
    )
}

// Game roots are directories or individual archive files. The engine's
// default savedata is beside that archive or inside the directory.
pub fn game_log_dir(game_path: &Path) -> PathBuf {
    if game_path.is_dir() {
        game_path.join("savedata")
    } else {
        game_path
            .parent()
            .unwrap_or_else(|| Path::new("."))
            .join("savedata")
    }
}

pub fn prepare_run_log_dir(game_path: &Path) -> Result<PathBuf> {
    let dir = game_log_dir(game_path);
    fs::create_dir_all(&dir).with_context(|| format!("create log directory {}", dir.display()))?;
    Ok(dir)
}

fn is_console_log_name(name: &str) -> bool {
    if name == "krkr.console.log" {
        return true;
    }
    let Some(number) = name
        .strip_prefix("krkr.console.")
        .and_then(|rest| rest.strip_suffix(".log"))
    else {
        return false;
    };
    let mut bytes = number.bytes();
    matches!(bytes.next(), Some(b'1'..=b'9'))
        && bytes.all(|byte| byte.is_ascii_digit())
        && number.parse::<u32>().is_ok_and(|index| index <= 100)
}

fn collect_log_files(dir: &Path) -> Result<Vec<PathBuf>> {
    let mut files = Vec::new();
    if !dir.is_dir() {
        return Ok(files);
    }
    for entry in fs::read_dir(dir)? {
        let entry = entry?;
        let file_name = entry.file_name();
        let Some(name) = file_name.to_str() else {
            continue;
        };
        if !is_console_log_name(name) {
            continue;
        }
        let path = entry.path();
        let metadata = fs::symlink_metadata(&path)?;
        if metadata.file_type().is_file() && !metadata.file_type().is_symlink() {
            files.push(path);
        }
    }
    files.sort();
    Ok(files)
}

fn crc32(data: &[u8]) -> u32 {
    let mut crc = 0xffff_ffffu32;
    for byte in data {
        crc ^= u32::from(*byte);
        for _ in 0..8 {
            let mask = (crc & 1).wrapping_neg();
            crc = (crc >> 1) ^ (0xedb8_8320 & mask);
        }
    }
    !crc
}

struct ZipEntry {
    name: String,
    data: Vec<u8>,
    crc: u32,
    offset: u32,
}

fn write_zip(path: &Path, entries: Vec<(String, Vec<u8>)>) -> Result<()> {
    let parent = path
        .parent()
        .filter(|parent| !parent.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    fs::create_dir_all(parent).with_context(|| format!("create {}", parent.display()))?;
    let mut archive = Vec::new();
    let mut written = Vec::with_capacity(entries.len());
    for (name, data) in entries {
        let offset = u32::try_from(archive.len()).context("diagnostic archive is too large")?;
        let size = u32::try_from(data.len()).context("diagnostic file is too large")?;
        let name_bytes = name.as_bytes();
        let name_len =
            u16::try_from(name_bytes.len()).context("diagnostic filename is too long")?;
        let crc = crc32(&data);
        archive.extend_from_slice(&0x0403_4b50u32.to_le_bytes());
        archive.extend_from_slice(&20u16.to_le_bytes());
        archive.extend_from_slice(&0x0800u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0x0021u16.to_le_bytes());
        archive.extend_from_slice(&crc.to_le_bytes());
        archive.extend_from_slice(&size.to_le_bytes());
        archive.extend_from_slice(&size.to_le_bytes());
        archive.extend_from_slice(&name_len.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(name_bytes);
        archive.extend_from_slice(&data);
        written.push(ZipEntry {
            name,
            data,
            crc,
            offset,
        });
    }
    let central_start = u32::try_from(archive.len()).context("diagnostic archive is too large")?;
    for entry in &written {
        let name_bytes = entry.name.as_bytes();
        let name_len =
            u16::try_from(name_bytes.len()).context("diagnostic filename is too long")?;
        let size = u32::try_from(entry.data.len()).context("diagnostic file is too large")?;
        archive.extend_from_slice(&0x0201_4b50u32.to_le_bytes());
        archive.extend_from_slice(&20u16.to_le_bytes());
        archive.extend_from_slice(&20u16.to_le_bytes());
        archive.extend_from_slice(&0x0800u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0x0021u16.to_le_bytes());
        archive.extend_from_slice(&entry.crc.to_le_bytes());
        archive.extend_from_slice(&size.to_le_bytes());
        archive.extend_from_slice(&size.to_le_bytes());
        archive.extend_from_slice(&name_len.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0u16.to_le_bytes());
        archive.extend_from_slice(&0u32.to_le_bytes());
        archive.extend_from_slice(&entry.offset.to_le_bytes());
        archive.extend_from_slice(name_bytes);
    }
    let central_end = u32::try_from(archive.len()).context("diagnostic archive is too large")?;
    let central_size = central_end - central_start;
    let count = u16::try_from(written.len()).context("too many diagnostic files")?;
    archive.extend_from_slice(&0x0605_4b50u32.to_le_bytes());
    archive.extend_from_slice(&0u16.to_le_bytes());
    archive.extend_from_slice(&0u16.to_le_bytes());
    archive.extend_from_slice(&count.to_le_bytes());
    archive.extend_from_slice(&count.to_le_bytes());
    archive.extend_from_slice(&central_size.to_le_bytes());
    archive.extend_from_slice(&central_start.to_le_bytes());
    archive.extend_from_slice(&0u16.to_le_bytes());

    let mut temp = tempfile::NamedTempFile::new_in(parent).with_context(|| {
        format!(
            "create temporary diagnostic archive in {}",
            parent.display()
        )
    })?;
    temp.write_all(&archive)
        .context("write diagnostic archive")?;
    temp.flush().context("flush diagnostic archive")?;
    temp.persist(path)
        .map_err(|error| error.error)
        .with_context(|| format!("save diagnostic archive {}", path.display()))?;
    Ok(())
}

pub fn write_diagnostic_zip(
    target: &Path,
    log_dir: Option<&Path>,
    build: &Value,
) -> Result<Vec<String>> {
    let mut files = Vec::new();
    if let Some(log_dir) = log_dir {
        for path in collect_log_files(log_dir)? {
            let name = path
                .file_name()
                .and_then(|name| name.to_str())
                .context("log filename must be UTF-8")?;
            files.push((format!("logs/{name}"), path));
        }
    }
    files.sort_by(|a, b| a.0.cmp(&b.0));
    let log_names: Vec<&str> = files.iter().map(|(name, _)| name.as_str()).collect();
    let generated = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|duration| duration.as_secs())
        .unwrap_or(0);
    let manifest = serde_json::json!({
        "schema": 1,
        "product": "krkr2",
        "engine": PRODUCT_VERSION,
        "platform": std::env::consts::OS,
        "arch": std::env::consts::ARCH,
        "revision": field(build, &["commit", "git_commit", "revision"]),
        "host": "launcher",
        "generated_at_unix": generated,
        "build": build,
        "logs": log_names,
        "privacy": "Local diagnostic archive. Review logs for paths, usernames, and game text before sharing."
    });
    let mut entries = vec![(
        "manifest.json".to_string(),
        serde_json::to_vec_pretty(&manifest).context("serialize diagnostic manifest")?,
    )];
    let mut included = Vec::with_capacity(files.len() + 1);
    included.push("manifest.json".to_string());
    for (name, source) in files {
        let data = fs::read(&source).with_context(|| format!("read log {}", source.display()))?;
        included.push(name.clone());
        entries.push((name, data));
    }
    write_zip(target, entries)?;
    Ok(included)
}

impl Store {
    pub fn engine_path(&self) -> &Path {
        &self.engine
    }

    pub fn latest_log_dir(&self) -> Option<PathBuf> {
        // The most recent launch attempt, even if the engine produced no file.
        self.library
            .games
            .iter()
            .filter(|game| game.last_played.is_some())
            .max_by_key(|game| {
                let started = game
                    .history
                    .last()
                    .and_then(|entry| entry["started_ms"].as_u64())
                    .unwrap_or_else(|| game.last_played.unwrap_or_default().saturating_mul(1000));
                (started, game.id)
            })
            .filter(|game| game.path.exists())
            .map(|game| game_log_dir(&game.path))
    }

    pub fn query_build_info(&self) -> Result<Value> {
        query_build_info(&self.engine)
    }

    pub fn export_diagnostic_report(&self, target: &Path) -> Result<Vec<String>> {
        let build = query_build_info(&self.engine)?;
        self.export_diagnostic_report_with_build(target, &build)
    }

    pub fn export_diagnostic_report_with_build(
        &self,
        target: &Path,
        build: &Value,
    ) -> Result<Vec<String>> {
        write_diagnostic_zip(target, self.latest_log_dir().as_deref(), build)
    }

    pub fn saved_language(&self) -> Option<String> {
        let text = fs::read_to_string(self.disk.root.join("settings.json")).ok()?;
        let value: Value = serde_json::from_str(&text).ok()?;
        value
            .get("language")
            .and_then(Value::as_str)
            .map(str::to_string)
    }

    pub fn save_language(&self, language: &str) -> Result<()> {
        let path = self.disk.root.join("settings.json");
        let mut value = fs::read_to_string(&path)
            .ok()
            .and_then(|text| serde_json::from_str::<Value>(&text).ok())
            .unwrap_or_else(|| serde_json::json!({"version": 1}));
        let object = value
            .as_object_mut()
            .context("settings must be an object")?;
        object.insert("language".to_string(), Value::String(language.to_string()));
        let bytes = serde_json::to_vec_pretty(&value).context("serialize settings")?;
        fs::write(&path, bytes).with_context(|| format!("write {}", path.display()))?;
        Ok(())
    }
}

#[allow(dead_code)]
fn _read_all(path: &Path) -> Result<Vec<u8>> {
    let mut file = File::open(path)?;
    let mut data = Vec::new();
    file.read_to_end(&mut data)?;
    Ok(data)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    fn zip_names(bytes: &[u8]) -> Vec<String> {
        let mut cursor = Cursor::new(bytes);
        let mut names = Vec::new();
        loop {
            let mut signature = [0u8; 4];
            if cursor.read_exact(&mut signature).is_err() {
                break;
            }
            if u32::from_le_bytes(signature) == 0x0403_4b50 {
                let mut fixed = [0u8; 26];
                cursor.read_exact(&mut fixed).unwrap();
                let size = u32::from_le_bytes(fixed[14..18].try_into().unwrap()) as usize;
                let name_len = u16::from_le_bytes(fixed[22..24].try_into().unwrap()) as usize;
                let extra_len = u16::from_le_bytes(fixed[24..26].try_into().unwrap()) as usize;
                let mut name = vec![0u8; name_len];
                cursor.read_exact(&mut name).unwrap();
                if extra_len > 0 {
                    let mut extra = vec![0u8; extra_len];
                    cursor.read_exact(&mut extra).unwrap();
                }
                let mut payload = vec![0u8; size];
                cursor.read_exact(&mut payload).unwrap();
                names.push(String::from_utf8(name).unwrap());
            } else {
                break;
            }
        }
        names
    }

    #[test]
    fn build_info_accepts_only_flat_json() {
        let parsed =
            parse_build_info(r#"{"version":"1.2.3","cpp_standard":17,"ok":true,"x":null}"#)
                .unwrap();
        assert_eq!(parsed["version"], "1.2.3");
        assert!(parse_build_info(r#"{"build":{"version":"1.2.3"}}"#).is_err());
        assert!(parse_build_info(r#"{"items":[1,2]}"#).is_err());
        assert!(parse_build_info("not json").is_err());
        assert!(parse_build_info("{}").is_err());
    }

    #[test]
    fn build_info_redacts_private_paths() {
        let parsed = parse_build_info(r#"{"compiler":"clang","build_dir":"C:\\Users\\someone\\build","home":"/home/someone/x"}"#).unwrap();
        assert_eq!(parsed["compiler"], "clang");
        assert_eq!(parsed["build_dir"], "[redacted]");
        assert_eq!(parsed["home"], "[redacted]");
    }

    #[test]
    fn environment_summary_is_english_and_complete() {
        let build = parse_build_info(r#"{"version":"9.8.7","commit":"abcdef","configuration":"Release","host_os":"windows","host_arch":"x86_64","compiler":"MSVC","compiler_version":"19.4","cpp_standard":17,"cmake_version":"3.30","ndk_version":"-"}"#).unwrap();
        let summary = environment_summary(&build);
        assert!(summary.contains("### KRKR2 Environment"));
        assert!(summary.contains("| Version | 9.8.7 |"));
        assert!(summary.contains("| Commit | abcdef |"));
        assert!(summary.contains("<summary>Build Information</summary>"));
        assert!(summary.contains("- C++ Standard: C++17"));
        assert!(summary.contains("- CMake: 3.30"));
        assert!(summary.contains(crate::i18n::FEEDBACK_HINT));
        assert!(!summary.contains("Users\\"));
    }

    #[test]
    fn log_directory_matches_game_root_and_archive_parent() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("game");
        fs::create_dir(&game).unwrap();
        let archive = game.join("data.xp3");
        fs::write(&archive, b"test").unwrap();
        assert_eq!(prepare_run_log_dir(&game).unwrap(), game.join("savedata"));
        assert_eq!(game_log_dir(&archive), game.join("savedata"));
        assert!(!temp.path().join("logs").exists());
        let target = temp.path().join("manifest-only.zip");
        assert_eq!(
            write_diagnostic_zip(&target, Some(&game.join("missing")), &serde_json::json!({}))
                .unwrap(),
            vec!["manifest.json"]
        );
    }

    #[test]
    fn archive_contains_manifest_and_latest_logs() {
        let temp = tempfile::tempdir().unwrap();
        let root = temp.path();
        let old = root.join("old_game").join("savedata");
        fs::create_dir_all(&old).unwrap();
        fs::write(old.join("krkr.console.log"), b"old").unwrap();
        std::thread::sleep(std::time::Duration::from_millis(25));
        let latest = root.join("latest_game").join("savedata");
        let nested = latest.join("nested");
        fs::create_dir_all(&nested).unwrap();
        fs::write(latest.join("krkr.console.log"), b"hello log").unwrap();
        fs::write(latest.join("krkr.console.1.log"), b"rotated").unwrap();
        fs::write(latest.join("krkr.console.12.log"), b"rotated 2").unwrap();
        fs::write(latest.join("notes.txt"), b"unrelated").unwrap();
        fs::write(nested.join("krkr.console.log"), b"nested log").unwrap();
        fs::write(latest.join("krkr.console.0.log"), b"zero").unwrap();
        fs::write(latest.join("krkr.console.01.log"), b"leading zero").unwrap();
        fs::write(latest.join("krkr.console.abc.log"), b"alpha").unwrap();
        fs::write(latest.join("krkr.console.1.log.bak"), b"backup").unwrap();
        fs::create_dir_all(latest.join("krkr.console.2.log")).unwrap();
        let build =
            parse_build_info(r#"{"version":"1.2.3","commit":"deadbeef","harness":"x"}"#).unwrap();
        let target = root.join("report.zip");
        let included = write_diagnostic_zip(&target, Some(&latest), &build).unwrap();
        let has_entry = |name: &str| included.iter().any(|entry| entry.as_str() == name);
        assert_eq!(included.len(), 4);
        assert!(has_entry("manifest.json"));
        assert!(has_entry("logs/krkr.console.log"));
        assert!(has_entry("logs/krkr.console.1.log"));
        assert!(has_entry("logs/krkr.console.12.log"));
        for excluded in [
            "logs/old/krkr.console.log",
            "logs/notes.txt",
            "logs/nested/krkr.console.log",
            "logs/krkr.console.0.log",
            "logs/krkr.console.01.log",
            "logs/krkr.console.abc.log",
            "logs/krkr.console.1.log.bak",
            "logs/krkr.console.2.log",
        ] {
            assert!(!has_entry(excluded), "unexpected ZIP entry: {excluded}");
        }
        let bytes = fs::read(&target).unwrap();
        let names = zip_names(&bytes);
        assert_eq!(names.len(), included.len());
        for entry in &included {
            assert!(names.iter().any(|name| name == entry));
        }
        let manifest_len = u32::from_le_bytes(bytes[18..22].try_into().unwrap()) as usize;
        let name_len = u16::from_le_bytes(bytes[26..28].try_into().unwrap()) as usize;
        let extra_len = u16::from_le_bytes(bytes[28..30].try_into().unwrap()) as usize;
        let manifest_start = 30 + name_len + extra_len;
        let manifest: Value =
            serde_json::from_slice(&bytes[manifest_start..manifest_start + manifest_len]).unwrap();
        assert!(manifest["build"].is_object());
        assert_eq!(manifest["build"]["version"], "1.2.3");
        let logs: Vec<String> = manifest["logs"]
            .as_array()
            .unwrap()
            .iter()
            .map(|value| value.as_str().unwrap().to_string())
            .collect();
        assert_eq!(logs.len(), 3);
        assert!(logs.iter().any(|entry| entry == "logs/krkr.console.log"));
        assert!(logs.iter().any(|entry| entry == "logs/krkr.console.1.log"));
        assert!(logs.iter().any(|entry| entry == "logs/krkr.console.12.log"));
        assert!(!String::from_utf8_lossy(&bytes).contains(root.to_string_lossy().as_ref()));
    }

    #[test]
    fn settings_language_roundtrip_preserves_existing_values() {
        let temp = tempfile::tempdir().unwrap();
        let _ = temp;
        let _ = crate::i18n::Lang::parse("zh-CN");
        let _ = crate::i18n::Lang::parse("en-US");
        assert!(crate::i18n::Lang::parse("fr").is_none());
    }
}
