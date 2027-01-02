//! GPUI presentation of dialog v1. The engine owns every control's semantics
//! and decides whether a close request ends the dialog.
mod controls;
mod editor;
mod paint;
#[cfg(all(test, target_os = "windows"))]
mod smoke;

use super::{Id, LibraryView, Session, palette};
use gpui::{prelude::*, *};
use launcher_core::{DialogKey, DialogSnapshot};
use serde_json::{Value, json};
use std::{collections::HashMap, sync::Arc};

fn number(v: &Value, key: &str) -> i32 {
    v[key].as_i64().unwrap_or_default() as i32
}
fn text<'a>(v: &'a Value, key: &str) -> &'a str {
    v[key].as_str().unwrap_or_default()
}
fn items<'a>(v: &'a Value, key: &str) -> &'a [Value] {
    v[key].as_array().map(Vec::as_slice).unwrap_or_default()
}
fn flag(v: &Value, key: &str) -> bool {
    v[key].as_bool().unwrap_or_default()
}
fn client_size(state: &Value) -> Size<Pixels> {
    size(
        px(number(state, "width").clamp(1, 65535) as f32),
        px(number(state, "height").clamp(1, 65535) as f32),
    )
}

fn options(state: &Value, cx: &App) -> WindowOptions {
    let area = cx
        .primary_display()
        .map(|d| d.bounds().size)
        .unwrap_or(size(px(1024.), px(768.)));
    let desired = client_size(state);
    let extent = size(
        desired
            .width
            .max(px(160.))
            .min((area.width - px(32.)).max(px(160.))),
        desired
            .height
            .max(px(60.))
            .min((area.height - px(96.)).max(px(60.))),
    );
    WindowOptions {
        window_bounds: Some(WindowBounds::Windowed(Bounds::centered(None, extent, cx))),
        window_min_size: Some(size(px(160.), px(60.))),
        is_resizable: number(state, "style") & 0x40000 != 0,
        is_minimizable: flag(state, "modeless"),
        focus: !flag(state, "modeless") || flag(state, "activate"),
        ..Default::default()
    }
}

#[derive(Default)]
pub(super) struct Windows {
    open: HashMap<(Id, DialogKey), WindowHandle<Panel>>,
}
impl Windows {
    fn retain(&mut self, game: Id, keep: impl Fn(DialogKey) -> bool, cx: &mut App) {
        self.open.retain(|(id, key), handle| {
            if *id != game || keep(*key) {
                return true;
            }
            let _ = handle.update(cx, |v, window, _| {
                v.images.reset(window);
                window.remove_window();
            });
            false
        });
    }

    pub fn close(&mut self, game: Id, cx: &mut App) {
        self.retain(game, |_| false, cx);
    }

    pub fn sync(
        &mut self,
        game: Id,
        session: &Session,
        theme: &str,
        cx: &mut Context<LibraryView>,
    ) {
        let mut dialogs = session.dialogs();
        dialogs.retain(|d| flag(&d.state, "visible"));
        self.retain(game, |key| dialogs.iter().any(|d| d.key == key), cx);
        // Scope modality to the game, never to the launcher or another game.
        let modal = dialogs
            .iter()
            .rev()
            .find(|d| !flag(&d.state, "modeless"))
            .map(|d| d.key);
        for snapshot in dialogs {
            let key = snapshot.key;
            let blocked = modal.is_some_and(|k| k != key);
            if let Some(window) = self.open.get(&(game, key)) {
                if window.read(cx).is_ok_and(|v| {
                    Arc::ptr_eq(&v.snapshot, &snapshot) && v.theme == theme && v.blocked == blocked
                }) {
                    continue;
                }
                if window
                    .update(cx, |v, window, cx| {
                        let changed = v.snapshot.revision != snapshot.revision;
                        let activate = !blocked
                            && (v.blocked
                                || (v.snapshot.state["seq"] != snapshot.state["seq"]
                                    && flag(&snapshot.state, "activate")));
                        if changed {
                            if v.snapshot.state["title"] != snapshot.state["title"] {
                                window.set_window_title(text(&snapshot.state, "title"));
                            }
                            if client_size(&snapshot.state) != client_size(&v.snapshot.state)
                                && client_size(&snapshot.state) != window.viewport_size()
                            {
                                if let Some(WindowBounds::Windowed(bounds)) =
                                    options(&snapshot.state, cx).window_bounds
                                {
                                    window.resize(bounds.size);
                                }
                            }
                        }
                        if !Arc::ptr_eq(&v.snapshot, &snapshot) {
                            v.images.reset(window);
                            v.snapshot = snapshot.clone();
                            if changed {
                                v.reconcile(session);
                            }
                        }
                        v.theme = theme.to_owned();
                        v.blocked = blocked;
                        if activate {
                            window.activate_window();
                        }
                        cx.notify();
                    })
                    .is_ok()
                {
                    continue;
                }
            }
            let owner = cx.weak_entity();
            let mut opts = options(&snapshot.state, cx);
            opts.focus &= !blocked;
            let new = cx.open_window(opts, |window, cx| {
                window.set_window_title(text(&snapshot.state, "title"));
                cx.new(|cx| {
                    let focus = cx.focus_handle();
                    focus.focus(window);
                    let weak = cx.weak_entity();
                    window.on_window_should_close(cx, move |_, cx| {
                        weak.update(cx, |view: &mut Panel, cx| {
                            view.send("cancel", json!({}), cx);
                            false
                        })
                        .unwrap_or(true)
                    });
                    if number(&snapshot.state, "style") & 0x40000 != 0 {
                        cx.observe_window_bounds(window, |v: &mut Panel, window, cx| {
                            let extent = window.viewport_size();
                            if extent != v.extent && extent.width > px(0.) && extent.height > px(0.)
                            {
                                v.extent = extent;
                                if extent != client_size(&v.snapshot.state) {
                                    let width = f32::from(extent.width).round() as i32;
                                    let height = f32::from(extent.height).round() as i32;
                                    v.send("resize", json!({"width":width,"height":height}), cx);
                                }
                            }
                        })
                        .detach();
                    }
                    let mut view = Panel {
                        game,
                        owner,
                        snapshot,
                        focus,
                        blocked,
                        theme: theme.to_owned(),
                        extent: window.viewport_size(),
                        active: 0,
                        editors: Default::default(),
                        images: Default::default(),
                        scroll: Default::default(),
                    };
                    view.reconcile(session);
                    view
                })
            });
            match new {
                Ok(window) => {
                    self.open.insert((game, key), window);
                }
                Err(e) => {
                    eprintln!("GPUI dialog: {e}");
                    let _ = session.dialog_command(key, "cancel", json!({}));
                }
            }
        }
    }
}

struct Panel {
    game: Id,
    owner: WeakEntity<LibraryView>,
    snapshot: Arc<DialogSnapshot>,
    theme: String,
    focus: FocusHandle,
    blocked: bool,
    active: i32,
    extent: Size<Pixels>,
    images: paint::Images,
    editors: HashMap<i32, editor::Editor>,
    scroll: HashMap<i32, (ScrollHandle, i32)>,
}
impl Panel {
    fn reconcile(&mut self, session: &Session) {
        self.active = number(&self.snapshot.state, "focus");
        let mut existing = std::mem::take(&mut self.editors);
        for item in items(&self.snapshot.state, "items") {
            if !flag(item, "visible") {
                continue;
            }
            let id = number(item, "id");
            if text(item, "type") == "edit" || flag(item, "editable") {
                let mut editor = existing.remove(&id).unwrap_or_default();
                if editor.marked.is_none() && !session.dialog_edit_pending(self.snapshot.key, id) {
                    editor.sync(item);
                }
                self.editors.insert(id, editor);
            }
            if matches!(text(item, "type"), "list" | "combo" | "listview" | "tab") {
                let top = number(item, "topIndex");
                let (h, previous) = self.scroll.entry(id).or_default();
                if top >= 0 && top != *previous {
                    *previous = top;
                    h.scroll_to_top_of_item(top as usize);
                }
            }
        }
    }

    fn send(&self, command: &str, fields: Value, cx: &mut Context<Self>) -> bool {
        if self.blocked {
            return false;
        }
        self.owner
            .update(cx, |v, cx| {
                let Some(session) = v.sessions.get(&self.game) else {
                    return false;
                };
                if let Err(error) = session.dialog_command(self.snapshot.key, command, fields) {
                    v.message = error.to_string();
                    cx.notify();
                    false
                } else {
                    true
                }
            })
            .unwrap_or(false)
    }

    fn focus_item(&mut self, id: i32, cx: &mut Context<Self>) {
        if self.active != id && self.send("focus", json!({"id":id}), cx) {
            self.active = id;
            cx.notify();
        }
    }
}

impl Render for Panel {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        super::home::set_appearance(&self.theme, window.appearance());
        let snapshot = self.snapshot.clone();
        let state = &snapshot.state;
        let mut extent = client_size(state);
        let mut controls = div().relative().flex_none();
        let mut popups = Vec::new();
        for item in items(state, "items")
            .iter()
            .filter(|item| flag(item, "visible"))
        {
            let (w, h) = (number(item, "w"), number(item, "h"));
            if w <= 0 || h <= 0 {
                continue;
            }
            let x = number(item, "x") as f32;
            let y = number(item, "y") as f32;
            extent.width = extent.width.max(px(x + w as f32));
            extent.height = extent.height.max(px(y + h as f32));
            let element = self.control(item, w, h, &mut popups, cx);
            controls = controls.child(
                element
                    .absolute()
                    .left(px(x))
                    .top(px(y))
                    .w(px(w as f32))
                    .when(!flag(item, "enabled"), |c| c.opacity(0.5)),
            );
        }
        let font_size = match number(state, "pointSize") {
            1..=72 => (number(state, "pointSize") as f32 * 4. / 3.).clamp(11., 36.),
            _ => 14.,
        };
        let p = palette();
        div()
            .id("dialog")
            .track_focus(&self.focus)
            .on_key_down(cx.listener(Self::key))
            .relative()
            .size_full()
            .overflow_scroll()
            .bg(rgb(p.bg))
            .text_color(rgb(p.text))
            .text_size(px(font_size))
            .line_height(px(font_size + 4.))
            .child(controls.w(extent.width).h(extent.height).children(popups))
            .when(self.blocked, |d| {
                d.child(div().absolute().inset_0().bg(rgba(0x00000048)).occlude())
            })
    }
}
