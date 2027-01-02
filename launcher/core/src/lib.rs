use anyhow::{Context, Result, ensure};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::{
    collections::{HashMap, HashSet},
    fs::{self, File},
    io::{Read, Seek, Write},
    path::{Path, PathBuf},
    process::{Command, Stdio},
    sync::atomic::{AtomicBool, Ordering},
    time::{Duration, Instant, SystemTime, UNIX_EPOCH},
};
use uuid::Uuid;
use wait_timeout::ChildExt;
mod artwork;
pub use artwork::ArtworkJob;
pub mod diagnostics;
pub mod i18n;
mod probe;
mod run;
mod settings;
pub use i18n::Lang;
pub use run::{DialogImage, DialogKey, DialogSnapshot, Menu, MenuItem, Session};
pub use settings::{EngineOptions, Setting};
pub use uuid::Uuid as Id;

fn engine_command(engine: &Path) -> Command {
    #[cfg(not(windows))]
    return Command::new(engine);

    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        // The engine is a console executable. Keep its stdio pipes without
        // allocating a console for each probe or game session.
        const CREATE_NO_WINDOW: u32 = 0x0800_0000;
        let mut command = Command::new(engine);
        command.creation_flags(CREATE_NO_WINDOW);
        command
    }
}

fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs()
}
#[derive(Default, Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct Title {
    pub custom: Option<String>,
    pub runtime: Option<String>,
    pub detected: Option<String>,
}
#[derive(Clone, Serialize, Deserialize)]
pub struct Game {
    pub id: Uuid,
    pub path: PathBuf,
    #[serde(default)]
    pub entry: Option<String>,
    #[serde(default)]
    pub title: Title,
    #[serde(default)]
    pub favorite: bool,
    #[serde(default)]
    pub excluded: bool,
    #[serde(default)]
    pub detached: bool,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub background_slot: Option<usize>,
    #[serde(default)]
    pub tags: Vec<String>,
    #[serde(default)]
    pub added_at: u64,
    #[serde(default)]
    pub last_played: Option<u64>,
    #[serde(default)]
    pub play_time_seconds: u64,
    #[serde(default)]
    pub play_count: u64,
    #[serde(default)]
    pub last_status: Option<String>,
    #[serde(default)]
    pub fingerprint: Value,
    #[serde(default)]
    pub probe: Value,
    #[serde(default)]
    pub missing: bool,
    #[serde(default)]
    pub history: Vec<Value>,
    #[serde(flatten)]
    extra: HashMap<String, Value>,
}
impl Game {
    fn launch_target(&self) -> PathBuf {
        if let Some(entry) = &self.entry
            && Path::new(entry).file_name() == Some(entry.as_ref())
            && archive_candidate(&entry.to_lowercase())
            && self.path.is_dir()
        {
            return self.path.join(entry);
        }
        self.path.clone()
    }

    pub fn display_title(&self) -> String {
        [
            &self.title.custom,
            &self.title.runtime,
            &self.title.detected,
        ]
        .into_iter()
        .flatten()
        .find(|s| !s.trim().is_empty())
        .cloned()
        .unwrap_or_else(|| {
            self.path
                .file_name()
                .unwrap_or_default()
                .to_string_lossy()
                .into_owned()
        })
    }
}
#[derive(Clone, Serialize, Deserialize)]
pub struct GameLibrary {
    pub version: u32,
    #[serde(default)]
    pub games: Vec<Game>,
    #[serde(default)]
    pub folders: Vec<PathBuf>,
    #[serde(flatten)]
    extra: HashMap<String, Value>,
}
impl GameLibrary {
    pub fn search(&self, key: &str) -> Vec<&Game> {
        let key = key.to_lowercase();
        self.games
            .iter()
            .filter(|g| g.display_title().to_lowercase().contains(&key))
            .collect()
    }
    pub fn favorites(&self) -> Vec<&Game> {
        self.games
            .iter()
            .filter(|g| g.favorite && !g.excluded && !g.detached)
            .collect()
    }
    pub fn recent(&self) -> Vec<&Game> {
        let mut games: Vec<_> = self
            .games
            .iter()
            .filter(|g| g.last_played.is_some() && !g.excluded && !g.detached)
            .collect();
        games.sort_by_key(|g| std::cmp::Reverse(g.last_played));
        games
    }
    fn validate(&self) -> Result<()> {
        ensure!(self.version == 1, "unsupported library version");
        let mut ids = HashSet::new();
        let mut paths = HashSet::new();
        for g in &self.games {
            ensure!(
                ids.insert(g.id) && g.path.is_absolute() && paths.insert(&g.path),
                "invalid installation"
            )
        }
        Ok(())
    }
}
pub trait LibraryStorage {
    fn load(&self) -> Result<GameLibrary>;
    fn save(&mut self, data: &GameLibrary) -> Result<()>;
}
fn atomic(path: &Path, bytes: &[u8]) -> Result<()> {
    let parent = path.parent().context("missing parent")?;
    fs::create_dir_all(parent)?;
    let mut tmp = tempfile::NamedTempFile::new_in(parent)?;
    tmp.write_all(bytes)?;
    tmp.flush()?;
    tmp.as_file().sync_all()?;
    tmp.persist(path)?;
    #[cfg(unix)]
    File::open(parent)?.sync_all()?;
    Ok(())
}
pub struct JsonStorage {
    root: PathBuf,
    _lock: File,
}
impl JsonStorage {
    pub fn open(root: PathBuf) -> Result<Self> {
        fs::create_dir_all(&root)?;
        let lock = File::options()
            .create(true)
            .truncate(false)
            .read(true)
            .write(true)
            .open(root.join("library.lock"))?;
        lock.try_lock().context("library already open")?;
        let store = Self { root, _lock: lock };
        if let Some((_, bytes, false)) = store.valid()? {
            atomic(&store.root.join("library.json"), &bytes)?;
        }
        Ok(store)
    }
    fn valid(&self) -> Result<Option<(GameLibrary, Vec<u8>, bool)>> {
        let mut damaged = false;
        for name in ["library.json", "library.json.bak"] {
            let path = self.root.join(name);
            if !path.try_exists()? {
                continue;
            }
            let bytes = fs::read(path)?;
            if let Ok(value) = serde_json::from_slice::<Value>(&bytes) {
                if let Some(version) = value.get("version") {
                    ensure!(version == 1, "unsupported library version")
                }
                if let Ok(data) = serde_json::from_value::<GameLibrary>(value)
                    && data.validate().is_ok()
                {
                    return Ok(Some((data, bytes, name == "library.json")));
                }
            }
            damaged = true;
        }
        ensure!(!damaged, "library damaged; restore a valid backup");
        Ok(None)
    }
}
impl LibraryStorage for JsonStorage {
    fn load(&self) -> Result<GameLibrary> {
        Ok(self.valid()?.map(|x| x.0).unwrap_or(GameLibrary {
            version: 1,
            games: vec![],
            folders: vec![],
            extra: HashMap::new(),
        }))
    }
    fn save(&mut self, data: &GameLibrary) -> Result<()> {
        data.validate()?;
        let bytes = serde_json::to_vec_pretty(data)?;
        match self.valid()? {
            Some((_, old, true)) => atomic(&self.root.join("library.json.bak"), &old)?,
            None => atomic(&self.root.join("library.json.bak"), &bytes)?,
            _ => {}
        }
        atomic(&self.root.join("library.json"), &bytes)
    }
}
pub struct Store {
    disk: JsonStorage,
    library: GameLibrary,
    engine: PathBuf,
    by_id: HashMap<Uuid, usize>,
    by_path: HashMap<PathBuf, Uuid>,
    markers: artwork::Markers,
    schema: std::sync::OnceLock<Vec<Setting>>,
}
impl Store {
    pub fn open(root: PathBuf, engine: PathBuf) -> Result<Self> {
        ensure!(engine.is_absolute() && engine.is_file(), "engine missing");
        let disk = JsonStorage::open(root)?;
        let library = disk.load()?;
        let mut store = Self {
            disk,
            library,
            engine,
            by_id: HashMap::new(),
            by_path: HashMap::new(),
            markers: Default::default(),
            schema: Default::default(),
        };
        let mut changed = false;
        for (i, g) in store.library.games.iter_mut().enumerate() {
            store.by_id.insert(g.id, i);
            store.by_path.insert(g.path.clone(), g.id);
            if g.last_status.as_deref() == Some("running") {
                changed = true;
                g.last_status = Some("interrupted".into());
                if let Some(run) = g.history.last_mut().filter(|r| r.is_object()) {
                    run["status"] = json!("interrupted")
                }
            }
        }
        if changed {
            store.disk.save(&store.library)?
        }
        Ok(store)
    }
    pub fn favorites_only(&self) -> Result<bool> {
        let path = self.disk.root.join("settings.json");
        if !path.try_exists()? {
            return Ok(false);
        }
        let value: Value = serde_json::from_reader(File::open(path)?)?;
        ensure!(value["version"] == 1, "unsupported settings version");
        Ok(value["favorites_only"].as_bool().unwrap_or(false))
    }
    pub fn set_favorites_only(&mut self, enabled: bool) -> Result<()> {
        self.favorites_only()?;
        let path = self.disk.root.join("settings.json");
        let mut value: Value = if path.try_exists()? {
            serde_json::from_reader(File::open(&path)?)?
        } else {
            json!({"version":1})
        };
        value["favorites_only"] = json!(enabled);
        atomic(&path, &serde_json::to_vec_pretty(&value)?)
    }
    pub fn library(&self) -> &GameLibrary {
        &self.library
    }
    pub fn edit(&mut self, id: Uuid, change: impl FnOnce(&mut Game)) -> Result<()> {
        let i = *self.by_id.get(&id).context("missing game")?;
        let mut next = self.library.clone();
        change(&mut next.games[i]);
        ensure!(
            next.games[i].id == id && next.games[i].path == self.library.games[i].path,
            "identity change"
        );
        self.disk.save(&next)?;
        self.library = next;
        Ok(())
    }
    pub fn remove(&mut self, id: Uuid) -> Result<()> {
        let mut next = self.library.clone();
        next.games.retain(|g| g.id != id);
        self.replace(next)
    }
    pub fn forget_folder(&mut self, index: usize) -> Result<()> {
        let mut next = self.library.clone();
        ensure!(index < next.folders.len(), "missing folder");
        let folder = next.folders.remove(index);
        for g in &mut next.games {
            if !g.path.is_file()
                && g.path.starts_with(&folder)
                && !next.folders.iter().any(|root| g.path.starts_with(root))
            {
                g.detached = true;
            }
        }
        self.replace(next)
    }
    fn replace(&mut self, next: GameLibrary) -> Result<()> {
        if serde_json::to_value(&next)? == serde_json::to_value(&self.library)? {
            return Ok(());
        }
        self.disk.save(&next)?;
        self.by_id.clear();
        self.by_path.clear();
        for (i, g) in next.games.iter().enumerate() {
            self.by_id.insert(g.id, i);
            self.by_path.insert(g.path.clone(), g.id);
        }
        self.library = next;
        Ok(())
    }
    pub fn relocate(&mut self, id: Uuid, path: &Path) -> Result<()> {
        let path = path.canonicalize()?;
        let mut next = self.library.clone();
        let g = &mut next.games[*self.by_id.get(&id).context("missing game")?];
        g.path = path;
        g.detached = false;
        g.missing = false;
        g.probe = Value::Null;
        g.entry = None;
        g.fingerprint = Value::Null;
        g.title.detected = None;
        self.replace(next)
    }
    pub fn scan(
        &mut self,
        root: &Path,
        force: bool,
        manual: bool,
        cancel: &AtomicBool,
        progress: impl Fn(usize, usize),
    ) -> Result<usize> {
        let (calls, jobs) = self.scan_deferred(root, force, manual, cancel, progress)?;
        for job in jobs {
            let id = job.id();
            if let Err(e) = job.run(cancel) {
                ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
                self.edit(id, |g| {
                    g.probe["warnings"]
                        .as_array_mut()
                        .unwrap()
                        .push(json!(e.to_string()))
                })?;
            }
        }
        Ok(calls)
    }

    /// Commit recognition first. The desktop can return the store to the UI
    /// while the returned jobs populate the disposable image cache.
    pub fn scan_deferred(
        &mut self,
        root: &Path,
        force: bool,
        manual: bool,
        cancel: &AtomicBool,
        progress: impl Fn(usize, usize),
    ) -> Result<(usize, Vec<ArtworkJob>)> {
        let mut jobs = vec![];
        ensure!(!root.is_symlink(), "symlink");
        let root = root.canonicalize()?;
        let mut todo = vec![root.clone()];
        let mut paths = vec![];
        while let Some(dir) = todo.pop() {
            ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
            if manual || dir.is_file() {
                paths.push(dir);
                continue;
            }
            let mut children = vec![];
            let mut hit = false;
            for item in fs::read_dir(&dir)? {
                ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
                let item = item?;
                let ty = item.file_type()?;
                let name = item.file_name().to_string_lossy().to_lowercase();
                if ty.is_dir()
                    && !matches!(
                        name.as_str(),
                        "cache" | "savedata" | "save" | "launcher-data" | ".git"
                    )
                {
                    children.push(item.path())
                }
                if ty.is_file() && (name == "startup.tjs" || archive_candidate(&name)) {
                    hit = true
                }
            }
            if hit {
                paths.push(dir.clone());
                if dir.join("startup.tjs").is_file() {
                    children.retain(|p| !p.file_name().unwrap().eq_ignore_ascii_case("data"))
                }
            }
            todo.extend(children);
        }
        paths.sort_by_cached_key(|p| (p.components().count(), p.clone()));
        let mut next = self.library.clone();
        if !manual && root.is_dir() && !next.folders.contains(&root) {
            next.folders.push(root.clone());
        }
        let mut calls = 0;
        let seen: HashSet<_> = paths.iter().collect();
        for g in &mut next.games {
            if !manual
                && g.path.starts_with(&root)
                && !seen.contains(&g.path)
                && (!g.path.try_exists()? || g.path.is_dir())
            {
                g.missing = true
            }
        }
        let mut accepted = HashSet::<PathBuf>::new();
        let mut done = 0;
        // A confirmed parent suppresses discovery of new descendants only.
        // Existing games still need a probe to detect missing or restored entries.
        for level in paths.chunk_by(|a, b| a.components().count() == b.components().count()) {
            let candidates: Vec<_> = level
                .iter()
                .filter(|path| {
                    self.by_path.contains_key(*path)
                        || !path
                            .ancestors()
                            .skip(1)
                            .any(|parent| accepted.contains(parent))
                })
                .collect();
            done += level.len() - candidates.len();
            for chunk in candidates.chunks(2) {
                progress(done, paths.len());
                done += chunk.len();
                let results = std::thread::scope(|scope| {
                    let tasks: Vec<_> = chunk
                        .iter()
                        .map(|&path| {
                            let id = self.by_path.get(path).copied().unwrap_or_else(Uuid::new_v4);
                            let store = &*self;
                            scope.spawn(move || (id, probe(store, id, path, force, cancel)))
                        })
                        .collect();
                    tasks
                        .into_iter()
                        .map(|t| t.join().map_err(|_| anyhow::anyhow!("probe panic")))
                        .collect::<Result<Vec<_>>>()
                })?;
                for (&path, (id, response)) in chunk.iter().zip(results) {
                    let probe::Report {
                        result,
                        called,
                        bundle,
                        loose,
                    } = response.unwrap_or_else(probe::Report::failed);
                    calls += usize::from(called);
                    if !manual && result["status"] != "confirmed" && result["status"] != "failed" {
                        if let Some(i) = self.by_id.get(&id) {
                            let game = &mut next.games[*i];
                            game.missing = true;
                            game.probe = result;
                        }
                        continue;
                    }
                    let game = if let Some(i) = self.by_id.get(&id) {
                        &mut next.games[*i]
                    } else {
                        next.games.push(serde_json::from_value(
                            json!({"id":id,"path":path,"added_at":now()}),
                        )?);
                        next.games.last_mut().unwrap()
                    };
                    game.detached = false;
                    if result["status"] == "failed" {
                        game.probe = result;
                        continue;
                    }
                    game.entry = result["target"].as_str().map(String::from);
                    game.title.detected = result["metadata"]["title"].as_str().map(String::from);
                    game.fingerprint = result["fingerprint"].clone();
                    game.probe = result;
                    game.missing = false;
                    if game.probe["status"] == "confirmed" {
                        accepted.insert(path.clone());
                    }
                    if called {
                        jobs.push(ArtworkJob::new(self, game, bundle, loose));
                    }
                }
            }
        }
        ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
        progress(paths.len(), paths.len());
        self.replace(next)?;
        Ok((calls, jobs))
    }
}
fn archive_candidate(name: &str) -> bool {
    let Some(stem) = name
        .strip_suffix(".xp3")
        .or_else(|| name.strip_suffix(".xp"))
    else {
        return false;
    };
    let base = stem
        .trim_end_matches(|c: char| c.is_ascii_digit())
        .trim_end_matches(['-', '_']);
    !matches!(
        base,
        "patch" | "savedata" | "bgm" | "music" | "voice" | "sound" | "movie" | "se"
    )
}

fn targets(path: &Path) -> Result<Vec<PathBuf>> {
    if !path.is_dir() {
        return Ok(vec![path.to_owned()]);
    }
    let mut archives = Vec::new();
    for item in fs::read_dir(path)? {
        let item = item?;
        if item.file_type()?.is_file()
            && archive_candidate(&item.file_name().to_string_lossy().to_lowercase())
        {
            archives.push(item.path());
        }
    }
    archives.sort_by_cached_key(|p| {
        let name = p.file_name().unwrap().to_string_lossy().to_lowercase();
        (name != "data.xp3", name, p.clone())
    });
    if archives.is_empty() || path.join("startup.tjs").is_file() {
        archives.insert(0, path.to_owned());
    }
    Ok(archives)
}

#[test]
fn scan_orders_targets_and_excludes_resource_packs() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let dir = tmp.path();
    for name in [
        "PATCH02.XP3",
        "bgm.xp",
        "voice_001.xp3",
        "savedata.xp3",
        "a.XP",
        "data.xp3",
        "startup.tjs",
    ] {
        fs::write(dir.join(name), [])?;
    }
    assert_eq!(
        targets(dir)?,
        [dir.to_owned(), dir.join("data.xp3"), dir.join("a.XP")]
    );
    Ok(())
}

fn stamp(path: &Path) -> Result<(Value, Vec<PathBuf>)> {
    let mut list = vec![];
    let record = |p: &Path| -> Result<Value> {
        let m = p.symlink_metadata()?;
        Ok(json!([p, m.len(), m.modified()?]))
    };
    if path.is_file() {
        list.push(record(path)?)
    }
    let dir = if path.is_dir() {
        path
    } else {
        path.parent().context("missing parent")?
    };
    {
        for item in fs::read_dir(dir)? {
            let p = item?.path();
            let n = p.file_name().unwrap().to_string_lossy().to_lowercase();
            if matches!(n.as_str(), "startup.tjs" | "config.tjs" | "data.xp3")
                || archive_candidate(&n)
                || n.starts_with("patch")
            {
                list.push(record(&p)?)
            }
        }
    }
    let loose = artwork::loose_images(dir)?;
    for p in &loose {
        list.push(record(p)?);
    }
    if path.is_dir() && !path.join("system").is_symlink() {
        for n in ["system/Config.tjs", "system/config.tjs"] {
            let p = path.join(n);
            if p.is_file() {
                list.push(record(&p)?)
            }
        }
    }
    list.sort_by_cached_key(Value::to_string);
    Ok((json!([3, path, list]), loose))
}
fn probe(
    store: &Store,
    id: Uuid,
    path: &Path,
    force: bool,
    cancel: &AtomicBool,
) -> Result<probe::Report> {
    let engine = &store.engine;
    let cache = store.disk.root.join(format!("cache/probes/{id}.json"));
    ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
    let (stamp, loose) = stamp(path)?;
    let key = json!([
        3,
        stamp,
        engine.metadata()?.modified()?,
        std::env::var("KRKR2_XP3_PROTECTED").as_deref() == Ok("reject")
    ]);
    if !force
        && let Ok(bytes) = fs::read(&cache)
        && let Ok(v) = serde_json::from_slice::<Value>(&bytes)
        && v["key"] == key
        && valid_probe(&v["result"])
        && store.artwork_current(id)
    {
        return Ok(probe::Report::new(v["result"].clone(), false));
    }
    let mut selected = None;
    for target in targets(path)? {
        let report = probe::inspect(engine, &target, cancel)?;
        let found = report.result["status"] == "confirmed";
        selected = Some(report);
        if found {
            break;
        }
    }
    let mut report = selected.context("missing probe target")?;
    report.loose = loose;
    let result = &report.result;
    // Invalidate the old completion marker before publishing a new probe.
    // A cancelled artwork job must be retried on the next ordinary scan.
    let marker = store.disk.root.join(format!("cache/thumbnails/{id}.json"));
    if marker.try_exists()? {
        store.marker(id);
        fs::remove_file(marker)?;
    }
    if !result["warnings"].as_array().unwrap().iter().any(|w| {
        matches!(
            w.as_str(),
            Some("timeout" | "cancelled" | "unreadable" | "permission_denied")
        )
    }) {
        atomic(
            &cache,
            &serde_json::to_vec(&json!({"key":key,"result":result}))?,
        )?;
    }
    Ok(report)
}
fn invoke(
    engine: &Path,
    path: &Path,
    args: &[&str],
    output: &File,
    cancel: &AtomicBool,
) -> Result<bool> {
    ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
    let mut child = engine_command(engine)
        .arg("--game")
        .arg(path)
        .args(args)
        .stdout(output.try_clone()?)
        .stderr(Stdio::null())
        .spawn()?;
    let start = Instant::now();
    loop {
        if cancel.load(Ordering::Relaxed) || start.elapsed() > Duration::from_secs(10) {
            let _ = child.kill();
            child.wait()?;
            anyhow::bail!("cancelled or timed out")
        }
        if let Some(status) = child.wait_timeout(Duration::from_millis(40))? {
            ensure!(status.success() || status.code() == Some(2), "probe failed");
            return Ok(status.success());
        }
    }
}
fn valid_probe(v: &Value) -> bool {
    v["v"] == 1
        && matches!(
            v["status"].as_str(),
            Some("confirmed" | "probable" | "invalid" | "unknown")
        )
        && v["warnings"].is_array()
        && v["evidence"].is_array()
}

impl Store {
    fn config(&self, id: Uuid) -> Result<Value> {
        ensure!(self.by_id.contains_key(&id), "missing game");
        let path = self.disk.root.join(format!("games/{id}/config.json"));
        if !path.try_exists()? {
            return Ok(json!({"version":1}));
        }
        let value: Value = serde_json::from_reader(File::open(path)?)?;
        ensure!(value["version"] == 1, "unsupported game config");
        Ok(value)
    }
    pub fn confirm_playable(&mut self, id: Uuid, confirmed: bool) -> Result<()> {
        let mut config = self.config(id)?;
        let g = &self.library.games[self.by_id[&id]];
        config["playable"] = json!(confirmed);
        config["engine_version"] = g
            .history
            .last()
            .map(|r| r["version"].clone())
            .unwrap_or_default();
        config["fingerprint"] = g.fingerprint.clone();
        atomic(
            &self.disk.root.join(format!("games/{id}/config.json")),
            &serde_json::to_vec_pretty(&config)?,
        )
    }
    pub fn playability(&self, id: Uuid) -> Result<&'static str> {
        let config = self.config(id)?;
        let g = &self.library.games[self.by_id[&id]];
        if config["playable"] != true {
            return Ok("未确认");
        }
        if config["fingerprint"] != g.fingerprint
            || g.history
                .last()
                .is_some_and(|r| r["version"] != config["engine_version"])
        {
            return Ok("版本变化，待重验");
        }
        Ok("已确认可玩")
    }
}
