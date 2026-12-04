//! WP-F7 §17 PR 1 on the prepared `phase1_route` and `phase1_clearance` bundles (ignored: they need a prep). The bundles
//! are `<UC_PREPARED_PACKS>/<scenario>/bundle.ucpack`, default this checkout's `game/Content/SCPacks`. WP-F8 PR 2 split
//! the route: `phase1_route` holds the Golem, `phase1_clearance` the C2 (and the Golem), so the brief's figures with the
//! C2's reach (`S` = 551,525 mm, the largest `S_W` 146,134 s-units) are `phase1_clearance`'s when it binds the same
//! environments (implementation note f2). The decoded bytes are admitted unchanged (a pack without its landing sections
//! is refused), and each scenario must hold its ships and give its figures (review r3 of PR #111, finding 3). Run with
//! `scripts/test.ps1 -Profile archive -Package uc-rules -Expr 'binary(=landing_real)' -Pass '--run-ignored only'`.
//! - **Content resources**: every pad's and frame aperture's id (distinct, non-zero), the pad table (Green Glade's
//!   exterior 4, Lorville 1, the large hangar 1; all usable), the gate pad's quaternion against an independent `f64`
//!   computation, the frame-aperture count (§19 A's "Pad and aperture caps").
//! - **Environment boxes** against §1's table; the **clusters** (Lorville's hangar alone under Hurston; the exterior and
//!   the large hangar together under the root).
//! - **§3.3's figures**: `S` = 551,525 mm, Hurston's inner margin (998,988.8 m) and outer margin, every static carry
//!   charge `S_W` (the largest 146,134 s-units), Hurston's boundary round trip (17,421,469 s-units each way).
//! - **The broad phase** (WP-F8's, §3.4): each environment's forest, its build time and bytes against `20 N + 32 T`, and
//!   vertical and slanted rays through it equal to `contact::sweep`'s full scan.
use std::time::Instant;
use uc_pack::{Body, Bundle, Layer, Pack};
use uc_rules::flight::Quat;
use uc_rules::landing::resources::is_rotation;
use uc_rules::{Content, Requirements};

/// The prepared bundle's bytes, decoded and returned unchanged with their digest.
fn prepared(scenario: &str) -> Option<(Bundle, [u8; 32])> {
    let dir = std::env::var("UC_PREPARED_PACKS").unwrap_or_else(|_| concat!(env!("CARGO_MANIFEST_DIR"), "/../../game/Content/SCPacks").into());
    let bytes = std::fs::read(format!("{dir}/{scenario}/bundle.ucpack")).ok()?;
    let (b, d) = Bundle::decode(&bytes).expect("the prepared bundle decodes");
    Some((b, *d.as_bytes()))
}
/// What each named scenario must hold and give: its ships, `R_max`, `B_max`, `S` (mm) and the largest `S_W` (s-units).
struct Expected {
    ships: &'static [&'static str],
    r_max: i64,
    b_max: i64,
    s: i64,
    s_w: u128,
}
fn expected(scenario: &str) -> Expected {
    match scenario {
        "phase1_route" => Expected { ships: &["DRAK_Golem"], r_max: 9_432, b_max: 326, s: 494_080, s_w: 142_237 },
        "phase1_clearance" => {
            Expected { ships: &["CRUS_Starlifter_C2", "DRAK_Golem"], r_max: 66_134, b_max: 1_069, s: 551_525, s_w: 146_134 }
        }
        other => panic!("no figures for {other}"),
    }
}
fn independent(a: [[i32; 3]; 3]) -> Quat {
    let m = |r: usize, c: usize| f64::from(a[c][r]) / 1e6;
    let sq = [
        1.0 + m(0, 0) + m(1, 1) + m(2, 2),
        1.0 + m(0, 0) - m(1, 1) - m(2, 2),
        1.0 - m(0, 0) + m(1, 1) - m(2, 2),
        1.0 - m(0, 0) - m(1, 1) + m(2, 2),
    ];
    let k = (0..4).fold(0, |best, i| if sq[i] > sq[best] { i } else { best });
    let big = sq[k].sqrt() / 2.0;
    let f = 1.0 / (4.0 * big);
    let (wx, wy, wz) = ((m(2, 1) - m(1, 2)) * f, (m(0, 2) - m(2, 0)) * f, (m(1, 0) - m(0, 1)) * f);
    let (xy, xz, yz) = ((m(0, 1) + m(1, 0)) * f, (m(0, 2) + m(2, 0)) * f, (m(1, 2) + m(2, 1)) * f);
    Quat::normalise(match k {
        0 => [wx, wy, wz, big],
        1 => [big, xy, xz, wx],
        2 => [xy, big, yz, wy],
        _ => [xz, yz, big, wz],
    })
    .unwrap()
}

#[test]
#[ignore = "reads the prepared phase1_route bundle"]
fn the_route_bundles_content_resources_and_bounds() {
    check("phase1_route");
}
#[test]
#[ignore = "reads the prepared phase1_clearance bundle"]
fn the_clearance_bundles_content_resources_and_bounds() {
    check("phase1_clearance");
}

fn check(scenario: &str) {
    let Some((bundle, digest)) = prepared(scenario) else { panic!("no prepared {scenario} bundle (UC_PREPARED_PACKS)") };
    let want = expected(scenario);
    let mut ships: Vec<&str> = bundle.sections.iter().filter(|s| matches!(s.body, Body::Vehicle(_))).map(|s| s.id.as_str()).collect();
    ships.sort();
    assert_eq!(ships, want.ships, "{scenario}: its ships");
    let t = Instant::now();
    let c = Content::new(bundle, digest, &Requirements::rules())
        .unwrap_or_else(|e| panic!("{scenario}: the prepared bundle as written is admitted (a pack without landing sections is refused): {e}"));
    println!("Content::new {:.1} ms", t.elapsed().as_secs_f64() * 1e3);
    for k in 0..c.vehicles() as u32 {
        let ship = c.vehicle_id(k).unwrap();
        let l = c.vehicle_landing(k).unwrap_or_else(|| panic!("{ship}: its landing section"));
        assert!(l.n() >= 3 && l.sprung().all(|(_, s)| s.lengths_mm[2] > s.lengths_mm[1]), "{ship}: its authored springs");
    }
    let l = c.landing();
    // ---- Content resources ----
    let mut per_env = std::collections::BTreeMap::<u32, usize>::new();
    for p in &l.pads {
        *per_env.entry(p.environment).or_default() += 1;
        let rule = p.rule.as_ref().expect("every route pad is usable");
        println!(
            "pad {:#018x} frame {} env {} {} origin {:?} mm dims {:?} mm q {:?} up {:?} ppm",
            p.id, p.frame, p.environment, p.name, p.origin_mm, rule.dimensions_mm, rule.orientation.0, rule.up_ppm
        );
        assert!(is_rotation(&p.axes));
        // WP-F8's stand-in (`placement::pad_orientation`, normalised columns and the `trace > 0` branch) until PR 2.
        let stand_in = uc_rules::placement::pad_orientation(&p.axes).unwrap();
        println!("  F7-1 {} WP-F8's stand-in {:?}", if stand_in == rule.orientation { "equals" } else { "differs from" }, stand_in.0);
        let want = independent(p.axes);
        for k in 0..4 {
            assert!((rule.orientation.0[k] - want.0[k]).abs() <= 1, "{}: {:?} vs {:?}", p.name, rule.orientation, want);
        }
    }
    let env_of = |part: &str| {
        let k = c.bundle().sections.iter().filter(|s| matches!(s.body, Body::Environment(_))).position(|s| s.id.contains(part));
        k.map(|k| k as u32)
    };
    for (part, want) in [("rs_ext_hur-l1", 4), ("hangar_xltop", 1), ("hangar_lrgfrnt", 1)] {
        if let Some(e) = env_of(part) {
            assert_eq!(per_env.get(&e), Some(&want), "{part}: §17's pad count");
        }
    }
    if let Some(gate) = l.pads.iter().find(|p| p.name.contains("46d590e9")) {
        println!("gate pad {} q {:?} (independent {:?})", gate.name, gate.rule.unwrap().orientation.0, independent(gate.axes).0);
    }
    println!("frame apertures: {}", l.apertures.len());
    for a in &l.apertures {
        println!("aperture {:#018x} frame {} env {} {}", a.id, a.frame, a.environment, a.name);
    }
    let mut ids: Vec<u64> = l.pads.iter().map(|p| p.id).chain(l.apertures.iter().map(|a| a.id)).collect();
    ids.sort();
    ids.dedup();
    assert_eq!(ids.len(), l.pads.len() + l.apertures.len());
    assert!(ids[0] != 0);
    // ---- Boxes and clusters ----
    let a = &l.admitted;
    for (e, b) in a.boxes.iter().enumerate() {
        println!("environment {e} box {b:?} mm");
    }
    if let Some(e) = env_of("hangar_xltop") {
        assert_eq!(a.boxes[e as usize], Some(([-24_000, -135_008, -221_249], [344_000, 135_008, 8_005])), "§1: Lorville");
    }
    if let Some(e) = env_of("hangar_lrgfrnt") {
        assert_eq!(a.boxes[e as usize], Some(([-217_135, -80_005, -62_423], [3_864, 80_005, 79_544])), "§1: the large hangar");
    }
    let env_frame = |e: u32| c.frames().iter().find(|f| f.environment == Some(e)).map(|f| f.id);
    let hurston = c.frames().iter().find(|f| f.body.is_some()).unwrap().id;
    println!("clusters {:?} (Hurston is frame {hurston})", a.clusters);
    if let Some(lorville) = env_of("hangar_xltop").and_then(env_frame) {
        assert_eq!(a.clusters.get(&hurston), Some(&vec![lorville]), "Lorville's hangar alone under Hurston");
    }
    if let (Some(gg), Some(large)) = (env_of("rs_ext_hur-l1").and_then(env_frame), env_of("hangar_lrgfrnt").and_then(env_frame)) {
        assert_eq!(a.clusters.get(&0), Some(&vec![gg, large]), "the exterior and the large hangar together");
    }
    // ---- §3.3's figures ----
    println!("R_max {} mm, B_max {} mm, S {} mm, W {} mm", a.ships.r_max_mm, a.ships.b_max_mm, a.ships.s_base_mm(), a.ships.w_mm());
    for d in &a.depth {
        println!(
            "body frame {}: inner margin {:?} mm (r_B − the farthest inside corner), outer margin {:?} (frame, mm beyond r_B + h)",
            d.body, d.inner_mm, d.outer_mm
        );
    }
    let mut charges = uc_rules::landing::admission::all_charges(c.bundle(), c.frames()).unwrap();
    charges.sort_by_key(|c| std::cmp::Reverse(c.s_units));
    let largest = a.charges.iter().map(|c| c.s_units).max().unwrap();
    assert_eq!(largest, charges[0].s_units, "admission's per-cluster rows hold the largest pair");
    for ch in &charges {
        println!("S_W(frame {}, environment frame {}) = {} s-units ({:.1} µm)", ch.from, ch.environment_frame, ch.s_units, ch.s_units as f64 / 3_600.0);
    }
    for r in &a.round_trips {
        println!("round trip body {}: ε = {} s-units from frame {}, 2ε = {:.3} mm", r.body, r.epsilon, r.worst_ancestor, 2.0 * r.epsilon as f64 / 3.6e6);
    }
    assert_eq!(a.round_trips.iter().find(|r| r.body == hurston).unwrap().epsilon, 17_421_469);
    if let Some(inner) = a.depth.iter().find(|d| d.body == hurston).and_then(|d| d.inner_mm) {
        assert_eq!(inner / 100, 9_989_887, "998,988.8 m inside the sphere (the margin's floor in mm, less 1)");
    }
    assert_eq!((a.ships.r_max_mm, a.ships.b_max_mm, a.ships.s_base_mm()), (want.r_max, want.b_max, want.s), "{scenario}: R_max, B_max, S");
    assert_eq!(largest, want.s_w, "{scenario}: the largest S_W");

    // ---- The broad phase (WP-F8 §4.5) ----
    let n: usize = c.environments().iter().map(|p| p.objects.iter().map(|o| o.triangles.len() + o.open_triangles.as_ref().map_or(0, Vec::len)).sum::<usize>()).sum();
    let mut trees = 0;
    let mut bytes = 0;
    for (e, pack) in c.environments().into_iter().enumerate() {
        let t = Instant::now();
        let f = uc_rules::broad::Forest::build(pack, &[], 0);
        let ms = t.elapsed().as_secs_f64() * 1e3;
        trees += usize::from(!f.section.is_empty()) + usize::from(!f.grid.is_empty());
        bytes += f.bytes();
        println!("environment {e}: forest built in {ms:.1} ms, {} bytes", f.bytes());
        let Some(bx) = a.boxes[e] else { continue };
        let rays = rays_equal_the_full_scan(pack, &f, bx);
        println!("environment {e}: {rays} rays through the broad phase equal the full scan");
    }
    println!("environment forests: {bytes} bytes against 20 N + 32 T = {} (N {n}, T {trees})", 20 * n + 32 * trees);
    assert!(bytes <= 20 * n + 32 * trees);
}

/// Rays on a 17 × 17 grid over the box, vertical and slanted, against the `Deck` layer at the initial apertures: the
/// broad phase's candidates (the ray's AABB) evaluated by `contact::sweep` on a section holding only them give the same
/// hit as the full scan, mapped back to the full section's (object, triangle).
fn rays_equal_the_full_scan(pack: &Pack, f: &uc_rules::broad::Forest, (lo, hi): ([i64; 3], [i64; 3])) -> usize {
    let mut count = 0;
    let states: Vec<bool> = pack.apertures.iter().map(|a| a.initial_open.unwrap_or(false)).collect();
    let empty = Pack { frame: pack.frame.clone(), objects: Vec::new(), apertures: pack.apertures.clone(), poses: vec![], supports: vec![] };
    for i in 0..17 {
        for j in 0..17 {
            let x = lo[0] + (hi[0] - lo[0]) * i / 16;
            let y = lo[1] + (hi[1] - lo[1]) * j / 16;
            for (dx, dy) in [(0, 0), (1_500, -700)] {
                let start = [x as i32, y as i32, (hi[2] + 10) as i32];
                let end = [(x + dx) as i32, (y + dy) as i32, (lo[2] - 10) as i32];
                let full = uc_rules::contact::sweep(pack, Layer::Deck, uc_rules::contact::Shape::Ray, start, end, &states);
                let lo_q = [0, 1, 2].map(|k| i64::from(start[k].min(end[k])));
                let hi_q = [0, 1, 2].map(|k| i64::from(start[k].max(end[k])));
                let mut keys = Vec::new();
                f.section.query(pack, lo_q, hi_q, &mut keys);
                // A section of the candidates only: every object keeps its index; it holds the candidate triangles of the
                // endpoint its aperture's state selects, in triangle order, remembered for the mapping back.
                let mut sub = empty.clone();
                let mut index: Vec<Vec<usize>> = vec![Vec::new(); pack.objects.len()];
                for (oi, o) in pack.objects.iter().enumerate() {
                    let open = o.aperture.and_then(|a| uc_rules::contact::aperture_open(pack, a as usize, &states)) == Some(true)
                        && o.open_triangles.is_some();
                    let source = if open { o.open_triangles.as_ref().unwrap() } else { &o.triangles };
                    let picked: Vec<usize> = keys
                        .iter()
                        .filter(|k| k.object as usize == oi && k.endpoint == u8::from(open))
                        .map(|k| k.triangle as usize)
                        .collect();
                    let tris = picked.iter().map(|&t| source[t]).collect::<Vec<_>>();
                    index[oi] = picked;
                    sub.objects.push(uc_pack::Object { id: o.id.clone(), layer: o.layer, triangles: tris, aperture: None, open_triangles: None });
                }
                let broad = uc_rules::contact::sweep(&sub, Layer::Deck, uc_rules::contact::Shape::Ray, start, end, &[])
                    .map(|h| uc_rules::contact::Hit { triangle: index[h.object][h.triangle], ..h });
                assert_eq!(broad, full, "the ray {start:?} → {end:?}");
                count += 1;
            }
        }
    }
    count
}
