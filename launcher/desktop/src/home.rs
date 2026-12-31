use super::{Id, LibraryAction, LibraryView, Session, age, current_lang, label, tr};
use crate::assets::icon;
use gpui::{prelude::*, *};
use launcher_core::{Game, Menu, MenuItem};
use std::time::Duration;

pub(super) struct Spinner;

impl Render for Spinner {
    fn render(&mut self, _: &mut Window, _: &mut Context<Self>) -> impl IntoElement {
        icon("spinner", palette().highlight)
            .size(px(32.))
            .with_animation(
                "launch-spinner",
                Animation::new(Duration::from_millis(900)).repeat(),
                |ring, progress| {
                    ring.with_transformation(Transformation::rotate(percentage(progress)))
                },
            )
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Phase {
    Idle,
    Starting,
    Playing,
    Stopping,
    Error,
}

impl Phase {
    fn from_stage(stage: Option<&str>, stopping: bool) -> Self {
        match stage {
            None => Self::Idle,
            Some(_) if stopping => Self::Stopping,
            Some("error") => Self::Error,
            Some("first_frame") => Self::Playing,
            Some(_) => Self::Starting,
        }
    }

    fn shows_menu(self, menu: &Menu) -> bool {
        matches!(self, Self::Playing | Self::Starting)
            && menu.window != 0
            && menu.items.iter().any(|item| !item.separator)
    }
}

pub(super) fn t(
    zh: &'static str,
    en: &'static str,
    ja: &'static str,
    ko: &'static str,
) -> &'static str {
    current_lang().choose(zh, en, ja, ko)
}

pub(super) struct Palette {
    pub glass: u32,
    pub bg: u32,
    pub panel: u32,
    pub text: u32,
    pub muted: u32,
    pub accent: u32,
    pub line: u32,
    pub hover: u32,
    pub tint: u32,
    pub highlight: u32,
}
thread_local! { static LIGHT: std::cell::Cell<bool> = const { std::cell::Cell::new(false) }; }
pub(super) fn set_appearance(theme: &str, appearance: WindowAppearance) {
    LIGHT.set(
        theme == "light"
            || theme == "system"
                && matches!(
                    appearance,
                    WindowAppearance::Light | WindowAppearance::VibrantLight
                ),
    );
}
pub(super) fn palette() -> Palette {
    if LIGHT.get() {
        Palette {
            glass: 0xf7f9ffca,
            bg: 0xf4f5fb,
            panel: 0xffffff,
            text: 0x1c2039,
            muted: 0x616881,
            accent: 0x5552db,
            line: 0xe1e4f0,
            hover: 0xeff1f8,
            tint: 0xeae8ff,
            highlight: 0x4946c5,
        }
    } else {
        Palette {
            glass: 0x10152caa,
            bg: 0x10111c,
            panel: 0x191b2b,
            text: 0xf5f5ff,
            muted: 0xa4aac3,
            accent: 0x625bdc,
            line: 0x2c3046,
            hover: 0x25293e,
            tint: 0x32305a,
            highlight: 0xbab6ff,
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum Filter {
    All,
    With,
    Without,
}
impl Filter {
    pub fn next(self) -> Self {
        match self {
            Self::All => Self::With,
            Self::With => Self::Without,
            Self::Without => Self::All,
        }
    }
    fn matches(self, yes: bool) -> bool {
        self == Self::All || yes == (self == Self::With)
    }
}

pub(super) fn button(
    id: impl Into<ElementId>,
    label: impl Into<SharedString>,
    selected: bool,
) -> Stateful<Div> {
    let p = palette();
    div()
        .id(id)
        .flex_none()
        .cursor_pointer()
        .rounded_lg()
        .px_3()
        .py_2()
        .text_sm()
        .font_weight(FontWeight::MEDIUM)
        .text_color(rgb(if selected { p.highlight } else { p.text }))
        .bg(rgb(if selected { p.tint } else { p.hover }))
        .hover(|s| s.text_color(rgb(p.highlight)).bg(rgb(p.tint)))
        .child(label.into())
}

impl LibraryView {
    pub(super) fn home(&mut self, window: &mut Window, cx: &mut Context<Self>) -> Div {
        use LibraryAction::{
            About, Add, Configure, FilterCover, FilterExcluded, Home, Manage, Recent, Refresh,
            Scan, Search,
        };
        let p = palette();
        let s = self.store.as_ref().unwrap();
        let lib = s.library();
        let mut games = lib.search(&self.query);
        games.retain(|g| {
            !g.detached
                && (if self.favorites {
                    g.favorite && !g.excluded
                } else if self.recent {
                    g.last_played.is_some() && !g.excluded
                } else {
                    self.exclude_filter.matches(g.excluded)
                })
                && (self.cover_filter == Filter::All
                    || self.cover_filter.matches(s.cover(g.id).is_file()))
        });
        let total = games.len();
        let mut groups: Vec<Vec<&Game>> = vec![
            vec![];
            if self.recent {
                1
            } else {
                lib.folders.len() + 1
            }
        ];
        if self.recent {
            games.sort_by_key(|g| std::cmp::Reverse(g.last_played));
            groups[0] = games;
        } else {
            games.sort_by_cached_key(|g| g.display_title().to_lowercase());
            for g in games {
                let index = lib
                    .folders
                    .iter()
                    .enumerate()
                    .filter(|(_, f)| g.path.starts_with(f))
                    .max_by_key(|(_, f)| f.components().count())
                    .map_or(lib.folders.len(), |(i, _)| i);
                groups[index].push(g);
            }
        }
        let selected = groups
            .iter()
            .flatten()
            .copied()
            .find(|g| Some(g.id) == self.selected)
            .or_else(|| groups.iter().flatten().next().copied());
        let mut cover_only = false;
        let wallpaper = selected
            .and_then(|game| {
                let background = s.background(game.id);
                if background.is_file() {
                    return Some(Resource::from(background));
                }
                let cover = s.cover(game.id);
                cover_only = cover.is_file();
                cover_only.then(|| Resource::from(cover))
            })
            .unwrap_or_else(|| Resource::Embedded("art/coast.jpg".into()));
        let art = window
            .use_asset::<ImgResourceLoader>(&wallpaper, cx)
            .and_then(Result::ok);
        self.glass.prepare(art.clone(), window, cx);
        let action = |id: &'static str, label: &'static str, selected: bool, op: LibraryAction| {
            button(id, label, selected).on_click(cx.listener(move |v, _, _, cx| v.action(op, cx)))
        };
        let all = t("游戏库", "Library", "ライブラリ", "라이브러리");
        let settings = t("设置", "Settings", "設定", "설정");
        let nav = |key: &'static str, title: &'static str, active: bool, op: LibraryAction| {
            let color = if active { p.highlight } else { p.muted };
            div()
                .id(key)
                .cursor_pointer()
                .flex()
                .items_center()
                .gap_2()
                .px_3()
                .h(px(40.))
                .rounded_lg()
                .font_weight(FontWeight::MEDIUM)
                .text_color(rgb(color))
                .when(active, |d| d.bg(rgb(p.tint)))
                .hover(|s| s.bg(rgb(p.hover)).text_color(rgb(p.highlight)))
                .child(icon(key, color).size(px(18.)))
                .child(title)
                .on_click(cx.listener(move |v, _, _, cx| v.action(op, cx)))
        };

        let top = div()
            .bg(rgb(p.panel))
            .flex()
            .flex_none()
            .items_center()
            .gap_1()
            .h(px(68.))
            .px_5()
            .border_b_1()
            .border_color(rgb(p.line))
            .child(
                img("art/krkr.png")
                    .w(px(90.))
                    .h(px(56.))
                    .object_fit(ObjectFit::Contain),
            )
            .child(div().mx_3().w(px(1.)).h(px(24.)).bg(rgb(p.line)))
            .child(nav("library", all, !self.favorites && !self.recent, Home))
            .child(nav(
                "heart",
                t("收藏", "Favorites", "お気に入り", "즐겨찾기"),
                self.favorites,
                LibraryAction::Filter,
            ))
            .child(nav(
                "recent",
                t("最近游玩", "Recent", "最近プレイ", "최근 플레이"),
                self.recent,
                Recent,
            ))
            .child(div().flex_1())
            .child(nav(
                "manage",
                t("管理", "Manage", "管理", "관리"),
                false,
                Manage,
            ))
            .child(nav("settings", settings, false, Configure(None)))
            .child(nav(
                "about",
                t("关于", "About", "情報", "정보"),
                false,
                About,
            ));

        let mut list = div().id("games").flex_1().min_h_0().overflow_y_scroll();
        for (i, group) in groups.into_iter().enumerate() {
            if !self.recent {
                let folder = lib.folders.get(i);
                if group.is_empty() && (folder.is_none() || self.favorites || self.searching) {
                    continue;
                }
                let name = folder
                    .map(|f| {
                        f.file_name()
                            .unwrap_or(f.as_os_str())
                            .to_string_lossy()
                            .into_owned()
                    })
                    .unwrap_or_else(|| tr().other_games.into());
                let closed = self.collapsed.contains(&i);
                list = list.child(
                    div()
                        .flex()
                        .items_center()
                        .text_xs()
                        .text_color(rgb(p.muted))
                        .child(
                            div()
                                .id(("folder", i))
                                .flex_1()
                                .truncate()
                                .cursor_pointer()
                                .px_2()
                                .py_3()
                                .flex()
                                .items_center()
                                .gap_2()
                                .child(
                                    icon(if closed { "right" } else { "down" }, p.muted)
                                        .size(px(14.)),
                                )
                                .child(div().min_w_0().truncate().child(name))
                                .child(group.len().to_string())
                                .on_click(cx.listener(move |v, _, _, cx| {
                                    if !v.collapsed.remove(&i) {
                                        v.collapsed.insert(i);
                                    }
                                    cx.notify();
                                })),
                        )
                        .when(folder.is_some(), |d| {
                            d.child(
                                div()
                                    .id(("refresh", i))
                                    .px_2()
                                    .py_1()
                                    .cursor_pointer()
                                    .rounded_md()
                                    .hover(|s| s.bg(rgb(p.hover)))
                                    .child(icon("refresh", p.muted).size(px(15.)))
                                    .on_click(
                                        cx.listener(move |v, _, _, cx| v.action(Refresh(i), cx)),
                                    ),
                            )
                        }),
                );
                if closed {
                    continue;
                }
            }
            for g in group {
                let id = g.id;
                let active = selected.is_some_and(|s| s.id == id);
                let cover = s.cover(id);
                let tile = div()
                    .w(px(40.))
                    .h(px(50.))
                    .rounded_md()
                    .overflow_hidden()
                    .flex_none()
                    .flex()
                    .items_center()
                    .justify_center();
                let tile = if cover.is_file() {
                    tile.child(
                        img(cover)
                            .size_full()
                            .rounded_md()
                            .object_fit(ObjectFit::Cover),
                    )
                } else {
                    let colors = [
                        (0x7675e5, 0x424581),
                        (0xc46998, 0x7a376c),
                        (0x4e9ec0, 0x2a4677),
                        (0x629f99, 0x264c59),
                    ];
                    let (from, to) = colors[id.as_bytes()[0] as usize % colors.len()];
                    tile.bg(linear_gradient(
                        140.,
                        linear_color_stop(rgb(from), 0.),
                        linear_color_stop(rgb(to), 1.),
                    ))
                    .text_color(rgb(0xffffff))
                    .text_lg()
                    .font_weight(FontWeight::SEMIBOLD)
                    .child(g.display_title().chars().next().unwrap_or('K').to_string())
                };
                list = list.child(
                    div()
                        .id(SharedString::from(id.to_string()))
                        .cursor_pointer()
                        .flex()
                        .items_center()
                        .gap_3()
                        .p_2()
                        .mb_1()
                        .rounded_lg()
                        .when(active, |d| d.bg(rgb(p.tint)).text_color(rgb(p.highlight)))
                        .when(!active, |d| d.hover(|d| d.bg(rgb(p.hover))))
                        .child(tile)
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .child(
                                    div()
                                        .truncate()
                                        .font_weight(FontWeight::SEMIBOLD)
                                        .mb_1()
                                        .child(g.display_title()),
                                )
                                .child(div().text_xs().text_color(rgb(p.muted)).child(
                                    if g.excluded {
                                        t("已排除", "Excluded", "除外済み", "제외됨").to_owned()
                                    } else if g.missing {
                                        tr().status_missing.into()
                                    } else if g.last_played.is_some() {
                                        age(g.last_played)
                                    } else {
                                        tr().status_unrun.into()
                                    },
                                )),
                        )
                        .when(g.favorite, |d| {
                            d.child(div().text_color(rgb(0xd39a34)).child("★"))
                        })
                        .when(self.sessions.contains_key(&id), |d| {
                            d.child(div().size(px(8.)).rounded_full().bg(rgb(0x4abc9c)))
                        })
                        .on_click(cx.listener(move |v, _, _, cx| {
                            v.selected = Some(id);
                            v.menu_path.clear();
                            cx.notify();
                        })),
                );
            }
        }
        let cover = match self.cover_filter {
            Filter::All => t("全部封面", "Any cover", "すべての表紙", "모든 표지"),
            Filter::With => t("有封面", "With cover", "表紙あり", "표지 있음"),
            Filter::Without => t("无封面", "No cover", "表紙なし", "표지 없음"),
        };
        let excluded = match self.exclude_filter {
            Filter::All => t("全部", "All", "すべて", "전체"),
            Filter::With => t("已排除", "Excluded", "除外済み", "제외됨"),
            Filter::Without => t("未排除", "Included", "除外なし", "포함됨"),
        };
        let side = div()
            .bg(rgb(p.panel))
            .border_r_1()
            .border_color(rgb(p.line))
            .w(px(304.))
            .flex_none()
            .h_full()
            .flex()
            .flex_col()
            .gap_2()
            .p_4()
            .child(
                div()
                    .flex()
                    .gap_2()
                    .px_1()
                    .py_1()
                    .items_center()
                    .child(div().font_weight(FontWeight::SEMIBOLD).text_lg().child(all))
                    .child(
                        div()
                            .rounded_md()
                            .px_2()
                            .py(px(2.))
                            .text_xs()
                            .text_color(rgb(p.highlight))
                            .bg(rgb(p.tint))
                            .child(total.to_string()),
                    ),
            )
            .child(
                div()
                    .id("search")
                    .flex()
                    .items_center()
                    .gap_2()
                    .rounded_lg()
                    .px_3()
                    .h(px(38.))
                    .flex_none()
                    .cursor_pointer()
                    .bg(rgb(p.bg))
                    .border_1()
                    .border_color(rgb(if self.searching { p.highlight } else { p.line }))
                    .text_color(rgb(if self.searching { p.text } else { p.muted }))
                    .child(icon("search", p.muted))
                    .child(div().flex_1().truncate().child(if self.searching {
                        format!("{}▏", self.query)
                    } else {
                        tr().search.into()
                    }))
                    .when(self.searching, |d| d.child(icon("close", p.muted)))
                    .on_click(cx.listener(|v, _, _, cx| v.action(Search, cx))),
            )
            .child(
                div()
                    .flex()
                    .gap_2()
                    .flex_wrap()
                    .child(action(
                        "covers",
                        cover,
                        self.cover_filter != Filter::All,
                        FilterCover,
                    ))
                    .when(!self.recent && !self.favorites, |d| {
                        d.child(action(
                            "exclude",
                            excluded,
                            self.exclude_filter != Filter::Without,
                            FilterExcluded,
                        ))
                    }),
            )
            .child(list)
            .child(
                div()
                    .flex()
                    .flex_wrap()
                    .gap_2()
                    .pt_3()
                    .border_t_1()
                    .border_color(rgb(p.line))
                    .child(action("add-folder", tr().add_folder, true, Scan))
                    .child(action("add-archive", tr().add_xp3, false, Add)),
            );
        let session = selected.and_then(|g| self.sessions.get(&g.id));
        let stage = session.map(Session::stage);
        let phase = Phase::from_stage(stage.as_deref(), session.is_some_and(Session::stopping));
        // A modal window can publish real commands before the main window's first frame.
        let menu = session
            .map(Session::menu)
            .filter(|menu| phase.shows_menu(menu));
        // A search or filter can change the visible game without a selection
        // event. Menu IDs are local to an engine process.
        let scope = selected
            .zip(menu.as_ref())
            .map(|(g, m)| (g.id, m.session, m.window));
        if self.menu_scope != scope {
            self.menu_scope = scope;
            self.menu_path.clear();
        }
        if let Some(menu) = menu.as_ref() {
            let depth = menu_level(menu, &self.menu_path).1.len();
            self.menu_path.truncate(depth);
        }
        let empty = lib.games.iter().all(|game| game.detached);
        let content = div()
            .flex_1()
            .min_w_0()
            .flex()
            .flex_col()
            .gap_3()
            .mx_5()
            .my_4();
        let content = if let Some(g) = selected {
            let show_log = self.logs.get(&g.id).is_some_and(|log| {
                log.visible(
                    matches!(phase, Phase::Starting | Phase::Error),
                    menu.is_some(),
                )
            });
            content
                .child(self.launch_card(
                    g,
                    phase,
                    stage.as_deref(),
                    show_log,
                    if cover_only { art.clone() } else { None },
                    cx,
                ))
                .when(show_log, |d| d.child(self.log_panel(g, cx)))
                .when_some(menu.filter(|_| !show_log), |d, snapshot| {
                    d.child(self.menu_panel(g.id, snapshot, cx))
                })
        } else if empty {
            content.justify_end().items_start().child(
                self.glass
                    .panel()
                    .max_w_full()
                    .flex()
                    .flex_col()
                    .p_8()
                    .gap_3()
                    .child(div().font_weight(FontWeight::BOLD).text_3xl().child(t(
                        "添加第一款游戏",
                        "Add your first game",
                        "最初のゲームを追加",
                        "첫 게임 추가",
                    )))
                    .child(div().text_color(rgb(p.text)).child(tr().empty_library))
                    .child(
                        div()
                            .flex()
                            .gap_3()
                            .mt_3()
                            .child(
                                div()
                                    .id("empty-folder")
                                    .flex()
                                    .items_center()
                                    .gap_2()
                                    .px_5()
                                    .py_3()
                                    .cursor_pointer()
                                    .rounded_lg()
                                    .bg(rgb(0xffffff))
                                    .text_color(rgb(0x292966))
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .hover(|s| s.bg(rgb(0xe4e2ff)))
                                    .child(icon("folder", 0x292966).size(px(20.)))
                                    .child(tr().scan_folder)
                                    .on_click(cx.listener(|v, _, _, cx| v.action(Scan, cx))),
                            )
                            .child(
                                div()
                                    .id("empty-archive")
                                    .flex()
                                    .items_center()
                                    .gap_2()
                                    .px_5()
                                    .py_3()
                                    .cursor_pointer()
                                    .rounded_lg()
                                    .bg(rgba(0x151736bb))
                                    .text_color(rgb(0xffffff))
                                    .border_1()
                                    .border_color(rgba(0xffffff66))
                                    .hover(|s| s.bg(rgb(0x30366a)))
                                    .child(icon("archive", 0xffffff))
                                    .child(tr().add_xp3)
                                    .on_click(cx.listener(|v, _, _, cx| v.action(Add, cx))),
                            ),
                    ),
            )
        } else {
            content
                .child(self.glass.panel().absolute().inset_0())
                .relative()
                .items_center()
                .justify_center()
                .gap_4()
                .text_color(rgb(p.muted))
                .child(
                    icon(
                        if self.favorites {
                            "heart"
                        } else if self.recent {
                            "recent"
                        } else {
                            "search"
                        },
                        p.muted,
                    )
                    .size(px(32.)),
                )
                .child(t(
                    "没有符合条件的游戏",
                    "No matching games",
                    "該当するゲームはありません",
                    "조건에 맞는 게임이 없습니다",
                ))
                .child(action(
                    "reset",
                    t(
                        "查看全部游戏",
                        "View all games",
                        "すべて表示",
                        "전체 게임 보기",
                    ),
                    true,
                    LibraryAction::ResetFilters,
                ))
        };
        // Clip the wallpaper and all glass panels to the same content area.
        let right = div()
            .relative()
            .flex()
            .flex_1()
            .min_w_0()
            .h_full()
            .overflow_hidden()
            .bg(rgb(0x171b39))
            .when_some(
                if cover_only {
                    self.glass.blurred()
                } else {
                    art
                },
                |d, image| {
                    d.child(
                        img(image)
                            .absolute()
                            .size_full()
                            .object_fit(ObjectFit::Cover),
                    )
                },
            )
            .child(content);
        div()
            .flex()
            .flex_col()
            .size_full()
            .text_sm()
            .bg(rgb(p.panel))
            .text_color(rgb(p.text))
            .child(top)
            .child(div().flex().flex_1().min_h_0().child(side).child(right))
            .child(
                div()
                    .flex_none()
                    .bg(rgb(p.panel))
                    .border_t_1()
                    .border_color(rgb(p.line))
                    .flex()
                    .items_center()
                    .gap_2()
                    .px_5()
                    .py_2()
                    .text_xs()
                    .text_color(rgb(p.muted))
                    .when(self.message.is_empty(), |d| {
                        d.child(icon("shield", p.muted).size(px(14.)))
                    })
                    .child(div().flex_1().truncate().child(if self.message.is_empty() {
                        tr().warn_trust.to_owned()
                    } else {
                        self.message.clone()
                    }))
                    .when(self.artwork_busy, |bar| {
                        bar.child(tr().scanning_artwork).child(
                            button("cancel-artwork", tr().btn_cancel, false).on_click(
                                cx.listener(|v, _, _, cx| v.action(LibraryAction::Cancel, cx)),
                            ),
                        )
                    })
                    .child(format!("KrKr2  {}", crate::about::PRODUCT_VERSION)),
            )
    }

    fn launch_card(
        &self,
        g: &Game,
        phase: Phase,
        stage: Option<&str>,
        show_log: bool,
        cover: Option<std::sync::Arc<RenderImage>>,
        cx: &mut Context<Self>,
    ) -> Div {
        use LibraryAction::*;
        let id = g.id;
        let s = self.store.as_ref().unwrap();
        let hero = div()
            .relative()
            .flex_1()
            .min_h_0()
            .text_color(rgb(0xffffff));
        let (slots, active) = s.background_slots(id);
        let mut dots = div().flex().items_center().gap_1();
        if slots.len() > 1 {
            for i in slots {
                dots = dots.child(
                    div()
                        .id(("art", i))
                        .cursor_pointer()
                        .py_3()
                        .px_1()
                        .child(
                            div()
                                .rounded_full()
                                .bg(rgb(if active == Some(i) {
                                    palette().highlight
                                } else {
                                    palette().muted
                                }))
                                .h(px(6.))
                                .w(px(if active == Some(i) { 22. } else { 7. })),
                        )
                        .on_click(
                            cx.listener(move |v, _, _, cx| v.action(SelectBackground(id, i), cx)),
                        ),
                );
            }
        }
        let act = |key: &'static str, name: &'static str, op: LibraryAction| {
            div()
                .id((ElementId::from("hero"), key))
                .flex()
                .items_center()
                .gap_2()
                .rounded_lg()
                .py_2()
                .px_3()
                .bg(rgba(0x11152bc9))
                .border_1()
                .border_color(rgba(0xffffff24))
                .cursor_pointer()
                .hover(|s| s.bg(rgb(0x323559)))
                .child(icon(
                    key,
                    if key == "heart" && g.favorite {
                        0xff8eaf
                    } else {
                        0xffffff
                    },
                ))
                .child(name)
                .on_click(cx.listener(move |v, _, _, cx| v.action(op, cx)))
        };
        let run = match phase {
            Phase::Stopping => tr().stopping,
            Phase::Idle if g.last_played.is_some() => {
                t("▶  继续游戏", "▶  Continue", "▶  続ける", "▶  계속하기")
            }
            Phase::Idle => tr().start_game,
            _ => tr().stop_game,
        };
        let status = match phase {
            Phase::Starting => t("正在启动", "Starting", "起動中", "시작 중"),
            Phase::Playing => t("运行中", "Running", "プレイ中", "실행 중"),
            Phase::Stopping => tr().stopping,
            Phase::Error => tr().label_error,
            Phase::Idle => label(g.last_status.as_deref().unwrap_or(tr().status_unrun)),
        };
        let stats = format_i18n!(
            tr().details_template,
            age(g.last_played),
            g.play_count,
            g.play_time_seconds / 60,
            status
        );
        let launching = phase == Phase::Starting;
        hero.child(
            div()
                .absolute()
                .inset_0()
                .flex()
                .flex_col()
                .justify_between()
                .gap_2()
                .child(
                    div()
                        .flex()
                        .items_center()
                        .gap_2()
                        .flex_wrap()
                        .child(act(
                            "heart",
                            if g.favorite {
                                tr().btn_unfavorite
                            } else {
                                tr().btn_favorite
                            },
                            Favorite(id),
                        ))
                        .child(act(
                            "hide",
                            if g.excluded {
                                t("恢复", "Restore", "復元", "복원")
                            } else {
                                t("排除", "Exclude", "除外", "제외")
                            },
                            Exclude(id),
                        ))
                        .child(div().flex_1())
                        .when(self.logs.contains_key(&id), |d| {
                            d.child(act(
                                "logs",
                                t("日志", "Logs", "ログ", "로그"),
                                ShowLog(id, !show_log),
                            ))
                        })
                        .child(act(
                            "settings",
                            t("游戏设置", "Game settings", "ゲーム設定", "게임 설정"),
                            Configure(Some(id)),
                        )),
                )
                .when(!launching, |d| {
                    d.when_some(cover, |d, image| {
                        d.child(
                            div().relative().flex_1().min_h_0().child(
                                img(image)
                                    .absolute()
                                    .size_full()
                                    .object_fit(ObjectFit::Contain),
                            ),
                        )
                    })
                })
                .when(launching, |d| {
                    d.child(
                        self.glass
                            .panel()
                            .flex()
                            .flex_col()
                            .gap_1()
                            .px_6()
                            .py_3()
                            .mx_auto()
                            .text_color(rgb(palette().text))
                            .items_center()
                            .child(self.spinner.clone())
                            .child(div().text_lg().font_weight(FontWeight::SEMIBOLD).child(t(
                                "正在启动游戏…",
                                "Starting game…",
                                "ゲームを起動中…",
                                "게임 시작 중…",
                            )))
                            .when_some(
                                stage.filter(|code| {
                                    matches!(*code, "storage_ready" | "script_started")
                                }),
                                |d, code| {
                                    d.child(
                                        div()
                                            .text_color(rgb(palette().muted))
                                            .text_sm()
                                            .child(label(code).to_owned()),
                                    )
                                },
                            ),
                    )
                })
                .child(
                    self.glass
                        .panel()
                        .flex()
                        .items_center()
                        .text_color(rgb(palette().text))
                        .gap_4()
                        .px_5()
                        .py_4()
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .when(!launching, |d| d.child(dots))
                                .child(
                                    div()
                                        .text_2xl()
                                        .font_weight(FontWeight::BOLD)
                                        .truncate()
                                        .child(g.display_title()),
                                )
                                .child(
                                    div()
                                        .truncate()
                                        .text_sm()
                                        .mt_2()
                                        .text_color(rgb(palette().muted))
                                        .child(stats),
                                ),
                        )
                        .child(
                            div()
                                .id("launch")
                                .flex_none()
                                .rounded_lg()
                                .py_3()
                                .px_6()
                                .font_weight(FontWeight::SEMIBOLD)
                                .bg(rgb(if phase == Phase::Idle {
                                    0xffffff
                                } else {
                                    0xffd8e2
                                }))
                                .text_color(rgb(if phase == Phase::Idle {
                                    0x333177
                                } else {
                                    0x84213e
                                }))
                                .when(phase == Phase::Stopping, |d| d.opacity(0.7))
                                .when(phase != Phase::Stopping, |d| {
                                    d.cursor_pointer().hover(|s| s.opacity(0.88)).on_click(
                                        cx.listener(move |v, _, _, cx| v.action(Play(id), cx)),
                                    )
                                })
                                .child(run),
                        ),
                ),
        )
    }

    fn menu_panel(&self, id: Id, menu: std::sync::Arc<Menu>, cx: &mut Context<Self>) -> Div {
        let p = palette();
        let (items, crumbs) = menu_level(&menu, &self.menu_path);
        let mut rows = div().id("commands").flex_1().min_h_0().overflow_y_scroll();
        for item in items {
            if item.separator {
                rows = rows.child(div().h(px(1.)).my_1().bg(rgb(p.line)));
                continue;
            }
            let key = item.id;
            let leaf = item.children.is_empty();
            let snapshot = menu.clone();
            let depth = crumbs.len();
            let mark = match (item.radio, item.checked) {
                (true, true) => "●",
                (true, false) => "○",
                (_, true) => "✓",
                _ => "",
            };
            rows = rows.child(
                div()
                    .id(("menu", key))
                    .flex()
                    .items_center()
                    .gap_3()
                    .rounded_md()
                    .py_2()
                    .px_3()
                    .child(div().w(px(16.)).child(mark))
                    .child(div().flex_1().truncate().child(item.caption.clone()))
                    .child(
                        div()
                            .text_xs()
                            .text_color(rgb(p.muted))
                            .child(item.shortcut.clone()),
                    )
                    .when(!leaf, |d| d.child("›"))
                    .when(!item.enabled, |d| d.opacity(0.42))
                    .when(item.enabled, |d| {
                        d.cursor_pointer()
                            .hover(|s| s.bg(rgb(p.hover)))
                            .on_click(cx.listener(move |v, _, _, cx| {
                                if leaf {
                                    if let Some(s) = v.sessions.get(&id) {
                                        v.message = s
                                            .click(&snapshot, key)
                                            .err()
                                            .map(|e| e.to_string())
                                            .unwrap_or_default();
                                    }
                                } else {
                                    v.menu_path.truncate(depth);
                                    v.menu_path.push(key);
                                }
                                cx.notify();
                            }))
                    }),
            );
        }

        let depth = crumbs.len();
        self.glass
            .panel()
            .h(px(76. + 40. * items.len() as f32))
            .max_h(relative(0.38))
            .flex_none()
            .flex()
            .flex_col()
            .p_3()
            .gap_2()
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_3()
                    .when(depth > 0, |d| {
                        d.child(button("up", tr().back, false).on_click(cx.listener(
                            move |v, _, _, cx| {
                                v.menu_path.truncate(depth - 1);
                                cx.notify();
                            },
                        )))
                    })
                    .child(icon("menu", p.highlight))
                    .child(div().font_weight(FontWeight::SEMIBOLD).child(t(
                        "游戏菜单",
                        "Game menu",
                        "ゲームメニュー",
                        "게임 메뉴",
                    )))
                    .child(
                        div()
                            .text_color(rgb(p.muted))
                            .truncate()
                            .child(crumbs.join("   /   ")),
                    ),
            )
            .child(rows)
    }
}

fn menu_level<'a>(menu: &'a Menu, path: &[u64]) -> (&'a [MenuItem], Vec<&'a str>) {
    let mut items = &menu.items;
    let mut names = vec![];
    for id in path {
        let Some(branch) = items
            .iter()
            .find(|i| i.id == *id && i.enabled && !i.children.is_empty())
        else {
            break;
        };
        items = &branch.children;
        names.push(branch.caption.as_str());
    }
    (items, names)
}

#[cfg(test)]
mod tests {
    use super::{Menu, MenuItem, Phase, menu_level};

    #[test]
    fn loading_ends_on_frame_error_or_stop() {
        assert_eq!(Phase::from_stage(None, false), Phase::Idle);
        for stage in ["", "started", "storage_ready", "script_started"] {
            assert_eq!(Phase::from_stage(Some(stage), false), Phase::Starting);
        }
        assert_eq!(
            Phase::from_stage(Some("first_frame"), false),
            Phase::Playing
        );
        assert_eq!(Phase::from_stage(Some("error"), false), Phase::Error);
        assert_eq!(Phase::from_stage(Some("started"), true), Phase::Stopping);
    }

    #[test]
    fn only_live_windows_with_commands_show_a_menu() {
        let mut menu = Menu::default();
        assert!(!Phase::Starting.shows_menu(&menu));
        menu.window = 1;
        assert!(!Phase::Playing.shows_menu(&menu));
        menu.items.push(MenuItem {
            id: 1,
            caption: "-".into(),
            shortcut: String::new(),
            enabled: false,
            checked: false,
            radio: false,
            separator: true,
            children: vec![],
        });
        assert!(!Phase::Playing.shows_menu(&menu));
        menu.items[0].separator = false;
        menu.items[0].caption = "Return".into();
        assert!(Phase::Starting.shows_menu(&menu));
        assert!(Phase::Playing.shows_menu(&menu));
        for phase in [Phase::Idle, Phase::Stopping, Phase::Error] {
            assert!(!phase.shows_menu(&menu));
        }
        menu.window = 0;
        assert!(!Phase::Playing.shows_menu(&menu));
    }

    #[test]
    fn menu_path_survives_reorder_and_stops_at_inactive_branches() {
        let item = |id, title: &str, children| MenuItem {
            id,
            caption: title.into(),
            shortcut: String::new(),
            enabled: true,
            checked: false,
            radio: false,
            separator: false,
            children,
        };
        let leaf = item(4, "Leaf", vec![]);
        let branch = item(3, "Branch", vec![leaf]);
        let mut menu = Menu {
            items: vec![item(1, "Root", vec![branch]), item(2, "Other", vec![])],
            ..Default::default()
        };
        menu.items.reverse();
        let (items, names) = menu_level(&menu, &[1, 3]);
        assert_eq!(names, ["Root", "Branch"]);
        assert_eq!(items[0].id, 4);
        menu.items[1].children[0].enabled = false;
        assert_eq!(menu_level(&menu, &[1, 3]).1, ["Root"]);
        menu.items.pop();
        assert!(menu_level(&menu, &[1, 3]).1.is_empty());
    }
}
