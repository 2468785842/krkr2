"""用 Tk 演示 Core 与 WIN32Dialog 共用的 stdio 客户端，默认运行自制夹具的临时副本。"""

import argparse
import base64
import json
import math
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

try:
    import tkinter as tk
    from tkinter import ttk
except ImportError:
    tk = None
else:
    from dialog_rows import DrawCombo, DrawRows

from dialog_drawing import drawing, paint, rgba_png

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests/smoke/core"))
from console_io import ensure_utf8_console

CAPABILITIES = ["template", "rgba8"]
ES_MULTILINE = 0x4
ES_PASSWORD = 0x20
ES_READONLY = 0x800
CBS_SIMPLE = 1
SS_NOTIFY = 0x100


def simple_combo(item):
    return (item["type"] == "combo" and item.get("editable", False) and
            item["style"] & 3 == CBS_SIMPLE)


def utf16_units(text):
    return len(text.encode("utf-16-le")) // 2


def prefix(text, units):
    # A limit in the middle of a surrogate pair drops that entire character.
    return text.encode("utf-16-le")[:2 * units].decode("utf-16-le", "ignore")


def edit_positions(widget, text):
    """Return UTF-16 (caret, start, end), independent of Tk's indexing convention."""
    if isinstance(widget, tk.Text):
        length = utf16_units(text)

        def position(index):
            return min(length, utf16_units(widget.get("1.0", index)))

        selected = widget.tag_ranges("sel")
    else:
        # Entry indices count UTF-16 units on Tk 8.6 and code points on Tk 9.
        points = widget.index("end") == len(text)

        def position(index):
            pos = widget.index(index)
            return utf16_units(text[:pos]) if points else pos

        selected = ("sel.first", "sel.last") if widget.selection_present() else ()
    caret = position("insert")
    if selected:
        return caret, position(selected[0]), position(selected[-1])
    return caret, caret, caret


def read_events(stream, events):
    """Keep pipe IO off the Tk thread. A full event queue slows the reader."""
    try:
        while line := stream.readline(1024 * 1024 + 2):
            if len(line) > 1024 * 1024 + 1 or not line.endswith(b"\n"):
                raise ValueError("oversized or truncated dialog event")
            events.put(json.loads(line.decode("utf-8")))
        events.put(None)
    except (ValueError, OSError) as exc:
        events.put(exc)


def write_commands(stream, commands, events):
    try:
        while (line := commands.get()) is not None:
            stream.write(line)
            stream.flush()
    except OSError as exc:
        events.put(exc)


class Dialog:
    def __init__(self, client, key):
        self.client = client
        self.key = key
        self.window = tk.Toplevel(client.root)
        self.window.protocol("WM_DELETE_WINDOW", self.cancel)
        self.window.bind("<Escape>", lambda _: self.cancel())
        self.window.bind("<Return>", self.accept)
        self.scale = max(1, self.window.winfo_fpixels("1i") / 96)
        self.widgets = {}
        self.items = {}
        self.edits = {}
        self.edit_ranges = {}
        self.moved = set()
        self.selections = {}
        self.popup_timers = {}
        self.scrolls = {}
        self.pending = {}
        self.images = {}
        self.resources = {}
        self.resource_users = {}
        self.timer = None
        self.focus = None
        self.visible = self.modal = False
        self.updating = False

    def send(self, command, **fields):
        return self.client.send(command, dialog=self.key[0], generation=self.key[1],
                                **fields)

    def active(self, cid):
        item = self.items.get(cid)
        return self.visible and item and item["visible"] and item["enabled"]

    def cancel(self):
        if self.visible:
            if self.popup_timers:
                self.dismiss_popup(next(iter(self.popup_timers)))
                return
            self.flush()
            self.send("cancel")

    def accept(self, event):
        if isinstance(event.widget, (tk.Text, ttk.Combobox)):
            return
        default = 1
        for cid, item in self.items.items():
            if item["type"] != "button":
                continue
            if self.widgets[cid] is event.widget:
                default = cid
                break
            if item["style"] & 0xF == 1:  # BS_DEFPUSHBUTTON
                default = cid
        if self.active(default) and self.items[default]["type"] == "button":
            self.action("click", default)
            return "break"

    def destroy(self):
        self.visible = False
        if self.timer is not None:
            self.window.after_cancel(self.timer)
        for timer in self.popup_timers.values():
            self.window.after_cancel(timer)
        self.window.destroy()
        self.images.clear()
        self.resources.clear()
        self.resource_users.clear()

    def changed(self, *_):
        if self.updating:
            return
        if self.timer is not None:
            self.window.after_cancel(self.timer)
        self.timer = self.window.after(120, self.flush)

    def watch_editor(self, cid, widget):
        # Each control owns its selection. Tk's shared selection otherwise
        # clears a previous edit when a combo receives a remote range.
        widget.configure(exportselection=False)
        # Only physical gestures mark a selection dirty. Applying a remote
        # CB_SETEDITSEL or EM_SETSEL must not echo the same command.
        def moved(_):
            if not self.updating and self.active(cid):
                self.moved.add(cid)
                self.changed()

        for event in ("<ButtonRelease-1>", "<B1-Motion>", "<KeyRelease>"):
            widget.bind(event, moved, add="+")

    def scroll(self, cid, value):
        if self.updating or not self.active(cid):
            return
        self.scrolls[cid] = round(float(value))
        if self.timer is None:
            self.timer = self.window.after(30, self.flush)

    def text(self, cid):
        value, _ = self.edits[cid]
        if value is None:
            return self.widgets[cid].get("1.0", "end-1c")
        return value.get()

    def set_text(self, cid, text):
        value, _ = self.edits[cid]
        self.edits[cid] = value, text
        if value is None:
            widget = self.widgets[cid]
            widget.configure(state="normal")
            widget.delete("1.0", "end")
            widget.insert("1.0", text)
            widget.edit_modified(False)
        else:
            value.set(text)

    def flush(self):
        if self.timer is not None:
            self.window.after_cancel(self.timer)
            self.timer = None
        for cid, (value, submitted) in self.edits.items():
            item = self.items[cid]
            if not self.active(cid):
                continue
            text = self.text(cid)
            if text == submitted and cid not in self.moved:
                continue
            widget = self.widgets[cid]
            caret, start, end = edit_positions(getattr(widget, "entry", widget), text)
            limit = item.get("limit", 0)
            if text != submitted and limit > 0 and utf16_units(text) > limit:
                text = prefix(text, limit)
                size = utf16_units(text)
                caret, start, end = min(caret, size), min(start, size), min(end, size)
                self.set_text(cid, text)
            if text != submitted:
                if item["type"] == "edit" and item["style"] & ES_READONLY:
                    continue
                if item["type"] == "combo":
                    self.selections[cid] = -1
                self.edits[cid] = value, text
                self.pending[cid] = self.send("edit", id=cid, text=text, caret=caret)
                self.edit_ranges[cid] = (caret, caret)
            if cid in self.moved and (start, end) != self.edit_ranges.get(cid):
                self.edit_ranges[cid] = start, end
                self.pending[cid] = self.send("selectText", id=cid, start=start, end=end)
        self.moved.clear()
        for cid, pos in self.scrolls.items():
            if self.active(cid):
                self.pending[cid] = self.send("scroll", id=cid, value=pos)
        self.scrolls.clear()

    def action(self, command, cid, **fields):
        if not self.updating and self.active(cid):
            self.flush()  # A Save click must follow the latest IME commit.
            request = self.send(command, id=cid, **fields)
            if command == "popup":
                self.pending[cid] = request

    def post_popup(self, cid):
        if cid not in self.popup_timers and self.active(cid):
            if not self.items[cid].get("dropped"):
                self.action("popup", cid, value=1)
            self.popup_timers[cid] = self.window.after(80, self.check_popup, cid)

    def check_popup(self, cid):
        # ttk.Combobox exposes its pressed state while the list is mapped,
        # but has no virtual event for closing without a selection.
        widget = self.widgets[cid]
        open_now = widget.instate(["pressed"])
        if open_now and self.active(cid):
            self.popup_timers[cid] = self.window.after(80, self.check_popup, cid)
        else:
            self.dismiss_popup(cid)

    def dismiss_popup(self, cid):
        self.window.after_cancel(self.popup_timers.pop(cid))
        self.action("popup", cid, value=0)

    def select(self, cid, index, selected=None, anchor=None, *, keep_open=False, confirm=False):
        # Tk posts virtual events asynchronously for programmatic changes too.
        if self.updating or not self.active(cid):
            return
        state = index if selected is None else (index, selected, anchor)
        if cid in self.popup_timers:
            # Confirming the current option is also a popup commit.
            self.window.after_cancel(self.popup_timers.pop(cid))
        elif not confirm and state == self.selections.get(cid):
            return
        item = self.items[cid]
        if item["type"] == "combo" and item.get("editable") and index >= 0:
            # Choosing an option also changes Tk's textvariable. This is one
            # selection notification, with no synthetic CBN_EDITCHANGE.
            self.set_text(cid, item["list"][index])
            self.moved.discard(cid)
        self.selections[cid] = state
        self.flush()
        fields = {} if selected is None else {"selected": list(selected), "anchor": anchor}
        if keep_open:
            fields["keepOpen"] = True
        self.pending[cid] = self.send("select", id=cid, value=index, **fields)

    def list_box(self, parent, cid):
        widget = tk.Listbox(parent, exportselection=False)

        def changed(_):
            selected = widget.curselection()
            if self.items[cid].get("multiple"):
                if widget.size():
                    caret = widget.index("active")
                    anchor = widget.index("anchor")
                    self.select(cid, caret, selected, anchor if anchor < widget.size() else caret)
            else:
                self.select(cid, selected[0] if selected else -1)

        # Tk fires ListboxSelect on press but updates the active row on release.
        def activate(event):
            if self.active(cid) and self.items[cid].get("multiple"):
                widget.activate(widget.nearest(event.y))
                if not self.items[cid].get("extended"):
                    widget.selection_anchor("active")

        widget.bind("<<ListboxSelect>>", changed)
        widget.bind("<Button-1>", activate)
        widget.bind("<B1-Motion>", activate)
        widget.bind("<KeyRelease>", lambda e: changed(e)
                    if self.items[cid].get("multiple") else None)
        return widget

    def edit_variable(self, cid):
        value = tk.StringVar(self.window)
        self.edits[cid] = value, ""
        value.trace_add("write", self.changed)
        return value

    def make_widget(self, item):
        kind, cid, style = item["type"], item["id"], item["style"]
        if kind == "edit":
            if style & ES_MULTILINE:
                self.edits[cid] = None, ""
                widget = tk.Text(self.window, wrap="word", undo=True)

                def modified(_):
                    if widget.edit_modified():
                        widget.edit_modified(False)
                        self.changed()

                widget.bind("<<Modified>>", modified)
                return widget
            return ttk.Entry(self.window, textvariable=self.edit_variable(cid))
        if kind == "button":
            button = tk.Button if item.get("ownerDraw") else ttk.Button
            widget = button(self.window, command=lambda: self.action("click", cid))
            widget.bind("<Return>", self.accept)
            return widget
        if kind == "static" and item.get("ownerDraw"):
            return tk.Label(self.window)
        if kind in ("check", "radio"):
            widget = (ttk.Radiobutton(self.window, value=1) if kind == "radio"
                      else ttk.Checkbutton(self.window))
            # The host owns WS_GROUP boundaries and updates the other radios.
            widget.value = tk.IntVar(self.window)
            widget.configure(variable=widget.value, command=lambda: self.action(
                "check", cid, value=widget.value.get()))
            return widget
        if item.get("ownerDraw") and kind in ("list", "listview"):
            return DrawRows(self.window, self, cid)
        if kind == "list":
            return self.list_box(self.window, cid)
        if kind == "combo":
            if item.get("ownerDraw"):
                return DrawCombo(self.window, self, item)
            if simple_combo(item):
                widget = ttk.Frame(self.window)
                widget.entry = ttk.Entry(widget, textvariable=self.edit_variable(cid))
                widget.entry.pack(fill="x")
                widget.listbox = self.list_box(widget, cid)
                widget.listbox.pack(fill="both", expand=True)
                return widget
            if item.get("editable"):
                widget = ttk.Combobox(self.window, textvariable=self.edit_variable(cid))
            else:
                widget = ttk.Combobox(self.window, state="readonly")
            widget.configure(postcommand=lambda: self.post_popup(cid))
            widget.bind("<<ComboboxSelected>>", lambda _: self.select(cid, widget.current()))
            return widget
        if kind == "listview":
            widget = ttk.Treeview(self.window, selectmode="browse", show="headings")
            widget.bind("<<TreeviewSelect>>", lambda _: self.select(
                cid, int(next(iter(widget.selection()), -1))))
            return widget
        if kind == "tab":
            if item.get("ownerDraw"):
                return ttk.Frame(self.window)
            widget = ttk.Notebook(self.window)
            widget.bind("<<NotebookTabChanged>>", lambda _: self.select(
                cid, widget.index("current") if widget.select() else -1))
            return widget
        if kind in ("slider", "scroll"):
            widget = ttk.Scale(self.window, command=lambda pos: self.scroll(cid, pos))
            widget.bind("<ButtonRelease-1>", lambda _: self.flush())
            return widget
        if kind == "progress":
            return ttk.Progressbar(self.window)
        if kind == "group":
            return ttk.LabelFrame(self.window)
        return ttk.Label(self.window)

    def update_list(self, widget, item, labels, old):
        cid = item["id"]
        multiple = item.get("multiple")
        mode = "extended" if item.get("extended") else "multiple" if multiple else "browse"
        widget.configure(state="normal", selectmode=mode)
        if item["list"] != old.get("list"):
            widget.delete(0, "end")
            if labels:
                widget.insert("end", *labels)
        sel = item["sel"]
        selected = tuple(i for i in (item["selected"] if multiple else [sel])
                         if 0 <= i < len(labels))
        caret = item["caret"] if multiple else sel
        anchor = item["anchor"] if multiple else sel
        if widget.curselection() != selected:
            widget.selection_clear(0, "end")
            for index in selected:
                widget.selection_set(index)
        if 0 <= caret < len(labels):
            widget.activate(caret)
            if item["list"] != old.get("list") or caret != old.get("caret" if multiple else "sel"):
                widget.see(caret)
        if 0 <= anchor < len(labels):
            widget.selection_anchor(anchor)
        if multiple:
            self.selections[cid] = (widget.index("active"), selected, widget.index("anchor"))
        widget.configure(state="normal" if item["enabled"] else "disabled")

    def update_draw_tabs(self, widget, item, old, size):
        cid = item["id"]
        labels = item["list"]
        if labels != old.get("list"):
            for child in widget.winfo_children():
                child.destroy()
            for i in range(len(labels)):
                tk.Button(widget, command=lambda i=i: self.select(cid, i)).pack(
                    side="left", anchor="n")
        for i, button in enumerate(widget.winfo_children()):
            row = drawing(item, i)
            w = max(1, size[0] // len(labels) - 4)
            h = max(1, min(size[1], round((row.get("height") or 22) * self.scale)) - 4)
            paint(button, row, labels[i], (w, h), self)
            button.configure(relief="sunken" if item["sel"] == i else "raised",
                             padx=0, pady=0, state="normal" if item["enabled"] else "disabled")

    def update_choices(self, widget, item, old, pending, size):
        kind, cid = item["type"], item["id"]
        if isinstance(widget, (DrawRows, DrawCombo)):
            if not pending:
                if item.get("multiple"):
                    self.selections[cid] = item["caret"], tuple(item["selected"]), item["anchor"]
                else:
                    self.selections[cid] = item["row"] if kind == "listview" else item["sel"]
            widget.sync(item, size, pending)
            return
        if kind == "tab" and item.get("ownerDraw"):
            self.selections[cid] = item["sel"]
            self.update_draw_tabs(widget, item, old, size)
            return
        if (pending and item["list"] == old.get("list") and
                item.get("rows") == old.get("rows") and item.get("draw") == old.get("draw")):
            if kind == "list" or simple_combo(item):
                view = widget if kind == "list" else widget.listbox
                view.configure(state="normal" if item["enabled"] else "disabled")
            return
        if kind == "listview":
            cols, widths, rows = item["columns"], item["widths"], item["rows"]
            if any(item.get(k) != old.get(k)
                   for k in ("columns", "widths", "rows", "draw", "itemHeight")):
                height = round(item.get("itemHeight", 0) * self.scale)
                style = f"Row{height}.Treeview" if height else "Treeview"
                if height:
                    ttk.Style(widget).configure(style, rowheight=height)
                widget.configure(style=style)
                keys = [f"c{i}" for i in range(max(len(cols), 1))]
                widget.configure(columns=keys, show="headings" if cols else "")
                for i, key in enumerate(keys):
                    if cols:
                        widget.heading(key, text=cols[i])
                    if i < len(widths) and widths[i] > 0:
                        widget.column(key, width=round(widths[i] * self.scale))
                widget.delete(*widget.get_children())
                for i, values in enumerate(rows):
                    widget.insert("", "end", iid=str(i), values=values)
            row = item["row"]
            target = (str(row),) if 0 <= row < len(rows) else ()
            self.selections[cid] = row if target else -1
            if widget.selection() != target:
                widget.selection_set(target)
                if target:
                    widget.focus(target[0])
                    widget.see(target[0])
            return
        labels, sel = item["list"], item["sel"]
        valid = 0 <= sel < len(labels)
        self.selections[cid] = sel if valid else -1
        if kind == "tab":
            if labels != old.get("list"):
                for page in widget.winfo_children():
                    page.destroy()
                for label in labels:
                    widget.add(ttk.Frame(widget), text=label)
            if valid:
                widget.select(sel)
            if widget.select():
                self.selections[cid] = widget.index("current")
        elif kind == "combo" and not simple_combo(item):
            widget.configure(values=labels)
            if item.get("editable"):
                # The editor may contain text that is not a list option.
                return
            if valid:
                widget.current(sel)
            else:
                widget.set("")
        else:
            self.update_list(widget.listbox if simple_combo(item) else widget, item, labels, old)

    def update_edit(self, widget, item, old, pending):
        cid, style = item["id"], item["style"]
        _, submitted = self.edits[cid]
        can_update = not pending and self.text(cid) == submitted and cid not in self.moved
        if can_update and item["text"] != submitted:
            self.set_text(cid, item["text"])
        if isinstance(widget, tk.Text):
            editable = item["enabled"] and not style & ES_READONLY
            widget.configure(state="normal" if editable else "disabled")
        elif item["type"] == "edit":
            widget.configure(show="*" if style & ES_PASSWORD else "")
            widget.state(["readonly" if style & ES_READONLY else "!readonly"])
        else:
            widget.state(["!disabled" if item["enabled"] else "disabled"])
        if (can_update and "editSelection" in item and
                (tuple(item["editSelection"]) != self.edit_ranges.get(cid) or
                 item["text"] != old.get("text"))):
            start, end = item["editSelection"]
            self.edit_ranges[cid] = start, end
            if isinstance(widget, tk.Text) or widget.index("end") == len(item["text"]):
                start, end = (len(prefix(item["text"], n)) if n >= 0 else n
                              for n in (start, end))
            if isinstance(widget, tk.Text):
                widget.tag_remove("sel", "1.0", "end")
                if start >= 0:
                    last = "end-1c" if end < 0 else f"1.0 + {end} chars"
                    widget.tag_add("sel", f"1.0 + {start} chars", last)
                    widget.mark_set("insert", last)
            else:
                widget.selection_clear()
                if start >= 0:
                    widget.selection_range(start, "end" if end < 0 else end)
                    widget.icursor("end" if end < 0 else end)

    def update_item(self, item, old):
        cid, kind, style = item["id"], item["type"], item["style"]
        if cid not in self.widgets:
            widget = self.widgets[cid] = self.make_widget(item)
            if kind == "static":
                widget.bind("<Button-1>", lambda _: self.action("click", cid)
                            if self.items[cid]["style"] & SS_NOTIFY else None)
            elif kind in ("combo", "list", "edit", "button", "check", "radio", "listview", "tab"):
                def focused(_):
                    if self.focus != cid:
                        self.action("focus", cid)
                target = (widget.field if isinstance(widget, DrawCombo)
                          else getattr(widget, "entry", widget))
                target.bind("<FocusIn>", focused, add="+")
                if isinstance(widget, DrawCombo) and widget.simple:
                    widget.listbox.bind("<FocusIn>", focused, add="+")
            if cid in self.edits:
                self.watch_editor(cid, getattr(widget, "entry", widget))
        widget = self.widgets[cid]
        x, y, w, h = (round(item[k] * self.scale) for k in ("x", "y", "w", "h"))
        if item["visible"]:
            if kind == "combo" and not simple_combo(item):
                # Win32 height includes the dropdown.
                base = (widget.base_height if isinstance(widget, DrawCombo)
                        else widget.winfo_reqheight())
                h = min(h, max(base, round((item.get("editHeight") or 22) * self.scale)))
            widget.place(x=x, y=y, width=w, height=h)
            if kind in ("group", "tab"):
                widget.lower()
        else:
            widget.place_forget()
        pending = self.pending.get(cid) in self.client.awaiting_edits
        if kind == "edit":
            self.update_edit(widget, item, old, pending)
        elif kind in ("combo", "list", "tab", "listview"):
            self.update_choices(widget, item, old, pending, (w, h))
            if kind == "combo" and item.get("editable"):
                self.update_edit(getattr(widget, "entry", widget), item, old, pending)
        elif kind in ("slider", "scroll"):
            vertical = style & (1 if kind == "scroll" else 2)
            widget.configure(from_=item["min"], to=item["max"],
                             orient="vertical" if vertical else "horizontal")
            if not pending and cid not in self.scrolls:
                widget.configure(value=item["pos"])
        elif kind == "progress":
            widget.configure(maximum=max(1, item["max"] - item["min"]),
                             value=item["pos"] - item["min"],
                             orient="vertical" if style & 4 else "horizontal")
        else:
            if item.get("ownerDraw") and kind in ("button", "static"):
                paint(widget, drawing(item), item["text"], (w, h), self)
                widget.configure(state="normal" if item["enabled"] else "disabled")
            else:
                widget.configure(text=item["text"])
            if kind in ("check", "radio"):
                widget.value.set(int(bool(item["check"])))
                widget.state(["alternate" if item["check"] == 2 else "!alternate"])
            elif kind == "static":
                align = {1: "center", 2: "right"}.get(style & 0x1F, "left")
                widget.configure(anchor={"left": "w", "center": "center", "right": "e"}[align],
                                 justify=align, wraplength=max(1, w))
            elif kind == "bitmap":
                widget.configure(anchor="center")
        if isinstance(widget, ttk.Widget):
            widget.state(["!disabled" if item["enabled"] else "disabled"])

    def update(self, event):
        self.window.title(event["title"])
        w, h = (round(event[k] * self.scale) for k in ("width", "height"))
        self.window.geometry(f"{w}x{h}")
        self.visible = event["visible"]
        self.modal = not event["modeless"]
        old = self.items
        self.items = {item["id"]: item for item in event["items"]}
        self.track_resources()
        self.updating = True
        try:
            for cid, item in old.items():
                current = self.items.get(cid)
                if (current and current["type"] == item["type"] and
                        current.get("ownerDraw") == item.get("ownerDraw") and
                        current.get("editable") == item.get("editable") and
                        simple_combo(item) == simple_combo(current) and
                        (item["type"] != "edit" or
                         not (item["style"] ^ current["style"]) & ES_MULTILINE)):
                    continue
                widget = self.widgets.pop(cid)
                if isinstance(widget, DrawCombo):
                    widget.close()
                widget.destroy()
                if cid in self.popup_timers:
                    self.window.after_cancel(self.popup_timers.pop(cid))
                self.moved.discard(cid)
                for cache in (self.edits, self.edit_ranges, self.selections,
                              self.images, self.scrolls, self.pending):
                    cache.pop(cid, None)
                if self.focus == cid:
                    self.focus = None
            for cid, item in self.items.items():
                self.update_item(item, old.get(cid, {}) if cid in self.widgets else {})
        finally:
            self.updating = False
        if not self.visible:
            self.window.withdraw()
            self.focus = None
            return
        if self.window.state() == "withdrawn":
            self.window.deiconify()
        if event.get("activate"):
            self.window.lift()
            self.window.focus_set()
        focus = event.get("focus")
        if focus != self.focus:
            self.focus = focus
            if self.active(focus):
                widget = self.widgets[focus]
                target = (widget.field if isinstance(widget, DrawCombo)
                          else getattr(widget, "entry", widget))
                target.focus_set()

    def track_resources(self):
        # Resource IDs are local to this Dialog instance (dialog + generation).
        # A partial upload can outlive its first control if another still uses it.
        users = {}
        for cid, item in self.items.items():
            for row in item.get("draw", ()):
                for command in row.get("commands", ()):
                    if command["op"] == "image":
                        users.setdefault(command["resource"], set()).add(cid)
        for rid in self.resource_users.keys() - users.keys():
            self.resources.pop(rid, None)
            self.images.pop(("resource", rid), None)
        self.resource_users = users

    def image(self, event):
        cid, w, h = event["id"], event["width"], event["height"]
        resource = event.get("resource")
        if resource is not None:
            if type(resource) is not int or resource <= 0:
                raise ValueError("invalid drawing resource")
            if resource not in self.resource_users:
                return
            key = ("resource", resource)
        elif cid in self.widgets:
            key = cid
        else:
            return
        if min(w, h) <= 0 or w * h * 4 > 16 * 1024 * 1024:
            raise ValueError("invalid preview dimensions")
        if event["offset"] == 0:
            self.images[key] = (w, h, bytearray())
        if key not in self.images:
            raise ValueError("missing first dialog image chunk")
        width, height, pixels = self.images[key]
        if (width, height) != (w, h) or event["offset"] != len(pixels):
            raise ValueError("out-of-order dialog preview")
        pixels.extend(base64.b64decode(event["data"], validate=True))
        if len(pixels) > w * h * 4:
            raise ValueError("oversized dialog preview")
        if len(pixels) == w * h * 4:
            del self.images[key]
            if resource is not None:
                self.resources[resource] = (w, h, pixels)
                self.updating = True
                try:
                    for target in self.resource_users[resource]:
                        item = self.items[target]
                        self.update_item(item, item)
                finally:
                    self.updating = False
                return
            photo = tk.PhotoImage(master=self.window, data=rgba_png(w, h, pixels))
            widget = self.widgets[cid]
            box = widget.place_info()
            if box:
                fit = min(int(box["width"]) / w, int(box["height"]) / h,
                          math.sqrt(4 * 1024 * 1024 / (w * h)))
                if 0 < fit < 1:
                    photo = photo.subsample(math.ceil(1 / fit))
                elif fit >= 2:
                    photo = photo.zoom(int(fit))
            widget.photo = photo  # Keep the Tcl image alive until the dialog closes.
            widget.configure(image=photo)
            if self.items[cid].get("ownerDraw"):
                widget.configure(compound="center")


class Client:
    def __init__(self, root, process):
        self.root = root
        self.dialogs = {}
        self.request = self.seq = 0
        self.awaiting_edits = set()
        self.session = None
        self.ready = False
        self.grabbed = None
        self.events = queue.Queue(32)
        self.commands = queue.Queue(64)
        threading.Thread(target=read_events, args=(process.stdout, self.events),
                         daemon=True).start()
        threading.Thread(target=write_commands,
                         args=(process.stdin, self.commands, self.events),
                         daemon=True).start()

    def send(self, command, **fields):
        self.request += 1
        msg = dict(v=1, session=self.session, request=self.request,
                   command=command, **fields)
        line = json.dumps(msg, ensure_ascii=False).encode("utf-8")
        if len(line) > 65536:
            raise ValueError("oversized dialog command")
        self.commands.put_nowait(line + b"\n")
        if command in ("edit", "scroll", "select", "selectText", "popup"):
            self.awaiting_edits.add(self.request)
        return self.request

    def handle(self, event):
        self.seq += 1
        kind = event["event"]
        if event["v"] != 1 or event["seq"] != self.seq:
            raise ValueError("wrong dialog protocol version or sequence")
        if self.session is None:
            if kind != "hello" or not set(CAPABILITIES).issubset(event["capabilities"]):
                raise ValueError("incompatible dialog host")
            self.session = event["session"]
            self.send("hello", capabilities=CAPABILITIES)
        elif event["session"] != self.session:
            raise ValueError("unexpected dialog session")
        elif kind == "ready":
            self.ready = True
        elif kind in ("ack", "error"):
            self.awaiting_edits.discard(event["request"])
            if kind == "error":
                print("Dialog error", event, file=sys.stderr)
        elif self.ready and kind in ("create", "update", "image", "close"):
            key = event["dialog"], event["generation"]
            if kind == "create":
                for existing in list(self.dialogs):
                    if existing[0] != key[0]:
                        continue
                    if existing[1] >= key[1]:
                        return
                    self.dialogs.pop(existing).destroy()
                self.dialogs[key] = Dialog(self, key)
            if key not in self.dialogs:
                return
            if kind == "close":
                self.dialogs.pop(key).destroy()
                print("Dialog", key, "result", event["result"])
            elif kind == "image":
                self.dialogs[key].image(event)
                return
            else:
                self.dialogs[key].update(event)
            # A nested modal owns input until hidden or closed. Re-establish
            # the previous grab even if a modeless window also received updates.
            modal = next((d.window for d in reversed(self.dialogs.values())
                          if d.visible and d.modal), None)
            if self.grabbed is not modal:
                if self.grabbed is not None and self.grabbed.winfo_exists():
                    self.grabbed.grab_release()
                if modal is not None:
                    modal.grab_set()
                self.grabbed = modal

    def pump(self):
        for _ in range(16):
            try:
                event = self.events.get_nowait()
            except queue.Empty:
                break
            if event is None:
                self.root.quit()
                return
            if isinstance(event, Exception):
                raise event
            self.handle(event)
        self.root.after(10, self.pump)

    def ping(self):
        if self.dialogs:
            self.send("ping")
        self.root.after(10000, self.ping)


def run(engine, game):
    root = tk.Tk()
    root.withdraw()
    errors = []

    def failed(_, exc, _trace):
        errors.append(exc)
        root.quit()

    root.report_callback_exception = failed
    with subprocess.Popen([str(engine), "--dialog=stdio", "--game", str(game)],
                          cwd=engine.parent, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as process:
        client = Client(root, process)
        try:
            root.after(0, client.pump)
            root.after(10000, client.ping)
            root.mainloop()
            if errors:
                raise errors[0]
            return process.wait(timeout=5)
        finally:
            if process.poll() is None:
                process.terminate()
            if not client.commands.full():
                client.commands.put_nowait(None)
            root.destroy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True, help="krkr2 可执行文件")
    parser.add_argument("--game", type=Path, help="可选，自制场景或游戏隔离副本")
    args = parser.parse_args()
    if tk is None:
        parser.error("需要 Tk 8.6 和 Python tkinter")
    engine = args.engine.resolve(strict=True)
    if args.game:
        return run(engine, args.game.resolve(strict=True))
    (ROOT / "out").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="dialog-client-", dir=ROOT / "out") as target:
        shutil.copytree(ROOT / "tests/unit/data/dialog_host", target,
                        dirs_exist_ok=True, ignore=shutil.ignore_patterns("savedata"))
        return run(engine, target)


if __name__ == "__main__":
    ensure_utf8_console()
    sys.exit(main())
