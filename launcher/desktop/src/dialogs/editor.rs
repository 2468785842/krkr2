//! GPUI passes IME and selection ranges in UTF-16. Keep edits in UTF-8 bytes
//! internally and convert only at the two protocol boundaries.
use super::*;
use std::{cell::RefCell, ops::Range, rc::Rc};

fn units(s: &str) -> usize {
    s.encode_utf16().count()
}
fn byte(s: &str, mut n: usize) -> usize {
    for (i, c) in s.char_indices() {
        if n < c.len_utf16() {
            return i;
        }
        n -= c.len_utf16();
    }
    s.len()
}
fn bytes(s: &str, range: Range<usize>) -> Range<usize> {
    byte(s, range.start)..byte(s, range.end.max(range.start))
}
fn utf16(s: &str, range: Range<usize>) -> Range<usize> {
    units(&s[..range.start])..units(&s[..range.end])
}

#[derive(Default, Clone)]
pub(super) struct Editor {
    text: String,
    caret: usize,
    anchor: usize,
    pub marked: Option<Range<usize>>,
    multiline: bool,
    readonly: bool,
    password: bool,
    limit: usize,
    lines: Rc<RefCell<Vec<Line>>>,
    scroll: ScrollHandle,
}

struct Line {
    start: usize,
    end: usize,
    origin: Point<Pixels>,
    height: Pixels,
    shape: ShapedLine,
    password: bool,
}
impl Line {
    fn x(&self, s: &str, at: usize) -> Pixels {
        let at = at.clamp(self.start, self.end);
        let ix = if self.password {
            s[self.start..at].chars().count() * '•'.len_utf8()
        } else {
            at - self.start
        };
        self.origin.x + self.shape.x_for_index(ix)
    }

    fn pos(&self, s: &str, x: Pixels) -> usize {
        let ix = self.shape.closest_index_for_x(x - self.origin.x);
        if self.password {
            s[self.start..self.end]
                .char_indices()
                .nth(ix / '•'.len_utf8())
                .map_or(self.end, |(i, _)| self.start + i)
        } else {
            (self.start + ix).min(self.end)
        }
    }
}
impl Editor {
    pub fn sync(&mut self, item: &Value) {
        if self.text != text(item, "text") {
            self.lines.borrow_mut().clear();
            self.text = text(item, "text").to_owned();
        }
        let style = if text(item, "type") == "edit" {
            number(item, "style")
        } else {
            0
        };
        self.multiline = style & 4 != 0;
        self.readonly = style & 0x800 != 0;
        self.password = style & 0x20 != 0;
        self.limit = number(item, "limit").max(0) as usize;
        let selection = &item["editSelection"];
        let start = byte(
            &self.text,
            selection[0].as_u64().unwrap_or_default() as usize,
        );
        let end = byte(
            &self.text,
            selection[1].as_u64().unwrap_or_default() as usize,
        );
        if self.selection() != (start..end) {
            self.anchor = start;
            self.caret = end;
        }
    }

    fn selection(&self) -> Range<usize> {
        self.anchor.min(self.caret)..self.anchor.max(self.caret)
    }

    fn hit(&self, p: Point<Pixels>) -> usize {
        let lines = self.lines.borrow();
        lines
            .iter()
            .find(|line| p.y < line.origin.y + line.height)
            .or_else(|| lines.last())
            .map_or(self.text.len(), |l| l.pos(&self.text, p.x))
    }

    fn replace(
        &mut self,
        where_: Option<Range<usize>>,
        s: &str,
        mark: bool,
        selected: Option<Range<usize>>,
    ) -> bool {
        if self.readonly || s.contains('\0') {
            return false;
        }
        let at = where_
            .map(|r| bytes(&self.text, r))
            .or_else(|| self.marked.clone())
            .unwrap_or_else(|| self.selection());
        let mut inserted = if self.multiline {
            s.replace("\r\n", "\n")
        } else {
            s.replace(['\r', '\n'], "")
        };
        if self.limit > 0 && !mark {
            let outside = units(&self.text[..at.start]) + units(&self.text[at.end..]);
            inserted.truncate(byte(&inserted, self.limit.saturating_sub(outside)));
        }
        let start = at.start;
        // Mouse/IME events can arrive again before the next GPUI paint. No
        // positions from the previous UTF-8 string are valid after this edit.
        self.lines.borrow_mut().clear();
        self.text.replace_range(at, &inserted);
        self.marked = (mark && !inserted.is_empty()).then_some(start..start + inserted.len());
        let selection = selected
            .map(|r| bytes(&inserted, r))
            .unwrap_or(inserted.len()..inserted.len());
        self.anchor = start + selection.start;
        self.caret = start + selection.end;
        true
    }

    fn paint(&self, bounds: Bounds<Pixels>, active: bool, window: &mut Window, cx: &mut App) {
        let p = palette();
        let style = window.text_style();
        let height = window.line_height();
        let mut start = 0;
        let mut lines = self.lines.borrow_mut();
        lines.clear();
        let selection = self.selection();
        for (index, segment) in self.text.split('\n').enumerate() {
            let end = start + segment.len();
            let value = if self.password {
                "•".repeat(segment.chars().count())
            } else {
                segment.to_owned()
            };
            let run = style.to_run(value.len());
            let shape = window.text_system().shape_line(
                value.into(),
                style.font_size.to_pixels(window.rem_size()),
                &[run],
                None,
            );
            let mut line = Line {
                start,
                end,
                origin: point(
                    bounds.left(),
                    bounds.top()
                        + if self.multiline {
                            height * index as f32
                        } else {
                            (bounds.size.height - height) / 2.
                        },
                ),
                height,
                shape,
                password: self.password,
            };
            if active && (start..=end).contains(&self.caret) {
                let x = line.x(&self.text, self.caret);
                line.origin.x -= (x - bounds.right() + px(2.)).max(px(0.));
            }
            if active {
                let x = line.x(&self.text, selection.start);
                let right = line.x(&self.text, selection.end);
                if right > x {
                    window.paint_quad(fill(
                        Bounds::new(point(x, line.origin.y), size(right - x, height)),
                        rgb(p.tint),
                    ));
                }
                if let Some(r) = &self.marked {
                    let x = line.x(&self.text, r.start);
                    let right = line.x(&self.text, r.end);
                    if right > x {
                        window.paint_quad(fill(
                            Bounds::new(
                                point(x, line.origin.y + height - px(1.)),
                                size(right - x, px(1.)),
                            ),
                            rgb(p.accent),
                        ));
                    }
                }
                if (start..=end).contains(&self.caret) {
                    let x = line.x(&self.text, self.caret);
                    window.paint_quad(fill(
                        Bounds::new(point(x, line.origin.y), size(px(1.5), height)),
                        rgb(p.accent),
                    ));
                }
            }
            let _ = line.shape.paint(line.origin, height, window, cx);
            lines.push(line);
            start = end + 1;
        }
    }
}

impl Panel {
    pub(super) fn edit_box(&self, id: i32, enabled: bool, cx: &mut Context<Self>) -> Stateful<Div> {
        let edit = self.editors[&id].clone();
        let focus = self.focus.clone();
        let entity = cx.entity();
        let active = enabled && id == self.active && !self.blocked;
        let scrolling = edit.multiline;
        if scrolling && edit.readonly && !edit.password {
            // Long Core diagnostics wrap at the actual field width.
            return div()
                .id(("edit", id as usize))
                .size_full()
                .overflow_y_scroll()
                .px_1()
                .child(edit.text);
        }
        let lines = edit.text.split('\n').count();
        let scroll = edit.scroll.clone();
        let height = if scrolling { (lines * 21) as f32 } else { 0. };
        let paint = canvas(
            |_, _, _| {},
            move |bounds, _, window, cx| {
                if active && !edit.readonly {
                    window.handle_input(&focus, ElementInputHandler::new(bounds, entity), cx);
                }
                edit.paint(bounds, active, window, cx);
            },
        )
        .w_full()
        .h_full()
        .min_h(px(height));
        div()
            .id(("edit", id as usize))
            .px_1()
            .size_full()
            .overflow_hidden()
            .when(scrolling, |d| d.overflow_scroll().track_scroll(&scroll))
            .when(enabled, |d| {
                d.cursor_text()
                    .on_mouse_down(
                        MouseButton::Left,
                        cx.listener(move |v, event: &MouseDownEvent, _, cx| {
                            v.focus_item(id, cx);
                            let Some(editor) = v.editors.get_mut(&id) else {
                                return;
                            };
                            let index = editor.hit(event.position);
                            if event.click_count >= 2 {
                                editor.anchor = 0;
                                editor.caret = editor.text.len();
                            } else {
                                if !event.modifiers.shift {
                                    editor.anchor = index;
                                }
                                editor.caret = index;
                            }
                            v.send_selection(cx);
                        }),
                    )
                    .on_mouse_move(cx.listener(move |v, event: &MouseMoveEvent, _, cx| {
                        if event.dragging()
                            && v.active == id
                            && let Some(editor) = v.editors.get_mut(&id)
                        {
                            let pos = editor.hit(event.position);
                            if editor.caret != pos {
                                editor.caret = pos;
                                v.send_selection(cx);
                            }
                        }
                    }))
            })
            .child(paint)
    }

    fn send_selection(&self, cx: &mut Context<Self>) {
        if let Some(editor) = self.editors.get(&self.active) {
            let range = utf16(&editor.text, editor.selection());
            self.send(
                "selectText",
                json!({"id":self.active,"start":range.start,"end":range.end}),
                cx,
            );
            cx.notify();
        }
    }

    fn commit(&mut self, cx: &mut Context<Self>) {
        let Some(editor) = self.editors.get(&self.active) else {
            return;
        };
        let caret = units(&editor.text[..editor.caret]);
        let fields = json!({"id": self.active, "text": editor.text, "caret": caret});
        if !self.send("edit", fields, cx)
            && let Some(editor) = self.editors.get_mut(&self.active)
            && let Some(item) = items(&self.snapshot.state, "items")
                .iter()
                .find(|i| number(i, "id") == self.active)
        {
            editor.sync(item);
        }
        cx.notify();
    }

    pub(super) fn edit_key(&mut self, key: &Keystroke, cx: &mut Context<Self>) -> bool {
        let Some(editor) = self.editors.get_mut(&self.active) else {
            return false;
        };
        let command = key.modifiers.secondary();
        let current = editor.selection();
        let pos = editor.caret;
        let before = || {
            editor.text[..pos]
                .char_indices()
                .next_back()
                .map_or(0, |(i, _)| i)
        };
        let after = || {
            editor.text[pos..]
                .chars()
                .next()
                .map_or(pos, |c| pos + c.len_utf8())
        };
        let replacement = match key.key.as_str() {
            "a" if command => {
                editor.anchor = 0;
                editor.caret = editor.text.len();
                self.send_selection(cx);
                return true;
            }
            "c" | "x" if command => {
                if !editor.password {
                    cx.write_to_clipboard(ClipboardItem::new_string(
                        editor.text[current].to_owned(),
                    ));
                }
                if key.key == "c" {
                    return true;
                }
                String::new()
            }
            "v" if command => cx
                .read_from_clipboard()
                .and_then(|item| item.text())
                .unwrap_or_default(),
            "enter" if editor.multiline => "\n".to_string(),
            "backspace" | "delete" => {
                if current.is_empty() {
                    editor.anchor = if key.key == "backspace" {
                        before()
                    } else {
                        after()
                    };
                }
                String::new()
            }
            "left" | "right" | "home" | "end" | "up" | "down" => {
                editor.caret = match key.key.as_str() {
                    "left" if !current.is_empty() && !key.modifiers.shift => current.start,
                    "right" if !current.is_empty() && !key.modifiers.shift => current.end,
                    "left" => before(),
                    "right" => after(),
                    "home" => editor.text[..pos].rfind('\n').map_or(0, |i| i + 1),
                    "end" => editor.text[pos..]
                        .find('\n')
                        .map_or(editor.text.len(), |i| pos + i),
                    _ => {
                        let lines = editor.lines.borrow();
                        let ix = lines
                            .iter()
                            .position(|l| (l.start..=l.end).contains(&pos))
                            .unwrap_or(0);
                        let next = if key.key == "up" {
                            ix.saturating_sub(1)
                        } else {
                            ix + 1
                        };
                        if let Some(l) = lines.get(next) {
                            l.pos(&editor.text, lines[ix].x(&editor.text, pos))
                        } else {
                            pos
                        }
                    }
                };
                if !key.modifiers.shift {
                    editor.anchor = editor.caret;
                }
                self.send_selection(cx);
                return true;
            }
            _ => return false,
        };
        if editor.replace(None, &replacement, false, None) {
            self.commit(cx);
        }
        true
    }
}

impl EntityInputHandler for Panel {
    fn text_for_range(
        &mut self,
        range: Range<usize>,
        adjust: &mut Option<Range<usize>>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<String> {
        let edit = self.editors.get(&self.active)?;
        let range = bytes(&edit.text, range);
        *adjust = Some(utf16(&edit.text, range.clone()));
        Some(edit.text[range].to_owned())
    }
    fn selected_text_range(
        &mut self,
        _: bool,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<UTF16Selection> {
        let e = self.editors.get(&self.active)?;
        Some(UTF16Selection {
            range: utf16(&e.text, e.selection()),
            reversed: e.caret < e.anchor,
        })
    }
    fn marked_text_range(&self, _: &mut Window, _: &mut Context<Self>) -> Option<Range<usize>> {
        let e = self.editors.get(&self.active)?;
        Some(utf16(&e.text, e.marked.clone()?))
    }
    fn unmark_text(&mut self, _: &mut Window, cx: &mut Context<Self>) {
        if let Some(e) = self.editors.get_mut(&self.active)
            && e.marked.take().is_some()
        {
            self.commit(cx);
        }
    }
    fn replace_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        _: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if let Some(e) = self.editors.get_mut(&self.active)
            && e.replace(range, text, false, None)
        {
            self.commit(cx);
        }
    }
    fn replace_and_mark_text_in_range(
        &mut self,
        range: Option<Range<usize>>,
        text: &str,
        selected: Option<Range<usize>>,
        _: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if let Some(e) = self.editors.get_mut(&self.active)
            && e.replace(range, text, true, selected)
        {
            cx.notify();
        }
    }
    fn bounds_for_range(
        &mut self,
        range: Range<usize>,
        _: Bounds<Pixels>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<Bounds<Pixels>> {
        let e = self.editors.get(&self.active)?;
        let range = bytes(&e.text, range);
        let lines = e.lines.borrow();
        let l = lines
            .iter()
            .find(|l| (l.start..=l.end).contains(&range.start))?;
        let x = l.x(&e.text, range.start);
        Some(Bounds::new(
            point(x, l.origin.y),
            size((l.x(&e.text, range.end) - x).max(px(1.)), l.height),
        ))
    }
    fn character_index_for_point(
        &mut self,
        point: Point<Pixels>,
        _: &mut Window,
        _: &mut Context<Self>,
    ) -> Option<usize> {
        let e = self.editors.get(&self.active)?;
        Some(units(&e.text[..e.hit(point)]))
    }
}

#[cfg(test)]
mod tests {
    use super::{Editor, byte, json, units};
    #[test]
    fn unicode_composition_and_selection_preserve_unit_boundaries() {
        let mut e = Editor::default();
        e.sync(&json!({"type":"edit","text":"a😀b","limit":4,"editSelection":[1,3]}));
        assert_eq!(&e.text[e.selection()], "😀");
        assert!(e.replace(None, "拼", true, Some(0..1)));
        assert_eq!(e.text, "a拼b");
        assert!(e.replace(None, "中文🇨🇳", false, None));
        assert_eq!(e.text, "a中文b");
        assert_eq!(units(&e.text[..e.caret]), 3);
        assert!(e.marked.is_none());
        assert_eq!(byte("😀", 1), 0);
    }
}
