//! WP-F5 cross-target witness (`docs/work-packages/WP-F5-gravity-atmosphere.md` §6 "Witnesses", PR 1's part): one line
//! hashing what `scripts/check_determinism.ps1` must find equal on Windows and Linux. On the world toy's Hurston-like
//! body (`uc-pack/fixtures/body.json`):
//! - the spin quaternion (binary64 `sin`/`cos` through `libm`, F4's normalisation) at ticks 0, 1, a quarter, half and
//!   three quarters of a revolution, one tick short of it, a whole revolution, and 2⁴⁰;
//! - the gravity law's vectors at the centre, on each axis, at r₁ and one µm either side, at R_out and one µm either
//!   side, at the quantum arrival radius and at Lorville's pivot;
//! - the samples outside the atmosphere's sphere (§4.2 step 1, review r2): a position at 2⁸⁰ s-units, one s-unit beyond
//!   on one axis, the off-axis `(R_out, 1, 0)` µm, and a passenger in a carrier 10⁵ km out, all the vacuum.
//!
//! The density and the aerodynamics join it in PR 2; the crossing corpus is in the corpus lines.
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{Create, Kind, Op, World, flight::Environment};

const BODY: u32 = 3;

fn create(id: u64, kind: Kind, frame: u32, pos_mm: [i64; 3]) -> Op {
    Op::Create(Create { id: Some(PersistId(id)), kind, frame, content: 0, pos_mm, vel_mm_s: [0; 3], orientation: [0; 4] })
}
fn hash_env(h: &mut blake3::Hasher, e: &Environment) {
    for v in e.gravity.iter().chain(&e.wind).chain([&e.density]) {
        h.update(&v.to_le_bytes());
    }
    h.update(&[u8::from(e.in_atmosphere)]);
}

pub fn witness() -> String {
    let content = ucsim::toy::world_content();
    let mut w = World::<uc_rules::Reference>::new(content.clone(), UniverseSeed([0; 32])).expect("the world toy");
    let rule = *content.body(BODY).expect("the body");
    let mut h = blake3::Hasher::new();
    // The spin.
    let revolution = 535_680u64;
    for t in [0, 1, revolution / 4, revolution / 2, revolution * 3 / 4, revolution - 1, revolution, 1 << 40] {
        let q = w.content_orientation(BODY, t).expect("a content frame");
        for c in q.0 {
            h.update(&c.to_le_bytes());
        }
    }
    // The law.
    let s = |um: i64| i128::from(um) * 3_600;
    let mut points: Vec<[i128; 3]> = vec![[0; 3]];
    for r in [rule.r1_um - 1, rule.r1_um, rule.r1_um + 1, rule.r_out_um - 1, rule.r_out_um, rule.r_out_um + 1] {
        for axis in 0..3 {
            for sign in [1, -1] {
                let mut p = [0; 3];
                p[axis] = sign * s(r);
                points.push(p);
            }
        }
    }
    points.push([s(1_050_000_000_000), 0, 0]);
    points.push([0, 0, s(1_000_866_000_000)]);
    points.push([s(-752_434_615_701), s(-328_989_165_269), s(572_120_273_853)]);
    for p in &points {
        for g in rule.gravity(*p) {
            h.update(&g.to_le_bytes());
        }
    }
    // The vacuum outside the atmosphere's sphere, through the world's own sample.
    let r_out = s(rule.r_out_um);
    let far: [[i128; 3]; 3] = [[1 << 80, 0, 0], [0, r_out + 1, 0], [r_out, 3_600, 0]];
    for (i, _) in far.iter().enumerate() {
        w.apply(&create(i as u64 + 1, Kind::Body, BODY, [0; 3]), Tick(1));
    }
    w.apply(&create(10, Kind::Ship, BODY, [100_000_000_000, 0, 0]), Tick(1));
    let carrier = w.entities()[&PersistId(10)].ship.as_ref().expect("a ship").frame;
    w.apply(&create(11, Kind::Ship, carrier, [0; 3]), Tick(1));
    let mut d = uc_rules::encoding::decode(&w.encode()).expect("its own encoding");
    for (i, p) in far.iter().enumerate() {
        d.entities.get_mut(&PersistId(i as u64 + 1)).expect("created").pos = *p;
    }
    let w = World::<uc_rules::Reference>::restore(content, w.seed(), &uc_rules::encoding::encode(&d.registry, d.entities.iter()))
        .expect("restored");
    let mut vacuum = 0;
    for id in [1, 2, 3, 11] {
        let e = w.environment(PersistId(id), 0).expect("live");
        vacuum += u32::from(!e.in_atmosphere && e.wind == [0; 3] && e.density == 0);
        hash_env(&mut h, &e);
    }
    format!(
        "environment spins=8 gravity_points={} vacuum={vacuum}/4 witness={}",
        points.len(),
        h.finalize().to_hex()
    )
}

#[cfg(test)]
mod tests {
    #[test]
    fn the_witness_finds_the_vacuum_everywhere_outside() {
        let line = super::witness();
        assert!(line.starts_with("environment spins=8 gravity_points=40 vacuum=4/4 witness="), "{line}");
    }
}
