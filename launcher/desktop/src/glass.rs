use super::{LibraryView, palette};
use gpui::{prelude::*, *};
use image::{Frame, ImageBuffer, Rgba, imageops};
use std::sync::Arc;

// Keep one small blurred texture per window. The source is GPUI's decoded
// image, so changing artwork at the same path also invalidates the blur.
#[derive(Default)]
pub(super) struct Glass {
    source: Option<ImageId>,
    texture: Option<Arc<RenderImage>>,
    task: Option<Task<()>>,
}

fn blur(source: &RenderImage) -> RenderImage {
    let size = source.size(0);
    let (w, h) = (u32::from(size.width), u32::from(size.height));
    // Both RenderImages use BGRA. Each channel is filtered independently.
    let pixels = ImageBuffer::<Rgba<u8>, _>::from_raw(w, h, source.as_bytes(0).unwrap()).unwrap();
    let scale = (w.max(h) as f32 / 192.).max(1.);
    let dimension = |n| ((n as f32 / scale).round() as u32).max(1);
    let small = imageops::resize(
        &pixels,
        dimension(w),
        dimension(h),
        imageops::FilterType::Nearest,
    );
    let blurred = imageops::blur(&small, 3.);
    RenderImage::new([Frame::new(blurred)])
}

impl Glass {
    pub fn blurred(&self) -> Option<Arc<RenderImage>> {
        self.texture.clone()
    }

    pub fn prepare(
        &mut self,
        image: Option<Arc<RenderImage>>,
        window: &mut Window,
        cx: &mut Context<LibraryView>,
    ) {
        let id = image.as_ref().map(|image| image.id);
        if self.source == id {
            return;
        }
        self.source = id;
        self.task = None;
        if let Some(old) = self.texture.take() {
            cx.drop_image(old, Some(window));
        }
        let Some(image) = image else { return };
        let task = cx.background_executor().spawn(async move { blur(&image) });
        self.task = Some(cx.spawn(async move |view, cx| {
            let texture = Arc::new(task.await);
            let _ = view.update(cx, |view, cx| {
                view.glass.texture = Some(texture);
                cx.notify();
            });
        }));
    }

    // The right pane's overflow mask gives us the wallpaper bounds, even
    // when the sidebar, status bar or window changes size.
    pub fn panel(&self) -> Div {
        let texture = self.blurred();
        let tint = palette().glass;
        div()
            .relative()
            .rounded(px(10.))
            .shadow_md()
            .child(
                canvas(
                    |_, _, _| (),
                    move |bounds, _, window, _| {
                        if let Some(image) = texture {
                            let wallpaper = window.content_mask().bounds;
                            let crop = ObjectFit::Cover.get_bounds(wallpaper, image.size(0));
                            window.with_content_mask(Some(ContentMask { bounds }), |window| {
                                let _ =
                                    window.paint_image(crop, Corners::default(), image, 0, false);
                            });
                        }
                    },
                )
                .absolute()
                // GPUI masks are rectangular. Keep the blurred layer inside
                // the rounded tint, including at the four corners.
                .inset(px(3.)),
            )
            .child(
                div()
                    .absolute()
                    .inset_0()
                    .bg(rgba(tint))
                    .rounded(px(10.))
                    .border_1()
                    .border_color(rgba(0xffffff46)),
            )
    }
}

#[cfg(test)]
mod tests {
    use super::{Frame, ImageBuffer, RenderImage, Rgba, blur};

    #[test]
    fn blur_preserves_aspect_and_softens_edges() {
        for (w, h) in [(384, 216), (216, 384)] {
            let source = ImageBuffer::from_fn(w, h, |x, _| {
                Rgba([if x < w / 2 { 0 } else { 255 }, 0, 0, 255])
            });
            let image = blur(&RenderImage::new([Frame::new(source)]));
            let size = image.size(0);
            assert_eq!(u32::from(size.width), w / 2);
            assert_eq!(u32::from(size.height), h / 2);
            let pixel = image.as_bytes(0).unwrap()[w as usize];
            assert!(pixel > 0 && pixel < 255);
        }
    }
}
