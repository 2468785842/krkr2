use super::*;
use std::{
    collections::VecDeque,
    io::BufReader,
    sync::mpsc::{Receiver, RecvTimeoutError, SyncSender, TryRecvError},
    sync::{Arc, Mutex},
    thread,
};
mod dialogs;
pub use dialogs::{DialogImage, DialogKey, DialogSnapshot};
#[derive(Debug, Clone, Deserialize)]
pub struct MenuItem {
    pub id: u64,
    pub caption: String,
    pub shortcut: String,
    pub enabled: bool,
    pub checked: bool,
    pub radio: bool,
    pub separator: bool,
    pub children: Vec<MenuItem>,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Menu {
    pub session: u64,
    pub window: u64,
    pub version: u64,
    pub items: Vec<MenuItem>,
}

impl Menu {
    fn command(&self, id: u64) -> String {
        json!({"v":1,"command":"menu_click","session":self.session,"window":self.window,"version":self.version,"id":id}).to_string()
    }
}

#[derive(Default)]
struct Events {
    seq: u64,
    stage: String,
    version: String,
    title: Option<String>,
    candidate: Option<(String, Instant)>,
    error: bool,
    user_close: bool,
    menu: Arc<Menu>,
    dialogs: Option<dialogs::Channel>,
}
impl Events {
    fn accept(&mut self, line: &[u8]) {
        let Ok(v) = serde_json::from_slice::<Value>(line) else {
            return;
        };
        let seq = v["seq"].as_u64().unwrap_or_default();
        if v["v"] != 1 || seq <= self.seq {
            return;
        }
        self.seq = seq;
        self.launcher_event(&v);
    }

    fn launcher_event(&mut self, v: &Value) {
        match v["event"].as_str() {
            Some("menu") => {
                if let Ok(menu) = serde_json::from_value::<Menu>(v["menu"].clone()) {
                    self.menu = Arc::new(menu);
                }
            }
            Some("user_close") => self.user_close = true,
            Some("title_changed") => {
                self.settle();
                if let Some(t) = v["title"]
                    .as_str()
                    .map(str::trim)
                    .filter(|t| !t.is_empty() && t.len() <= 512 && *t != "krkr2")
                {
                    self.candidate = Some((t.into(), Instant::now()));
                }
            }
            Some(
                stage @ ("started" | "storage_ready" | "script_started" | "first_frame" | "error"),
            ) => {
                self.stage = stage.into();
                if stage == "error" {
                    self.error = true
                }
                if let Some(version) = v["version"].as_str() {
                    self.version = version.into()
                }
            }
            _ => {}
        }
    }
    fn settle(&mut self) {
        if self.title.is_none()
            && let Some((title, time)) = &self.candidate
            && time.elapsed() >= Duration::from_millis(500)
        {
            self.title = Some(title.clone())
        }
    }
}
fn drain(out: impl Read, events: Arc<Mutex<Events>>) {
    const MAX_LINE: usize = 512 * 1024;
    let mut line = Vec::new();
    for byte in BufReader::new(out).bytes().map_while(Result::ok) {
        if byte == b'\n' {
            if line.len() <= MAX_LINE {
                events.lock().unwrap().accept(&line)
            }
            line.clear()
        } else if line.len() <= MAX_LINE {
            line.push(byte)
        }
    }
}

// Only this thread writes to stdin. A blocked game cannot block GPUI, and a
// heartbeat cannot overtake a command queued while recv_timeout was waking.
fn write_commands(mut input: impl Write, incoming: Receiver<String>, events: Arc<Mutex<Events>>) {
    loop {
        let line = match incoming.recv_timeout(Duration::from_secs(10)) {
            Ok(line) => line,
            Err(RecvTimeoutError::Disconnected) => return,
            Err(RecvTimeoutError::Timeout) => {
                let mut events = events.lock().unwrap();
                match incoming.try_recv() {
                    Ok(line) => line,
                    Err(TryRecvError::Disconnected) => return,
                    Err(TryRecvError::Empty) => {
                        let Some(ping) = events.dialogs.as_mut().and_then(dialogs::Channel::ping)
                        else {
                            continue;
                        };
                        ping
                    }
                }
            }
        };
        if writeln!(input, "{line}").is_err() {
            return;
        }
    }
}
const LOG_LIMIT: usize = 16 * 1024;

#[derive(Default)]
struct LogTail {
    bytes: VecDeque<u8>,
    dirty: bool,
}

impl LogTail {
    fn push(&mut self, chunk: &[u8]) {
        let chunk = &chunk[chunk.len().saturating_sub(LOG_LIMIT)..];
        let discard = (self.bytes.len() + chunk.len()).saturating_sub(LOG_LIMIT);
        self.bytes.drain(..discard);
        self.bytes.extend(chunk);
        self.dirty = true;
    }

    fn text(&mut self) -> String {
        let bytes = self.bytes.make_contiguous();
        // The oldest bytes can be a suffix of a UTF-8 character after eviction.
        let start = bytes
            .iter()
            .position(|b| b & 0xc0 != 0x80)
            .unwrap_or(bytes.len());
        String::from_utf8_lossy(&bytes[start..]).into_owned()
    }
}

fn drain_log(mut input: impl Read, log: Arc<Mutex<LogTail>>) {
    let mut buffer = [0u8; 8192];
    loop {
        match input.read(&mut buffer) {
            Ok(0) => break,
            Ok(n) => log.lock().unwrap().push(&buffer[..n]),
            Err(e) if e.kind() == std::io::ErrorKind::Interrupted => continue,
            Err(_) => break,
        }
    }
}

pub struct Session {
    id: Uuid,
    child: std::process::Child,
    events: Arc<Mutex<Events>>,
    reader: thread::JoinHandle<()>,
    logger: thread::JoinHandle<()>,
    log: Arc<Mutex<LogTail>>,
    start: Instant,
    elapsed: u64,
    stopped: bool,
    commands: SyncSender<String>,
    last_seq: u64,
}
impl Session {
    /// Snapshot the latest 16 KiB of stderr only if the reader has added data.
    /// Reading a snapshot does not consume the exit diagnostic.
    pub fn take_log_update(&self) -> Option<String> {
        let mut log = self.log.lock().unwrap();
        std::mem::take(&mut log.dirty).then(|| log.text())
    }

    pub fn menu(&self) -> Arc<Menu> {
        self.events.lock().unwrap().menu.clone()
    }
    pub fn stage(&self) -> String {
        self.events.lock().unwrap().stage.clone()
    }
    pub fn changed(&mut self) -> bool {
        let seq = self.events.lock().unwrap().seq;
        std::mem::replace(&mut self.last_seq, seq) != seq
    }
    pub fn click(&self, snapshot: &Menu, id: u64) -> Result<()> {
        let mut events = self.events.lock().unwrap();
        ensure!(
            !self.stopped && std::ptr::eq(events.menu.as_ref(), snapshot),
            "menu changed"
        );
        if let Some(channel) = &mut events.dialogs {
            channel.menu_click(&self.commands, snapshot, id)?;
        } else {
            self.commands.try_send(snapshot.command(id))?;
        }
        Ok(())
    }
    pub fn stop(&mut self) -> Result<()> {
        if self.child.try_wait()?.is_none() {
            self.child.kill()?;
            self.stopped = true;
        }
        Ok(())
    }
    pub fn stopping(&self) -> bool {
        self.stopped
    }
}
impl Store {
    pub fn play(&mut self, id: Uuid) -> Result<String> {
        let mut session = self.launch(id)?;
        loop {
            if let Some(reason) = self.poll(&mut session)? {
                return Ok(reason);
            }
            thread::sleep(Duration::from_millis(100));
        }
    }
    pub fn launch(&mut self, id: Uuid) -> Result<Session> {
        self.launch_game(id, false)
    }
    /// GPUI consumes the dialog stream and its nested launcher notifications.
    /// Non-interactive clients using launch/play retain the engine's own UI.
    pub fn launch_with_dialogs(&mut self, id: Uuid) -> Result<Session> {
        self.launch_game(id, true)
    }
    fn launch_game(&mut self, id: Uuid, with_dialogs: bool) -> Result<Session> {
        let game = self
            .library
            .games
            .iter()
            .find(|g| g.id == id)
            .context("missing game")?;
        ensure!(
            game.last_status.as_deref() != Some("running"),
            "already running"
        );
        let start = Instant::now();
        let run = Uuid::new_v4();
        ensure!(game.path.exists(), "game path does not exist");
        let (path, settings) = self.launch_settings(id)?;
        let started_ms = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default()
            .as_millis() as u64;
        let log_dir = crate::diagnostics::prepare_run_log_dir(&game.path)?;
        self.edit(id, |g| {
            g.last_status = Some("running".into());
            g.last_played = Some(now());
            g.history.push(json!({
                "run_id":run, "started":now(), "started_ms":started_ms, "status":"running",
                "fingerprint_version":g.fingerprint["version"]
            }));
            if g.history.len() > 32 {
                g.history.drain(..g.history.len() - 32);
            }
        })?;
        let transport: &[&str] = if with_dialogs {
            &["--dialog=stdio", "--launcher-events=dialog"]
        } else {
            &["--launcher-events=stdio"]
        };
        let mut child = match engine_command(&self.engine)
            .arg("--game")
            .arg(path)
            .args(transport)
            .arg("--log-dir")
            .arg(&log_dir)
            .args(settings)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()
        {
            Ok(c) => c,
            Err(e) => {
                self.edit(id, |g| {
                    g.last_status = Some("launch_failed".into());
                    let r = g.history.last_mut().unwrap();
                    r["status"] = json!("launch_failed");
                    r["ended"] = json!(now());
                })?;
                return Err(e.into());
            }
        };
        let input = child.stdin.take().unwrap();
        let (commands, incoming) =
            std::sync::mpsc::sync_channel(if with_dialogs { 64 } else { 16 });
        let output = child.stdout.take().unwrap();
        let errors = child.stderr.take().unwrap();
        let events = Arc::new(Mutex::new(Events {
            dialogs: with_dialogs.then(dialogs::Channel::default),
            ..Events::default()
        }));
        let stream = events.clone();
        let log = Arc::new(Mutex::new(LogTail::default()));
        let writer = events.clone();
        thread::spawn(move || write_commands(input, incoming, writer));
        let reader = if with_dialogs {
            let replies = commands.clone();
            let diagnostics = log.clone();
            thread::spawn(move || {
                let result = dialogs::read_events(output, &stream, replies);
                let mut events = stream.lock().unwrap();
                events.dialogs = Some(dialogs::Channel::default());
                events.seq += 1;
                if let Err(error) = result {
                    events.error = true;
                    diagnostics
                        .lock()
                        .unwrap()
                        .push(format!("dialog stdio: {error}\n").as_bytes());
                }
            })
        } else {
            thread::spawn(move || drain(output, stream))
        };
        let sink = log.clone();
        let logger = thread::spawn(move || drain_log(errors, sink));
        Ok(Session {
            id,
            child,
            events,
            reader,
            logger,
            log,
            start,
            elapsed: 0,
            stopped: false,
            commands,
            last_seq: 0,
        })
    }
    pub fn poll(&mut self, session: &mut Session) -> Result<Option<String>> {
        let id = session.id;
        let start = session.start;
        let elapsed = session.elapsed;
        let events = &session.events;
        let Some(status) = session.child.try_wait()? else {
            let seconds = start.elapsed().as_secs();
            if seconds >= elapsed + 30 {
                let stage = events.lock().unwrap().stage.clone();
                self.edit(id, |g| {
                    g.play_time_seconds += seconds - elapsed;
                    g.history.last_mut().unwrap()["stage"] = json!(stage);
                })?;
                session.elapsed = seconds;
            }
            return Ok(None);
        };
        if !session.reader.is_finished() || !session.logger.is_finished() {
            return Ok(None);
        }
        let mut e = events.lock().unwrap();
        e.settle();
        let reason = if session.stopped {
            "user_exit"
        } else if !status.success() && matches!(e.stage.as_str(), "" | "started" | "storage_ready")
        {
            "launch_failed"
        } else if !status.success() || e.error {
            "abnormal"
        } else if e.user_close {
            "user_exit"
        } else if e.stage.is_empty() {
            "unknown"
        } else {
            "exited"
        };
        self.edit(id, |g| {
            g.play_count += 1;
            g.play_time_seconds += start.elapsed().as_secs() - elapsed;
            g.last_status = Some(reason.into());
            if let Some(title) = &e.title {
                g.title.runtime = Some(title.clone())
            }
            let r = g.history.last_mut().unwrap();
            r["stage"] = json!(e.stage);
            r["version"] = json!(e.version);
            r["ended"] = json!(now());
            r["status"] = json!(reason);
            r["code"] = json!(status.code());
        })?;
        if !status.success() && !session.stopped {
            let log = session.log.lock().unwrap().text();
            return Ok(Some(format!(
                "{reason} · {}",
                log.lines()
                    .next_back()
                    .unwrap_or_default()
                    .chars()
                    .take(200)
                    .collect::<String>()
            )));
        }
        Ok(Some(reason.into()))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn stderr_tail_is_bounded_and_preserves_split_utf8_and_final_line() {
        let log = Arc::new(Mutex::new(LogTail::default()));
        drain_log(&b"first\n"[..], log.clone());
        let mut tail = log.lock().unwrap();
        assert_eq!(tail.text(), "first\n");
        tail.push(&vec![b'x'; LOG_LIMIT * 2]);
        let bytes = "加载成功\nlast line".as_bytes();
        tail.push(&bytes[..2]);
        tail.push(&bytes[2..]);
        assert_eq!(tail.bytes.len(), LOG_LIMIT);
        assert!(tail.text().ends_with("加载成功\nlast line"));
        tail.push(&vec![b'y'; LOG_LIMIT - bytes.len() + 1]);
        assert!(tail.text().starts_with("载成功\nlast line"));
    }
    #[test]
    fn menu_click_uses_the_displayed_session_and_window() {
        let mut events = Events::default();
        let item = json!({"id":8,"caption":"保存","shortcut":"Ctrl+S","checked":true,
            "enabled":true,"separator":false,"radio":false,"children":[]});
        events.accept(
            json!({"v":1,"event":"menu","seq":1,"menu":{
                "session":70,"window":42,"version":10,"items":[item]
            }})
            .to_string()
            .as_bytes(),
        );
        assert_eq!(events.menu.items[0].caption, "保存");
        let command: Value = serde_json::from_str(&events.menu.command(8)).unwrap();
        assert_eq!(
            command,
            json!({"v":1,"command":"menu_click","session":70,"window":42,"version":10,"id":8})
        );
        events.accept(br#"{"v":1,"event":"menu","seq":2,"menu":{"session":70,"window":0,"version":11,"items":[]}}"#);
        assert!(events.menu.items.is_empty());
    }
    #[test]
    fn malformed_late_and_unstable_titles() {
        let mut events = Events::default();
        events.accept(b"garbage");
        events.accept(br#"{"v":2,"seq":8,"event":"error"}"#);
        events.accept(br#"{"v":1,"seq":2,"event":"first_frame"}"#);
        events.accept(br#"{"v":1,"seq":1,"event":"started"}"#);
        assert_eq!(events.stage, "first_frame");
        events.accept(br#"{"v":1,"seq":3,"event":"title_changed","title":"fps 22"}"#);
        events.accept(br#"{"v":1,"seq":4,"event":"title_changed","title":"stable"}"#);
        assert!(events.title.is_none());
        events.candidate.as_mut().unwrap().1 -= Duration::from_secs(1);
        events.settle();
        assert_eq!(events.title.as_deref(), Some("stable"));
    }
    #[test]
    fn oversize_line_is_discarded() {
        let events = Arc::new(Mutex::new(Events::default()));
        let mut data = vec![b'x'; 1024 * 1024];
        data.extend_from_slice(b"\n{\"v\":1,\"seq\":1,\"event\":\"error\"}\n");
        drain(data.as_slice(), events.clone());
        assert!(events.lock().unwrap().error);
    }
}
