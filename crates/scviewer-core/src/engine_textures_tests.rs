//! Fixture parsing, family detection and (with game data) the copied detail texture.
use super::*;

fn sidecar(family: &str) -> ExportedFile {
    ExportedFile {
        relative_path: "Data/m.materials.json".into(),
        bytes: serde_json::json!({"submaterials": [{"shader_family": family}]}).to_string().into_bytes(),
        kind: ExportedFileKind::MaterialSidecar,
    }
}

#[test]
fn fixture_names_the_layerblend_detail_map() {
    let textures = fixture_textures().unwrap();
    let (_, path) = textures.iter().find(|(n, _)| n == "WearDirtFrostDetailMap").expect("fixture entry");
    assert!(path.ends_with(".dds") && !path.contains('\\'), "{path}");
}

#[test]
fn only_packages_with_the_family_need_it() {
    let with = DecomposedExport { files: vec![sidecar("HardSurface"), sidecar("LayerBlend_V2")], ..Default::default() };
    let without = DecomposedExport { files: vec![sidecar("HardSurface")], ..Default::default() };
    assert!(package_uses_family(&with, "LayerBlend_V2"));
    assert!(!package_uses_family(&without, "LayerBlend_V2"));
}

#[test]
fn hue_volume_keeps_slice_order_and_linear_bgr() {
    let mut raw = vec![0; 128 + 8 * 8 * 16 * 3];
    raw[..4].copy_from_slice(b"DDS ");
    for (offset, value) in [
        (4, 124u32), (8, 0x80100f), (12, 8), (16, 8), (20, 24), (24, 16), (28, 1),
        (76, 32), (80, 0x40), (88, 24), (92, 0xff0000), (96, 0xff00), (100, 0xff), (112, 0x200000),
    ] {
        raw[offset..offset + 4].copy_from_slice(&value.to_le_bytes());
    }
    let next_slice = 128 + 8 * 8 * 3;
    raw[next_slice..next_slice + 3].copy_from_slice(&[21, 51, 91]);
    let atlas = DdsFile::from_bytes(&hue_atlas_dds(&raw).expect("a valid volume")).unwrap();
    assert_eq!(atlas.dimensions(0), (8, 128));
    let format = atlas.dxt10_header.unwrap().dxgi_format;
    assert_eq!(format, 87);
    assert_eq!(&atlas.mip_data[0][256..260], &[21, 51, 91, 255]);
    assert!(hue_atlas_dds(&raw[..raw.len() - 1]).is_none());
}

#[test]
fn the_detail_map_is_copied_from_the_installed_game() {
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let p4k = MappedP4k::open(&found.path).unwrap();
    let mut package = DecomposedExport { files: vec![sidecar("LayerBlend_V2")], ..Default::default() };
    add_to_package(&mut package, &p4k, 0).unwrap();
    add_to_package(&mut package, &p4k, 0).unwrap(); // idempotent
    let added: Vec<_> = package.files.iter().filter(|f| f.kind == ExportedFileKind::TextureAsset).collect();
    assert_eq!(added.len(), 2);
    assert!(added.iter().all(|f| f.bytes.starts_with(b"DDS ")));
    let mut clean = DecomposedExport { files: vec![sidecar("Illum")], ..Default::default() };
    add_to_package(&mut clean, &p4k, 0).unwrap();
    assert_eq!(clean.files.len(), 1, "no LayerBlend_V2 material, no copy");
}

#[test]
fn an_effect_texture_reads_as_one_package_dds_with_its_split_mips_merged() {
    let Ok(found) = starbreaker_common::discover::find_p4k() else {
        eprintln!("skip: no Data.p4k installed");
        return;
    };
    let p4k = MappedP4k::open(&found.path).unwrap();
    // A tractor-beam particle texture (WP-K4c), stored as a header file plus `.dds.N` mip siblings; any slash, any case.
    let path = "data/textures/vfx/glows/glow4_alpha.dds";
    let raw = p4k.read(p4k.entry_case_insensitive(&path.replace('/', "\\")).expect("in the archive")).unwrap();
    let full = read_package_dds(&p4k, path, 0).unwrap();
    assert_eq!(&full[..4], b"DDS ");
    assert!(full.len() > raw.len(), "split mips merged: {} > {}", full.len(), raw.len());
    assert!(read_package_dds(&p4k, path, 1).unwrap().len() < full.len(), "from mip 1 down is smaller");
    assert!(read_package_dds(&p4k, "Data/Textures/none.dds", 0).is_err());
}
