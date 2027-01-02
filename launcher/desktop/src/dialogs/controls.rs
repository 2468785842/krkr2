use super::*;
use std::collections::BTreeSet;

fn select(item: &Value, index: i32, mods: Modifiers, navigation: bool) -> Value {
    let mut fields = json!({"id":number(item,"id"),"value":index});
    if flag(item, "multiple") {
        let extend = flag(item, "extended");
        let mut rows: BTreeSet<_> = items(item, "selected")
            .iter()
            .filter_map(|v| v.as_i64().map(|n| n as i32))
            .collect();
        let mut anchor = index;
        if extend && mods.shift {
            let from = number(item, "anchor");
            anchor = if from >= 0 && from < items(item, "list").len() as i32 {
                from
            } else {
                number(item, "caret").max(0)
            };
            if !mods.secondary() {
                rows.clear();
            }
            rows.extend(anchor.min(index)..=anchor.max(index));
        } else if navigation && (!extend || mods.secondary()) {
            // Arrow keys only move the caret in MULTIPLESEL and when
            // Ctrl is pressed in EXTENDEDSEL. Space toggles the current row.
            anchor = number(item, "anchor");
        } else if extend && !mods.secondary() {
            rows.clear();
            rows.insert(index);
        } else if !rows.remove(&index) {
            rows.insert(index);
        }
        fields["anchor"] = anchor.into();
        fields["selected"] = json!(rows);
    } else if navigation && flag(item, "dropped") {
        fields["keepOpen"] = true.into();
    }
    fields
}

fn actionable(item: &Value) -> bool {
    flag(item, "enabled") && flag(item, "visible")
}
fn kind(item: &Value) -> &str {
    text(item, "type")
}
fn color(row: &Value, key: &str, fallback: u32) -> u32 {
    row[key]
        .as_u64()
        .filter(|v| *v <= 0xffffff)
        .map(|v| v as u32)
        .unwrap_or(fallback)
}
fn style(item: &Value) -> i32 {
    number(item, "style")
}
fn current(item: &Value) -> i32 {
    number(
        item,
        if kind(item) == "listview" {
            "row"
        } else {
            "sel"
        },
    )
}
fn range(item: &Value) -> (i32, i32) {
    let lo = number(item, "min");
    let page = if kind(item) == "scroll" {
        number(item, "page").saturating_sub(1).max(0)
    } else {
        0
    };
    (lo, number(item, "max").saturating_sub(page).max(lo))
}
fn tab_height(item: &Value) -> i32 {
    if flag(item, "ownerDraw") {
        number(item, "itemHeight").max(1)
    } else {
        28
    }
}

// TCS_BOTTOM is TCS_RIGHT for a vertical tab strip. Leave the page area
// uncovered: property-sheet controls are separate siblings in the template.
fn tab_rect(item: &Value, w: i32, h: i32) -> (i32, i32, i32, i32) {
    let opposite = style(item) & 2 != 0;
    if style(item) & 128 != 0 {
        let width = w.min(108);
        (if opposite { w - width } else { 0 }, 0, width, h)
    } else {
        let height = h.min(tab_height(item));
        (0, if opposite { h - height } else { 0 }, w, height)
    }
}

fn track_fraction(bounds: Bounds<Pixels>, p: Point<Pixels>, vertical: bool) -> f32 {
    let fraction = if vertical {
        (p.y - bounds.top()) / bounds.size.height
    } else {
        (p.x - bounds.left()) / bounds.size.width
    };
    fraction.clamp(0., 1.)
}
fn default_button(state: &Value, focus: i32) -> Option<i32> {
    let buttons = items(state, "items")
        .iter()
        .filter(|item| actionable(item) && kind(item) == "button");
    buttons
        .clone()
        .find(|item| number(item, "id") == focus)
        .or_else(|| buttons.clone().find(|item| style(item) & 15 == 1))
        .or_else(|| buttons.clone().find(|item| number(item, "id") == 1))
        .map(|item| number(item, "id"))
}

impl Panel {
    fn choose(
        &mut self,
        id: i32,
        index: i32,
        mods: Modifiers,
        navigation: bool,
        cx: &mut Context<Self>,
    ) {
        let Some(item) = items(&self.snapshot.state, "items")
            .iter()
            .find(|i| number(i, "id") == id && actionable(i))
        else {
            return;
        };
        if self.send("select", select(item, index, mods, navigation), cx) {
            self.active = id;
            if let Some((h, _)) = self.scroll.get(&id) {
                h.scroll_to_item(index as usize);
            }
            cx.notify();
        }
    }

    pub(super) fn key(
        &mut self,
        event: &KeyDownEvent,
        window: &mut Window,
        cx: &mut Context<Self>,
    ) {
        if self.blocked {
            return;
        }
        let stroke = &event.keystroke;
        let key = stroke.key.as_str();
        let snapshot = self.snapshot.clone();
        let state = &snapshot.state;
        let controls = items(state, "items");
        let id = self.active;
        let focused = controls
            .iter()
            .find(|i| actionable(i) && number(i, "id") == id)
            .unwrap_or(&Value::Null);
        let popup = controls
            .iter()
            .find(|i| actionable(i) && flag(i, "dropped"));
        let mods = stroke.modifiers;
        if self.editors.get(&id).is_some_and(|e| e.marked.is_some()) {
            return;
        }
        match key {
            "escape" | "enter" if popup.is_some() => {
                let item = popup.unwrap();
                self.send(
                    "popup",
                    json!({"id":number(item,"id"),"value":if key=="escape"{0}else{2}}),
                    cx,
                );
            }
            "escape" => {
                self.send("cancel", json!({}), cx);
            }
            "tab" => {
                let tabs = controls
                    .iter()
                    .filter(|i| actionable(i) && style(i) & 0x10000 != 0)
                    .map(|i| number(i, "id"))
                    .collect::<Vec<_>>();
                if !tabs.is_empty() {
                    let at = tabs.iter().position(|v| *v == id);
                    let next = if mods.shift {
                        (at.unwrap_or(0) + tabs.len() - 1) % tabs.len()
                    } else {
                        at.map_or(0, |i| (i + 1) % tabs.len())
                    };
                    self.focus_item(tabs[next], cx);
                }
            }
            "f4" | "down"
                if kind(focused) == "combo"
                    && style(focused) & 3 != 1
                    && (key == "f4" || mods.alt) =>
            {
                self.send(
                    "popup",
                    json!({"id":id,"value":if popup.is_some(){0}else{1}}),
                    cx,
                );
            }
            "up" | "down" | "left" | "right" if matches!(kind(focused), "slider" | "scroll") => {
                let (lo, hi) = range(focused);
                let value = number(focused, "pos")
                    .saturating_add(if key == "left" || key == "up" { -1 } else { 1 })
                    .clamp(lo, hi);
                self.send("scroll", json!({"id":id,"value":value}), cx);
            }
            "up" | "down" | "left" | "right"
                if matches!(kind(focused), "list" | "combo" | "tab" | "listview")
                    && (matches!(key, "up" | "down") || kind(focused) == "tab") =>
            {
                let n = items(
                    focused,
                    if kind(focused) == "listview" {
                        "rows"
                    } else {
                        "list"
                    },
                )
                .len();
                if n > 0 {
                    let ix = (current(focused) + if key == "up" || key == "left" { -1 } else { 1 })
                        .clamp(0, n as i32 - 1);
                    self.choose(id, ix, mods, true, cx);
                }
            }
            "space" if flag(focused, "multiple") && current(focused) >= 0 => {
                self.choose(id, current(focused), mods, false, cx);
            }
            "space" if matches!(kind(focused), "radio" | "check") => {
                let value = i32::from(kind(focused) == "radio" || number(focused, "check") == 0);
                self.send("check", json!({"id":id,"value":value}), cx);
            }
            "space" if kind(focused) == "button" => {
                self.send("click", json!({"id":id}), cx);
            }
            _ if self.edit_key(stroke, cx) => {}
            "enter" => {
                if let Some(button) = default_button(state, id) {
                    self.send("click", json!({"id":button}), cx);
                }
            }
            _ => return,
        }
        window.prevent_default();
        cx.stop_propagation();
    }

    fn caption(
        &mut self,
        item: &Value,
        index: usize,
        label: &str,
        w: i32,
        h: i32,
        selected: bool,
    ) -> Div {
        let p = palette();
        let id = number(item, "id");
        let row = &item["draw"][index];
        let value = row["text"].as_str().unwrap_or(label);
        let mut area = div()
            .relative()
            .flex()
            .items_center()
            .size_full()
            .overflow_hidden()
            .text_color(rgb(color(
                row,
                "foreground",
                if selected { p.highlight } else { p.text },
            )));
        if selected || row["background"].as_u64().is_some() {
            area = area.bg(rgb(color(
                row,
                "background",
                if selected { p.tint } else { p.panel },
            )));
        }
        if let Some(pixels) = self.images.row(id, index, w, h, row, &self.snapshot) {
            area = area.child(img(pixels).absolute().inset_0().size_full());
        }
        let center = matches!(kind(item), "tab" | "button")
            || kind(item) == "static" && style(item) & 3 == 1;
        area.when(center, |v| v.justify_center())
            .when(kind(item) == "static" && style(item) & 3 == 2, |v| {
                v.justify_end()
            })
            .child(
                div()
                    .relative()
                    .px_1()
                    .when(kind(item) != "static", |v| v.whitespace_nowrap())
                    .child(value.to_owned()),
            )
    }

    fn rows(&mut self, item: &Value, w: i32, h: i32, cx: &mut Context<Self>) -> Stateful<Div> {
        let id = number(item, "id");
        let p = palette();
        let tab = kind(item) == "tab";
        let vertical = tab && style(item) & 128 != 0;
        let view = kind(item) == "listview";
        let data = items(item, if view { "rows" } else { "list" });
        let mut body = div()
            .id(("rows", id as usize))
            .relative()
            .w(px(w as f32))
            .h(px(h as f32))
            .flex()
            .when(!tab || vertical, |v| v.flex_col())
            .bg(rgb(p.panel))
            .rounded_md()
            .border_1()
            .border_color(rgb(if self.active == id { p.accent } else { p.line }))
            .overflow_scroll()
            .track_scroll(&self.scroll.entry(id).or_default().0);
        let columns = items(item, "columns");
        let widths = items(item, "widths");
        let cells = |row: &[Value]| {
            let mut cells = div().flex().items_center().h(px(24.)).flex_none();
            for (n, value) in row.iter().enumerate() {
                cells = cells.child(
                    div()
                        .flex_none()
                        .w(px(widths
                            .get(n)
                            .and_then(Value::as_i64)
                            .unwrap_or(w as i64)
                            .clamp(8, 65535) as f32))
                        .overflow_hidden()
                        .whitespace_nowrap()
                        .px_1()
                        .child(value.as_str().unwrap_or_default().to_owned()),
                );
            }
            cells
        };
        if view && !columns.is_empty() {
            body = body.child(cells(columns).bg(rgb(p.hover)).text_color(rgb(p.muted)));
        }
        for (i, value) in data.iter().enumerate() {
            let row = &item["draw"][i];
            let row_h = if tab {
                tab_height(item).min(h)
            } else if row["height"].as_i64().is_some() {
                number(row, "height").max(1)
            } else {
                number(item, "itemHeight").max(24)
            };
            let row_w = if tab && !vertical {
                (w / data.len() as i32).max(56)
            } else {
                w
            };
            let chosen = if flag(item, "multiple") {
                items(item, "selected")
                    .iter()
                    .any(|v| v.as_u64() == Some(i as u64))
            } else {
                current(item) == i as i32
            };
            let content = if view && row.is_null() {
                cells(value.as_array().map(Vec::as_slice).unwrap_or_default())
                    .when(chosen, |d| d.bg(rgb(p.tint)).text_color(rgb(p.highlight)))
            } else {
                self.caption(
                    item,
                    i,
                    value.as_str().unwrap_or_default(),
                    row_w,
                    row_h,
                    chosen,
                )
            };
            let entry = div()
                .id(ElementId::named_usize(format!("dialog-row-{id}"), i))
                .flex_none()
                .w(px(row_w as f32))
                .h(px(row_h as f32))
                .when(actionable(item), |v| {
                    v.cursor_pointer()
                        .hover(|s| s.bg(rgb(p.hover)))
                        .on_click(cx.listener(move |v, event: &ClickEvent, _, cx| {
                            v.choose(id, i as i32, event.modifiers(), false, cx);
                        }))
                })
                .child(content);
            body = body.child(entry);
        }
        body
    }

    fn track(
        &self,
        item: &Value,
        mut control: Stateful<Div>,
        cx: &mut Context<Self>,
    ) -> Stateful<Div> {
        let id = number(item, "id");
        let p = palette();
        let progress = kind(item) == "progress";
        let vertical = style(item)
            & if kind(item) == "scroll" {
                1
            } else if progress {
                4
            } else {
                2
            }
            != 0;
        let (lo, hi) = range(item);
        let position = (number(item, "pos") as f64 - lo as f64) / (hi as f64 - lo as f64).max(1.);
        let at = relative(position.clamp(0., 1.) as f32);
        let color = match (progress, number(item, "progressState")) {
            (true, 2) => 0xe25555,
            (true, 3) => 0xe5ae41,
            _ => p.accent,
        };
        let track = div()
            .relative()
            .rounded_full()
            .bg(rgb(p.line))
            .when(vertical, |d| {
                d.h_full().w(px(if progress { 10. } else { 6. }))
            })
            .when(!vertical, |d| {
                d.w_full().h(px(if progress { 10. } else { 6. }))
            })
            .child(
                div()
                    .absolute()
                    .rounded_full()
                    .bg(rgb(color))
                    .when(vertical && progress, |d| d.bottom_0().w_full().h(at))
                    .when(vertical && !progress, |d| d.top_0().w_full().h(at))
                    .when(!vertical, |d| d.left_0().h_full().w(at)),
            )
            .when(!progress, |d| {
                d.child(
                    div()
                        .absolute()
                        .size(px(12.))
                        .rounded_full()
                        .bg(rgb(color))
                        .when(vertical, |d| d.top(at).mt(px(-6.)).left(px(-3.)))
                        .when(!vertical, |d| d.left(at).ml(px(-6.)).top(px(-3.))),
                )
            });
        control = control
            .flex()
            .items_center()
            .justify_center()
            .when(vertical, |d| d.py_2())
            .when(!vertical, |d| d.px_2());
        if !progress && actionable(item) {
            let bounds = std::rc::Rc::new(std::cell::Cell::new(Bounds::<Pixels>::default()));
            let target = bounds.clone();
            let offset = move |p: Point<Pixels>| {
                let t = track_fraction(bounds.get(), p, vertical);
                json!({"id":id,"value":(lo as f64+t.clamp(0.,1.) as f64*(hi as f64-lo as f64)).round() as i32})
            };
            let mouse = offset.clone();
            control = control
                .cursor_pointer()
                .on_mouse_down(
                    MouseButton::Left,
                    cx.listener(move |v, event: &MouseDownEvent, _, cx| {
                        v.send("scroll", mouse(event.position), cx);
                    }),
                )
                .on_mouse_move(cx.listener(move |v, event: &MouseMoveEvent, _, cx| {
                    if event.dragging() {
                        v.send("scroll", offset(event.position), cx);
                    }
                }))
                .child(
                    track.child(
                        canvas(move |b, _, _| target.set(b), |_, _, _, _| {})
                            .absolute()
                            .inset_0(),
                    ),
                );
        } else {
            control = control.child(track);
        }
        control
    }

    pub(super) fn control(
        &mut self,
        item: &Value,
        w: i32,
        h: i32,
        popups: &mut Vec<Stateful<Div>>,
        cx: &mut Context<Self>,
    ) -> Stateful<Div> {
        let id = number(item, "id");
        let p = palette();
        let style = style(item);
        let enabled = actionable(item);
        let outline = rgb(if self.active == id { p.accent } else { p.line });
        let mut d = div()
            .id(("control", id as usize))
            .h(px(h as f32))
            .overflow_hidden();
        match kind(item) {
            "group" => d
                .child(
                    div()
                        .absolute()
                        .top(px(8.))
                        .bottom_0()
                        .left_0()
                        .right_0()
                        .rounded_md()
                        .border_1()
                        .border_color(rgb(p.line)),
                )
                .child(
                    div()
                        .absolute()
                        .top_0()
                        .left(px(10.))
                        .px_1()
                        .bg(rgb(p.bg))
                        .text_color(rgb(p.muted))
                        .child(text(item, "text").to_owned()),
                ),
            "button" | "static" | "bitmap" => {
                let button = kind(item) == "button";
                let primary = button && style & 15 == 1;
                if button {
                    d = d
                        .rounded_md()
                        .border_1()
                        .border_color(outline)
                        .bg(rgb(if primary { p.accent } else { p.panel }))
                        .hover(move |s| s.bg(rgb(if primary { p.highlight } else { p.hover })));
                }
                if enabled && (button || style & 0x100 != 0 && kind(item) == "static") {
                    d = d.cursor_pointer().on_click(cx.listener(move |v, _, _, cx| {
                        v.send("click", json!({"id":id}), cx);
                    }));
                }
                if let Some(image) = self.images.preview(id, &self.snapshot) {
                    d = d.child(
                        img(image)
                            .absolute()
                            .inset_0()
                            .size_full()
                            .object_fit(ObjectFit::Contain),
                    );
                }
                if kind(item) != "bitmap" {
                    let label = self
                        .caption(item, 0, text(item, "text"), w, h, false)
                        .when(primary, |d| d.text_color(rgb(0xffffff)));
                    d = d.child(label);
                }
                d
            }
            "check" | "radio" => {
                let radio = kind(item) == "radio";
                let checked = number(item, "check") != 0;
                let mark = div()
                    .size(px(16.))
                    .flex_none()
                    .flex()
                    .items_center()
                    .justify_center()
                    .border_1()
                    .border_color(rgb(if checked { p.accent } else { p.muted }))
                    .rounded(px(if radio { 8. } else { 4. }))
                    .when(checked, |d| {
                        d.bg(rgb(p.accent))
                            .text_color(rgb(0xffffff))
                            .when(radio, |d| {
                                d.child(div().rounded_full().size(px(7.)).bg(rgb(0xffffff)))
                            })
                            .when(!radio, |d| {
                                d.child(if number(item, "check") == 2 {
                                    "−"
                                } else {
                                    "✓"
                                })
                            })
                    });
                d.flex()
                    .items_center()
                    .gap_1()
                    .px_1()
                    .rounded_sm()
                    .when(self.active == id, |d| d.bg(rgb(p.tint)))
                    .when(enabled, |d| {
                        d.cursor_pointer().on_click(cx.listener(move |v, _, _, cx| {
                            v.send(
                                "check",
                                json!({"id":id,"value":i32::from(radio||!checked)}),
                                cx,
                            );
                        }))
                    })
                    .child(mark)
                    .child(text(item, "text").to_owned())
            }
            "progress" | "slider" | "scroll" => self.track(item, d, cx),
            "list" | "listview" => d.child(self.rows(item, w, h, cx)),
            "tab" => {
                let (x, y, width, height) = tab_rect(item, w, h);
                d.child(
                    self.rows(item, width, height, cx)
                        .absolute()
                        .left(px(x as f32))
                        .top(px(y as f32)),
                )
            }
            "edit" => d
                .border_1()
                .border_color(outline)
                .rounded_md()
                .bg(rgb(p.panel))
                .child(self.edit_box(id, enabled, cx)),
            "combo" => {
                let simple = style & 3 == 1;
                let open = flag(item, "dropped");
                let field_h = number(item, "itemHeight").max(28).min(h);
                let command =
                    move |v: &mut Self, _: &ClickEvent, _: &mut Window, cx: &mut Context<Self>| {
                        v.send("popup", json!({"id":id,"value":i32::from(!open)}), cx);
                    };
                let mut field = div()
                    .id(("value", id as usize))
                    .w_full()
                    .h(px(field_h as f32))
                    .rounded_md()
                    .bg(rgb(p.panel))
                    .border_1()
                    .border_color(outline)
                    .flex()
                    .items_center();
                if flag(item, "editable") {
                    field = field.child(
                        div()
                            .flex_1()
                            .min_w_0()
                            .h_full()
                            .child(self.edit_box(id, enabled, cx)),
                    );
                } else if current(item) >= 0 {
                    let i = current(item) as usize;
                    field = field.child(div().flex_1().min_w_0().h_full().child(self.caption(
                        item,
                        i,
                        item["list"][i].as_str().unwrap_or_default(),
                        w - 24,
                        field_h,
                        false,
                    )));
                }
                if !simple {
                    let arrow = div()
                        .id(("popup", id as usize))
                        .w(px(24.))
                        .flex_none()
                        .text_color(rgb(p.highlight))
                        .child(if open { "▴" } else { "▾" });
                    field = if flag(item, "editable") {
                        field.child(arrow.when(enabled, |d| {
                            d.cursor_pointer().on_click(cx.listener(command))
                        }))
                    } else {
                        field.child(arrow).when(enabled, |d| {
                            d.cursor_pointer().on_click(cx.listener(command))
                        })
                    };
                }
                d = d.child(field);
                let list_h = (h - field_h).max(24);
                if simple {
                    d = d.child(self.rows(item, w, list_h, cx));
                } else {
                    d = d.h(px(field_h as f32));
                    if open {
                        let top = number(item, "y");
                        let y = if top + field_h + list_h > number(&self.snapshot.state, "height")
                            && top >= list_h
                        {
                            top - list_h
                        } else {
                            top + field_h
                        };
                        popups.push(
                            self.rows(item, w, list_h, cx)
                                .absolute()
                                .top(px(y as f32))
                                .left(px(number(item, "x") as f32))
                                .occlude()
                                .shadow_md(),
                        );
                    }
                }
                d
            }
            _ => d.child(text(item, "text").to_owned()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{
        Bounds, Modifiers, default_button, json, point, px, range, select, size, tab_rect,
        track_fraction,
    };
    #[test]
    fn tab_edges_and_vertical_scroll_coordinates() {
        assert_eq!(tab_rect(&json!({"style":2}), 300, 190), (0, 162, 300, 28));
        assert_eq!(
            tab_rect(&json!({"style":130}), 300, 190),
            (192, 0, 108, 190)
        );
        assert_eq!(tab_rect(&json!({"style":128}), 80, 100), (0, 0, 80, 100));
        let bounds = Bounds::new(point(px(10.), px(10.)), size(px(16.), px(100.)));
        assert_eq!(track_fraction(bounds, point(px(11.), px(10.)), true), 0.);
        assert_eq!(track_fraction(bounds, point(px(11.), px(85.)), true), 0.75);
    }
    #[test]
    fn shift_and_control_preserve_multi_selection_anchor() {
        let mut item = json!({"id":10,"list":["a","b","c","d"],"multiple":true,"extended":true,"selected":[0,3],"anchor":3});
        let mut mods = Modifiers {
            shift: true,
            ..Default::default()
        };
        let value = select(&item, 2, mods, false);
        assert_eq!(value["selected"], json!([2, 3]));
        assert_eq!(value["anchor"], 3);
        mods.control = true;
        mods.platform = true;
        assert_eq!(select(&item, 2, mods, false)["selected"], json!([0, 2, 3]));
        mods.shift = false;
        assert_eq!(select(&item, 2, mods, true)["selected"], json!([0, 3]));
        assert_eq!(select(&item, 2, mods, true)["anchor"], 3);
        item["extended"] = false.into();
        assert_eq!(
            select(&item, 2, Default::default(), true)["selected"],
            json!([0, 3])
        );
        assert_eq!(
            select(&item, 3, Default::default(), false)["selected"],
            json!([0])
        );
    }

    #[test]
    fn default_action_uses_live_buttons_and_custom_ids() {
        let state = json!({"items":[{"id":1,"type":"button","visible":true,"enabled":false},{"id":3,"type":"button","visible":true,"enabled":true,"style":1}]});
        assert_eq!(default_button(&state, 1), Some(3));
        assert_eq!(
            range(&json!({"type":"scroll","min":1,"max":100,"page":10})),
            (1, 91)
        );
    }
}
