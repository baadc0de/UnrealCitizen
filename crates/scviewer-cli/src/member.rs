//! Inspect archive members and print native planet elevation windows without loading DataCore.
use anyhow::{Context, Result, ensure};
use clap::Args;
use starbreaker_3d::planet::GlobalElevation;
use starbreaker_chunks::ChunkFile;
use starbreaker_p4k::{MappedP4k, P4kArchive};
use std::{fmt::Write, path::Path};

#[derive(Args)]
pub(super) struct Options {
    /// Top-level archive path, including Data/ or Engine/.
    path: String,
    /// Inner path as shown by --list (either slash style, case-insensitive).
    member: Option<String>,
    /// List the nested archive's members and uncompressed sizes.
    #[arg(long, conflicts_with_all = ["member", "chunk", "chunks"])]
    list: bool,
    /// Select a zero-based CrCh chunk. The sole text chunk is selected automatically.
    #[arg(long)]
    chunk: Option<usize>,
    /// Display CrCh chunk types, versions, sizes and hex prefixes.
    #[arg(long, conflicts_with = "chunk")]
    chunks: bool,
}

fn open(path: Option<&Path>) -> Result<MappedP4k> {
    Ok(MappedP4k::open(match path {
        Some(p) => p.to_owned(),
        None => starbreaker_p4k::find_p4k()?.0,
    })?)
}

impl Options {
    pub fn run(&self, path: Option<&Path>) -> Result<()> {
        let archive = open(path)?;
        let bytes = archive.read_file(&self.path.replace('/', "\\"))?;
        if self.list || self.member.is_some() {
            let zip =
                P4kArchive::from_bytes(&bytes).with_context(|| format!("opening {}", self.path))?;
            if let Some(member) = &self.member {
                let entry = zip
                    .entry_case_insensitive(&member.replace('\\', "/"))
                    .or_else(|| zip.entry_case_insensitive(&member.replace('/', "\\")))
                    .with_context(|| format!("{} has no member {member}", self.path))?;
                println!(
                    "{}",
                    inspect(&zip.read(entry)?, self.chunk, self.chunks)
                        .with_context(|| format!("{}::{member}", self.path))?
                );
            } else {
                for entry in zip.entries() {
                    println!(
                        "{}\t{}",
                        entry.name.replace('\\', "/"),
                        entry.uncompressed_size
                    );
                }
            }
        } else {
            println!(
                "{}",
                inspect(&bytes, self.chunk, self.chunks).with_context(|| self.path.clone())?
            );
        }
        Ok(())
    }
}

#[derive(Args)]
pub(super) struct Grid {
    /// Global elevation DDS in the P4k.
    path: String,
    /// Body-relative Cartesian x,y,z (for example, a child container's pos).
    #[arg(long, allow_hyphen_values = true, value_parser = parse_position)]
    position: [f64; 3],
    /// Number of native texels on each side of the centre.
    #[arg(long, default_value_t = 4)]
    radius: u32,
}

fn parse_position(s: &str) -> Result<[f64; 3]> {
    let values: Vec<f64> = s
        .split(',')
        .map(|s| s.trim().parse())
        .collect::<Result<_, _>>()?;
    values
        .try_into()
        .map_err(|_| anyhow::anyhow!("expected x,y,z"))
}

impl Grid {
    pub fn run(&self, path: Option<&Path>) -> Result<()> {
        let bytes = open(path)?.read_file(&self.path.replace('/', "\\"))?;
        let map = GlobalElevation::from_dds(&bytes).with_context(|| self.path.clone())?;
        let (w, h) = map.dimensions();
        let (cx, cy) = map
            .texel(self.position)
            .context("expected a finite nonzero body-frame position")?;
        let radius = self.radius;
        ensure!(
            radius <= (w - 1) / 2 && radius <= cy && radius < h - cy,
            "window exceeds the map width or crosses a pole"
        );
        let mut min = u16::MAX;
        let mut max = u16::MIN;
        for row in cy - radius..=cy + radius {
            let mut line = String::new();
            for dx in -i64::from(radius)..=i64::from(radius) {
                let col = (i64::from(cx) + dx).rem_euclid(i64::from(w)) as u32;
                let value = map.sample(col, row).unwrap();
                min = min.min(value);
                max = max.max(value);
                if !line.is_empty() {
                    line.push(',');
                }
                write!(line, "{value}")?;
            }
            println!("{line}");
        }
        let side = 2 * radius + 1;
        eprintln!("{w}x{h} source; centre ({cx},{cy}); {side}x{side} grid; u16 range {min}..{max}");
        Ok(())
    }
}

fn text_payload(bytes: &[u8]) -> Result<Option<String>> {
    if starbreaker_cryxml::is_cryxmlb(bytes) {
        return Ok(Some(starbreaker_cryxml::from_bytes(bytes)?.to_string()));
    }
    Ok(std::str::from_utf8(bytes)
        .ok()
        .filter(|s| {
            !s.is_empty()
                && !s
                    .chars()
                    .any(|c| c.is_control() && !matches!(c, '\n' | '\t' | '\r'))
        })
        .map(str::to_owned))
}

fn summary(bytes: &[u8]) -> String {
    let mut text = format!("{} bytes", bytes.len());
    for byte in bytes.iter().take(32) {
        write!(text, " {byte:02x}").unwrap();
    }
    text
}

fn inspect(bytes: &[u8], selected: Option<usize>, chunks: bool) -> Result<String> {
    if !bytes.starts_with(b"CrCh") {
        ensure!(
            selected.is_none() && !chunks,
            "chunk inspection requires a CrCh file"
        );
        return Ok(text_payload(bytes)?.unwrap_or_else(|| summary(bytes)));
    }
    let ChunkFile::CrCh(file) = ChunkFile::from_bytes(bytes)? else {
        unreachable!()
    };
    if let Some(i) = selected {
        let chunk = file.chunks().get(i).context("chunk index out of range")?;
        let payload = file.chunk_data(chunk);
        return Ok(text_payload(payload)?.unwrap_or_else(|| summary(payload)));
    }
    let mut table = summary(bytes);
    let mut only_text = None;
    let mut count = 0;
    for (i, chunk) in file.chunks().iter().enumerate() {
        let payload = file.chunk_data(chunk);
        writeln!(table).unwrap();
        write!(
            table,
            "[{i}] type {:#x} version {} {}",
            chunk.chunk_type,
            chunk.version,
            summary(payload)
        )
        .unwrap();
        if !chunks
            && count < 2
            && let Some(text) = text_payload(payload)?
        {
            count += 1;
            only_text = Some(text);
        }
    }
    Ok(if count == 1 {
        only_text.unwrap()
    } else {
        table
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn formats_json_and_summarises_binary_even_when_valid_utf8() {
        let json = inspect(br#"{ "example": 17 }"#, None, false).unwrap();
        assert_eq!(
            serde_json::from_str::<serde_json::Value>(&json).unwrap()["example"],
            17
        );
        let binary = inspect(&[0; 96], None, false).unwrap();
        assert!(binary.contains("96 bytes"));
        assert!(binary.len() < 200);
    }

    #[test]
    fn addresses_crch_payload_by_table_entry() {
        // Synthetic little-endian CrCh holding one JSON chunk.
        let mut bytes = b"CrCh".to_vec();
        for word in [0x746u32, 1, 16, 7, 1, 2, 32] {
            bytes.extend(word.to_le_bytes());
        }
        bytes.extend(b"{}");
        assert!(
            inspect(&bytes, None, true)
                .unwrap()
                .contains("[0] type 0x7")
        );
        assert_eq!(inspect(&bytes, None, false).unwrap(), "{}");
        assert!(inspect(&bytes, Some(1), false).is_err());
        assert!(inspect(&bytes[..33], None, false).is_err());
    }
}
