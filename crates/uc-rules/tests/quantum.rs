//! WP-F6 PR 1 at the rules level (`docs/work-packages/WP-F6-quantum-leg.md` §12 "PR 1"): the ruleset's ship
//! requirement `(quantum, 1)`, the admission of every quantum field F6 reads at session creation (§9), each bound at its
//! edge and one past it with the field named, the destinations' radii and grid margins, the refusal of world schema 2,
//! and kind 6 as the only quantum source the rules read.
#[path = "support/bodies.rs"]
mod bodies;

use bodies::*;
use uc_pack::flight::ext::Signed;
use uc_pack::world::{Destination, Provenance, SurfaceFlag, World};
use uc_pack::{Body, Bundle, Kind, Pack, Quantum, Section};
use uc_rules::flight::{Reference, Substitute};
use uc_rules::{Content, Requirements};

fn pack(frame: &str) -> Pack {
    Pack { frame: frame.into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] }
}
/// One ship asset with these flight and quantum sections (either may be absent), and an optional world.
fn ship(flight: Option<uc_pack::Flight>, quantum: Option<Quantum>, world: Option<World>) -> Bundle {
    let mut sections = vec![Section::new("ship", Body::Vehicle(pack("ship")))];
    sections.extend(flight.map(|f| Section::new("ship", Body::Flight(f))));
    sections.extend(quantum.map(|q| Section::new("ship", Body::Quantum(q))));
    sections.extend(world.map(|w| Section::new("route", Body::World(w))));
    Bundle { sections }
}
fn admit(b: Bundle) -> Result<Content, String> {
    Content::new(uc_rules::landing::with_inert_sections(b), [6; 32], &Requirements::rules())
}
fn with_drive(edit: impl FnOnce(&mut Quantum)) -> Result<Content, String> {
    let mut q = quantum();
    edit(&mut q);
    admit(ship(Some(flight()), Some(q), None))
}
fn bits(x: f32) -> Signed {
    Signed(x.to_bits())
}
/// The next `f32` above a positive value.
fn next_up(x: f32) -> f32 {
    f32::from_bits(x.to_bits() + 1)
}
#[track_caller]
fn refused_naming(r: Result<Content, String>, names: &[&str]) {
    let e = r.err().expect("refused");
    for n in names {
        assert!(e.contains(n), "{e} names {n}");
    }
    println!("refused: {e}");
}

// ---- The requirement ----

#[test]
fn every_ship_needs_its_quantum_section_under_either_model() {
    // WP-F8 PR 1: every ship also needs its interior, and every environment its interior.
    assert_eq!(Requirements::rules().ship, [(Kind::Flight, 2), (Kind::Quantum, 1), (Kind::Interior, 1), (Kind::Landing, 1)]);
    assert_eq!(Requirements::rules().environment, [(Kind::Interior, 1)]);
    assert!(Requirements::of::<Substitute>().ship.contains(&(Kind::Quantum, 1)));
    assert_eq!(Requirements::of::<Reference>(), Requirements::rules());
    // F0's planned test: an older pack, kind 3 only, against a ruleset that requires a quantum kind.
    let e = admit(ship(Some(flight()), None, None)).unwrap_err();
    assert!(e.contains("ship asset ship lacks its quantum section (schema 1)"), "{e}");
    // The same bytes through the codec (a pack the F5 writer could have written): still refused.
    let (old, digest) = Bundle::decode(&ship(Some(flight()), None, None).encode().unwrap()).unwrap();
    assert!(Content::new(uc_rules::landing::with_inert_sections(old), *digest.as_bytes(), &Requirements::rules()).is_err());
    // With it, admitted; a quantum section names a ship asset even when no requirement asks for it.
    let c = admit(ship(Some(flight()), Some(quantum()), None)).unwrap();
    assert!(c.quantum(0).is_some() && c.quantum(1).is_none());
    let mut orphan = ship(Some(flight()), Some(quantum()), None);
    orphan.sections.push(Section::new("other", Body::Quantum(quantum())));
    let none = Requirements { ship: vec![], environment: vec![], session: vec![] };
    assert!(Content::new(orphan, [0; 32], &none).unwrap_err().contains("quantum section other has no vehicle section"));
}

/// The fixture's admitted integers (the Golem's drive, §5.2): `rate_ppm` 10⁹, `min_ppm` 5 × 10⁹, `c_process` 996,195,
/// `c_warning` 990,268, its weakest in-band step 16,603,250 ppm a tick.
#[test]
fn the_golems_drive_is_admitted_with_its_integers() {
    let c = admit(ship(Some(flight()), Some(quantum()), None)).unwrap();
    let d = c.quantum(0).unwrap();
    let n = d.normal;
    println!("normal {n:?}\nspline {:?}\njump_range bits {:#010x}", d.spline, d.jump_range_bits);
    assert_eq!((n.rate_ppm, n.min_ppm, n.max_ppm), (1_000_000_000, 5_000_000_000, 10_000_000_000));
    assert_eq!((n.c_process, n.c_warning), (996_195, 990_268));
    assert_eq!(n.rate_ppm as i128 * n.c_process as i128 / 60_000_000, 16_603_250);
    assert_eq!(d.jump_range_bits, 0x7f7f_fffd);
    assert_eq!(d.spline.drive_speed_mm_s, 500_000_000);
}

/// §3 (review r18, finding 1): the rules read kind 6 alone. A content whose kind 3 disagrees (another drive speed, a
/// zero calibration delay, a drive speed kind 6 would refuse) is admitted and runs by its kind 6.
#[test]
fn a_kind_3_that_disagrees_changes_nothing_the_rules_read() {
    let mut f = flight();
    f.quantum.params.drive_speed_mm_s = 0;
    f.quantum.params.calibration_delay_us = 0;
    f.quantum.spline.drive_speed_mm_s = 219_200_000_000;
    let c = admit(ship(Some(f), Some(quantum()), None)).unwrap();
    let base = admit(ship(Some(flight()), Some(quantum()), None)).unwrap();
    assert_eq!(c.quantum(0), base.quantum(0));
    assert_eq!(c.quantum(0).unwrap().normal.drive_speed_mm_s, 219_200_000_000);
    assert_eq!(c.quantum(0).unwrap().normal.calibration_delay_us, 1_500_000);
}

// ---- §9: each bound at its edge and one past it ----

#[test]
fn drive_speeds_and_accelerations_at_their_edges() {
    // D at 1 and 2⁴⁶ admitted; 0 and 2⁴⁶ + 1 refused. A large D needs large accelerations to keep the ramp short.
    let big = |q: &mut Quantum, d: i64| {
        q.normal.drive_speed_mm_s = d;
        q.normal.stage_one_accel_mm_s2 = 1 << 40;
        q.normal.stage_two_accel_mm_s2 = 1 << 40;
    };
    assert!(with_drive(|q| big(q, 1 << 46)).is_ok());
    refused_naming(with_drive(|q| big(q, (1 << 46) + 1)), &["normal profile", "drive_speed_mm_s"]);
    assert!(with_drive(|q| (q.normal.drive_speed_mm_s, q.normal.engage_speed_mm_s) = (1, 0)).is_ok());
    refused_naming(with_drive(|q| (q.normal.drive_speed_mm_s, q.normal.engage_speed_mm_s) = (0, 0)), &["drive_speed_mm_s"]);
    // E at D admitted, one above refused.
    assert!(with_drive(|q| q.normal.engage_speed_mm_s = q.normal.drive_speed_mm_s).is_ok());
    refused_naming(with_drive(|q| q.normal.engage_speed_mm_s = q.normal.drive_speed_mm_s + 1), &["engage_speed_mm_s"]);
    // Each acceleration at 1 and 2⁴⁰ admitted, 0 and 2⁴⁰ + 1 refused (a small profile keeps the ramp short).
    let small = |q: &mut Quantum| {
        q.normal.drive_speed_mm_s = 100;
        q.normal.engage_speed_mm_s = 0;
    };
    for (field, set) in [
        ("stage_one_accel_mm_s2", (|q: &mut Quantum, a| q.normal.stage_one_accel_mm_s2 = a) as fn(&mut Quantum, i64)),
        ("stage_two_accel_mm_s2", |q: &mut Quantum, a| q.normal.stage_two_accel_mm_s2 = a),
    ] {
        for a in [1, 1 << 40] {
            assert!(with_drive(|q| { small(q); set(q, a) }).is_ok(), "{field} {a}");
        }
        for a in [0, (1 << 40) + 1] {
            refused_naming(with_drive(|q| { small(q); set(q, a) }), &[field]);
        }
    }
    // A falling ramp (A₂ < A₁) is admitted.
    assert!(with_drive(|q| q.normal.stage_two_accel_mm_s2 = q.normal.stage_one_accel_mm_s2 / 2).is_ok());
}

/// `n₁(v₀ = 0) + n₂ ≤ 2¹⁶`: with `A₁ = A₂ = 60` mm/s² and `E = 60` mm/s, `n₁ = ⌈60 E ÷ A₁⌉ = 60` and
/// `n₂ = round(120 (D − E) ÷ 120) = D − 60`, so the sum is `D`: 2¹⁶ admitted, 2¹⁶ + 1 refused.
#[test]
fn the_ramp_from_rest_at_its_edge() {
    let ramp = |q: &mut Quantum, d: i64| {
        q.normal.drive_speed_mm_s = d;
        q.normal.engage_speed_mm_s = 60;
        q.normal.stage_one_accel_mm_s2 = 60;
        q.normal.stage_two_accel_mm_s2 = 60;
    };
    let c = with_drive(|q| ramp(q, 1 << 16)).unwrap();
    assert_eq!(c.quantum(0).unwrap().normal.ramp_ticks, 1 << 16);
    refused_naming(with_drive(|q| ramp(q, (1 << 16) + 1)), &["normal profile", "n₁ + n₂ = 65537"]);
}

#[test]
fn times_at_their_edges() {
    for (field, set) in [
        ("spool_up_us", (|q: &mut Quantum, t| q.normal.spool_up_us = t) as fn(&mut Quantum, i64)),
        ("cooldown_us", |q: &mut Quantum, t| q.normal.cooldown_us = t),
        ("calibration_delay_us", |q: &mut Quantum, t| q.normal.calibration_delay_us = t),
    ] {
        assert!(with_drive(|q| set(q, 0)).is_ok(), "{field} 0");
        assert!(with_drive(|q| set(q, 1 << 32)).is_ok(), "{field} 2³²");
        refused_naming(with_drive(|q| set(q, (1 << 32) + 1)), &[field]);
    }
}

/// `1 ≤ min_ppm ≤ max_ppm ≤ 2⁵⁰` (review r7, finding 10): `min` 0 refused and 10⁻⁶ (1 ppm) admitted; `max`
/// 1,125,899,904 admitted (1,125,899,904,000,000 ppm ≤ 2⁵⁰) and the next `f32`, 1,125,900,032, refused.
#[test]
fn calibration_requirements_at_their_edges() {
    refused_naming(with_drive(|q| q.normal.min_calibration_requirement = bits(0.0)), &["min_calibration_requirement"]);
    let c = with_drive(|q| q.normal.min_calibration_requirement = bits(0.000_001)).unwrap();
    assert_eq!(c.quantum(0).unwrap().normal.min_ppm, 1);
    let top = 1_125_899_904f32;
    assert_eq!(next_up(top), 1_125_900_032f32);
    let c = with_drive(|q| q.normal.max_calibration_requirement = bits(top)).unwrap();
    assert_eq!(c.quantum(0).unwrap().normal.max_ppm, 1_125_899_904_000_000);
    assert!(1_125_899_904_000_000 <= 1i64 << 50 && 1_125_900_032_000_000 > 1i64 << 50);
    refused_naming(with_drive(|q| q.normal.max_calibration_requirement = bits(next_up(top))), &["max_calibration_requirement"]);
    // min above max.
    refused_naming(
        with_drive(|q| q.normal.min_calibration_requirement = bits(20_000.0)),
        &["max_calibration_requirement", "minimum 20000000000"],
    );
}

/// `0 ≤ process ≤ warning ≤ 90`: a warning angle of 90° admitted (`c_warning` 0), the next `f32` refused; a process
/// angle above the warning, or below 0, refused.
#[test]
fn angle_limits_at_their_edges() {
    let c = with_drive(|q| q.normal.calibration_warning_angle_limit = bits(90.0)).unwrap();
    assert_eq!(c.quantum(0).unwrap().normal.c_warning, 0);
    refused_naming(with_drive(|q| q.normal.calibration_warning_angle_limit = bits(next_up(90.0))), &["calibration_warning_angle_limit"]);
    refused_naming(with_drive(|q| q.normal.calibration_process_angle_limit = bits(8.5)), &["calibration_process_angle_limit"]);
    refused_naming(with_drive(|q| q.normal.calibration_process_angle_limit = bits(-1.0)), &["calibration_process_angle_limit"]);
    // Equal limits are admitted.
    assert!(with_drive(|q| q.normal.calibration_process_angle_limit = bits(8.0)).is_ok());
}

/// Review r3, finding 9: at the Golem's `c_process` (996,195) the in-band step `round(rate_ppm × c ÷ (60 × 10⁶))` is 1
/// from `rate_ppm` 31 (0.5147) and 0 at 30 (0.4981): 0.000031 per second admitted, 0.00003 and the record value
/// 0.00001 (10 ppm) refused. `θ_p = 90°` (`c_process` 0) is refused by the same rule. `rate_ppm` at most 2⁴⁰.
#[test]
fn the_calibration_rate_at_its_edges() {
    let c = with_drive(|q| q.normal.calibration_rate = bits(0.000_031)).unwrap();
    assert_eq!(c.quantum(0).unwrap().normal.rate_ppm, 31);
    for r in [0.000_03f32, 0.000_01] {
        refused_naming(with_drive(|q| q.normal.calibration_rate = bits(r)), &["calibration_rate", "advances 0 ppm"]);
    }
    for r in [0.0f32, -0.0, -1.0] {
        refused_naming(with_drive(|q| q.normal.calibration_rate = bits(r)), &["calibration_rate", "not positive"]);
    }
    refused_naming(
        with_drive(|q| {
            q.normal.calibration_process_angle_limit = bits(90.0);
            q.normal.calibration_warning_angle_limit = bits(90.0);
        }),
        &["calibration_rate", "cos 0 ppm"],
    );
    // 1,099,511.625 is 1,099,511,625,000 ppm ≤ 2⁴⁰; the next f32, 1,099,511.75, is above.
    let top = 1_099_511.625f32;
    assert_eq!(next_up(top), 1_099_511.75);
    assert!(with_drive(|q| q.normal.calibration_rate = bits(top)).is_ok());
    refused_naming(with_drive(|q| q.normal.calibration_rate = bits(next_up(top))), &["calibration_rate", "2⁴⁰"]);
}

/// The jump range: finite (the decoder) and positive; the smallest subnormal and `f32::MAX` (the synthetic admission
/// witness beside the Golem's `0x7f7ffffd`) admitted.
#[test]
fn the_jump_range_is_positive() {
    for b in [1u32, f32::MAX.to_bits(), 0x7f7f_fffd] {
        assert_eq!(with_drive(|q| q.jump_range = Signed(b)).unwrap().quantum(0).unwrap().jump_range_bits, b);
    }
    for x in [0.0f32, -0.0, -1.0] {
        refused_naming(with_drive(|q| q.jump_range = bits(x)), &["jump_range"]);
    }
}

/// PR 1 admits the spline profile by the same rules, and a refusal names it.
#[test]
fn the_spline_profile_is_admitted_by_the_same_rules() {
    refused_naming(with_drive(|q| q.spline.calibration_rate = bits(0.000_01)), &["spline profile", "calibration_rate"]);
    refused_naming(with_drive(|q| q.spline.engage_speed_mm_s = q.spline.drive_speed_mm_s + 1), &["spline profile", "engage_speed_mm_s"]);
}

// ---- §9: destinations ----

const H: i64 = 1_000_000;
fn destination(frame: u32, marker_um: [i64; 3], arrival: i64, obstruction: i64) -> Destination {
    Destination {
        frame,
        marker_um,
        marker_provenance: Provenance::Sourced,
        record: format!("StarMapObject.d{frame}"),
        record_guid: format!("guid-{frame}"),
        adoption_radius_um: 0,
        arrival_radius_um: arrival,
        obstruction_radius_um: obstruction,
        detection_offset_um: 0,
        note: 0,
        on_parent_surface: Some(SurfaceFlag { value: false, note: 0 }),
    }
}
/// System, star, a planet (Hurston's spec: a 2,000 km grid) at the star's origin, and these destinations.
fn planet(extra: &[F], destinations: Vec<Destination>) -> Result<Content, String> {
    let mut frames = vec![F::at(0, [0; 3]), F::at(0, [0; 3]), F::body(1, [0; 3], BodySpec::default())];
    frames.extend_from_slice(extra);
    let mut w = section(&frames);
    w.destinations = destinations;
    let bundle = ship(Some(flight()), Some(quantum()), Some(w));
    // Every bundle check refuses what session creation refuses (`bundle_frames`, as sim-pack-merge runs it).
    let frames = uc_rules::content::bundle_frames(&bundle);
    let content = admit(bundle);
    assert_eq!(frames.is_ok(), content.is_ok(), "bundle_frames and Content::new agree: {frames:?}");
    content
}

#[test]
fn radii_at_their_edges() {
    // A station destination (no body ancestor): arrival 1 and 2⁵⁰ admitted, 0 and 2⁵⁰ + 1 refused; the obstruction
    // radius below the arrival radius (equal refused).
    let station = [F::at(1, [10_000 * 1_000_000_000, 0, 0])];
    for a in [1, 1 << 50] {
        assert!(planet(&station, vec![destination(3, [0; 3], a, 0)]).is_ok(), "arrival {a}");
    }
    for a in [0, (1 << 50) + 1] {
        refused_naming(planet(&station, vec![destination(3, [0; 3], a, 0)]), &["guid-3", "arrival_radius_um"]);
    }
    assert!(planet(&station, vec![destination(3, [0; 3], 24_000_000_000, 23_999_999_999)]).is_ok());
    refused_naming(planet(&station, vec![destination(3, [0; 3], 24_000_000_000, 24_000_000_000)]), &["obstruction_radius_um"]);
}

/// A planet destination: `|marker| + arrival + 1 m ≤ r` by the norm (a 3-4-5 marker, 5,000 km from the centre where its
/// largest axis is 4,000 km) at equality admitted, one µm beyond refused.
#[test]
fn a_body_destination_keeps_its_grid_margin_by_the_norm() {
    let r = 2_000 * KM;
    let marker = [300 * KM, 400 * KM, 0];
    let edge = r - 500 * KM - H;
    let c = planet(&[], vec![destination(2, marker, edge, 0)]).unwrap();
    assert_eq!(c.destinations().len(), 1);
    assert_eq!(c.destinations()[0].frame, 3, "world frame 2 is content frame 3");
    refused_naming(planet(&[], vec![destination(2, marker, edge + 1, 0)]), &["guid-2", "body frame 3"]);
    // A per-axis test alone would admit it (its largest axis leaves 100 km).
    assert!(400 * KM + edge + 1 + H <= r);
    // At the origin: arrival + 1 m = r exactly admitted (Hurston's 1,050 km arrival is far inside).
    assert!(planet(&[], vec![destination(2, [0; 3], r - H, 0)]).is_ok());
    refused_naming(planet(&[], vec![destination(2, [0; 3], r - H + 1, 0)]), &["guid-2"]);
}

/// A destination below a body (a city frame 1,000 km out): its marker carried up the static link into the body.
#[test]
fn a_city_destination_is_carried_into_its_body() {
    let r = 2_000 * KM;
    let arrival = 20 * KM;
    let city = |x: i64| [F::at(2, [x, 0, 0])];
    assert!(planet(&city(r - arrival - H), vec![destination(3, [0; 3], arrival, 0)]).is_ok());
    refused_naming(planet(&city(r - arrival - H + 1), vec![destination(3, [0; 3], arrival, 0)]), &["guid-3", "body frame 3"]);
}

/// Review r6, finding 5: a moon's destination at equality of the moon's margin is admitted and one µm beyond refused;
/// the planet's check then keeps at least F5's `h` of clearance (F5's layout, `|c| + r_moon + h ≤ r_planet`, is at
/// equality here; it is tested on its own at equality and one µm beyond in `environment.rs`,
/// `siblings_and_nested_bodies_are_laid_out_exactly`).
#[test]
fn a_moons_destination_at_its_margin() {
    let r_p = 2_000 * KM;
    let r_m = 200 * KM;
    let moon = BodySpec { terrain_um: 50 * KM, grid_um: r_m, period_ms: 0, ..BodySpec::default() };
    let c_m = r_p - r_m - H;
    let frames = [F::body(2, [c_m, 0, 0], moon)];
    let arrival = r_m - H;
    let c = planet(&frames, vec![destination(3, [0; 3], arrival, 0)]).unwrap();
    // The planet's own check: |c| + arrival + h against r_P.
    let clearance = r_p - (c_m + arrival + H);
    println!("moon destination at its margin: planet clearance {clearance} µm");
    assert!(clearance >= H);
    assert_eq!(c.destinations()[0].frame, 4);
    refused_naming(planet(&frames, vec![destination(3, [0; 3], arrival + 1, 0)]), &["guid-3", "body frame 4"]);
}

/// Review r1, finding 11: several destinations may share a body frame.
#[test]
fn two_destinations_on_one_body_frame_are_admitted() {
    let mut second = destination(2, [0; 3], 1_050 * KM, 1_008 * KM);
    second.record_guid = "guid-2b".into();
    let c = planet(&[], vec![destination(2, [0; 3], 1_050 * KM, 1_009 * KM), second]).unwrap();
    assert_eq!(c.destinations().len(), 2);
    assert!(c.destinations().iter().all(|d| d.frame == 3 && !d.on_parent_surface));
}

/// WP-F6 §3.1 (review r10, finding 6): the pre-PR-1 schema-2 bytes (`uc-pack/fixtures/world-schema2-b3f1d64.pack`, a
/// destination included) decode, and session creation refuses them, naming the section and its schema.
#[test]
fn the_historical_schema_2_world_is_refused_at_session_creation() {
    let (bundle, digest) = Bundle::decode(include_bytes!("../../uc-pack/fixtures/world-schema2-b3f1d64.pack")).unwrap();
    assert_eq!(bundle.sections[0].schema, 2);
    let none = Requirements { ship: vec![], environment: vec![], session: vec![] };
    let e = Content::new(bundle.clone(), *digest.as_bytes(), &none).unwrap_err();
    assert!(e.contains("world section route: schema 2 is refused; the rules require world schema 3"), "{e}");
    let e = uc_rules::content::bundle_frames(&bundle).unwrap_err();
    assert!(e.contains("schema 2"), "{e}");
}
