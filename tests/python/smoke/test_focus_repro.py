"""Evidence validation only; actual OS input is exercised by the Windows probe."""

# Path bootstrap: imports from tests/smoke; this file lives in tests/python/smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import unittest

import focus_repro as probe


class FocusEvidenceTest(unittest.TestCase):
    def events(self):
        return [*probe.REQUIRED, *probe.HELD_DOWN, *probe.CANCELLED, *probe.RECOVERED]

    def test_complete_trace_and_native_release_order(self):
        self.assertEqual(probe.failures(self.events()), [])
        events = self.events()
        first = events.index(probe.CANCELLED[0])
        events[first:first + 2] = reversed(events[first:first + 2])
        self.assertEqual(probe.failures(events), [])

    def test_cancel_click_or_duplicate_up_is_rejected(self):
        for event in ("focus:held:click:0:0", probe.CANCELLED[0]):
            self.assertTrue(probe.failures(self.events() + [event]))

    def test_focus_release_must_clear_all_keys_before_callbacks(self):
        events = self.events()
        events[events.index(probe.CANCELLED[0])] = "focus:held:mouse-up:0:1:0"
        self.assertTrue(probe.failures(events))

    def test_unfocused_or_late_recovered_input_is_rejected(self):
        for event in ("focus:unfocused:key-down:65:1:0", probe.RECOVERED[1]):
            self.assertTrue(probe.failures(self.events() + [event]))

    def test_stale_key_or_mouse_state_after_recovery_is_rejected(self):
        events = self.events()
        events[events.index(probe.RECOVERED[0])] = "focus:recovered:key-down:65:1:1"
        self.assertTrue(probe.failures(events))

    def test_missing_marker_error_or_background_notification_is_rejected(self):
        for event in probe.REQUIRED:
            events = self.events()
            events.remove(event)
            self.assertTrue(probe.failures(events))
        for event in ("error:stuck input", "lifecycle:deactivate"):
            self.assertTrue(probe.failures(self.events() + [event]))

    def test_minimize_requires_restore_notification_and_all_input_checks(self):
        for lifecycle in (["lifecycle:activate"],
                          ["lifecycle:deactivate", "lifecycle:activate"]):
            events = self.events() + lifecycle
            self.assertEqual(probe.failures(events, minimized=True), [])
            events.remove(probe.CANCELLED[0])
            self.assertTrue(probe.failures(events, minimized=True))

    def test_minimize_does_not_claim_ordinary_unfocused_input_checks(self):
        events = self.events() + ["lifecycle:activate"]
        events.remove("state:unfocused-check")
        self.assertEqual(probe.failures(events, minimized=True), [])
        self.assertTrue(probe.failures(events))

    def test_minimize_rejects_missing_duplicate_reversed_or_unknown_lifecycle(self):
        for lifecycle in ([], ["lifecycle:deactivate"],
                          ["lifecycle:activate", "lifecycle:activate"],
                          ["lifecycle:activate", "lifecycle:deactivate"],
                          ["lifecycle:unknown"]):
            self.assertTrue(probe.failures(self.events() + lifecycle, minimized=True))


if __name__ == "__main__":
    unittest.main()
