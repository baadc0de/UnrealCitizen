//! On-disk cache for a body's ground maps and its six orbit maps (`WP-W9` §5.1).
//!
//! Layout (all integers little-endian, no unsafe casts):
//! - Fixed 160-byte header: magic (`UCPMAP\0\x01`), format/generator/paint versions, reserved,
//!   seed, body parameters (`radius_m`, `sea_mm`, `relief_q16`, `id`), `k`, `orbit_level`, pad,
//!   star incidence bits (`Painter::sun_bits`), 32-byte `pieces_digest`, four 64-bit element
//!   counts (`map_texels`, `rain_len`, `choice_len`, `orbit_texels`), and a 32-byte keyed BLAKE3
//!   checksum over `header[0..128]` followed by the entire payload.
//! - Payload: `map` (`8 B` per texel), `tilt` (`1 B` per texel), `rain` (`1 B` per tile),
//!   `land` (rock, sediment and coast distance, `3 B` per rain tile),
//!   `choice` (`4 B` per cell), and six orbit faces (`19 B` per texel, face 0..6 row-major).
//!
//! Every header field and the exact file size are checked before any payload memory is allocated.
//! Writes stream to a unique sibling `.tmp` file and atomically rename into place.
use std::{
    fmt,
    fs::{self, File, OpenOptions},
    io::{self, ErrorKind, Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
    sync::{
        Arc,
        atomic::{AtomicU64, Ordering},
    },
};

use crate::{
    BakeError, Body, GENERATOR_VERSION, Pieces, Planet, Progress,
    climate::RAIN_TILE,
    r#gen::v1::{CachedGround, NONE, PIECE_SPACING, STARTS, TEXEL_SHIFT, Texel},
    paint::{PAINT_VERSION, PaintMap, PaintTexel, Painter, SurfaceRecord},
    progress::check,
};

const MAGIC_PREFIX: &[u8; 7] = b"UCPMAP\0";
const MAGIC_VERSION_BYTE: u8 = 1;
const MAGIC: [u8; 8] = *b"UCPMAP\0\x01";
const HASH_CONTEXT: &str = "UnrealCitizen planet cache v1";
const ORBIT_KEY_CONTEXT: &str = "UnrealCitizen planet orbit key v1";
/// Current container format version stored in the cache header.
pub const FORMAT_VERSION: u32 = 2;
/// Size in bytes of the fixed little-endian cache header.
pub const HEADER_SIZE: usize = 160;
const CHECKSUM_OFFSET: usize = 128;
const TEXEL_BYTES: u64 = 8;
const CHOICE_BYTES: u64 = 4;
const ORBIT_TEXEL_BYTES: u64 = 19;
const STREAM_CHUNK_BYTES: usize = 2 * 1024 * 1024;

static TEMP_SEQ: AtomicU64 = AtomicU64::new(0);

/// Why a cache file could not be loaded (or a write failed).
#[derive(Clone, Debug, Eq, PartialEq)]
pub enum CacheRefusal {
    /// No cache file exists yet for this body.
    Missing,
    /// The observer cancelled before the load or save completed.
    Cancelled,
    /// The file is shorter than the header or expected payload size.
    Short(String),
    /// The path is not a regular planet cache file (wrong magic or file type).
    Foreign(String),
    /// The file carries an older or unsupported format, generator, or paint version.
    Version(String),
    /// The header key (seed, body, radius, level, sun latitude, or pieces) does not match.
    KeyMismatch(String),
    /// Header invariants, payload bounds, length, or BLAKE3 checksum failed.
    Corrupt(String),
    /// Operating-system I/O error while reading or writing.
    Io(String),
}

impl fmt::Display for CacheRefusal {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Missing => f.write_str("cache file absent"),
            Self::Cancelled => f.write_str("cancelled"),
            Self::Short(msg)
            | Self::Foreign(msg)
            | Self::Version(msg)
            | Self::KeyMismatch(msg)
            | Self::Corrupt(msg)
            | Self::Io(msg) => f.write_str(msg),
        }
    }
}

impl std::error::Error for CacheRefusal {}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
struct Counts {
    map_texels: usize,
    rain_len: usize,
    choice_len: usize,
    orbit_side: usize,
    orbit_face_texels: usize,
    orbit_texels: usize,
    file_bytes: u64,
}

fn expected_counts(k: u8, orbit_level: u8) -> Option<Counts> {
    if !(TEXEL_SHIFT + 2..=23).contains(&k) || orbit_level > 11 || orbit_level + 2 > k {
        return None;
    }
    let texels = 1u64.checked_shl(u32::from(k - TEXEL_SHIFT))?;
    let stride = texels.checked_add(3)?;
    let map_texels = stride.checked_mul(stride)?.checked_mul(6)?;
    let rain_side = texels / RAIN_TILE as u64;
    let rain_len = rain_side.checked_mul(rain_side)?.checked_mul(6)?;
    let choice_side = texels / PIECE_SPACING as u64;
    let choice_len = choice_side.checked_mul(choice_side)?.checked_mul(6)?;
    let orbit_side = 1u64.checked_shl(u32::from(orbit_level))?;
    let orbit_face_texels = orbit_side.checked_mul(orbit_side)?;
    let orbit_texels = orbit_face_texels.checked_mul(6)?;

    let payload = map_texels
        .checked_mul(TEXEL_BYTES)?
        .checked_add(map_texels)? // tilt
        .checked_add(rain_len.checked_mul(4)?)? // rain and the three land fields
        .checked_add(choice_len.checked_mul(CHOICE_BYTES)?)?
        .checked_add(orbit_texels.checked_mul(ORBIT_TEXEL_BYTES)?)?;
    let file_bytes = (HEADER_SIZE as u64).checked_add(payload)?;

    Some(Counts {
        map_texels: usize::try_from(map_texels).ok()?,
        rain_len: usize::try_from(rain_len).ok()?,
        choice_len: usize::try_from(choice_len).ok()?,
        orbit_side: usize::try_from(orbit_side).ok()?,
        orbit_face_texels: usize::try_from(orbit_face_texels).ok()?,
        orbit_texels: usize::try_from(orbit_texels).ok()?,
        file_bytes,
    })
}

/// Exact expected byte length of a cache file for lattice level `k` and `orbit_level`.
pub fn expected_file_size(k: u8, orbit_level: u8) -> Option<u64> {
    expected_counts(k, orbit_level).map(|c| c.file_bytes)
}

/// Canonical cache file path for `body_id` under `folder`.
pub fn file_path(folder: &Path, body_id: u8) -> PathBuf {
    folder.join(format!("body-{body_id:02x}.ucpmap"))
}

/// BLAKE3 identity digest over everything a body's painted orbit maps depend on: the bake cache key
/// (generator version, paint version, seed, body parameters, painter sun latitude in Q22 radians, piece library
/// digest) and the shared colour palette digest. Independent of the exported map level so 1,024² and 2,048² maps
/// of the same body carry one key.
pub fn orbit_key_for(
    generator_version: u32,
    paint_version: u32,
    seed: u64,
    body: Body,
    sun_lat_q22: i32,
    pieces_digest: [u8; 32],
    palette_digest: [u8; 32],
) -> [u8; 32] {
    let mut hasher = blake3::Hasher::new_derive_key(ORBIT_KEY_CONTEXT);
    hasher.update(&generator_version.to_le_bytes());
    hasher.update(&paint_version.to_le_bytes());
    hasher.update(&seed.to_le_bytes());
    hasher.update(&[body.id]);
    hasher.update(&body.radius_m.to_le_bytes());
    hasher.update(&body.sea_mm.to_le_bytes());
    hasher.update(&body.relief_q16.to_le_bytes());
    hasher.update(&sun_lat_q22.to_le_bytes());
    hasher.update(&pieces_digest);
    hasher.update(&palette_digest);
    *hasher.finalize().as_bytes()
}

/// BLAKE3 identity digest of `planet`'s painted orbit maps under `painter`.
pub fn orbit_key(planet: &Planet, painter: &Painter) -> [u8; 32] {
    orbit_key_for(
        GENERATOR_VERSION,
        PAINT_VERSION,
        planet.seed(),
        planet.body(),
        painter.sun_lat_q22(),
        planet.pieces().digest(),
        crate::paint::palette_digest(),
    )
}

/// Lowercase 64-character hex form of [`orbit_key`], written to `key.txt` by `ground_maps`.
pub fn orbit_key_hex(planet: &Planet, painter: &Painter) -> String {
    let mut out = String::with_capacity(64);
    for byte in orbit_key(planet, painter) {
        use std::fmt::Write as _;
        let _ = write!(&mut out, "{byte:02x}");
    }
    out
}

struct Header {
    generator_version: u32,
    paint_version: u32,
    seed: u64,
    body: Body,
    k: u8,
    orbit_level: u8,
    sun_bits: [u64; 2],
    pieces_digest: [u8; 32],
    counts: Counts,
}

impl Header {
    fn encode_prefix(&self) -> [u8; CHECKSUM_OFFSET] {
        let mut out = [0u8; CHECKSUM_OFFSET];
        out[0..8].copy_from_slice(&MAGIC);
        out[8..12].copy_from_slice(&FORMAT_VERSION.to_le_bytes());
        out[12..16].copy_from_slice(&self.generator_version.to_le_bytes());
        out[16..20].copy_from_slice(&self.paint_version.to_le_bytes());
        // 20..24: reserved = 0
        out[24..32].copy_from_slice(&self.seed.to_le_bytes());
        out[32..36].copy_from_slice(&self.body.radius_m.to_le_bytes());
        out[36..40].copy_from_slice(&self.body.sea_mm.to_le_bytes());
        out[40..44].copy_from_slice(&self.body.relief_q16.to_le_bytes());
        out[44] = self.body.id;
        out[45] = self.k;
        out[46] = self.orbit_level;
        // 47: pad = 0
        out[48..56].copy_from_slice(&self.sun_bits[0].to_le_bytes());
        out[56..64].copy_from_slice(&self.sun_bits[1].to_le_bytes());
        out[64..96].copy_from_slice(&self.pieces_digest);
        out[96..104].copy_from_slice(&(self.counts.map_texels as u64).to_le_bytes());
        out[104..112].copy_from_slice(&(self.counts.rain_len as u64).to_le_bytes());
        out[112..120].copy_from_slice(&(self.counts.choice_len as u64).to_le_bytes());
        out[120..128].copy_from_slice(&(self.counts.orbit_texels as u64).to_le_bytes());
        out
    }

    fn verify_bytes(
        &self,
        raw: &[u8; HEADER_SIZE],
        file_len: u64,
    ) -> Result<[u8; 32], CacheRefusal> {
        if &raw[0..7] != MAGIC_PREFIX {
            return Err(CacheRefusal::Foreign(
                "not a planet cache file (bad magic)".into(),
            ));
        }
        if raw[7] != MAGIC_VERSION_BYTE {
            return Err(CacheRefusal::Version(format!(
                "unsupported cache container version {} (expected {MAGIC_VERSION_BYTE})",
                raw[7]
            )));
        }
        let u32_at = |o: usize| u32::from_le_bytes(raw[o..o + 4].try_into().unwrap());
        let i32_at = |o: usize| i32::from_le_bytes(raw[o..o + 4].try_into().unwrap());
        let u64_at = |o: usize| u64::from_le_bytes(raw[o..o + 8].try_into().unwrap());

        let format_version = u32_at(8);
        if format_version != FORMAT_VERSION {
            return Err(CacheRefusal::Version(format!(
                "cache format version {format_version} differs from {FORMAT_VERSION}"
            )));
        }
        let generator_version = u32_at(12);
        if generator_version != self.generator_version {
            return Err(CacheRefusal::Version(format!(
                "generator version {generator_version} differs from {}",
                self.generator_version
            )));
        }
        let paint_version = u32_at(16);
        if paint_version != self.paint_version {
            return Err(CacheRefusal::Version(format!(
                "paint version {paint_version} differs from {}",
                self.paint_version
            )));
        }
        if u32_at(20) != 0 || raw[47] != 0 {
            return Err(CacheRefusal::Corrupt(
                "nonzero reserved header bytes".into(),
            ));
        }
        let seed = u64_at(24);
        if seed != self.seed {
            return Err(CacheRefusal::KeyMismatch(format!(
                "seed {seed:#018x} differs from {:#018x}",
                self.seed
            )));
        }
        let file_body = Body {
            id: raw[44],
            radius_m: u32_at(32),
            sea_mm: i32_at(36),
            relief_q16: u32_at(40),
        };
        if file_body != self.body {
            return Err(CacheRefusal::KeyMismatch(format!(
                "body {file_body:?} differs from {:?}",
                self.body
            )));
        }
        if raw[45] != self.k {
            return Err(CacheRefusal::KeyMismatch(format!(
                "lattice level {} differs from {}",
                raw[45], self.k
            )));
        }
        if raw[46] != self.orbit_level {
            return Err(CacheRefusal::KeyMismatch(format!(
                "orbit map level {} differs from {}",
                raw[46], self.orbit_level
            )));
        }
        let sun_bits = [u64_at(48), u64_at(56)];
        if sun_bits != self.sun_bits {
            return Err(CacheRefusal::KeyMismatch("sun latitude differs".into()));
        }
        if raw[64..96] != self.pieces_digest {
            return Err(CacheRefusal::KeyMismatch(
                "piece library digest differs".into(),
            ));
        }
        if u64_at(96) != self.counts.map_texels as u64
            || u64_at(104) != self.counts.rain_len as u64
            || u64_at(112) != self.counts.choice_len as u64
            || u64_at(120) != self.counts.orbit_texels as u64
        {
            return Err(CacheRefusal::Corrupt(
                "header section lengths do not match body".into(),
            ));
        }
        if file_len < self.counts.file_bytes {
            return Err(CacheRefusal::Short(format!(
                "truncated cache file ({file_len} bytes, expected {})",
                self.counts.file_bytes
            )));
        }
        if file_len > self.counts.file_bytes {
            return Err(CacheRefusal::Corrupt(format!(
                "oversized cache file ({file_len} bytes, expected {})",
                self.counts.file_bytes
            )));
        }
        Ok(raw[CHECKSUM_OFFSET..HEADER_SIZE].try_into().unwrap())
    }
}

struct TempGuard(Option<PathBuf>);

impl TempGuard {
    fn disarm(&mut self) {
        self.0 = None;
    }
}

impl Drop for TempGuard {
    fn drop(&mut self) {
        if let Some(path) = self.0.take() {
            let _ = fs::remove_file(path);
        }
    }
}

fn check_cancel(progress: &dyn Progress) -> Result<(), CacheRefusal> {
    check(progress).map_err(|_| CacheRefusal::Cancelled)
}

fn read_chunk(
    file: &mut File,
    buf: &mut [u8],
    hasher: &mut blake3::Hasher,
    progress: &dyn Progress,
) -> Result<(), CacheRefusal> {
    check_cancel(progress)?;
    if let Err(err) = file.read_exact(buf) {
        return Err(if err.kind() == ErrorKind::UnexpectedEof {
            CacheRefusal::Short("unexpected end of file while reading cache".into())
        } else {
            CacheRefusal::Io(format!("cache read error: {err}"))
        });
    }
    hasher.update(buf);
    Ok(())
}

fn write_chunk(
    file: &mut File,
    buf: &[u8],
    hasher: &mut blake3::Hasher,
    progress: &dyn Progress,
) -> Result<(), CacheRefusal> {
    check_cancel(progress)?;
    hasher.update(buf);
    file.write_all(buf)
        .map_err(|err| CacheRefusal::Io(format!("cache write error: {err}")))
}

fn read_raw_bytes(
    file: &mut File,
    len: usize,
    hasher: &mut blake3::Hasher,
    progress: &dyn Progress,
) -> Result<Vec<u8>, CacheRefusal> {
    let mut out = vec![0u8; len];
    for chunk in out.chunks_mut(STREAM_CHUNK_BYTES) {
        read_chunk(file, chunk, hasher, progress)?;
    }
    Ok(out)
}

/// Load a verified body and its six orbit maps from `folder`.
///
/// Never panics and never trusts unverified lengths or content: a missing, short, foreign,
/// older, key-mismatched, or damaged file returns a [`CacheRefusal`] naming the cause.
#[allow(clippy::too_many_arguments)]
pub fn load(
    folder: &Path,
    seed: u64,
    body: Body,
    pieces: Arc<Pieces>,
    orbit_level: u8,
    painter: &Painter,
    threads: usize,
    progress: &dyn Progress,
) -> Result<(Planet, [PaintMap; 6]), CacheRefusal> {
    check_cancel(progress)?;
    if threads == 0 {
        return Err(CacheRefusal::Corrupt("thread count must be nonzero".into()));
    }
    let k = Planet::lattice_level(body.radius_m);
    let counts = expected_counts(k, orbit_level)
        .ok_or_else(|| CacheRefusal::KeyMismatch("invalid lattice or orbit level".into()))?;
    let expected = Header {
        generator_version: GENERATOR_VERSION,
        paint_version: PAINT_VERSION,
        seed,
        body,
        k,
        orbit_level,
        sun_bits: painter.sun_bits(),
        pieces_digest: pieces.digest(),
        counts,
    };

    let path = file_path(folder, body.id);
    let mut file = match File::open(&path) {
        Ok(file) => file,
        Err(err) if err.kind() == ErrorKind::NotFound => return Err(CacheRefusal::Missing),
        Err(err) => return Err(CacheRefusal::Io(format!("open {}: {err}", path.display()))),
    };
    let meta = file
        .metadata()
        .map_err(|err| CacheRefusal::Io(format!("stat {}: {err}", path.display())))?;
    if !meta.is_file() {
        return Err(CacheRefusal::Foreign(
            "cache path is not a regular file".into(),
        ));
    }
    let file_len = meta.len();
    if file_len < HEADER_SIZE as u64 {
        return Err(CacheRefusal::Short(format!(
            "cache file shorter than {HEADER_SIZE}-byte header ({file_len} bytes)"
        )));
    }
    let mut raw_header = [0u8; HEADER_SIZE];
    file.read_exact(&mut raw_header).map_err(|err| {
        if err.kind() == ErrorKind::UnexpectedEof {
            CacheRefusal::Short("truncated cache header".into())
        } else {
            CacheRefusal::Io(format!("read header: {err}"))
        }
    })?;
    // Check magic, versions, key, every section length, and total file size before allocating payload buffers.
    let expected_checksum = expected.verify_bytes(&raw_header, file_len)?;

    let mut hasher = blake3::Hasher::new_derive_key(HASH_CONTEXT);
    hasher.update(&raw_header[..CHECKSUM_OFFSET]);

    let mut buf = vec![0u8; STREAM_CHUNK_BYTES];

    // 1. Ground map texels (8 bytes each).
    let mut map = Vec::with_capacity(counts.map_texels);
    let mut remaining = counts.map_texels;
    let texel_chunk = STREAM_CHUNK_BYTES / TEXEL_BYTES as usize;
    while remaining > 0 {
        let take = remaining.min(texel_chunk);
        let bytes = &mut buf[..take * TEXEL_BYTES as usize];
        read_chunk(&mut file, bytes, &mut hasher, progress)?;
        for entry in bytes.as_chunks::<{ TEXEL_BYTES as usize }>().0 {
            let h = i32::from_le_bytes([entry[0], entry[1], entry[2], entry[3]]);
            if entry[7] & 0x80 != 0 {
                return Err(CacheRefusal::Corrupt("invalid texel link bits".into()));
            }
            if entry[7] & crate::r#gen::v1::LAKE != 0 {
                let depth = i32::from(u16::from_le_bytes([entry[4], entry[5]]));
                if h <= 0 || depth == 0 || h.checked_add(depth).is_none() {
                    return Err(CacheRefusal::Corrupt("invalid lakebed depth".into()));
                }
            }
            map.push(Texel {
                h,
                over: entry[4],
                amp: entry[5],
                water: entry[6],
                link: entry[7],
            });
        }
        remaining -= take;
    }

    // 2. River tilt classes and 3. The four coarse fields.
    let tilt = read_raw_bytes(&mut file, counts.map_texels, &mut hasher, progress)?;
    let rain = read_raw_bytes(&mut file, counts.rain_len, &mut hasher, progress)?;
    let land = read_raw_bytes(&mut file, counts.rain_len * 3, &mut hasher, progress)?;

    // 4. Piece choices (4 bytes per cell), validated against the opened piece library.
    let sheet_count = pieces.landscapes.len();
    let mut choice = Vec::with_capacity(counts.choice_len);
    let mut remaining = counts.choice_len;
    let choice_chunk = STREAM_CHUNK_BYTES / CHOICE_BYTES as usize;
    while remaining > 0 {
        let take = remaining.min(choice_chunk);
        let bytes = &mut buf[..take * CHOICE_BYTES as usize];
        read_chunk(&mut file, bytes, &mut hasher, progress)?;
        for &entry in bytes.as_chunks::<{ CHOICE_BYTES as usize }>().0 {
            let value = u32::from_le_bytes(entry);
            if value != NONE {
                let sheet = (value >> 16) as usize;
                let sy = ((value >> 10) & 63) as usize;
                let sx = ((value >> 4) & 63) as usize;
                if sheet >= sheet_count || sy >= STARTS || sx >= STARTS || (value & 8) != 0 {
                    return Err(CacheRefusal::Corrupt(
                        "piece choice out of library bounds".into(),
                    ));
                }
            }
            choice.push(value);
        }
        remaining -= take;
    }

    // 5. Six orbit maps (19 bytes per texel).
    let orbit_chunk = STREAM_CHUNK_BYTES / ORBIT_TEXEL_BYTES as usize;
    let mut orbit_vec = Vec::with_capacity(6);
    for _face in 0..6 {
        let mut texels = Vec::with_capacity(counts.orbit_face_texels);
        let mut remaining = counts.orbit_face_texels;
        while remaining > 0 {
            let take = remaining.min(orbit_chunk);
            let bytes = &mut buf[..take * ORBIT_TEXEL_BYTES as usize];
            read_chunk(&mut file, bytes, &mut hasher, progress)?;
            for entry in bytes.as_chunks::<{ ORBIT_TEXEL_BYTES as usize }>().0 {
                let layers = [entry[0], entry[1], entry[2], entry[3]];
                if u16::from(layers[0])
                    + u16::from(layers[1])
                    + u16::from(layers[2])
                    + u16::from(layers[3])
                    != 255
                {
                    return Err(CacheRefusal::Corrupt(
                        "orbit texel layers do not sum to 255".into(),
                    ));
                }
                texels.push(PaintTexel {
                    record: SurfaceRecord {
                        layers,
                        cover: entry[4],
                        litter: entry[5],
                        moisture: entry[6],
                        warmth: entry[7],
                    },
                    normal_q15: [
                        i16::from_le_bytes([entry[8], entry[9]]),
                        i16::from_le_bytes([entry[10], entry[11]]),
                        i16::from_le_bytes([entry[12], entry[13]]),
                    ],
                    height_mm: i32::from_le_bytes([entry[14], entry[15], entry[16], entry[17]]),
                    rock_tint: entry[18] as i8,
                });
            }
            remaining -= take;
        }
        orbit_vec.push(PaintMap {
            side: counts.orbit_side,
            texels,
        });
    }

    // Refuse a file that grew while we read it.
    let mut extra = [0u8; 1];
    match file.read(&mut extra) {
        Ok(0) => {}
        Ok(_) => {
            return Err(CacheRefusal::Corrupt(
                "trailing bytes after cache payload".into(),
            ));
        }
        Err(err) => return Err(CacheRefusal::Io(format!("cache read error: {err}"))),
    }

    let actual_checksum = hasher.finalize();
    if actual_checksum.as_bytes() != &expected_checksum {
        return Err(CacheRefusal::Corrupt("cache checksum mismatch".into()));
    }

    if land.iter().step_by(3).any(|&rock| rock > 2) {
        return Err(CacheRefusal::Corrupt(
            "invalid rock kind in land map".into(),
        ));
    }

    let orbit: [PaintMap; 6] = orbit_vec.try_into().ok().expect("six orbit faces");
    let cached = CachedGround {
        map,
        tilt,
        rain,
        land,
        choice,
    };
    let planet =
        Planet::from_cached(seed, body, k, pieces, cached, threads, progress).map_err(|err| {
            match err {
                BakeError::Cancelled => CacheRefusal::Cancelled,
                BakeError::Invalid(msg) => CacheRefusal::Corrupt(msg),
            }
        })?;
    Ok((planet, orbit))
}

/// Write a body's ground maps and six orbit maps to a temporary file in `folder` and rename it into place.
pub fn save(
    folder: &Path,
    planet: &Planet,
    orbit: &[&PaintMap; 6],
    orbit_level: u8,
    painter: &Painter,
    progress: &dyn Progress,
) -> Result<(), CacheRefusal> {
    check_cancel(progress)?;
    let counts = expected_counts(planet.k(), orbit_level)
        .ok_or_else(|| CacheRefusal::Corrupt("invalid lattice or orbit level".into()))?;
    let (map, tilt, rain, choice) = planet.ground().cached_arrays();
    let land = planet.ground().land_map();
    if map.len() != counts.map_texels
        || tilt.len() != counts.map_texels
        || rain.len() != counts.rain_len
        || land.len() != counts.rain_len * 3
        || choice.len() != counts.choice_len
        || orbit.iter().any(|face| {
            face.side != counts.orbit_side || face.texels.len() != counts.orbit_face_texels
        })
    {
        return Err(CacheRefusal::Corrupt(
            "in-memory map sizes do not match body dimensions".into(),
        ));
    }

    fs::create_dir_all(folder)
        .map_err(|err| CacheRefusal::Io(format!("create {}: {err}", folder.display())))?;

    let final_path = file_path(folder, planet.body().id);
    let (tmp_path, mut file) = create_temp_file(folder, planet.body().id)?;
    let mut guard = TempGuard(Some(tmp_path.clone()));

    let header = Header {
        generator_version: GENERATOR_VERSION,
        paint_version: PAINT_VERSION,
        seed: planet.seed(),
        body: planet.body(),
        k: planet.k(),
        orbit_level,
        sun_bits: painter.sun_bits(),
        pieces_digest: planet.pieces().digest(),
        counts,
    };
    let prefix = header.encode_prefix();
    let mut raw_header = [0u8; HEADER_SIZE];
    raw_header[..CHECKSUM_OFFSET].copy_from_slice(&prefix);
    file.write_all(&raw_header)
        .map_err(|err| CacheRefusal::Io(format!("write header: {err}")))?;

    let mut hasher = blake3::Hasher::new_derive_key(HASH_CONTEXT);
    hasher.update(&prefix);

    let mut buf = Vec::with_capacity(STREAM_CHUNK_BYTES);

    // 1. Ground map texels.
    let texel_chunk = STREAM_CHUNK_BYTES / TEXEL_BYTES as usize;
    for chunk in map.chunks(texel_chunk) {
        buf.clear();
        for texel in chunk {
            buf.extend_from_slice(&texel.h.to_le_bytes());
            buf.extend_from_slice(&[texel.over, texel.amp, texel.water, texel.link]);
        }
        write_chunk(&mut file, &buf, &mut hasher, progress)?;
    }

    // 2. Tilt and 3. The four coarse fields.
    for chunk in tilt.chunks(STREAM_CHUNK_BYTES) {
        write_chunk(&mut file, chunk, &mut hasher, progress)?;
    }
    for chunk in rain.chunks(STREAM_CHUNK_BYTES) {
        write_chunk(&mut file, chunk, &mut hasher, progress)?;
    }

    for chunk in land.chunks(STREAM_CHUNK_BYTES) {
        write_chunk(&mut file, chunk, &mut hasher, progress)?;
    }

    // 4. Piece choices.
    let choice_chunk = STREAM_CHUNK_BYTES / CHOICE_BYTES as usize;
    for chunk in choice.chunks(choice_chunk) {
        buf.clear();
        for &value in chunk {
            buf.extend_from_slice(&value.to_le_bytes());
        }
        write_chunk(&mut file, &buf, &mut hasher, progress)?;
    }

    // 5. Six orbit maps.
    let orbit_chunk = STREAM_CHUNK_BYTES / ORBIT_TEXEL_BYTES as usize;
    for face in orbit {
        for chunk in face.texels.chunks(orbit_chunk) {
            buf.clear();
            for texel in chunk {
                buf.extend_from_slice(&texel.record.bytes());
                for axis in texel.normal_q15 {
                    buf.extend_from_slice(&axis.to_le_bytes());
                }
                buf.extend_from_slice(&texel.height_mm.to_le_bytes());
                buf.push(texel.rock_tint as u8);
            }
            write_chunk(&mut file, &buf, &mut hasher, progress)?;
        }
    }

    let checksum = hasher.finalize();
    file.seek(SeekFrom::Start(CHECKSUM_OFFSET as u64))
        .map_err(|err| CacheRefusal::Io(format!("seek header checksum: {err}")))?;
    file.write_all(checksum.as_bytes())
        .map_err(|err| CacheRefusal::Io(format!("write checksum: {err}")))?;
    file.flush()
        .map_err(|err| CacheRefusal::Io(format!("flush cache: {err}")))?;
    // Close before renaming so Windows allows replacing an existing cache file.
    drop(file);

    check_cancel(progress)?;
    fs::rename(&tmp_path, &final_path).map_err(|err| {
        CacheRefusal::Io(format!(
            "rename {} to {}: {err}",
            tmp_path.display(),
            final_path.display()
        ))
    })?;
    guard.disarm();
    Ok(())
}

fn create_temp_file(folder: &Path, body_id: u8) -> Result<(PathBuf, File), CacheRefusal> {
    let pid = std::process::id();
    for _ in 0..64 {
        let seq = TEMP_SEQ.fetch_add(1, Ordering::Relaxed);
        let path = folder.join(format!("body-{body_id:02x}.{pid}.{seq}.tmp"));
        match OpenOptions::new().write(true).create_new(true).open(&path) {
            Ok(file) => return Ok((path, file)),
            Err(err) if err.kind() == ErrorKind::AlreadyExists => continue,
            Err(err) => {
                return Err(CacheRefusal::Io(format!(
                    "create temp file {}: {err}",
                    path.display()
                )));
            }
        }
    }
    Err(CacheRefusal::Io(
        io::Error::new(
            ErrorKind::AlreadyExists,
            "could not allocate unique temp cache file",
        )
        .to_string(),
    ))
}
