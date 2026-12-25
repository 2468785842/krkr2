use gpui::prelude::*;
use gpui::{ClipboardItem, Context, SharedString, Window, div};
use launcher_core::Lang;
use launcher_core::diagnostics;
use launcher_core::i18n::FEEDBACK_HINT;
use std::io;
use std::path::Path;
use std::process::Command;

use super::{LibraryView, current_lang, tr};

pub const PRODUCT_VERSION: &str = env!("KRKR2_PRODUCT_VERSION");
const REPOSITORY_URL: &str = "https://github.com/2468785842/krkr2";

#[derive(Default)]
pub struct AboutState {
    pub open: bool,
    loaded: bool,
    show_build: bool,
    build_loaded: bool,
    build_summary: Option<String>,
    environment_summary: Option<String>,
    build_error: Option<String>,
    confirm_export: bool,
    status: Option<String>,
}

mod labels {
    use super::{Lang, current_lang, tr};
    pub fn about_title() -> &'static str {
        tr().about_title
    }
    pub fn version() -> &'static str {
        tr().version_section
    }
    pub fn build_info() -> &'static str {
        tr().build_info
    }
    pub fn check_updates() -> &'static str {
        tr().check_updates
    }
    pub fn changelog() -> &'static str {
        tr().changelog
    }
    pub fn diagnostics() -> &'static str {
        tr().diagnostics_section
    }
    pub fn view_logs() -> &'static str {
        tr().view_logs
    }
    pub fn export_report() -> &'static str {
        tr().export_report
    }
    pub fn copy_env() -> &'static str {
        tr().copy_env
    }
    pub fn feedback() -> &'static str {
        tr().feedback_section
    }
    pub fn report_bug() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Report a Bug"
        } else {
            "报告 Bug"
        }
    }
    pub fn report_compat() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Report a Compatibility Issue"
        } else {
            "报告兼容性问题"
        }
    }
    pub fn report_crash() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Report a Crash"
        } else {
            "报告崩溃"
        }
    }
    pub fn github_issues() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "GitHub Issues"
        } else {
            "GitHub Issues"
        }
    }
    pub fn close() -> &'static str {
        tr().label_user_exit
    }
    pub fn cancel() -> &'static str {
        tr().btn_cancel
    }
    pub fn continue_export() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Continue"
        } else {
            "继续导出"
        }
    }
    pub fn unavailable() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Build information unavailable"
        } else {
            "构建信息不可用"
        }
    }
    pub fn copied() -> &'static str {
        tr().copied
    }
    pub fn report_saved() -> &'static str {
        tr().export_saved
    }
    pub fn export_failed() -> &'static str {
        tr().export_failed
    }
    pub fn logs_opened() -> &'static str {
        tr().logs_opened
    }
    pub fn read_build_failed() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Unable to read build information"
        } else {
            "无法读取构建信息"
        }
    }
    pub fn language_toggle() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "切换到中文"
        } else {
            "Switch to English"
        }
    }
    pub fn privacy_warning() -> &'static str {
        if matches!(current_lang(), Lang::EnUs) {
            "Shared manually from this device only. Diagnostic archives can contain paths, usernames, game text, and launch logs. Review every file before sharing; never upload game assets, saves, or personal data."
        } else {
            "仅在本机手动分享。诊断包可能包含路径、用户名、游戏文本与启动日志；分享前请逐项检查，不要上传游戏资源、存档或个人信息。"
        }
    }
}

fn hydrate(view: &mut LibraryView) {
    if view.about.loaded {
        return;
    }
    view.about.loaded = true;
    if let Some(store) = view.store.as_ref() {
        if let Some(code) = store.saved_language() {
            if let Some(language) = Lang::parse(&code) {
                crate::set_current_lang(language);
            }
        }
    }
}

fn toggle_language(view: &mut LibraryView) {
    let next = current_lang().toggled();
    crate::set_current_lang(next);
    if let Some(store) = view.store.as_ref() {
        if let Err(error) = store.save_language(next.code()) {
            view.about.status = Some(error.to_string());
        }
    }
}

fn repository_url(suffix: &str) -> String {
    format!("{REPOSITORY_URL}/{}", suffix.trim_start_matches('/'))
}

fn open_url(url: &str) -> io::Result<()> {
    #[cfg(target_os = "windows")]
    {
        Command::new("rundll32")
            .args(["url.dll,FileProtocolHandler", url])
            .spawn()?;
        return Ok(());
    }
    #[cfg(target_os = "macos")]
    {
        Command::new("open").arg(url).spawn()?;
        return Ok(());
    }
    #[cfg(all(unix, not(target_os = "macos")))]
    {
        Command::new("xdg-open").arg(url).spawn()?;
        return Ok(());
    }
    #[allow(unreachable_code)]
    Err(io::Error::new(
        io::ErrorKind::Unsupported,
        "unsupported platform",
    ))
}

fn open_directory(path: &Path) -> io::Result<()> {
    #[cfg(target_os = "windows")]
    {
        Command::new("explorer.exe").arg(path).spawn()?;
        return Ok(());
    }
    #[cfg(not(target_os = "windows"))]
    {
        return open_url(&path.to_string_lossy());
    }
    #[allow(unreachable_code)]
    Err(io::Error::new(
        io::ErrorKind::Unsupported,
        "unsupported platform",
    ))
}

fn action_button(
    id: &'static str,
    label: &'static str,
    cx: &mut Context<LibraryView>,
    action: impl Fn(&mut LibraryView, &mut Window, &mut Context<LibraryView>) + 'static,
) -> impl IntoElement {
    div()
        .id(id)
        .w_full()
        .px_3()
        .py_2()
        .mb_1()
        .rounded_md()
        .border_1()
        .border_color(gpui::rgb(0x6b7280))
        .cursor_pointer()
        .on_click(cx.listener(move |view, _: &gpui::ClickEvent, window, cx| {
            action(view, window, cx);
        }))
        .child(label)
}

fn compact_button(
    id: &'static str,
    label: &'static str,
    cx: &mut Context<LibraryView>,
    action: impl Fn(&mut LibraryView, &mut Window, &mut Context<LibraryView>) + 'static,
) -> impl IntoElement {
    div()
        .id(id)
        .px_3()
        .py_1()
        .rounded_md()
        .border_1()
        .border_color(gpui::rgb(0x6b7280))
        .cursor_pointer()
        .on_click(cx.listener(move |view, _: &gpui::ClickEvent, window, cx| {
            action(view, window, cx);
        }))
        .child(label)
}

pub fn entry_button(cx: &mut Context<LibraryView>) -> impl IntoElement {
    div().absolute().right_4().bottom_4().child(compact_button(
        "open-about-feedback",
        labels::about_title(),
        cx,
        |view, _, cx| {
            view.about.open = true;
            cx.notify();
        },
    ))
}

pub fn render(view: &mut LibraryView, cx: &mut Context<LibraryView>) -> impl IntoElement {
    hydrate(view);

    let mut page = div()
        .id("about")
        .flex()
        .flex_col()
        .gap_3()
        .p_6()
        .w_full()
        .h_full()
        .overflow_y_scroll();

    page = page.child(
        div()
            .flex()
            .flex_row()
            .gap_2()
            .w_full()
            .child(compact_button(
                "about-close",
                labels::close(),
                cx,
                |view, _, cx| {
                    view.about.open = false;
                    cx.notify();
                },
            ))
            .child(compact_button(
                "about-language",
                labels::language_toggle(),
                cx,
                |view, _, cx| {
                    toggle_language(view);
                    cx.notify();
                },
            )),
    );

    page = page
        .child(div().text_lg().child(labels::about_title()))
        .child(div().text_xl().child("KRKR2"))
        .child(div().text_sm().child(PRODUCT_VERSION));

    let updates_url = repository_url("releases");
    let updates_url_for_click = updates_url.clone();
    let changelog_url = repository_url("releases");
    let changelog_url_for_click = changelog_url.clone();

    page = page.child(
        div()
            .flex()
            .flex_col()
            .gap_1()
            .child(div().text_lg().child(labels::version()))
            .child(action_button(
                "about-build-info",
                labels::build_info(),
                cx,
                |view, _, cx| {
                    view.about.show_build = !view.about.show_build;
                    if view.about.show_build && !view.about.build_loaded {
                        if let Some(store) = view.store.as_ref() {
                            view.about.build_loaded = true;
                            match store.query_build_info() {
                                Ok(build) => {
                                    let summary = diagnostics::environment_summary_with_version(
                                        &build,
                                        PRODUCT_VERSION,
                                    );
                                    view.about.build_summary = Some(summary.clone());
                                    view.about.environment_summary = Some(summary);
                                    view.about.build_error = None;
                                }
                                Err(error) => {
                                    view.about.build_error = Some(error.to_string());
                                }
                            }
                        } else {
                            view.about.status = Some(labels::unavailable().to_string());
                        }
                    }
                    cx.notify();
                },
            ))
            .child(action_button(
                "about-check-updates",
                labels::check_updates(),
                cx,
                move |view, _, cx| {
                    if let Err(error) = open_url(&updates_url_for_click) {
                        view.about.status = Some(error.to_string());
                        cx.notify();
                    }
                },
            ))
            .child(action_button(
                "about-changelog",
                labels::changelog(),
                cx,
                move |view, _, cx| {
                    if let Err(error) = open_url(&changelog_url_for_click) {
                        view.about.status = Some(error.to_string());
                        cx.notify();
                    }
                },
            )),
    );

    if view.about.show_build {
        let content = if let Some(error) = &view.about.build_error {
            format!("{}: {error}", labels::unavailable())
        } else if let Some(summary) = &view.about.build_summary {
            summary.clone()
        } else {
            String::new()
        };
        if !content.is_empty() {
            page = page.child(
                div()
                    .p_3()
                    .rounded_md()
                    .border_1()
                    .border_color(gpui::rgb(0x6b7280))
                    .child(SharedString::from(content)),
            );
        }
    }

    page = page.child(
        div()
            .flex()
            .flex_col()
            .gap_1()
            .child(div().text_lg().child(labels::diagnostics()))
            .child(action_button(
                "about-view-logs",
                labels::view_logs(),
                cx,
                |view, _, cx| {
                    view.about.status = if let Some(store) = view.store.as_ref() {
                        match store.latest_log_dir() {
                            Some(logs) if logs.is_dir() => match open_directory(&logs) {
                                Ok(()) => Some(labels::logs_opened().to_string()),
                                Err(error) => Some(error.to_string()),
                            },
                            _ => Some(if matches!(current_lang(), Lang::EnUs) {
                                "No savedata logs yet".to_string()
                            } else {
                                "暂无 savedata 日志".to_string()
                            }),
                        }
                    } else {
                        Some(labels::unavailable().to_string())
                    };
                    cx.notify();
                },
            ))
            .child(action_button(
                "about-export-report",
                labels::export_report(),
                cx,
                |view, _, cx| {
                    view.about.confirm_export = true;
                    cx.notify();
                },
            ))
            .child(action_button(
                "about-copy-environment",
                labels::copy_env(),
                cx,
                |view, _, cx| {
                    if let Some(store) = view.store.as_ref() {
                        match store.query_build_info() {
                            Ok(build) => {
                                let summary = diagnostics::environment_summary_with_version(
                                    &build,
                                    PRODUCT_VERSION,
                                );
                                view.about.build_loaded = true;
                                view.about.build_summary = Some(summary.clone());
                                view.about.environment_summary = Some(summary.clone());
                                view.about.build_error = None;
                                cx.write_to_clipboard(ClipboardItem::new_string(summary));
                                view.about.status = Some(labels::copied().to_string());
                            }
                            Err(error) => {
                                view.about.build_error = Some(error.to_string());
                                view.about.status =
                                    Some(format!("{}: {error}", labels::read_build_failed()));
                            }
                        }
                    } else {
                        view.about.status = Some(labels::unavailable().to_string());
                    }
                    cx.notify();
                },
            )),
    );

    if view.about.confirm_export {
        page = page.child(
            div()
                .flex()
                .flex_col()
                .gap_2()
                .p_3()
                .rounded_md()
                .border_1()
                .border_color(gpui::rgb(0xf59e0b))
                .child(div().text_lg().child(labels::privacy_warning()))
                .child(div().text_sm().child(FEEDBACK_HINT))
                .child(
                    div()
                        .flex()
                        .flex_row()
                        .gap_2()
                        .child(compact_button(
                            "about-export-cancel",
                            labels::cancel(),
                            cx,
                            |view, _, cx| {
                                view.about.confirm_export = false;
                                cx.notify();
                            },
                        ))
                        .child(compact_button(
                            "about-export-continue",
                            labels::continue_export(),
                            cx,
                            |view, _, cx| {
                                let Some(store) = view.store.as_ref() else {
                                    view.about.status = Some(labels::unavailable().to_string());
                                    cx.notify();
                                    return;
                                };
                                let build = match store.query_build_info() {
                                    Ok(build) => build,
                                    Err(error) => {
                                        view.about.status = Some(format!(
                                            "{}: {error}",
                                            labels::read_build_failed()
                                        ));
                                        cx.notify();
                                        return;
                                    }
                                };
                                let summary = diagnostics::environment_summary_with_version(
                                    &build,
                                    PRODUCT_VERSION,
                                );
                                view.about.build_loaded = true;
                                view.about.build_summary = Some(summary.clone());
                                view.about.environment_summary = Some(summary);
                                view.about.build_error = None;
                                let selected = rfd::FileDialog::new()
                                    .add_filter("ZIP archive", &["zip"])
                                    .set_file_name("krkr2-diagnostics.zip")
                                    .save_file();
                                if let Some(mut path) = selected {
                                    if path.extension().is_none() {
                                        path.set_extension("zip");
                                    }
                                    match store.export_diagnostic_report_with_build(&path, &build) {
                                        Ok(files) => {
                                            view.about.status = Some(format!(
                                                "{}: {} ({} files)",
                                                labels::report_saved(),
                                                path.display(),
                                                files.len()
                                            ));
                                            view.about.confirm_export = false;
                                        }
                                        Err(error) => {
                                            view.about.status = Some(format!(
                                                "{}: {error}",
                                                labels::export_failed()
                                            ));
                                        }
                                    }
                                }
                                cx.notify();
                            },
                        )),
                ),
        );
    }

    let bug_url = repository_url("issues/new?template=bug_report.yml&title=%5BBug%5D%20");
    let compat_url =
        repository_url("issues/new?template=compatibility.yml&title=%5BCompatibility%5D%20");
    let crash_url = repository_url("issues/new?template=crash_report.yml&title=%5BCrash%5D%20");
    let issues_url = repository_url("issues");

    page = page.child(
        div()
            .flex()
            .flex_col()
            .gap_1()
            .child(div().text_lg().child(labels::feedback()))
            .child(action_button(
                "about-report-bug",
                labels::report_bug(),
                cx,
                move |view, _, cx| {
                    if let Err(error) = open_url(&bug_url) {
                        view.about.status = Some(error.to_string());
                        cx.notify();
                    }
                },
            ))
            .child(action_button(
                "about-report-compatibility",
                labels::report_compat(),
                cx,
                move |view, _, cx| {
                    if let Err(error) = open_url(&compat_url) {
                        view.about.status = Some(error.to_string());
                        cx.notify();
                    }
                },
            ))
            .child(action_button(
                "about-report-crash",
                labels::report_crash(),
                cx,
                move |view, _, cx| {
                    if let Err(error) = open_url(&crash_url) {
                        view.about.status = Some(error.to_string());
                        cx.notify();
                    }
                },
            ))
            .child(action_button(
                "about-github-issues",
                labels::github_issues(),
                cx,
                move |view, _, cx| {
                    if let Err(error) = open_url(&issues_url) {
                        view.about.status = Some(error.to_string());
                        cx.notify();
                    }
                },
            )),
    );

    page = page.child(div().text_sm().child(FEEDBACK_HINT));
    if let Some(status) = &view.about.status {
        page = page.child(div().text_sm().child(SharedString::from(status.clone())));
    }
    page
}
