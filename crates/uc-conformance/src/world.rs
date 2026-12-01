//! WP-F3 cross-target witness (`docs/work-packages/WP-F3-world-pack.md` §7): the steps of world extraction that use
//! floating point or exact rounding, over synthetic inputs, hashed into one line that `scripts/check_determinism.ps1`
//! compares between Windows and Linux. Extraction itself reads the archive and runs at prep, on Windows; its pack is
//! compared across targets by `uc-bot --pack` (decode and re-encode to the same section digests).
use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw};
use uc_rules::flight::Quat;

/// Float text as object containers write it: long fractions, exponents, signs, integers.
const DECIMALS: &[&str] = &[
    "-3998772.2463429999",
    "12850457093",
    "-0.00077375167529680766",
    "-1.110223e-16",
    "1.6653345e-16",
    "572120.27385300002",
    "0.5",
    "-0.5000005",
    "41000000",
    "9.81000042",
];
/// Rotations as written, `(w, x, y, z)` text.
const QUATS: &[[&str; 4]] = &[
    ["0.96340883", "0.12298997", "-0.15411597", "-0.18156298"],
    ["0.63022727", "0.17366207", "-0.43397915", "0.61993325"],
    ["1", "0", "0", "-1.110223e-16"],
    ["0", "0", "0", "1"],
    ["0.9961946", "0", "0", "-0.087156631"],
    ["0.38268343", "0.5", "-0.5", "0.59238"],
];

/// The basis change `K` (Cry `(w, x, y, z)` to pack `(w, −y, −x, −z)`, F4's `(x, y, z, w)` order), canonicalised.
fn pack_quat(q: &[&str; 4]) -> [i32; 4] {
    let [w, x, y, z] = q.map(|s| s.parse::<f64>().expect("synthetic quaternion"));
    Quat::normalise([-y, -x, -z, w]).expect("non-zero").0
}

/// One line: `world <digest> decimals=<n> quats=<n>`.
pub fn witness() -> String {
    let mut h = blake3::Hasher::new();
    for s in DECIMALS {
        let raw = Raw::parse_decimal(s).expect("synthetic decimal");
        h.update(format!("{raw:?}").as_bytes());
        for factor in [1_000_000, 3_600_000, 101_325] {
            h.update(&raw.scaled(factor).unwrap_or(i64::MIN).to_le_bytes());
        }
    }
    let mut chain = Quat::IDENTITY;
    for q in QUATS {
        let p = Quat(pack_quat(q));
        chain = chain.compose(p);
        for word in p.0.iter().chain(chain.0.iter()) {
            h.update(&word.to_le_bytes());
        }
        for row in p.matrix().0 {
            for m in row {
                h.update(&m.to_le_bytes());
            }
        }
    }
    // A DataCore float through one exact rounding.
    let pressure = Interpreted::new(
        Field::SurfacePressure,
        Raw::F32 { bits: 0.9f32.to_bits() },
        Model::Atmospheres,
        Provenance::Declared,
        0,
    )
    .expect("pressure");
    h.update(&pressure.si.to_le_bytes());
    format!("world {} decimals={} quats={}", h.finalize(), DECIMALS.len(), QUATS.len())
}
