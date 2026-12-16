"""Wrappers for the krkr2 stdio control channel.

The engine is a separate process reached through newline-delimited JSON-RPC.
The headless host is the default; `HeadlessClient(..., windowed=True)` drives a
real window over the same protocol. Everything here is ordinary Python: no
engine headers, no display server, no audio device.
"""
from .client import (
    DEFAULT_WAIT_FRAMES,
    HeadlessClient,
    HeadlessError,
    Recording,
    RecordingStep,
    replay,
)

__all__ = [
    "DEFAULT_WAIT_FRAMES",
    "HeadlessClient",
    "HeadlessError",
    "Recording",
    "RecordingStep",
    "replay",
]
