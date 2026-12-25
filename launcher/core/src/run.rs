use super::*;
use std::{
    io::BufReader,
    sync::{Arc, Mutex},
    thread,
};
#[derive(Default)]
struct Events {
    seq: u64,
    stage: String,
    version: String,
    title: Option<String>,
    candidate: Option<(String, Instant)>,
    error: bool,
    user_close: bool,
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
        match v["event"].as_str() {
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
    let mut line = Vec::new();
    for byte in BufReader::new(out).bytes().map_while(Result::ok) {
        if byte == b'\n' {
            if line.len() <= 4096 {
                events.lock().unwrap().accept(&line)
            }
            line.clear()
        } else if line.len() <= 4096 {
            line.push(byte)
        }
    }
}
pub struct Session {
    id: Uuid,
    child: std::process::Child,
    events: Arc<Mutex<Events>>,
    reader: thread::JoinHandle<()>,
    logger: Option<thread::JoinHandle<std::collections::VecDeque<u8>>>,
    start: Instant,
    elapsed: u64,
    stopped: bool,
}
impl Session {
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
        let path = self.library.games[self.by_id[&id]].launch_target();
        let mut child = match Command::new(&self.engine)
            .arg("--game")
            .arg(path)
            .arg("--launcher-events=stdio")
            .arg("--log-dir")
            .arg(&log_dir)
            .stdin(Stdio::null())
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
        let output = child.stdout.take().unwrap();
        let mut errors = child.stderr.take().unwrap();
        let events = Arc::new(Mutex::new(Events::default()));
        let stream = events.clone();
        let reader = thread::spawn(move || drain(output, stream));
        let logger = thread::spawn(move || {
            let mut tail = std::collections::VecDeque::<u8>::with_capacity(16384);
            let mut buffer = [0u8; 8192];
            while let Ok(n) = errors.read(&mut buffer) {
                if n == 0 {
                    break;
                }
                let discard = (tail.len() + n).saturating_sub(16384);
                tail.drain(..discard);
                tail.extend(&buffer[..n]);
            }
            tail
        });
        Ok(Session {
            id,
            child,
            events,
            reader,
            logger: Some(logger),
            start,
            elapsed: 0,
            stopped: false,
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
        if !session.reader.is_finished()
            || session.logger.as_ref().is_some_and(|l| !l.is_finished())
        {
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
        if !status.success()
            && !session.stopped
            && let Some(logger) = session.logger.take()
        {
            let mut tail = logger.join().unwrap_or_default();
            let log = String::from_utf8_lossy(tail.make_contiguous());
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
