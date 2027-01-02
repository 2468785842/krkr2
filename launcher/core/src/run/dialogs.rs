//! Dialog v1 and launcher events share one ordered connection. Only plain
//! values cross the reader/UI boundary, never game objects or native handles.
use super::*;
use base64::{Engine as _, engine::general_purpose::STANDARD};
use std::io::BufRead;

const MAX_FRAME: u64 = 1024 * 1024;
const MAX_COMMAND: usize = 64 * 1024;
const MAX_IMAGE: usize = 16 * 1024 * 1024;

#[derive(Debug, Copy, Clone, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub struct DialogKey {
    pub session: u64,
    pub dialog: u64,
    pub generation: u64,
}

pub struct DialogImage {
    pub width: u32,
    pub height: u32,
    /// Straight RGBA8, top row first.
    pub rgba: Vec<u8>,
}

#[derive(Clone)]
pub struct DialogSnapshot {
    pub key: DialogKey,
    /// Also changes on a rejected optimistic edit, which has no update event.
    pub revision: u64,
    pub state: Value,
    pub previews: HashMap<i32, Arc<DialogImage>>,
    pub resources: HashMap<u64, Arc<DialogImage>>,
}

#[derive(Clone, Copy, PartialEq, Eq, Hash)]
enum ImageId {
    Preview(i32),
    Resource(u64),
}

struct Window {
    snapshot: Arc<DialogSnapshot>,
    expected: HashSet<ImageId>,
    partial: HashMap<ImageId, DialogImage>,
}

fn control_id(item: &Value) -> Option<i32> {
    item["id"].as_i64()?.try_into().ok()
}

impl Window {
    fn update(&mut self, state: Value) -> Result<()> {
        self.expected.clear();
        for item in state["items"].as_array().context("missing dialog items")? {
            if let Some(id) = control_id(item) {
                self.expected.insert(ImageId::Preview(id));
            }
            for row in item["draw"].as_array().into_iter().flatten() {
                for op in row["commands"].as_array().into_iter().flatten() {
                    if let Some(resource) = op["resource"].as_u64() {
                        self.expected.insert(ImageId::Resource(resource));
                    }
                }
            }
        }
        self.partial.retain(|id, _| self.expected.contains(id));
        let snapshot = Arc::make_mut(&mut self.snapshot);
        snapshot
            .previews
            .retain(|id, _| self.expected.contains(&ImageId::Preview(*id)));
        snapshot
            .resources
            .retain(|id, _| self.expected.contains(&ImageId::Resource(*id)));
        snapshot.revision = state["seq"].as_u64().context("missing dialog sequence")?;
        snapshot.state = state;
        Ok(())
    }

    fn image(&mut self, frame: &Value) -> Result<()> {
        let id = if let Some(resource) = frame["resource"].as_u64() {
            ImageId::Resource(resource)
        } else {
            ImageId::Preview(control_id(frame).context("invalid image id")?)
        };
        if !self.expected.contains(&id) {
            return Ok(());
        }
        let width = u32::try_from(frame["width"].as_u64().context("missing width")?)?;
        let height = u32::try_from(frame["height"].as_u64().context("missing height")?)?;
        let size = (width as usize)
            .checked_mul(height as usize)
            .and_then(|pixels| pixels.checked_mul(4))
            .filter(|&n| n > 0 && n <= MAX_IMAGE)
            .context("invalid image dimensions")?;
        let offset = frame["offset"].as_u64().context("missing image offset")?;
        if offset == 0 {
            self.partial.insert(
                id,
                DialogImage {
                    width,
                    height,
                    rgba: vec![],
                },
            );
        }
        let image = self.partial.get_mut(&id).context("missing first chunk")?;
        ensure!(
            image.width == width && image.height == height && offset == image.rgba.len() as u64,
            "out-of-order dialog image"
        );
        let chunk = STANDARD.decode(frame["data"].as_str().context("missing image data")?)?;
        ensure!(
            !chunk.is_empty() && chunk.len() <= 48 * 1024 && chunk.len() <= size - image.rgba.len(),
            "invalid image chunk length"
        );
        image.rgba.extend_from_slice(&chunk);
        if image.rgba.len() == size {
            let complete = Arc::new(self.partial.remove(&id).unwrap());
            let view = Arc::make_mut(&mut self.snapshot);
            match id {
                ImageId::Preview(id) => {
                    view.previews.insert(id, complete);
                }
                ImageId::Resource(id) => {
                    view.resources.insert(id, complete);
                }
            }
        }
        Ok(())
    }
}

#[derive(Default)]
pub(super) struct Channel {
    session: u64,
    ready: bool,
    request: u64,
    windows: Vec<Window>,
    // Keep an optimistic edit until the engine publishes its updated text.
    // Zero marks the most recent request as acknowledged but not published.
    edits: HashMap<(DialogKey, i32), u64>,
}

impl Channel {
    fn encode(&mut self, command: &str, mut fields: Value) -> Result<String> {
        ensure!(fields.is_object(), "invalid dialog command fields");
        fields["v"] = json!(1);
        fields["session"] = json!(self.session);
        fields["request"] = json!(self.request + 1);
        fields["command"] = json!(command);
        let line = fields.to_string();
        ensure!(line.len() <= MAX_COMMAND, "oversized dialog command");
        self.request += 1;
        Ok(line)
    }

    pub(super) fn ping(&mut self) -> Option<String> {
        (self.ready && !self.windows.is_empty()).then(|| self.encode("ping", json!({})).unwrap())
    }

    fn modal(&self) -> Option<DialogKey> {
        self.windows
            .iter()
            .rev()
            .map(|w| &w.snapshot)
            .find(|w| w.state["visible"] == true && w.state["modeless"] == false)
            .map(|w| w.key)
    }

    pub(super) fn menu_click(
        &mut self,
        commands: &SyncSender<String>,
        menu: &Menu,
        id: u64,
    ) -> Result<()> {
        ensure!(self.ready && self.modal().is_none(), "menu unavailable");
        commands.try_send(self.encode(
            "menu_click",
            json!({
                "menu":{"session":menu.session,"window":menu.window,"version":menu.version,"id":id}
            }),
        )?)?;
        Ok(())
    }

    fn submit(
        &mut self,
        commands: &SyncSender<String>,
        key: DialogKey,
        command: &str,
        mut fields: Value,
    ) -> Result<()> {
        ensure!(
            self.ready && self.modal().is_none_or(|modal| modal == key),
            "dialog unavailable"
        );
        let window = self
            .windows
            .iter()
            .find(|w| w.snapshot.key == key)
            .context("dialog closed or reopened")?;
        ensure!(
            fields.is_object() && window.snapshot.state["visible"] == true,
            "invalid dialog input"
        );
        ensure!(
            matches!(
                command,
                "focus"
                    | "click"
                    | "edit"
                    | "selectText"
                    | "popup"
                    | "check"
                    | "select"
                    | "scroll"
                    | "resize"
                    | "cancel"
            ),
            "unknown dialog input"
        );
        let edit = control_id(&fields).filter(|id| {
            matches!(command, "edit" | "selectText")
                || (command == "select"
                    && window.snapshot.state["items"]
                        .as_array()
                        .into_iter()
                        .flatten()
                        .any(|i| control_id(i) == Some(*id) && i["editable"] == true))
        });
        fields["dialog"] = json!(key.dialog);
        fields["generation"] = json!(key.generation);
        commands.try_send(self.encode(command, fields)?)?;
        if let Some(id) = edit {
            self.edits.insert((key, id), self.request);
        }
        Ok(())
    }

    fn event(&mut self, frame: Value) -> Result<()> {
        let kind = frame["event"].as_str().context("missing dialog event")?;
        if matches!(kind, "ack" | "error") {
            let request = frame["request"].as_u64().context("missing request")?;
            ensure!(
                (1..=self.request).contains(&request),
                "invalid dialog reply"
            );
            let mut rejected = None;
            self.edits.retain(|(key, _), pending| {
                if *pending != request {
                    return true;
                }
                if kind == "error" {
                    rejected = Some(*key);
                    return false;
                }
                *pending = 0;
                true
            });
            if let Some(key) = rejected
                && let Some(w) = self.windows.iter_mut().find(|w| w.snapshot.key == key)
            {
                Arc::make_mut(&mut w.snapshot).revision =
                    frame["seq"].as_u64().context("missing error sequence")?;
            }
            return Ok(());
        }
        let key = DialogKey {
            session: self.session,
            dialog: frame["dialog"].as_u64().context("missing dialog id")?,
            generation: frame["generation"].as_u64().context("missing generation")?,
        };
        if kind == "create" {
            if self.windows.iter().any(|w| {
                w.snapshot.key.dialog == key.dialog && w.snapshot.key.generation >= key.generation
            }) {
                return Ok(());
            }
            self.windows.retain(|w| w.snapshot.key.dialog != key.dialog);
            self.edits.retain(|(old, _), _| old.dialog != key.dialog);
            self.windows.push(Window {
                snapshot: Arc::new(DialogSnapshot {
                    key,
                    revision: 0,
                    state: Value::Null,
                    previews: HashMap::new(),
                    resources: HashMap::new(),
                }),
                partial: HashMap::new(),
                expected: HashSet::new(),
            });
        }
        let Some(window) = self.windows.iter_mut().find(|w| w.snapshot.key == key) else {
            return Ok(());
        };
        match kind {
            "update" | "create" => {
                self.edits
                    .retain(|(target, _), pending| *target != key || *pending != 0);
                window.update(frame)?;
            }
            "image" => window.image(&frame)?,
            "close" => {
                self.edits.retain(|(target, _), _| *target != key);
                self.windows.retain(|w| w.snapshot.key != key);
            }
            _ => anyhow::bail!("unexpected dialog event"),
        }
        Ok(())
    }
}

impl Session {
    pub fn dialogs(&self) -> Vec<Arc<DialogSnapshot>> {
        let events = self.events.lock().unwrap();
        let Some(channel) = &events.dialogs else {
            return vec![];
        };
        channel.windows.iter().map(|w| w.snapshot.clone()).collect()
    }

    pub fn dialog_edit_pending(&self, key: DialogKey, id: i32) -> bool {
        self.events
            .lock()
            .unwrap()
            .dialogs
            .as_ref()
            .is_some_and(|c| c.edits.contains_key(&(key, id)))
    }

    pub fn dialog_command(&self, key: DialogKey, command: &str, fields: Value) -> Result<()> {
        ensure!(!self.stopped, "session stopped");
        self.events
            .lock()
            .unwrap()
            .dialogs
            .as_mut()
            .context("dialog channel unavailable")?
            .submit(&self.commands, key, command, fields)
    }
}

pub(super) fn read_events(
    out: impl Read,
    events: &Mutex<Events>,
    replies: SyncSender<String>,
) -> Result<()> {
    let mut pipe = BufReader::new(out);
    let mut line = Vec::new();
    // Release our sender after hello so dropping Session still closes stdin.
    let mut reply = Some(replies);
    loop {
        line.clear();
        let len = pipe
            .by_ref()
            .take(MAX_FRAME + 2)
            .read_until(b'\n', &mut line)?;
        ensure!(
            len as u64 <= MAX_FRAME + 1 && line.last() == Some(&b'\n'),
            "truncated or oversized event"
        );
        let frame: Value = serde_json::from_slice(&line)?;
        let mut events = events.lock().unwrap();
        ensure!(
            frame["v"] == 1 && frame["seq"] == events.seq + 1,
            "invalid dialog version or sequence"
        );
        events.seq += 1;
        let channel = events.dialogs.as_mut().unwrap();
        let session = frame["session"]
            .as_u64()
            .context("missing dialog session")?;
        if let Some(sender) = reply.take() {
            let capabilities = frame["capabilities"]
                .as_array()
                .context("missing capabilities")?;
            ensure!(
                frame["event"] == "hello"
                    && capabilities.contains(&json!("template"))
                    && capabilities.contains(&json!("rgba8")),
                "incompatible dialog host"
            );
            channel.session = session;
            sender
                .try_send(channel.encode("hello", json!({"capabilities":["template","rgba8"]}))?)?;
        } else {
            ensure!(channel.session == session, "dialog session changed");
            if !channel.ready {
                ensure!(
                    frame["event"] == "ready" && frame["request"] == 1,
                    "expected dialog ready"
                );
                channel.ready = true;
            } else if frame["event"] == "launcher" {
                events.launcher_event(&frame["data"]);
            } else if frame["event"] == "exiting" {
                return Ok(());
            } else {
                channel.event(frame)?;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::mpsc::sync_channel;

    fn ready() -> Channel {
        Channel {
            session: 7,
            request: 1,
            ready: true,
            ..Default::default()
        }
    }

    fn panel() -> Value {
        json!({"seq":5, "dialog":20, "generation":2, "event":"create",
            "modeless":true, "visible":true,
            "items":[{"id":10,"draw":[{"commands":[{"op":"image","resource":1}]}]},
                     {"id":11,"editable":true}]})
    }

    #[test]
    fn launcher_and_dialog_use_one_stream_with_independent_menu_identity() -> Result<()> {
        let packets = [
            json!({"event":"hello", "capabilities":["template","rgba8"]}),
            json!({"event":"ready","request":1}),
            json!({"event":"launcher","data":{"event":"started","version":"sample"}}),
            json!({"event":"launcher","data":{"event":"menu","menu":{
                "session":88,"window":12,"version":19,"items":[]}}}),
            panel(),
            json!({"event":"exiting"}),
        ];
        let mut bytes = vec![];
        for (i, mut packet) in packets.into_iter().enumerate() {
            packet["v"] = json!(1);
            packet["seq"] = json!(i + 1);
            packet["session"] = json!(7);
            writeln!(bytes, "{packet}")?;
        }
        let (sender, received) = sync_channel(4);
        let stream = Mutex::new(Events {
            dialogs: Some(Channel::default()),
            ..Events::default()
        });
        read_events(bytes.as_slice(), &stream, sender.clone())?;
        let events = stream.into_inner().unwrap();
        assert_eq!(events.seq, 6);
        assert_eq!(events.stage, "started");
        let mut channel = events.dialogs.unwrap();
        let key = channel.windows[0].snapshot.key;
        channel.menu_click(&sender, &events.menu, 23)?;
        channel.submit(&sender, key, "click", json!({"id":10}))?;
        let frames: Vec<Value> = received
            .try_iter()
            .map(|line| serde_json::from_str(&line).unwrap())
            .collect();
        assert_eq!(frames.len(), 3);
        for (i, frame) in frames.iter().enumerate() {
            assert_eq!(frame["session"], 7);
            assert_eq!(frame["request"], i + 1);
        }
        assert_eq!(frames[0]["command"], "hello");
        assert_eq!(
            frames[1]["menu"],
            json!({"session":88,"window":12,"version":19,"id":23})
        );
        assert_eq!(frames[2]["generation"], 2);
        assert_eq!(
            serde_json::from_str::<Value>(&channel.ping().unwrap())?["request"],
            4
        );
        Ok(())
    }

    #[test]
    fn late_edits_and_stale_instances_cannot_overwrite_current_text() -> Result<()> {
        let mut channel = ready();
        channel.event(panel())?;
        let key = channel.windows[0].snapshot.key;
        let (tx, _rx) = sync_channel(3);
        for text in ["保", "保存"] {
            channel.submit(&tx, key, "edit", json!({"id":11,"text":text}))?;
        }
        channel.event(json!({"event":"ack","request":2}))?;
        let mut state = panel();
        state["event"] = json!("update");
        channel.event(state.clone())?;
        assert_eq!(channel.edits[&(key, 11)], 3);
        channel.event(json!({"event":"ack","request":3}))?;
        assert!(channel.edits.contains_key(&(key, 11)));
        channel.event(state.clone())?;
        assert!(channel.edits.is_empty());
        channel.submit(&tx, key, "selectText", json!({"id":11,"start":5,"end":10}))?;
        channel.event(json!({"event":"error","request":4,"seq":12}))?;
        assert!(channel.edits.is_empty());
        assert_eq!(channel.windows[0].snapshot.revision, 12);
        let mut reopened = panel();
        reopened["generation"] = json!(3);
        channel.event(reopened)?;
        state["event"] = json!("close");
        channel.event(state)?;
        let (tx, _rx) = sync_channel(1);
        assert!(channel.submit(&tx, key, "cancel", json!({})).is_err());
        let live = channel.windows[0].snapshot.key;
        assert!(
            channel
                .submit(&tx, DialogKey { session: 8, ..live }, "cancel", json!({}))
                .is_err()
        );
        channel.submit(&tx, live, "cancel", json!({}))?;
        Ok(())
    }

    #[test]
    fn partial_drawings_and_previews_are_separate_and_retired_with_their_owners() -> Result<()> {
        let mut channel = ready();
        channel.event(panel())?;
        let mut image = json!({"event":"image","dialog":20,"generation":2,"width":1,"height":1,
            "offset":0,"id":10,"data":STANDARD.encode([1,2,3,4])});
        channel.event(image.clone())?;
        image["resource"] = json!(1);
        image["data"] = json!(STANDARD.encode([5, 6]));
        channel.event(image.clone())?;
        assert!(channel.windows[0].snapshot.resources.is_empty());
        image["offset"] = json!(3);
        assert!(channel.event(image.clone()).is_err());
        image["offset"] = json!(2);
        image["data"] = json!(STANDARD.encode([7, 8]));
        channel.event(image)?;
        let snapshot = channel.windows[0].snapshot.clone();
        assert_eq!(snapshot.resources[&1].rgba, [5, 6, 7, 8]);
        assert_eq!(snapshot.previews[&10].rgba, [1, 2, 3, 4]);
        let mut state = panel();
        state["event"] = json!("update");
        state["items"] = json!([]);
        channel.event(state)?;
        assert!(channel.windows[0].snapshot.resources.is_empty());
        assert!(channel.windows[0].snapshot.previews.is_empty());
        assert_eq!(snapshot.resources.len(), 1);
        Ok(())
    }
}
