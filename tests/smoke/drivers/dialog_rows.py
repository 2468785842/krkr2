"""Variable-height owner-drawn lists, report views and combo popups for Tk."""

from bisect import bisect_right
import tkinter as tk
from tkinter import font, ttk

from dialog_drawing import colors, drawing, layer, paint


class DrawRows(tk.Canvas):
    """Keep a single prefix sum for rendering, pointer hits and keyboard paging."""

    def __init__(self, parent, dialog, cid, choose=None):
        super().__init__(parent, takefocus=True, borderwidth=0, highlightthickness=0)
        self.dialog, self.cid, self.choose = dialog, cid, choose
        self.font = font.nametofont("TkDefaultFont", root=self)
        self.bar = ttk.Scrollbar(self, orient="vertical", command=self.scroll)
        self.bounds = [0]
        self.offset = self.header = 0
        self.width = self.height = 1
        self.item = {}
        self.selected = set()
        self.caret = self.anchor = -1
        self.focused = False
        self.adding = True
        self.photos = {}
        self.bind("<Configure>", self.resize)
        self.bind("<Button-1>", self.press)
        self.bind("<B1-Motion>", self.drag)
        self.bind("<KeyPress>", self.key)
        self.bind("<MouseWheel>", lambda e: self.wheel(-1 if e.delta > 0 else 1))
        self.bind("<Button-4>", lambda _: self.wheel(-1))
        self.bind("<Button-5>", lambda _: self.wheel(1))
        self.bind("<FocusIn>", lambda _: self.set_focus(True))
        self.bind("<FocusOut>", lambda _: self.set_focus(False))

    def set_focus(self, focused):
        self.focused = focused
        self.render()

    def sync(self, item, size, pending):
        view = item["type"] == "listview"
        count = len(item["rows"] if view else item["list"])
        scale = self.dialog.scale
        old_top = self.item.get("topIndex", 0)
        self.item = item
        self.header = round(22 * scale) if view and item.get("columns") else 0
        self.bounds = [0]
        total = 0
        for i in range(count):
            total += max(1, drawing(item, i).get("height") or item.get("itemHeight") or 22)
            self.bounds.append(round(total * scale))
        if not self.winfo_ismapped():
            self.width, self.height = size
        previous = self.caret
        if not pending or previous >= count:
            if item.get("multiple"):
                self.selected = set(item["selected"])
                self.caret, self.anchor = item["caret"], item["anchor"]
            else:
                self.caret = self.anchor = item["row"] if view else item["sel"]
                self.selected = {self.caret} if self.caret >= 0 else set()
        top = item.get("topIndex", 0)
        if top != old_top and 0 <= top < count:
            self.offset = self.bounds[top]
        elif previous != self.caret:
            self.reveal()
        self.render()

    @property
    def viewport(self):
        return max(1, self.height - self.header)

    def resize(self, event):
        self.width, self.height = event.width, event.height
        self.render()

    def hit(self, y):
        if not self.header <= y < self.height:
            return -1
        i = bisect_right(self.bounds, y - self.header + self.offset) - 1
        return i if i < len(self.bounds) - 1 else -1

    def reveal(self):
        if 0 <= self.caret < len(self.bounds) - 1:
            y, end = self.bounds[self.caret:self.caret + 2]
            self.offset = min(y, max(self.offset, end - self.viewport))

    def scroll(self, action, amount, unit=None):
        if not self.dialog.active(self.cid):
            return
        if action == "moveto":
            self.offset = round(float(amount) * self.bounds[-1])
        elif unit == "pages":
            self.offset += int(amount) * self.viewport
        else:
            index = bisect_right(self.bounds, self.offset) - 1
            if int(amount) < 0 and self.bounds[index] < self.offset:
                index += 1
            self.offset = self.bounds[max(0, min(len(self.bounds) - 1, index + int(amount)))]
        self.render()

    def wheel(self, amount):
        self.scroll("scroll", amount, "units")
        return "break"

    def press(self, event):
        index = self.hit(event.y)
        if index >= 0 and self.dialog.active(self.cid):
            self.focus_set()
            self.pick(index, event.state)
        return "break"

    def drag(self, event):
        if self.choose or not self.item.get("multiple"):
            return
        if event.y < 0 or event.y >= self.height:
            self.wheel(-1 if event.y < 0 else 1)
        index = self.hit(max(0, min(self.height - 1, event.y)))
        if index >= 0 and index != self.caret:
            self.pick(index, event.state | 1, drag=True)

    def key(self, event):
        if not self.dialog.active(self.cid) or len(self.bounds) == 1:
            return
        last = len(self.bounds) - 2
        current = max(self.caret, 0)
        step = {"Up": -1, "Down": 1, "Prior": -self.viewport, "Next": self.viewport}
        key = event.keysym
        if key in ("Prior", "Next"):
            index = bisect_right(self.bounds, self.bounds[current] + step[key]) - 1
            if index == current:
                index += -1 if key == "Prior" else 1
        elif key in ("Up", "Down"):
            index = self.caret + step[key]
        elif key in ("Home", "End"):
            index = 0 if key == "Home" else last
        elif key == "space":
            index = current
        elif key == "a" and event.state & 4 and self.item.get("multiple"):
            self.selected = set(range(last + 1))
            self.anchor = 0
            self.pick(current, 4, "Down")
            return "break"
        else:
            return
        self.pick(max(0, min(last, index)), event.state, key)
        return "break"

    def pick(self, index, state, key=None, drag=False):
        if not self.dialog.active(self.cid):
            return
        multiple = self.item.get("multiple")
        extended = self.item.get("extended")
        shift, ctrl = state & 1, state & 4
        if multiple and extended and shift:
            if self.anchor < 0:
                self.anchor = max(0, self.caret)
            lo, hi = sorted((index, self.anchor))
            span = set(range(lo, hi + 1))
            self.selected = self.selected | span if ctrl else span
        elif multiple and (not extended or ctrl):
            if key is None or key == "space":
                if not drag:
                    self.anchor = index
                    self.adding = index not in self.selected
                if self.adding:
                    self.selected.add(index)
                else:
                    self.selected.discard(index)
        else:
            self.selected = {index}
            self.anchor = index
        self.caret = index
        self.reveal()
        self.render()
        if self.choose:
            self.choose(index, key is not None)
        elif multiple:
            self.dialog.select(self.cid, index, tuple(sorted(self.selected)), self.anchor)
        else:
            self.dialog.select(self.cid, index)

    def text_cells(self, values, y, height, width, color, tag):
        # Truncate text at the column edge without modifying the source values.
        left = 0
        widths = self.item.get("widths", ())
        for col, value in enumerate(values):
            if left >= width:
                break
            if col < len(widths) and widths[col] > 0:
                cell = round(widths[col] * self.dialog.scale)
            else:
                cell = (width - left) // (len(values) - col)
            cell = min(cell, width - left)
            text = str(value).replace("\n", " ")
            limit = max(0, cell - 8)
            if self.font.measure(text) > limit:
                lo, hi = 0, len(text)
                while lo < hi:
                    mid = (lo + hi + 1) // 2
                    if self.font.measure(text[:mid]) <= limit:
                        lo = mid
                    else:
                        hi = mid - 1
                text = text[:lo]
            if text:
                self.create_text(left + 4, y + height // 2, anchor="w", text=text,
                                 fill=color, font=self.font, tags=tag)
            left += cell

    def render(self):
        self.delete("all")
        self.photos.clear()
        if not self.item:
            return
        total = self.bounds[-1]
        self.offset = min(max(0, total - self.viewport), max(0, self.offset))
        width = self.width
        if total > self.viewport:
            width -= self.bar.winfo_reqwidth()
            self.bar.place(relx=1, y=self.header, anchor="ne", height=self.viewport)
            self.bar.set(self.offset / total, (self.offset + self.viewport) / total)
        else:
            self.bar.place_forget()
        if width <= 0:
            return
        view = self.item["type"] == "listview"
        first = bisect_right(self.bounds, self.offset) - 1
        for i in range(first, len(self.bounds) - 1):
            y = self.bounds[i] - self.offset + self.header
            if y >= self.height:
                break
            height = self.bounds[i + 1] - self.bounds[i]
            row = drawing(self.item, i)
            palette = colors(row)
            fg, bg = ("white", "#356ab5") if i in self.selected else ("black", "white")
            fg = palette.get("foreground", fg) if self.item["enabled"] else "#888888"
            self.create_rectangle(0, y, width, y + height, outline="",
                                  fill=palette.get("background", bg))
            photo = layer(self, row, (width, height), self.dialog)
            if photo:
                self.photos[i] = photo
                self.create_image(0, y, image=photo, anchor="nw", tags=f"draw{i}")
            cells = list(self.item["rows"][i]) if view else [self.item["list"][i]]
            if "text" in row:
                cells[:1] = [row["text"]]
            self.text_cells(cells, y, height, width, fg, f"text{i}")
            if i == self.caret and self.focused:
                self.create_rectangle(0, y, width - 1, y + height - 1, outline=fg, dash=(1, 2))
        if self.header:
            self.create_rectangle(0, 0, self.width, self.header, outline="", fill="#ececec")
            self.text_cells(self.item["columns"], 0, self.header, width, "black", "heading")


class DrawCombo(ttk.Frame):
    """Keep the original editable string separate from owner-drawn row labels."""

    def __init__(self, parent, dialog, item):
        super().__init__(parent)
        self.dialog, self.cid = dialog, item["id"]
        self.simple = item["style"] & 3 == 1
        self.opened = False
        self.previous_grab = None
        if not self.simple:
            self.arrow = ttk.Button(self, text="▾", width=2, command=self.toggle)
            self.arrow.pack(side="right", fill="y")
            self.popup = tk.Toplevel(self)
            self.popup.withdraw()
            self.popup.overrideredirect(True)
            self.popup.transient(parent)
            self.popup.bind("<Escape>", lambda _: self.close(0))
            self.popup.bind("<Return>", lambda _: self.close(2))
            self.popup.bind("<F4>", lambda _: self.close(2))
            self.popup.bind("<Button-1>", self.outside)
            self.bind("<Map>", lambda _: self.show_popup())
            self.bind("<Unmap>", lambda _: self.close())
        if item["editable"]:
            self.entry = ttk.Entry(self, textvariable=dialog.edit_variable(self.cid))
            self.entry.pack(fill="x" if self.simple else "both", expand=not self.simple)
            field = self.entry
        else:
            self.drop = tk.Button(self, relief="flat", borderwidth=0, highlightthickness=0,
                                  padx=0, pady=0, command=self.toggle)
            self.drop.pack(fill="both", expand=True)
            field = self.drop
        self.field = field
        # A bitmap in a compound button affects its requested size. Never feed
        # that height back into the next snapshot's editor/dropdown split.
        self.base_height = field.winfo_reqheight()
        self.listbox = DrawRows(self if self.simple else self.popup, dialog, self.cid, self.pick)
        self.listbox.pack(fill="both", expand=True)
        for key in ("<Up>", "<Down>", "<Prior>", "<Next>"):
            field.bind(key, self.listbox.key)
        if not item["editable"]:
            field.bind("<Home>", self.listbox.key)
            field.bind("<End>", self.listbox.key)
        if not self.simple:
            field.bind("<F4>", self.toggle)
            field.bind("<Alt-Down>", self.toggle)

    def outside(self, event):
        if (event.widget == self.popup and
                not (0 <= event.x < self.popup.winfo_width() and
                     0 <= event.y < self.popup.winfo_height())):
            self.close(0)

    def toggle(self, _=None):
        if self.opened:
            self.close(0)
        else:
            self.open(True)
        return "break"

    def open(self, report):
        if self.opened or not self.dialog.active(self.cid):
            return
        self.opened = True
        if report:
            self.dialog.action("popup", self.cid, value=1)
        self.show_popup()

    def show_popup(self):
        if not self.opened or not self.winfo_ismapped():
            return
        height = min(self.listbox.bounds[-1], self.drop_height)
        x, y = self.winfo_rootx(), self.winfo_rooty()
        below = y + self.winfo_height()
        if below + height > self.winfo_screenheight() and y > height:
            below = y - height
        self.popup.geometry(f"{self.winfo_width()}x{max(1, height)}+{x}+{below}")
        self.popup.deiconify()
        self.popup.lift()
        self.previous_grab = self.grab_current()
        self.popup.grab_set()
        self.listbox.focus_set()

    def close(self, value=None):
        if self.opened:
            self.opened = False
            if self.popup.winfo_ismapped():
                self.popup.grab_release()
                self.popup.withdraw()
                if self.previous_grab is not None and self.previous_grab.winfo_exists():
                    self.previous_grab.grab_set()
                self.field.focus_set()
            if value is not None:
                self.dialog.action("popup", self.cid, value=value)
        return "break"

    def pick(self, index, keyboard):
        browse = self.opened and keyboard
        confirm = self.opened and not keyboard
        if confirm:
            self.close()
        self.dialog.select(self.cid, index, keep_open=browse, confirm=confirm)

    def sync(self, item, size, pending):
        width, height = size
        enabled = item["enabled"]
        if not self.simple:
            self.arrow.state(["!disabled" if enabled else "disabled"])
        if not item["editable"]:
            index = item["sel"]
            label = item["list"][index] if 0 <= index < len(item["list"]) else ""
            paint(self.drop, drawing(item, index), label,
                  (width - self.arrow.winfo_reqwidth(), height), self.dialog)
            self.drop.configure(state="normal" if enabled else "disabled")
        scale = self.dialog.scale
        self.drop_height = max(1, round(item["h"] * scale)
                               - (self.base_height if self.simple else height))
        minimum = round((item.get("itemHeight") or 22) * scale)
        if not self.simple and self.drop_height < minimum:
            self.drop_height = minimum * 6
        self.listbox.sync(item, (width, self.drop_height), pending)
        if not self.simple:
            if not enabled or not item["visible"]:
                self.close()
            elif not pending:
                if item.get("dropped"):
                    self.open(False)
                else:
                    self.close()
