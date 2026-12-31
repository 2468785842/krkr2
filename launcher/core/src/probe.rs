use super::*;
use std::io::{BufRead, BufReader, SeekFrom};

const HEADER_LIMIT: u64 = 65536;
const IMAGE_LIMIT: u64 = 8 * 1024 * 1024;

// Keep the engine output on disk until the artwork worker needs a slot.
// TempPath closes the descriptor even while a large library is being scanned.
pub(super) struct Bundle {
    path: tempfile::TempPath,
    slots: Vec<(u64, usize)>,
}

impl Bundle {
    pub(super) fn read(&self, id: u64) -> Result<Vec<u8>> {
        ensure!((1..=9).contains(&id), "invalid probe image ID");
        let &(offset, size) = self.slots.get(id as usize - 1).context("missing image")?;
        ensure!(size > 0, "unavailable image");
        let mut file = File::open(&self.path)?;
        file.seek(SeekFrom::Start(offset))?;
        let mut bytes = vec![0; size];
        file.read_exact(&mut bytes)?;
        Ok(bytes)
    }
}

pub(super) struct Report {
    pub result: Value,
    pub called: bool,
    pub bundle: Option<Bundle>,
    pub loose: Vec<PathBuf>,
}

impl Report {
    pub fn new(result: Value, called: bool) -> Self {
        Self {
            result,
            called,
            bundle: None,
            loose: Vec::new(),
        }
    }
    pub fn failed(error: anyhow::Error) -> Self {
        Self::new(
            json!({"v":1, "status":"failed", "warnings":[error.to_string()], "evidence":[]}),
            true,
        )
    }
}

// One JSON line followed by a little-endian u32 size and payload for each
// metadata.images item. A zero length preserves an unavailable image's ID.
fn parse(mut output: tempfile::NamedTempFile, bundled: bool) -> Result<Report> {
    let file = output.as_file_mut();
    let end = file.metadata()?.len();
    file.rewind()?;
    let mut line = Vec::new();
    BufReader::new(&mut *file)
        .take(HEADER_LIMIT + 1)
        .read_until(b'\n', &mut line)?;
    ensure!(line.len() as u64 <= HEADER_LIMIT, "oversized probe");
    let result: Value = serde_json::from_slice(&line)?;
    ensure!(valid_probe(&result), "invalid probe protocol");
    let mut pos = line.len() as u64;
    let mut slots = vec![];
    if bundled && let Some(images) = result["metadata"]["images"].as_array() {
        ensure!(images.len() <= 9, "too many probe images");
        for (i, image) in images.iter().enumerate() {
            ensure!(image["id"] == i + 1, "invalid probe image order");
            file.seek(SeekFrom::Start(pos))?;
            let mut bytes = [0; 4];
            file.read_exact(&mut bytes)?;
            let len = u32::from_le_bytes(bytes) as u64;
            pos += 4;
            ensure!(
                len <= IMAGE_LIMIT && pos + len <= end,
                "invalid probe image size"
            );
            slots.push((pos, len as usize));
            pos += len;
        }
    }
    ensure!(pos == end, "unexpected probe output");
    let mut report = Report::new(result, true);
    if !slots.is_empty() {
        report.bundle = Some(Bundle {
            path: output.into_temp_path(),
            slots,
        });
    }
    Ok(report)
}

pub(super) fn inspect(engine: &Path, target: &Path, cancel: &AtomicBool) -> Result<Report> {
    let output = tempfile::NamedTempFile::new()?;
    if target.is_file()
        && invoke(
            engine,
            target,
            &["--probe", "--probe-images"],
            output.as_file(),
            cancel,
        )?
    {
        return parse(output, true);
    }
    // Loose games have no embedded images. Older engines reject the extra
    // switch and still support the original JSON and single-image commands.
    output.as_file().set_len(0)?;
    output.as_file().rewind()?;
    ensure!(
        invoke(engine, target, &["--probe"], output.as_file(), cancel)?,
        "probe failed"
    );
    parse(output, false)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fixture(ids: &[u64], data: &[u8]) -> tempfile::NamedTempFile {
        let mut out = tempfile::NamedTempFile::new().unwrap();
        let images: Vec<_> = ids.iter().map(|id| json!({"id": id})).collect();
        writeln!(
            out,
            "{}",
            json!({"v":1,"status":"confirmed","warnings":[],"evidence":[],
            "metadata":{"images": images}})
        )
        .unwrap();
        out.write_all(data).unwrap();
        out
    }

    #[test]
    fn batch_preserves_empty_slots_and_binary_data() -> Result<()> {
        let output = fixture(&[1, 2], &[0, 0, 0, 0, 4, 0, 0, 0, 0, 10, 13, 255]);
        let path = output.path().to_owned();
        let bundle = parse(output, true)?.bundle.unwrap();
        assert!(bundle.read(0).is_err());
        assert!(bundle.read(1).is_err());
        assert_eq!(bundle.read(2)?, [0, 10, 13, 255]);
        assert!(bundle.read(3).is_err());
        drop(bundle);
        assert!(!path.exists());
        Ok(())
    }

    #[test]
    fn batch_rejects_invalid_frames() {
        assert!(parse(fixture(&[2], &[0; 4]), true).is_err());
        assert!(parse(fixture(&[1], &[1, 0, 0, 0]), true).is_err());
        assert!(parse(fixture(&[1], &[0; 3]), true).is_err());
        assert!(parse(fixture(&[1], &u32::MAX.to_le_bytes()), true).is_err());
        assert!(parse(fixture(&[], &[0]), true).is_err());
        assert!(parse(fixture(&[1, 2, 3, 4, 5, 6, 7, 8, 9, 10], &[0; 40]), true).is_err());
        let mut oversized = fixture(&[], &[]);
        oversized.as_file_mut().rewind().unwrap();
        oversized.write_all(&vec![b' '; 65537]).unwrap();
        assert!(parse(oversized, true).is_err());
    }
}
