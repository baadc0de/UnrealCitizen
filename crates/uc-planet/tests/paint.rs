//! Surface records through mesh levels and on a steep gully.
use uc_planet::paint::{PaintInput, Painter, record};
use uc_planet::{Node, Planet, SurfaceFields, TILE_SIDE};

fn index(i: usize, j: usize) -> usize {
    (j + 1) * TILE_SIDE + i + 1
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
        sources.iter().map(|p| p.height_mm).sum::<i32>() / 4
    );
    for (i, byte) in map.texels[0].record.bytes().into_iter().enumerate().skip(1) {
        let mean = sources
            .iter()
            .map(|p| u16::from(p.record.bytes()[i]))
            .sum::<u16>()
            / 4;
        assert_eq!(u16::from(byte), mean);
    }
    let norm = map.texels[0]
        .normal_q15
        .iter()
        .map(|n| i64::from(*n).pow(2))
        .sum::<i64>()
        .isqrt();
    assert!((32_765..=32_768).contains(&norm));
}
