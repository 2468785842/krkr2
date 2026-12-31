use super::*;
use image::{DynamicImage, GenericImageView, ImageFormat, ImageReader, Limits};
use std::io::Cursor;
struct Picture {
    bytes: Vec<u8>,
    width: u32,
    height: u32,
}
fn decode(path: &Path) -> Result<(DynamicImage, Option<Vec<u8>>)> {
    ensure!(path.symlink_metadata()?.is_file(), "regular image required");
    let mut bytes = vec![];
    File::open(path)?.take(8388609).read_to_end(&mut bytes)?;
    ensure!(bytes.len() <= 8388608, "image exceeds 8 MiB");
    let reader = || -> Result<_> {
        let mut input = ImageReader::new(Cursor::new(&bytes)).with_guessed_format()?;
        ensure!(
            matches!(
                input.format(),
                Some(ImageFormat::Jpeg | ImageFormat::Png | ImageFormat::WebP)
            ),
            "unsupported image"
        );
        let mut limits = Limits::default();
        limits.max_alloc = Some(128 * 1024 * 1024);
        input.limits(limits);
        Ok(input)
    };
    let (w, h) = reader()?.into_dimensions()?;
    ensure!(
        w > 0 && h > 0 && u64::from(w) * u64::from(h) <= 16000000,
        "image exceeds pixel limit"
    );
    let input = reader()?;
    let original = input.format() == Some(ImageFormat::WebP);
    let image = input.decode()?;
    Ok((image, original.then_some(bytes)))
}
fn webp(path: &Path, edge: u32) -> Result<Picture> {
    let (image, original) = decode(path)?;
    let (width, height) = image.dimensions();
    if width.max(height) <= edge
        && let Some(bytes) = original
    {
        return Ok(Picture {
            bytes,
            width,
            height,
        });
    }
    encode(image, edge)
}
fn encode(image: DynamicImage, edge: u32) -> Result<Picture> {
    let (w, h) = image.dimensions();
    let image = if w.max(h) > edge {
        image.thumbnail(edge, edge)
    } else {
        image
    };
    let mut output = Cursor::new(vec![]);
    image.write_to(&mut output, ImageFormat::WebP)?;
    Ok(Picture {
        bytes: output.into_inner(),
        width: w,
        height: h,
    })
}
// 顺序与 GameProbe.cpp 的 XP3 候选一致。菜单图仅供手动挑选。
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
enum Kind {
    Background,
    Artwork,
    Menu,
}
fn rank(name: &Path) -> Option<(Kind, usize)> {
    let stem = name.file_stem()?.to_str()?;
    let prefix = stem.trim_end_matches(|c: char| c.is_ascii_digit());
    if (1..=3).contains(&(stem.len() - prefix.len()))
        && ["title_bg", "titlebg", "title_bg_"]
            .iter()
            .any(|n| prefix.eq_ignore_ascii_case(n))
    {
        return Some((Kind::Background, 0));
    }
    for (kind, names) in [
        (
            Kind::Background,
            &[
                "title_bg",
                "titlebg",
                "title_background",
                "bg_title",
                "mainmenu_bg",
                "menu_bg",
                "background",
            ][..],
        ),
        (Kind::Artwork, &["cover", "poster", "banner"][..]),
        (Kind::Menu, &["title", "mainmenu"][..]),
    ] {
        if let Some(index) = names.iter().position(|n| stem.eq_ignore_ascii_case(n)) {
            return Some((kind, index));
        }
    }
    None
}
pub(super) fn loose_images(dir: &Path) -> Result<Vec<PathBuf>> {
    let mut images = Vec::new();
    for sub in ["", "bgimage", "image", "system", "title"] {
        let folder = dir.join(sub);
        if !sub.is_empty() && (folder.is_symlink() || !folder.is_dir()) {
            continue;
        }
        for item in fs::read_dir(folder)? {
            let item = item?;
            let p = item.path();
            if rank(&p).is_some()
                && p.extension().is_some_and(|ext| {
                    ["png", "jpg", "jpeg", "webp"]
                        .iter()
                        .any(|s| ext.eq_ignore_ascii_case(s))
                })
                && item.file_type()?.is_file()
            {
                images.push(p)
            }
        }
    }
    Ok(images)
}

const MAX_IMAGES: usize = 9;
impl Store {
    fn archive_image(
        &self,
        path: &Path,
        index: u64,
        cancel: &AtomicBool,
    ) -> Result<tempfile::NamedTempFile> {
        let temp = tempfile::NamedTempFile::new_in(&self.disk.root)?;
        invoke(
            &self.engine,
            path,
            &format!("--probe-image={index}"),
            temp.as_file(),
            cancel,
        )?;
        Ok(temp)
    }
    fn composite(&self, path: &Path, images: &[Value], cancel: &AtomicBool) -> Option<Picture> {
        let matches_stem = |item: &Value, name: &str| {
            item["source"]
                .as_str()
                .and_then(|s| Path::new(s).file_stem())
                .and_then(|s| s.to_str())
                == Some(name)
        };
        let read = |item: &Value| {
            let id = item["id"].as_u64().filter(|i| (1..=9).contains(i))?;
            let temp = self.archive_image(path, id, cancel).ok()?;
            Some(decode(temp.path()).ok()?.0.into_rgba8())
        };
        let base = images
            .iter()
            .find(|item| matches_stem(item, "title@背景%base"))?;
        let group = base["group"].as_str()?;
        let mut canvas = read(base)?;
        for layer in ["title@キャラ%layer", "title@ロゴ%layer"] {
            let Some(item) = images
                .iter()
                .find(|v| v["group"] == group && matches_stem(v, layer))
            else {
                continue;
            };
            if let (Some(x), Some(y)) = (item["offset"][0].as_i64(), item["offset"][1].as_i64())
                && (-16384..=16384).contains(&x)
                && (-16384..=16384).contains(&y)
                && let Some(top) = read(item)
            {
                image::imageops::overlay(&mut canvas, &top, x, y);
            }
        }
        encode(DynamicImage::ImageRgba8(canvas), 1920).ok()
    }

    pub fn cover(&self, id: Uuid) -> PathBuf {
        let manual = self.disk.root.join(format!("games/{id}/cover.webp"));
        if manual.exists() {
            manual
        } else {
            self.disk
                .root
                .join(format!("cache/thumbnails/{id}-cover-v2.webp"))
        }
    }
    pub fn select_background(&mut self, id: Uuid, index: usize) -> Result<()> {
        ensure!(
            self.background_slots(id).0.contains(&index),
            "missing background"
        );
        self.edit(id, |g| g.background_slot = Some(index))
    }
    pub fn background(&self, id: Uuid) -> PathBuf {
        if let Some(slot) = self
            .by_id
            .get(&id)
            .and_then(|i| self.library.games[*i].background_slot)
            && slot < MAX_IMAGES
            && self.background_slots(id).0.contains(&slot)
        {
            let path = self
                .disk
                .root
                .join(format!("cache/thumbnails/{id}-{slot}.webp"));
            if path.is_file() {
                return path;
            }
        }
        let manual = self.disk.root.join(format!("games/{id}/background.webp"));
        if manual.exists() {
            manual
        } else {
            self.disk
                .root
                .join(format!("cache/thumbnails/{id}-wide-v2.webp"))
        }
    }
    pub fn set_background(&mut self, id: Uuid, path: Option<&Path>) -> Result<()> {
        self.artwork(id, "background", path)?;
        if self.library.games[self.by_id[&id]]
            .background_slot
            .is_some()
        {
            self.edit(id, |g| g.background_slot = None)?;
        }
        Ok(())
    }
    pub fn set_cover(&mut self, id: Uuid, path: Option<&Path>) -> Result<()> {
        self.artwork(id, "cover", path)
    }
    fn artwork(&mut self, id: Uuid, kind: &str, path: Option<&Path>) -> Result<()> {
        ensure!(self.by_id.contains_key(&id), "missing game");
        let dst = self.disk.root.join(format!("games/{id}/{kind}.webp"));
        if let Some(src) = path {
            atomic(&dst, &webp(src, 1920)?.bytes)?
        } else if dst.try_exists()? {
            fs::remove_file(dst)?
        }
        Ok(())
    }
    fn marker(&self, id: Uuid) -> Option<Value> {
        let path = self.disk.root.join(format!("cache/thumbnails/{id}.json"));
        serde_json::from_slice(&fs::read(path).ok()?).ok()
    }
    pub fn outdated_artwork(&self) -> Vec<PathBuf> {
        self.library
            .games
            .iter()
            .filter(|g| {
                !g.detached && !g.missing && self.marker(g.id).is_some_and(|m| m["policy"] != 3)
            })
            .map(|g| g.path.clone())
            .collect()
    }
    pub fn background_slots(&self, id: Uuid) -> (Vec<usize>, Option<usize>) {
        let Some(meta) = self.marker(id) else {
            return Default::default();
        };
        let slots: Vec<_> = (0..MAX_IMAGES)
            .filter(|i| meta["landscape"][*i] == true)
            .collect();
        let selected = self
            .by_id
            .get(&id)
            .and_then(|i| self.library.games[*i].background_slot)
            .filter(|i| slots.contains(i))
            .or_else(|| {
                if self
                    .disk
                    .root
                    .join(format!("games/{id}/background.webp"))
                    .is_file()
                {
                    None
                } else {
                    meta["default"].as_u64().map(|n| n as usize)
                }
            });
        (slots, selected)
    }
    pub fn candidates(&self, id: Uuid) -> Vec<PathBuf> {
        (0..MAX_IMAGES)
            .map(|i| {
                self.disk
                    .root
                    .join(format!("cache/thumbnails/{id}-{i}.webp"))
            })
            .filter(|p| p.is_file())
            .collect()
    }
    pub(super) fn thumbnail(&self, game: &Game, refresh: bool, cancel: &AtomicBool) -> Result<()> {
        let id = game.id;
        let path = &game.launch_target();
        let dst = self
            .disk
            .root
            .join(format!("cache/thumbnails/{id}-cover-v2.webp"));
        let dir = if path.is_dir() {
            path
        } else {
            path.parent().context("no parent")?
        };
        let wide = self
            .disk
            .root
            .join(format!("cache/thumbnails/{id}-wide-v2.webp"));
        let marker = self.disk.root.join(format!("cache/thumbnails/{id}.json"));
        if !refresh
            && let Ok(bytes) = fs::read(&marker)
            && let Ok(m) = serde_json::from_slice::<Value>(&bytes)
            && m["policy"] == 3
            && m["count"] == self.candidates(id).len()
            && m["cover"] == dst.exists()
            && m["wide"] == wide.exists()
        {
            return Ok(());
        }
        if marker.try_exists()? {
            fs::remove_file(&marker)?;
        }
        let mut pictures = vec![];
        let mut choices = vec![];
        for p in loose_images(dir)? {
            if let Some(r) = rank(&p) {
                choices.push((r, p, None));
            }
        }
        if let Some(images) = game.probe["metadata"]["images"].as_array() {
            let images = &images[..images.len().min(MAX_IMAGES)];
            if let Some(pic) = self.composite(path, images, cancel) {
                pictures.push((Kind::Background, pic))
            }
            for image in images {
                if let (Some(index @ 1..=9), Some(name)) =
                    (image["id"].as_u64(), image["source"].as_str())
                    && let Some(r) = rank(Path::new(name))
                {
                    choices.push((r, PathBuf::from(name), Some(index)));
                }
            }
        }
        choices.sort();
        for ((kind, _), src, index) in choices {
            if pictures.len() == MAX_IMAGES || cancel.load(Ordering::Relaxed) {
                break;
            }
            let temp;
            let source = if let Some(index) = index {
                let Ok(file) = self.archive_image(path, index, cancel) else {
                    continue;
                };
                temp = file;
                temp.path()
            } else {
                &src
            };
            if let Ok(pic) = webp(source, 1920) {
                pictures.push((kind, pic))
            }
        }
        ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
        for i in 0..MAX_IMAGES {
            let slot = self
                .disk
                .root
                .join(format!("cache/thumbnails/{id}-{i}.webp"));
            if let Some((_, pic)) = pictures.get(i) {
                atomic(&slot, &pic.bytes)?
            } else if slot.try_exists()? {
                fs::remove_file(slot)?
            }
        }
        let mut default_slot = None;
        for (dest, landscape) in [(&dst, false), (&wide, true)] {
            let choice = pictures
                .iter()
                .enumerate()
                .rev()
                .filter(|(_, (kind, p))| *kind != Kind::Menu && (p.width > p.height) == landscape)
                .max_by_key(|(_, (kind, p))| (*kind == Kind::Background, p.width * p.height));
            if let Some((i, (_, pic))) = choice {
                if landscape {
                    default_slot = Some(i);
                }
                atomic(dest, &pic.bytes)?
            } else if dest.try_exists()? {
                fs::remove_file(dest)?
            }
        }
        let landscape: Vec<_> = pictures
            .iter()
            .map(|(kind, p)| *kind != Kind::Menu && p.width > p.height)
            .collect();
        atomic(
            &marker,
            &serde_json::to_vec(
                &json!({"policy":3,"default":default_slot,"landscape":landscape,"count":pictures.len(),"cover":dst.exists(),"wide":wide.exists()}),
            )?,
        )
    }
}
