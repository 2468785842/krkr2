use anyhow::Result;
use launcher_core::*;
use serde_json::json;
use std::{fs, sync::atomic::AtomicBool};
#[test]
fn lock_defaults_and_recovery() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let root = tmp.path();
    let main = root.join("library.json");
    let backup = root.join("library.json.bak");
    let id = Id::new_v4();
    fs::write(
        &main,
        json!({"version":1,"games":[{"path":root,"id":id}]}).to_string(),
    )?;
    let mut disk = JsonStorage::open(root.into())?;
    assert!(JsonStorage::open(root.into()).is_err());
    let mut lib = disk.load()?;
    assert!(!lib.games[0].favorite);
    lib.games[0].favorite = true;
    disk.save(&lib)?;
    assert_eq!(disk.load()?.favorites().len(), 1);
    fs::write(&main, "{")?;
    assert!(!disk.load()?.games[0].favorite);
    let good = fs::read(&backup)?;
    disk.save(&lib)?;
    assert_eq!(good, fs::read(&backup)?);
    fs::write(&main, r#"{"version":2}"#)?;
    assert!(disk.save(&lib).is_err());
    fs::write(&main, "{")?;
    fs::write(&backup, "[")?;
    assert!(disk.save(&lib).is_err());
    assert_eq!(fs::read(&main)?, b"{");
    assert_eq!(fs::read(&backup)?, b"[");
    Ok(())
}
#[test]
fn identity_and_priority() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let id = Id::new_v4();
    let mut lib: GameLibrary = serde_json::from_value(
        json!({"version":1,"games":[{"id":id,"path":tmp.path(),"title":{"custom":"Choice","runtime":"Runtime","detected":"Static"}}]}),
    )?;
    assert_eq!(lib.search("CHOICE").len(), 1);
    lib.games[0].title.custom = None;
    assert_eq!(lib.games[0].display_title(), "Runtime");
    lib.games[0].title.runtime = None;
    assert_eq!(lib.games[0].display_title(), "Static");
    lib.games.push(lib.games[0].clone());
    let mut disk = JsonStorage::open(tmp.path().into())?;
    assert!(disk.save(&lib).is_err());
    Ok(())
}
#[test]
fn folder_removal_and_exclusions_retain_history() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let parent = tmp.path().join("source");
    let nested = parent.join("nested");
    fs::create_dir_all(&nested)?;
    let a = Id::new_v4();
    let b = Id::new_v4();
    fs::write(
        tmp.path().join("library.json"),
        json!({
            "version":1,"folders":[parent,nested],"games":[
                {"id":a,"path":parent,"favorite":true,"last_played":1},
                {"id":b,"path":nested,"favorite":true,"last_played":2}
            ]
        })
        .to_string(),
    )?;
    let mut store = Store::open(tmp.path().into(), std::env::current_exe()?)?;
    store.edit(b, |g| g.excluded = true)?;
    assert_eq!(store.library().recent()[0].id, a);
    store.forget_folder(0)?;
    assert!(store.library().favorites().is_empty());
    store.edit(b, |g| g.excluded = false)?;
    assert_eq!(store.library().recent()[0].id, b);
    assert_eq!(store.library().favorites()[0].id, b);
    assert!(parent.is_dir());
    assert_eq!(store.library().games[0].last_played, Some(1));
    Ok(())
}
#[test]
fn interrupted_run_and_cancel() -> Result<()> {
    let tmp = tempfile::tempdir()?;
    let id = Id::new_v4();
    let path = tmp.path();
    fs::write(path.join("library.json"),json!({"version":1,"games":[{"path":path,"id":id,"last_status":"running","history":[{"status":"running"}]}]}).to_string())?;
    let mut store = Store::open(path.into(), std::env::current_exe()?)?;
    assert_eq!(store.library().games[0].history[0]["status"], "interrupted");
    let initial = fs::read(path.join("library.json"))?;
    assert!(
        store
            .scan(path, false, false, &AtomicBool::new(true), |_, _| {})
            .is_err()
    );
    assert_eq!(initial, fs::read(path.join("library.json"))?);
    Ok(())
}

#[test]
#[ignore = "set KRKR_ENGINE to the absolute desktop engine path; opens a synthetic window"]
fn desktop_menu_session() -> Result<()> {
    let engine = std::path::PathBuf::from(std::env::var_os("KRKR_ENGINE").unwrap());
    let tmp = tempfile::tempdir()?;
    let game = tmp.path().join("sample");
    fs::create_dir_all(&game)?;
    let fixture = include_bytes!("../../../tests/smoke/repros/fixtures/menu-item/startup.tjs");
    // If either the selected target or -startup is lost, the default script
    // will exit before registering a menu.
    fs::write(game.join("startup.tjs"), "System.exit();")?;
    fs::write(game.join("alternate.tjs"), fixture)?;
    let mut store = Store::open(tmp.path().join("library"), engine)?;
    store.scan(&game, false, false, &AtomicBool::new(false), |_, _| {})?;
    let id = store.library().games[0].id;
    let mut options = EngineOptions {
        startup: "alternate.tjs".into(),
        ..Default::default()
    };
    options.values.insert("sr_mode".into(), "lanczos".into());
    store.save_options(Some(id), Some(&options))?;
    let mut session = store.launch(id)?;
    let result = (|| -> Result<()> {
        let mut first = None;
        let mut sent_exit = false;
        let start = std::time::Instant::now();
        while start.elapsed() < std::time::Duration::from_secs(40) {
            if let Some(reason) = store.poll(&mut session)? {
                anyhow::ensure!(sent_exit && reason == "exited", "unexpected exit: {reason}");
                return Ok(());
            }
            let menu = session.menu();
            if let Some(group) = menu.items.first() {
                if first.is_none() {
                    let toggle = group
                        .children
                        .iter()
                        .find(|c| c.caption == "Toggle 0")
                        .unwrap();
                    session.click(&menu, toggle.id)?;
                    first = Some(menu);
                } else if !sent_exit
                    && group
                        .children
                        .iter()
                        .any(|c| c.caption == "Toggle 1" && c.checked)
                {
                    let finish = menu.items.iter().find(|c| c.caption == "Finish").unwrap();
                    anyhow::ensure!(session.click(first.as_deref().unwrap(), finish.id).is_err());
                    session.click(&menu, finish.id)?;
                    sent_exit = true;
                }
            }
            std::thread::sleep(std::time::Duration::from_millis(40));
        }
        anyhow::bail!("menu timeout at {}", session.stage())
    })();
    if result.is_err() {
        let _ = session.stop();
    }
    result
}

#[test]
#[ignore = "set KRKR_ENGINE to the absolute desktop engine path; opens a synthetic window"]
fn offline_desktop() -> Result<()> {
    let engine = std::path::PathBuf::from(std::env::var_os("KRKR_ENGINE").unwrap());
    let temp = tempfile::tempdir()?;
    let library = temp.path().join("launcher-data");
    let root = temp.path().join("fixtures");
    let a = root.join("A");
    let b = root.join("日本語").join("data");
    fs::create_dir_all(&a)?;
    fs::create_dir_all(&b)?;
    fs::write(
        a.join("startup.tjs"),
        r#"
var marker = [1]; marker.saveStruct("script-marker.txt");
global.win = new Window();
win.caption = "Desktop sample";
win.setSize(320, 200);
win.visible = true;
global.root = new Layer(win, null);
root.setSize(320, 200);
root.setImageSize(320, 200);
root.type = ltOpaque;
root.visible = true;
root.colorRect(0,0,320,200,0x006688,255);
global.driver = new Timer(function() { System.exit(); }, "");
driver.interval = 950;
driver.enabled = true;
"#,
    )?;
    fs::write(b.join("startup.tjs"), "System.exit();")?;
    fs::write(b.join("Config.tjs"), r#";System.title = "静的";"#)?;
    let src = b.join("cover.png");
    image::RgbaImage::new(40, 60).save(&src)?;
    image::RgbaImage::new(90, 40).save(b.join("banner.png"))?;
    fs::write(b.join("poster.jpg"), b"invalid")?;
    let mut store = Store::open(library.clone(), engine.clone())?;
    let scan = |s: &mut Store| s.scan(&root, false, false, &AtomicBool::new(false), |_, _| {});
    let start = std::time::Instant::now();
    assert_eq!(scan(&mut store)?, 2);
    eprintln!("first scan {:?}", start.elapsed());
    assert_eq!(store.library().games.len(), 2);
    assert!(!a.join("script-marker.txt").exists());
    assert!(!a.join("savedata").exists());
    let id = store.library().games[0].id;
    let second = store.library().games[1].id;
    assert_eq!(store.library().games[1].display_title(), "静的");
    assert!(store.cover(second).is_file());
    assert!(store.background(second).is_file());
    assert_eq!(store.candidates(second).len(), 2);
    store.set_cover(id, Some(&src))?;
    assert!(store.set_cover(id, Some(&b.join("poster.jpg"))).is_err());
    store.confirm_playable(id, true)?;
    assert_eq!(store.playability(id)?, "已确认可玩");
    store.edit(id, |g| {
        g.title.custom = Some("Custom".into());
        g.favorite = true;
    })?;
    drop(store);
    let mut store = Store::open(library.clone(), engine.clone())?;
    let start = std::time::Instant::now();
    assert_eq!(scan(&mut store)?, 0);
    eprintln!("cached scan {:?}", start.elapsed());
    assert_eq!(store.library().favorites()[0].display_title(), "Custom");
    assert!(store.cover(id).is_file());
    assert_eq!(store.play(id)?, "exited");
    assert!(a.join("script-marker.txt").exists());
    let played = store.library().recent()[0];
    assert_eq!(played.title.runtime.as_deref(), Some("Desktop sample"));
    assert_eq!(played.history[0]["stage"], "first_frame");
    assert_eq!(played.display_title(), "Custom");
    assert_eq!(store.playability(id)?, "版本变化，待重验");
    assert_eq!(store.play(second)?, "exited");
    fs::remove_dir_all(library.join("cache"))?;
    assert_eq!(scan(&mut store)?, 2);
    assert!(store.cover(id).is_file());
    let relocated = root.join("moved");
    fs::rename(&a, &relocated)?;
    store.relocate(id, &relocated)?;
    assert_eq!(scan(&mut store)?, 1);
    assert_eq!(store.library().games[0].id, id);
    store.remove(id)?;
    assert!(relocated.join("startup.tjs").is_file());
    // 压满事件管道及提前关闭读端都不应影响正常退出。
    fs::write(
        b.join("startup.tjs"),
        r#"for(var i=0;i<4500;i++) System.title="Frame "+i+" abcdefghijklmnopqrstuvwxyz"; System.exit();"#,
    )?;
    for close in [true, false] {
        use std::process::{Command, Stdio};
        use wait_timeout::ChildExt;
        let mut child = Command::new(&engine)
            .arg("--game")
            .arg(&b)
            .arg("--launcher-events=stdio")
            .stdout(Stdio::piped())
            .stderr(Stdio::null())
            .spawn()?;
        if close {
            drop(child.stdout.take())
        }
        let Some(exit) = child.wait_timeout(std::time::Duration::from_secs(10))? else {
            let _ = child.kill();
            child.wait()?;
            anyhow::bail!("launcher event output stalled");
        };
        assert!(exit.success(), "{exit}");
    }
    Ok(())
}

#[test]
fn preferences_and_spawn_failure() -> Result<()> {
    let temp = tempfile::tempdir()?;
    let path = temp.path();
    let id = Id::new_v4();
    let engine = path.join("missing");
    fs::write(&engine, b"")?;
    fs::write(
        path.join("library.json"),
        json!({"version":1,"games":[{"id":id,"path":path}]}).to_string(),
    )?;
    let mut store = Store::open(path.into(), engine.clone())?;
    store.set_favorites_only(true)?;
    assert!(store.favorites_only()?);
    fs::remove_file(engine)?;
    assert!(store.play(id).is_err());
    assert_eq!(
        store.library().games[0].history[0]["status"],
        "launch_failed"
    );
    Ok(())
}

#[cfg(unix)]
#[test]
fn cancellation_reaps_probe_and_crash_keeps_frame() -> Result<()> {
    use std::{os::unix::fs::PermissionsExt, sync::atomic::Ordering, time::Duration};
    let temp = tempfile::tempdir()?;
    let root = temp.path();
    let id = Id::new_v4();
    let engine = root.join("fixture");
    let pid = root.join("probe.pid");
    let game = root.join("game");
    fs::create_dir(&game)?;
    fs::write(game.join("startup.tjs"), "")?;
    fs::write(
        root.join("library.json"),
        json!({"version":1,"games":[{"id":id,"path":game}]}).to_string(),
    )?;
    fs::write(
        &engine,
        r#"#!/bin/sh
if [ "$3" = "--probe" ]; then
  echo $$ > "$2/../probe.pid"
  exec sleep 30
fi
echo '{"v":1,"seq":1,"event":"first_frame"}'
dd if=/dev/zero bs=1024 count=512 >&2 2>/dev/null
kill -KILL $$
"#,
    )?;
    fs::set_permissions(&engine, fs::Permissions::from_mode(0o700))?;
    let mut store = Store::open(root.into(), engine)?;
    let cancelled = AtomicBool::new(false);
    std::thread::scope(|scope| {
        scope.spawn(|| {
            // 等待探测替身写完 PID，再触发取消。高负载下首次启动可能超过一秒。
            for _ in 0..500 {
                if fs::read_to_string(&pid).is_ok_and(|s| s.trim().parse::<u32>().is_ok()) {
                    break;
                }
                std::thread::sleep(Duration::from_millis(10));
            }
            cancelled.store(true, Ordering::Relaxed);
        });
        assert!(
            store
                .scan(&game, false, false, &cancelled, |_, _| {})
                .is_err()
        );
    });
    let process = fs::read_to_string(pid)?;
    assert!(
        !std::process::Command::new("kill")
            .args(["-0", process.trim()])
            .output()?
            .status
            .success()
    );
    store.play(id)?;
    let run = &store.library().games[0].history[0];
    assert_eq!(run["stage"], "first_frame");
    assert_eq!(run["status"], "abnormal");
    Ok(())
}

#[cfg(unix)]
#[test]
fn independent_sessions_and_folders() -> Result<()> {
    use std::os::unix::fs::PermissionsExt;
    let tmp = tempfile::tempdir()?;
    let engine = tmp.path().join("mock");
    fs::write(
        &engine,
        r#"#!/bin/sh
if [ "$3" = "--probe" ]; then
  echo '{"v":1,"status":"confirmed","warnings":[],"evidence":[],"metadata":{}}'
else
  exec sleep 8
fi
"#,
    )?;
    fs::set_permissions(&engine, fs::Permissions::from_mode(0o755))?;
    let db = tmp.path().join("db");
    let mut store = Store::open(db.clone(), engine.clone())?;
    for name in ["A", "B"] {
        let path = tmp.path().join(name);
        fs::create_dir(&path)?;
        fs::write(path.join("startup.tjs"), "")?;
        image::RgbImage::new(100, 50).save(path.join("mainmenu.png"))?;
        store.scan(&path, false, false, &AtomicBool::new(false), |_, _| {})?;
        let id = store.library().games.last().unwrap().id;
        assert!(!store.background(id).exists());
        fs::create_dir(path.join("bgimage"))?;
        image::RgbImage::new(80, 50).save(path.join("bgimage/title_bg.png"))?;
        image::RgbImage::new(120, 50).save(path.join("banner.png"))?;
        store.scan(&path, false, false, &AtomicBool::new(false), |_, _| {})?;
        assert_eq!(image::image_dimensions(store.background(id))?, (80, 50));
        assert_eq!(store.background_slots(id), (vec![0, 1], Some(0)));
        assert!(store.select_background(id, 2).is_err());
        store.select_background(id, 1)?;
    }
    drop(store);
    let mut store = Store::open(db, engine)?;
    assert_eq!(store.library().folders.len(), 2);
    let a = store.library().games[0].id;
    let b = store.library().games[1].id;
    assert_eq!(image::image_dimensions(store.background(a))?, (120, 50));
    store.set_background(a, None)?;
    assert_eq!(image::image_dimensions(store.background(a))?, (80, 50));
    let mut first = store.launch(a)?;
    let savedata_a = store.library().games[0].path.join("savedata");
    let savedata_b = store.library().games[1].path.join("savedata");
    assert_eq!(store.latest_log_dir(), Some(savedata_a.clone()));
    assert!(savedata_a.is_dir());
    assert!(store.launch(a).is_err());
    // The second launch owns diagnostics, even if it failed before writing.
    std::thread::sleep(std::time::Duration::from_millis(2));
    let mut second = store.launch(b)?;
    assert_eq!(store.latest_log_dir(), Some(savedata_b.clone()));
    assert!(savedata_b.is_dir());
    for session in [&mut first, &mut second] {
        assert!(store.poll(session)?.is_none());
        session.stop()?;
        let start = std::time::Instant::now();
        while store.poll(session)?.is_none() {
            assert!(start.elapsed().as_secs() < 3);
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
    }
    assert!(
        store
            .library()
            .games
            .iter()
            .all(|g| g.last_status.as_deref() == Some("user_exit"))
    );
    Ok(())
}

#[test]
#[ignore = "set KRKR_ENGINE to a desktop engine path; no window required"]
fn scan_refreshes_known_nested_games() -> Result<()> {
    let engine = fs::canonicalize(std::env::var_os("KRKR_ENGINE").unwrap())?;
    let tmp = tempfile::tempdir()?;
    let mut store = Store::open(tmp.path().join("db"), engine)?;
    let parent = tmp.path().join("parent");
    let child = parent.join("child");
    fs::create_dir_all(&child)?;
    fs::write(child.join("startup.tjs"), b"")?;
    let cancel = AtomicBool::new(false);
    let scan = |s: &mut Store, force| s.scan(&parent, force, false, &cancel, |_, _| {});
    assert_eq!(scan(&mut store, false)?, 1);
    let id = store.library().games[0].id;
    store.edit(id, |g| g.favorite = true)?;

    // The parent now qualifies. Only the previously registered child needs a probe.
    fs::write(parent.join("startup.tjs"), b"")?;
    fs::create_dir(parent.join("other"))?;
    fs::write(parent.join("other/startup.tjs"), b"")?;
    fs::remove_file(child.join("startup.tjs"))?;
    fs::write(child.join("data.xp3"), b"invalid archive")?;
    let calls = scan(&mut store, true)?;
    let game = store.library().games.iter().find(|g| g.id == id).unwrap();
    assert!(game.missing);
    assert_eq!(game.probe["status"], "invalid");
    assert_eq!((calls, store.library().games.len()), (2, 2));

    // A cached parent must not prevent recovery or create a duplicate record.
    fs::write(child.join("startup.tjs"), b"")?;
    assert_eq!(scan(&mut store, false)?, 1);
    let game = store.library().games.iter().find(|g| g.id == id).unwrap();
    assert!(!game.missing && game.favorite);
    assert_eq!(game.probe["status"], "confirmed");
    assert_eq!(scan(&mut store, false)?, 0);
    assert_eq!(scan(&mut store, true)?, 2);
    assert_eq!(store.library().games.len(), 2);
    Ok(())
}

#[test]
#[ignore = "set KRKR_ENGINE to a desktop engine path; no window required"]
fn scan_archive_batch_and_refresh() -> Result<()> {
    fn chunk(tag: &[u8; 4], data: &[u8]) -> Vec<u8> {
        [tag.as_slice(), &(data.len() as u64).to_le_bytes(), data].concat()
    }
    fn archive(entries: &[(&str, &[u8])]) -> Vec<u8> {
        let mut data = Vec::new();
        let mut index = Vec::new();
        for (name, bytes) in entries {
            let size = (bytes.len() as u64).to_le_bytes();
            let mut info = vec![0; 4];
            info.extend(size);
            info.extend(size);
            info.extend((name.encode_utf16().count() as u16).to_le_bytes());
            info.extend(name.encode_utf16().flat_map(u16::to_le_bytes));
            let mut segment = vec![0; 4];
            segment.extend((19 + data.len() as u64).to_le_bytes());
            segment.extend(size);
            segment.extend(size);
            data.extend_from_slice(bytes);
            let file = [chunk(b"info", &info), chunk(b"segm", &segment)].concat();
            index.extend(chunk(b"File", &file));
        }
        let mut result = b"XP3\r\n \n\x1a\x8bg\x01".to_vec();
        result.extend((19 + data.len() as u64).to_le_bytes());
        result.extend(data);
        result.push(0);
        result.extend((index.len() as u64).to_le_bytes());
        result.extend(index);
        result
    }
    let engine = fs::canonicalize(std::env::var_os("KRKR_ENGINE").unwrap())?;
    let tmp = tempfile::tempdir()?;
    let db = tmp.path().join("db");
    let folder = tmp.path().join("folder");
    let parent = folder.join("parent");
    fs::create_dir_all(parent.join("nested"))?;
    fs::write(parent.join("nested/startup.tjs"), b"abc")?;
    let wide = tmp.path().join("wide.png");
    let cover = tmp.path().join("cover.png");
    image::RgbImage::new(80, 40).save(&wide)?;
    image::RgbImage::new(40, 60).save(&cover)?;
    let packed = parent.join("data.xp3");
    fs::write(
        &packed,
        archive(&[
            ("startup.tjs", b"abc"),
            ("title_bg.png", &fs::read(&wide)?),
            ("cover.png", &fs::read(&cover)?),
            ("poster.jpg", b"invalid"),
        ]),
    )?;
    let mut store = Store::open(db.clone(), engine.clone())?;
    let cancel = AtomicBool::new(false);
    let (calls, jobs) = store.scan_deferred(&folder, false, false, &cancel, |_, _| {})?;
    assert_eq!((calls, jobs.len(), store.library().games.len()), (1, 1, 1));
    let id = store.library().games[0].id;
    assert!(store.candidates(id).is_empty());
    // The batch already owns every image. No second read of the XP3 is needed.
    let hidden = parent.join("hidden.bin");
    fs::rename(&packed, &hidden)?;
    for job in jobs {
        job.run(&cancel)?;
    }
    fs::rename(&hidden, &packed)?;
    assert_eq!(store.candidates(id).len(), 2);
    assert_eq!(fs::read(store.cover(id))?, fs::read(&cover)?);
    assert_eq!(fs::read(store.background(id))?, fs::read(&wide)?);
    assert_eq!(image::image_dimensions(store.cover(id))?, (40, 60));
    assert_eq!(image::image_dimensions(store.background(id))?, (80, 40));
    assert_eq!(store.background_slots(id), (vec![0], Some(0)));
    drop(store);
    let mut store = Store::open(db, engine)?;
    let (calls, jobs) = store.scan_deferred(&folder, false, false, &cancel, |_, _| {})?;
    assert_eq!((calls, jobs.len()), (0, 0));
    let (calls, jobs) = store.scan_deferred(&folder, true, false, &cancel, |_, _| {})?;
    assert_eq!((calls, jobs.len()), (1, 1));
    assert!(
        jobs.into_iter()
            .next()
            .unwrap()
            .run(&AtomicBool::new(true))
            .is_err()
    );
    assert_eq!(store.scan(&folder, false, false, &cancel, |_, _| {})?, 1);
    assert_eq!(store.candidates(id).len(), 2);
    fs::remove_file(store.cover(id))?;
    assert_eq!(store.scan(&folder, false, false, &cancel, |_, _| {})?, 1);
    assert!(store.cover(id).is_file());
    // Manual overrides survive automatic cache format changes and cleanup.
    let old = store.cover(id);
    store.set_cover(id, Some(&cover))?;
    image::RgbImage::new(32, 48).save(parent.join("poster.jpg"))?;
    fs::write(&packed, archive(&[("startup.tjs", b"new")]))?;
    assert_eq!(store.scan(&folder, false, false, &cancel, |_, _| {})?, 1);
    assert!(!old.exists());
    assert_eq!(image::image_dimensions(store.cover(id))?, (40, 60));
    assert!(!store.background(id).exists());
    store.set_cover(id, None)?;
    assert_eq!(image::image_dimensions(store.cover(id))?, (32, 48));
    assert_eq!(store.candidates(id).len(), 1);
    // An unconfirmed archive must not suppress its nested game.
    fs::write(&packed, archive(&[("not-startup.txt", b"abc")]))?;
    assert_eq!(store.scan(&folder, false, false, &cancel, |_, _| {})?, 2);
    assert!(
        store
            .library()
            .games
            .iter()
            .any(|g| !g.missing && g.path.ends_with("nested"))
    );
    Ok(())
}
