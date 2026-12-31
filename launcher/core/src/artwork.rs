use super::*;
use image::{DynamicImage, GenericImageView, ImageFormat, ImageReader, Limits};
use std::io::Cursor;
use std::sync::{Arc, Mutex};

// GPUI asks for every visible game's cover on each redraw. Keep the last
// completed selection available until a background job publishes its marker.
pub(super) type Markers = Arc<Mutex<HashMap<Uuid, Arc<Value>>>>;
struct Picture {
    bytes: Vec<u8>,
    ext: &'static str,
    width: u32,
    height: u32,
}
fn read_image(path: &Path) -> Result<Vec<u8>> {
    ensure!(path.symlink_metadata()?.is_file(), "regular image required");
    let mut bytes = vec![];
    File::open(path)?.take(8388609).read_to_end(&mut bytes)?;
    ensure!(bytes.len() <= 8388608, "image exceeds 8 MiB");
    Ok(bytes)
}

fn decode(bytes: &[u8]) -> Result<(DynamicImage, ImageFormat)> {
    let reader = || -> Result<_> {
        let mut input = ImageReader::new(Cursor::new(bytes)).with_guessed_format()?;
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
    let format = input.format().context("unknown image format")?;
    Ok((input.decode()?, format))
}

// Automatic candidates keep validated, display-sized originals. Only resize
// oversized images or convert a user's explicit selection to WebP.
fn picture(bytes: Vec<u8>, manual: bool) -> Result<Picture> {
    let (image, format) = decode(&bytes)?;
    let (width, height) = image.dimensions();
    if width.max(height) <= 1920 && (!manual || format == ImageFormat::WebP) {
        let ext = match format {
            ImageFormat::Png => "png",
            ImageFormat::Jpeg => "jpg",
            _ => "webp",
        };
        return Ok(Picture {
            bytes,
            ext,
            width,
            height,
        });
    }
    encode(image, 1920)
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
        ext: "webp",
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
pub struct ArtworkJob {
    id: Uuid,
    root: PathBuf,
    engine: PathBuf,
    path: PathBuf,
    images: Vec<Value>,
    bundle: Option<probe::Bundle>,
    loose: Vec<PathBuf>,
    markers: Markers,
}

impl ArtworkJob {
    pub(super) fn new(
        store: &Store,
        game: &Game,
        bundle: Option<probe::Bundle>,
        loose: Vec<PathBuf>,
    ) -> Self {
        Self {
            id: game.id,
            root: store.disk.root.clone(),
            engine: store.engine.clone(),
            path: game.launch_target(),
            images: game.probe["metadata"]["images"]
                .as_array()
                .cloned()
                .unwrap_or_default(),
            bundle,
            loose,
            markers: store.markers.clone(),
        }
    }
    pub fn id(&self) -> Uuid {
        self.id
    }

    fn archive_image(&self, index: u64, cancel: &AtomicBool) -> Result<Vec<u8>> {
        ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
        if let Some(bundle) = &self.bundle {
            return bundle.read(index);
        }
        let temp = tempfile::NamedTempFile::new_in(&self.root)?;
        ensure!(
            invoke(
                &self.engine,
                &self.path,
                &[&format!("--probe-image={index}")],
                temp.as_file(),
                cancel
            )?,
            "probe image failed"
        );
        read_image(temp.path())
    }
    fn composite(&self, images: &[Value], cancel: &AtomicBool) -> Option<Picture> {
        let matches_stem = |item: &Value, name: &str| {
            item["source"]
                .as_str()
                .and_then(|s| Path::new(s).file_stem())
                .and_then(|s| s.to_str())
                == Some(name)
        };
        let read = |item: &Value| {
            let id = item["id"].as_u64().filter(|i| (1..=9).contains(i))?;
            let bytes = self.archive_image(id, cancel).ok()?;
            Some(decode(&bytes).ok()?.0.into_rgba8())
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
}

fn slot_path(root: &Path, id: Uuid, slot: usize, meta: &Value) -> PathBuf {
    let ext = match meta["formats"][slot].as_str() {
        Some("png") => "png",
        Some("jpg") => "jpg",
        _ => "webp",
    };
    root.join(format!("cache/thumbnails/{id}-{slot}.{ext}"))
}

impl Store {
    fn automatic(&self, id: Uuid, field: &str, legacy: &str) -> PathBuf {
        if let Some(meta) = self.marker(id)
            && meta["policy"] == 4
        {
            // An absent orientation must not resolve to an old cached image.
            if let Some(i) = meta[field].as_u64().filter(|i| *i < MAX_IMAGES as u64) {
                return slot_path(&self.disk.root, id, i as usize, &meta);
            }
            return self
                .disk
                .root
                .join(format!("cache/thumbnails/{id}-{legacy}-v4.webp"));
        }
        self.disk
            .root
            .join(format!("cache/thumbnails/{id}-{legacy}-v2.webp"))
    }

    pub fn cover(&self, id: Uuid) -> PathBuf {
        let manual = self.disk.root.join(format!("games/{id}/cover.webp"));
        if manual.exists() {
            manual
        } else {
            self.automatic(id, "portrait", "cover")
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
            let path = slot_path(
                &self.disk.root,
                id,
                slot,
                &self.marker(id).unwrap_or_default(),
            );
            if path.is_file() {
                return path;
            }
        }
        let manual = self.disk.root.join(format!("games/{id}/background.webp"));
        if manual.exists() {
            manual
        } else {
            self.automatic(id, "default", "wide")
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
            atomic(&dst, &picture(read_image(src)?, true)?.bytes)?
        } else if dst.try_exists()? {
            fs::remove_file(dst)?
        }
        Ok(())
    }
    pub(super) fn marker(&self, id: Uuid) -> Option<Arc<Value>> {
        if let Some(meta) = self.markers.lock().unwrap().get(&id) {
            return Some(meta.clone());
        }
        let path = self.disk.root.join(format!("cache/thumbnails/{id}.json"));
        let meta = serde_json::from_slice(&fs::read(path).ok()?).ok()?;
        Some(
            self.markers
                .lock()
                .unwrap()
                .entry(id)
                .or_insert_with(|| Arc::new(meta))
                .clone(),
        )
    }
    pub fn outdated_artwork(&self) -> Vec<PathBuf> {
        self.library
            .games
            .iter()
            .filter(|g| {
                !g.detached
                    && !g.missing
                    && g.probe["status"] == "confirmed"
                    && self
                        .marker(g.id)
                        .is_none_or(|m| m["policy"] != 3 && m["policy"] != 4)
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
        let Some(meta) = self.marker(id) else {
            return vec![];
        };
        (0..candidate_count(&meta))
            .map(|i| slot_path(&self.disk.root, id, i, &meta))
            .filter(|p| p.is_file())
            .collect()
    }

    pub(super) fn artwork_current(&self, id: Uuid) -> bool {
        if !self
            .disk
            .root
            .join(format!("cache/thumbnails/{id}.json"))
            .is_file()
        {
            return false;
        }
        let Some(meta) = self.marker(id) else {
            return false;
        };
        let count = candidate_count(&meta);
        if meta["count"] != count
            || !(0..count).all(|i| slot_path(&self.disk.root, id, i, &meta).is_file())
        {
            return false;
        }
        if meta["policy"] == 4 {
            return meta["formats"].as_array().is_some_and(|f| f.len() == count);
        }
        meta["policy"] == 3
            && meta["cover"]
                == self
                    .disk
                    .root
                    .join(format!("cache/thumbnails/{id}-cover-v2.webp"))
                    .exists()
            && meta["wide"]
                == self
                    .disk
                    .root
                    .join(format!("cache/thumbnails/{id}-wide-v2.webp"))
                    .exists()
    }
}

fn candidate_count(meta: &Value) -> usize {
    meta["count"]
        .as_u64()
        .unwrap_or_default()
        .min(MAX_IMAGES as u64) as usize
}

impl ArtworkJob {
    pub fn run(self, cancel: &AtomicBool) -> Result<()> {
        ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
        let id = self.id;
        let marker = self.root.join(format!("cache/thumbnails/{id}.json"));
        let mut pictures = vec![];
        let mut choices = vec![];
        for p in &self.loose {
            if let Some(r) = rank(p) {
                choices.push((r, p.clone(), None));
            }
        }
        if !self.images.is_empty() {
            let images = &self.images[..self.images.len().min(MAX_IMAGES)];
            if let Some(pic) = self.composite(images, cancel) {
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
            let bytes = match index {
                Some(index) => self.archive_image(index, cancel),
                None => read_image(&src),
            };
            if let Ok(pic) = bytes.and_then(|bytes| picture(bytes, false)) {
                pictures.push((kind, pic))
            }
        }
        ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
        let formats: Vec<_> = pictures.iter().map(|(_, p)| p.ext).collect();
        let best = |landscape: bool| {
            pictures
                .iter()
                .enumerate()
                .rev()
                .filter(|(_, (kind, p))| *kind != Kind::Menu && (p.width > p.height) == landscape)
                .max_by_key(|(_, (kind, p))| (*kind == Kind::Background, p.width * p.height))
                .map(|(i, _)| i)
        };
        let landscape: Vec<_> = pictures
            .iter()
            .map(|(kind, p)| *kind != Kind::Menu && p.width > p.height)
            .collect();
        let meta = Arc::new(
            json!({"policy":4,"default":best(true),"portrait":best(false),
            "landscape":landscape,"count":pictures.len(),"formats":formats}),
        );
        for (i, (_, pic)) in pictures.iter().enumerate() {
            ensure!(!cancel.load(Ordering::Relaxed), "cancelled");
            atomic(&slot_path(&self.root, id, i, &meta), &pic.bytes)?;
        }
        atomic(&marker, &serde_json::to_vec(meta.as_ref())?)?;
        // Remove superseded slots only after the new marker is durable.
        let previous = self.markers.lock().unwrap().insert(id, meta.clone());
        if let Some(old) = previous {
            for i in 0..candidate_count(&old) {
                let path = slot_path(&self.root, id, i, &old);
                if i >= pictures.len() || path != slot_path(&self.root, id, i, &meta) {
                    let _ = fs::remove_file(path);
                }
            }
            if old["policy"] == 3 {
                for name in ["wide", "cover"] {
                    let _ = fs::remove_file(
                        self.root
                            .join(format!("cache/thumbnails/{id}-{name}-v2.webp")),
                    );
                }
            }
        }
        Ok(())
    }
}
