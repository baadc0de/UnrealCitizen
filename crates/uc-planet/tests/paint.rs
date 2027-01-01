//! Surface records through mesh levels and on a steep gully.
use uc_planet::paint::{PaintInput, PaintTexel, Painter, SurfaceRecord, colour, record};
use uc_planet::{Node, Planet, SurfaceFields, TILE_SIDE};

fn index(i: usize, j: usize) -> usize {
    (j + 1) * TILE_SIDE + i + 1
}

#[test]
fn warm_dry_ground_loses_sand_next_to_a_river() {
    let fields = SurfaceFields {
        heights_mm: [240_000; 3],
        over_river_mm: 60_000,
        ..SurfaceFields::default()
    };
    let dry = PaintInput {
        rain: 8,
        temperature_centi: 3_000,
        sun_side: 128,
        ..PaintInput::default()
    };
    let desert = record(&fields, dry);
    let bank = record(
        &SurfaceFields {
            bed_distance_mm: Some(5_000),
            over_river_mm: 1_000,
            ..fields
        },
        dry,
    );
    assert!(desert.layers[3] > 127 && bank.layers[3] < desert.layers[3]);
    assert!(bank.cover > desert.cover);
}

#[test]
fn ground_colours_come_from_the_material_palette() {
    let palette: std::collections::BTreeMap<String, [f64; 3]> =
        serde_json::from_str(include_str!("../planet_palette.json")).unwrap();
    for (layer, name) in ["soil", "scree", "rock", "sand"].into_iter().enumerate() {
        let mut layers = [0; 4];
        layers[layer] = 255;
        let sample = PaintTexel {
            record: SurfaceRecord {
                layers,
                warmth: 255,
                ..SurfaceRecord::default()
            },
            normal_q15: [0, 0, 32_767],
            height_mm: 0,
            rock_tint: 0,
        };
        assert_eq!(colour(sample, false), palette[name]);
    }
}

#[test]
fn records_agree_through_three_levels() {
    let planet = Planet::test_body();
    let painter = Painter::new(0.18);
    let [a, b, c] = [(2, 0, 0), (3, 1, 0), (4, 3, 1)].map(|(level, i, j)| {
        let tile = planet.tile(Node::new(0, 0, level, i, j)).unwrap();
        planet.paint_tile(&tile, &painter).unwrap()
    });
    for j in 0..=16 {
        for i in 0..=16 {
            let fine = c[index(i * 4, j * 4)].bytes();
            for other in [a[index(48 + i, 16 + j)], b[index(32 + i * 2, 32 + j * 2)]] {
                assert!(
                    fine.iter()
                        .zip(other.bytes())
                        .all(|(a, b)| a.abs_diff(b) <= 16)
                );
            }
        }
    }
}

#[test]
fn steep_gully_still_keeps_cover() {
    assert_eq!(std::mem::size_of::<uc_planet::paint::SurfaceRecord>(), 8);
    let field = SurfaceFields {
        heights_mm: [2_300_000, 2_220_000, 2_070_000],
        over_river_mm: 6_000,
        bed_distance_mm: Some(23_000),
        wall_q16: 34_000,
        landscape: Some(2),
        slope_q16: 54_990, // tan(40 degrees) in Q16
        ..SurfaceFields::default()
    };
    let rain = PaintInput {
        rain: 66,
        temperature_centi: 1320,
        sun_side: 60,
        ..PaintInput::default()
    };
    let gully = record(&field, rain);
    let crest = record(
        &SurfaceFields {
            heights_mm: [1_910_000, 1_980_000, 2_070_000],
            ..field
        },
        rain,
    );
    assert!(gully.cover >= 64 && gully.cover > crest.cover);
    assert!(gully.layers[2] < crest.layers[2]);
    assert_eq!(gully.layers.map(u16::from).iter().sum::<u16>(), 255);
    assert!(u16::from(gully.cover) + u16::from(gully.litter) <= u16::from(gully.layers[0]));
}

#[test]
fn orbit_texels_are_four_samples_and_keep_unit_normals() {
    let planet = Planet::test_body();
    let painter = Painter::new(0.18);
    let map = planet.map(0, 2, &painter, 3).unwrap();
    let serial = planet.map(0, 2, &painter, 1).unwrap();
    assert_eq!(map.texels, serial.texels);
    let sources = [(1, 1), (3, 1), (1, 3), (3, 3)].map(|(i, j)| {
        planet
            .paint_post(uc_planet::PostAddr::new(0, 0, 4, i, j), &painter)
            .unwrap()
    });
    assert_eq!(
        map.texels[0].height_mm,
        libm::round(sources.iter().map(|p| f64::from(p.height_mm)).sum::<f64>() / 4.0) as i32
    );
    let records = sources.map(|p| p.record.bytes());
    let sums: [u16; 8] = std::array::from_fn(|i| records.iter().map(|p| u16::from(p[i])).sum());
    let record = map.texels[0].record;
    for (i, share) in record.layers.into_iter().enumerate() {
        assert!((4 * u16::from(share)).abs_diff(sums[i]) < 4);
    }
    assert_eq!(record.layers.map(u16::from).iter().sum::<u16>(), 255);
    let cover = ((sums[4] + 2) / 4).min(u16::from(record.layers[0]));
    assert_eq!(u16::from(record.cover), cover);
    assert_eq!(
        u16::from(record.litter),
        ((sums[5] + 2) / 4).min(u16::from(record.layers[0]) - cover)
    );
    assert_eq!(u16::from(record.moisture), (sums[6] + 2) / 4);
    assert_eq!(u16::from(record.warmth), (sums[7] + 2) / 4);
    let norm = map.texels[0]
        .normal_q15
        .iter()
        .map(|n| i64::from(*n).pow(2))
        .sum::<i64>()
        .isqrt();
    assert!((32_765..=32_768).contains(&norm));
}
