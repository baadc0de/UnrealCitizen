//! Eroded sheets, their coarse copies and the nodes used to fit them to the maps.

use std::{
    fs::{self, File},
    io::Read,
    path::Path,
};

pub(crate) const SHEET: usize = 1024;
pub(crate) const NODES: usize = 43;
const SHEET_COUNT: usize = 36;
const TILE_WIDTH: usize = 16;
const TILE_HEIGHT: usize = 32;
/// One extra sample before the tile and two after it hold every cubic window.
const HALO: usize = 3;
type Tile = [[i16; TILE_WIDTH + HALO]; TILE_HEIGHT + HALO];
const SHEETS: [&str; 4] = ["sheets.i16", "sheets_1.i16", "sheets_2.i16", "sheets_3.i16"];
/// Digest of the library produced by the versioned piece maker.
const LIBRARY_DIGEST: &str = "6ada5d605016ce6ecf7c1d010ab5b8de35062ea337b70523273a4877f9ffbb06";

pub struct Pieces {
    sheets: [Vec<Tile>; 4],
    pub(crate) nodes: Vec<i32>,
    pub(crate) landscapes: Vec<u8>,
    digest: [u8; 32],
}

impl Pieces {
    /// The digest is BLAKE3 of the four sheet files from finest to coarsest,
    /// then nodes.i32 and landscape.u8, with no separators. The digest
    /// declared in sheets.json and the file bytes must match the pin.
    pub fn open(folder: &Path) -> Result<Self, String> {
        let manifest = folder.join("sheets.json");
        let bytes = fs::read(&manifest).map_err(|e| format!("{}: {e}", manifest.display()))?;
        let metadata: serde_json::Value =
            serde_json::from_slice(&bytes).map_err(|e| format!("{}: {e}", manifest.display()))?;
        let declared = metadata["digest"]
            .as_str()
            .ok_or("sheets.json: digest must be a hex string")?;
        let declared = blake3::Hash::from_hex(declared)
            .map_err(|error| format!("sheets.json: invalid BLAKE3 digest: {error}"))?;
        check_digest(declared, LIBRARY_DIGEST)?;
        let mut hasher = blake3::Hasher::new();
        let mut sheets = [Vec::new(), Vec::new(), Vec::new(), Vec::new()];
        for (mip, (sheet, name)) in sheets.iter_mut().zip(SHEETS).enumerate() {
            let side = SHEET >> mip;
            let bytes = read_binary(&folder.join(name), SHEET_COUNT * side * side * 2)?;
            hasher.update(&bytes);
            *sheet = tiled_sheets(SHEET_COUNT, side, |index| {
                i16::from_le_bytes([bytes[2 * index], bytes[2 * index + 1]])
            });
        }
        let bytes = read_binary(&folder.join("nodes.i32"), SHEET_COUNT * NODES * NODES * 4)?;
        hasher.update(&bytes);
        let nodes = bytes
            .chunks_exact(4)
            .map(|p| i32::from_le_bytes([p[0], p[1], p[2], p[3]]))
            .collect();
        let landscapes = read_binary(&folder.join("landscape.u8"), SHEET_COUNT)?;
        if landscapes.iter().any(|&v| v >= 8) {
            return Err("landscape.u8: landscape index must be below 8".into());
        }
        hasher.update(&landscapes);
        let digest = hasher.finalize();
        check_digest(digest, LIBRARY_DIGEST)?;
        Ok(Self {
            sheets,
            nodes,
            landscapes,
            digest: *digest.as_bytes(),
        })
    }

    /// Two sheets from integer rules, with the same layout as the full library.
    pub fn sample() -> Self {
        let wave = |x: usize, period: usize| (x % period).abs_diff(period / 2) as i32;
        let mut hasher = blake3::Hasher::new();
        let sheets = std::array::from_fn(|mip| {
            let side = SHEET >> mip;
            let values: Vec<i16> = (0..2 * side * side)
                .map(|k| {
                    let (s, x, y) = (
                        k / (side * side),
                        (k % side) << mip,
                        (k / side % side) << mip,
                    );
                    let height = (wave(x + y + 17 * s, 91) - wave(x + 2 * y, 67)) * (2 + s as i32);
                    hasher.update(&(height as i16).to_le_bytes());
                    height as i16
                })
                .collect();
            tiled_sheets(2, side, |index| values[index])
        });
        let nodes = (0..2 * NODES * NODES)
            .map(|k| {
                let (s, x, y) = (k / (NODES * NODES), k % NODES, k / NODES % NODES);
                let node = 500 * (wave(x + 2 * y, 29 + s) - wave(x + y, 19));
                hasher.update(&node.to_le_bytes());
                node
            })
            .collect();
        let landscapes = vec![2, 7];
        hasher.update(&landscapes);
        Self {
            sheets,
            nodes,
            landscapes,
            digest: *hasher.finalize().as_bytes(),
        }
    }

    pub fn digest(&self) -> [u8; 32] {
        self.digest
    }

    #[inline]
    pub(crate) fn stencil(&self, mip: usize, sheet: usize, x: usize, y: usize) -> [[i16; 4]; 4] {
        let side = SHEET >> mip;
        let tile = &self.sheets[mip][tile_index(side, sheet, x, y)];
        let (x, y) = (x % TILE_WIDTH, y % TILE_HEIGHT);
        std::array::from_fn(|b| tile[y + b][x..][..4].try_into().unwrap())
    }

    #[inline]
    pub(crate) fn full_resolution(&self, sheet: usize, x: usize, y: usize) -> i16 {
        self.sheets[0][tile_index(SHEET, sheet, x, y)][y % TILE_HEIGHT + 1][x % TILE_WIDTH + 1]
    }
}

#[inline]
fn tile_index(side: usize, sheet: usize, x: usize, y: usize) -> usize {
    (sheet * (side / TILE_HEIGHT) + y / TILE_HEIGHT) * (side / TILE_WIDTH) + x / TILE_WIDTH
}

fn tiled_sheets(count: usize, side: usize, sample: impl Fn(usize) -> i16) -> Vec<Tile> {
    let mut values = Vec::with_capacity(count * (side / TILE_HEIGHT) * (side / TILE_WIDTH));
    let clamp = |x: usize| x.saturating_sub(1).min(side - 1);
    for sheet in 0..count {
        for top in (0..side).step_by(TILE_HEIGHT) {
            for left in (0..side).step_by(TILE_WIDTH) {
                values.push(std::array::from_fn(|b| {
                    let row = (sheet * side + clamp(top + b)) * side;
                    std::array::from_fn(|a| sample(row + clamp(left + a)))
                }));
            }
        }
    }
    values
}

fn read_binary(path: &Path, len: usize) -> Result<Vec<u8>, String> {
    let error = |e| format!("{}: {e}", path.display());
    let file = File::open(path).map_err(error)?;
    let size = file.metadata().map_err(error)?.len();
    if size != len as u64 {
        return Err(format!(
            "{}: expected {len} bytes, got {size}",
            path.display()
        ));
    }
    let mut bytes = Vec::with_capacity(len);
    file.take(len as u64 + 1)
        .read_to_end(&mut bytes)
        .map_err(error)?;
    if bytes.len() != len {
        return Err(format!(
            "{}: file size changed while reading",
            path.display()
        ));
    }
    Ok(bytes)
}

fn check_digest(digest: blake3::Hash, expected: &str) -> Result<(), String> {
    let expected = blake3::Hash::from_hex(expected)
        .map_err(|e| format!("sheets.json: invalid BLAKE3 digest: {e}"))?;
    if digest != expected {
        return Err(format!("pieces digest {digest} differs from {expected}"));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    //! File validation and the generated sample library.
    use super::*;

    #[test]
    fn damaged_library_is_refused() {
        let file = Path::new(env!("CARGO_MANIFEST_DIR")).join("Cargo.toml");
        assert!(
            read_binary(&file, 0)
                .unwrap_err()
                .contains("expected 0 bytes")
        );
        let expected = blake3::hash(b"one sheet");
        assert!(check_digest(blake3::hash(b"one shEet"), &expected.to_hex()).is_err());
    }

    #[test]
    fn one_small_sheet() {
        let sample = Pieces::sample();
        assert_eq!(sample.full_resolution(0, 2, 1), 26);
        assert_eq!(
            sample.stencil(0, 0, TILE_WIDTH - 1, TILE_HEIGHT - 1)[2][3],
            sample.full_resolution(0, TILE_WIDTH + 1, TILE_HEIGHT)
        );
        assert_eq!(
            sample.stencil(0, 1, 0, SHEET - 1)[3][0],
            sample.full_resolution(1, 0, SHEET - 1)
        );
        assert_eq!(sample.nodes[NODES + 2], 2_000);
    }
}
