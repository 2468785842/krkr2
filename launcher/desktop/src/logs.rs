use super::{LibraryAction::ShowLog, LibraryView, Session, assets::icon, home::button, palette, t};
use gpui::{prelude::*, *};
use launcher_core::Game;

#[derive(Default)]
pub(super) struct RunLog {
    text: SharedString,
    scroll: ScrollHandle,
    pub expanded: Option<bool>,
}

impl RunLog {
    #[cfg(all(test, target_os = "windows"))]
    pub(super) fn captured(&self) -> &str {
        &self.text
    }

    pub fn visible(&self, starting: bool, has_menu: bool) -> bool {
        self.expanded.unwrap_or(starting && !has_menu)
    }

    pub fn refresh(&mut self, session: &Session) -> bool {
        let Some(text) = session.take_log_update() else {
            return false;
        };
        if self.scroll.offset().y + self.scroll.max_offset().height <= px(2.) {
            self.scroll.scroll_to_bottom();
        }
        let mut text = text;
        text.truncate(text.trim_end().len());
        self.text = text.into();
        self.expanded
            .unwrap_or_else(|| session.stage() != "first_frame")
    }

    pub fn fail(&mut self, fallback: &str) {
        self.expanded = Some(true);
        if self.text.is_empty() {
            self.text = fallback.to_owned().into();
        }
        self.scroll.scroll_to_bottom();
    }
}

impl LibraryView {
    pub(super) fn log_panel(&self, game: &Game, cx: &mut Context<Self>) -> Div {
        let p = palette();
        let id = game.id;
        let log = &self.logs[&id];
        let dir = launcher_core::diagnostics::game_log_dir(&game.path);
        let text = log.text.clone();
        let header = div()
            .flex()
            .items_center()
            .gap_2()
            .child(icon("logs", p.highlight))
            .child(div().flex_1().font_weight(FontWeight::SEMIBOLD).child(t(
                "运行日志",
                "Game log",
                "実行ログ",
                "실행 로그",
            )))
            .when(!text.is_empty(), |d| {
                d.child(
                    button("copy-log", t("复制", "Copy", "コピー", "복사"), false)
                        .py_1()
                        .on_click(move |_, _, cx| {
                            cx.write_to_clipboard(ClipboardItem::new_string(text.to_string()))
                        }),
                )
            })
            .when(dir.is_dir(), |d| {
                d.child(
                    button(
                        "open-log",
                        t("打开目录", "Open folder", "フォルダを開く", "폴더 열기"),
                        false,
                    )
                    .py_1()
                    .on_click(move |_, _, cx| cx.open_with_system(&dir)),
                )
            })
            .child(
                div()
                    .id("close-log")
                    .cursor_pointer()
                    .p_1()
                    .rounded_md()
                    .hover(|d| d.bg(rgb(p.hover)))
                    .child(icon("close", p.text))
                    .on_click(cx.listener(move |v, _, _, cx| v.action(ShowLog(id, false), cx))),
            );
        self.glass
            .panel()
            .h(relative(0.38))
            .flex_none()
            .flex()
            .flex_col()
            .gap_2()
            .p_3()
            .child(header)
            .child(
                div()
                    .id("log-body")
                    .flex_1()
                    .min_h_0()
                    .overflow_y_scroll()
                    .track_scroll(&log.scroll)
                    .text_xs()
                    .line_height(px(18.))
                    .child(if !log.text.is_empty() {
                        log.text.clone()
                    } else if self.sessions.contains_key(&id) {
                        t(
                            "等待引擎输出…",
                            "Waiting for engine output…",
                            "出力を待機中…",
                            "엔진 출력 대기 중…",
                        )
                        .into()
                    } else {
                        t(
                            "本次运行没有日志",
                            "No output for this run",
                            "今回のログはありません",
                            "이번 실행의 로그가 없습니다",
                        )
                        .into()
                    }),
            )
    }
}

#[cfg(test)]
mod tests {
    use super::RunLog;

    #[test]
    fn startup_log_yields_to_menu_and_reopens_on_failure() {
        let mut log = RunLog::default();
        assert!(log.visible(true, false));
        assert!(!log.visible(true, true));
        assert!(!log.visible(false, false));
        log.expanded = Some(false);
        assert!(!log.visible(true, false));
        log.fail("failed");
        assert!(log.visible(false, false));
        assert_eq!(log.text.as_str(), "failed");
    }
}
