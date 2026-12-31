use std::{
    env, fs,
    path::{Path, PathBuf},
    process::{Command, Stdio},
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

fn find_python() -> String {
    for key in ["KRKR2_PYTHON", "PYTHON"] {
        if let Ok(value) = env::var(key) {
            let value = value.trim();
            if !value.is_empty() {
                return value.to_string();
            }
        }
    }
    for candidate in ["python3", "python"] {
        if Command::new(candidate)
            .arg("--version")
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::null())
            .status()
            .is_ok_and(|status| status.success())
        {
            return candidate.to_string();
        }
    }
    panic!("未找到 Python，请安装 python3 或 python 并加入 PATH");
}

fn emit_version(root: &Path, out: &Path) {
    watch(&root.join("vcpkg.json"));
    watch(&root.join("tools").join("generate_version.py"));
    println!("cargo:rerun-if-env-changed=KRKR2_PYTHON");
    println!("cargo:rerun-if-env-changed=PYTHON");

    let script = root.join("tools").join("generate_version.py");
    if !script.is_file() {
        panic!("无法生成版本信息：缺少 {}", script.display());
    }
    let python = find_python();
    let dir = out.join("version-metadata");
    fs::create_dir_all(&dir)
        .unwrap_or_else(|error| panic!("无法创建版本生成目录 {}: {error}", dir.display()));

    let generation = Command::new(&python)
        .arg("-B")
        .arg(&script)
        .arg("--output-dir")
        .arg(&dir)
        .output()
        .unwrap_or_else(|error| panic!("无法运行 Python ({python}): {error}"));
    if !generation.status.success() {
        panic!(
            "tools/generate_version.py 生成版本信息失败 ({}):\n{}{}",
            generation.status,
            String::from_utf8_lossy(&generation.stdout),
            String::from_utf8_lossy(&generation.stderr),
        );
    }

    let json_path = dir.join("version.json");
    if !json_path.is_file() {
        panic!("版本生成结果不存在: {}", json_path.display());
    }

    let emit_script = r#"
import json
import sys

with open(sys.argv[1], encoding="utf-8") as handle:
    data = json.load(handle)

for name, key in (
    ("KRKR2_PRODUCT_VERSION", "version"),
    ("KRKR2_VERSION_TAG", "tag"),
    ("KRKR2_VERSION_CHANNEL", "channel"),
    ("KRKR2_VERSION_CODE", "version_code"),
):
    print(f"cargo:rustc-env={name}={data[key]}")
"#;
    let emitted = Command::new(&python)
        .arg("-c")
        .arg(emit_script)
        .arg(&json_path)
        .output()
        .unwrap_or_else(|error| panic!("无法运行 Python json.load ({python}): {error}"));
    if !emitted.status.success() {
        panic!(
            "读取版本信息 {} 失败 ({}):\n{}",
            json_path.display(),
            emitted.status,
            String::from_utf8_lossy(&emitted.stderr)
        );
    }
    print!("{}", String::from_utf8_lossy(&emitted.stdout));
}

fn main() {
    watch(Path::new("build.rs"));
    println!("cargo:rerun-if-env-changed=KRKR2_SKIP_ENGINE_BUILD");

    let package = PathBuf::from(env::var_os("CARGO_MANIFEST_DIR").unwrap());
    let root = package.parent().unwrap().parent().unwrap();
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    emit_version(root, &out);
    let os = env::var("CARGO_CFG_TARGET_OS").unwrap();
    if os == "windows" {
        watch(Path::new("launcher.rc"));
        watch(&root.join("platforms/windows/res/game.ico"));
        embed_resource::compile("launcher.rc", embed_resource::NONE)
            .manifest_required()
            .expect("无法嵌入 Windows 启动器图标");
    }
    if env::var_os("KRKR2_SKIP_ENGINE_BUILD").as_deref() == Some("1".as_ref()) {
        return;
    }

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
        || !fs::read_to_string(&cache)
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
    // Cargo 使用 build/<包名-哈希>/out 或 build/<包名>/<哈希>/out。
    // 从 build 目录定位启动器，避免新引擎被拷进 build 后继续调用旧探针。
    let dest = out
        .ancestors()
        .find(|dir| dir.file_name().is_some_and(|name| name == "build"))
        .and_then(Path::parent)
        .expect("无法从 Cargo OUT_DIR 定位启动器目录")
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
