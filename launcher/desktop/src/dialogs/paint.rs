//! Same clipped, straight-alpha owner draw operations as Win32DialogDrawing.h.
//! Only the byte order changes when the result reaches GPUI.
use super::*;
use image::{Frame, RgbaImage};
use launcher_core::DialogImage;

pub(super) fn texture(w: u32, h: u32, mut rgba: Vec<u8>) -> Option<Arc<RenderImage>> {
    for p in rgba.chunks_exact_mut(4) {
        p.swap(0, 2);
    }
    let frame = Frame::new(RgbaImage::from_raw(w, h, rgba)?);
    Some(Arc::new(RenderImage::new(vec![frame])))
}

struct Layer {
    w: i32,
    h: i32,
    rgba: Vec<u8>,
}
impl Layer {
    fn fill(&mut self, x: i32, y: i32, right: i32, bottom: i32, color: i32) {
        let start = x.max(0);
        let end = right.min(self.w);
        if color < 0 || start >= end {
            return;
        }
        let rgba = [(color >> 16) as u8, (color >> 8) as u8, color as u8, 255];
        for row in y.max(0)..bottom.min(self.h) {
            let from = ((row * self.w + start) * 4) as usize;
            let to = ((row * self.w + end) * 4) as usize;
            for pixel in self.rgba[from..to].chunks_exact_mut(4) {
                pixel.copy_from_slice(&rgba);
            }
        }
    }

    fn line(&mut self, mut a: (i32, i32), mut b: (i32, i32), stroke: i32, color: i32) {
        let steep = (a.1 - b.1).abs() > (a.0 - b.0).abs();
        if steep {
            a = (a.1, a.0);
            b = (b.1, b.0);
        }
        if a.0 > b.0 {
            std::mem::swap(&mut a, &mut b);
        }
        let before = stroke / 2;
        let after = stroke - before;
        let end = (b.0 + after).min(if steep { self.h } else { self.w });
        for x in (a.0 - before).max(0)..end {
            let t = (x.clamp(a.0, b.0) - a.0) as f64 / (b.0 - a.0).max(1) as f64;
            let y = (a.1 as f64 + (b.1 - a.1) as f64 * t + 0.5).floor() as i32;
            if steep {
                self.fill(y - before, x, y + after, x + 1, color);
            } else {
                self.fill(x, y - before, x + 1, y + after, color);
            }
        }
    }

    fn image(&mut self, x: i32, y: i32, w: i32, h: i32, image: &DialogImage) {
        for row in y.max(0)..(y + h).min(self.h) {
            let sy = (row - y) as u64 * image.height as u64 / h as u64;
            for col in x.max(0)..(x + w).min(self.w) {
                let sx = (col - x) as u64 * image.width as u64 / w as u64;
                let start = ((sy * image.width as u64 + sx) * 4) as usize;
                let src = &image.rgba[start..start + 4];
                if src[3] == 0 {
                    continue;
                }
                let at = ((row * self.w + col) * 4) as usize;
                let dst = &mut self.rgba[at..at + 4];
                let front = src[3] as u32 * 255;
                let back = dst[3] as u32 * (255 - src[3] as u32);
                let sum = front + back;
                for i in 0..3 {
                    dst[i] = ((src[i] as u32 * front + dst[i] as u32 * back + sum / 2) / sum) as u8;
                }
                dst[3] = ((sum + 127) / 255) as u8;
            }
        }
    }
}

fn paint(
    w: i32,
    h: i32,
    ops: &[Value],
    resources: &HashMap<u64, Arc<DialogImage>>,
) -> Option<Vec<u8>> {
    if ops.is_empty() || w <= 0 || h <= 0 || w > 4 * 1024 * 1024 / h {
        return None;
    }
    let mut surface = Layer {
        w,
        h,
        rgba: vec![0; (w * h * 4) as usize],
    };
    for op in ops.iter().take(256) {
        let num = |key: &str| number(op, key).clamp(-65535, 65535);
        let color = number(op, "color");
        let s = num("stroke").clamp(1, 64);
        let (x, y, w, h) = (num("x"), num("y"), num("width"), num("height"));
        match text(op, "op") {
            "line" => surface.line((num("x1"), num("y1")), (num("x2"), num("y2")), s, color),
            "rect" if w > 0 && h > 0 => {
                let (r, b) = (x + w, y + h);
                surface.fill(x, y, r, b, number(op, "fill"));
                surface.fill(x, y, r, (y + s).min(b), color);
                surface.fill(x, (b - s).max(y), r, b, color);
                surface.fill(x, y, (x + s).min(r), b, color);
                surface.fill((r - s).max(x), y, r, b, color);
            }
            "image" if w > 0 && h > 0 => {
                if let Some(image) = op["resource"].as_u64().and_then(|id| resources.get(&id)) {
                    surface.image(x, y, w, h, image);
                }
            }
            _ => {}
        }
    }
    Some(surface.rgba)
}

#[derive(Default)]
pub(super) struct Images {
    items: HashMap<(i32, usize), Arc<RenderImage>>,
    pixels: usize,
}
impl Images {
    #[cfg(all(test, target_os = "windows"))]
    pub fn has_preview(&self, id: i32) -> bool {
        self.items.contains_key(&(id, usize::MAX))
    }
    pub fn reset(&mut self, window: &mut Window) {
        for (_, image) in self.items.drain() {
            let _ = window.drop_image(image);
        }
        self.pixels = 0;
    }
    pub fn preview(&mut self, id: i32, snapshot: &DialogSnapshot) -> Option<Arc<RenderImage>> {
        let key = (id, usize::MAX);
        if let Some(img) = self.items.get(&key) {
            return Some(img.clone());
        }
        let image = snapshot.previews.get(&id)?;
        let img = texture(image.width, image.height, image.rgba.clone())?;
        self.items.insert(key, img.clone());
        Some(img)
    }
    pub fn row(
        &mut self,
        id: i32,
        index: usize,
        w: i32,
        h: i32,
        row: &Value,
        snapshot: &DialogSnapshot,
    ) -> Option<Arc<RenderImage>> {
        let key = (id, index);
        if let Some(img) = self.items.get(&key) {
            return Some(img.clone());
        }
        let operations = row["commands"].as_array()?;
        let pixels = w.max(0) as usize * h.max(0) as usize;
        if pixels > 4 * 1024 * 1024 - self.pixels {
            return None;
        }
        let rgba = paint(w, h, operations, &snapshot.resources)?;
        let img = texture(w as u32, h as u32, rgba)?;
        self.pixels += pixels;
        self.items.insert(key, img.clone());
        Some(img)
    }
}

#[cfg(test)]
mod tests {
    use super::{Arc, DialogImage, HashMap, json, paint, texture};
    #[test]
    fn clipped_source_alpha_stroke_and_bgra() {
        let image = DialogImage {
            width: 2,
            height: 1,
            rgba: vec![255, 0, 0, 255, 0, 255, 255, 128],
        };
        let commands = [
            json!({"op":"rect","x":0,"y":0,"width":5,"height":3,"fill":0xff9f00,"color":0x00cf60,"stroke":1}),
            json!({"op":"image","x":-2,"y":1,"width":6,"height":1,"resource":4}),
            json!({"op":"line","x1":3,"y1":1,"x2":3,"y2":0,"color":0xff00cc}),
        ];
        let pixels = paint(5, 3, &commands, &HashMap::from([(4, Arc::new(image))])).unwrap();
        assert_eq!(&pixels[0..4], &[0, 207, 96, 255]);
        assert_eq!(&pixels[24..28], &[127, 207, 128, 255]);
        assert_eq!(&pixels[32..36], &[255, 0, 204, 255]);
        let bgra = texture(5, 3, pixels).unwrap();
        assert_eq!(&bgra.as_bytes(0).unwrap()[24..28], &[128, 207, 127, 255]);
    }
}
