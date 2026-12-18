use std::{
    env,
    path::{Path, PathBuf},
    process::Command,
};

fn cmake(root: &Path, args: &[&str]) {
    let status = Command::new("cmake")
        .current_dir(root)
        .args(args)
        .status()
        .expect("无法运行 cmake，请检查 PATH");
    assert!(status.success(), "cmake {} 失败 ({status})", args.join(" "));
}

fn watch(path: &Path) {
    println!("cargo:rerun-if-changed={}", path.display());
}

fn main() {
    watch(Path::new("build.rs"));
    println!("cargo:rerun-if-env-changed=KRKR2_SKIP_ENGINE_BUILD");
    if env::var_os("KRKR2_SKIP_ENGINE_BUILD").as_deref() == Some("1".as_ref()) {
        return;
    }

    let package = PathBuf::from(env::var_os("CARGO_MANIFEST_DIR").unwrap());
    let root = package.parent().unwrap().parent().unwrap();
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap();
    let profile = env::var("PROFILE").unwrap();
    let preset = format!("{os}-{profile}");
    assert!(
        matches!(os.as_str(), "macos" | "linux" | "windows")
            && env::var("HOST") == env::var("TARGET"),
        "启动器自动构建仅支持本机桌面预设，使用外部引擎请设置 KRKR2_SKIP_ENGINE_BUILD=1"
    );
    println!("cargo:rerun-if-env-changed=VCPKG_ROOT");
    for input in [
        "CMakeLists.txt",
        "CMakePresets.json",
        "cmake",
        "cpp",
        "external/Ciallang",
        "vcpkg",
        "vcpkg.json",
        "vcpkg-configuration.json",
    ] {
        watch(&root.join(input));
    }
    watch(&root.join("platforms").join(&os));

    let build = root.join("out").join(&os).join(&profile);
    let cache = build.join("CMakeCache.txt");
    watch(&cache);
    if !build.join("build.ninja").exists()
        || !std::fs::read_to_string(&cache)
            .is_ok_and(|s| s.lines().any(|line| line == "KRKR2_BUILD_APP:BOOL=ON"))
    {
        cmake(root, &["--preset", &preset, "-DKRKR2_BUILD_APP=ON"]);
    }
    cmake(root, &["--build", "--preset", &preset, "--target", "krkr2"]);

    let binary = build.join("bin/krkr2").join(match os.as_str() {
        "macos" => "krkr2.app/Contents/MacOS/krkr2",
        "windows" => "krkr2.exe",
        _ => "krkr2",
    });
    // Cargo 的 OUT_DIR 是 <实际配置目录>/build/<包名与哈希>/out。
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    let dest = out
        .ancestors()
        .nth(3)
        .unwrap()
        .join(binary.file_name().unwrap());
    assert!(!dest.is_symlink(), "拒绝覆盖符号链接 {}", dest.display());
    cmake(
        root,
        &[
            "-E",
            "copy_if_different",
            binary.to_str().unwrap(),
            dest.to_str().unwrap(),
        ],
    );
    watch(&binary);
    watch(&dest);
}
