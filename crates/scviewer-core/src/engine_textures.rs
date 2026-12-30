//! Engine textures the game's shaders bind by default but no material authors (WP-U2b). The paths are the
//! `shader_textures` of the extracted render fixture (`plugins/SCBridge/Resources/StarEngineRender.json`, re-checked
//! against the installed game by `scripts/verify_star_engine_render.py`); [`add_to_package`] copies each one from
//! Data.p4k into a decomposed package that has a material of the shader family sampling it, under its P4k path.
//! The viewer's material builder reads the same fixture for the path.
use anyhow::{Context, Result};
use starbreaker_3d::{DecomposedExport, ExportedFile, ExportedFileKind};
use starbreaker_dds::{DdsFile, ReadSibling};
use starbreaker_p4k::MappedP4k;

const FIXTURE: &str = include_str!("../../../plugins/SCBridge/Resources/StarEngineRender.json");
/// (fixture name, package-relative path with forward slashes) of every fixture texture.
pub(crate) fn fixture_textures() -> Result<Vec<(String, String)>> {
    let fixture: serde_json::Value = serde_json::from_str(FIXTURE).context("render fixture is not JSON")?;
    let section = fixture["shader_textures"].as_object().context("render fixture has no shader_textures")?;
    section
        .iter()
        .map(|(name, entry)| {
            let path = entry["value"].as_str().with_context(|| format!("shader_textures.{name} has no value"))?;
            Ok((name.clone(), path.replace('\\', "/")))
        })
        .collect()
}

/// Whether any material sidecar of the package has a submaterial of `family`.
pub(crate) fn package_uses_family(package: &DecomposedExport, family: &str) -> bool {
    package.files.iter().filter(|f| f.kind == ExportedFileKind::MaterialSidecar).any(|f| {
        serde_json::from_slice::<serde_json::Value>(&f.bytes)
            .ok()
            .and_then(|v| v["submaterials"].as_array().cloned())
            .is_some_and(|subs| subs.iter().any(|s| s["shader_family"].as_str() == Some(family)))
    })
}

struct Siblings<'a> {
    p4k: &'a MappedP4k,
    base: String,
}
impl ReadSibling for Siblings<'_> {
    fn read_sibling(&self, suffix: &str) -> Option<Vec<u8>> {
        let path = format!("{}{suffix}", self.base);
        self.p4k.entry_case_insensitive(&path).and_then(|e| self.p4k.read(e).ok())
    }
}

/// Package DDS bytes of a P4k texture (split mips merged), from `mip` down.
pub(crate) fn read_package_dds(p4k: &MappedP4k, path: &str, mip: u32) -> Result<Vec<u8>> {
    let p4k_path = path.replace('/', "\\");
    let entry = p4k.entry_case_insensitive(&p4k_path).with_context(|| format!("{path} is not in Data.p4k"))?;
    let bytes = p4k.read(entry).with_context(|| format!("reading {path}"))?;
    let dds = DdsFile::from_split(&bytes, &Siblings { p4k, base: p4k_path }).with_context(|| format!("{path} is not a DDS"))?;
    starbreaker_dds::package::write_package_dds(&dds, mip, false).with_context(|| format!("{path}: unsupported DDS layout"))
}

impl crate::Session {
    /// An archive texture (`Data/Textures/….dds`, either slash style, any case) as package DDS bytes: its split mips
    /// (`.dds.1` …) merged, from `mip` down, in the layout of an exported package's textures (what `sc_dds_prepare`
    /// reads). Hosts that build assets from effect textures (WP-K4c) read them this way.
    pub fn p4k_read_dds(&self, path: &str, mip: u32) -> Result<Vec<u8>> {
        anyhow::ensure!(!path.trim().is_empty(), "empty archive path");
        read_package_dds(&self.loaded()?.p4k, path.trim().trim_start_matches(['/', '\\']), mip)
    }
}

/// Store the hue volume as a strip of XY slices in a linear BGRA8 package texture.
/// The material interpolates between slices, so the existing 2D save and cook path can keep it lossless.
fn hue_atlas_dds(bytes: &[u8]) -> Option<Vec<u8>> {
    let mut dds = DdsFile::headers_only(bytes).ok()?;
    let h = &mut dds.header;
    let pf = h.pixel_format;
    if dds.dxt10_header.is_some()
        || (h.width, h.height, h.depth, h.mipmap_count) != (8, 8, 16, 1)
        || h.cubemap_flags != 0x200000
        || (pf.four_cc, pf.rgb_bit_count, pf.r_bit_mask, pf.g_bit_mask, pf.b_bit_mask, pf.a_bit_mask)
            != ([0; 4], 24, 0xff0000, 0xff00, 0xff, 0)
    {
        return None;
    }
    let bgr = bytes.get(4 + size_of_val(h)..)?;
    let pixels = (h.width * h.height * h.depth) as usize;
    if bgr.len() != pixels * 3 {
        return None;
    }
    let mut bgra = Vec::with_capacity(pixels * 4);
    for pixel in bgr.chunks_exact(3) {
        bgra.extend_from_slice(pixel);
        bgra.push(255);
    }
    h.height *= h.depth;
    h.depth = 0;
    h.flags &= !0x800000;
    h.cubemap_flags = 0;
    h.reserved1 = [0; 11];
    h.pixel_format.rgb_bit_count = 32;
    h.pixel_format.a_bit_mask = 0xff000000;
    dds.mip_data.push(bgra);
    starbreaker_dds::package::write_package_dds(&dds, 0, false)
}

/// Add the fixture textures a package's materials sample (once; an existing file is kept).
pub(crate) fn add_to_package(package: &mut DecomposedExport, p4k: &MappedP4k, mip: u32) -> Result<()> {
    let layered = package_uses_family(package, "LayerBlend_V2");
    for (name, path) in fixture_textures()? {
        if package.files.iter().any(|f| f.relative_path.eq_ignore_ascii_case(&path)) {
            continue;
        }
        let bytes = match name.as_str() {
            "WearDirtFrostDetailMap" if layered => read_package_dds(p4k, &path, mip)?,
            "HueLUT" if layered || package_uses_family(package, "HardSurface") => {
                let Some(atlas) = p4k.entry_case_insensitive(&path.replace('/', "\\"))
                    .and_then(|entry| p4k.read(entry).ok())
                    .and_then(|bytes| hue_atlas_dds(&bytes))
                else {
                    // The importer reports a missing lookup once and keeps the unshifted colour.
                    continue;
                };
                atlas
            }
            _ => continue,
        };
        package.files.push(ExportedFile { relative_path: path, bytes, kind: ExportedFileKind::TextureAsset });
    }
    Ok(())
}

#[cfg(test)]
#[path = "engine_textures_tests.rs"]
mod tests;
