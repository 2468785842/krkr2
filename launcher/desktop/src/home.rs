use super::{Id, LibraryAction, LibraryView, Session, age, current_lang, label, tr};
use gpui::{prelude::*, *};
use launcher_core::{Game, Menu, MenuItem};

pub(super) fn t(
    zh: &'static str,
    en: &'static str,
    ja: &'static str,
    ko: &'static str,
) -> &'static str {
    current_lang().choose(zh, en, ja, ko)
}

pub(super) struct Palette {
    pub bg: u32,
    pub panel: u32,
    pub text: u32,
    pub muted: u32,
    pub accent: u32,
    pub line: u32,
    pub hover: u32,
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
            bg: 0xf3f5f8,
            panel: 0xffffff,
            text: 0x162139,
            muted: 0x54647b,
            accent: 0x126659,
            line: 0xd6dfe7,
            hover: 0xe4f0ee,
        }
    } else {
        Palette {
            bg: 0x10151e,
            panel: 0x19222f,
            text: 0xf3f6fb,
            muted: 0xa1b1c5,
            accent: 0x147664,
            line: 0x324153,
            hover: 0x263749,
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
        .rounded_md()
        .px_3()
        .py_2()
        .text_sm()
        .text_color(rgb(if selected { 0xffffff } else { p.text }))
        .bg(rgb(if selected { p.accent } else { p.hover }))
        .hover(|s| s.opacity(0.8))
        .child(label.into())
}

impl LibraryView {
    pub(super) fn home(&mut self, cx: &mut Context<Self>) -> Div {
        use LibraryAction::{
            About, Add, Configure, FilterCover, FilterExcluded, Home, Manage, Recent, Rescan, Scan,
            Search,
        };
        let p = palette();
        let s = self.store.as_ref().unwrap();
        let lib = s.library();
        let action = |id: &'static str, label: &'static str, selected: bool, op: LibraryAction| {
            button(id, label, selected).on_click(cx.listener(move |v, _, _, cx| v.action(op, cx)))
        };
        let all = t("游戏库", "Library", "ライブラリ", "라이브러리");
        let settings = t("设置", "Settings", "設定", "설정");
        let top = div()
            .flex()
            .flex_none()
            .gap_2()
            .items_center()
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_3()
                    .mr_5()
                    .child(
                        div()
                            .rounded_lg()
                            .bg(rgb(p.accent))
                            .text_color(rgb(0xffffff))
                            .px_2()
                            .py_1()
                            .font_weight(FontWeight::BOLD)
                            .text_lg()
                            .child("K²"),
                    )
                    .child(div().font_weight(FontWeight::BOLD).text_xl().child("KrKr2")),
            )
            .child(action(
                "library",
                all,
                !self.favorites && !self.recent,
                Home,
            ))
            .child(action(
                "favorites",
                t("收藏", "Favorites", "お気に入り", "즐겨찾기"),
                self.favorites,
                LibraryAction::Filter,
            ))
            .child(action(
                "recent",
                t("最近游玩", "Recent", "最近プレイ", "최근 플레이"),
                self.recent,
                Recent,
            ))
            .child(div().flex_1())
            .child(action(
                "manage",
                t("管理", "Manage", "管理", "관리"),
                false,
                Manage,
            ))
            .child(action("settings", settings, false, Configure(None)))
            .child(action("about", tr().about_button, false, About));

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
                                .child(format!(
                                    "{}  {}   {}",
                                    if closed { "▸" } else { "▾" },
                                    name,
                                    group.len()
                                ))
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
                                    .text_lg()
                                    .child("↻")
                                    .on_click(
                                        cx.listener(move |v, _, _, cx| v.action(Rescan(i), cx)),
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
                    .w(px(36.))
                    .h(px(44.))
                    .rounded_md()
                    .overflow_hidden()
                    .flex_none()
                    .flex()
                    .items_center()
                    .justify_center()
                    .bg(rgb(p.bg));
                let tile = if cover.is_file() {
                    tile.child(img(cover).size_full().object_fit(ObjectFit::Cover))
                } else {
                    tile.text_color(rgb(p.muted))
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
                        .when(active, |d| d.bg(rgb(p.hover)))
                        .hover(|d| d.bg(rgb(p.hover)))
                        .child(tile)
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .child(div().truncate().child(g.display_title()))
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
            .w(px(300.))
            .flex_none()
            .h_full()
            .flex()
            .flex_col()
            .gap_2()
            .bg(rgb(p.panel))
            .p_3()
            .rounded_xl()
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_2()
                    .child(
                        div()
                            .flex_1()
                            .font_weight(FontWeight::SEMIBOLD)
                            .child(format!("{all}  {total}")),
                    )
                    .child(action(
                        "search",
                        if self.searching {
                            tr().clear_search
                        } else {
                            tr().search
                        },
                        self.searching,
                        Search,
                    )),
            )
            .when(self.searching, |d| {
                d.child(
                    div()
                        .truncate()
                        .p_2()
                        .child(format_i18n!(tr().search_prefix, self.query)),
                )
            })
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
                    .child(action("add-folder", tr().add_folder, false, Scan))
                    .child(action("add-archive", tr().add_xp3, false, Add)),
            );
        let menu = selected.and_then(|g| self.sessions.get(&g.id).map(Session::menu));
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
        let content = div().flex_1().min_w_0().h_full().flex().flex_col().gap_3();
        let content = if let Some(g) = selected {
            content
                .child(self.launch_card(g, cx))
                .when_some(menu, |d, snapshot| {
                    d.child(self.menu_panel(g.id, snapshot, cx))
                })
        } else {
            content
                .bg(rgb(p.panel))
                .rounded_xl()
                .items_center()
                .justify_center()
                .gap_4()
                .child(
                    div()
                        .text_3xl()
                        .font_weight(FontWeight::BOLD)
                        .text_color(rgb(p.muted))
                        .child(if self.favorites { "☆" } else { "KrKr2" }),
                )
                .child(if lib.games.is_empty() {
                    tr().empty_library
                } else {
                    t(
                        "没有符合条件的游戏",
                        "No matching games",
                        "該当するゲームはありません",
                        "조건에 맞는 게임이 없습니다",
                    )
                })
                .when(lib.games.is_empty(), |d| {
                    d.child(action("empty-scan", tr().add_folder, true, Scan))
                })
        };
        div()
            .flex()
            .flex_col()
            .size_full()
            .text_sm()
            .p_5()
            .gap_4()
            .bg(rgb(p.bg))
            .text_color(rgb(p.text))
            .child(top)
            .child(
                div()
                    .flex()
                    .flex_1()
                    .min_h_0()
                    .gap_4()
                    .child(side)
                    .child(content),
            )
            .child(
                div()
                    .flex()
                    .items_center()
                    .gap_3()
                    .text_xs()
                    .text_color(rgb(p.muted))
                    .child(div().flex_1().truncate().child(if self.message.is_empty() {
                        tr().warn_trust.to_owned()
                    } else {
                        self.message.clone()
                    }))
                    .child(format!("KrKr2  {}", crate::about::PRODUCT_VERSION)),
            )
    }

    fn launch_card(&self, g: &Game, cx: &mut Context<Self>) -> Div {
        use LibraryAction::*;
        let id = g.id;
        let s = self.store.as_ref().unwrap();
        let running = self.sessions.get(&id);
        let bg = s.background(id);
        let wide = bg.is_file();
        let path = if wide { bg } else { s.cover(id) };
        let mut hero = div()
            .relative()
            .flex_1()
            .min_h_0()
            .rounded_xl()
            .overflow_hidden()
            .text_color(rgb(0xffffff))
            .bg(linear_gradient(
                135.,
                linear_color_stop(rgb(0x367673), 0.),
                linear_color_stop(rgb(0x1d2946), 1.),
            ));
        if path.is_file() {
            hero = hero.child(img(path).absolute().size_full().object_fit(if wide {
                ObjectFit::Cover
            } else {
                ObjectFit::Contain
            }));
        }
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
                                .bg(rgba(if active == Some(i) {
                                    0xffffffff
                                } else {
                                    0xffffff80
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
                .id(key)
                .rounded_md()
                .py_2()
                .px_3()
                .bg(rgba(0x101925d9))
                .cursor_pointer()
                .hover(|s| s.bg(rgba(0x253853ff)))
                .child(name)
                .on_click(cx.listener(move |v, _, _, cx| v.action(op, cx)))
        };
        let run = if running.is_some_and(Session::stopping) {
            tr().stopping
        } else if running.is_some() {
            tr().stop_game
        } else if g.last_played.is_some() {
            t("▶  继续游戏", "▶  Continue", "▶  続ける", "▶  계속하기")
        } else {
            tr().start_game
        };
        let stats = format_i18n!(
            tr().details_template,
            age(g.last_played),
            g.play_count,
            g.play_time_seconds / 60,
            if let Some(session) = running {
                label(&session.stage()).to_owned()
            } else {
                label(g.last_status.as_deref().unwrap_or(tr().status_unrun)).to_owned()
            }
        );
        hero.child(
            div()
                .absolute()
                .inset_0()
                .flex()
                .flex_col()
                .justify_between()
                .p_6()
                .bg(linear_gradient(
                    180.,
                    linear_color_stop(rgba(0x08122014), 0.2),
                    linear_color_stop(rgba(0x081220f7), 1.),
                ))
                .child(
                    div()
                        .flex()
                        .items_center()
                        .gap_2()
                        .flex_wrap()
                        .child(act(
                            "favorite",
                            if g.favorite {
                                tr().btn_unfavorite
                            } else {
                                tr().btn_favorite
                            },
                            Favorite(id),
                        ))
                        .child(act(
                            "exclude-item",
                            if g.excluded {
                                t("恢复", "Restore", "復元", "복원")
                            } else {
                                t("排除", "Exclude", "除外", "제외")
                            },
                            Exclude(id),
                        ))
                        .child(div().flex_1())
                        .child(act(
                            "game-settings",
                            t("游戏设置", "Game settings", "ゲーム設定", "게임 설정"),
                            Configure(Some(id)),
                        )),
                )
                .child(
                    div()
                        .flex()
                        .items_end()
                        .gap_3()
                        .child(
                            div()
                                .flex_1()
                                .min_w_0()
                                .child(dots)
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
                                        .text_xs()
                                        .mt_2()
                                        .text_color(rgb(0xd3dfed))
                                        .child(stats),
                                ),
                        )
                        .child(
                            div()
                                .id("launch")
                                .cursor_pointer()
                                .rounded_lg()
                                .py_3()
                                .px_5()
                                .font_weight(FontWeight::SEMIBOLD)
                                .bg(rgb(if running.is_some() {
                                    0xffb6ac
                                } else {
                                    0x94eed4
                                }))
                                .text_color(rgb(0x142535))
                                .hover(|s| s.opacity(0.9))
                                .child(run)
                                .on_click(cx.listener(move |v, _, _, cx| v.action(Play(id), cx))),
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
        if items.is_empty() {
            rows = rows.child(div().p_3().text_color(rgb(p.muted)).child(t(
                "当前窗口没有可用的菜单",
                "No menu for this window",
                "このウィンドウにはメニューがありません",
                "이 창에는 메뉴가 없습니다",
            )));
        }
        let depth = crumbs.len();
        div()
            .h(relative(0.43))
            .flex_none()
            .rounded_xl()
            .bg(rgb(p.panel))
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
    use super::{Menu, MenuItem, menu_level};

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
