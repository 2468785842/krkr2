use gpui::{AssetSource, Result, SharedString, Styled, Svg, px, rgb, svg};
use std::borrow::Cow;

pub struct Assets;

// All artwork ships in the executable, including when launched outside the repo.
macro_rules! outline {
    ($path:literal) => {
        concat!(
            r#"<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" fill="none" stroke="black" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d=""#,
            $path,
            r#""/></svg>"#
        ).as_bytes()
    };
}

const FILES: &[(&str, &[u8])] = &[
    ("art/coast.jpg", include_bytes!("../assets/coast.jpg")),
    ("art/krkr.png", include_bytes!("../../../branding/krkr.png")),
    ("library", outline!("M4 4v16M8 4v16M12 4v16M16 5l4 15")),
    (
        "heart",
        outline!("M12 21 4 13C-3 5 7 0 12 7 17 0 27 5 20 13Z"),
    ),
    ("recent", outline!("M3 11a9 9 0 1 1 2 7M3 5v6h6M12 7v5l3 2")),
    (
        "manage",
        outline!(
            "M3 6h4m4 0h10M3 12h10m4 0h4M3 18h4m4 0h10M9 4a2 2 0 1 0 .01 0M15 10a2 2 0 1 0 .01 0M9 16a2 2 0 1 0 .01 0"
        ),
    ),
    (
        "settings",
        outline!(
            "M9 5l1-3h4l1 3 2 1 3-.3 2 3.5-2 2v2l2 2-2 3.4-3-.5-2 1-1 3h-4l-1-3-2-1-3 .5-2-3.4 2-2v-2l-2-2L4 5.7 7 6ZM12 8.5a3.5 3.5 0 1 0 .01 0"
        ),
    ),
    ("about", outline!("M12 2a10 10 0 1 0 .01 0M12 11v6M12 7v.4")),
    ("search", outline!("M10.5 3a7.5 7.5 0 1 0 .01 0M16 16l5 5")),
    ("close", outline!("M6 6l12 12M6 18 18 6")),
    (
        "folder",
        outline!("M3 6q0-2 2-2h5l2 3h7q2 0 2 2v9q0 2-2 2H5q-2 0-2-2ZM9 13.5h6m-3-3v6"),
    ),
    ("archive", outline!("M5 9v11h14V9M3 4h18v5H3ZM10 13h4")),
    ("refresh", outline!("M20 10a8 8 0 1 0 0 5M20 4v6h-6")),
    ("right", outline!("M9 5l7 7-7 7")),
    ("down", outline!("M5 9l7 7 7-7")),
    (
        "hide",
        outline!("M3 3l18 18M8 6Q16 3 22 12q-1 3-4 5M5 8l-3 4q5 9 14 6M9 9a4 4 0 0 0 6 6"),
    ),
    ("spinner", outline!("M12 2a10 10 0 1 1-10 10")),
    (
        "shield",
        outline!("M12 2 3 6v5q0 7 9 11 9-4 9-11V6ZM8 12l3 3 5-6"),
    ),
    ("menu", outline!("M4 6h16M4 12h16M4 18h16")),
    ("logs", outline!("M3 4h18v16H3ZM7 9l3 3-3 3M13 15h4")),
];

impl AssetSource for Assets {
    fn load(&self, path: &str) -> Result<Option<Cow<'static, [u8]>>> {
        Ok(FILES
            .iter()
            .find(|(name, _)| *name == path)
            .map(|(_, data)| Cow::Borrowed(*data)))
    }

    fn list(&self, path: &str) -> Result<Vec<SharedString>> {
        Ok(FILES
            .iter()
            .filter(|(name, _)| name.starts_with(path))
            .map(|(name, _)| (*name).into())
            .collect())
    }
}

pub fn icon(name: &'static str, color: u32) -> Svg {
    svg()
        .path(name)
        .size(px(17.))
        .flex_none()
        .text_color(rgb(color))
}
