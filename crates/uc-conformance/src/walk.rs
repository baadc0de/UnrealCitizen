//! WP-F8 PR 2's cross-target walker witnesses (`docs/work-packages/WP-F8-capsule-motor.md` §9.3 "Witnesses"; printed by
//! `uc-bot`, compared line by line by `scripts/check_determinism.ps1`): 1,000 seeded casts with their fractions,
//! normals and contacts as bits; a capsule cast from inside a wall's interior; the BVH build digest of every section of
//! the walk bundle; the step-up entry comparison on seeded pairs. The jump, the jumps from a descending and a rising
//! carriage, the stair climb, the 30° and 45° ramps, the lift ride, the ground contact and the frame switch both ways on
//! a level and a rolled ship are the `walk-*` corpus cases, whose per-tick state hashes the same check compares. The
//! 10-minute C2 walk ([`c2`], a state hash every 600 ticks) needs a prepared scenario: `check_determinism.ps1 -WalkC2`.
use uc_rules::position::Exact;
use uc_rules::walk::sweep::{self, FaceKey, Frame64, Query, Tri};

/// SplitMix64.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9e37_79b9_7f4a_7c15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
        z ^ (z >> 31)
    }
    /// Uniform in `[-m, m]`.
    fn within(&mut self, m: i64) -> i64 {
        (self.next() % (2 * m as u64 + 1)) as i64 - m
    }
}

const S: i128 = 3_600_000;

fn tri(v: [[i64; 3]; 3]) -> Tri {
    Tri {
        face: FaceKey { member: 0, key: uc_rules::broad::Key { object: 0, endpoint: 0, triangle: 0 }, face: 1 },
        v: v.map(|p| p.map(|c| i128::from(c) * S / 1000)),
        carriage: false,
    }
}

fn bits(v: [f64; 3]) -> String {
    format!("{:016x}{:016x}{:016x}", v[0].to_bits(), v[1].to_bits(), v[2].to_bits())
}

/// 1,000 seeded casts: a capsule (radius 100–800 mm, half segment 0–500 mm, a vertical axis) swept up to 3 m against
/// one triangle within 3 m (µm vertices), each outcome's class, time, normal and contact as bits, digested.
fn casts() -> String {
    let mut rng = Rng(0x5eed_f8f8_0000_0001);
    let mut h = blake3::Hasher::new();
    let (mut hits, mut penetrated, mut touching) = (0, 0, 0);
    for _ in 0..1_000 {
        let r_mm = 100.0 + (rng.next() % 700_001) as f64 / 1000.0;
        let h_mm = (rng.next() % 500_001) as f64 / 1000.0;
        let c: Exact = [rng.within(3_000_000), rng.within(3_000_000), rng.within(3_000_000)].map(|v| i128::from(v) * S / 1000);
        let d: [i128; 3] = [rng.within(3_000_000), rng.within(3_000_000), rng.within(3_000_000)].map(|v| i128::from(v) * S / 1000);
        let t = tri(std::array::from_fn(|_| [rng.within(3_000_000), rng.within(3_000_000), rng.within(3_000_000)]));
        let q = Query { c, axis: [0.0, 0.0, 1.0], h_mm, r_mm, d };
        let f = Frame64::of(&q);
        let v = f.tri(&t);
        match sweep::start_class(&f, &v) {
            sweep::Start::Penetrated => {
                penetrated += 1;
                h.update(b"P");
            }
            sweep::Start::Touching { n, allowance, delta } => {
                touching += 1;
                h.update(format!("T{}{:016x}{:016x}", bits(n), allowance.to_bits(), delta.to_bits()).as_bytes());
            }
            sweep::Start::Clear => match sweep::sweep(&f, &v) {
                Some(hit) => {
                    hits += 1;
                    h.update(format!("H{:016x}{}{}", hit.t.to_bits(), bits(hit.n), bits(hit.contact)).as_bytes());
                }
                None => {
                    h.update(b"M");
                }
            },
        }
    }
    format!("walk casts 1000 hits={hits} penetrated={penetrated} touching={touching} digest={}", h.finalize().to_hex())
}

/// A capsule whose axis lies inside a 1 m thick wall's interior (every face farther than `r`), cast out through its
/// −X face and along its length.
fn wall_interior() -> Vec<String> {
    // The wall x ∈ [0, 1000] mm, the capsule's axis at x = 500, r = 360 mm: 500 mm from both faces.
    let faces = [
        tri([[0, -5_000_000, 0], [0, 5_000_000, 0], [0, 0, 4_000_000]]),
        tri([[1_000_000, -5_000_000, 0], [1_000_000, 5_000_000, 0], [1_000_000, 0, 4_000_000]]),
    ];
    let c: Exact = [500 * S, 0, 1_100 * S];
    let mut out = Vec::new();
    for (name, d) in [("out-x", [-2_000 * S, 0, 0]), ("along-y", [0, 2_000 * S, 0])] {
        let q = Query { c, axis: [0.0, 0.0, 1.0], h_mm: 150.0, r_mm: 360.0, d };
        let f = Frame64::of(&q);
        let s = sweep::sweep_all(&f, &faces);
        let line = match s.hit {
            Some((t, n, _, contact)) => format!("hit t={:016x} n={} c={}", t.to_bits(), bits(n), bits(contact)),
            None => "miss".into(),
        };
        out.push(format!("walk wall-interior {name} penetrated={} {line}", s.penetrated.len()));
    }
    out
}

/// The BVH build digest of every section of the walk bundle: each vehicle's section, grid and carriage trees, each
/// environment's section tree.
fn bvh() -> Vec<String> {
    let content = ucsim::toy::walk_content();
    let mut out = Vec::new();
    for i in 0..content.vehicles() as u32 {
        let pack = content.vehicle(i).expect("a vehicle");
        let interior = content.vehicle_interior(i).expect("an interior");
        let si = uc_rules::aboard::ShipInterior::new(pack, interior);
        let f = uc_rules::broad::Forest::build(pack, &si.carriage_of, si.lifts.len());
        let mut line = format!("walk bvh vehicle {i} section={}", blake3::Hash::from(f.section.digest()).to_hex());
        line += &format!(" grid={}", blake3::Hash::from(f.grid.digest()).to_hex());
        for (l, t) in f.carriages.iter().enumerate() {
            line += &format!(" carriage{l}={}", blake3::Hash::from(t.digest()).to_hex());
        }
        line += &format!(" bytes={} reach={}", f.bytes(), si.contact_reach);
        out.push(line);
    }
    for (i, pack) in content.environments().into_iter().enumerate() {
        let f = uc_rules::broad::Forest::build(pack, &[], 0);
        out.push(format!("walk bvh environment {i} section={} bytes={}", blake3::Hash::from(f.section.digest()).to_hex(), f.bytes()));
    }
    out
}

/// The step-up entry (F8-21) on seeded paths into seeded triangles, and the exact comparison on seeded pairs.
fn entries() -> String {
    let mut rng = Rng(0x5eed_f8f8_0000_0002);
    let mut h = blake3::Hasher::new();
    let mut entered = 0;
    for _ in 0..1_000 {
        let s = [i128::from(rng.within(1 << 40)), i128::from(rng.within(1 << 40))];
        let d = [i128::from(rng.within(1 << 33)), i128::from(rng.within(1 << 33))];
        let tri: [[i128; 2]; 3] = std::array::from_fn(|_| [i128::from(rng.within(1 << 40)), i128::from(rng.within(1 << 40))]);
        if let Some(t) = uc_rules::walk::tread::entry(s, d, tri) {
            entered += 1;
            let e = uc_rules::walk::tread::entry_point(s, d, t);
            h.update(format!("{}/{}:{},{};", t.num, t.den, e[0], e[1]).as_bytes());
        } else {
            h.update(b"-;");
        }
    }
    format!("walk entries 1000 entered={entered} digest={}", h.finalize().to_hex())
}

pub fn witness() -> Vec<String> {
    let mut out = vec![casts()];
    out.extend(wall_interior());
    out.extend(bvh());
    out.push(entries());
    out
}

/// The ticks of the C2 walk: ten minutes at 60 Hz.
pub const C2_TICKS: u64 = 36_000;
/// Its state hash interval.
pub const C2_EVERY: u64 = 600;

/// The 10-minute C2 walk (§9.3 "Witnesses"; Astra r4 of PR #107, finding 11) on a prepared scenario's recorded bundle
/// (`record` its `SCPrepared/<scenario>.json`; `bundle` a copy of the bundle it names, else the one beside it, its
/// digest checked against the record's): the ship at rest on the environment's first pad (`placement::resting`), the
/// walker created on the record's `player_start` feet in the ship's frame, then ten minutes of seeded input — facing,
/// direction, gait, crouch and jumps changing every half second, re-sent before the latch lapses — with the world's state
/// hash every 600 ticks and the walker's final state. The lines are compared across targets by `check_determinism.ps1
/// -WalkC2`; nothing is pinned.
pub fn c2(record: &str, bundle: Option<&str>) -> Result<Vec<String>, String> {
    use std::sync::Arc;
    use uc_protocol::{PersistId, Tick, UniverseSeed};
    use uc_rules::{Code, Create, Fence, Kind, Op, World, command::Walk};
    let text = std::fs::read_to_string(record).map_err(|e| format!("{record}: {e}"))?;
    let r: serde_json::Value = serde_json::from_str(&text).map_err(|e| format!("{record}: {e}"))?;
    let recorded = r["bundle"]["digest"].as_str().ok_or("the record has no bundle digest")?;
    let path = match bundle {
        Some(b) => std::path::PathBuf::from(b),
        None => {
            let full = std::fs::canonicalize(record).map_err(|e| format!("{record}: {e}"))?;
            let root = full.parent().and_then(|p| p.parent()).ok_or("the record's content root")?;
            root.join(r["bundle"]["pack"].as_str().ok_or("the record names no bundle pack")?)
        }
    };
    let bytes = std::fs::read(&path).map_err(|e| format!("{}: {e}", path.display()))?;
    let (b, digest) = uc_pack::Bundle::decode(&bytes).map_err(|e| format!("{e:#}"))?;
    if digest.to_hex().as_str() != recorded {
        return Err(format!("{}: bundle digest {digest} is not the record's ({recorded})", path.display()));
    }
    let start = &r["player_start"];
    let feet: Vec<i64> = start["feet_mm"].as_array().ok_or("the record has no player_start")?.iter().filter_map(|v| v.as_i64()).collect();
    let feet: [i64; 3] = feet.try_into().map_err(|_| "player_start.feet_mm is no triple")?;
    let content_index = start["vehicle_index"].as_u64().ok_or("player_start names no vehicle")? as u32;
    let content = Arc::new(uc_rules::Content::new(b, *digest.as_bytes(), &uc_rules::Requirements::rules())?);
    let vehicle = content.vehicle(content_index).ok_or("no such vehicle")?.clone();
    let env = (*content.environments().first().ok_or("no environment")?).clone();
    let pad = env.poses.iter().find(|p| p.kind == uc_pack::PoseKind::Pad).ok_or("no pad in the environment")?.id.clone();
    let (rest, _) = uc_rules::placement::resting(&vehicle, &env, &pad)?;
    let mut w: World = World::new(content, UniverseSeed([0xc2; 32]))?;
    let mut tick = 0u64;
    let step = |w: &mut World, tick: &mut u64, ops: &[Op]| -> Vec<Code> {
        *tick += 1;
        let codes = ops.iter().map(|op| w.apply(op, Tick(*tick)).code).collect();
        w.advance(Tick(*tick));
        codes
    };
    let (ship, walker) = (PersistId(40), PersistId(7));
    let create = |id, kind, frame, content, pos_mm, orientation| Op::Create(Create { id: Some(id), kind, frame, content, pos_mm, vel_mm_s: [0; 3], orientation });
    let codes = step(&mut w, &mut tick, &[create(ship, Kind::Ship, 1, content_index, rest.t_um.map(|v| v / 1000), rest.q.0)]);
    if codes != [Code::Applied] {
        return Err(format!("the ship's create: {codes:?}"));
    }
    let frame = w.entities()[&ship].ship.as_ref().ok_or("no ship part")?.frame;
    let codes = step(&mut w, &mut tick, &[create(walker, Kind::Walker, frame, 0, feet, [0; 4])]);
    if codes != [Code::Applied] {
        return Err(format!("the walker's create: {codes:?}"));
    }
    let mut out = vec![format!("walk c2 bundle={digest} ship-frame={frame} feet={feet:?} pad={pad}")];
    let mut rng = Rng(0x5eed_f8f8_0000_00c2);
    let mut jump_seq = 0u32;
    while tick < C2_TICKS {
        let k = tick + 1;
        let mut ops = Vec::new();
        if k % 30 == 0 {
            let roll = rng.next();
            if roll % 11 == 0 {
                jump_seq += 1;
            }
            let walk = Walk {
                pose_epoch: 1,
                move_ppm: [rng.within(1_000_000) as i32, rng.within(1_000_000) as i32],
                facing: (rng.next() % 360_000_000) as u32,
                gait: (roll >> 8) as u32 % 6,
                jump_seq,
                crouch: u32::from(roll % 7 == 0),
                hold_ticks: 60,
                action: 0,
                action_ref: 0,
                action_end: 0,
                place_mm: [0; 3],
            };
            let e = &w.entities()[&walker];
            let fence = Fence { entity: walker, generation: u64::from(e.generation), frame: e.frame, membership: e.membership };
            ops.push(Op::Walk(fence, walk));
        }
        step(&mut w, &mut tick, &ops);
        if tick % C2_EVERY == 0 {
            out.push(format!("walk c2 {tick} {}", blake3::Hash::from(w.state_hash()).to_hex()));
        }
    }
    let e = &w.entities()[&walker];
    let p = e.walker.as_ref().ok_or("no walker part")?;
    out.push(format!(
        "walk c2 end frame={} pos_s={:?} grounded={} stance={} counts={:?}",
        e.frame,
        e.pos,
        p.grounded,
        p.stance,
        w.walk_counts()
    ));
    Ok(out)
}

#[cfg(test)]
mod tests {
    /// The witnesses run and keep their shape (their values are compared across targets, not pinned).
    #[test]
    fn walk_witnesses() {
        let w = super::witness();
        assert!(w.len() >= 5);
        assert!(w.iter().all(|l| l.starts_with("walk ")));
        assert!(w[0].contains("hits="));
    }
}
