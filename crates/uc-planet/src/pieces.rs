//! Eroded sheets, their coarse copies and the nodes used to fit them to the maps.

use std::{fs, path::Path};

pub(crate) const SHEET: usize = 1024;
pub(crate) const NODES: usize = 43;
const SHEETS: [&str; 4] = ["sheets.i16", "sheets_1.i16", "sheets_2.i16", "sheets_3.i16"];

pub struct Pieces {
    pub(crate) sheets: [Vec<i16>; 4],
    pub(crate) nodes: Vec<i32>,
    pub(crate) landscapes: Vec<u8>,
    digest: [u8; 32],
}

impl Pieces {
    /// The digest is BLAKE3 of the four sheet files from finest to coarsest,
    /// then nodes.i32 and landscape.u8, with no separators.
    pub fn open(folder: &Path) -> Result<Self, String> {
        let read = |name: &str, len: usize| {
            let path = folder.join(name);
            let bytes = fs::read(&path).map_err(|e| format!("{}: {e}", path.display()))?;
            if bytes.len() != len {
                return Err(format!("{}: expected {len} bytes, got {}", path.display(), bytes.len()));
            }
            Ok(bytes)
        };
        let count = 36;
        let mut hasher = blake3::Hasher::new();
        let mut sheets = [Vec::new(), Vec::new(), Vec::new(), Vec::new()];
        for (mip, (sheet, name)) in sheets.iter_mut().zip(SHEETS).enumerate() {
            let side = SHEET >> mip;
            let bytes = read(name, count * side * side * 2)?;
            hasher.update(&bytes);
            sheet.extend(bytes.chunks_exact(2).map(|p| i16::from_le_bytes([p[0], p[1]])));
        }
        let bytes = read("nodes.i32", count * NODES * NODES * 4)?;
        hasher.update(&bytes);
        let nodes = bytes.chunks_exact(4).map(|p| i32::from_le_bytes([p[0], p[1], p[2], p[3]])).collect();
        let landscapes = read("landscape.u8", count)?;
        if landscapes.iter().any(|&v| v >= 8) {
            return Err("landscape.u8: landscape index must be below 8".into());
        }
        hasher.update(&landscapes);
        Ok(Self { sheets, nodes, landscapes, digest: *hasher.finalize().as_bytes() })
    }

    /// Two sheets from integer rules, with the same layout as the full library.
    pub fn sample() -> Self {
        let wave = |x: usize, period: usize| (x % period).abs_diff(period / 2) as i32;
        let mut hasher = blake3::Hasher::new();
        let sheets = std::array::from_fn(|mip| {
            let side = SHEET >> mip;
            (0..2 * side * side).map(|k| {
                let (s, x, y) = (k / (side * side), (k % side) << mip, (k / side % side) << mip);
                let height = (wave(x + y + 17 * s, 91) - wave(x + 2 * y, 67)) * (2 + s as i32);
                hasher.update(&(height as i16).to_le_bytes());
                height as i16
            }).collect()
        });
        let nodes = (0..2 * NODES * NODES).map(|k| {
            let (s, x, y) = (k / (NODES * NODES), k % NODES, k / NODES % NODES);
            let node = 500 * (wave(x + 2 * y, 29 + s) - wave(x + y, 19));
            hasher.update(&node.to_le_bytes());
            node
        }).collect();
        let landscapes = vec![2, 7];
        hasher.update(&landscapes);
        Self { sheets, nodes, landscapes, digest: *hasher.finalize().as_bytes() }
    }

    pub fn digest(&self) -> [u8; 32] {
        self.digest
    }
}
