#!/usr/bin/env python3
"""Launch the original KiriKiri exe under Frida and collect JSONL events.

The baseline is whatever commercial exe you point it at, not krkr2. Everything
this script writes goes to out/; the working copy of the game is hashed before
and after each run so an accidental write to the game directory is visible.

The game is located by two orthogonal arguments, so no title is baked in:
    --game-dir DIR   directory that holds the exe (default: this run's cwd)
    --exe NAME|PATH  entry executable inside --game-dir, or an absolute path
When --exe is omitted the single *.exe in --game-dir that is not a plugin is
picked; a tie is an error rather than a guess.

Capture and script injection are no longer mutually exclusive: --gdi can be
combined with --script/--eval.  --gdi spawns the game *suspended*, injects the
agents, resumes it, and then captures frames off the window; that is the only
order in which a hook installed by --script is present before the engine opens
its first archive.  Without --script, --gdi still runs injection-free.

Usage:
    python tools/reference-exe/frida/run.py --game-dir <GAME_ROOT> \
        --script m0_locale.js --out out/m0a.jsonl
    python tools/reference-exe/frida/run.py --game-dir <GAME_ROOT> \
        --script m0_locale.js --script m0_open.js \
        --out out/m0_open.jsonl --duration 40 --child-gating
    python tools/reference-exe/frida/run.py --game-dir <GAME_ROOT> \
        --script m1_storage.js --gdi --duration 40 --shot-dir out/shots
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import queue
import struct
import subprocess
import sys
import shutil
import threading
import time
import traceback
import zlib
from concurrent.futures import ThreadPoolExecutor
from ctypes import wintypes
from pathlib import Path

try:
    import frida
except ImportError:
    sys.exit("frida is not installed: pip install frida frida-tools")

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
DEFAULT_EXE = None  # resolved from --game-dir/--exe; no title is baked in
GAME_EXE_NAME = None  # ditto; set by resolve_target()
GAME_W, GAME_H = 1280, 720


class TargetError(Exception):
    """The game directory / entry exe could not be resolved unambiguously."""


def exe_candidates(game_dir: Path) -> list[Path]:
    """Executables in `game_dir` that are plausibly the game entry point.

    Plugin DLLs live in a subdirectory and are not .exe, so a flat *.exe scan is
    enough; anything that looks like a tool (e.g. an uninstaller) is filtered out
    only when something else remains, so a game legitimately named that way still
    resolves.
    """
    exes = sorted(p for p in game_dir.glob("*.exe") if p.is_file())
    if len(exes) <= 1:
        return exes
    hints = ("unins", "setup", "install", "vcredist", "dxsetup", "config", "launcher")
    filtered = [p for p in exes if not any(h in p.name.lower() for h in hints)]
    return filtered or exes


def resolve_target(game_dir: Path, exe: str | None) -> Path:
    """Turn --game-dir/--exe into one absolute exe path."""
    game_dir = game_dir.resolve()
    if not game_dir.is_dir():
        raise TargetError(f"not a directory: {game_dir}")
    if exe:
        candidate = Path(exe)
        if not candidate.is_absolute():
            candidate = game_dir / candidate
            # Allow --exe with or without the .exe suffix.
            if not candidate.is_file():
                with_suffix = candidate.with_suffix(".exe")
                if with_suffix.is_file():
                    candidate = with_suffix
        candidate = candidate.resolve()
        if not candidate.is_file():
            raise TargetError(
                f"exe not found: {candidate}\n"
                f"  (--exe is resolved inside --game-dir {game_dir} unless absolute)"
            )
        return candidate
    exes = exe_candidates(game_dir)
    if not exes:
        raise TargetError(f"no *.exe under {game_dir}; pass --exe explicitly")
    if len(exes) > 1:
        listing = "\n".join(f"  {p.name}" for p in exes)
        raise TargetError(
            f"{len(exes)} candidate exes under {game_dir}; pass --exe to choose:\n{listing}"
        )
    return exes[0].resolve()

# --- window inspection -------------------------------------------------------

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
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


kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
STILL_ACTIVE = 259


def process_alive(pid: int) -> bool:
    """Win32 liveness check.

    frida's Device.get_process() is not a reliable liveness test here: it could
    raise for a perfectly healthy child, which made the teardown think nothing
    was running, so the game stayed alive and the *next* run only got the
    "サノバウィッチはすでに起動しています" dialog instead of the TVPMainWindow.
    """
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return False
    try:
        code = wintypes.DWORD()
        if not kernel32.GetExitCodeProcess(handle, ctypes.byref(code)):
            return False
        return code.value == STILL_ACTIVE
    finally:
        kernel32.CloseHandle(handle)


def terminate_process(pid: int) -> bool:
    PROCESS_TERMINATE = 0x0001
    handle = kernel32.OpenProcess(PROCESS_TERMINATE, False, pid)
    if not handle:
        return False
    try:
        return bool(kernel32.TerminateProcess(handle, 1))
    finally:
        kernel32.CloseHandle(handle)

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


def press_click_input(hwnd: int, fx: float, fy: float) -> bool:
    """Real mouse click (SendInput via mouse_event) at a fraction of the client.

    Posted (WM_LBUTTONDOWN) clicks reach the window procedure but do not activate
    it; TVP keeps drawing only while it believes it is active, so the story
    freezes. A real click both activates the window and delivers input.
    """
    cw, ch = client_size(hwnd)
    if cw <= 0 or ch <= 0:
        return False
    x = int(fx * cw)
    y = int(fy * ch)
    pt = wintypes.POINT(x, y)
    if not user32.ClientToScreen(hwnd, ctypes.byref(pt)):
        return False
    ensure_foreground(hwnd)
    user32.SetCursorPos(pt.x, pt.y)
    time.sleep(0.06)
    user32.mouse_event(0x0002, 0, 0, 0, 0)  # MOUSEEVENTF_LEFTDOWN
    time.sleep(0.06)
    user32.mouse_event(0x0004, 0, 0, 0, 0)  # MOUSEEVENTF_LEFTUP
    return True


def press_click_window(pids: list[int], fx: float, fy: float, mode: str) -> bool:
    """Click at a fraction of the game's 1280x720 space.

    The window client size changes with screen mode: 1024x576 while the
    launcher/attention screens are up, then the full desktop (1920x1080) once
    the game is running, where the 1280x720 frame sits at the top-left. Mapping
    by client fraction alone lands outside the frame in the second case.
    """
    for pid in list(pids):
        for hwnd, cls, _title, _visible in windows_of(pid):
            if cls != "TVPMainWindow":
                continue
            if mode == "input":
                return press_click_input(hwnd, fx, fy)
            rect = wintypes.RECT()
            if not user32.GetClientRect(hwnd, ctypes.byref(rect)):
                continue
            cw = rect.right - rect.left
            ch = rect.bottom - rect.top
            if cw <= 0 or ch <= 0:
                continue
            if cw <= 1280 and ch <= 720:
                scale = min(cw / 1280.0, ch / 720.0)
                x = int(fx * 1280 * scale)
                y = int(fy * 720 * scale)
            else:
                x = int(fx * 1280)
                y = int(fy * 720)
            x = max(0, min(cw - 1, x))
            y = max(0, min(ch - 1, y))
            lp = ((y & 0xFFFF) << 16) | (x & 0xFFFF)
            user32.PostMessageW(hwnd, 0x0200, 0, lp)  # WM_MOUSEMOVE
            time.sleep(0.12)
            user32.PostMessageW(hwnd, 0x0201, 0x0001, lp)  # WM_LBUTTONDOWN
            time.sleep(0.06)
            user32.PostMessageW(hwnd, 0x0202, 0, lp)  # WM_LBUTTONUP
            return True
    return False


def running_instances(exe_name: str) -> list[int]:
    """PIDs of already-running game processes (thead) with the same image name."""
    try:
        res = subprocess.run(
            ["tasklist", "/FI", f"IMAGENAME eq {exe_name}", "/FO", "CSV", "/NH"],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
    except OSError:
        return []
    pids = []
    for line in res.stdout.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) >= 2 and parts[0].lower() == exe_name.lower():
            try:
                pids.append(int(parts[1]))
            except ValueError:
                pass
    return [p for p in pids if process_alive(p)]


# --- GDI capture (no injection, no D3D device lifetime) ----------------------
#
# The D3D back-buffer hook cannot follow this title: the game releases and
# re-creates its IDirect3DDevice9 when the screen mode changes (~46 s in), and on
# this d3d9 build the IDirect3D9 vtable layout does not match the documented
# indices, so a stashed device pointer goes stale and every later grab dies with
# `access violation accessing 0xffd9001d`.
#
# PrintWindow needs no injection at all. Its only catch is geometry: the game
# opens borderless at the desktop resolution (2560x1606 here) and draws its
# 1280x720 picture scaled 2x. Resizing the window to a 1280x720 *client* makes
# TVP re-create the back buffer at 1280x720, so the window content becomes the
# game picture 1:1 and the capture is native - verified by comparing the 2x
# nearest-neighbour upscale of the resized capture with the full-screen one
# (mae 1.78, 4.3% of pixels beyond tolerance 8).


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD),
        ("biWidth", wintypes.LONG),
        ("biHeight", wintypes.LONG),
        ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD),
        ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD),
        ("biXPelsPerMeter", wintypes.LONG),
        ("biYPelsPerMeter", wintypes.LONG),
        ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 3)]


def game_main_window(pid: int) -> int | None:
    for hwnd, cls, _title, _visible in windows_of(pid):
        if cls == "TVPMainWindow":
            return hwnd
    return None


def client_size(hwnd: int) -> tuple[int, int]:
    rect = wintypes.RECT()
    if not user32.GetClientRect(hwnd, ctypes.byref(rect)):
        return 0, 0
    return rect.right - rect.left, rect.bottom - rect.top


def set_client_size(hwnd: int, w: int, h: int) -> tuple[int, int]:
    style = user32.GetWindowLongW(hwnd, -16)  # GWL_STYLE
    rect = wintypes.RECT(0, 0, w, h)
    user32.AdjustWindowRect(ctypes.byref(rect), style, False)
    cw, ch = rect.right - rect.left, rect.bottom - rect.top
    user32.SetWindowPos(hwnd, 0, 0, 0, cw, ch, 0x0002 | 0x0004)  # NOMOVE | NOZORDER
    time.sleep(0.6)
    return client_size(hwnd)


def capture_window(hwnd: int, source: str = "screen") -> tuple[int, int, bytes] | None:
    """Grab the window pixels.

    `source`:
      screen       - BitBlt the window rectangle off the desktop DC. Reads what is
                     actually displayed, so it follows animation; needs the window
                     on top (the game is borderless fullscreen, so it is).
      printwindow  - PrintWindow(PW_RENDERFULLCONTENT). Works while occluded, but
                     on this virtual display it can return the same stale surface
                     forever (12 shots 3 s apart came back byte-identical), which
                     silently turns a capture series into one duplicated frame.
      auto         - printwindow, fall back to screen when it fails.
    """
    rect = wintypes.RECT()
    if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
        return None
    w = rect.right - rect.left
    h = rect.bottom - rect.top
    if w <= 0 or h <= 0:
        return None

    def grab(from_screen: bool):
        if from_screen:
            src = user32.GetDC(None)
        else:
            src = user32.GetWindowDC(hwnd)
        mem = gdi32.CreateCompatibleDC(src)
        bmp = gdi32.CreateCompatibleBitmap(src, w, h)
        gdi32.SelectObject(mem, bmp)
        if from_screen:
            ok = gdi32.BitBlt(mem, 0, 0, w, h, src, rect.left, rect.top, 0x00CC0020)
        else:
            ok = user32.PrintWindow(hwnd, mem, 2)
        if not ok:
            gdi32.DeleteObject(bmp)
            gdi32.DeleteDC(mem)
            user32.ReleaseDC(None if from_screen else hwnd, src)
            return None
        bi = BITMAPINFO()
        bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        bi.bmiHeader.biWidth = w
        bi.bmiHeader.biHeight = -h  # top-down
        bi.bmiHeader.biPlanes = 1
        bi.bmiHeader.biBitCount = 32
        buf = ctypes.create_string_buffer(w * h * 4)
        gdi32.GetDIBits(mem, bmp, 0, h, buf, ctypes.byref(bi), 0)
        gdi32.DeleteObject(bmp)
        gdi32.DeleteDC(mem)
        user32.ReleaseDC(None if from_screen else hwnd, src)
        return buf.raw

    pixels = None
    if source == "printwindow":
        pixels = grab(False)
    elif source == "screen":
        pixels = grab(True)
    else:
        pixels = grab(False)
        if pixels is None:
            user32.SetForegroundWindow(hwnd)
            time.sleep(0.3)
            pixels = grab(True)
    if pixels is None:
        return None
    return w, h, pixels


def write_bgra_png(path: Path, w: int, h: int, bgra: bytes) -> None:
    rows = bytearray()
    stride = w * 4
    for y in range(h):
        row = bgra[y * stride : (y + 1) * stride]
        rows.append(0)  # filter: none
        for x in range(0, stride, 4):
            rows += bytes((row[x + 2], row[x + 1], row[x], 255))  # BGRA -> RGB

    def chunk(tag: bytes, body: bytes) -> bytes:
        return (
            struct.pack(">I", len(body))
            + tag
            + body
            + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
        )

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 6))
    png += chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def pixel_stats(w: int, h: int, bgra: bytes) -> dict:
    """Cheap content sanity: how much of the frame is not black."""
    stride = w * 4
    nonblack = 0
    for y in range(0, h, 4):
        row = bgra[y * stride : (y + 1) * stride]
        for x in range(0, stride, 16):
            if row[x] or row[x + 1] or row[x + 2]:
                nonblack += 1
    total = len(range(0, h, 4)) * len(range(0, stride, 16))
    return {"nonblack_ratio": round(nonblack / total, 4) if total else 0.0}


def ensure_foreground(hwnd: int) -> bool:
    """Try to put the game in front.

    TVP stops drawing while its window is inactive, which is what froze the
    capture series (identical hashes for tens of seconds while clicks were being
    posted). On this desktop SetForegroundWindow is refused - the game never
    becomes the foreground window - so `--click-mode input` drives it with real
    mouse events instead of posted messages: a real click also activates the
    window.
    """
    if user32.GetForegroundWindow() == hwnd:
        return True
    user32.ShowWindow(hwnd, 9)  # SW_RESTORE
    user32.SetForegroundWindow(hwnd)
    if user32.GetForegroundWindow() == hwnd:
        return True
    fg = user32.GetForegroundWindow()
    tid_fg = user32.GetWindowThreadProcessId(fg, None) if fg else 0
    tid_me = kernel32.GetCurrentThreadId()
    attached = False
    if tid_fg and tid_fg != tid_me:
        attached = bool(user32.AttachThreadInput(tid_me, tid_fg, True))
    try:
        user32.BringWindowToTop(hwnd)
        user32.SetForegroundWindow(hwnd)
        user32.SetFocus(hwnd)
    finally:
        if attached:
            user32.AttachThreadInput(tid_me, tid_fg, False)
    return user32.GetForegroundWindow() == hwnd


def queue_evals(runner, sink: JsonlSink, target_pid: int) -> None:
    """Queue every --eval expression into the agent's bridge in one shot.

    The bridge drains the whole queue inside a single message-pump entry, which is
    the only mode that has proven safe (per-job round trips deadlock after the
    first).  Exceptions still poison engine state, so one process = one batch.
    """
    args = runner.args
    if not args.eval:
        return
    script = runner.loaded[target_pid][-1]
    exports = script.exports_sync
    queued = []
    for i, expr in enumerate(args.eval):
        jid = f"e{i}"
        if len(expr) > args.eval_max_len:
            sink.write({"t": "eval", "expr": expr, "pid": target_pid, "mode": args.eval_mode,
                        "result": {"error": f"expression too long "
                                            f"({len(expr)} > {args.eval_max_len})"}})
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
                sink.write({"t": "eval", "expr": expr, "result": got,
                            "pid": target_pid, "mode": args.eval_mode})
        if pending:
            time.sleep(0.1)
    for jid, expr in pending.items():
        runner.log(f"[eval] {expr!r} -> TIMEOUT")
        sink.write({"t": "eval", "expr": expr, "pid": target_pid, "mode": args.eval_mode,
                    "result": {"error": "timeout"}})


class GdiCapture:
    def __init__(self, args):
        self.args = args
        self.stop = threading.Event()
        self.sessions: list[int] = []
        self.t0 = time.time()
        self.proc: subprocess.Popen | None = None
        self.hwnd: int | None = None
        self.sink: JsonlSink | None = None
        self.shots = 0
        # Injection state, only used when --script/--eval is combined with --gdi.
        self.runner = None
        self.game_pid: int | None = None
        self.eval_thread: threading.Thread | None = None

    def log(self, text: str) -> None:
        print(f"[+{time.time() - self.t0:6.2f}s] {text}", flush=True)

    def wait_for_game(self, timeout: float = 60.0) -> int | None:
        """Poll for the game process by image name (no-injection path only)."""
        if not GAME_EXE_NAME:
            return None
        deadline = time.time() + timeout
        while time.time() < deadline and not self.stop.is_set():
            for pid in running_instances(GAME_EXE_NAME):
                if pid != (self.proc.pid if self.proc else -1):
                    return pid
            time.sleep(0.5)
        return None

    def shot(self) -> None:
        assert self.hwnd is not None
        fg = ensure_foreground(self.hwnd)
        cap = capture_window(self.hwnd, self.args.shot_source)
        if cap is None:
            self.log("[shot] capture failed")
            return
        w, h, pixels = cap
        self.shots += 1
        name = f"shot_{self.shots:02d}.png"
        path = Path(self.args.shot_dir) / name
        write_bgra_png(path, w, h, pixels)
        rec = {
            "t": "shot",
            "n": self.shots,
            "atMs": int((time.time() - self.t0) * 1000),
            "window": [w, h],
            "client": list(client_size(self.hwnd)),
            "path": str(path),
            "sha256": hashlib.sha256(pixels).hexdigest(),
            "foreground": fg,
            **pixel_stats(w, h, pixels),
        }
        assert self.sink is not None
        self.sink.write(rec)
        self.log(f"[shot] {w}x{h} -> {path} nonblack={rec['nonblack_ratio']}")

    def run(self) -> int:
        args = self.args
        exe = Path(args.exe).resolve()
        cwd = Path(args.cwd).resolve() if args.cwd else exe.parent
        out_path = Path(args.out) if args.out else REPO / "out" / f"run-{time.strftime('%Y%m%d-%H%M%S')}.jsonl"
        if not out_path.is_absolute():
            out_path = REPO / out_path
        self.sink = JsonlSink(out_path, marker_text=args.marker_text, wait_for=args.wait_for)
        Path(args.shot_dir).mkdir(parents=True, exist_ok=True)

        want_agents = bool(args.script)
        if want_agents:
            # Spawn *suspended*, inject, then resume: an agent that hooks archive
            # opening has to be in place before the engine touches its first
            # storage, which is far too early for an attach-after-launch path.
            self.runner = Runner(args)
            self.runner.sink = self.sink
            self.runner.scripts = self.resolve_scripts()
            self.runner.t0 = self.t0
            self.runner.start_child_worker()
            argv = [str(exe)] + (args.argv or [])
            self.log(f"[spawn] (suspended, injecting {len(self.runner.scripts)} script(s)) {argv}")
            self.game_pid = self.runner.device.spawn(argv, cwd=str(cwd))
            self.log(f"[spawn] pid={self.game_pid}")
            self.runner.attach(self.game_pid, exe)
            self.runner.device.resume(self.game_pid)
            self.log("[spawn] resumed")
            poller = threading.Thread(target=self.runner.poll, daemon=True)
            poller.start()
            # A gated child carries the agents; prefer it when it shows up.
            pid = self.wait_for_child_or(self.game_pid)
        else:
            self.proc = subprocess.Popen([str(exe)], cwd=str(cwd))
            self.log(f"[spawn] pid={self.proc.pid} (launcher, no injection)")
            pid = self.wait_for_game()
            poller = None
        if pid is None:
            self.log("[spawn] game process never appeared")
            return 1
        self.sessions.append(pid)
        self.game_pid = pid
        self.log(f"[spawn] game pid={pid}")

        deadline = time.time() + 25.0
        while time.time() < deadline and self.hwnd is None:
            self.hwnd = game_main_window(pid)
            time.sleep(0.3)
        if self.hwnd is None:
            self.log("[window] TVPMainWindow never appeared")
            return 1
        cw, ch = client_size(self.hwnd)
        self.log(f"[window] hwnd={hex(self.hwnd)} client={cw}x{ch}")
        self.sink.write({"t": "window", "pid": pid, "hwnd": hex(self.hwnd), "client": [cw, ch]})

        # 1280x720 client => TVP re-creates the back buffer at 1280x720 and the
        # window content is the game picture 1:1.
        want = None if str(args.gdi_size).lower() == "keep" else tuple(
            int(v) for v in str(args.gdi_size).lower().split("x"))
        self.want = want
        if want is not None and (cw, ch) != want:
            got = set_client_size(self.hwnd, want[0], want[1])
            self.log(f"[window] resize -> client={got[0]}x{got[1]}")
            self.sink.write({"t": "resize", "client": list(got)})

        if args.eval and self.runner is not None and not self.runner.args.cfg.get("evalList"):
            self.eval_thread = self.start_eval_thread()

        start_key_schedule(self, args.keys, time.time())
        start_click_schedule(self, args.clicks, time.time())

        shot_after = args.shot_after
        shot_every = max(0.2, args.shot_every)
        shot_count = args.shot_count
        start = time.time()
        last_resize = 0.0
        last_focus = 0.0
        while not self.stop.is_set():
            now = time.time()
            if now - start >= args.duration:
                break
            elapsed = now - start
            if elapsed >= shot_after and (shot_count <= 0 or self.shots < shot_count):
                target_shot_no = int((elapsed - shot_after) / shot_every) + 1
                if self.shots < target_shot_no:
                    self.shot()
            # TVP re-asserts the desktop size while it believes it is fullscreen;
            # put the 1280x720 client back so every capture stays native.
            if self.hwnd is not None and now - last_focus > 1.0:
                # keep the game active: an inactive TVP window stops drawing
                if user32.GetForegroundWindow() != self.hwnd:
                    ensure_foreground(self.hwnd)
                last_focus = time.time()
            if self.hwnd is not None and self.want is not None and now - last_resize > 2.0:
                cur = client_size(self.hwnd)
                if cur != self.want:
                    got = set_client_size(self.hwnd, self.want[0], self.want[1])
                    last_resize = time.time()
                    self.log(f"[window] client {cur} -> forced {got}")
                    if self.sink is not None:
                        self.sink.write({"t": "resize_forced", "client": list(got),
                                         "atMs": int((time.time() - self.t0) * 1000)})
            time.sleep(0.1)

        self.stop.set()
        if poller is not None:
            poller.join(timeout=2)
        alive = [p for p in self.sessions if process_alive(p)]
        for p in alive:
            close_window(p)
        deadline2 = time.time() + max(1.0, args.close_graceful)
        while time.time() < deadline2 and alive:
            time.sleep(0.2)
            alive = [p for p in alive if process_alive(p)]
        for p in alive:
            terminate_process(p)
        if self.proc is not None:
            try:
                self.proc.terminate()
            except OSError:
                pass
        if self.runner is not None:
            self.runner.stop.set()

        summary = {
            "mode": "gdi+script" if want_agents else "gdi",
            "exe": str(exe),
            "cwd": str(cwd),
            "game_pid": pid,
            "duration": args.duration,
            "shots": self.shots,
            "shot_dir": str(args.shot_dir),
            "scripts": [p.name for p in (self.runner.scripts if self.runner else [])],
            "events": self.sink.n,
            "alive_at_end": [p for p in self.sessions if process_alive(p)],
        }
        if self.runner is not None:
            summary["first_window"] = self.runner.first_window
        self.sink.close()
        summary_path = out_path.with_suffix(".summary.json")
        summary_path.write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
        self.log(f"[done] shots={self.shots} events={summary['events']} "
                 f"jsonl={out_path} summary={summary_path}")
        return 0

    def resolve_scripts(self) -> list[Path]:
        scripts = []
        for spec in self.args.script:
            p = Path(spec)
            candidate = p if p.is_absolute() else (HERE / p if (HERE / p).is_file()
                                                   else HERE / "out" / p)
            if not candidate.is_file():
                sys.exit(f"script not found: {spec} (looked in {HERE} and {HERE / 'out'})")
            scripts.append(candidate)
        return scripts

    def wait_for_child_or(self, fallback: int, timeout: float = 45.0) -> int | None:
        """Wait for a gated child; fall back to the pid we spawned.

        Launchers hand off to a child and exit, so the interesting process is the
        child.  When the title has no launcher the spawned pid is already the game.
        """
        deadline = time.time() + timeout
        while time.time() < deadline and not self.stop.is_set():
            if self.runner is not None:
                for pid in list(self.runner.loaded):
                    if pid != fallback:
                        self.log(f"[spawn] gated child pid={pid}")
                        return pid
            if game_main_window(fallback) is not None:
                return fallback
            time.sleep(0.4)
        return fallback if process_alive(fallback) else None

    def start_eval_thread(self) -> threading.Thread:
        """Fire the queued --eval batch once a gated child (or the game) is up."""

        def run() -> None:
            deadline = time.time() + max(30.0, self.args.eval_delay + 20.0)
            target = None
            while time.time() < deadline and not self.stop.is_set():
                for pid in list(self.runner.loaded):
                    if pid != self.game_pid:
                        target = pid
                        break
                if target is None and self.game_pid in self.runner.loaded:
                    target = self.game_pid
                if target is not None:
                    break
                time.sleep(0.3)
            if target is None:
                self.log("[eval] no injected process to evaluate against")
                return
            self.log(f"[eval] target pid={target}, delaying {self.args.eval_delay}s")
            end = time.time() + self.args.eval_delay
            while time.time() < end and not self.stop.is_set():
                time.sleep(0.1)
            try:
                queue_evals(self.runner, self.sink, target)
            except Exception as exc:  # noqa: BLE001
                self.log(f"[eval] batch failed: {exc!r}")
                traceback.print_exc()

        thread = threading.Thread(target=run, daemon=True)
        thread.start()
        return thread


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


def start_click_schedule(runner, spec: str, t0: float) -> threading.Thread | None:
    """spec: "10:0.5:0.93,15:0.096:0.552" = at 10s/15s click client fractions."""
    if not spec:
        return None
    events: list[tuple[float, float, float]] = []
    for part in spec.split(","):
        if not part.strip():
            continue
        when, fx, fy = (float(v) for v in part.split(":"))
        events.append((t0 + when, fx, fy))

    def run() -> None:
        for when, fx, fy in events:
            while time.time() < when and not runner.stop.is_set():
                time.sleep(0.05)
            if runner.stop.is_set():
                return
            ok = press_click_window(runner.sessions, fx, fy, getattr(runner.args, "click_mode", "post"))
            runner.log(f"[clicks] {fx:.3f},{fy:.3f} -> {'sent' if ok else 'no window'}")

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
        self.frame_index = getattr(self, "frame_index", 0) + 1
        out = REPO / "out" / f"original_frame_{self.frame_index:02d}.bmp"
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
    ap.add_argument("--game-dir", default=None,
                    help="directory holding the game's exe (default: cwd, or the exe's parent)")
    ap.add_argument("--exe", default=None,
                    help="entry exe: a name/path inside --game-dir, or an absolute path")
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
    ap.add_argument("--clicks", default="",
                    help='auto clicks "10:0.5:0.93" (seconds:client-x-fraction:client-y-fraction)')
    ap.add_argument("--click-mode", default="post", choices=["post", "input"],
                    help="post = WM_LBUTTONDOWN messages; input = real mouse events (activates the window)")
    ap.add_argument("--eval", action="append", default=[], help="TJS expression to evaluate on the main thread")
    ap.add_argument("--eval-delay", type=float, default=8.0, help="seconds to wait before evaluating")
    # evalList 是"一次性、早执行"批次（默认 7s），对"场景要 200s 才到"的探针太早。
    # --eval-late 走独立批次与独立定时器，由消息泵线程执行。
    ap.add_argument("--eval-late", action="append", default=[],
                    help="TJS expression evaluated later (evalLateList), separate from --eval")
    ap.add_argument("--eval-late-delay", type=float, default=0.0,
                    help="seconds before the --eval-late batch runs (0 = disabled)")
    ap.add_argument("--eval-mode", default="expr", choices=["expr", "script", "wrapped", "safe"])
    ap.add_argument("--eval-max-len", type=int, default=2000, help="reject longer expressions")
    ap.add_argument("--gdi", action="store_true",
                    help="capture the game window with PrintWindow instead of hooking D3D")
    ap.add_argument("--shot-dir", default=str(REPO / "out" / "imgdiff" / "orig_png"),
                    help="directory for --gdi PNG frames")
    ap.add_argument("--shot-after", type=float, default=20.0, help="--gdi: seconds before the first shot")
    ap.add_argument("--shot-every", type=float, default=2.0, help="--gdi: seconds between shots")
    ap.add_argument("--shot-count", type=int, default=0, help="--gdi: max shots (0 = until duration)")
    ap.add_argument("--shot-source", default="screen", choices=["screen", "printwindow", "auto"],
                    help="--gdi: screen BitBlt (follows animation) or PrintWindow")
    ap.add_argument("--gdi-size", default="1280x720",
                    help="--gdi: client size to force (native 1280x720); 'keep' leaves the window alone")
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
    if args.eval_late:
        cfg["evalLateList"] = list(args.eval_late)
        cfg["evalLateDelayMs"] = int(max(0.0, args.eval_late_delay) * 1000)
    args.cfg = cfg

    # Resolve the game from --game-dir/--exe; no title is baked in any more.
    if args.game_dir:
        game_dir = Path(args.game_dir)
    elif args.cwd:
        game_dir = Path(args.cwd)
    else:
        game_dir = Path.cwd()
    try:
        exe = resolve_target(game_dir, args.exe)
    except TargetError as exc:
        sys.exit(str(exc))
    # The leftover-instance guard and the no-injection spawn path both need the
    # image name; derive it from the exe we actually resolved.
    global GAME_EXE_NAME
    GAME_EXE_NAME = exe.name
    cwd = Path(args.cwd).resolve() if args.cwd else exe.parent
    # GdiCapture and the summary both read these back off args.
    args.exe = str(exe)
    args.cwd = str(cwd)
    args.game_dir = str(game_dir)

    if args.gdi:
        if args.eval and not args.script:
            ap.error("--eval under --gdi needs --script (the eval bridge lives in the agent)")
        if args.snapshot:
            restore_savedata(cwd, Path(args.snapshot).resolve())
        cap = GdiCapture(args)
        cap.t0 = time.time()
        try:
            return cap.run()
        finally:
            cap.stop.set()

    # A leftover instance makes the game pop a modal dialog instead of creating
    # its main window, so every capture would be empty. Fail loudly instead.
    leftovers = running_instances(GAME_EXE_NAME)
    if leftovers and not args.attach:
        sys.exit(f"game already running (pid {leftovers}); kill it before a capture run")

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
            queue_evals(runner, sink, target_pid)
    deadline = time.time() + args.duration
    start_key_schedule(runner, args.keys, time.time())
    start_click_schedule(runner, args.clicks, time.time())
    while time.time() < deadline and not runner.stop.is_set() and not sink.wait_for_hit:
        time.sleep(0.2)

    runner.stop.set()
    poller.join(timeout=2)

    # The launcher hands off to a child and exits; both pids are tracked, and
    # the child is what has to be torn down.
    alive = [p for p in runner.sessions if process_alive(p)]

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
                alive = [p for p in alive if process_alive(p)]
            summary["closed_gracefully"] = not alive
        for p in alive:
            runner.log(f"[kill] pid={p} did not close in time")
            try:
                runner.device.kill(p)
            except Exception as exc:  # noqa: BLE001
                runner.log(f"[kill] frida kill failed for {p}: {exc!r}")
            # Whatever frida reported, make sure the pid is gone: a leftover
            # instance blocks the next run with an "already running" dialog.
            deadline3 = time.time() + 2.0
            while time.time() < deadline3 and process_alive(p):
                time.sleep(0.1)
            if process_alive(p):
                ok = terminate_process(p)
                runner.log(f"[kill] TerminateProcess pid={p} -> {ok}")
                time.sleep(0.2)
        summary["killed"] = alive
        summary["still_alive"] = [p for p in alive if process_alive(p)]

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
