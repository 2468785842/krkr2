#!/usr/bin/env python3
"""Launch the original KiriKiri exe under Frida and collect JSONL events.

The baseline is the commercial exe (SabbatOfTheWitch.exe), not krkr2. Everything
this script writes goes to out/; the working copy of the game is hashed before
and after each run so an accidental write to the game directory is visible.

Usage:
    python tools/reference-exe/frida/run.py --script m0_locale.js --out out/m0a.jsonl
    python tools/reference-exe/frida/run.py --script m0_locale.js --script m0_open.js \
        --out out/m0_open.jsonl --duration 40 --child-gating
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import queue
import struct
import sys
import shutil
import threading
import time
import traceback
from concurrent.futures import ThreadPoolExecutor
from ctypes import wintypes
from pathlib import Path

try:
    import frida
except ImportError:
    sys.exit("frida is not installed: pip install frida frida-tools")

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
DEFAULT_EXE = REPO / "out" / "game-copy" / "SabbatOfTheWitch.exe"

# --- window inspection -------------------------------------------------------

user32 = ctypes.WinDLL("user32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


def _title(hwnd: int) -> tuple[str, str]:
    n = user32.GetWindowTextLengthW(hwnd)
    buf = ctypes.create_unicode_buffer(n + 2)
    user32.GetWindowTextW(hwnd, buf, n + 1)
    cls = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, cls, 255)
    return cls.value, buf.value


def windows_of(pid: int) -> list[tuple[int, str, str, bool]]:
    found: list[tuple[int, str, str, bool]] = []

    def cb(hwnd, _lparam):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            cls, title = _title(hwnd)
            found.append((hwnd, cls, title, bool(user32.IsWindowVisible(hwnd))))
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found


def device_alive(device, pid: int) -> bool:
    try:
        device.get_process(pid)
        return True
    except Exception:  # noqa: BLE001
        return False

# --- run hygiene -------------------------------------------------------------

DUMP_PATTERNS = ("Kirikiri", ".dmp", "hwexcept.log")


def restore_savedata(cwd: Path, snapshot: Path) -> None:
    """Mirror the pristine savedata/ back before a run: the engine rewrites
    .ksd/.cfu/savecheck there, which is what made earlier runs behave
    differently from each other."""
    target = cwd / "savedata"
    if target.exists():
        shutil.rmtree(target)
    shutil.copytree(snapshot, target)
    print(f"[hygiene] restored {target} from {snapshot}", flush=True)


def ignored_for_hash(rel: str) -> bool:
    name = rel.rsplit("\\", 1)[-1].rsplit("/", 1)[-1]
    return name.startswith("Kirikiri") or name.endswith(".dmp") or name == "hwexcept.log"


def close_window(pid: int) -> bool:
    """Ask the game to close the way a user would, instead of killing it."""
    for hwnd, cls, _title, _visible in windows_of(pid):
        if cls == "TVPMainWindow":
            user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE
            return True
    return False


def press_key(pids: list[int], vk: int) -> bool:
    """Post a key press to the game's main window so it advances without a user."""
    for pid in list(pids):
        for hwnd, cls, _title, _visible in windows_of(pid):
            if cls == "TVPMainWindow":
                user32.PostMessageW(hwnd, 0x0100, vk, 0)  # WM_KEYDOWN
                time.sleep(0.03)
                user32.PostMessageW(hwnd, 0x0101, vk, 0)  # WM_KEYUP
                return True
    return False


def start_key_schedule(runner, spec: str, t0: float) -> threading.Thread | None:
    """spec: "12:13,16:13" = at 12s and 16s after start, post VK 13 (Enter)."""
    if not spec:
        return None
    events: list[tuple[float, int]] = []
    for part in spec.split(","):
        if not part.strip():
            continue
        sec, _, vk = part.partition(":")
        events.append((t0 + float(sec), int(vk, 0)))

    def run() -> None:
        for when, vk in events:
            while time.time() < when and not runner.stop.is_set():
                time.sleep(0.05)
            if runner.stop.is_set():
                return
            ok = press_key(runner.sessions, vk)
            runner.log(f"[keys] vk={vk:#x} -> {'sent' if ok else 'no window'}")

    thread = threading.Thread(target=run, daemon=True)
    thread.start()
    return thread


# --- hashing -----------------------------------------------------------------


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def hash_tree(root: Path) -> dict[str, tuple[int, str]]:
    files = [p for p in root.rglob("*") if p.is_file()]
    out: dict[str, tuple[int, str]] = {}

    def work(p: Path):
        rel = str(p.relative_to(root))
        try:
            return rel, (p.stat().st_size, sha256_file(p))
        except OSError as exc:
            return rel, (-1, f"error:{exc}")

    workers = min(16, (os.cpu_count() or 4) * 2)
    with ThreadPoolExecutor(max_workers=workers) as pool:
        for rel, val in pool.map(work, files):
            out[rel] = val
    return out


def write_manifest(path: Path, tree: dict[str, tuple[int, str]]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        for rel in sorted(tree):
            size, digest = tree[rel]
            f.write(f"{digest}  {size:>12}  {rel}\n")


def diff_tree(before: dict, after: dict) -> list[str]:
    lines = []
    for rel in sorted(set(before) | set(after)):
        b = before.get(rel)
        a = after.get(rel)
        if b == a:
            continue
        if b is None:
            lines.append(f"added    {rel}")
        elif a is None:
            lines.append(f"removed  {rel}")
        else:
            lines.append(f"changed  {rel}  {b[1][:12]} -> {a[1][:12]}  ({b[0]} -> {a[0]} bytes)")
    return lines


def file_url(path: Path) -> str:
    """KiriKiri local storage name, matching what the engine prints itself:
    D:\\a\\b.ks -> file://./d/a/b.ks"""
    p = path.as_posix().lower()
    if len(p) > 1 and p[1] == ":":
        p = p[0] + p[2:]
    return "file://./" + p.lstrip("/")


def scan_overlay(root: Path) -> dict:
    """Map storage names to local file URLs for the agents.

    Both the path relative to the overlay root and the bare file name are keys,
    so `scenario/first.ks` and `first.ks` both resolve."""
    mapping: dict[str, str] = {}
    if not root.is_dir():
        return mapping
    for p in sorted(root.rglob("*")):
        if not p.is_file() or p.name == ".gitignore":
            continue
        url = file_url(p.resolve())
        mapping[p.relative_to(root).as_posix()] = url
        mapping[p.name] = url
    return mapping


# --- event sink --------------------------------------------------------------


class JsonlSink:
    def __init__(self, path: Path, marker_text: str = "", wait_for: str = ""):
        self.path = path
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self.f = open(path, "w", encoding="utf-8", newline="\n")
        self.n = 0
        self.lock = threading.Lock()
        self.marker_text = marker_text.lower()
        self.marker_path = path.with_name(path.stem + ".marker.txt")
        self.wait_for = wait_for.lower()
        self.wait_for_hit = False

    def write(self, event: dict) -> None:
        with self.lock:
            self.n += 1
            rec = {"n": self.n}
            rec.update(event)
            line = json.dumps(rec, ensure_ascii=False)
            self.f.write(line + "\n")
            self.f.flush()
            if rec.get("t") == "script_out" and rec.get("assembled"):
                so = self.path.with_name(self.path.stem + ".script_out.txt")
                so.write_text(str(rec["assembled"]), encoding="utf-8")
            if self.wait_for and self.wait_for in line.lower():
                self.wait_for_hit = True
            if self.marker_text and self.marker_text in line.lower():
                with open(self.marker_path, "a", encoding="utf-8", newline="\n") as m:
                    m.write(line + "\n")

    def close(self) -> None:
        with self.lock:
            self.f.close()


# --- frida plumbing ----------------------------------------------------------


class Runner:
    def __init__(self, args):
        self.args = args
        self.device = frida.get_local_device()
        self.exes: dict[int, Path] = {}
        self.sessions: dict[int, "frida.core.Session"] = {}
        self.stop = threading.Event()
        self.emitted_windows: set[tuple[int, str, str]] = set()
        self.first_window: dict | None = None
        self.exit_events: list[str] = []
        self.scripts: list[Path] = []
        self.loaded: dict[int, list] = {}
        self._child_handler_registered = False
        self.child_q: queue.Queue = queue.Queue()
        self.child_thread: threading.Thread | None = None
        self.t0 = time.time()
        self.sink: JsonlSink | None = None

    def load_script(self, session, script_path: Path, tag: str):
        source = script_path.read_text(encoding="utf-8")
        cfg = {"log": True, "tag": tag, "arch": 32}
        cfg.update(self.args.cfg or {})
        source = f"var __CFG__ = {json.dumps(cfg)};\n" + source
        script = session.create_script(source, name=script_path.name)
        script.on("message", self.on_message)
        script.load()
        return script

    def on_message(self, message, data):
        if message.get("type") == "send":
            payload = message.get("payload") or {}
            kind = payload.get("kind")
            if kind == "ready":
                self.log(f"[ready] {json.dumps(payload, ensure_ascii=False)}")
                return
            if kind == "log":
                self.log(f"[js] {payload.get('msg')}")
                return
            if kind == "frame" and data is not None:
                self.save_frame(int(payload.get("width") or 0), int(payload.get("height") or 0), data)
                return
            if kind == "dump_text":
                self.save_text_dump(payload.get("name") or "dump.txt", payload.get("text") or "")
                return
            if kind == "dump" and data is not None:
                self.save_dump(payload.get("name") or "dump.bin", data)
                return
            self.sink.write(payload)
            return
        if message.get("type") == "error":
            self.log(f"[js-error] {message.get('description')}\n{message.get('stack')}")
            return
        self.log(f"[msg] {message}")

    def save_frame(self, width: int, height: int, data) -> None:
        """Write the engine's raw BGRA backbuffer as a top-down 32-bit BMP."""
        if width <= 0 or height <= 0 or len(data) < width * height * 4:
            self.log(f"[frame] bad payload {width}x{height} bytes={len(data)}")
            return
        out = REPO / "out" / "original_frame.bmp"
        row = width * 4
        header = struct.pack("<2sIHHI", b"BM", 14 + 40 + row * height, 0, 0, 54)
        info = struct.pack(
            "<IiiHHIIiiII", 40, width, -height, 1, 32, 0, row * height, 2835, 2835, 0, 0
        )
        out.parent.mkdir(parents=True, exist_ok=True)
        with open(out, "wb") as f:
            f.write(header)
            f.write(info)
            f.write(bytes(data[: row * height]))
        self.log(f"[frame] {width}x{height} -> {out}")

    def save_text_dump(self, name: str, text: str) -> None:
        safe = name.replace(":", "_").replace("\\\\", "_").replace("/", "_").replace(">", "_")
        out = REPO / "out" / "dump" / safe
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(text, encoding="utf-8")
        self.log(f"[dump] {name} -> {out} ({len(text)} chars)")

    def save_dump(self, name: str, data: bytes) -> None:
        safe = name.replace(":", "_").replace("\\\\", "_").replace("/", "_").replace(">", "_")
        out = REPO / "out" / "dump" / safe
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(bytes(data))
        self.log(f"[dump] {name} -> {out} ({len(data)} bytes)")

    def log(self, text: str) -> None:
        print(f"[+{time.time() - self.t0:6.2f}s] {text}", flush=True)

    def attach(self, pid: int, exe: Path) -> None:
        session = self.device.attach(pid)
        self.sessions[pid] = session
        self.exes[pid] = exe
        if self.args.child_gating:
            session.enable_child_gating()
        session.on("detached", lambda reason, *rest: self.on_detached(pid, reason, rest))

        self.loaded[pid] = []
        for i, sp in enumerate(self.scripts):
            self.loaded[pid].append(self.load_script(session, sp, f"{exe.name}#{i}"))
        if self.args.child_gating and not self._child_handler_registered:
            self._child_handler_registered = True
            self.device.on("child-added", self.on_child_added)

    def on_child_added(self, child, *rest):
        # Attaching here would deadlock: Frida runs this handler on its own
        # callback thread, which device.attach() blocks on. Hand the suspended
        # child to a worker thread instead.
        try:
            self.log(f"[child] pid={child.pid} path={child.path} (queued)")
            self.child_q.put(child)
        except Exception:  # noqa: BLE001
            self.log("[child] handler failed")
            traceback.print_exc()

    def start_child_worker(self) -> None:
        def run():
            while not self.stop.is_set():
                try:
                    child = self.child_q.get(timeout=0.2)
                except queue.Empty:
                    continue
                if child is None:
                    break
                try:
                    name = Path(child.path).name if child.path else "?"
                    if self.args.gate and self.args.gate.lower() in name.lower():
                        self.log(f"[child] gated match; loading scripts before resume")
                        try:
                            self.attach(child.pid, Path(child.path))
                            self.log(f"[child] scripts loaded for pid={child.pid}")
                        except Exception as exc:  # noqa: BLE001
                            self.log(f"[child] attach failed: {exc!r}")
                            traceback.print_exc()
                    else:
                        self.log("[child] not gated")
                    self.device.resume(child.pid)
                    self.log(f"[child] resumed pid={child.pid}")
                except Exception:  # noqa: BLE001
                    self.log("[child] worker failed")
                    traceback.print_exc()

        self.child_thread = threading.Thread(target=run, daemon=True)
        self.child_thread.start()

    def on_detached(self, pid: int, reason, rest):
        msg = f"[detached] pid={pid} reason={reason}"
        self.log(msg)
        self.exit_events.append(msg)

    def poll(self) -> None:
        while not self.stop.is_set():
            for pid in list(self.sessions):
                try:
                    wins = windows_of(pid)
                except Exception:  # noqa: BLE001
                    wins = []
                for hwnd, cls, title, visible in wins:
                    key = (hwnd, cls, title)
                    if key in self.emitted_windows:
                        continue
                    self.emitted_windows.add(key)
                    rec = {"t": "window", "pid": pid, "hwnd": hex(hwnd), "class": cls,
                           "title": title, "visible": visible, "ts": int(time.time() * 1000)}
                    self.sink.write(rec)
                    self.log(f"[window] pid={pid} class={cls!r} title={title!r} visible={visible}")
                    if self.first_window is None and visible and title:
                        self.first_window = rec
            self.stop.wait(0.5)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", default=str(DEFAULT_EXE))
    ap.add_argument("--cwd", default=None)
    ap.add_argument("--attach", default=None, help="attach to a running pid/name instead of spawning")
    ap.add_argument("--script", action="append", default=[], help="JS file(s) to load, in order")
    ap.add_argument("--out", default=None, help="JSONL output path (default out/run.jsonl)")
    ap.add_argument("--duration", type=float, default=25.0, help="seconds to keep the game running")
    ap.add_argument("--child-gating", action="store_true")
    ap.add_argument("--gate", default="", help="only attach children whose file name contains this")
    ap.add_argument("--cfg", default=None, help="JSON object merged into __CFG__")
    ap.add_argument("--overlay", default=None, help="overlay directory (default: frida/overlay)")
    ap.add_argument("--marker-text", default="", help="copy events containing this text to <out>.marker.txt")
    ap.add_argument("--wait-for", default="", help="stop once this text shows up in the event stream")
    ap.add_argument("--snapshot", default=None, help="mirror this savedata snapshot into the copy before the run")
    ap.add_argument("--close-graceful", type=float, default=0.0, help="post WM_CLOSE and wait N seconds before killing")
    ap.add_argument("--keys", default="", help='auto key presses "12:13,16:13" (seconds:VK)')
    ap.add_argument("--eval", action="append", default=[], help="TJS expression to evaluate on the main thread")
    ap.add_argument("--eval-delay", type=float, default=8.0, help="seconds to wait before evaluating")
    ap.add_argument("--eval-mode", default="expr", choices=["expr", "script", "wrapped", "safe"])
    ap.add_argument("--eval-max-len", type=int, default=2000, help="reject longer expressions")
    ap.add_argument("--no-hash", action="store_true")
    ap.add_argument("--no-kill", action="store_true")
    ap.add_argument("--argv", nargs="*", default=None)
    args = ap.parse_args()

    cfg = json.loads(args.cfg) if args.cfg else {}
    overlay_dir = Path(args.overlay).resolve() if args.overlay else HERE / "overlay"
    cfg["overlay"] = scan_overlay(overlay_dir)
    cfg["overlayDir"] = str(overlay_dir)
    if args.eval and not cfg.get("evalList"):
        cfg["evalList"] = list(args.eval)
        cfg["evalDelayMs"] = int(args.eval_delay * 1000)
    args.cfg = cfg

    exe = Path(args.exe).resolve()
    if not exe.is_file():
        sys.exit(f"exe not found: {exe}")
    cwd = Path(args.cwd).resolve() if args.cwd else exe.parent

    scripts = []
    for s in args.script:
        p = Path(s)
        candidate = p if p.is_absolute() else (HERE / p if (HERE / p).is_file() else HERE / "out" / p)
        if not candidate.is_file():
            sys.exit(f"script not found: {s} (looked in {HERE} and {HERE / 'out'})")
        scripts.append(candidate)
    if not scripts:
        sys.exit("at least one --script is required")

    stamp = time.strftime("%Y%m%d-%H%M%S")
    out_path = Path(args.out) if args.out else REPO / "out" / f"run-{stamp}.jsonl"
    if not out_path.is_absolute():
        out_path = REPO / out_path
    sink = JsonlSink(out_path, marker_text=args.marker_text, wait_for=args.wait_for)

    runner = Runner(args)
    runner.sink = sink
    runner.scripts = scripts

    if args.snapshot:
        restore_savedata(cwd, Path(args.snapshot).resolve())

    before = None
    if not args.no_hash:
        runner.log(f"[hash] hashing {cwd} ...")
        t0 = time.time()
        before = hash_tree(cwd)
        runner.log(f"[hash] {len(before)} files in {time.time() - t0:.1f}s")
        write_manifest(REPO / "out" / f"hash-before-{stamp}.txt", before)

    runner.start_child_worker()
    poller = threading.Thread(target=runner.poll, daemon=True)
    if args.attach:
        target = int(args.attach) if args.attach.isdigit() else args.attach
        pid = target if isinstance(target, int) else runner.device.get_process(target).pid
        runner.log(f"[attach] pid={pid}")
        runner.attach(pid, exe)
    else:
        argv = [str(exe)] + (args.argv or [])
        runner.log(f"[spawn] {argv} cwd={cwd}")
        pid = runner.device.spawn(argv, cwd=str(cwd))
        runner.log(f"[spawn] pid={pid}")
        runner.attach(pid, exe)
        runner.device.resume(pid)
        runner.log("[spawn] resumed")

    poller.start()

    if args.eval and not cfg.get("evalList"):
        time.sleep(args.eval_delay)
        target_pid = None
        for p in runner.loaded:
            if p != pid:
                target_pid = p
                break
        if target_pid is None:
            runner.log("[eval] no gated child yet")
        else:
            script = runner.loaded[target_pid][-1]
            exports = script.exports_sync
            # Queue every expression in one go: the bridge drains the whole
            # queue inside a single message-pump entry, which is the only mode
            # that has proven safe (per-job round trips deadlock after the first).
            queued = []
            for i, expr in enumerate(args.eval):
                jid = f"e{i}"
                if len(expr) > args.eval_max_len:
                    sink.write({"t": "eval", "expr": expr, "pid": target_pid, "mode": args.eval_mode,
                                "result": {"error": f"expression too long ({len(expr)} > {args.eval_max_len})"}})
                    continue
                if args.eval_mode == "script":
                    exports.evalstore(jid, expr)
                elif args.eval_mode == "wrapped":
                    exports.evalwrapped(jid, expr)
                elif args.eval_mode == "safe":
                    exports.evalsafe(jid, expr)
                else:
                    exports.evalexpr(jid, expr)
                queued.append((jid, expr))

            pending = dict(queued)
            deadline_poll = time.time() + max(15.0, 3.0 * len(queued))
            while pending and time.time() < deadline_poll:
                for jid in list(pending):
                    got = script.exports_sync.result(jid)
                    if got is not None:
                        expr = pending.pop(jid)
                        runner.log(f"[eval] {expr!r} -> {got}")
                        sink.write({"t": "eval", "expr": expr, "result": got, "pid": target_pid, "mode": args.eval_mode})
                if pending:
                    time.sleep(0.1)
            for jid, expr in pending.items():
                runner.log(f"[eval] {expr!r} -> TIMEOUT")
                sink.write({"t": "eval", "expr": expr, "pid": target_pid, "mode": args.eval_mode,
                            "result": {"error": "timeout"}})
    deadline = time.time() + args.duration
    start_key_schedule(runner, args.keys, time.time())
    while time.time() < deadline and not runner.stop.is_set() and not sink.wait_for_hit:
        time.sleep(0.2)

    runner.stop.set()
    poller.join(timeout=2)

    alive = []
    for pid in list(runner.sessions):
        try:
            runner.device.get_process(pid)
            alive.append(pid)
        except Exception:  # noqa: BLE001
            pass

    summary = {
        "exe": str(exe),
        "cwd": str(cwd),
        "spawn_pid": pid,
        "duration": args.duration,
        "first_window": runner.first_window,
        "windows": sorted(str(v) for v in runner.emitted_windows),
        "alive_at_end": alive,
        "events": sink.n,
        "wait_for": args.wait_for,
        "wait_for_hit": sink.wait_for_hit,
    }

    if alive and not args.no_kill:
        if args.close_graceful > 0:
            for p in alive:
                if close_window(p):
                    runner.log(f"[close] WM_CLOSE -> pid={p}")
            deadline2 = time.time() + args.close_graceful
            while time.time() < deadline2 and alive:
                time.sleep(0.2)
                alive = [p for p in alive if device_alive(runner.device, p)]
            summary["closed_gracefully"] = not alive
        for p in alive:
            try:
                runner.log(f"[kill] pid={p} did not close in time")
                runner.device.kill(p)
            except Exception as exc:  # noqa: BLE001
                runner.log(f"[kill] {p}: {exc!r}")
        summary["killed"] = alive

    sink.close()

    if before is not None:
        after = hash_tree(cwd)
        write_manifest(REPO / "out" / f"hash-after-{stamp}.txt", after)
        changed = [c for c in diff_tree(before, after) if not ignored_for_hash(c.split("  ")[-1])]
        expected = [c for c in changed if "  savedata\\" in c or "  savedata/" in c]
        unexpected = [c for c in changed if c not in expected]
        summary["hash_changes_expected"] = expected
        summary["zz_files"] = [c.split("  ")[-1] for c in expected if "zz_" in c]
        summary["hash_changes_unexpected"] = unexpected
        if expected:
            runner.log(f"[hash] {len(expected)} file(s) changed under savedata/ (engine writes, expected)")
        if unexpected:
            runner.log("[hash] WARNING: unexpected changes outside savedata/:")
            for line in unexpected:
                runner.log("  " + line)
            (REPO / "out" / f"hash-diff-{stamp}.txt").write_text("\n".join(unexpected), encoding="utf-8")
        elif not expected:
            runner.log("[hash] working copy unchanged")

    summary_path = out_path.with_suffix(".summary.json")
    summary_path.write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    runner.log(f"[done] events={sink.n} jsonl={out_path} summary={summary_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
