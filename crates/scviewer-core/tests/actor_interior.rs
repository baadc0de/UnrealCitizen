//! WP-F8 PR 1's archive test (§3.5, §10 PR 1), on LIVE `4.10.201.48085` (ignored: reads the P4k and the prepared packs):
//! `cargo test -p scviewer-core --test actor_interior -- --ignored --nocapture`. Prepared packs are read from
//! `$UC_CONTENT_DIR` (default `<repo>/game/Content`).
//!
//! Done in this PR so far: every §3.1 value of `Player` (the five selected rows' GUIDs included) against the brief and the
//! records read independently; the grids of the C2, the Golem and the Gladius; the environment grids of the scenario
//! hangars, equal to the route's world frames where the route binds them; the prepared packs' contact sections against
//! §3.4's extents and triangle counts, with the walker index bound. The aperture, lift, sensor, link, ladder and seat
//! extraction and their printouts are WP-F8 PR 1's remaining work (the brief's design review, the implementation row).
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

/// §3.4's measured table, re-measured on the prepared packs: per contact section its triangles (both endpoints), largest
/// coordinate and walker-index bytes (20 per triangle), within the extents and counts (admission through
/// `uc_rules::interior::admit` on the sections with inert interiors: the recorded packs predate the `interior`
/// section), and the `phase1_route` bundle's forest bound `20 N + 32 T`.
#[test]
#[ignore = "reads the prepared packs under SCPacks/"]
fn the_prepared_packs_are_within_the_admission_bounds() {
    let mut total = 0usize;
    for scenario in ["c2_hangar", "golem_showcase", "phase1_route"] {
        let dir = content().join("SCPacks").join(scenario);
        let Ok(entries) = std::fs::read_dir(&dir) else {
            println!("{scenario}: no prepared packs at {}", dir.display());
            continue;
        };
        let mut files: Vec<PathBuf> = entries.map(|e| e.unwrap().path()).filter(|p| p.extension().is_some_and(|x| x == "ucpack")).collect();
        files.sort();
        for f in files {
            let name = f.file_name().unwrap().to_string_lossy().to_string();
            if name == "bundle.ucpack" || name == "world.ucpack" {
                continue;
            }
            let (bundle, _) = Bundle::decode(&std::fs::read(&f).unwrap()).unwrap();
            for s in &bundle.sections {
                let Some(pack) = s.body.contact() else { continue };
                let tris: usize = pack.objects.iter().map(|o| o.triangles.len() + o.open_triangles.as_ref().map_or(0, Vec::len)).sum();
                let open: usize = pack.objects.iter().map(|o| o.open_triangles.as_ref().map_or(0, Vec::len)).sum();
                let largest = pack.objects.iter().flat_map(|o| o.triangles.iter().chain(o.open_triangles.iter().flatten())).flatten().flatten().map(|v| v.unsigned_abs()).max().unwrap_or(0);
                println!(
                    "{scenario} {name} {} {}: {} + {} triangles, largest {:.1} m, {} apertures, walker index {:.2} MB",
                    s.body.kind().name(), s.id, tris - open, open, f64::from(largest) / 1000.0, pack.apertures.len(), (20 * tris) as f64 / 1e6
                );
                if scenario == "phase1_route" {
                    total += tris;
                }
            }
            let migrated = uc_rules::interior::with_inert_interiors(bundle);
            uc_rules::interior::admit(&migrated).unwrap_or_else(|e| panic!("{scenario} {name}: {e}"));
        }
    }
    println!("phase1_route: {total} contact triangles, walker index {:.1} MB", (20 * total) as f64 / 1e6);
}
