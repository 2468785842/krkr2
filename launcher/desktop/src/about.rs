use super::{LibraryView, current_lang, palette, tr};
use gpui::prelude::*;
use gpui::{AnyElement, ClipboardItem, Context, Div, FontWeight, div, px, rgb};
use launcher_core::{diagnostics, i18n::FEEDBACK_HINT};

pub const PRODUCT_VERSION: &str = env!("KRKR2_PRODUCT_VERSION");
const REPOSITORY_URL: &str = "https://github.com/2468785842/krkr2";

#[derive(Default)]
pub struct AboutState {
    pub open: bool,
    build: Vec<(String, String)>,
    busy: bool,
    confirm_export: bool,
    status: Option<String>,
}

#[derive(Clone, Copy)]
enum Task {
    Build,
    Copy,
    Export,
}

fn diagnose(view: &mut LibraryView, cx: &mut Context<LibraryView>, task: Task) {
    if view.about.busy {
        return;
    }
    let Some(store) = view.store.as_ref() else {
        view.about.status = Some(
            current_lang()
                .choose(
                    "游戏库暂不可用",
                    "Library unavailable",
                    "ライブラリを利用できません",
                    "라이브러리를 사용할 수 없습니다",
                )
                .into(),
        );
        return;
    };
    let engine = store.engine_path().to_owned();
    let logs = store.latest_log_dir();
    view.about.busy = true;
    view.about.confirm_export = false;
    view.about.status = None;

    // Opening a native panel can re-enter GPUI on macOS. Release the view borrow
    // first, then run the engine query and archive creation off the UI thread.
    cx.spawn(async move |this, cx| {
        let target = if matches!(task, Task::Export) {
            let Some(file) = rfd::AsyncFileDialog::new()
                .add_filter("ZIP", &["zip"])
                .set_file_name("krkr2-diagnostics.zip")
                .save_file()
                .await
            else {
                let _ = this.update(cx, |view, cx| {
                    view.about.busy = false;
                    cx.notify();
                });
                return;
            };
            let mut path = file.path().to_owned();
            if path.extension().is_none() {
                path.set_extension("zip");
            }
            Some(path)
        } else {
            None
        };
        let output = target.clone();
        let result = cx
            .background_executor()
            .spawn(async move {
                let build = diagnostics::query_build_info(&engine)
                    .map_err(|error| tr().build_info_failed.replace("{}", &error.to_string()))?;
                if let Some(path) = output {
                    diagnostics::write_diagnostic_zip(&path, logs.as_deref(), &build)
                        .map_err(|error| tr().export_failed.replace("{}", &error.to_string()))?;
                }
                Ok::<_, String>(build)
            })
            .await;
        let _ = this.update(cx, |view, cx| {
            view.about.busy = false;
            view.about.status = match result {
                Err(error) => Some(error),
                Ok(build) => match task {
                    Task::Build => {
                        view.about.build = build
                            .as_object()
                            .into_iter()
                            .flatten()
                            .filter_map(|(key, value)| {
                                let text = value
                                    .as_str()
                                    .map(str::to_owned)
                                    .unwrap_or_else(|| value.to_string());
                                (!text.is_empty() && !value.is_null()).then(|| (key.clone(), text))
                            })
                            .collect();
                        None
                    }
                    Task::Copy => {
                        let summary =
                            diagnostics::environment_summary_with_version(&build, PRODUCT_VERSION);
                        cx.write_to_clipboard(ClipboardItem::new_string(summary));
                        Some(tr().copied.to_owned())
                    }
                    Task::Export => {
                        target.map(|path| tr().export_saved.replace("{}", &path.to_string_lossy()))
                    }
                },
            };
            cx.notify();
        });
    })
    .detach();
}

fn build_label(key: &str) -> &str {
    let lang = current_lang();
    match key {
        "version" => lang.choose(
            "引擎版本",
            "Engine version",
            "エンジンバージョン",
            "엔진 버전",
        ),
        "commit" => lang.choose("提交", "Commit", "コミット", "커밋"),
        "dirty" => lang.choose(
            "含未提交改动",
            "Uncommitted changes",
            "未コミットの変更",
            "커밋하지 않은 변경 사항",
        ),
        "configuration" => lang.choose("构建配置", "Configuration", "ビルド構成", "빌드 구성"),
        "host_os" => lang.choose("构建系统", "Host OS", "ビルド元の OS", "호스트 OS"),
        "host_arch" => lang.choose(
            "构建架构",
            "Host architecture",
            "ビルド元のアーキテクチャ",
            "호스트 아키텍처",
        ),
        "target_os" => lang.choose("目标系统", "Target OS", "対象 OS", "대상 OS"),
        "target_arch" => lang.choose(
            "目标架构",
            "Target architecture",
            "対象アーキテクチャ",
            "대상 아키텍처",
        ),
        "compiler" => lang.choose("编译器", "Compiler", "コンパイラー", "컴파일러"),
        "compiler_version" => lang.choose(
            "编译器版本",
            "Compiler version",
            "コンパイラーのバージョン",
            "컴파일러 버전",
        ),
        "standard_library" => lang.choose(
            "标准库",
            "Standard library",
            "標準ライブラリ",
            "표준 라이브러리",
        ),
        "cpp_standard" => lang.choose("C++ 标准", "C++ standard", "C++ 規格", "C++ 표준"),
        "cmake_version" => "CMake",
        "generator" => lang.choose("生成器", "Generator", "ジェネレーター", "생성기"),
        "ndk_version" => "NDK",
        "abi" => "ABI",
        "msvc_toolset" => "MSVC",
        "windows_sdk" => "Windows SDK",
        "apple_sdk" => "Apple SDK",
        "android_api" => "Android API",
        "build_id" => lang.choose("构建编号", "Build ID", "ビルド ID", "빌드 ID"),
        "deployment_target" => {
            lang.choose("部署目标", "Deployment target", "配布対象", "배포 대상")
        }
        "run_attempt" => lang.choose("构建次数", "Run attempt", "実行回数", "실행 횟수"),
        "lto" => "LTO",
        _ => key,
    }
}

fn section(label: &'static str) -> Div {
    let p = palette();
    div()
        .flex()
        .flex_col()
        .flex_shrink_0()
        .gap_1()
        .p_2()
        .rounded_xl()
        .bg(rgb(p.panel))
        .border_1()
        .border_color(rgb(p.line))
        .child(
            div()
                .px_3()
                .py_2()
                .text_sm()
                .font_weight(FontWeight::SEMIBOLD)
                .text_color(rgb(p.muted))
                .child(label),
        )
}

fn action(
    id: &'static str,
    label: &'static str,
    suffix: &'static str,
    cx: &mut Context<LibraryView>,
    on_click: impl Fn(&mut LibraryView, &mut Context<LibraryView>) + 'static,
) -> AnyElement {
    let p = palette();
    div()
        .id(id)
        .flex()
        .items_center()
        .justify_between()
        .gap_3()
        .px_3()
        .py_2()
        .rounded_md()
        .cursor_pointer()
        .hover(move |style| style.bg(rgb(p.hover)))
        .on_click(cx.listener(move |view, _: &gpui::ClickEvent, _, cx| {
            on_click(view, cx);
            cx.notify();
        }))
        .child(label)
        .when(!suffix.is_empty(), |row| {
            row.child(div().text_color(rgb(p.muted)).child(suffix))
        })
        .into_any_element()
}

fn link(
    id: &'static str,
    label: &'static str,
    path: &'static str,
    cx: &mut Context<LibraryView>,
) -> AnyElement {
    action(id, label, "↗", cx, move |_, cx| {
        let mut url = format!("{REPOSITORY_URL}/{path}");
        if path.starts_with("issues/new?") {
            url.push_str("&krkr2_version=");
            url.push_str(PRODUCT_VERSION);
        }
        cx.open_url(&url);
    })
}

fn build_rows(state: &AboutState) -> Div {
    let p = palette();
    let mut rows = div()
        .flex()
        .flex_col()
        .rounded_md()
        .bg(rgb(p.bg))
        .p_3()
        .gap_2()
        .text_sm();
    for (key, value) in &state.build {
        rows = rows.child(
            div()
                .flex()
                .gap_3()
                .justify_between()
                .child(
                    div()
                        .text_color(rgb(p.muted))
                        .child(build_label(key).to_owned()),
                )
                .child(div().min_w_0().truncate().child(value.clone())),
        );
    }
    rows
}

fn export_prompt(cx: &mut Context<LibraryView>) -> Div {
    let p = palette();
    let continue_export = current_lang().choose("继续导出", "Continue", "書き出す", "내보내기");
    div()
        .flex()
        .flex_col()
        .gap_3()
        .rounded_md()
        .bg(rgb(p.bg))
        .p_3()
        .child(
            div()
                .font_weight(FontWeight::SEMIBOLD)
                .child(tr().export_confirm_title),
        )
        .child(
            div()
                .text_sm()
                .text_color(rgb(p.muted))
                .child(tr().export_confirm_desc),
        )
        .child(
            div()
                .flex()
                .justify_end()
                .gap_2()
                .child(action(
                    "about-export-cancel",
                    tr().btn_cancel,
                    "",
                    cx,
                    |view, _| {
                        view.about.confirm_export = false;
                    },
                ))
                .child(
                    div()
                        .rounded_md()
                        .font_weight(FontWeight::SEMIBOLD)
                        .child(action(
                            "about-export-continue",
                            continue_export,
                            "",
                            cx,
                            |view, cx| diagnose(view, cx, Task::Export),
                        )),
                ),
        )
}

pub fn render(view: &mut LibraryView, cx: &mut Context<LibraryView>) -> impl IntoElement {
    let p = palette();
    let t = tr();
    let lang = current_lang();
    let header = div()
        .flex()
        .items_center()
        .justify_between()
        .gap_3()
        .flex_shrink_0()
        .px_6()
        .py_4()
        .border_b_1()
        .border_color(rgb(p.line))
        .child(
            div()
                .flex()
                .items_center()
                .gap_3()
                .child(action("about-close", t.back, "", cx, |view, _| {
                    view.about.open = false;
                    view.about.confirm_export = false;
                    view.about.status = None;
                }))
                .child(
                    div()
                        .text_xl()
                        .font_weight(FontWeight::SEMIBOLD)
                        .child(t.about_title),
                ),
        )
        .child(
            div()
                .rounded_md()
                .px_3()
                .py_1()
                .bg(rgb(p.accent))
                .text_color(rgb(0xffffff))
                .font_weight(FontWeight::SEMIBOLD)
                .child(format!("KrKr2  v{PRODUCT_VERSION}")),
        );

    let version = section(t.version_section)
        .child(action(
            "about-build-info",
            t.build_info,
            if view.about.build.is_empty() {
                "＋"
            } else {
                "−"
            },
            cx,
            |view, cx| {
                if view.about.build.is_empty() {
                    diagnose(view, cx, Task::Build);
                } else {
                    view.about.build.clear();
                }
            },
        ))
        .when(!view.about.build.is_empty(), |card| {
            card.child(build_rows(&view.about))
        })
        .child(link("about-check-updates", t.check_updates, "releases", cx))
        .child(link("about-changelog", t.changelog, "releases", cx));

    let diagnostics = section(t.diagnostics_section)
        .child(action(
            "about-view-logs",
            t.view_logs,
            "↗",
            cx,
            |view, cx| {
                let logs = view.store.as_ref().and_then(|store| store.latest_log_dir());
                let status = if let Some(dir) = logs.filter(|path| path.is_dir()) {
                    cx.open_with_system(&dir);
                    tr().logs_opened
                } else {
                    tr().no_logs
                };
                view.about.status = Some(status.into());
            },
        ))
        .child(action(
            "about-copy-environment",
            t.copy_env,
            "⧉",
            cx,
            |view, cx| diagnose(view, cx, Task::Copy),
        ))
        .child(action(
            "about-export-report",
            t.export_report,
            "›",
            cx,
            |view, _| {
                if !view.about.busy {
                    view.about.confirm_export = true;
                }
            },
        ))
        .when(view.about.confirm_export, |card| {
            card.child(export_prompt(cx))
        })
        .when(!view.about.confirm_export, |card| {
            card.child(
                div()
                    .text_sm()
                    .text_color(rgb(p.muted))
                    .p_3()
                    .child(t.privacy_warning),
            )
        });

    let feedback = section(t.feedback_section)
        .child(link("about-report-bug", lang.choose("报告 Bug", "Report a bug", "不具合を報告", "버그 신고"),
            "issues/new?template=bug_report.yml&labels=bug&title=%5BBug%5D%20", cx))
        .child(link("about-report-compatibility", lang.choose(
            "报告兼容性问题", "Report a compatibility issue", "互換性の問題を報告", "호환성 문제 신고"),
            "issues/new?template=compatibility.yml&labels=compatibility&title=%5BCompatibility%5D%20", cx))
        .child(link("about-report-crash", lang.choose("报告崩溃", "Report a crash", "クラッシュを報告", "비정상 종료 신고"),
            "issues/new?template=crash_report.yml&labels=crash&title=%5BCrash%5D%20", cx))
        .child(link("about-github-issues", "GitHub Issues", "issues", cx))
        .child(div().text_sm().text_color(rgb(p.muted)).p_3().child(FEEDBACK_HINT));

    let columns = div()
        .flex()
        .flex_wrap()
        .gap_4()
        .items_start()
        .w_full()
        .max_w(px(1080.))
        .child(
            div()
                .flex()
                .flex_col()
                .gap_4()
                .min_w(px(288.))
                .flex_1()
                .child(version)
                .child(diagnostics),
        )
        .child(div().min_w(px(288.)).flex_1().child(feedback));
    let status = if view.about.busy {
        Some(t.loading_build_info.to_string())
    } else {
        view.about.status.clone()
    };
    div()
        .size_full()
        .flex()
        .flex_col()
        .bg(rgb(p.bg))
        .text_color(rgb(p.text))
        .child(header)
        .child(
            div()
                .id("about")
                .flex_1()
                .min_h_0()
                .overflow_y_scroll()
                .p_6()
                .child(div().flex().justify_center().child(columns)),
        )
        .when_some(status, |page, notice| {
            page.child(
                div()
                    .flex_shrink_0()
                    .px_6()
                    .py_3()
                    .text_sm()
                    .bg(rgb(p.panel))
                    .border_t_1()
                    .border_color(rgb(p.line))
                    .child(notice),
            )
        })
}
