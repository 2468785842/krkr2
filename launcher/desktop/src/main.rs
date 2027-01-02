#![cfg_attr(target_os = "windows", windows_subsystem = "windows")]

mod about;
mod assets;
mod dialogs;
mod glass;
mod logs;
mod preferences;
use gpui::{prelude::*, *};
use home::{Filter as GameFilter, palette, t};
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

mod home;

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
        "size_mismatch" => tr().label_size_mismatch,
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
    spinner: Entity<home::Spinner>,
    about: about::AboutState,
    selected: Option<Id>,
    preferences: Option<preferences::Editor>,
    theme: String,
    exclude_filter: GameFilter,
    cover_filter: GameFilter,
    menu_scope: Option<(Id, u64, u64)>,
    menu_path: Vec<u64>,

    collapsed: HashSet<usize>,
    sessions: HashMap<Id, Session>,
    dialogs: dialogs::Windows,
    logs: HashMap<Id, logs::RunLog>,
    glass: glass::Glass,
    management: bool,
    store: Option<Store>,
    message: String,
    progress: Arc<[AtomicUsize; 2]>,
    cancel: Arc<AtomicBool>,
    artwork_busy: bool,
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
    Refresh(usize),
    Rescan(usize),
    Forget(usize),
    Exclude(Id),
    Configure(Option<Id>),
    About,
    Home,
    ResetFilters,
    Manage,
    FilterExcluded,
    FilterCover,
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
    ShowLog(Id, bool),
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
        if self.artwork_busy
            && matches!(
                action,
                Scan | Add | Retry(_) | Refresh(_) | Rescan(_) | Move(_) | Remove(_)
            )
        {
            self.message = tr().scanning_artwork.into();
            cx.notify();
            return;
        }
        let Some(store) = self.store.as_ref() else {
            return;
        };
        let action = match action {
            Configure(id) => {
                match preferences::Editor::load(store, id) {
                    Ok(editor) => {
                        self.preferences = Some(editor);
                        self.editing = None;
                        self.searching = false;
                        self.query.clear();
                        self.message.clear();
                    }
                    Err(e) => self.message = e,
                }
                cx.notify();
                return;
            }
            Play(id) if self.sessions.get(&id).is_some_and(Session::stopping) => return,
            Play(id) if self.sessions.contains_key(&id) => Stop(id),
            Forget(i)
                if store.library().folders.get(i).is_some_and(|folder| {
                    store.library().games.iter().any(|game| {
                        self.sessions.contains_key(&game.id) && game.path.starts_with(folder)
                    })
                }) =>
            {
                self.message = tr().msg_stop_first.into();
                cx.notify();
                return;
            }
            Remove(id) | Move(id) if self.sessions.contains_key(&id) => {
                self.message = tr().msg_stop_first.into();
                cx.notify();
                return;
            }
            other => other,
        };
        let path = match action {
            Refresh(i) | Rescan(i) => store.library().folders.get(i).cloned(),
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
            Configure(_) => unreachable!(),
            Forget(i) => store.forget_folder(i).map(|_| self.collapsed.clear()),
            Exclude(id) => store.edit(id, |g| g.excluded = !g.excluded),
            Home | ResetFilters | Manage | About => {
                self.management = matches!(action, Manage);
                self.about.open = matches!(action, About);
                self.preferences = None;
                self.editing = None;
                self.searching = false;
                self.query.clear();
                self.menu_path.clear();
                if matches!(action, Home | ResetFilters) {
                    self.recent = false;
                    if matches!(action, ResetFilters) {
                        self.cover_filter = GameFilter::All;
                        self.exclude_filter = GameFilter::All;
                    } else {
                        self.exclude_filter = GameFilter::Without;
                    }
                    if self.favorites
                        && let Err(e) = store.set_favorites_only(false)
                    {
                        self.message = e.to_string();
                        cx.notify();
                        return;
                    }
                    self.favorites = false;
                }
                Ok(())
            }
            FilterCover => {
                self.cover_filter = self.cover_filter.next();
                Ok(())
            }
            FilterExcluded => {
                self.exclude_filter = self.exclude_filter.next();
                Ok(())
            }
            Search => {
                self.searching = !self.searching;
                self.editing = None;
                self.query.clear();
                Ok(())
            }
            Recent => {
                if !self.management && self.favorites {
                    if let Err(e) = store.set_favorites_only(false) {
                        self.message = e.to_string();
                        cx.notify();
                        return;
                    }
                    self.favorites = false;
                }
                self.recent = !self.recent;
                self.menu_path.clear();
                self.exclude_filter = GameFilter::Without;
                self.selected = None;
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
            Filter => store.set_favorites_only(!self.favorites).map(|_| {
                self.favorites = !self.favorites;
                self.recent = false;
                self.exclude_filter = GameFilter::Without;
                self.menu_path.clear();
            }),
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
            Remove(id) => store.remove(id).map(|_| {
                self.logs.remove(&id);
            }),
            ShowLog(id, open) => {
                if let Some(log) = self.logs.get_mut(&id) {
                    log.expanded = Some(open);
                }
                Ok(())
            }
            Stop(id) => self.sessions.get_mut(&id).map_or(Ok(()), Session::stop),
            Play(id) => store
                .launch_with_dialogs(id)
                .inspect_err(|err| {
                    let mut log = logs::RunLog::default();
                    log.fail(&format!("{err:#}"));
                    self.logs.insert(id, log);
                })
                .map(|session| {
                    self.selected = Some(id);
                    self.menu_path.clear();
                    if self.management {
                        self.exclude_filter = GameFilter::All;
                        self.cover_filter = GameFilter::All;
                        self.recent = false;
                        self.searching = false;
                        self.query.clear();
                    }
                    self.management = false;
                    self.logs.insert(id, Default::default());
                    self.sessions.insert(id, session);
                    cx.spawn(async move |this, cx| {
                        let mut next_poll = std::time::Instant::now();
                        loop {
                            Timer::after(Duration::from_millis(25)).await;
                            if !this
                                .update(cx, |v, cx| {
                                    // Dialog input must not wait for a library scan or log poll.
                                    let Some(session) = v.sessions.get(&id) else {
                                        return false;
                                    };
                                    v.dialogs.sync(id, session, &v.theme, cx);
                                    if std::time::Instant::now() < next_poll {
                                        return true;
                                    }
                                    next_poll =
                                        std::time::Instant::now() + Duration::from_millis(200);
                                    let Some(store) = v.store.as_mut() else {
                                        return true;
                                    };
                                    let Some(session) = v.sessions.get_mut(&id) else {
                                        return false;
                                    };
                                    let result = store.poll(session);
                                    let log = v.logs.get_mut(&id).unwrap();
                                    let updated = log.refresh(session);
                                    match result {
                                        Ok(None) => {
                                            if session.changed() || updated {
                                                cx.notify();
                                            }
                                            return true;
                                        }
                                        Ok(Some(reason)) => {
                                            let code = reason
                                                .split_once(" · ")
                                                .map_or(reason.as_str(), |(code, _)| code);
                                            v.message = label(code).into();
                                            if matches!(code, "abnormal" | "launch_failed") {
                                                log.fail(&v.message);
                                            }
                                            v.sessions.remove(&id);
                                            v.dialogs.close(id, cx);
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
            Scan | Add | Retry(_) | Refresh(_) | Rescan(_) | RefreshArtwork => {
                if path.is_none() && !matches!(action, RefreshArtwork) {
                    return;
                }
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
                    let mut jobs = vec![];
                    let result = if matches!(action, RefreshArtwork) {
                        let paths = store.outdated_artwork();
                        progress[1].store(paths.len(), Ordering::Relaxed);
                        paths
                            .iter()
                            .enumerate()
                            .try_for_each(|(i, p)| {
                                progress[0].store(i, Ordering::Relaxed);
                                store
                                    .scan_deferred(p, false, true, &cancel, |_, _| {})
                                    .map(|(_, pending)| jobs.extend(pending))
                            })
                            .map(|_| tr().artwork_updated.to_string())
                    } else {
                        let path = path.expect("scan selection");
                        store
                            .scan_deferred(
                                &path,
                                matches!(action, Retry(_) | Rescan(_)),
                                matches!(action, Add | Retry(_)),
                                &cancel,
                                |n, total| {
                                    progress[0].store(n, Ordering::Relaxed);
                                    progress[1].store(total, Ordering::Relaxed);
                                },
                            )
                            .map(|(calls, pending)| {
                                jobs = pending;
                                format_i18n!(tr().scan_done, calls)
                            })
                    };
                    (store, result, jobs)
                });
                let cancel = self.cancel.clone();
                cx.spawn(async move |this, cx| {
                    let (store, result, jobs) = task.await;
                    let total = jobs.len();
                    if this
                        .update(cx, |view, cx| {
                            view.store = Some(store);
                            view.artwork_busy = total != 0;
                            view.message = result
                                .map(|s| label(&s).to_owned())
                                .unwrap_or_else(|e| e.to_string());
                            cx.notify()
                        })
                        .is_err()
                    {
                        return;
                    }
                    for job in jobs {
                        if cancel.load(Ordering::Relaxed) {
                            break;
                        }
                        let id = job.id();
                        let stop = cancel.clone();
                        let result = cx
                            .background_executor()
                            .spawn(async move { job.run(&stop) })
                            .await;
                        if this
                            .update(cx, |view, cx| {
                                if let Some(store) = view.store.as_ref() {
                                    for p in store.candidates(id) {
                                        ImageSource::from(p).remove_asset(cx);
                                    }
                                }
                                if let Err(e) = result {
                                    view.message = e.to_string();
                                }
                                cx.notify();
                            })
                            .is_err()
                        {
                            return;
                        }
                    }
                    let _ = this.update(cx, |view, cx| {
                        view.artwork_busy = false;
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
        if self.preferences.is_some() {
            self.preference_key(event, cx);
            return;
        }
        if event.keystroke.key == "escape" && self.editing.is_none() && !self.searching {
            if self.menu_path.pop().is_none() {
                self.management = false;
            }
            cx.notify();
            return;
        }
        if event.keystroke.key == "f2" {
            self.management = !self.management;
            self.editing = None;
            self.searching = false;
            self.query.clear();
            self.menu_path.clear();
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
    fn render_library(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        use LibraryAction::*;
        if !self.management && self.store.is_some() {
            return div()
                .id("home")
                .size_full()
                .track_focus(&self.focus)
                .on_key_down(cx.listener(Self::key))
                .child(self.home(window, cx));
        }
        let p = palette();
        let button = |label: &'static str, index: usize, action: LibraryAction| {
            let primary = matches!(action, Play(_));
            home::button((label, index), label, primary)
                .on_click(cx.listener(move |view, _, _, cx| view.action(action, cx)))
        };
        let mut page = div()
            .id("library")
            .track_focus(&self.focus)
            .on_key_down(cx.listener(Self::key))
            .size_full()
            .overflow_y_scroll()
            .bg(rgb(p.bg))
            .text_color(rgb(p.text))
            .p_6()
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_4()
                    .child(button(tr().back, 0, Home))
                    .child(
                        div()
                            .font_weight(FontWeight::SEMIBOLD)
                            .text_2xl()
                            .child(tr().library_heading),
                    ),
            )
            .child(
                div()
                    .my_3()
                    .text_sm()
                    .text_color(rgb(p.muted))
                    .child(tr().warn_trust),
            )
            .child(self.message.clone())
            .when(self.artwork_busy, |page| {
                page.child(button(tr().btn_cancel, 0, Cancel))
            });
        if let Some(store) = &self.store {
            page = page.child(
                div()
                    .flex()
                    .flex_wrap()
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
                if g.detached || self.favorites && (!g.favorite || g.excluded) {
                    continue;
                }
                let id = g.id;
                let cover = store.cover(id);
                let mut row = div()
                    .flex()
                    .gap_4()
                    .bg(rgb(p.panel))
                    .border_1()
                    .border_color(rgb(p.line))
                    .p_4()
                    .rounded_xl()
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
                            .bg(rgb(palette().hover))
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
                    .child(button(
                        t("游戏设置", "Game settings", "ゲーム設定", "게임 설정"),
                        i,
                        Configure(Some(id)),
                    ))
                    .child(button(
                        if g.excluded {
                            t("恢复", "Restore", "復元", "복원")
                        } else {
                            t("排除", "Exclude", "除外", "제외")
                        },
                        i,
                        Exclude(id),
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
                            .flex_1()
                            .min_w_0()
                            .flex()
                            .flex_col()
                            .gap_2()
                            .child(
                                div()
                                    .text_lg()
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .child(title),
                            )
                            .child(
                                div()
                                    .text_sm()
                                    .text_color(rgb(p.muted))
                                    .child(g.path.display().to_string()),
                            )
                            .child(div().text_sm().child(details))
                            .child(actions),
                    ),
                );
                if self.details == Some(id) {
                    let playable = current_lang().playability(store.playability(id).unwrap_or(""));
                    let mut panel = div()
                        .p_4()
                        .mb_3()
                        .rounded_lg()
                        .bg(rgb(palette().panel))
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
    let root = std::env::var_os("KRKR2_LAUNCHER_DATA_DIR")
        .map(PathBuf::from)
        .filter(|p| p.is_absolute())
        .unwrap_or_else(|| {
            directories::ProjectDirs::from("org", "krkr2", "KrkrLauncher")
                .expect("private data directory")
                .data_local_dir()
                .join("launcher-data")
        });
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
    run_app(store, |_, _| {});
}

fn run_app(store: Store, ready: impl FnOnce(WindowHandle<LibraryView>, &mut App) + 'static) {
    let app = Application::new().with_assets(assets::Assets);
    app.run(move |cx| {
        cx.on_window_closed(|cx| {
            if cx.windows().is_empty() {
                cx.quit()
            }
        })
        .detach();
        let bounds = Bounds::centered(None, size(px(1140.), px(720.)), cx);
        let lang = store
            .saved_language()
            .and_then(|s| launcher_core::Lang::parse(&s))
            .unwrap_or_else(launcher_core::Lang::detect);
        set_current_lang(lang);
        let library = cx.open_window(
            WindowOptions {
                #[cfg(target_os = "linux")]
                app_id: Some("krkr-launcher".into()),
                window_bounds: Some(WindowBounds::Windowed(bounds)),
                window_min_size: Some(size(px(890.), px(590.))),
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
                            if view.store.is_some() && !view.artwork_busy {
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
                        spinner: cx.new(|_| home::Spinner),
                        about: Default::default(),
                        theme: store.theme().unwrap_or_else(|_| "system".into()),
                        exclude_filter: GameFilter::Without,
                        cover_filter: GameFilter::All,
                        preferences: None,
                        menu_scope: None,
                        menu_path: vec![],
                        selected: None,
                        collapsed: Default::default(),
                        sessions: Default::default(),
                        dialogs: Default::default(),
                        logs: Default::default(),
                        glass: Default::default(),
                        management: false,
                        store: Some(store),
                        message: String::new(),
                        progress: Default::default(),
                        cancel: Default::default(),
                        artwork_busy: false,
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
        );
        let library = library.unwrap();
        cx.activate(true);
        ready(library, cx);
    });
}
impl Render for LibraryView {
    fn render(&mut self, window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        home::set_appearance(&self.theme, window.appearance());
        window.set_window_title(tr().app_title);
        if self.about.open {
            about::render(self, cx).into_any_element()
        } else if self.preferences.is_some() && self.store.is_some() {
            self.render_preferences(cx).into_any_element()
        } else {
            self.render_library(window, cx).into_any_element()
        }
    }
}

static CURRENT_LANGUAGE: std::sync::OnceLock<std::sync::RwLock<launcher_core::Lang>> =
    std::sync::OnceLock::new();
fn current_lang() -> launcher_core::Lang {
    *CURRENT_LANGUAGE
        .get_or_init(|| std::sync::RwLock::new(launcher_core::Lang::detect()))
        .read()
        .unwrap()
}

fn set_current_lang(lang: launcher_core::Lang) {
    *CURRENT_LANGUAGE
        .get_or_init(|| std::sync::RwLock::new(lang))
        .write()
        .unwrap() = lang;
}

fn tr() -> launcher_core::i18n::Text {
    current_lang().text()
}
