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
/// within the extents and counts; and the recorded `phase1_route` bundle's forest bound `20 N + 32 T` (§4.4: `T` the
/// non-empty trees, per vehicle section the section's, its grid's and one per lift carriage, per environment section
/// two), at most the 104 MB the brief states.
#[test]
#[ignore = "reads the prepared packs under SCPacks/"]
fn the_prepared_packs_are_within_the_admission_bounds() {
    use scviewer_core::scenario_verify::Record;
    use uc_pack::Kind;
    // §3.4's table: per contact section id, its triangles with both endpoints.
    let table = [
        ("CRUS_Starlifter_C2", 70_117),
        ("DRAK_Golem", 12_362),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_xltop_001.socpak", 364_206),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/hightech_a/hangar_smltop_001.socpak", 112_798),
        ("Data/ObjectContainers/PU/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak", 4_726_803),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_xltop_001_lorville.socpak", 258_176),
        ("Data/ObjectContainers/PU/loc/mod/common/hangar/util_a/hangar_lrgfrnt_001_rest_occu.socpak", 132_156),
    ];
    let triangles = |p: &uc_pack::Pack| -> usize { p.objects.iter().map(|o| o.triangles.len() + o.open_triangles.as_ref().map_or(0, Vec::len)).sum() };
    let decode = |rel: &str| -> Bundle {
        let path = content().join(rel);
        let bytes = std::fs::read(&path).unwrap_or_else(|e| panic!("{}: {e} (the recorded pack is required)", path.display()));
        Bundle::decode(&bytes).unwrap().0
    };
    for scenario in ["c2_hangar", "golem_showcase", "phase1_route"] {
        let file = content().join("SCPrepared").join(format!("{scenario}.json"));
        let text = std::fs::read_to_string(&file).unwrap_or_else(|e| panic!("{}: {e} (the recorded scenario is required)", file.display()));
        let record: Record = serde_json::from_str(&text).unwrap();
        let mut inputs: Vec<(String, &[Kind])> = vec![];
        inputs.extend(record.environments.iter().map(|e| (e.pack.clone(), &[Kind::Environment, Kind::Interior][..])));
        inputs.extend(record.vehicles.iter().map(|v| (v.pack.clone(), &[Kind::Vehicle, Kind::Flight, Kind::Quantum, Kind::Interior][..])));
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
        if scenario == "phase1_route" {
            let mut n = 0usize;
            let mut trees = 0usize;
            for s in &bundle.sections {
                if let Some(pack) = s.body.contact() {
                    n += triangles(pack);
                    let grid = pack.objects.iter().any(|o| o.layer == uc_pack::Layer::Grid && !o.triangles.is_empty());
                    let rest = pack.objects.iter().any(|o| o.layer != uc_pack::Layer::Grid && !o.triangles.is_empty());
                    trees += usize::from(grid) + usize::from(rest);
                }
                if let Body::Interior(i) = &s.body {
                    trees += i.lifts.iter().filter(|l| !l.carriage.is_empty()).count();
                }
            }
            let forest = 20 * n + 32 * trees;
            println!("phase1_route bundle: N = {n} contact triangles, T = {trees} trees, forest 20 N + 32 T = {forest} bytes ({:.1} MB)", forest as f64 / 1e6);
            assert_eq!(n, 5_199_614, "phase1_route: §3.4's bundle total");
            assert!(forest <= 104_000_000, "{forest} bytes exceed the 104 MB of §4.4");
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
    // The Gladius (in no prepared scenario): its pilot seat's Select fragment has no layer, so the runtime has no seat
    // route there and the writer refuses the seat by name (implementation note i11); its doors are analysed before.
    let (rows, lines) = interior_data::door_report(&s, "AEGS_Gladius").unwrap();
    for l in &lines {
        println!("{l}");
    }
    every_runtime_door_is_a_door_row("Gladius", &rows, &lines);
    the_oracle_agrees("AEGS_Gladius", &s, &lines);
    let gladius = interior_data::interior_report(&s, "AEGS_Gladius").map(|_| ()).unwrap_err();
    println!("==== AEGS_Gladius refused: {gladius:#}");
    assert!(format!("{gladius:#}").contains("no Select action"), "{gladius:#}");
    for (name, i) in [("C2", &c2), ("Golem", &golem)] {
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
/// sharing no code with the writer (review round 3, Astra finding 13): the clips the importer reads (a whole `fps` in
/// [1, 1000], `frame_count` in [0, 100000]), a rig per instance whose mesh a clip binds (an animated node's sidecar
/// bucket, `0x%X` of its name's CRC32; an identically named ancestor's alias is not animated), each fragment of each clip
/// a door when a bound rig's door record matches it (its transition tag alone, or its open tag with a same-fragment clip
/// carrying its close tag) or else by the Mannequin `Open`/`Close` pair, and then by the joint stage. The set of
/// `(rig id, fragment)` with the fragment lower-cased (an FName).
fn runtime_doors(s: &scviewer_core::Session, src: &str) -> std::collections::BTreeSet<(String, String)> {
    use std::collections::{BTreeMap, BTreeSet};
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
    let file = |p: &str| files.get(p).or_else(|| files.get(&format!("{prefix}{p}")));
    let scene: J = serde_json::from_slice(&files[&scene_path]).unwrap();
    // The clips: (fragments, buckets).
    let mut clips: Vec<(Vec<J>, BTreeSet<String>)> = vec![];
    for c in arr(&scene["root_entity"]["animations"]) {
        let Some(side) = c["sidecar"].as_str().and_then(file) else { continue };
        let side: J = serde_json::from_slice(side).unwrap();
        let (fps, frames) = (side["fps"].as_f64().unwrap_or(0.), side["frame_count"].as_f64().unwrap_or(-1.));
        if !((1. ..=1000.).contains(&fps) && fps.fract() == 0. && (0. ..=100_000.).contains(&frames)) {
            continue;
        }
        let fragments = if side["fragments"].is_array() { arr(&side["fragments"]) } else { arr(&c["fragments"]) };
        let buckets = side["bones"].as_object().map(|o| o.keys().cloned().collect()).unwrap_or_default();
        clips.push((fragments.into_iter().filter(J::is_object).collect(), buckets));
    }
    // The instances, ids as the writer names them (the root, children, each container's placements).
    let mut instances: Vec<(String, J)> = vec![(scene["root_entity"]["entity_name"].as_str().unwrap().to_owned(), scene["root_entity"].clone())];
    for (i, c) in arr(&scene["children"]).into_iter().enumerate() {
        instances.push((format!("child/{i}:{}", c["entity_name"].as_str().unwrap_or_default()), c));
    }
    for (i, k) in arr(&scene["interiors"]).into_iter().enumerate() {
        for (j, p) in arr(&k["placements"]).into_iter().enumerate() {
            let label = p["entity_name"].as_str().or(p["mesh_asset"].as_str()).unwrap_or_default().to_owned();
            instances.push((format!("interior/{i}:{}/{j}:{label}", k["name"].as_str().unwrap_or_default()), p));
        }
    }
    struct Rig {
        id: String,
        nodes: Vec<String>,
        animated: Vec<String>,
        door: Option<J>,
    }
    let mut rigs: Vec<Rig> = vec![];
    for (id, record) in instances {
        let Some(glb) = record["mesh_asset"].as_str().and_then(file) else { continue };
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
        if clips.iter().any(|(_, b)| animated.iter().any(|n| b.contains(&crc(n)))) {
            rigs.push(Rig { id, nodes, animated, door: record["door"].is_object().then(|| record["door"].clone()) });
        }
    }
    let ci = |a: &str, b: &str| a.eq_ignore_ascii_case(b);
    let has_tag = |f: &J, tag: &str| !tag.is_empty() && arr(&f["frag_tags"]).iter().chain(arr(&f["tags"]).iter()).any(|t| t.as_str().is_some_and(|t| ci(t, tag)));
    let fragment_has_tag = |fragment: &str, tag: &str| clips.iter().any(|(fs, _)| fs.iter().any(|f| f["fragment"].as_str().is_some_and(|x| ci(x, fragment)) && has_tag(f, tag)));
    let tracks = |buckets: &BTreeSet<String>, r: &Rig| -> Vec<String> { r.animated.iter().filter(|n| buckets.contains(&crc(n))).cloned().collect() };
    let mut out = BTreeSet::new();
    for (fragments, buckets) in &clips {
        for f in fragments {
            let fragment = f["fragment"].as_str().unwrap_or_default();
            let tag = |d: &J, k: &str| d[k].as_str().unwrap_or_default().to_owned();
            let data = rigs.iter().filter(|r| !tracks(buckets, r).is_empty()).filter_map(|r| r.door.as_ref()).any(|d| {
                let transition = tag(d, "transition_tag");
                if transition.is_empty() { has_tag(f, &tag(d, "open_tag")) && fragment_has_tag(fragment, &tag(d, "close_tag")) } else { has_tag(f, &transition) }
            });
            if !data && (!has_tag(f, "Open") || !fragment_has_tag(fragment, "Close")) {
                continue;
            }
            let joints: Vec<String> = arr(&f["procedurals"]).iter().filter_map(|p| p["params"]["AttachmentJoint"].as_str()).filter(|j| !j.is_empty()).map(str::to_owned).collect();
            for r in &rigs {
                let bound = tracks(buckets, r);
                if bound.is_empty() {
                    continue;
                }
                let driven = if joints.is_empty() { bound } else { joints.clone() };
                if driven.iter().any(|j| r.nodes.iter().any(|n| ci(n, j))) {
                    out.insert((r.id.clone(), fragment.to_ascii_lowercase()));
                }
            }
        }
    }
    out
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
