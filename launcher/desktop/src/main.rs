mod about;
use gpui::{prelude::*, *};
use launcher_core::{Id, Session, Store};
use rfd::{AsyncFileDialog, AsyncMessageDialog, MessageButtons, MessageDialogResult};
use std::collections::{HashMap, HashSet};
use std::{
    path::PathBuf,
    sync::{
        Arc,
        atomic::{AtomicBool, AtomicUsize, Ordering},
    },
    time::Duration,
};

macro_rules! format_i18n {
    ($template:expr $(, $arg:expr)* $(,)?) => {{
        let mut rendered = $template.to_string();
        $(
            rendered = rendered.replacen("{}", &$arg.to_string(), 1);
        )*
        rendered
    }};
}

fn label(code: &str) -> &str {
    match code {
        "confirmed" => tr().label_confirmed,
        "probable" => tr().label_probable,
        "unknown" => tr().label_unknown,
        "failed" => tr().label_failed,
        "invalid" => tr().label_invalid,
        "loose_startup" => tr().label_loose_startup,
        "xp3_entry" => tr().label_xp3_entry,
        "xp3_index" => tr().label_xp3_index,
        "entry_missing" => tr().label_entry_missing,
        "unsupported_filter" => tr().label_unsupported_filter,
        "unreadable" => tr().label_unreadable,
        "permission_denied" => tr().label_permission_denied,
        "unsafe_path" => tr().label_unsafe_path,
        "corrupt_index" => tr().label_corrupt_index,
        "limit_exceeded" => tr().label_limit_exceeded,
        "unsupported_format" => tr().label_unsupported_format,
        "user_exit" => tr().label_user_exit,
        "exited" => tr().label_exited,
        "abnormal" => tr().label_abnormal,
        "interrupted" => tr().label_interrupted,
        "launch_failed" => tr().label_launch_failed,
        "started" => tr().label_started,
        "storage_ready" => tr().label_storage_ready,
        "script_started" => tr().label_script_started,
        "first_frame" => tr().label_first_frame,
        "error" => tr().label_error,
        other => other,
    }
}
fn age(seconds: Option<u64>) -> String {
    current_lang().age(seconds)
}
struct LibraryView {
    about: about::AboutState,
    selected: Option<Id>,

    collapsed: HashSet<usize>,
    sessions: HashMap<Id, Session>,
    management: bool,
    store: Option<Store>,
    message: String,
    progress: Arc<[AtomicUsize; 2]>,
    cancel: Arc<AtomicBool>,
    focus: FocusHandle,
    dialog_open: bool,
    editing: Option<Id>,
    text: String,
    favorites: bool,
    details: Option<Id>,
    query: String,
    searching: bool,
    recent: bool,
}
#[derive(Clone, Copy)]
enum LibraryAction {
    Search,
    Recent,
    Details(Id),
    SetPlayable(Id, bool),
    Background(Id),
    Candidate(Id, usize, bool),
    SelectBackground(Id, usize),
    ResetBackground(Id),
    Scan,
    RefreshArtwork,
    Add,
    Cancel,
    Favorite(Id),
    Rename(Id),
    Play(Id),
    Stop(Id),
    Retry(Id),
    Cover(Id),
    Clear(Id),
    Move(Id),
    Remove(Id),
    Filter,
}
impl LibraryView {
    fn action(&mut self, action: LibraryAction, cx: &mut Context<Self>) {
        use LibraryAction::*;
        if self.dialog_open {
            return;
        }
        if matches!(action, Cancel) {
            self.cancel.store(true, Ordering::Relaxed);
            return;
        }
        let Some(store) = self.store.as_ref() else {
            return;
        };
        let action = match action {
            Play(id) if self.sessions.get(&id).is_some_and(Session::stopping) => return,
            Play(id) if self.sessions.contains_key(&id) => Stop(id),
            Remove(id) | Move(id) if self.sessions.contains_key(&id) => {
                self.message = tr().msg_stop_first.into();
                cx.notify();
                return;
            }
            other => other,
        };
        let path = match action {
            Move(id) | Retry(id) | Play(id) => {
                let Some(game) = store.library().games.iter().find(|g| g.id == id) else {
                    return;
                };
                Some(game.path.clone())
            }
            _ => None,
        };
        if !matches!(
            action,
            Scan | Add | Move(_) | Cover(_) | Background(_) | Remove(_) | Stop(_)
        ) {
            self.apply(action, path, cx);
            return;
        }

        // 在点击回调释放 GPUI 借用后再创建原生面板。macOS 同步 runModal
        // 会重入键盘布局回调，不能在持有 Context 或 Store 时调用。
        let title = if let Stop(id) = action {
            store
                .library()
                .games
                .iter()
                .find(|g| g.id == id)
                .map(|g| g.display_title())
                .unwrap_or_default()
        } else {
            String::new()
        };
        self.dialog_open = true;
        cx.spawn(async move |this, cx| {
            let selection = match action {
                Stop(_) => {
                    let answer = AsyncMessageDialog::new()
                        .set_title(format_i18n!(tr().confirm_stop_title, title))
                        .set_description(tr().confirm_stop_desc)
                        .set_buttons(MessageButtons::OkCancel)
                        .show()
                        .await;
                    (answer == MessageDialogResult::Ok).then_some(None)
                }
                Remove(_) => {
                    let answer = AsyncMessageDialog::new()
                        .set_description(tr().confirm_remove_desc)
                        .set_buttons(MessageButtons::OkCancel)
                        .show()
                        .await;
                    (answer == MessageDialogResult::Ok).then_some(None)
                }
                _ => {
                    let dialog = AsyncFileDialog::new();
                    let archive = path
                        .as_ref()
                        .and_then(|p| p.extension())
                        .is_some_and(|x| x.eq_ignore_ascii_case("xp3"));
                    let picked = match action {
                        Cover(_) | Background(_) => {
                            dialog
                                .add_filter("Images", &["jpg", "jpeg", "png", "webp"])
                                .pick_file()
                                .await
                        }
                        Add => dialog.add_filter("XP3", &["xp3"]).pick_file().await,
                        Move(_) if archive => dialog.add_filter("XP3", &["xp3"]).pick_file().await,
                        _ => dialog.pick_folder().await,
                    };
                    picked.map(|file| Some(file.path().to_owned()))
                }
            };
            let _ = this.update(cx, |view, cx| {
                view.dialog_open = false;
                if let Some(path) = selection {
                    view.apply(action, path, cx);
                }
            });
        })
        .detach();
    }

    fn apply(&mut self, action: LibraryAction, path: Option<PathBuf>, cx: &mut Context<Self>) {
        use LibraryAction::*;
        let Some(store) = self.store.as_mut() else {
            return;
        };
        let result = match action {
            Search => {
                self.searching = !self.searching;
                self.editing = None;
                self.query.clear();
                Ok(())
            }
            Recent => {
                self.recent = !self.recent;
                Ok(())
            }
            Details(id) => {
                self.details = if self.details == Some(id) {
                    None
                } else {
                    Some(id)
                };
                Ok(())
            }
            SetPlayable(id, value) => store.confirm_playable(id, value),
            SelectBackground(id, index) => store.select_background(id, index),
            Candidate(id, index, wide) => {
                let candidates = store.candidates(id);
                let Some(path) = candidates.get(index) else {
                    return;
                };
                if wide {
                    store.set_background(id, Some(path))
                } else {
                    store.set_cover(id, Some(path))
                }
            }
            ResetBackground(id) => store.set_background(id, None),
            Filter => store
                .set_favorites_only(!self.favorites)
                .map(|_| self.favorites = !self.favorites),
            Rename(id) => {
                self.searching = false;
                self.query.clear();
                self.editing = Some(id);
                self.text.clear();
                Ok(())
            }
            Favorite(id) => store.edit(id, |g| g.favorite = !g.favorite),
            Clear(id) => store.set_cover(id, None),
            Cover(id) => store.set_cover(id, path.as_deref()),
            Background(id) => store.set_background(id, path.as_deref()),
            Move(id) => {
                let Some(path) = path else { return };
                store.relocate(id, &path)
            }
            Remove(id) => store.remove(id),
            Stop(id) => self.sessions.get_mut(&id).map_or(Ok(()), Session::stop),
            Play(id) => store.launch(id).map(|session| {
                self.sessions.insert(id, session);
                cx.spawn(async move |this, cx| {
                    loop {
                        Timer::after(Duration::from_millis(200)).await;
                        if !this
                            .update(cx, |v, cx| {
                                let Some(store) = v.store.as_mut() else {
                                    return true;
                                };
                                let Some(session) = v.sessions.get_mut(&id) else {
                                    return false;
                                };
                                match store.poll(session) {
                                    Ok(None) => return true,
                                    Ok(Some(reason)) => {
                                        v.message = label(&reason).into();
                                        v.sessions.remove(&id);
                                    }
                                    Err(e) => {
                                        v.message = e.to_string();
                                        cx.notify();
                                        return true;
                                    }
                                }
                                cx.notify();
                                false
                            })
                            .unwrap_or(false)
                        {
                            break;
                        }
                    }
                })
                .detach();
            }),
            Scan | Add | Retry(_) | RefreshArtwork => {
                let mut store = self.store.take().unwrap();
                self.cancel.store(false, Ordering::Relaxed);
                let cancel = self.cancel.clone();
                let progress = self.progress.clone();
                self.message = if matches!(action, RefreshArtwork) {
                    tr().scanning_artwork
                } else {
                    tr().scanning_games
                }
                .into();
                self.editing = None;
                progress[1].store(0, Ordering::Relaxed);
                let task = cx.background_executor().spawn(async move {
                    let result = if matches!(action, RefreshArtwork) {
                        let paths = store.outdated_artwork();
                        progress[1].store(paths.len(), Ordering::Relaxed);
                        paths
                            .iter()
                            .enumerate()
                            .try_for_each(|(i, p)| {
                                progress[0].store(i, Ordering::Relaxed);
                                store.scan(p, false, true, &cancel, |_, _| {}).map(|_| ())
                            })
                            .map(|_| tr().artwork_updated.to_string())
                    } else {
                        let path = path.expect("scan selection");
                        store
                            .scan(
                                &path,
                                matches!(action, Retry(_)),
                                !matches!(action, Scan),
                                &cancel,
                                |n, total| {
                                    progress[0].store(n, Ordering::Relaxed);
                                    progress[1].store(total, Ordering::Relaxed);
                                },
                            )
                            .map(|calls| format_i18n!(tr().scan_done, calls))
                    };
                    (store, result)
                });
                cx.spawn(async move |this, cx| {
                    let (store, result) = task.await;
                    let _ = this.update(cx, |view, cx| {
                        for g in &store.library().games {
                            ImageSource::from(store.cover(g.id)).remove_asset(cx);
                            ImageSource::from(store.background(g.id)).remove_asset(cx);
                            for p in store.candidates(g.id) {
                                ImageSource::from(p).remove_asset(cx);
                            }
                        }
                        view.store = Some(store);
                        view.message = result
                            .map(|s| label(&s).to_owned())
                            .unwrap_or_else(|e| e.to_string());
                        cx.notify()
                    });
                })
                .detach();
                cx.spawn(async move |this, cx| {
                    loop {
                        Timer::after(Duration::from_millis(120)).await;
                        if !this
                            .update(cx, |view, cx| {
                                cx.notify();
                                view.store.is_none()
                            })
                            .unwrap_or(false)
                        {
                            break;
                        }
                    }
                })
                .detach();
                cx.notify();
                return;
            }
            Cancel => return,
        };
        if let Cover(id) | Background(id) | Clear(id) | ResetBackground(id) | Candidate(id, _, _) =
            action
        {
            ImageSource::from(store.cover(id)).remove_asset(cx);
            ImageSource::from(store.background(id)).remove_asset(cx);
        }
        self.message = result.err().map(|e| e.to_string()).unwrap_or_default();
        cx.notify()
    }
    fn key(&mut self, event: &KeyDownEvent, _: &mut Window, cx: &mut Context<Self>) {
        if event.keystroke.key == "f2" {
            self.management = !self.management;
            self.editing = None;
            self.searching = false;
            cx.notify();
            return;
        }
        if self.editing.is_none() && !self.searching {
            return;
        }
        let buffer = if self.searching {
            &mut self.query
        } else {
            &mut self.text
        };
        let k = &event.keystroke;
        match k.key.as_str() {
            "escape" => {
                self.editing = None;
                self.searching = false;
                self.query.clear();
            }
            "enter" => {
                let Some(id) = self.editing else { return };
                let name = buffer.trim().to_owned();
                if let Some(s) = &mut self.store
                    && let Err(e) =
                        s.edit(id, |g| g.title.custom = (!name.is_empty()).then_some(name))
                {
                    self.message = e.to_string()
                }
                self.editing = None
            }
            "backspace" => {
                buffer.pop();
            }
            "v" if k.modifiers.platform || k.modifiers.control => {
                if let Some(t) = cx.read_from_clipboard().and_then(|i| i.text()) {
                    buffer.push_str(&t)
                }
            }
            _ => {
                if let Some(t) = &k.key_char {
                    buffer.push_str(t)
                }
            }
        }
        let buffer = if self.searching {
            &mut self.query
        } else {
            &mut self.text
        };
        *buffer = buffer
            .chars()
            .filter(|c| !c.is_control())
            .take(128)
            .collect();
        cx.notify()
    }
}
impl LibraryView {
    fn home(&self, cx: &mut Context<Self>) -> Div {
        let store = self.store.as_ref().unwrap();
        let lib = store.library();
        let mut list = div().id("folders").flex_1().min_h_0().overflow_y_scroll();
        let mut groups = vec![Vec::new(); lib.folders.len() + 1];
        for (i, g) in lib.games.iter().enumerate() {
            let group = lib
                .folders
                .iter()
                .enumerate()
                .filter(|(_, p)| g.path.starts_with(p))
                .max_by_key(|(_, p)| p.components().count())
                .map_or(lib.folders.len(), |(i, _)| i);
            groups[group].push((i, g));
        }
        let selected = lib
            .games
            .iter()
            .find(|g| Some(g.id) == self.selected)
            .or_else(|| lib.games.first());
        for (index, games) in groups.into_iter().enumerate() {
            let folder = lib.folders.get(index);
            if folder.is_none() && games.is_empty() {
                continue;
            }
            let name = folder
                .map(|p| {
                    p.file_name()
                        .unwrap_or(p.as_os_str())
                        .to_string_lossy()
                        .into_owned()
                })
                .unwrap_or_else(|| tr().other_games.into());
            let key = if folder.is_some() { index } else { usize::MAX };
            let closed = self.collapsed.contains(&key);
            list = list.child(
                div()
                    .id(("folder", index))
                    .flex()
                    .items_center()
                    .gap_2()
                    .px_2()
                    .py_3()
                    .cursor_pointer()
                    .text_color(rgb(0xacbbd0))
                    .child(if closed { "▸" } else { "▾" })
                    .child(div().flex_1().truncate().child(name))
                    .child(games.len().to_string())
                    .on_click(cx.listener(move |v, _, _, cx| {
                        if !v.collapsed.remove(&key) {
                            v.collapsed.insert(key);
                        }
                        cx.notify()
                    })),
            );
            if closed {
                continue;
            }
            for (i, g) in games {
                let id = g.id;
                let mut row = div()
                    .id(("game", i))
                    .flex()
                    .items_center()
                    .gap_2()
                    .rounded_md()
                    .p_2()
                    .cursor_pointer()
                    .bg(rgb(if selected.is_some_and(|s| s.id == id) {
                        0x293951
                    } else {
                        0x111722
                    }))
                    .hover(|s| s.bg(rgb(0x263345)))
                    .on_click(cx.listener(move |v, _, _, cx| {
                        v.selected = Some(id);
                        cx.notify()
                    }));
                row = row
                    .pl_5()
                    .child(div().flex_1().truncate().child(g.display_title()));
                if self.sessions.contains_key(&id) {
                    row = row.child(div().size(px(8.)).rounded_full().bg(rgb(0x5de3b0)))
                }
                list = list.child(row);
            }
        }
        let side = div()
            .w(relative(0.2))
            .min_w(px(195.))
            .h_full()
            .flex_none()
            .flex()
            .flex_col()
            .gap_2()
            .p_3()
            .bg(rgb(0x111722))
            .child(
                div()
                    .id("add-folder")
                    .rounded_lg()
                    .bg(rgb(0x263247))
                    .hover(|s| s.bg(rgb(0x334259)))
                    .py_3()
                    .text_center()
                    .cursor_pointer()
                    .child(tr().add_folder)
                    .on_click(cx.listener(|v, _, _, cx| v.action(LibraryAction::Scan, cx))),
            )
            .child(list)
            .child(
                div()
                    .text_xs()
                    .text_color(rgb(0xaabbcf))
                    .child(self.message.clone()),
            )
            .child(
                div()
                    .text_xs()
                    .text_color(rgb(0x9bb0c9))
                    .child(format_i18n!(
                        tr().games_summary,
                        lib.games.len(),
                        self.sessions.len()
                    )),
            );
        let mut hero = div()
            .relative()
            .flex_1()
            .min_w_0()
            .h_full()
            .overflow_hidden()
            .bg(linear_gradient(
                145.,
                linear_color_stop(rgb(0x435d7b), 0.),
                linear_color_stop(rgb(0x142034), 1.),
            ));
        if let Some(g) = selected {
            let id = g.id;
            let bg = store.background(id);
            let wide = bg.is_file();
            let path = if wide { bg } else { store.cover(id) };
            if path.is_file() {
                hero = hero.child(
                    img(path)
                        .absolute()
                        .size_full()
                        .object_fit(ObjectFit::Contain),
                )
            }
            let (slots, selected_slot) = store.background_slots(id);
            let mut title = div()
                .flex_1()
                .min_w_0()
                .child(div().truncate().text_3xl().child(g.display_title()));
            if slots.len() > 1 {
                let mut dots = div().flex().items_center().mt_2();
                for slot in slots {
                    let active = selected_slot == Some(slot);
                    dots = dots.child(
                        div()
                            .id(("background", slot))
                            .p_1()
                            .cursor_pointer()
                            .child(
                                div()
                                    .w(px(if active { 18. } else { 8. }))
                                    .h(px(8.))
                                    .rounded_full()
                                    .bg(if active {
                                        rgba(0x97ead3ff)
                                    } else {
                                        rgba(0xffffff99)
                                    }),
                            )
                            .on_click(cx.listener(move |v, _, _, cx| {
                                v.action(LibraryAction::SelectBackground(id, slot), cx)
                            })),
                    );
                }
                title = title.child(dots);
            }
            let running = self.sessions.get(&id);
            let stopping = running.is_some_and(|s| s.stopping());
            let button = div()
                .id("run")
                .rounded_lg()
                .px_6()
                .py_3()
                .flex_none()
                .text_lg()
                .cursor_pointer()
                .text_color(rgb(0x152334))
                .bg(rgb(if running.is_some() {
                    0xffada5
                } else {
                    0x97ead3
                }))
                .hover(|s| s.opacity(0.9))
                .child(if stopping {
                    tr().stopping
                } else if running.is_some() {
                    tr().stop_game
                } else {
                    tr().start_game
                })
                .on_click(cx.listener(move |v, _, _, cx| v.action(LibraryAction::Play(id), cx)));
            hero = hero.child(
                div()
                    .absolute()
                    .inset_0()
                    .bg(linear_gradient(
                        180.,
                        linear_color_stop(rgba(0x08102000), 0.52),
                        linear_color_stop(rgba(0x081020ed), 1.),
                    ))
                    .flex()
                    .items_end()
                    .gap_4()
                    .p_8()
                    .child(title)
                    .child(button),
            );
        } else {
            hero = hero
                .flex()
                .items_center()
                .justify_center()
                .child(tr().add_folder_hint)
        }
        div()
            .flex()
            .size_full()
            .text_sm()
            .text_color(rgb(0xf2f6ff))
            .child(side)
            .child(hero)
    }
}
impl LibraryView {
    fn render_library(&mut self, _: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        use LibraryAction::*;
        if !self.management && self.store.is_some() {
            return div()
                .id("home")
                .size_full()
                .track_focus(&self.focus)
                .on_key_down(cx.listener(Self::key))
                .child(self.home(cx));
        }
        let button = |label: &'static str, index: usize, action: LibraryAction| {
            let primary = matches!(action, Play(_));
            div()
                .id((label, index))
                .cursor_pointer()
                .rounded_md()
                .px_3()
                .py_1()
                .bg(rgb(if primary { 0x176454 } else { 0x334155 }))
                .hover(|s| s.bg(rgb(0x427c78)))
                .child(label)
                .on_click(cx.listener(move |view, _, _, cx| view.action(action, cx)))
        };
        let mut page = div()
            .id("library")
            .track_focus(&self.focus)
            .on_key_down(cx.listener(Self::key))
            .size_full()
            .overflow_y_scroll()
            .bg(rgb(0x111827))
            .text_color(rgb(0xf1f5f9))
            .p_6()
            .child(div().text_2xl().child(tr().library_heading))
            .child(
                div()
                    .my_3()
                    .text_sm()
                    .text_color(rgb(0xfcd095))
                    .child(tr().warn_trust),
            )
            .child(self.message.clone());
        if let Some(store) = &self.store {
            page = page.child(
                div()
                    .flex()
                    .gap_2()
                    .my_3()
                    .child(button(tr().scan_folder, 0, Scan))
                    .child(button(tr().add_xp3, 0, Add))
                    .child(button(
                        if self.searching {
                            tr().clear_search
                        } else {
                            tr().search
                        },
                        0,
                        Search,
                    ))
                    .child(button(
                        if self.recent {
                            tr().path_sort
                        } else {
                            tr().recent_sort
                        },
                        0,
                        Recent,
                    ))
                    .child(button(
                        if self.favorites {
                            tr().show_all
                        } else {
                            tr().favorites_only
                        },
                        0,
                        Filter,
                    )),
            );
            if store.library().games.is_empty() {
                page = page.child(div().p_6().child(tr().empty_library))
            }
            if self.searching {
                page = page.child(
                    div()
                        .py_2()
                        .child(format_i18n!(tr().search_prefix, self.query)),
                )
            }
            let mut games = store.library().search(&self.query);
            if self.recent {
                games.sort_by_key(|g| std::cmp::Reverse(g.last_played))
            } else {
                games.sort_by_key(|g| &g.path)
            }
            let mut counts = std::collections::HashMap::new();
            for game in &store.library().games {
                if let Some(hash) = game.fingerprint["index_hash"].as_str() {
                    *counts.entry(hash).or_insert(0) += 1;
                }
            }
            for (i, g) in games.into_iter().enumerate() {
                if self.favorites && !g.favorite {
                    continue;
                }
                let id = g.id;
                let cover = store.cover(id);
                let mut row = div()
                    .flex()
                    .gap_4()
                    .bg(rgb(0x1e293b))
                    .p_4()
                    .rounded_lg()
                    .mb_3();
                if cover.exists() {
                    row = row.child(
                        img(cover)
                            .w(px(88.))
                            .h(px(120.))
                            .object_fit(ObjectFit::Contain),
                    )
                } else {
                    row = row.child(
                        div()
                            .w(px(88.))
                            .h(px(120.))
                            .rounded_md()
                            .bg(rgb(0x26374a))
                            .flex()
                            .items_center()
                            .justify_center()
                            .child("K²"),
                    )
                }
                let title = if self.editing == Some(id) {
                    format_i18n!(tr().rename_prefix, self.text)
                } else {
                    g.display_title()
                };
                let status = if g.missing {
                    tr().status_missing
                } else {
                    label(
                        g.probe["status"]
                            .as_str()
                            .unwrap_or(tr().status_pending_rescan),
                    )
                };
                let mut facts = vec![status];
                for field in ["evidence", "warnings"] {
                    if let Some(values) = g.probe[field].as_array() {
                        facts.extend(values.iter().filter_map(|v| v.as_str()).map(label));
                    }
                }
                let details = format_i18n!(
                    tr().details_template,
                    facts.join(" · "),
                    g.play_count,
                    g.play_time_seconds / 60,
                    label(g.last_status.as_deref().unwrap_or(tr().status_unrun))
                );
                let duplicate = g.fingerprint["index_hash"]
                    .as_str()
                    .and_then(|hash| counts.get(hash))
                    .is_some_and(|n| *n > 1);
                let details = if duplicate {
                    format!("{details}{}", tr().duplicate_suffix)
                } else {
                    details
                };
                let actions = div()
                    .flex()
                    .flex_wrap()
                    .gap_2()
                    .text_sm()
                    .child(button(
                        if self.sessions.contains_key(&id) {
                            tr().btn_stop_game
                        } else {
                            tr().btn_play
                        },
                        i,
                        Play(id),
                    ))
                    .child(button(tr().btn_details, i, Details(id)))
                    .child(button(
                        if g.favorite {
                            tr().btn_unfavorite
                        } else {
                            tr().btn_favorite
                        },
                        i,
                        Favorite(id),
                    ))
                    .child(button(tr().btn_rename, i, Rename(id)))
                    .child(button(tr().btn_cover, i, Cover(id)))
                    .child(button(tr().btn_clear, i, Clear(id)))
                    .child(button(tr().btn_rescan, i, Retry(id)))
                    .child(button(tr().btn_move, i, Move(id)))
                    .child(button(tr().btn_remove, i, Remove(id)));
                page = page.child(
                    row.child(
                        div()
                            .flex()
                            .flex_col()
                            .gap_2()
                            .child(div().text_lg().child(title))
                            .child(
                                div()
                                    .text_sm()
                                    .text_color(rgb(0xa3b8d1))
                                    .child(g.path.display().to_string()),
                            )
                            .child(div().text_sm().child(details))
                            .child(actions),
                    ),
                );
                if self.details == Some(id) {
                    let playable = store.playability(id).unwrap_or(tr().playable_error);
                    let mut panel = div()
                        .p_4()
                        .mb_3()
                        .rounded_lg()
                        .bg(rgb(0x253349))
                        .flex()
                        .flex_col()
                        .gap_2()
                        .child(format_i18n!(
                            tr().entry_summary,
                            g.entry.as_deref().unwrap_or(tr().label_unknown),
                            playable,
                            g.history
                                .iter()
                                .filter(|r| r["status"] == "exited" || r["status"] == "user_exit")
                                .count()
                        ))
                        .child(format_i18n!(
                            tr().title_summary,
                            g.title.runtime.as_deref().unwrap_or("—"),
                            g.title.detected.as_deref().unwrap_or("—")
                        ))
                        .child(
                            div()
                                .flex()
                                .gap_2()
                                .child(button(tr().btn_change_bg, i, Background(id)))
                                .child(button(tr().btn_clear_bg, i, ResetBackground(id)))
                                .child(button(tr().btn_confirm_playable, i, SetPlayable(id, true)))
                                .child(button(
                                    tr().btn_unconfirm_playable,
                                    i,
                                    SetPlayable(id, false),
                                )),
                        );
                    let bg = store.background(id);
                    if bg.exists() {
                        panel = panel.child(
                            img(bg)
                                .w(px(384.))
                                .h(px(180.))
                                .object_fit(ObjectFit::Contain),
                        )
                    }
                    let mut gallery = div().flex().flex_wrap().gap_3();
                    for (slot, p) in store.candidates(id).into_iter().enumerate() {
                        gallery = gallery.child(
                            div()
                                .flex()
                                .flex_col()
                                .gap_1()
                                .child(img(p).w(px(150.)).h(px(88.)).object_fit(ObjectFit::Contain))
                                .child(
                                    div()
                                        .flex()
                                        .gap_1()
                                        .text_sm()
                                        .child(button(
                                            tr().btn_make_cover,
                                            slot,
                                            Candidate(id, slot, false),
                                        ))
                                        .child(button(
                                            tr().btn_make_bg,
                                            slot,
                                            Candidate(id, slot, true),
                                        )),
                                ),
                        );
                    }
                    panel = panel.child(gallery);
                    for r in g.history.iter().rev().take(5) {
                        panel = panel.child(div().text_sm().child(format!(
                            "{}   ·   {}   ·   {}   ·   {}",
                            age(r["started"].as_u64()),
                            r["version"].as_str().unwrap_or("—"),
                            label(r["stage"].as_str().unwrap_or("—")),
                            label(r["status"].as_str().unwrap_or("—"))
                        )));
                    }
                    page = page.child(panel);
                }
            }
        } else {
            page = page.child(
                div()
                    .flex()
                    .gap_3()
                    .child(format!(
                        "{} / {}",
                        self.progress[0].load(Ordering::Relaxed),
                        self.progress[1].load(Ordering::Relaxed)
                    ))
                    .child(button(tr().btn_cancel, 0, Cancel)),
            )
        }
        page
    }
}
fn main() {
    let engine = std::env::args_os()
        .nth(1)
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            std::env::current_exe()
                .unwrap()
                .with_file_name(if cfg!(windows) { "krkr2.exe" } else { "krkr2" })
        });
    let dirs = directories::ProjectDirs::from("org", "krkr2", "KrkrLauncher")
        .expect("private data directory");
    let root = dirs.data_local_dir().join("launcher-data");
    let store = match Store::open(root, engine) {
        Ok(s) => s,
        Err(e) => {
            rfd::MessageDialog::new()
                .set_title("KrKr2")
                .set_description(format!("{e:#}"))
                .show();
            return;
        }
    };
    Application::new().run(move |cx| {
        cx.on_window_closed(|cx| {
            if cx.windows().is_empty() {
                cx.quit()
            }
        })
        .detach();
        let bounds = Bounds::centered(None, size(px(1160.), px(540.)), cx);
        cx.open_window(
            WindowOptions {
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                ..Default::default()
            },
            move |window, cx| {
                cx.new(move |cx| {
                    window.set_window_title(tr().app_title);
                    let focus = cx.focus_handle();
                    focus.focus(window);
                    let weak = cx.weak_entity();
                    window.on_window_should_close(cx, move |_, cx| {
                        weak.update(cx, |view: &mut LibraryView, cx| {
                            if !view.sessions.is_empty() {
                                view.message = tr().close_running.into();
                                cx.notify();
                                return false;
                            }
                            if view.store.is_some() {
                                return true;
                            }
                            view.cancel.store(true, Ordering::Relaxed);
                            cx.notify();
                            false
                        })
                        .unwrap_or(true)
                    });
                    let favorites = store.favorites_only().unwrap_or_default();
                    let refresh = !store.outdated_artwork().is_empty();
                    let mut view = LibraryView {
                        about: Default::default(),
                        selected: None,
                        collapsed: Default::default(),
                        sessions: Default::default(),
                        management: false,
                        store: Some(store),
                        message: String::new(),
                        progress: Default::default(),
                        cancel: Default::default(),
                        focus,
                        dialog_open: false,
                        editing: None,
                        text: String::new(),
                        favorites,
                        details: None,
                        searching: false,
                        query: String::new(),
                        recent: false,
                    };
                    if refresh {
                        view.apply(LibraryAction::RefreshArtwork, None, cx);
                    }
                    view
                })
            },
        )
        .unwrap();
        cx.activate(true);
    });
}
impl Render for LibraryView {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        if self.about.open {
            about::render(self, cx).into_any_element()
        } else {
            let library = self.render_library(window, cx).into_any_element();
            let entry = about::entry_button(cx).into_any_element();
            gpui::div()
                .relative()
                .w_full()
                .h_full()
                .child(library)
                .child(entry)
                .into_any_element()
        }
    }
}

static CURRENT_LANGUAGE: std::sync::atomic::AtomicU8 = std::sync::atomic::AtomicU8::new(255);

fn current_lang() -> launcher_core::Lang {
    use std::sync::atomic::Ordering;
    let raw = CURRENT_LANGUAGE.load(Ordering::Relaxed);
    if raw == 255 {
        let detected = launcher_core::Lang::detect();
        set_current_lang(detected);
        detected
    } else if raw == 1 {
        launcher_core::Lang::EnUs
    } else {
        launcher_core::Lang::ZhCn
    }
}

fn set_current_lang(lang: launcher_core::Lang) {
    use std::sync::atomic::Ordering;
    let raw = if matches!(lang, launcher_core::Lang::EnUs) {
        1
    } else {
        0
    };
    CURRENT_LANGUAGE.store(raw, Ordering::Relaxed);
}

fn tr() -> launcher_core::i18n::Text {
    current_lang().text()
}
