"""Verify Tk widget snapshots and outgoing stdio commands without showing a window."""

import base64
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

# Path bootstrap: the sample client lives in tests/smoke/drivers.
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "smoke" / "drivers"))
import dialog_client as client
from dialog_drawing import rasterize


def item(kind, cid=1, **fields):
    control = dict(type=kind, id=cid, enabled=True, visible=True, x=1, y=1,
                   w=160, h=90, text="raw", style=0, list=["raw", "B", "C"],
                   sel=0, editSelection=[0, -1], editable=False)
    return dict(control, **fields)


def notify(widget, event, **options):
    # Unmapped widgets can lack the handle needed for Tk virtual events.
    widget.winfo_id()
    widget.event_generate(event, **options)


class DrawingTest(unittest.TestCase):
    def test_clipped_outline_and_even_line_endpoints(self):
        data = rasterize(5, 6, [
            dict(op="rect", x=-1, y=0, width=6, height=5, stroke=1, fill=-1, color=0xFF0000),
            dict(op="line", x1=3, y1=4, x2=2, y2=1, color=0x0000FF, stroke=2),
        ], {})
        rgba = [tuple(data[i:i + 4]) for i in range(0, len(data), 4)]
        pixels = {(255, 0, 0, 255): "R", (0, 0, 255, 255): "B", (0, 0, 0, 0): "."}
        self.assertEqual(["".join(pixels[p] for p in rgba[i:i + 5]) for i in range(0, 30, 5)],
                         ["RBBRR", ".BB.R", ".BB.R", "..BBR", "RRBBR", "....."])
        self.assertIsNone(rasterize(4096, 4096, [dict(op="line")], {}))

    def test_image_origin_clipping_and_source_over(self):
        resources = {1: (2, 1, bytes((255, 0, 0, 128, 0, 255, 0, 255))),
                     2: (1, 1, bytes((0, 0, 255, 128)))}
        image = dict(op="image", x=-1, y=0, width=4, height=1, resource=1)
        data = rasterize(4, 1, [
            image, dict(image, x=0, width=2, resource=2), dict(image, resource=3)
        ], resources)
        # The clipped first pixel maps to half-transparent red, then blue.
        self.assertEqual(data, bytes((85, 0, 170, 192, 0, 127, 128, 255,
                                      0, 255, 0, 255, 0, 0, 0, 0)))


@unittest.skipIf(client.tk is None, "requires Python tkinter")
class DialogClientTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        try:
            cls.root = client.tk.Tk()
        except client.tk.TclError as error:
            raise unittest.SkipTest(f"Tk display unavailable: {error}") from error
        cls.root.withdraw()
        cls.addClassCleanup(cls.root.destroy)

    def setUp(self):
        self.commands = []
        self.awaiting_edits = set()
        self.errors = []
        self.root.report_callback_exception = lambda _, error, tb: self.errors.append(error)
        self.dialog = client.Dialog(self, (5, 2))
        self.dialog.window.withdraw()
        self.dialog.window.deiconify = lambda: None
        self.addCleanup(self.dialog.destroy)

    def send(self, command, dialog, generation, **fields):
        self.assertEqual((dialog, generation), (5, 2))
        self.commands.append((command, fields))
        request = len(self.commands)
        self.awaiting_edits.add(request)
        return request

    def refresh(self, *controls):
        self.dialog.update(dict(visible=True, title="Test", modeless=True,
                                width=300, height=200, items=controls))
        self.root.update()
        self.assertFalse(self.dialog.window.winfo_ismapped())
        self.assertEqual(self.errors, [])
        return self.dialog.widgets[1]

    def test_focus_and_static_click_are_typed_events(self):
        field = item("combo", style=2, editable=True)
        label = item("static", cid=2, style=0x10D, ownerDraw=True)
        widget = self.refresh(field, label)
        notify(widget, "<FocusIn>")
        notify(self.dialog.widgets[2], "<Button-1>")
        self.refresh(field, dict(label, style=0x0D))
        notify(self.dialog.widgets[2], "<Button-1>")
        self.assertEqual(self.commands, [("focus", dict(id=1)), ("click", dict(id=2))])

    def test_multiple_and_extended_selection(self):
        for extended in (False, True):
            with self.subTest(extended=extended):
                initial = item("list", multiple=True, extended=extended,
                               selected=[0, 2], caret=2, anchor=0)
                self.commands.clear()
                self.awaiting_edits.clear()
                widget = self.refresh(initial)
                self.assertEqual(widget.cget("selectmode"), "extended" if extended else "multiple")
                self.assertEqual(widget.curselection(), (0, 2))
                self.assertEqual(widget.index("active"), 2)
                self.assertEqual(widget.index("anchor"), 0)
                self.assertEqual(self.commands, [])
                widget.selection_set(1)
                widget.activate(1)
                notify(widget, "<<ListboxSelect>>")
                # The caret can remain on a now-unselected row.
                widget.selection_clear(1)
                notify(widget, "<<ListboxSelect>>")
                self.assertEqual(self.commands, [
                    ("select", dict(id=1, value=1, selected=[0, 1, 2], anchor=0)),
                    ("select", dict(id=1, value=1, selected=[0, 2], anchor=0)),
                ])
                self.refresh(initial)
                self.assertEqual(widget.index("active"), 1)
                self.awaiting_edits.clear()
                self.refresh(dict(initial, selected=[], enabled=False))
                self.assertEqual(widget.curselection(), ())
                self.assertEqual(len(self.commands), 2)

    def test_dropdown_selection_and_edit_are_distinct(self):
        # 0x800 means CBS_DISABLENOSCROLL on a combo, ES_READONLY on an edit.
        initial = item("combo", style=0x802, editable=True, limit=3)
        combo = self.refresh(initial)
        self.assertTrue(combo.selection_present())
        combo.current(1)
        notify(combo, "<<ComboboxSelected>>")
        self.dialog.flush()
        self.assertEqual(self.commands, [("select", dict(id=1, value=1))])
        self.refresh(initial)
        self.assertEqual(combo.get(), "B")
        self.awaiting_edits.clear()
        self.refresh(dict(initial, text="B", sel=1))
        combo.set("文😀字")
        combo.icursor("end")
        self.dialog.flush()
        self.assertEqual(self.commands[-1], ("edit", dict(id=1, text="文😀", caret=3)))
        self.awaiting_edits.clear()
        self.refresh(dict(initial, text="custom", sel=-1))
        self.assertEqual(combo.get(), "custom")
        self.assertEqual(len(self.commands), 2)

    def test_partial_unicode_selection_and_caret(self):
        initial = item("combo", style=2, editable=True, text="😀ab", editSelection=[2, 3])
        widget = self.refresh(initial)
        widget.delete("sel.first", "sel.last")
        widget.insert("insert", "中")
        self.dialog.flush()
        self.assertEqual(self.commands, [("edit", dict(id=1, text="😀中b", caret=3))])
        self.awaiting_edits.clear()
        text = self.refresh(item("edit", style=4, text="😀ab", editSelection=[2, 3]))
        self.assertEqual(text.get("sel.first", "sel.last"), "a")
        text.delete("sel.first", "sel.last")
        text.insert("insert", "文")
        self.dialog.flush()
        self.assertEqual(self.commands[-1], ("edit", dict(id=1, text="😀文b", caret=3)))

    def test_select_text_does_not_change_content(self):
        controls = [item("combo", style=2, editable=True, text="a😀b", editSelection=[0, 0]),
                    item("edit", 2, style=4, text="a😀b", editSelection=[0, 0])]
        combo = self.refresh(*controls)
        combo.selection_range(1, combo.index("end") - 1)
        notify(combo, "<ButtonRelease-1>")
        self.dialog.flush()
        text = self.dialog.widgets[2]
        text.mark_set("insert", "1.0 + 2 chars")
        notify(text, "<ButtonRelease-1>")
        self.dialog.flush()
        self.assertEqual(self.commands, [
            ("selectText", dict(id=1, start=1, end=3)),
            ("selectText", dict(id=2, start=3, end=3)),
        ])
        self.awaiting_edits.clear()
        self.refresh(*(dict(c, editSelection=[0, 4]) for c in controls))
        self.dialog.flush()
        self.assertTrue(combo.selection_present())
        self.assertEqual(text.get("sel.first", "sel.last"), "a😀b")
        self.assertEqual(len(self.commands), 2)

    def test_popup_cancel_and_confirm_current_option(self):
        combo = self.refresh(item("combo", style=3, dropped=False))
        # Exercise the registered pre-open callback without mapping a popup.
        combo.tk.call(combo.cget("postcommand"))
        self.dialog.check_popup(1)
        combo.tk.call(combo.cget("postcommand"))
        notify(combo, "<<ComboboxSelected>>")
        self.assertFalse(self.dialog.popup_timers)
        self.assertEqual(self.commands, [
            ("popup", dict(id=1, value=1)),
            ("popup", dict(id=1, value=0)),
            ("popup", dict(id=1, value=1)),
            ("select", dict(id=1, value=0)),
        ])

    def test_drawn_choices_keep_script_text(self):
        draw = [dict(text="显示", foreground=0x1256AB, background=0x112233,
                     height=26, state=0)]
        simple = item("combo", style=1, ownerDraw=True, draw=draw, editable=True,
                      text="B", sel=1)
        frame = self.refresh(simple)
        self.assertEqual(frame.listbox.itemcget("text0", "text"), "显示")
        self.assertEqual(frame.listbox.itemcget("text0", "fill"), "#1256ab")
        notify(frame.listbox, "<Button-1>", x=5, y=5)
        self.assertEqual(frame.entry.get(), "raw")
        self.assertEqual(self.commands, [("select", dict(id=1, value=0))])
        self.awaiting_edits.clear()
        drop = self.refresh(dict(simple, style=2))
        self.assertEqual(drop.listbox.itemcget("text0", "text"), "显示")
        drop.open(True)
        notify(drop.listbox, "<Button-1>", x=5, y=5)
        self.assertFalse(drop.opened)
        self.assertEqual(drop.entry.get(), "raw")
        self.assertEqual(self.commands[1:], [("popup", dict(id=1, value=1)),
                                            ("select", dict(id=1, value=0))])

    def test_variable_rows_scroll_and_extended_selection(self):
        self.dialog.scale = 1
        initial = item("list", h=47, ownerDraw=True, multiple=True, extended=True,
                       selected=[0], caret=0, anchor=0, itemHeight=25,
                       draw=[dict(height=20), dict(height=32), {}])
        rows = self.refresh(initial)
        self.assertEqual(rows.bounds, [0, 20, 52, 77])
        self.assertEqual([rows.hit(y) for y in (-1, 0, 19, 20, 46, 47)], [-1, 0, 0, 1, 1, -1])
        notify(rows, "<MouseWheel>", delta=-120)
        self.assertEqual(rows.offset, 20)
        notify(rows, "<Button-1>", x=5, y=32, state=4)
        rows.key(SimpleNamespace(keysym="Up", state=1))
        rows.key(SimpleNamespace(keysym="Home", state=4))
        self.assertEqual(self.commands, [
            ("select", dict(id=1, value=2, selected=[0, 2], anchor=2)),
            ("select", dict(id=1, value=1, selected=[1, 2], anchor=2)),
            ("select", dict(id=1, value=0, selected=[1, 2], anchor=2)),
        ])
        self.assertEqual(rows.offset, 0)
        self.awaiting_edits.clear()
        self.refresh(dict(initial, topIndex=1))
        self.assertEqual(rows.offset, 20)
        self.refresh(dict(initial, enabled=False))
        notify(rows, "<Button-1>", x=5, y=1)
        self.assertEqual(len(self.commands), 3)

    def test_popup_variable_rows_keyboard_commit_and_cancel(self):
        self.dialog.scale = 1
        initial = item("combo", style=3, ownerDraw=True, h=90,
                       draw=[dict(height=h) for h in (23, 33, 37)])
        combo = self.refresh(initial)
        rows = combo.listbox
        self.assertEqual(rows.bounds, [0, 23, 56, 93])
        combo.open(True)
        rows.key(SimpleNamespace(keysym="Down", state=0))
        combo.close(2)
        self.awaiting_edits.clear()
        self.refresh(dict(initial, sel=1))
        combo.open(True)
        combo.close(0)
        self.assertEqual(self.commands, [
            ("popup", dict(id=1, value=1)),
            ("select", dict(id=1, value=1, keepOpen=True)),
            ("popup", dict(id=1, value=2)),
            ("popup", dict(id=1, value=1)),
            ("popup", dict(id=1, value=0)),
        ])

    def test_resource_stream_shared_by_six_controls_and_released(self):
        self.dialog.scale = 1
        draw = [dict(text="caption", height=24, commands=[
            dict(op="rect", x=1, y=1, width=20, height=14, color=0x00CF60,
                 fill=0xFF9F00, stroke=2),
            dict(op="image", x=4, y=4, width=16, height=8, resource=7),
            dict(op="line", x1=1, y1=12, x2=19, y2=12, color=0xFF00CC, stroke=2),
        ])]
        controls = [item(kind, i, ownerDraw=True, draw=draw)
                    for i, kind in enumerate(("button", "static", "tab", "combo", "list"), 1)]
        controls.append(item("listview", 6, ownerDraw=True, draw=draw, columns=["A"],
                             widths=[100], rows=[["raw"]], row=0))
        button = self.refresh(*controls)
        self.assertIsNotNone(button.layer)
        field_height = self.dialog.widgets[4].place_info()["height"]
        first = dict(id=5, resource=7, width=4, height=1, offset=0,
                     data=base64.b64encode(bytes((255, 0, 0, 255, 0, 255, 255, 128))))
        last = dict(first, offset=8, data=base64.b64encode(bytes((0, 0, 255, 255)) * 2))
        self.dialog.image(first)
        self.assertFalse(self.dialog.resources)
        self.dialog.image(last)
        self.refresh(*controls)
        widgets = self.dialog.widgets
        self.assertEqual(widgets[4].place_info()["height"], field_height)
        for photo in [button.layer, widgets[2].layer, widgets[3].winfo_children()[0].layer,
                      widgets[4].listbox.photos[0], widgets[5].photos[0], widgets[6].photos[0]]:
            self.assertEqual(photo.get(1, 1), (0, 207, 96))
            self.assertEqual(photo.get(3, 3), (255, 159, 0))
            self.assertEqual(photo.get(4, 4), (255, 0, 0))
            self.assertEqual(photo.get(9, 4), (127, 207, 128))
            self.assertEqual(photo.get(19, 4), (0, 0, 255))
            self.assertEqual(photo.get(19, 12), (255, 0, 204))
        self.assertEqual(widgets[6].hit(21), -1)
        self.assertEqual(widgets[6].hit(22), 0)
        self.refresh(controls[0])  # The first referencing control was removed.
        self.assertEqual(button.layer.get(4, 4), (255, 0, 0))
        self.refresh(dict(controls[0], draw=[]))
        self.assertIsNone(button.layer)
        self.assertFalse(self.dialog.resources)
        self.refresh(*controls)
        self.dialog.image(first)
        self.refresh(dict(controls[0], draw=[]))
        self.dialog.image(last)  # A late chunk cannot resurrect a dropped ID.
        self.assertFalse(self.dialog.resources)
        self.assertFalse(self.dialog.images)
        self.assertEqual(self.commands, [])

    def test_drawn_controls_refresh_and_images(self):
        draw = [dict(text="显示", foreground=0x123456, background=0xABCDEF,
                     height=24, state=0)]
        controls = [item(kind, i, ownerDraw=True, draw=draw)
                    for i, kind in enumerate(("button", "static", "tab", "combo"), 1)]
        rows = [["raw", "detail"]]
        controls.append(item("listview", 5, ownerDraw=True, draw=draw, columns=["A", "B"],
                             widths=[50, 80], rows=rows, row=0))
        self.refresh(*controls)
        widgets = self.dialog.widgets
        self.assertEqual(widgets[1].cget("foreground"), "#123456")
        self.assertEqual(widgets[2].cget("background"), "#abcdef")
        self.assertEqual(widgets[3].winfo_children()[0].cget("text"), "显示")
        self.assertEqual(widgets[4].drop.cget("text"), "显示")
        view = widgets[5]
        self.assertEqual([view.itemcget(k, "text") for k in view.find_withtag("text0")],
                         ["显示", "detail"])
        self.assertEqual(rows, [["raw", "detail"]])
        for cid in (1, 2):
            self.dialog.image(dict(id=cid, width=1, height=1, offset=0,
                                   data=base64.b64encode(b"\xff" * 4)))
            self.assertTrue(widgets[cid].cget("image"))
        self.refresh(*(dict(c, draw=[], enabled=False) for c in controls))
        self.assertEqual(widgets[1].cget("text"), "raw")
        self.assertNotEqual(widgets[1].cget("foreground"), "#123456")
        widgets[1].invoke()
        widgets[3].winfo_children()[1].invoke()
        self.assertEqual(self.commands, [])


if __name__ == "__main__":
    unittest.main()
