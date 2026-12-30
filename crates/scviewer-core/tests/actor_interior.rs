//! WP-F8 PR 1's archive test (§3.5, §10 PR 1), on LIVE `4.10.201.48085` (ignored: reads the P4k and the prepared packs):
//! `cargo test -p scviewer-core --test actor_interior -- --ignored --nocapture`. Prepared packs are read from
//! `$UC_CONTENT_DIR` (default `<repo>/game/Content`).
//!
//! Every §3.1 value of `Player` (the five selected rows' GUIDs included) against the brief and the records read
//! independently; the grids of the C2, the Golem and the Gladius; the environment grids of the scenario hangars, equal to
//! the route's world frames where the route binds them; the prepared packs' contact sections against §3.4's extents and
//! triangle counts, with the walker index bound; and the `interior` writer's report for the C2, the Golem, the Gladius
//! and every scenario hangar (every aperture's role, ticks, playable ends, lock, start, close mode and origin with each
//! qualifying rig's calls — options, scope components, outcomes, ends —, the bind-pose deviation of a record-less door,
//! every runtime door interaction and the row it lands on (the role sweep), checked in both directions against an
//! independent minimal `CollectDoors` over the decomposed package (`runtime_doors`; review round 3, Astra finding 13), every rig shared by two doors, every lift
//! with its stops, gate, landing doors, gateways, waits, carriage and call sources, every sensor with its box and
//! rotation, every door link and dropped link, every ladder clip and seat action with the clip it came from).
use scviewer_core::{actor_data, interior_data};
use serde_json::Value as J;
use std::path::{Path, PathBuf};
use uc_pack::actor::{CROUCH, LADDER, SEATED, STAND, STAND_ARMED, STANCES};
use uc_pack::{Body, Bundle};

fn root() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR")).join("../..")
}
fn content() -> PathBuf {
    std::env::var_os("UC_CONTENT_DIR").map(PathBuf::from).unwrap_or_else(|| root().join("game/Content"))
}
fn session() -> scviewer_core::Session {
    let cache = std::env::var_os("UC_CACHE_DIR").map(PathBuf::from).unwrap_or_else(|| root().join("cache"));
    scviewer_core::Session::open(None, Some(&cache)).unwrap()
}

/// §3.1: every value the brief lists for `Player`, extracted and checked against the brief's numbers; the selected rows
/// by GUID; the records read again independently for the speeds and the physics block.
#[test]
#[ignore = "reads the LIVE P4k"]
fn the_players_actor_section() {
    let s = session();
    let (a, sel) = actor_data::actor_with_selection(&s, "Player").unwrap();
    for (k, (name, id)) in sel.dimensions.iter().enumerate() {
        let st = &a.stances[k];
        println!(
            "{:<10} {name} {id}: size {:?} µm, hc {} µm, eps {} µm, spread {:?} µm, axis {:?} ppm, pivot {:?} µm, view {:?} µm, leg gap {:?} µm",
            STANCES[k], st.size_um, st.height_collider_um, st.ground_contact_eps_um, st.ground_trace_spread_um, st.capsule_axis_ppm, st.pivot_um, st.view_offset_um, st.leg_gap_um()
        );
    }
    for (name, id) in &sel.speeds {
        println!("speeds {name} {id}");
    }
    println!("speeds µm/s {:?}; modifiers ppm {:?}", a.speeds_um_s, a.modifiers_ppm);
    println!(
        "inertia {} / {} ppm/s, air {} / {}, climb/fall/slide {}/{}/{} µdeg, mass {} g, maxVelGround {} µm/s, timeImpulseRecover {} µs, jump {} µm use {}, gait {} ({})",
        a.inertia_ppm, a.inertia_accel_ppm, a.air_control_ppm, a.air_resistance_ppm, a.max_climb_angle_udeg, a.min_fall_angle_udeg,
        a.min_slide_angle_udeg, a.mass_g, a.max_vel_ground_um_s, a.time_impulse_recover_us, a.jump_height_um, a.use_jump, a.default_gait,
        uc_pack::actor::GAITS[usize::from(a.default_gait)]
    );
    // The selected rows (§3.1's table, by GUID prefix).
    let prefixes = ["e18854d2", "7dc2f78d", "c1d8b755", "60112033", "b90b070f"];
    for (k, p) in prefixes.iter().enumerate() {
        assert!(sel.dimensions[k].1.starts_with(p), "{}: {:?}", STANCES[k], sel.dimensions[k]);
    }
    assert!(sel.speeds[0].1.starts_with("754c284f") && sel.speeds[1].1.starts_with("242e7494"), "{:?}", sel.speeds);
    // The values.
    let st = &a.stances;
    assert_eq!((st[STAND].size_um, st[STAND].height_collider_um), ([360_000, 360_000, 150_000], 1_100_000));
    assert_eq!((st[STAND].ground_contact_eps_um, st[STAND].ground_trace_spread_um, st[STAND].capsule_axis_ppm), (10_000, [250_000; 2], [0, 0, 1_000_000]));
    assert_eq!((st[STAND].pivot_um, st[STAND].view_offset_um), ([0; 3], [150_000, 0, 1_690_000]));
    assert_eq!((st[CROUCH].size_um, st[CROUCH].height_collider_um), ([370_000, 410_000, 50_000], 770_000));
    assert_eq!((st[CROUCH].pivot_um, st[CROUCH].view_offset_um), ([150_000, 100_000, 0], [350_000, 0, 1_000_000]));
    assert_eq!((st[STAND_ARMED].size_um, st[STAND_ARMED].height_collider_um), ([360_000, 360_000, 150_000], 1_050_000));
    assert_eq!((st[LADDER].size_um, st[LADDER].height_collider_um), ([390_000, 410_000, 150_000], 1_050_000));
    assert_eq!((st[SEATED].size_um, st[SEATED].height_collider_um), ([330_000, 330_000, 150_000], 1_200_000));
    assert_eq!((st[STAND].leg_gap_um(), st[CROUCH].leg_gap_um()), (Some(590_000), Some(350_000)));
    assert_eq!(a.speeds_um_s[0], [900_000, 1_400_000, 2_250_000, 3_400_000, 5_580_000, 7_200_000, 3_400_000]);
    assert_eq!(a.speeds_um_s[1], [900_000, 2_100_000, 2_300_000, 0, 2_300_000, 0, 2_300_000]);
    assert_eq!(a.modifiers_ppm, [[750_000, 750_000, 750_000, 0], [700_000, 1_000_000, 700_000, 0]]);
    assert_eq!((a.inertia_ppm, a.inertia_accel_ppm, a.air_control_ppm, a.air_resistance_ppm), (50_000_000, 50_000_000, 0, 0));
    assert_eq!((a.max_climb_angle_udeg, a.min_fall_angle_udeg, a.min_slide_angle_udeg), (50_000_000, 50_000_000, 75_000_000));
    assert_eq!((a.mass_g, a.max_vel_ground_um_s, a.time_impulse_recover_us), (110_000, 32_000_000, 1_000_000));
    assert_eq!((a.jump_height_um, a.use_jump, a.default_gait), (500_000, true, 4));
    // The admission rules hold for the real data (§3.4: slope 114 mm ≤ 295 / 175 mm, clearance 610.6 / 462.8 mm).
    uc_rules::interior::actor(&a).unwrap();
    uc_rules::interior::cross_section(&a, &[]).unwrap();
    let theta = 50f64.to_radians();
    for k in [STAND, CROUCH] {
        let (g, r) = (f64::from(st[k].leg_gap_um().unwrap()), f64::from(st[k].radius_um()));
        println!(
            "{}: slope rule {:.1} µm ≤ {:.1} µm; clearance {:.1} µm ≥ {:.1} µm",
            STANCES[k],
            125_000.0 * theta.sin() * theta.tan(),
            g / 2.0,
            (g + r) * theta.cos(),
            r + 2_000.0
        );
    }
    // Independently: the class's physics block, read again here.
    let class = s.datacore_record("EntityClassDefinition.Player").unwrap();
    let phys = &class["Components"].as_array().unwrap().iter().find(|c| c["__type"] == "SSCActorPhysicsControllerComponentParams").unwrap()["physType"];
    assert_eq!(phys["maxClimbAngle"].as_f64(), Some(50.0));
    assert_eq!(phys["inertia"].as_f64(), Some(50.0));
    // The section encodes and decodes, and its pack is what `actor-pack Player` writes.
    let pack = actor_data::export_pack(&s, "Player").unwrap();
    let (back, digest) = Bundle::decode(&pack.encode().unwrap()).unwrap();
    assert_eq!(back, pack);
    println!("actor pack digest {digest}");
}

/// §3.2's grid row for the vehicles: the C2 (0, 0, −9.81) m/s², not inheriting; the Golem's and the Gladius's printed.
#[test]
#[ignore = "reads the LIVE P4k"]
fn the_vehicle_grids() {
    let s = session();
    for hull in ["CRUS_Starlifter_C2", "DRAK_Golem", "AEGS_Gladius"] {
        let r = s.datacore_record(&format!("EntityClassDefinition.{hull}")).unwrap();
        let g = interior_data::vehicle_grid(&r).unwrap();
        println!("{hull}: grid gravity {:?} µm/s², inherit {}", g.gravity_um_s2, g.inherit);
        if hull == "CRUS_Starlifter_C2" {
            assert_eq!((g.gravity_um_s2, g.inherit), ([0, 0, -9_810_000], false));
        }
    }
}

fn definition(name: &str) -> J {
    serde_json::from_str(&std::fs::read_to_string(root().join(format!("game/Config/Scenarios/{name}.json"))).unwrap()).unwrap()
}

/// §3.2 (finding r3-3): the environment grids of `c2_hangar`'s hangar and both route hangars — −9.81 m/s² along −Z, the
/// whole frame, not inheriting — and for the route, equal to the prepared world section's frames that bind them.
#[test]
#[ignore = "reads the LIVE P4k and the prepared phase1_route world pack"]
fn the_environment_grids_equal_the_route_world_frames() {
    let s = session();
    let mut sources: Vec<String> = Vec::new();
    for scenario in ["c2_hangar", "golem_showcase"] {
        sources.push(definition(scenario)["environment"].as_str().unwrap().to_owned());
    }
    let route = definition("phase1_route");
    let route_envs: Vec<String> = route["environments"].as_array().unwrap().iter().map(|e| e.as_str().map(str::to_owned).unwrap_or_else(|| e["source"].as_str().unwrap().to_owned())).collect();
    sources.extend(route_envs.iter().cloned());
    let world = std::fs::read(content().join("SCPacks/phase1_route/world.ucpack")).ok().map(|b| Bundle::decode(&b).unwrap().0);
    for src in &sources {
        let g = interior_data::environment_grid(&s, src).unwrap();
        println!("{src}: {g:?}");
        if let Some(g) = &g {
            assert_eq!(g.gravity_um_s2, [0, 0, -9_810_000], "{src}");
            assert!(!g.inherit && g.extent.is_none(), "{src}");
        }
        if let (Some(w), true) = (&world, route_envs.contains(src)) {
            let w = w.sections.iter().find_map(|x| match &x.body {
                Body::World(w) => Some(w),
                _ => None,
            });
            let frame = w.unwrap().frames.iter().find(|f| f.environment.as_deref().is_some_and(|e| scviewer_core::world_pack::same_container(e, src)));
            if let Some(f) = frame {
                assert!(uc_rules::interior::same_grid(f.grid.as_ref(), g.as_ref()), "{src}: the route frame's grid {:?} and the interior grid {g:?}", f.grid);
                println!("  equal to world frame {}'s grid", uc_pack::world::path_id(&f.path));
            }
        }
    }
}

/// §3.4's measured table, re-measured on the prepared packs (review round 3, Astra finding 15): every pack the recorded
/// scenarios name is required, with exactly its sections; per contact section its triangles (both aperture endpoints)
/// equal to the table (implementation note i12's figures), its largest coordinate and walker-index bytes, admitted
/// within the extents and counts; and the recorded bundles' forest bound `20 N + 32 T` (§4.5: `T` the
/// non-empty trees, per vehicle section the section's, its grid's and one per lift carriage, per environment section
/// two), at most the 104.1 MB the brief states.
#[test]
#[ignore = "reads the prepared packs under SCPacks/"]
fn the_prepared_packs_are_within_the_admission_bounds() {
    use scviewer_core::scenario_verify::Record;
    use uc_pack::Kind;
    // §3.4's table: per contact section id, its triangles with both endpoints.
    let table = [
        ("CRUS_Starlifter_C2", 71_293),
        ("DRAK_Golem", 12_362),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_xltop_001.socpak", 365_470),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_smltop_001.socpak", 113_430),
        ("Data/ObjectContainers/PU/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak", 4_731_067),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_xltop_001_lorville.socpak", 256_976),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_lrgfrnt_001_rest_occu.socpak", 131_604),
    ];
    let triangles = |p: &uc_pack::Pack| -> usize { p.objects.iter().map(|o| o.triangles.len() + o.open_triangles.as_ref().map_or(0, Vec::len)).sum() };
    let decode = |rel: &str| -> Bundle {
        let path = content().join(rel);
        let bytes = std::fs::read(&path).unwrap_or_else(|e| panic!("{}: {e} (the recorded pack is required)", path.display()));
        Bundle::decode(&bytes).unwrap().0
    };
    for scenario in ["c2_hangar", "golem_showcase", "phase1_route", "phase1_clearance"] {
        let file = content().join("SCPrepared").join(format!("{scenario}.json"));
        let text = std::fs::read_to_string(&file).unwrap_or_else(|e| panic!("{}: {e} (the recorded scenario is required)", file.display()));
        let record: Record = serde_json::from_str(&text).unwrap();
        let mut inputs: Vec<(String, &[Kind])> = vec![];
        inputs.extend(record.environments.iter().map(|e| (e.pack.clone(), &[Kind::Environment, Kind::Interior][..])));
        inputs.extend(record.vehicles.iter().map(|v| (v.pack.clone(), &[Kind::Vehicle, Kind::Flight, Kind::Quantum, Kind::Landing, Kind::Interior][..])));
        inputs.extend(record.actor.iter().map(|a| (a.pack.clone(), &[Kind::Actor][..])));
        for (rel, kinds) in &inputs {
            let bundle = decode(rel);
            let mut got: Vec<Kind> = bundle.sections.iter().map(|s| s.body.kind()).collect();
            let mut want = kinds.to_vec();
            got.sort();
            want.sort();
            assert_eq!(got, want, "{scenario} {rel}: its sections");
            for s in &bundle.sections {
                let Some(pack) = s.body.contact() else { continue };
                let (n, open) = (triangles(pack), pack.objects.iter().map(|o| o.open_triangles.as_ref().map_or(0, Vec::len)).sum::<usize>());
                let largest = pack.objects.iter().flat_map(|o| o.triangles.iter().chain(o.open_triangles.iter().flatten())).flatten().flatten().map(|v| v.unsigned_abs()).max().unwrap_or(0);
                println!(
                    "{scenario} {rel} {} {}: {} + {open} triangles, largest {:.1} m, {} apertures, walker index {:.2} MB",
                    s.body.kind().name(), s.id, n - open, f64::from(largest) / 1000.0, pack.apertures.len(), (20 * n) as f64 / 1e6
                );
                let want = table.iter().find(|(id, _)| *id == s.id).unwrap_or_else(|| panic!("{} is not in §3.4's table", s.id)).1;
                assert_eq!(n, want, "{scenario} {rel} {}: §3.4's table", s.id);
            }
            let migrated = uc_rules::interior::with_inert_interiors(bundle);
            uc_rules::interior::admit(&migrated).unwrap_or_else(|e| panic!("{scenario} {rel}: {e}"));
        }
        let b = record.bundle.as_ref().unwrap_or_else(|| panic!("{scenario}: the record names no bundle"));
        let bundle = decode(&b.pack);
        if scenario == "phase1_route" || scenario == "phase1_clearance" {
            let mut n = 0usize;
            let mut trees = 0usize;
            // i34: each section's decode table, `8 (O_s + 1) + 4 ⌈N_s ÷ 16⌉` bytes, from its own counts.
            let mut tables = 0usize;
            for s in &bundle.sections {
                if let Some(pack) = s.body.contact() {
                    n += triangles(pack);
                    tables += 8 * (pack.objects.len() + 1) + 4 * triangles(pack).div_ceil(16);
                    let grid = pack.objects.iter().any(|o| o.layer == uc_pack::Layer::Grid && !o.triangles.is_empty());
                    let rest = pack.objects.iter().any(|o| o.layer != uc_pack::Layer::Grid && !o.triangles.is_empty());
                    trees += usize::from(grid) + usize::from(rest);
                }
                if let Body::Interior(i) = &s.body {
                    trees += i.lifts.iter().filter(|l| !l.carriage.is_empty()).count();
                }
            }
            let forest = 20 * n + 32 * trees;
            println!("{scenario} bundle: N = {n} contact triangles, T = {trees} trees, forest 20 N + 32 T = {forest} bytes ({:.1} MB)", forest as f64 / 1e6);
            // WP-F8 implementation note i29: phase1_route is the Golem's flight (the C2 left for phase1_clearance).
            let want = if scenario == "phase1_route" { 5_132_009 } else { 5_203_302 };
            assert_eq!(n, want, "{scenario}: §3.4's bundle total");
            assert!(forest <= 104_100_000, "{forest} bytes exceed the 104.1 MB of §4.5");
            // The index-build gate (§10): the walker forests built as the session builds them, their bytes within the
            // bound and the build time reported.
            let start = std::time::Instant::now();
            let mut built = 0usize;
            let sections: Vec<&uc_pack::Section> = bundle.sections.iter().collect();
            for (k, s) in sections.iter().enumerate() {
                let Some(pack) = s.body.contact() else { continue };
                let interior = sections.iter().skip(k + 1).find_map(|t| match &t.body {
                    Body::Interior(i) if t.id == s.id => Some(i),
                    _ => None,
                });
                let forest = match (s.body.kind(), interior) {
                    (Kind::Vehicle, Some(i)) => {
                        let si = uc_rules::aboard::ShipInterior::new(pack, i);
                        uc_rules::broad::Forest::build(pack, &si.carriage_of, si.lifts.len())
                    }
                    _ => uc_rules::broad::Forest::build(pack, &[], 0),
                };
                built += forest.bytes();
            }
            let bound = forest + tables;
            println!(
                "{scenario} walker index: {built} bytes built in {:.2} s, against 20 N + 32 T + the decode tables {tables} = {bound}",
                start.elapsed().as_secs_f64()
            );
            assert!(built <= bound, "{built} bytes exceed 20 N + 32 T + tables = {bound} (Astra r3 of PR #107, finding 19)");
        }
    }
}

/// One source's `interior` section with the writer's report (§3.5's printouts), every line printed.
fn report(s: &scviewer_core::Session, src: &str) -> (uc_pack::interior::Interior, Vec<String>) {
    let (i, lines) = interior_data::interior_report(s, src).unwrap_or_else(|e| panic!("{src}: {e:#}"));
    println!("==== {src}");
    for l in &lines {
        println!("{l}");
    }
    (i, lines)
}
/// The role sweep (findings r14-1, r16-6): every runtime door interaction (`CollectDoors` over the clip catalog) lands
/// on a `door` row, and every `door` row has one.
fn every_runtime_door_is_a_door_row(src: &str, rows: &[uc_pack::interior::ApertureRow], lines: &[String]) {
    for l in lines.iter().filter(|l| l.starts_with("runtime door ")) {
        if l.ends_with("aperture=none") {
            // An environment rig's second door fragment, which no row holds: listed, its doors `other` (note i16).
            let rig = l.split(" rig=").nth(1).unwrap().split(" fragment=").next().unwrap();
            let fragment = l.split(" fragment=").nth(1).unwrap().split(" joint=").next().unwrap();
            let listed = format!("rig {rig}: the runtime's door interaction for fragment {fragment} ");
            assert!(
                lines.iter().any(|u| u.starts_with("unrepresentable") && u.contains(&listed)),
                "{src}: a runtime door without a door row: {l}"
            );
            continue;
        }
        let a: usize = l.split("aperture=").nth(1).unwrap().split(' ').next().unwrap().parse().unwrap();
        // An environment door one row cannot represent is written `other` and reported (implementation note i15).
        let id = l.split(" (").last().unwrap().trim_end_matches(')');
        if rows[a].role == uc_pack::interior::role::OTHER
            && lines.iter().any(|u| u.starts_with("unrepresentable") && u.contains(&format!("): {id}: ")))
        {
            continue;
        }
        assert_eq!(rows[a].role, uc_pack::interior::role::DOOR, "{src}: {l}");
    }
    for (a, row) in rows.iter().enumerate() {
        if row.role == uc_pack::interior::role::DOOR {
            assert!(lines.iter().any(|l| l.starts_with("runtime door ") && l.contains(&format!("aperture={a} "))), "{src}: door row {a} without a runtime door");
        }
    }
}

/// §3.2 on the real vehicles: the C2's grid, lift (stops, rest, gate, landing doors, gateway closed on arrival at 1 and
/// 2, waits, carriage AABB, call sources), sensors, door links (the front hatch to the front doors and ramp), ladder
/// (7.25 m, right exit only, `approachAngleAtTop` 0, the climb loop's rise) and seats; the Golem's entry door a `door`
/// (finding r14-1) with its timings and origin; the Gladius packed and measured; the role sweep on each.
#[test]
#[ignore = "reads the LIVE P4k"]
fn the_vehicle_interiors() {
    use uc_pack::interior::{playable, role};
    let s = session();
    let (c2, lines) = report(&s, "CRUS_Starlifter_C2");
    every_runtime_door_is_a_door_row("C2", &c2.apertures, &lines);
    the_oracle_agrees("CRUS_Starlifter_C2", &s, &lines);
    assert_eq!(c2.grid.unwrap().gravity_um_s2, [0, 0, -9_810_000]);
    assert_eq!(c2.lifts.len(), 1);
    let lift = &c2.lifts[0];
    assert_eq!((lift.max_speed_um_s, lift.easing_distance_um), (3_500_000, 5_100_000));
    assert_eq!((lift.open_wait_ticks, lift.queue_wait_ticks, lift.idling_ticks), (240, 300, 7_200));
    assert_eq!((lift.stops.len(), lift.rest), (3, 1));
    assert_eq!(lift.gates.len(), 1, "{lift:?}");
    assert_eq!(lift.stops.iter().map(|s| s.landing_doors.len()).collect::<Vec<_>>(), [0, 1, 1]);
    assert_eq!(lift.gateways.len(), 1, "the belly hatch");
    assert_eq!(lift.gateways[0].arrived, 0b110, "closed on arrival at 1 and 2");
    assert!(lift.sources.iter().filter(|s| s.stop == 0 && s.verbs.iter().any(|v| v.verb == 1)).count() >= 2, "{:?}", lift.sources);
    for a in lift.gates.iter().chain(lift.stops.iter().flat_map(|s| &s.landing_doors)).chain(lift.gateways.iter().map(|g| &g.aperture)) {
        assert_eq!((c2.apertures[*a as usize].role, c2.apertures[*a as usize].playable), (role::DOOR, playable::BOTH));
    }
    assert_eq!(c2.sensors.len(), 8);
    assert_eq!(c2.links.len(), 6, "{:?}", c2.links);
    assert_eq!(c2.ladders.len(), 1);
    let l = &c2.ladders[0];
    assert_eq!((l.height_um, l.auto_mountable, l.exit_back, l.exit_left, l.exit_right, l.top.approach_angle_udeg), (7_250_000, true, false, false, true, 0));
    println!("C2 ladder: climb rise {} µm over {} ppm rungs; clips {:?}", l.climb_rise_um, l.travel_ppm, l.clips);
    assert!(!c2.seats.is_empty());
    let (golem, lines) = report(&s, "DRAK_Golem");
    every_runtime_door_is_a_door_row("Golem", &golem.apertures, &lines);
    the_oracle_agrees("DRAK_Golem", &s, &lines);
    // The personal storage door poses no collision: completion 0, playback 66 ticks each way (review round 3, Astra
    // finding 1; its clip is 33 frames at 30 fps).
    let storage = lines.iter().find(|l| l.starts_with("aperture ") && l.contains("/personal_storage_door door")).expect("the personal storage door");
    let a: usize = storage.split(' ').nth(1).unwrap().parse().unwrap();
    let row = &golem.apertures[a];
    assert_eq!((row.open_ticks, row.open_play_ticks, row.close_ticks, row.close_play_ticks), (0, 66, 0, 66), "{storage}");
    let entry = lines.iter().find(|l| l.contains("/entry_door door")).expect("the Golem's entry door is a door (finding r14-1)");
    println!("Golem entry door: {entry}");
    assert!(golem.lifts.is_empty() && golem.sensors.is_empty());
    // The Gladius: its pilot seat's Select fragment is authored and plays nothing: one tick (implementation note i11).
    let (gladius, lines) = report(&s, "AEGS_Gladius");
    every_runtime_door_is_a_door_row("Gladius", &gladius.apertures, &lines);
    the_oracle_agrees("AEGS_Gladius", &s, &lines);
    assert_eq!(gladius.seats.len(), 1, "the pilot's");
    let seat = &gladius.seats[0];
    assert_eq!(seat.select_ticks, 1, "{seat:?}");
    assert!([seat.enter_ticks, seat.deselect_ticks, seat.exit_ticks].iter().all(|t| *t > 1), "{seat:?}");
    for (name, i) in [("C2", &c2), ("Golem", &golem), ("Gladius", &gladius)] {
        println!("{name}: {}", i.summary());
    }
}

/// §3.2 on the scenarios' hangars: their grids and aperture rows, and the role sweep.
#[test]
#[ignore = "reads the LIVE P4k"]
fn the_hangar_interiors() {
    let s = session();
    let mut sources: Vec<String> = Vec::new();
    for scenario in ["c2_hangar", "golem_showcase"] {
        sources.push(definition(scenario)["environment"].as_str().unwrap().to_owned());
    }
    let route = definition("phase1_route");
    for e in route["environments"].as_array().unwrap() {
        sources.push(e.as_str().map(str::to_owned).unwrap_or_else(|| e["source"].as_str().unwrap().to_owned()));
    }
    for src in &sources {
        let (i, lines) = report(&s, src);
        every_runtime_door_is_a_door_row(src, &i.apertures, &lines);
        the_oracle_agrees(src, &s, &lines);
        println!("{src}: {}", i.summary());
    }
}

/// An independent, deliberately minimal `ASCVehicle::CollectDoors` (`SCExploration.cpp:121`) over the decomposed package,
/// sharing no code with the writer (review round 3, Astra finding 13): the package read from the session, then
/// [`oracle_doors`].
fn runtime_doors(s: &scviewer_core::Session, src: &str) -> std::collections::BTreeSet<(String, String)> {
    use std::collections::BTreeMap;
    let mut options = scviewer_core::DecomposedOptions::default();
    options.geometry.materials = scviewer_core::Materials::None;
    options.geometry.lights = false;
    let bytes = if src.to_ascii_lowercase().ends_with(".socpak") {
        s.export_environment_decomposed_mem_cached(src, &options, None).unwrap().value
    } else {
        s.export_entity_decomposed_mem(src, &options, None).unwrap()
    };
    let mut files: BTreeMap<String, Vec<u8>> = BTreeMap::new();
    for e in tar::Archive::new(bytes.as_slice()).entries().unwrap() {
        let mut e = e.unwrap();
        let path = e.path().unwrap().to_string_lossy().replace('\\', "/");
        let mut data = vec![];
        std::io::Read::read_to_end(&mut e, &mut data).unwrap();
        files.insert(path, data);
    }
    let scene_path = files.keys().find(|p| p.ends_with("/scene.json")).unwrap().clone();
    let prefix = scene_path.trim_end_matches("scene.json").to_owned();
    let scene: J = serde_json::from_slice(&files[&scene_path]).unwrap();
    oracle_doors(&scene, &|p: &str| files.get(p).or_else(|| files.get(&format!("{prefix}{p}"))).map(Vec::as_slice))
}
/// The oracle over a scene and its files: the clips the importer reads (a whole `fps` in [1, 1000], `frame_count` in
/// [0, 100000]); each clip's binding to an instance's mesh as `DeriveBinding` derives it (`SCAnimImporter.cpp:157`: per
/// animated node — an identically named ancestor's alias is not — the sidecar bucket `0x%X` of its name's CRC32, the
/// variant `ProvenanceScore` ranks first, ties to the smaller `path/name`; a selected variant with neither channel gives
/// no track, and one whose values, key times or source timing fail discards the whole binding: review round 4, Astra
/// finding 5 and Kimi finding 3), of the clips that are for the part (`FSCImportedClip::IsFor`, with the ports and the
/// items that `FSCAnimImporter::Read` gives a clip); a rig per instance some clip binds; each fragment of each clip a door
/// when a bound rig's door record matches it (its transition tag alone, or its open tag on a rig that closes) or else by
/// the Mannequin `Open` tag on a rig that closes, and then by the joint stage. A rig closes when a clip that is for it has
/// the fragment's close tag, or when the game sets the time of its open clip's layer itself (of the rules that choose the
/// open clip only the weight is here, not the contexts, the aliases or a part's own clips before the vehicle's). The set
/// of `(rig id, fragment)` with the fragment lower-cased (an FName).
fn oracle_doors<'f>(scene: &J, file: &dyn Fn(&str) -> Option<&'f [u8]>) -> std::collections::BTreeSet<(String, String)> {
    use std::collections::BTreeSet;
    let crc = |name: &str| {
        let mut c = !0u32;
        for b in name.bytes() {
            c ^= u32::from(b);
            for _ in 0..8 {
                c = (c >> 1) ^ if c & 1 == 1 { 0xedb8_8320 } else { 0 };
            }
        }
        format!("0x{:X}", !c)
    };
    let arr = |v: &J| v.as_array().cloned().unwrap_or_default();
    let timing = |o: &J| -> Option<(f64, f64)> {
        let (fps, frames) = (o["fps"].as_f64()?, o["frame_count"].as_f64()?);
        ((1. ..=1000.).contains(&fps) && fps.fract() == 0. && (0. ..=100_000.).contains(&frames)).then_some((fps, frames.ceil()))
    };
    let root = scene["root_entity"]["entity_name"].as_str().unwrap();
    // `FSCImportedClip::SameOwner`: ignoring case, slashes and a leading `Data/`.
    let same_owner = |a: &str, b: &str| {
        let path = |p: &str| {
            let p = p.replace('\\', "/").to_ascii_lowercase();
            p.strip_prefix("data/").map(str::to_owned).unwrap_or(p)
        };
        path(a) == path(b)
    };
    // `SCCargoRecords::PortKey` of a path of named segments; none for any other shape.
    let port = |path: &J| -> Option<String> {
        let segments: Vec<&str> = path.as_array()?.iter().map(|s| s.as_str().filter(|s| !s.is_empty() && !s.contains('/'))).collect::<Option<_>>()?;
        (!segments.is_empty()).then(|| segments.join("/").to_ascii_lowercase())
    };
    struct Clip {
        fragments: Vec<J>,
        side: J,
        /// The parts it is for, by port and by owner; both empty: the vehicle's, for every part.
        ports: Vec<String>,
        items: Vec<String>,
    }
    let mut clips: Vec<Clip> = vec![];
    for c in arr(&scene["root_entity"]["animations"]) {
        let Some(side) = c["sidecar"].as_str().and_then(file) else { continue };
        let side: J = serde_json::from_slice(side).unwrap();
        if timing(&side).is_none() {
            continue;
        }
        let owner = side["owner_entity"].as_str().unwrap_or(root);
        let items = match side["receiver_entities"].as_array() {
            Some(parts) => parts.iter().filter_map(J::as_str).map(str::to_owned).collect(),
            None if owner.is_empty() || same_owner(owner, root) => vec![],
            None => vec![owner.to_owned()],
        };
        // A clip whose receiving ports cannot be read is not imported.
        let ports = match side.get("receiver_port_paths") {
            None => vec![],
            Some(paths) => match arr(paths).iter().map(port).collect::<Option<Vec<_>>>() {
                Some(ports) if !ports.is_empty() => ports,
                _ => continue,
            },
        };
        let fragments = if side["fragments"].is_array() { arr(&side["fragments"]) } else { arr(&c["fragments"]) };
        // An option that no scope of its controller chooses, or only in a state of the running game, is not imported.
        let chosen = |f: &J| f.is_object() && f["scopes"].as_array().is_none_or(|s| !s.is_empty()) && arr(&f["when_tags"]).is_empty();
        clips.push(Clip { fragments: fragments.into_iter().filter(chosen).collect(), side, ports, items });
    }
    let is_for = |c: &Clip, owner: &str, port: &Option<String>| {
        if !c.ports.is_empty() {
            return port.as_ref().is_some_and(|p| c.ports.contains(p));
        }
        c.items.is_empty() || c.items.iter().any(|item| same_owner(item, owner))
    };
    let tokens = |p: &str| -> BTreeSet<String> {
        p.to_ascii_lowercase().split(|c: char| !c.is_ascii_alphanumeric()).filter(|t| !t.is_empty()).map(str::to_owned).collect()
    };
    let score = |node: &str, mesh: &str, v: &J| -> i64 {
        let (a, b) = (tokens(mesh), tokens(v["source_skeleton_path"].as_str().unwrap_or_default()));
        let named = if v["source_node_name"].as_str().unwrap_or_default().eq_ignore_ascii_case(node) { 1000 } else { 0 };
        let sided = ["front", "rear", "back", "left", "right"].iter().filter(|d| a.contains(**d) != b.contains(**d)).count() as i64;
        named + 4 * a.intersection(&b).count() as i64 - 20 * sided
    };
    // `Validate`: values of `size` finite numbers (a quaternion not near zero), times as many and non-decreasing from 0.
    let valid = |values: &[J], times: &[J], size: usize| -> bool {
        (times.is_empty() || times.len() == values.len())
            && values.iter().enumerate().try_fold(-1f64, |previous, (k, v)| {
                let a = v.as_array().filter(|a| a.len() == size)?;
                let n: Vec<f64> = a.iter().map(J::as_f64).collect::<Option<_>>()?;
                if n.iter().any(|x| !x.is_finite()) || (size == 4 && n.iter().map(|x| x * x).sum::<f64>() < 1e-8) {
                    return None;
                }
                let t = if times.is_empty() { k as f64 } else { times[k].as_f64()? };
                (t.is_finite() && t >= previous && t >= 0.).then_some(t)
            })
            .is_some()
    };
    // The nodes a clip's binding to a mesh keeps tracks for; none when the binding is discarded.
    let bound = |side: &J, animated: &[String], mesh: &str| -> Vec<String> {
        let sources = side.get("sources");
        if sources.is_some_and(|s| !s.is_array()) {
            return vec![];
        }
        let (clip_fps, clip_last) = timing(side).unwrap();
        let mut out = vec![];
        for node in animated {
            let Some(entry) = side["bones"].get(crc(node)) else { continue };
            let variants: Vec<J> = if entry.is_array() { arr(entry) } else { vec![entry.clone()] };
            let mut best: Option<(&J, i64, String)> = None;
            for v in variants.iter().filter(|v| v.is_object()) {
                let (s, k) = (score(node, mesh, v), format!("{}/{}", v["source_skeleton_path"].as_str().unwrap_or_default(), v["source_node_name"].as_str().unwrap_or_default()).to_ascii_lowercase());
                if best.as_ref().is_none_or(|(_, bs, bk)| s > *bs || (s == *bs && k < *bk)) {
                    best = Some((v, s, k));
                }
            }
            let Some((v, _, _)) = best else { continue };
            let (rot, pos, rt, pt) = (arr(&v["rotation"]), arr(&v["position"]), arr(&v["rotation_time"]), arr(&v["position_time"]));
            let hr = v["has_rotation"].as_bool().unwrap_or(true) && !rot.is_empty();
            let hp = v["has_position"].as_bool().unwrap_or(true) && !pos.is_empty();
            if !hr && !hp {
                continue;
            }
            if !valid(&rot, &rt, 4) || !valid(&pos, &pt, 3) {
                return vec![];
            }
            let (fps, own) = match sources {
                None => (clip_fps, clip_last),
                Some(list) => {
                    let Some(t) = v["source"].as_f64().filter(|i| i.fract() == 0. && *i >= 0.).and_then(|i| list.get(i as usize)).filter(|s| s.is_object()).and_then(timing)
                    else {
                        return vec![];
                    };
                    t
                }
            };
            let last = |values: &[J], times: &[J]| if values.is_empty() { 0. } else { times.last().and_then(J::as_f64).unwrap_or((values.len() - 1) as f64) };
            if last(&rot, &rt).max(last(&pos, &pt)) > own || own * clip_fps > clip_last * fps {
                return vec![];
            }
            out.push(node.clone());
        }
        out
    };
    // The instances, ids as the writer names them (the root, children, each container's placements), each with what its rig
    // goes by (`USCRigComponent::OwnerEntity`): a placement by its geometry, any other part by its entity.
    let mut instances: Vec<(String, &str, J)> = vec![(root.to_owned(), "entity_name", scene["root_entity"].clone())];
    for (i, c) in arr(&scene["children"]).into_iter().enumerate() {
        instances.push((format!("child/{i}:{}", c["entity_name"].as_str().unwrap_or_default()), "entity_name", c));
    }
    for (i, k) in arr(&scene["interiors"]).into_iter().enumerate() {
        for (j, p) in arr(&k["placements"]).into_iter().enumerate() {
            let label = p["entity_name"].as_str().or(p["mesh_asset"].as_str()).unwrap_or_default().to_owned();
            instances.push((format!("interior/{i}:{}/{j}:{label}", k["name"].as_str().unwrap_or_default()), "cgf_path", p));
        }
    }
    struct Rig {
        id: String,
        nodes: Vec<String>,
        door: Option<J>,
        /// Per clip, the nodes its binding keeps tracks for; none for a clip that is not for the part.
        tracks: Vec<Vec<String>>,
        /// The clips that are for the part, whatever they bind.
        own: Vec<bool>,
    }
    let mut rigs: Vec<Rig> = vec![];
    for (id, owner, record) in instances {
        let Some(mesh) = record["mesh_asset"].as_str() else { continue };
        let Some(glb) = file(mesh) else { continue };
        let doc = gltf::Gltf::from_slice(glb).unwrap();
        let (mut nodes, mut animated) = (vec![], vec![]);
        let mut stack: Vec<(gltf::Node, Vec<String>)> = doc.default_scene().or_else(|| doc.scenes().next()).unwrap().nodes().map(|n| (n, vec![])).collect();
        while let Some((n, ancestors)) = stack.pop() {
            let name = n.name().map(str::to_owned).unwrap_or_else(|| format!("node{}", n.index()));
            if !ancestors.iter().any(|a| a.eq_ignore_ascii_case(&name)) {
                animated.push(name.clone());
            }
            let mut below = ancestors.clone();
            below.push(name.clone());
            nodes.push(name);
            stack.extend(n.children().map(|c| (c, below.clone())));
        }
        let owner = record[owner].as_str().unwrap_or_default();
        let own: Vec<bool> = clips.iter().map(|c| is_for(c, owner, &port(&record["port_path"]))).collect();
        let tracks: Vec<Vec<String>> = clips.iter().zip(&own).map(|(c, own)| if *own { bound(&c.side, &animated, mesh) } else { vec![] }).collect();
        if tracks.iter().any(|t| !t.is_empty()) {
            rigs.push(Rig { id, nodes, door: record["door"].is_object().then(|| record["door"].clone()), tracks, own });
        }
    }
    let ci = |a: &str, b: &str| a.eq_ignore_ascii_case(b);
    let has_tag = |f: &J, tag: &str| !tag.is_empty() && arr(&f["frag_tags"]).iter().chain(arr(&f["tags"]).iter()).any(|t| t.as_str().is_some_and(|t| ci(t, tag)));
    let tagged = |c: &Clip, fragment: &str, tag: &str, timed: bool| {
        c.fragments.iter().any(|f| {
            f["fragment"].as_str().is_some_and(|x| ci(x, fragment))
                && has_tag(f, tag)
                && (!timed || f["option_weight"].as_f64().is_none_or(|w| w as f32 > 0.))
                && (!timed || arr(&f["procedurals"]).iter().any(|p| p["type"].as_str().is_some_and(|t| ci(t, "LayerManualUpdate"))))
        })
    };
    let closes = |r: &Rig, fragment: &str, open: &str, close: &str| {
        !close.is_empty()
            && clips.iter().enumerate().any(|(i, c)| (r.own[i] && tagged(c, fragment, close, false)) || (!r.tracks[i].is_empty() && tagged(c, fragment, open, true)))
    };
    let mut out = BTreeSet::new();
    for (index, clip) in clips.iter().enumerate() {
        for f in &clip.fragments {
            let fragment = f["fragment"].as_str().unwrap_or_default();
            let tag = |d: &J, k: &str| d[k].as_str().unwrap_or_default().to_owned();
            let data = rigs.iter().filter(|r| !r.tracks[index].is_empty()).any(|r| {
                let Some(d) = &r.door else { return false };
                let (transition, open) = (tag(d, "transition_tag"), tag(d, "open_tag"));
                if transition.is_empty() { has_tag(f, &open) && closes(r, fragment, &open, &tag(d, "close_tag")) } else { has_tag(f, &transition) }
            });
            if !data && !has_tag(f, "Open") {
                continue;
            }
            let joints: Vec<String> = arr(&f["procedurals"]).iter().filter_map(|p| p["params"]["AttachmentJoint"].as_str()).filter(|j| !j.is_empty()).map(str::to_owned).collect();
            for r in &rigs {
                let bound = &r.tracks[index];
                if bound.is_empty() || (!data && !closes(r, fragment, "Open", "Close")) {
                    continue;
                }
                let driven = if joints.is_empty() { bound.clone() } else { joints.clone() };
                if driven.iter().any(|j| r.nodes.iter().any(|n| ci(n, j))) {
                    out.insert((r.id.clone(), fragment.to_ascii_lowercase()));
                }
            }
        }
    }
    out
}

/// The oracle on a synthetic package (no archive; review round 4, Astra finding 5 and Kimi finding 3): rig R's mesh has
/// one node `leaf`; fragment `ok` has a valid Open/Close pair; fragment `bare`'s Open clip keys `leaf` only through a
/// channel-less variant, which the importer's selection prefers (the exact name); fragment `long`'s Open clip names a
/// 31-frame source in a 30-frame clip, which discards its binding. Of these only `ok` is a door, the vehicle's for every part.
///
/// Whom a clip is for: fragment `other`'s pair is part Q's, `shared`'s one that parts P and Q bring, `ports`'s one at P's
/// port. A clip whose port has no name is not imported. An Open without a Close is a door when the game sets the time of its
/// layer (`timed`), and not by the Close of another part (`plain`) or with a weight of zero (`unweighted`). An option that
/// no scope chooses (`unchosen`) is none.
#[test]
fn the_oracle_discards_the_bindings_the_importer_discards() {
    use std::collections::BTreeMap;
    let crc = |name: &str| {
        let mut c = !0u32;
        for b in name.bytes() {
            c ^= u32::from(b);
            for _ in 0..8 {
                c = (c >> 1) ^ if c & 1 == 1 { 0xedb8_8320 } else { 0 };
            }
        }
        format!("0x{:X}", !c)
    };
    let doc = serde_json::json!({ "asset": { "version": "2.0" }, "scene": 0, "scenes": [{ "nodes": [0] }], "nodes": [{ "name": "leaf" }] });
    let mut json = doc.to_string().into_bytes();
    while !json.len().is_multiple_of(4) {
        json.push(b' ');
    }
    let mut glb = b"glTF".to_vec();
    for n in [2, 20 + json.len() as u32, json.len() as u32, 0x4e4f534a] {
        glb.extend(n.to_le_bytes());
    }
    glb.extend(json);
    let turn = |name: &str, path: &str, has_rotation: bool| {
        serde_json::json!({ "source_node_name": name, "source_skeleton_path": path, "has_position": false, "has_rotation": has_rotation,
            "rotation": [[1., 0., 0., 0.], [0.8, 0., 0., 0.6]] })
    };
    let mut files: BTreeMap<String, Vec<u8>> = BTreeMap::from([("r.glb".to_owned(), glb)]);
    let mut animations = vec![];
    let mut add = |name: &str, fragment: &str, tag: &str, bones: J, extra: Option<(&str, J)>| {
        let mut fragments = serde_json::json!([{ "fragment": fragment, "frag_tags": [tag], "animations": [{ "name": name }] }]);
        if matches!(fragment, "timed" | "unweighted") {
            fragments[0]["procedurals"] = serde_json::json!([{ "type": "layermanualupdate", "params": { "ParamName": "time" } }]);
        }
        match fragment {
            "unweighted" => fragments[0]["option_weight"] = 0.into(),
            "unchosen" => fragments[0]["scopes"] = serde_json::json!([]),
            _ => {}
        }
        let mut side = serde_json::json!({ "fps": 30, "frame_count": 30, "fragments": fragments, "bones": bones });
        if let Some((field, value)) = extra {
            side[field] = value;
        }
        files.insert(format!("{name}.json"), side.to_string().into_bytes());
        animations.push(serde_json::json!({ "name": name, "sidecar": format!("{name}.json") }));
    };
    for fragment in ["ok", "bare", "long"] {
        add(&format!("{fragment}_close"), fragment, "Close", serde_json::json!({ crc("leaf"): turn("leaf", "r.cga", true) }), None);
    }
    add("ok_open", "ok", "Open", serde_json::json!({ crc("leaf"): turn("leaf", "r.cga", true) }), None);
    add("bare_open", "bare", "Open", serde_json::json!({ crc("leaf"): [turn("leaf_LOD0", "r.cga", true), turn("leaf", "x.cga", false)] }), None);
    let mut long = turn("leaf", "r.cga", true);
    long["source"] = 0.into();
    add("long_open", "long", "Open", serde_json::json!({ crc("leaf"): long }), Some(("sources", serde_json::json!([{ "fps": 30, "frame_count": 31 }]))));
    let leaf = || serde_json::json!({ crc("leaf"): turn("leaf", "r.cga", true) });
    for tag in ["Open", "Close"] {
        add(&format!("other_{tag}"), "other", tag, leaf(), Some(("owner_entity", "Data/q.cgf".into())));
        add(&format!("shared_{tag}"), "shared", tag, leaf(), Some(("receiver_entities", serde_json::json!(["P", "Q.cgf"]))));
        add(&format!("ports_{tag}"), "ports", tag, leaf(), Some(("receiver_port_paths", serde_json::json!([["Bay", "Lid"]]))));
        add(&format!("unnamed_{tag}"), "unnamed", tag, leaf(), Some(("receiver_port_paths", serde_json::json!([[""]]))));
        add(&format!("unchosen_{tag}"), "unchosen", tag, leaf(), None);
    }
    add("timed_open", "timed", "Open", leaf(), Some(("owner_entity", "r.cgf".into())));
    add("unweighted_open", "unweighted", "Open", leaf(), Some(("owner_entity", "r.cgf".into())));
    add("plain_open", "plain", "Open", leaf(), Some(("owner_entity", "r.cgf".into())));
    add("plain_close", "plain", "Close", leaf(), Some(("owner_entity", "q.cgf".into())));
    let scene = serde_json::json!({ "version": 2, "export_kind": "Decomposed", "root_entity": { "entity_name": "ship", "animations": animations },
        "children": [{ "entity_name": "P", "port_path": ["bay", "lid"], "mesh_asset": "r.glb" }],
        "interiors": [{ "name": "deck0", "placements": [
            { "entity_id": "R", "entity_name": "R", "cgf_path": "Data/r.cgf", "mesh_asset": "r.glb" },
            { "entity_id": "Q", "entity_name": "Q", "cgf_path": "q.cgf", "mesh_asset": "r.glb" }] }] });
    let doors = oracle_doors(&scene, &|p: &str| files.get(p).map(Vec::as_slice));
    let doors: Vec<_> = doors.iter().map(|(rig, fragment)| (rig.rsplit(':').next().unwrap(), fragment.as_str())).collect();
    assert_eq!(doors, [("P", "ok"), ("P", "ports"), ("P", "shared"), ("R", "ok"), ("R", "timed"), ("Q", "ok"), ("Q", "other"), ("Q", "shared")]);
}
/// The writer's runtime doors (its report's `runtime door` lines) against the oracle's, in both directions.
fn the_oracle_agrees(src: &str, s: &scviewer_core::Session, lines: &[String]) {
    let writer: std::collections::BTreeSet<(String, String)> = lines
        .iter()
        .filter_map(|l| l.strip_prefix("runtime door rig="))
        .map(|l| {
            let (rig, rest) = l.split_once(" fragment=").unwrap();
            (rig.to_owned(), rest.split_once(" joint=").unwrap().0.to_ascii_lowercase())
        })
        .collect();
    let oracle = runtime_doors(s, src);
    let missed: Vec<_> = oracle.difference(&writer).collect();
    let extra: Vec<_> = writer.difference(&oracle).collect();
    println!("{src}: {} runtime doors (oracle {})", writer.len(), oracle.len());
    assert!(missed.is_empty() && extra.is_empty(), "{src}: the writer misses {missed:?} and adds {extra:?}");
}

#[test]
#[ignore = "exports fighter packs from the LIVE P4k"]
fn fighter_pilot_seats_admit_and_release_into_the_reference_world() {
    use std::sync::Arc;
    use uc_protocol::{PersistId, Tick, UniverseSeed};
    use uc_rules::{Code, Content, Create, Kind, Op, Requirements, World, walk::start::seated_start};

    let s = session();
    let actor = actor_data::export_pack(&s, "Player").unwrap();
    for hull in ["ANVL_Hornet_F7C", "ANVL_Lightning_F8C", "CRUS_Starfighter_Inferno"] {
        let (vehicle, omitted) = scviewer_core::sim_pack::export_pack_with_notices(&s, hull).unwrap_or_else(|e| panic!("{hull}: {e:#}"));
        let bundle = Bundle::merge([vehicle, actor.clone()]).unwrap();
        let (bundle, digest) = Bundle::decode(&bundle.encode().unwrap()).unwrap();
        let pack = bundle.sections.iter().find_map(|s| match &s.body {
            Body::Vehicle(pack) => Some(pack),
            _ => None,
        }).unwrap();
        let interior = bundle.sections.iter().find_map(|s| match &s.body {
            Body::Interior(interior) => Some(interior),
            _ => None,
        }).unwrap();
        assert_eq!(interior.seats.len(), 1, "{hull}: {omitted:?}");
        let seat = &interior.seats[0];
        let id = &pack.poses[seat.pose as usize].id;
        let pose = seated_start(pack, interior, id).unwrap_or_else(|e| panic!("{hull}: {e}"));
        println!("{hull}: {id}, {seat:?}");
        let content = Content::new(bundle, digest.into(), &Requirements::rules()).unwrap_or_else(|e| panic!("{hull}: {e}"));
        let mut world: World = World::new(Arc::new(content), UniverseSeed([5; 32])).unwrap_or_else(|e| panic!("{hull}: {e}"));
        let ship = PersistId(1);
        let walker = PersistId(2);
        let spawn = Op::Create(Create {
            id: Some(ship), kind: Kind::Ship, frame: uc_rules::registry::ROOT, content: 0,
            pos_mm: [0; 3], vel_mm_s: [0; 3], orientation: [0; 4],
        });
        assert_eq!(world.apply(&spawn, Tick(1)).code, Code::Applied, "{hull}");
        world.advance(Tick(1));
        assert!(!world.entities().contains_key(&walker), "{hull}: a seated start creates no walker");
        let (code, exit) = world.exit_seat(walker, ship, pose, 0, 2);
        assert_eq!(code, Code::Applied, "{hull}: {exit:?}");
        let exit = exit.unwrap();
        assert_eq!(world.entities()[&walker].frame, exit.frame, "{hull}");
        println!("{hull}: walker exit {exit:?}");
    }
}
