//! Coverage and cross-platform witness for one 1,000 km planet.

use super::common::{BODY, default_piece_folder, mix, pieces};
use std::f64::consts::FRAC_PI_4;
use uc_planet::paint::{Biome, LandFields, PaintTexel, Painter};
use uc_planet::{Planet, PostAddr, owner};

#[test]
#[ignore = "bakes the 1,000 km body for the biome coverage and determinism witness"]
fn biome_fields() {
    let path = std::env::var_os("UC_PLANET_PIECES").map_or_else(default_piece_folder, Into::into);
    let planet = Planet::new(1, BODY, pieces(&path).unwrap(), 8).unwrap();
    let painter = Painter::new(0.18);
    let mut hash = blake3::Hasher::new();
    hash.update(&planet.land_map_digest());
    let mut observe = |(sample, land): (PaintTexel, LandFields)| {
        let layers = sample.record.layers;
        assert_eq!(layers.iter().map(|&w| u16::from(w)).sum::<u16>(), 255);
        assert!(layers.contains(&0));
        hash.update(&sample.height_mm.to_le_bytes());
        hash.update(&sample.record.bytes());
        hash.update(&[
            land.rock_kind as u8,
            land.soil_kind as u8,
            land.waterlogging,
            land.permanent_ice,
            land.dune,
            land.riser,
            land.granite,
        ]);
        for bytes in [
            land.soil_depth_mm.to_le_bytes(),
            land.coast_m.to_le_bytes(),
            land.temperature_centi.to_le_bytes(),
            land.rain_mm_year.to_le_bytes(),
        ] {
            hash.update(&bytes);
        }
    };

    // The area of an equiangular cell is the solid angle of its four corners.
    const SIDE: u32 = 128;
    let t: Vec<_> = (0..=SIDE)
        .map(|i| (FRAC_PI_4 * (2.0 * f64::from(i) / f64::from(SIDE) - 1.0)).tan())
        .collect();
    let angle = |i: u32, j: u32| {
        let (u, v) = (t[i as usize], t[j as usize]);
        (u * v / (1.0 + u * u + v * v).sqrt()).atan()
    };
    let mut shares = [0.0; 9];
    for face in 0..6 {
        for j in 0..SIDE {
            for i in 0..SIDE {
                let at = PostAddr::new(BODY.id, face, 8, 2 * i + 1, 2 * j + 1);
                let (sample, land) = planet.paint_post_with_land(at, &painter).unwrap();
                observe((sample, land));
                if sample.height_mm > BODY.sea_mm {
                    let area =
                        angle(i + 1, j + 1) - angle(i + 1, j) - angle(i, j + 1) + angle(i, j);
                    shares[land.biome(sample.record) as usize] += area;
                }
            }
        }
    }

    let k = planet.k();
    let side = 1 << k;
    let mut checked = 0;
    for q in 0.. {
        let face = (q % 6) as u8;
        let along = if q < 48 {
            if q / 24 == 0 { 0 } else { side }
        } else {
            mix(q) as u32 % (side + 1)
        };
        let (i, j) = match q / 6 % 4 {
            0 => (0, along),
            1 => (side, along),
            2 => (along, 0),
            _ => (along, side),
        };
        let at = PostAddr::new(BODY.id, face, k, i, j);
        let same = owner(at);
        if at != same {
            let a = planet.paint_post_with_land(at, &painter).unwrap();
            let b = planet.paint_post_with_land(same, &painter).unwrap();
            assert_eq!(a, b, "{at:?} vs {same:?}");
            observe(a);
            checked += 1;
            if checked == 100_000 {
                break;
            }
        }
    }

    let area: f64 = shares.iter().sum();
    let pct = shares.map(|a| 100.0 * a / area);
    for sample in planet.map(0, 5, &painter, 1).unwrap().texels {
        hash.update(&sample.record.bytes());
        for component in sample.normal_q15 {
            hash.update(&component.to_le_bytes());
        }
        hash.update(&sample.height_mm.to_le_bytes());
        hash.update(&sample.rock_tint.to_le_bytes());
    }
    let digest = hash.finalize().to_hex();
    println!("biome digest {digest}");

    let globe_pct = shares.map(|a| 100.0 * a / (4.0 * std::f64::consts::PI));
    for (i, biome) in Biome::ALL.into_iter().enumerate() {
        println!(
            "{biome:?} {:.2}% of land, {:.2}% of sphere",
            pct[i], globe_pct[i]
        );
    }
    assert!(globe_pct.into_iter().all(|p| p >= 0.5), "{globe_pct:?}");
    assert!(pct[Biome::Desert as usize].max(pct[Biome::Arctic as usize]) <= 100.0 / 3.0);
    assert_eq!(
        digest.as_str(),
        "1f267796e954cf3052249e4d790e5e9820fefed2c2cfc44c14acb7c65ee84035"
    );
}
