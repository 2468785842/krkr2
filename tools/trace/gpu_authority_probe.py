#!/usr/bin/env python3
"""GPU 权威改造的传输/回退计数探针——一次运行给出可对比的 JSON。

给定引擎、游戏副本与 `steps` id，按 `--config` 选渲染后端跑一次
`tests/smoke/core/run_steps.py`，再从它落下的 `engine.err.log` 里解析两组
进程退出汇总：

  * `[gpu-stats] summary uploads=… bytes=…MB static=… snapshots=… snapshotUs=…
    readbacks=… readbackKB=… localUploads=…`
  * `[gpu-fallback] summary total=… <kind>=…` 与 `[gpu-fallback] <kind> methods: …`

量的是"图层像素在 CPU/GPU 之间搬了多少次、多少字节，以及哪些绘制没被 GPU
接管"，用来给 GPU 权威改造做改前/改后同口径对比（`uploads`/`readbacks`/
`snapshots` 是主指标，回退分类是覆盖面指标）。同一份 `steps`、同一份副本、
同一台机器、同一后端配置之间才可比；换平台或换后端先重采基线。

配置（`--config`）：

| 取值 | COPY | AUTH | RESIZE | WARP | DROP |
|---|---|---|---|---|---|---|
| `hardware` | `hardware` | 0 | 0 | 0 | 0 | 0 |
| `hardware-copy1` | `hardware` | 1 | 1 | 0 | 0 | 0 |
| `hardware-copy1-resize` | `hardware` | 1 | 1 | 1 | 0 | 0 |

列名对应 `KRKR2_GPU_` 开头的开关：`COPY`=`KRKR2_GPU_COPY`、
`AUTH`=`KRKR2_GPU_AUTHORITY`、`RESIZE`=`KRKR2_GPU_RESIZE_COPY`、
`WARP`=`KRKR2_GPU_WARP_ALPHA`、`DROP`=`KRKR2_GPU_DROP_CPU`；
另加 `KRKR2_GPU_STATS=1`（两类汇总行的打印开关，不设就只有周期性上传行、
没有退出汇总）。t9 之后 `software` 档已删除（GPU 唯一后端），
`AUTH`/`RESIZE`/`WARP`/`DROP` 照样钉死。

**这些开关一律显式赋值，父 shell 的值一个都不继承**：先 pop 再按档位写。
梭口的不是一个开关而是量级——父 shell 里留着 `KRKR2_GPU_RESIZE_COPY=1` 时，
同一份 steps 在 `hardware-copy1` 档会量出 uploadBytes 17880MB / uploads 89316
（而不是 30447MB / 225699），两份"同一档"的数字没法比。所以：
`hardware-copy1` 永远钉 `RESIZE=0`（与 t2 改前基线、t8 验收同口径），
要看打开该开关的收敛效果就用 `hardware-copy1-resize` 这一档显式测。
`AUTH` 显式钉成与 `COPY` 同值：引擎里它默认跟随 `KRKR2_GPU_COPY`，钉住之后
档名与"完成路径是否 GPU 权威"才对得上，父 shell 的 =0/=1 也不会偷偷改语义。

约束（与 `run_steps.py` 同一套副本门禁）：

* 游戏目录必须是带 `smoke-manifest.json` 的**独立副本**，否则拒绝并退 2；
  原始安装目录连测量都不该碰（引擎会把 savedata 写进去）。
* 每次运行前清 `savedata/`（`run_steps.py --purge-savedata`）：存档会让游戏
  直接读档，帧数与上传量都失真。
* 每次运行的输出目录都不同（默认 `out/team/gpu-authority/runs/<时间>-<配置>-<id>`；
  显式 `--output-dir` 指向已存在的非空目录时自动加 `-2`/`-3` 后缀），不复用旧产物。

    python3 tools/trace/gpu_authority_probe.py --engine <krkr2> \
        --game nekopara-vol0 --game-root <副本>/NEKOPARA-Vol.0 \
        --config hardware-copy1 --hash-set hash_mac \
        --output-dir out/team/gpu-authority/baseline/hardware-copy1

量测本身不改判据：`--ignore-steps-failure` 只在"只取计数、不判像素"时放行
steps 判据失败（默认失败即退 1，JSON 仍写出）。

`--merge` 把多份 JSON 汇总成一张 markdown 表（四档基线就是这么出表的）：

    python3 tools/trace/gpu_authority_probe.py --merge <json…> [--markdown-out FILE]

退出码：`0` 量测完成且该配置该有的汇总行都在、steps 判据通过；`1` 量测不完整
（该配置缺 `[gpu-stats] summary` / `[gpu-fallback] summary`）或 steps 判据失败
（JSON 仍会写出，供排查）；`2` 用法/前置条件错误（副本没有清单、游戏目录或
引擎不存在、`steps` id 不认识）。
"""
# Path bootstrap: this file lives in a subdirectory of tools/.
import sys as _sys
import pathlib as _pathlib

import argparse
import datetime
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path

_REPO_ROOT = _pathlib.Path(__file__).resolve().parents[2]
_SMOKE_ROOT = _REPO_ROOT / "tests" / "smoke"
for _sub in ("core",):
    _p = str(_SMOKE_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

from console_io import ensure_utf8_console  # noqa: E402
from private_copy import PRIVATE_COPY_MARKER  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[2]
RUN_STEPS = _SMOKE_ROOT / "core" / "run_steps.py"
GAMES_DIR = _SMOKE_ROOT / "games"
DEFAULT_RUNS_ROOT = REPO_ROOT / "out" / "team" / "gpu-authority" / "runs"

SCHEMA = "gpu-authority-probe/1"
STATS_MARKER = "[gpu-stats] summary "
FALLBACK_MARKER = "[gpu-fallback] summary "
FALLBACK_METHODS_MARKER = "[gpu-fallback] "
TAKEOVER_MARKER = "[gpu] 接管 "

# config -> (renderer, 档位差分环境变量)。KRKR2_GPU_STATS 对所有 config 都开：
# 没有它就既没有 [gpu-stats] summary 也没有 [gpu-fallback] summary（见
# SdlGpu.cpp 的 ArmStatsSummary 与 SdlGpuRenderManager.cpp 的 ArmFallbackSummary）。
#
# 三档分别量"GPU 参与面"的三个台阶；第四档 `hardware-copy1-resize` 是显式
# 打开尺寸变化写时复制的对照档，用来复现 t8 的收敛数字（同一份 steps、同一台
# 机器：copy1 档 uploadBytes 30447MB → resize 档 17880MB，uploads 225699 →
# 89316，差一个量级）。
# t9：GPU 是唯一渲染后端——`software` 档已删除，也不再有 `--renderer` 传参。
# KRKR2_GPU_COPY / KRKR2_GPU_AUTHORITY 在 t5 之后读取即被忽略，保留档名只为
# 与历史报告的数字对照（同一份 steps、同一台机器、同一二进制才可比）。
CONFIGS = {
    "hardware": ({"KRKR2_GPU_COPY": "0"}),
    "hardware-copy1": ({"KRKR2_GPU_COPY": "1"}),
    "hardware-copy1-resize": ({"KRKR2_GPU_COPY": "1",
                               "KRKR2_GPU_RESIZE_COPY": "1"}),
}

# 所有档共同钉死为 0 的开关：它们都改变"整层搬运次数/字节"的量级，父 shell 的
# 值一漏进来量测就不再有可比性（尤其是 KRKR2_GPU_RESIZE_COPY：号称"三轮收敛"
# 的数字只有在它=1 时才成立，而 t2 的改前基线与 t8 的验收都在它=0 下采）。
# KRKR2_GPU_AUTHORITY 在引擎里默认跟随 KRKR2_GPU_COPY，这里按档位显式钉成同值，
# 免得父 shell 的 =0/=1 把"完成路径归属"换掉却不体现在档名上。
PINNED_ZERO = ("KRKR2_GPU_DROP_CPU", "KRKR2_GPU_RESIZE_COPY",
               "KRKR2_GPU_WARP_ALPHA", "KRKR2_GPU_MOTION_STENCIL")
PINNED_SWITCHES = ("KRKR2_GPU_COPY", "KRKR2_GPU_AUTHORITY") + PINNED_ZERO

# 该 config 必须出现的汇总行。GPU 唯一后端，两类汇总行都必须有。
REQUIRED_SUMMARIES = {
    "hardware": (True, True),
    "hardware-copy1": (True, True),
    "hardware-copy1-resize": (True, True),
}


def parse_ints(text):
    """`bytes=611MB` → 611；`readbackKB=1024` → 1024。带未知后缀时返回 None。"""
    for suffix in ("MB", "KB", "us"):
        if text.endswith(suffix):
            text = text[: -len(suffix)]
            break
    try:
        return int(text)
    except ValueError:
        return None


def parse_bucket_list(text):
    """`<16KB:3,16-64KB:1` → {"<16KB": 3, "16-64KB": 1}；形状不认识时返回 {}。"""
    buckets = {}
    for item in text.split(","):
        if not item:
            continue
        name, _, count = item.rpartition(":")
        if not name or parse_ints(count) is None:
            return {}
        buckets[name] = parse_ints(count)
    return buckets


# t28：`[gpu-stats] summary` 末尾的按族字段。族序与引擎的 OpFamily 一致，
# 多出来的是 unknown（数据消费/多族混合/无族上下文）。
FAMILY_ORDER = ("fill", "copy", "alphablend", "sd", "filter", "colormap", "ps",
                "warp", "unknown")
FAMILY_FIELDS = ("fallbackHits", "substitutionReadbacks",
                 "substitutionReadbackBytes", "cpuMutationReuploads",
                 "cpuMutationReuploadBytes")


def parse_family_stats(text):
    """解析 `families=<族>:hits,subRB,subRBBytes,reup,reupBytes;…`（t28）。

    族序固定（见 FAMILY_ORDER），五元组含义：
      * fallbackHits：软件回退**真的落笔**的次数（与 `[gpu-fallback]` 的
        "试过但被拒"不是一个口径，见 tools/trace/README.md）；
      * substitutionReadbacks / …Bytes：被这次回退触发的回读；
      * cpuMutationReuploads / …Bytes：因 CPU 改像素而重传。
    缺字段或格式不对返回 None（老引擎不打印），调用方不能把它当 0。
    """
    if not text:
        return None
    families = {}
    for item in text.split(";"):
        if not item:
            continue
        name, _, numbers = item.partition(":")
        name = name.strip()
        if not name or not numbers:
            return None
        values = [parse_ints(piece) for piece in numbers.split(",")]
        if len(values) != len(FAMILY_FIELDS) or any(v is None for v in values):
            return None
        families[name] = dict(zip(FAMILY_FIELDS, values))
    return families or None


def family_totals(families):
    """把分族计数加成三个总量（与全局 uploads/readbacks 对账用）。"""
    if not families:
        return None
    totals = {field: 0 for field in FAMILY_FIELDS}
    for values in families.values():
        for field in FAMILY_FIELDS:
            totals[field] += values.get(field) or 0
    return totals


def strict_passed(result):
    """允许无回退上下文的 CPU 消费读回，拒绝软件替代、重传或证据缺失。"""
    stats = result["stats"]
    families = stats.get("families") or {}
    return (result["report"]["passed"] is True and
            result["fallback"].get("reported") and
            result["fallback"].get("total") == 0 and
            stats.get("fallbackSyncRequests") == 0 and
            set(families) == set(FAMILY_ORDER) and
            all(values.get(field) == 0
                for name, values in families.items() for field in FAMILY_FIELDS
                if name != "unknown" or not field.startswith("substitution")))


def parse_stats_summary(lines):
    """取最后一条 `[gpu-stats] summary …`，返回口径化的统计；没有则 None。

    引擎在上传/回读计数之外还打印尺寸直方图（`uploadSizes`/`readbackSizes`，
    逗号分隔、不含空格），所以这里能安全按空白切分 token。`bytes=` 只有
    MiB 粒度（引擎自己就按 `uploadBytes/(1024*1024)` 打印），所以 `uploadBytes`
    由 `uploadBytesLoggedMB` 还原，两者一起给，避免把"粒度 1MiB"当成精确字节。
    """
    found = None
    raw = ""
    for line in lines:
        position = line.find(STATS_MARKER)
        if position < 0:
            continue
        tokens = line[position + len(STATS_MARKER):].split()
        fields = {}
        for token in tokens:
            key, separator, value = token.partition("=")
            if not separator:
                continue
            fields[key] = value
        if "uploads" not in fields:
            continue
        found = fields
        # 循环结束后 line/position 会指向最后一行（未必是命中的那行），所以
        # 原始文本必须在这里取。
        raw = line[position + len(STATS_MARKER):].strip()
    if found is None:
        return None
    logged_mb = parse_ints(found.get("bytes", ""))
    stats = {
        "reported": True,
        "uploads": parse_ints(found.get("uploads", "")),
        "uploadBytesLoggedMB": logged_mb,
        "uploadBytes": None if logged_mb is None else logged_mb * 1024 * 1024,
        "static": parse_ints(found.get("static", "")),
        "snapshots": parse_ints(found.get("snapshots", "")),
        "snapshotKB": parse_ints(found.get("snapshotKB", "")),
        "snapshotUs": parse_ints(found.get("snapshotUs", "")),
        "fullSnapshots": parse_ints(found.get("fullSnapshots", "")),
        "fullSnapshotKB": parse_ints(found.get("fullSnapshotKB", "")),
        "snapshotAllocs": parse_ints(found.get("snapshotAllocs", "")),
        "areaHits": parse_ints(found.get("areaHits", "")),
        "areaMisses": parse_ints(found.get("areaMisses", "")),
        "batchDraws": parse_ints(found.get("batchDraws", "")),
        "passStarts": parse_ints(found.get("passStarts", "")),
        "passReuses": parse_ints(found.get("passReuses", "")),
        "pipelineHits": parse_ints(found.get("pipelineHits", "")),
        "pipelineBuilds": parse_ints(found.get("pipelineBuilds", "")),
        "batchSubmits": parse_ints(found.get("batchSubmits", "")),
        "readbacks": parse_ints(found.get("readbacks", "")),
        "readbackKB": parse_ints(found.get("readbackKB", "")),
        "localUploads": parse_ints(found.get("localUploads", "")),
        "presentUploads": parse_ints(found.get("presentUploads", "")),
        "fenceWaits": parse_ints(found.get("fenceWaits", "")),
        "cpuSyncRequests": parse_ints(found.get("cpuSyncRequests", "")),
        "fallbackSyncRequests": parse_ints(found.get("fallbackSyncRequests", "")),
        "localKB": parse_ints(found.get("localKB", "")),
        "uploadSizes": parse_bucket_list(found.get("uploadSizes", "")),
        "readbackSizes": parse_bucket_list(found.get("readbackSizes", "")),
        # 子矩形（脏矩形）搬运的计数。`[gpu-stats] summary` 末尾追加的
        # `rectUploads/rectUploadKB/rectReadbacks/rectReadbackKB` 是 t3 起的口径：
        # 整层搬运次数 = uploads − rectUploads、整层回读次数 = readbacks −
        # rectReadbacks（见 tools/trace/README.md）。老引擎没有这四个字段，
        # 缺字段一律记 None 并在 summary 行里如实标注，不当 0 用。
        "rectUploads": parse_ints(found.get("rectUploads", "")),
        "rectUploadKB": parse_ints(found.get("rectUploadKB", "")),
        "rectReadbacks": parse_ints(found.get("rectReadbacks", "")),
        "rectReadbackKB": parse_ints(found.get("rectReadbackKB", "")),
        # 按族三类指标（t28）。老引擎没有 families= 字段 → None，不当 0 用。
        "families": parse_family_stats(found.get("families", "")),
        "raw": raw,
    }
    rect_uploads = stats["rectUploads"]
    rect_readbacks = stats["rectReadbacks"]
    stats["rectFieldsReported"] = rect_uploads is not None and \
        rect_readbacks is not None and \
        stats["rectUploadKB"] is not None and stats["rectReadbackKB"] is not None
    stats["wholeUploads"] = (None if rect_uploads is None or
                             stats["uploads"] is None
                             else stats["uploads"] - rect_uploads)
    stats["wholeReadbacks"] = (None if rect_readbacks is None or
                               stats["readbacks"] is None
                               else stats["readbacks"] - rect_readbacks)
    stats["familyFieldsReported"] = stats["families"] is not None
    stats["familyTotals"] = family_totals(stats["families"])
    return stats


def parse_fallback_summary(lines):
    """解析 `[gpu-fallback]` 的退出汇总：total、按分类计数、按方法名计数。

    两类行：`summary total=5 areaScale=5` 与 `areaScale methods: Copy=5`。
    方法名可能带空格（`Ps 混合` 之类不在这里，但 `Ps*Blend` 有 `*`），按
    "第一个 `=` 右侧整体是整数"来切，不假设方法名没有特殊字符。
    """
    summary = None
    methods = {}
    for line in lines:
        if line.startswith(FALLBACK_MARKER):
            tokens = line[len(FALLBACK_MARKER):].split()
            by_kind = {}
            total = None
            for token in tokens:
                key, separator, value = token.partition("=")
                if not separator:
                    continue
                number = parse_ints(value)
                if number is None:
                    continue
                if key == "total":
                    total = number
                else:
                    by_kind[key] = number
            summary = {"total": total, "byKind": by_kind}
        elif line.startswith(FALLBACK_METHODS_MARKER):
            position = line.find(" methods: ")
            if position < 0:
                continue
            kind = line[len(FALLBACK_METHODS_MARKER):position].strip()
            entries = {}
            for token in line[position + len(" methods: "):].split():
                name, separator, value = token.rpartition("=")
                number = parse_ints(value) if separator else None
                if not name or number is None:
                    continue
                entries[name] = number
            methods.setdefault(kind, {}).update(entries)
    if summary is None:
        return {"reported": False, "total": None, "byKind": {}, "byMethod": methods}
    summary["reported"] = True
    summary["byMethod"] = methods
    return summary


def parse_takeovers(lines):
    """`[gpu] 接管 <方法名>` 的方法名集合（GPU 真正接管的绘制算子）。"""
    names = set()
    for line in lines:
        position = line.find(TAKEOVER_MARKER)
        if position < 0:
            continue
        rest = line[position + len(TAKEOVER_MARKER):].strip()
        if not rest:
            continue
        # 方法名后面可能跟注释：`CopyColor (1280x720)`、`Copy（重采样 …）`。
        # 取第一个 token 再切掉括号，剩下的才是 iTVPRenderMethod 的名字。
        name = rest.split()[0]
        for separator in ("（", "(", "："):
            name = name.split(separator, 1)[0]
        if name:
            names.add(name.strip())
    return sorted(names)


def read_lines(path):
    try:
        return Path(path).read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return []


def sha256_file(path):
    digest = hashlib.sha256()
    try:
        with open(path, "rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                digest.update(chunk)
    except OSError:
        return None
    return digest.hexdigest()


def git_state():
    """仓库身份：HEAD 提交与未提交改动（基线只对同一份代码有意义）。"""
    def run(*args):
        try:
            return subprocess.run(["git", *args], cwd=REPO_ROOT, text=True,
                                  encoding="utf-8", errors="replace",
                                  capture_output=True, check=False).stdout.strip()
        except OSError:
            return ""

    return {"commit": run("rev-parse", "HEAD"),
            "dirtyPaths": [line for line in run("status", "--porcelain").splitlines()
                           if line.strip()]}


def unique_dir(path):
    """返回一个不与现有产物冲突的目录：已存在且非空就加 `-2`/`-3`… 后缀。"""
    candidate = Path(path)
    if not candidate.exists():
        return candidate
    if candidate.is_dir() and not any(candidate.iterdir()):
        return candidate
    index = 2
    while True:
        alternative = candidate.with_name(f"{candidate.name}-{index}")
        if not alternative.exists():
            return alternative
        if alternative.is_dir() and not any(alternative.iterdir()):
            return alternative
        index += 1


def resolve_engine(engine):
    """接受可执行文件，或 `krkr2.app` 目录（取里面的可执行文件）。"""
    path = Path(engine)
    if path.is_dir():
        for inner in (path / "Contents/MacOS/krkr2", path / "krkr2"):
            if inner.is_file():
                return inner
        candidates = sorted(p for p in path.rglob("krkr2") if p.is_file())
        return candidates[0] if candidates else None
    return path if path.is_file() else None


def load_game_steps(game):
    path = GAMES_DIR / game / "steps.json"
    if not path.is_file():
        return None, None
    try:
        steps = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None, None
    manifest_path = GAMES_DIR / game / "manifest.json"
    manifest = {}
    if manifest_path.is_file():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            manifest = {}
    return steps, manifest


def resolve_game_root(game_root, games_dir, manifest, game):
    """`--game-root` > `--games-dir/<game_dir>` > `$KRKR_GAMES_DIR/<game_dir>`。"""
    if game_root:
        return Path(game_root), "--game-root"
    game_dir = manifest.get("game_dir", game)
    parent = games_dir or os.environ.get("KRKR_GAMES_DIR")
    if not parent:
        return None, ("缺少游戏副本：用 --game-root <含 smoke-manifest.json 的副本> "
                      "或 --games-dir <含 %s 的父目录>" % game_dir)
    return Path(parent) / game_dir, "--games-dir" if games_dir else "KRKR_GAMES_DIR"


def build_environment(config, switches=()):
    """按档位构造引擎环境：量测相关的开关一律**显式**赋值，不继承父 shell。

    先 pop 掉全部量测开关再按档位赋值。漏一个的后果是量级级的：父 shell 里
    留着 `KRKR2_GPU_RESIZE_COPY=1` 时 `hardware-copy1` 的 uploadBytes 会从
    30447MB 掉到 17880MB（uploads 225699→89316），两份"同一档"的数字无法比较。
    t9：GPU 唯一后端，不再有 `software` 档；其余开关照样钉死。
    """
    extra = CONFIGS[config]
    renderer = "hardware"
    env = dict(os.environ)
    for name in (*PINNED_SWITCHES, "KRKR2_GPU_STATS"):
        env.pop(name, None)
    env["KRKR2_GPU_STATS"] = "1"
    for name in PINNED_ZERO:
        env[name] = "0"
    env.update(extra)
    # 完成路径归属默认跟随 GPU_COPY；显式钉成同值，档名与实际行为才对得上。
    env["KRKR2_GPU_AUTHORITY"] = extra.get("KRKR2_GPU_COPY", "0")
    # 覆盖仅影响指定项，保持其余开关不变，便于单变量配对。
    overrides = dict(item.split("=", 1) for item in switches)
    env.update(overrides)
    return renderer, {**extra, **overrides}, env


def record_environment(env):
    """JSON 里要留档的量测开关：钉死值与档位差分都在，事后能核对测的是哪一档。"""
    return {name: env[name] for name in ("KRKR2_GPU_STATS",) + PINNED_SWITCHES
            if name in env}


SWITCH_LABELS = (("KRKR2_GPU_COPY", "COPY"), ("KRKR2_GPU_AUTHORITY", "AUTH"),
                 ("KRKR2_GPU_RESIZE_COPY", "RESIZE"),
                 ("KRKR2_GPU_WARP_ALPHA", "WARP"),
                 ("KRKR2_GPU_DROP_CPU", "DROP"),
                 ("KRKR2_GPU_MOTION_STENCIL", "MOTION_STENCIL"))


def switch_label(probe):
    """`COPY=1 AUTH=1 RESIZE=0 WARP=0 DROP=0`：表格里一眼看出这行是哪一档。"""
    env = probe.get("env", {})
    return " ".join(f"{short}={env.get(name, '—')}"
                    for name, short in SWITCH_LABELS)


def probe(args):
    steps, manifest = load_game_steps(args.game)
    if steps is None:
        print(f"usage: 没有 tests/smoke/games/{args.game}/steps.json，"
              f"--game 要传 steps id", file=sys.stderr)
        return 2
    root, source = resolve_game_root(args.game_root, args.games_dir, manifest, args.game)
    if root is None:
        print(f"usage: {source}", file=sys.stderr)
        return 2
    if not root.is_dir():
        print(f"usage: 游戏副本不存在：{root}（{source}）", file=sys.stderr)
        return 2
    if not (root / PRIVATE_COPY_MARKER).is_file():
        print(f"refused: {root} 不是独立副本（缺 {PRIVATE_COPY_MARKER}）。"
              f"本探针只在 prepare 过的副本上跑：原始安装目录会被写 savedata，"
              f"也没有版本哈希可以确认量的是哪一版；先复制一份带清单的副本再测。",
              file=sys.stderr)
        return 2

    engine = resolve_engine(args.engine)
    if engine is None:
        print(f"usage: 引擎不存在或不是可执行文件：{args.engine}", file=sys.stderr)
        return 2
    renderer, extra_env, env = build_environment(args.config, args.switch)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    if args.output_dir:
        output_dir = unique_dir(args.output_dir)
    else:
        output_dir = unique_dir(DEFAULT_RUNS_ROOT / f"{stamp}-{args.config}-{args.game}")
    output_dir.mkdir(parents=True, exist_ok=True)

    hash_set = args.hash_set
    command = [sys.executable, str(RUN_STEPS), args.game,
               "--engine", str(engine),
               "--game-root", str(root),
               "--output-dir", str(output_dir),
               "--purge-savedata"]
    if hash_set:
        command.extend(["--hash-set", hash_set])
    command.extend(args.engine_arg)

    started_at = datetime.datetime.now().isoformat(timespec="seconds")
    clock = time.monotonic()
    run = subprocess.run(command, env=env, text=True, encoding="utf-8",
                         errors="replace", capture_output=True, check=False)
    duration = time.monotonic() - clock

    (output_dir / "run_steps.stdout.log").write_text(run.stdout, encoding="utf-8")
    (output_dir / "run_steps.stderr.log").write_text(run.stderr, encoding="utf-8")
    (output_dir / "probe-command.json").write_text(json.dumps({
        "command": command,
        "cwd": os.getcwd(),
        "env": record_environment(env),
        "renderer": renderer,
        "config": args.config,
    }, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    lines = read_lines(output_dir / "engine.err.log")
    stats = parse_stats_summary(lines)
    fallback = parse_fallback_summary(lines)
    takeovers = parse_takeovers(lines)
    steps_report = {}
    report_path = output_dir / "steps-report.json"
    if report_path.is_file():
        try:
            steps_report = json.loads(report_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            steps_report = {}

    need_stats, need_fallback = REQUIRED_SUMMARIES[args.config]
    result = {
        "schema": SCHEMA,
        "probe": {
            "config": args.config,
            "renderer": renderer,
            "env": record_environment(env),
            "overrideEnv": extra_env,
            "engine": {"path": str(engine), "sha256": sha256_file(engine)},
            "game": {"stepsId": args.game, "root": str(root), "rootSource": source,
                     "privateCopy": True,
                     "copyManifestSha256": sha256_file(root / PRIVATE_COPY_MARKER)},
            "steps": {"hashSet": hash_set, "seed": steps.get("seed"),
                      "count": len(steps.get("steps", []))},
            "outputDir": str(output_dir),
            "command": command,
            "git": git_state(),
            "startedAt": started_at,
            "durationS": round(duration, 3),
            "runStepsExit": run.returncode,
        },
        "stats": stats or {"reported": False},
        "fallback": fallback,
        "takeovers": takeovers,
        "report": {
            "passed": steps_report.get("passed"),
            "failedSteps": steps_report.get("failed"),
            "savedata": steps_report.get("savedata"),
            "archivesMatched": [entry.get("match")
                                for entry in steps_report.get("archives", [])],
        },
    }
    if args.strict:
        result["strictPassed"] = strict_passed(result)
    probe_path = output_dir / "gpu-authority-probe.json"
    probe_path.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n",
                          encoding="utf-8")

    print(json.dumps(summarize_line(result), ensure_ascii=False))
    print(f"probe: {probe_path}")
    if args.strict and not result["strictPassed"]:
        print("failed: 严格模式要求步骤通过、完整计数、零算子回退和零修改后重传",
              file=sys.stderr)
        return 1
    if stats is None and need_stats:
        print("failed: 该配置该有 [gpu-stats] summary，但日志里没有"
              "（KRKR2_GPU_STATS 没生效，或这次运行一次整层上传都没发生）",
              file=sys.stderr)
        return 1
    if not fallback["reported"] and need_fallback:
        print("failed: 该配置该有 [gpu-fallback] summary，但日志里没有"
              "（回退汇总只在硬件渲染管理器注册且 KRKR2_GPU_STATS=1 时打印）",
              file=sys.stderr)
        return 1
    if steps_report.get("passed") is False and not args.ignore_steps_failure:
        print("failed: steps 判据没通过（JSON 已写出，用 --ignore-steps-failure "
              "只做量测时放行）", file=sys.stderr)
        return 1
    return 0


def summarize_line(result):
    stats = result["stats"]
    fallback = result["fallback"]
    return {
        "config": result["probe"]["config"],
        "switches": switch_label(result["probe"]),
        "stepsId": result["probe"]["game"]["stepsId"],
        "uploads": stats.get("uploads") if stats.get("reported") else None,
        "uploadBytes": stats.get("uploadBytes") if stats.get("reported") else None,
        "readbacks": stats.get("readbacks") if stats.get("reported") else None,
        "readbackKB": stats.get("readbackKB") if stats.get("reported") else None,
        "snapshots": stats.get("snapshots") if stats.get("reported") else None,
        "snapshotUs": stats.get("snapshotUs") if stats.get("reported") else None,
        "presentUploads": stats.get("presentUploads") if stats.get("reported") else None,
        "fenceWaits": stats.get("fenceWaits") if stats.get("reported") else None,
        "cpuSyncRequests": stats.get("cpuSyncRequests") if stats.get("reported") else None,
        "fallbackSyncRequests": stats.get("fallbackSyncRequests") if stats.get("reported") else None,
        "localUploads": stats.get("localUploads") if stats.get("reported") else None,
        # 整层搬运次数与 rect* 原值一起给：验收口径是"整层 = uploads −
        # rectUploads"，缺字段时为 None（下面 note 会如实标注）。
        "wholeUploads": stats.get("wholeUploads") if stats.get("reported") else None,
        "wholeReadbacks": (stats.get("wholeReadbacks")
                           if stats.get("reported") else None),
        "rectUploads": stats.get("rectUploads") if stats.get("reported") else None,
        "rectReadbacks": (stats.get("rectReadbacks")
                          if stats.get("reported") else None),
        # 老探针 JSON 里没有 rect* 字段、也没有这个标志：按"有没有 rectUploads"判，
        # 这样 `--merge` 汇旧 JSON 时同样会如实标注（而不是默认成 True）。
        "rectFieldsReported": (None if not stats.get("reported") else
                               stats.get("rectFieldsReported",
                                         stats.get("rectUploads") is not None)),
        "families": stats.get("families") if stats.get("reported") else None,
        "familyTotals": (stats.get("familyTotals")
                         if stats.get("reported") else None),
        "familyFieldsReported": (None if not stats.get("reported") else
                                 stats.get("familyFieldsReported",
                                           stats.get("families") is not None)),
        "fallbackTotal": fallback.get("total"),
        "fallbackByKind": fallback.get("byKind") or {},
        "takeovers": len(result["takeovers"]),
        "strictPassed": result.get("strictPassed"),
        "stepsPassed": result["report"]["passed"],
        # 老引擎不打印 rect*/families 时不能假装有数：显式标出来，别把 None 当 0。
        "note": _missing_fields_note(stats),
    }


def _missing_fields_note(stats):
    """缺字段的如实标注（None 不当 0）：rect* 与 families 各一句。"""
    if not stats.get("reported"):
        return None
    missing = []
    if not stats.get("rectFieldsReported",
                     stats.get("rectUploads") is not None):
        missing.append("rect* 未上报（引擎/探针版本较旧）")
    if not stats.get("familyFieldsReported",
                     stats.get("families") is not None):
        missing.append("families 未上报（引擎/探针版本较旧）")
    return "；".join(missing) or None


def family_cell(row, limit=3):
    """按族回读/重传的 Top-N 摘要（`族 回读/重传`，按回读数排序）。"""
    families = row.get("families")
    if not families:
        return cell(None)
    entries = [(name, values) for name, values in families.items()
               if (values.get("substitutionReadbacks") or 0) > 0 or
               (values.get("cpuMutationReuploads") or 0) > 0]
    entries.sort(key=lambda item: (
        -(item[1].get("substitutionReadbacks") or 0),
        -(item[1].get("cpuMutationReuploads") or 0), item[0]))
    text = "；".join(
        f"{name} {values.get('substitutionReadbacks') or 0}/"
        f"{values.get('cpuMutationReuploads') or 0}"
        for name, values in entries[:limit])
    return text or cell(None)


def cell(value):
    return "—" if value is None else str(value)


def merge(paths, markdown_out=None):
    """把多份探针 JSON 汇成一张 markdown 表（多档基线出表用）。"""
    ensure_utf8_console()
    results = []
    for path in paths:
        try:
            results.append(json.loads(Path(path).read_text(encoding="utf-8")))
        except (OSError, ValueError) as error:
            print(f"usage: 读不了探针 JSON {path}：{error}", file=sys.stderr)
            return 2
    rows = [summarize_line(item) for item in results]
    # 表按配置的固定顺序出（hardware → hardware-copy1），与命令行/
    # 目录名的字母序无关；同名的重复运行再按输出目录排。
    order = {name: index for index, name in enumerate(CONFIGS)}
    rows.sort(key=lambda row: (order.get(row["config"], len(CONFIGS)), row["config"]))
    header = ("| 配置 | 开关（COPY/AUTH/RESIZE/WARP/DROP） | steps | uploads | "
              "uploadMB | 整层上传 | readbacks | readbackKB | 整层回读 | "
              "按族回读/重传（Top3） | snapshots | snapshotUs | localUploads | "
              "回退合计 | 回退分类 | 接管算子 | 备注 |")
    separator = "|" + "---|" * 16
    lines = [header, separator]
    for row in rows:
        kinds = "，".join(f"{name}={count}"
                          for name, count in sorted(row["fallbackByKind"].items()))
        upload_mb = (None if row["uploadBytes"] is None
                     else row["uploadBytes"] // (1024 * 1024))
        lines.append("| " + " | ".join([
            row["config"], f"`{row['switches']}`", cell(row["stepsId"]),
            cell(row["uploads"]),
            cell(upload_mb), cell(row["wholeUploads"]),
            cell(row["readbacks"]), cell(row["readbackKB"]),
            cell(row["wholeReadbacks"]), family_cell(row),
            cell(row["snapshots"]), cell(row["snapshotUs"]),
            cell(row["localUploads"]), cell(row["fallbackTotal"]),
            kinds or "—", cell(row["takeovers"]), cell(row["note"]),
        ]) + " |")
    text = "\n".join(lines)
    print(text)
    if markdown_out:
        Path(markdown_out).parent.mkdir(parents=True, exist_ok=True)
        Path(markdown_out).write_text(text + "\n", encoding="utf-8")
    return 0


def built_parser():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--engine", default=None,
                        help="krkr2 可执行文件（也可给 krkr2.app 目录）")
    parser.add_argument("--game", default=None,
                        help="steps id，对应 tests/smoke/games/<id>/")
    parser.add_argument("--game-root", default=None,
                        help="游戏独立副本目录（必须含 smoke-manifest.json）")
    parser.add_argument("--games-dir", default=None,
                        help="含 <game_dir> 的父目录；缺省读 $KRKR_GAMES_DIR")
    parser.add_argument("--config", choices=tuple(CONFIGS), default="hardware",
                        help="hardware（KRKR2_GPU_COPY=0）| "
                             "hardware-copy1（=1）；默认 hardware")
    parser.add_argument("--strict", action="store_true",
                        help="校验硬件路径的零回退和零修改后重传，缺计数则失败")
    parser.add_argument("--switch", action="append", default=[], metavar="KEY=0|1",
                        choices=[f"{key}={value}" for key in PINNED_SWITCHES
                                 for value in (0, 1)],
                        help="单独覆盖一个 KRKR2_GPU_* 量测开关，可重复；最终值见 env")
    parser.add_argument("--hash-set", default=None,
                        help="检查点用 steps.json 里的哪个黄金字段（默认 run_steps "
                             "的 hash；macOS 选 hash_mac，GPU 接管档选 hash_gpu）")
    parser.add_argument("--output-dir", default=None,
                        help="输出目录；已存在且非空时自动加 -2/-3 后缀，不复用旧产物")
    parser.add_argument("--engine-arg", action="append", default=[], metavar="ARG",
                        help="附加给引擎的参数（可重复）")
    parser.add_argument("--ignore-steps-failure", action="store_true",
                        help="steps 判据失败也退 0（只做量测时用）")
    parser.add_argument("--merge", nargs="+", default=None, metavar="JSON",
                        help="把多份探针 JSON 汇成 markdown 表")
    parser.add_argument("--markdown-out", default=None,
                        help="配合 --merge：把表另存到文件")
    return parser


def main():
    ensure_utf8_console()
    parser = built_parser()
    args = parser.parse_args()
    if args.merge:
        return merge(args.merge, args.markdown_out)
    missing = [name for name in ("engine", "game") if not getattr(args, name)]
    if missing:
        parser.error("缺少 --" + " / --".join(missing))
    return probe(args)


if __name__ == "__main__":
    raise SystemExit(main())
