"""把外部参考资料下载到本地缓存 .docs-cache/（不进 git），供 skills/ 按需读取。

用法（仓库根目录执行）：
    python tools/fetch-docs.py                 # 下载/更新全部
    python tools/fetch-docs.py --list          # 只列出清单与本地状态
    python tools/fetch-docs.py --only kag3     # 只更新一个条目（可重复）
    python tools/fetch-docs.py --refresh       # 删除后重新获取

约束（对应任务书 §1.5）：
- 第三方文档与源码不进仓库：全部落在 .docs-cache/，该目录在 .gitignore。
- 只下载、不改写、不生成派生文件；skills/ 里只写"读哪个缓存文件"和提炼的要点。
- 仓库用 git clone --depth 1（krkrz/krkr2doc 本身就是 krkrz.github.io/krkr2doc
  的源，约 800 个文件，直接克隆比逐页抓取简单且可重复）。
- KAGEX 文档没有公开源码仓库，只保存入口页与目录页，正文按需用 web_fetch 读取。
"""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".docs-cache"

# 输出含中文；Windows 的 cp1252 控制台上不重配编码会抛 UnicodeEncodeError。
sys.path.insert(0, str(ROOT / "tools" / "game-smoke" / "core"))
from console_io import ensure_utf8_console  # noqa: E402

# key → (仓库 URL, 缓存子目录, 说明, 是否只取树不取 blob)
REPOS = {
    "krkr2doc": (
        "https://github.com/krkrz/krkr2doc",
        "krkr2doc",
        "吉里吉里2 文档镜像（TJS2 / 内置类 / KAG3 手册，日文原版）；"
        "正文在 docs/tjs2doc、docs/kr2doc、docs/kag3doc",
        False,
    ),
    "documents": (
        "https://github.com/krkrz/documents",
        "krkrz-docs",
        "吉里吉里Z 文档源码（krkrz.github.io/documents）",
        False,
    ),
    "kag3": (
        "https://github.com/krkrz/kag3",
        "kag3",
        "KAG3 for Z：系统脚本在 data/system/（MainWindow.tjs、Conductor.tjs 等）",
        False,
    ),
    "Krkr2Compat": (
        "https://github.com/krkrz/Krkr2Compat",
        "Krkr2Compat",
        "krkr2 脚本在 Z 上的兼容层，对应行为差异",
        False,
    ),
    "SamplePlugin": (
        "https://github.com/krkrz/SamplePlugin",
        "SamplePlugin",
        "官方插件示例（V2Link / ncbind 用法）",
        False,
    ),
    "krkrsdl2": (
        "https://github.com/krkrsdl2/krkrsdl2",
        "krkrsdl2",
        "SDL2 重实现，与本仓库最接近的对照实现",
        False,
    ),
    # 完整克隆约 97MB，本机网络在 pack 传输中途反复断开；只取提交与树
    # （约 0.5MB）。源码在 kirikiri2/branches/2.32stable/kirikiri2/src/core/，
    # 按需读取：git -C .docs-cache/krkr2-upstream show HEAD:<路径>
    "krkr2": (
        "https://github.com/krkrz/krkr2",
        "krkr2-upstream",
        "krkr2 旧源码（冻结）；只缓存提交与树，文件用 git show 按需读取",
        True,
    ),
}

# 只保存入口页的站点：URL → (缓存文件名, 说明)
PAGES = {
    "kagex": (
        "https://biscrat.com/krkr/docs/kagex/contents/menu.html",
        "kagex/menu.html",
        "KAGEX 文档目录页（无公开源码仓库，正文按需联网读取）",
    ),
    "kagex-en": (
        "https://krkren.github.io/documents/",
        "krkrz-docs-en/index.html",
        "吉里吉里Z 英文翻译版入口",
    ),
}

# 已由 git submodule 管理、无需重复下载的仓库，仅供 --list 提示
SUBMODULES = {
    "krkrz": "external/krkrz（KiriKiri Z 源码，结构体布局与函数签名以此为准）",
    "Ciallang": "external/Ciallang（新脚本后端）",
}


def run_git(args, cwd=None):
    result = subprocess.run(
        ["git", *args], cwd=cwd, text=True, capture_output=True, encoding="utf-8",
        errors="replace",
    )
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip() or result.stdout.strip())
    return result.stdout


def fetch_repo(key, refresh):
    url, sub, _, blobless = REPOS[key]
    target = CACHE / sub
    if refresh and target.exists():
        shutil.rmtree(target)
    # 中断的克隆不会留下 .git，按"未缓存"处理，先清掉残留目录
    if target.exists() and not (target / ".git").exists():
        shutil.rmtree(target)
    if (target / ".git").exists():
        run_git(["-C", str(target), "pull", "--ff-only", "--depth", "1"])
        return "updated"
    if blobless:
        run_git(["clone", "--quiet", "--depth", "1", "--filter=blob:none",
                 "--no-checkout", url, str(target)])
        return "cloned (tree only)"
    run_git(["clone", "--quiet", "--depth", "1", url, str(target)])
    return "cloned"


def fetch_page(key, refresh):
    import urllib.request

    url, rel, _ = PAGES[key]
    target = CACHE / rel
    if target.exists() and not refresh:
        return "present"
    request = urllib.request.Request(url, headers={"User-Agent": "krkr2-fetch-docs"})
    with urllib.request.urlopen(request, timeout=60) as response:
        data = response.read()
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    return "downloaded"


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--list", action="store_true", help="只列出清单与本地状态")
    parser.add_argument("--only", action="append", default=[],
                        choices=sorted([*REPOS, *PAGES]),
                        help="只处理指定条目，可重复")
    parser.add_argument("--refresh", action="store_true",
                        help="删除已缓存的条目后重新获取")
    args = parser.parse_args(argv)

    selected = args.only or list(REPOS) + list(PAGES)
    failed = []
    if args.list:
        print(f"缓存目录：{CACHE}（相对仓库根）")
    else:
        CACHE.mkdir(exist_ok=True)

    for key in selected:
        if key in REPOS:
            desc = REPOS[key][2]
            cached = (CACHE / REPOS[key][1] / ".git").exists()
            state = "present" if cached else "missing"
            # 已缓存也要 pull，否则"一键拉取"永远停在首次下载的版本
            if not args.list:
                try:
                    state = fetch_repo(key, args.refresh)
                except (RuntimeError, OSError) as error:
                    failed.append((key, str(error)))
                    state = f"FAILED: {error}"
        else:
            desc = PAGES[key][2]
            state = "present" if (CACHE / PAGES[key][1]).exists() else "missing"
            if not args.list and (state == "missing" or args.refresh):
                try:
                    state = fetch_page(key, args.refresh)
                except Exception as error:  # network errors vary by platform
                    failed.append((key, str(error)))
                    state = f"FAILED: {error}"
        print(f"{key:12} {state:12} {desc}")

    if not args.only:
        for key, desc in SUBMODULES.items():
            print(f"{key:12} {'submodule':12} {desc}")

    if failed:
        for key, error in failed:
            print(f"失败 {key}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    ensure_utf8_console()
    sys.exit(main())
