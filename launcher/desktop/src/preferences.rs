use super::home::button;
use super::*;
use launcher_core::{EngineOptions, Lang, Setting};

pub(super) struct Editor {
    game: Option<Id>,
    options: EngineOptions,
    independent: bool,
    fields: Vec<Setting>,
    edit: Option<String>,
    buffer: String,
    language: String,
    startup_files: Vec<String>,
}

impl Editor {
    pub fn load(store: &Store, game: Option<Id>) -> Result<Self, String> {
        let (options, independent) = store.options(game).map_err(|e| e.to_string())?;
        let fields = store
            .schema()
            .map_err(|e| e.to_string())?
            .iter()
            .filter(|s| s.key != "user_language")
            .cloned()
            .collect();
        let startup_files = game
            .map(|id| store.startup_files(id))
            .transpose()
            .map_err(|e| e.to_string())?
            .unwrap_or_default();
        Ok(Self {
            game,
            options,
            independent,
            fields,
            edit: None,
            buffer: String::new(),
            startup_files,
            language: store.saved_language().unwrap_or_default(),
        })
    }
}

fn name(key: &str) -> String {
    match key {
        "show_fps" => t("显示 FPS", "Show FPS", "FPS 表示", "FPS 표시"),
        "sr_mode" => t("超分辨率", "Super resolution", "超解像", "초해상도"),
        "sr_sharpness" => t(
            "FSR 锐化",
            "FSR sharpness",
            "FSR シャープネス",
            "FSR 선명도",
        ),
        "fi_mode" => t(
            "视频补帧",
            "Video interpolation",
            "動画フレーム補間",
            "동영상 프레임 보간",
        ),
        "fi_target" => t(
            "目标帧率",
            "Target frame rate",
            "目標フレームレート",
            "목표 프레임 속도",
        ),
        "default_font" => t(
            "默认字体路径",
            "Default font path",
            "既定のフォントパス",
            "기본 글꼴 경로",
        ),
        "force_default_font" => t(
            "强制使用默认字体",
            "Force default font",
            "既定のフォントを強制",
            "기본 글꼴 강제 사용",
        ),
        "memusage" => t("内存使用", "Memory usage", "メモリ使用量", "메모리 사용량"),
        "arguments" => t(
            "引擎参数（每行一项）",
            "Engine options (one per line)",
            "エンジン引数（各行 1 件）",
            "엔진 옵션 (줄당 하나)",
        ),
        _ => key,
    }
    .to_owned()
}
fn choice(spec: &Setting, value: &str) -> String {
    if spec.key == "sr_sharpness" {
        return format!("{:.0}%", value.parse::<f32>().unwrap_or_default() * 100.);
    }
    match value {
        "off" | "0" | "false" => t("关闭", "Off", "オフ", "끄기"),
        "true" | "1" => t("开启", "On", "オン", "켜기"),
        "blend" => t("混合", "Blend", "ブレンド", "혼합"),
        "flow" => t("运动补偿", "Motion compensation", "動き補償", "움직임 보상"),
        "unlimited" => t("无限制", "Unlimited", "無制限", "무제한"),
        "high" => t("高", "High", "高", "높음"),
        "medium" => t("中", "Medium", "中", "중간"),
        "low" => t("低", "Low", "低", "낮음"),
        "fsr1" => "FSR 1",
        "lanczos" => "Lanczos",
        "60" => "60 Hz",
        _ => value,
    }
    .to_owned()
}
fn row(label: impl Into<SharedString>) -> Div {
    div()
        .flex()
        .items_center()
        .gap_2()
        .flex_wrap()
        .py_3()
        .border_b_1()
        .border_color(rgb(palette().line))
        .child(div().flex_1().min_w(px(190.)).child(label.into()))
}

impl LibraryView {
    fn save_option(&mut self, key: &str, value: String, cx: &mut Context<Self>) {
        let Some(editor) = &mut self.preferences else {
            return;
        };
        let Some(store) = &self.store else { return };
        let mut next = editor.options.clone();
        match key {
            "arguments" => next.arguments = value,
            "startup" => next.startup = value,
            _ => {
                next.values.insert(key.into(), value);
            }
        }
        if next != editor.options
            && let Err(e) = store.save_options(editor.game, Some(&next))
        {
            self.message = e.to_string();
            cx.notify();
            return;
        }
        editor.independent |= next != editor.options && editor.game.is_some();
        editor.options = next;
        editor.edit = None;
        self.message.clear();
        cx.notify();
    }

    pub(super) fn preference_key(&mut self, event: &KeyDownEvent, cx: &mut Context<Self>) {
        let Some(editor) = &mut self.preferences else {
            return;
        };
        let key = &event.keystroke;
        if key.key == "escape" {
            if editor.edit.take().is_none() {
                self.preferences = None;
            }
            cx.notify();
            return;
        }
        let Some(field) = editor.edit.clone() else {
            return;
        };
        match key.key.as_str() {
            "enter" if field == "arguments" && key.modifiers.shift => editor.buffer.push('\n'),
            "enter" => {
                let value = editor.buffer.clone();
                self.save_option(&field, value, cx);
                return;
            }
            "backspace" => {
                editor.buffer.pop();
            }
            "v" if key.modifiers.platform || key.modifiers.control => {
                if let Some(text) = cx.read_from_clipboard().and_then(|c| c.text()) {
                    editor.buffer.push_str(&text);
                }
            }
            _ => {
                if let Some(text) = &key.key_char {
                    editor.buffer.push_str(text);
                }
            }
        }
        editor.buffer = editor
            .buffer
            .chars()
            .filter(|&c| !c.is_control() || c == '\n' && field == "arguments")
            .take(4096)
            .collect();
        cx.notify();
    }

    fn text_option(&self, key: &str, value: &str, cx: &mut Context<Self>) -> Div {
        let editor = self.preferences.as_ref().unwrap();
        let active = editor.edit.as_deref() == Some(key);
        let label = if active {
            format!("{}▏", editor.buffer)
        } else if value.is_empty() {
            "—".to_string()
        } else {
            value.to_string()
        };
        let original = value.to_string();
        let key = key.to_string();
        let save_key = key.clone();
        let p = palette();
        div()
            .py_3()
            .flex()
            .flex_col()
            .gap_2()
            .child(name(&key))
            .child(
                div()
                    .id(SharedString::from(key.clone()))
                    .rounded_md()
                    .bg(rgb(p.hover))
                    .p_3()
                    .cursor_text()
                    .child(label)
                    .on_click(cx.listener(move |v, _, _, cx| {
                        let e = v.preferences.as_mut().unwrap();
                        if e.edit.as_ref() != Some(&key) {
                            e.buffer = original.clone();
                            e.edit = Some(key.clone());
                            cx.notify();
                        }
                    })),
            )
            .when(active, |d| {
                d.child(
                    div()
                        .flex()
                        .items_center()
                        .gap_3()
                        .child(
                            button("save", t("保存", "Save", "保存", "저장"), true).on_click(
                                cx.listener(move |v, _, _, cx| {
                                    let value = v.preferences.as_ref().unwrap().buffer.clone();
                                    v.save_option(&save_key, value, cx);
                                }),
                            ),
                        )
                        .child(
                            button("clear", t("清空", "Clear", "消去", "지우기"), false).on_click(
                                cx.listener(|v, _, _, cx| {
                                    v.preferences.as_mut().unwrap().buffer.clear();
                                    cx.notify();
                                }),
                            ),
                        )
                        .child(div().text_xs().text_color(rgb(p.muted)).child(t(
                            "回车保存 · Shift+回车换行 · Esc 取消",
                            "Enter saves · Shift+Enter adds a line · Esc cancels",
                            "Enter で保存 · Shift+Enter で改行 · Esc で取消",
                            "Enter 저장 · Shift+Enter 줄바꿈 · Esc 취소",
                        ))),
                )
            })
    }

    pub(super) fn render_preferences(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let p = palette();
        let e = self.preferences.as_ref().unwrap();
        let store = self.store.as_ref().unwrap();
        let global = e.game.is_none();
        let system = t("跟随系统", "System", "システム", "시스템");
        let title = if let Some(id) = e.game {
            store
                .library()
                .games
                .iter()
                .find(|g| g.id == id)
                .map(|g| g.display_title())
                .unwrap_or_default()
        } else {
            t("设置", "Settings", "設定", "설정").into()
        };
        let bar = div()
            .flex()
            .gap_4()
            .items_center()
            .child(
                button("back", tr().back, false).on_click(cx.listener(|v, _, _, cx| {
                    v.preferences = None;
                    v.message.clear();
                    cx.notify();
                })),
            )
            .child(
                div()
                    .text_xl()
                    .font_weight(FontWeight::SEMIBOLD)
                    .truncate()
                    .child(title),
            )
            .child(div().flex_1())
            .when(global, |d| {
                d.child(
                    button("about", tr().about_button, false).on_click(cx.listener(
                        |v, _, _, cx| {
                            v.about.open = true;
                            cx.notify();
                        },
                    )),
                )
            });
        let mut panel = div()
            .id("options")
            .flex_1()
            .min_h_0()
            .overflow_y_scroll()
            .rounded_xl()
            .border_1()
            .border_color(rgb(p.line))
            .bg(rgb(p.panel))
            .px_6()
            .py_3();
        if global {
            let mut language = row(t("应用语言", "Language", "言語", "언어"));
            for (code, label) in [
                ("", system),
                ("zh_CN", "简体中文"),
                ("en_US", "English"),
                ("ja_JP", "日本語"),
                ("ko_KR", "한국어"),
            ] {
                language = language.child(
                    button(
                        SharedString::from(format!("lang-{code}")),
                        label,
                        e.language == code,
                    )
                    .on_click(cx.listener(move |v, _, _, cx| {
                        match v.store.as_ref().unwrap().save_language(code) {
                            Ok(()) => {
                                set_current_lang(Lang::parse(code).unwrap_or_else(Lang::detect));
                                v.preferences.as_mut().unwrap().language = code.to_owned();
                                v.message.clear();
                            }
                            Err(err) => v.message = err.to_string(),
                        }
                        cx.notify();
                    })),
                );
            }
            let mut theme = row(t("主题", "Appearance", "テーマ", "테마"));
            for (code, label) in [
                ("system", system),
                ("light", t("浅色", "Light", "ライト", "라이트")),
                ("dark", t("深色", "Dark", "ダーク", "다크")),
            ] {
                theme = theme.child(
                    button(code, label, self.theme == code).on_click(cx.listener(
                        move |v, _, _, cx| {
                            match v.store.as_ref().unwrap().save_theme(code) {
                                Ok(()) => {
                                    v.theme = code.into();
                                    v.message.clear();
                                }
                                Err(err) => v.message = err.to_string(),
                            }
                            cx.notify();
                        },
                    )),
                );
            }
            panel = panel.child(language).child(theme).child(
                row(t("扫描路径", "Scan folders", "スキャン対象", "스캔 경로")).child(
                    button("add", tr().add_folder, false)
                        .on_click(cx.listener(|v, _, _, cx| v.action(LibraryAction::Scan, cx))),
                ),
            );
            for (i, path) in store.library().folders.iter().enumerate() {
                panel = panel.child(
                    row(path.to_string_lossy().into_owned())
                        .child(button(("rescan", i), tr().btn_rescan, false).on_click(
                            cx.listener(move |v, _, _, cx| v.action(LibraryAction::Rescan(i), cx)),
                        ))
                        .child(button(("forget", i), tr().btn_remove, false).on_click(
                            cx.listener(move |v, _, _, cx| v.action(LibraryAction::Forget(i), cx)),
                        )),
                );
            }
        }
        let mut engine = row(if global {
            t("全局引擎设置", "Global settings", "共通設定", "전역 설정")
        } else if e.independent {
            t("游戏专属设置", "Game overrides", "個別設定", "게임별 설정")
        } else {
            t(
                "跟随全局设置",
                "Using global settings",
                "共通設定を使用",
                "전역 설정 사용",
            )
        });
        if e.independent || global {
            let reset = if global {
                t(
                    "恢复默认值",
                    "Reset to defaults",
                    "初期設定に戻す",
                    "기본값 복원",
                )
            } else {
                t(
                    "恢复跟随全局",
                    "Use global settings",
                    "共通設定に戻す",
                    "전역 설정 복원",
                )
            };
            engine = engine.child(button("reset", reset, false).on_click(cx.listener(
                |v, _, _, cx| {
                    let id = v.preferences.as_ref().unwrap().game;
                    match v.store.as_ref().unwrap().save_options(id, None) {
                        Ok(()) => v.action(LibraryAction::Configure(id), cx),
                        Err(err) => {
                            v.message = err.to_string();
                            cx.notify();
                        }
                    }
                },
            )));
        }
        panel = panel
            .child(engine)
            .child(div().py_3().text_color(rgb(p.muted)).child(t(
                "引擎设置在下次启动游戏时生效",
                "Engine settings apply on the next launch",
                "次回の起動時に適用されます",
                "다음 게임 실행 시 적용됩니다",
            )));
        if !e.startup_files.is_empty() || !e.options.startup.is_empty() {
            let mut files = row(t("启动文件", "Startup file", "起動ファイル", "시작 파일"));
            for (i, name) in std::iter::once("")
                .chain(e.startup_files.iter().map(String::as_str))
                .enumerate()
            {
                let value = name.to_owned();
                let label = if name.is_empty() {
                    t("自动", "Auto", "自動", "자동")
                } else {
                    name
                };
                files = files.child(
                    button(("entry", i), label.to_owned(), e.options.startup == name).on_click(
                        cx.listener(move |v, _, _, cx| v.save_option("startup", value.clone(), cx)),
                    ),
                );
            }
            panel = panel.child(files);
        }
        for (i, spec) in e.fields.iter().enumerate() {
            let choices = spec.choices();
            let selected = e.options.get(spec);
            if choices.is_empty() {
                panel = panel.child(self.text_option(&spec.key, selected, cx));
                continue;
            }
            let mut field = row(name(&spec.key));
            for (j, value) in choices.into_iter().enumerate() {
                let key = spec.key.clone();
                let option = value.to_owned();
                field = field.child(
                    button(
                        SharedString::from(format!("option-{i}-{j}")),
                        choice(spec, value),
                        value == selected,
                    )
                    .on_click(
                        cx.listener(move |v, _, _, cx| v.save_option(&key, option.clone(), cx)),
                    ),
                );
            }
            panel = panel.child(field);
        }
        panel = panel.child(self.text_option("arguments", &e.options.arguments, cx));
        div()
            .id("settings-page")
            .size_full()
            .flex()
            .flex_col()
            .gap_4()
            .p_6()
            .track_focus(&self.focus)
            .on_key_down(cx.listener(Self::key))
            .bg(rgb(p.bg))
            .text_color(rgb(p.text))
            .text_sm()
            .child(bar)
            .child(panel)
            .when(!self.message.is_empty(), |d| d.child(self.message.clone()))
    }
}
