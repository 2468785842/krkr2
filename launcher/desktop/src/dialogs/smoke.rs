//! Windows interactive test. Sends GPUI input events directly to our window,
//! without manipulating the desktop or depending on screen coordinates.
use super::{AppContext, Arc, Keystroke, Timer, items, number, text};
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::{Duration, Instant};

#[test]
#[ignore = "set KRKR_ENGINE to a desktop engine path, requires an interactive desktop"]
fn gpui_plugin_preview_edit_save() {
    let engine = std::env::var_os("KRKR_ENGINE").expect("KRKR_ENGINE");
    let temp = tempfile::tempdir().unwrap();
    let game = temp.path().join("game");
    std::fs::create_dir(&game).unwrap();
    std::fs::write(
        game.join("startup.tjs"),
        include_bytes!("../../../../tests/unit/data/dialog_host/startup.tjs"),
    )
    .unwrap();
    let mut store = crate::Store::open(temp.path().join("library"), engine.into()).unwrap();
    store
        .scan(&game, false, false, &AtomicBool::new(false), |_, _| {})
        .unwrap();
    let game = store.library().games[0].id;
    let passed = Arc::new(AtomicBool::new(false));
    let finished = passed.clone();
    crate::run_app(store, move |library, cx| {
        library
            .update(cx, |v, _, cx| {
                v.action(crate::LibraryAction::Play(game), cx)
            })
            .unwrap();
        cx.spawn(async move |cx| {
            let start = Instant::now();
            let mut phase = 0;
            loop {
                Timer::after(Duration::from_millis(100)).await;
                let (running, dialog, result) = library
                    .update(cx, |v, _, _| {
                        let result = v
                            .logs
                            .get(&game)
                            .map(|log| log.captured().to_owned())
                            .unwrap_or_default();
                        let handle = v.dialogs.open.values().next().copied();
                        (v.sessions.contains_key(&game), handle, result)
                    })
                    .unwrap();
                if !running || start.elapsed() > Duration::from_secs(60) {
                    if !running
                        && phase == 2
                        && dialog.is_none()
                        && result
                            .matches("DIALOG_RESULT=57 saved=1 text=g.png")
                            .count()
                            == 1
                    {
                        finished.store(true, Ordering::SeqCst);
                    } else {
                        eprintln!("GPUI dialog phase {phase}, engine log: {result}");
                        let _ = library.update(cx, |v, _, _| {
                            if let Some(session) = v.sessions.get_mut(&game) {
                                let _ = session.stop();
                            }
                        });
                    }
                    cx.update(|cx| cx.quit()).unwrap();
                    break;
                }
                let Some(handle) = dialog else { continue };
                let send = handle
                    .update(cx, |view, _, _| {
                        let Some(preview) = view.snapshot.previews.get(&100) else {
                            return false;
                        };
                        if !view.images.has_preview(100)
                            || (preview.width, preview.height) != (180, 80)
                            || preview.rgba[0..4] != [255, 0, 0, 255]
                            || preview.rgba[360..364] != [0, 0, 255, 255]
                        {
                            return false;
                        }
                        match phase {
                            0 => view.active == 101,
                            1 => items(&view.snapshot.state, "items")
                                .iter()
                                .any(|i| number(i, "id") == 101 && text(i, "text") == "g.png"),
                            _ => false,
                        }
                    })
                    .unwrap();
                if send {
                    let keys: &[&str] = if phase == 0 {
                        &["ctrl-a", "g", ".", "p", "n", "g"]
                    } else {
                        &["enter"]
                    };
                    cx.update_window(handle.into(), |_, window, cx| {
                        for key in keys {
                            window.dispatch_keystroke(Keystroke::parse(key).unwrap(), cx);
                        }
                    })
                    .unwrap();
                    phase += 1;
                }
            }
        })
        .detach();
    });
    assert!(passed.load(Ordering::SeqCst));
}
