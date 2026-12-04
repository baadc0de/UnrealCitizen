//! WP-F5 §8 "Malformed input at decode": flight schema 2's decoder refuses NaN and infinity bits, a negative `NonNeg`,
//! a flag of 2, an enumeration code at its table's length, a curve of 64 points, a truncated extension and invalid
//! UTF-8. The bytes are built here without the encoder's checks, as a foreign writer could.
use super::*;
use crate::flight::{AeroSurface, Flight};
use crate::{Bundle, MAGIC, WireBundle, WireSection, options};
use bincode::Options;

fn fixture() -> Flight {
    let mut f: Flight = serde_json::from_str(include_str!("../../fixtures/flight.json")).unwrap();
    f.aero.surfaces.push(AeroSurface {
        name: "wing".into(),
        size_mm: [1_000, 2_000],
        offset_mm: [0; 3],
        orientation_record_udeg: [0; 3],
        peak_lift_ppm: 1_000_000,
        critical_angle_udeg: 16_000_000,
        fully_stalled_angle_udeg: 20_000_000,
        parent_part: String::new(),
    });
    let ext = f.ext.as_mut().unwrap();
    ext.surfaces.0.push(SurfaceExt {
        detach_parent_part_name: Name("QQQQ".into()),
        flat_plate_surface: Flag(false),
        flat_plate_multiplier: NonNeg(0.5f32.to_bits()),
        min_lift: NonNeg(0),
        lift_level_flight: NonNeg(0),
        negative_aoa_multiplier: NonNeg(1f32.to_bits()),
        torque_multiplier: [NonNeg(1f32.to_bits()); 3],
    });
    f
}
/// The section payload with no check: schema 1's fields, then the extension.
fn raw(f: &Flight) -> Vec<u8> {
    let v1 = (&f.hull, &f.controller, f.mass_g, f.bounding_box_record_mm, &f.ifcs, &f.thrusters, &f.aero, &f.quantum);
    options().serialize(&(v1, f.ext.as_ref().unwrap())).unwrap()
}
/// A sealed one-section pack around a flight payload of schema 2.
fn pack(payload: Vec<u8>) -> Vec<u8> {
    let wire = WireBundle { sections: vec![WireSection { kind: 3, schema: 2, id: "ship".into(), payload }] };
    let mut bytes = MAGIC.to_vec();
    options().serialize_into(&mut bytes, &wire).unwrap();
    let digest = blake3::hash(&bytes);
    bytes.extend(digest.as_bytes());
    bytes
}
fn refused(payload: Vec<u8>, why: &str) {
    let e = format!("{:#}", Bundle::decode(&pack(payload)).unwrap_err());
    assert!(e.contains(why), "expected {why:?} in {e}");
}
/// The offset just past a unique 4-byte little-endian sentinel.
fn after(payload: &[u8], sentinel: u32) -> usize {
    let s = sentinel.to_le_bytes();
    let at: Vec<usize> = payload.windows(4).enumerate().filter(|(_, w)| *w == s).map(|(i, _)| i).collect();
    assert_eq!(at.len(), 1, "sentinel {sentinel:#x} is unique");
    at[0] + 4
}

#[test]
fn the_fixture_decodes() {
    let f = fixture();
    let (b, _) = Bundle::decode(&pack(raw(&f))).unwrap();
    assert_eq!(b.sections[0].body, crate::Body::Flight(f));
}

#[test]
fn non_finite_and_negative_values_are_refused() {
    for bits in [0x7fc0_0000u32, 0x7f80_0000, 0xff80_0000, 0xbf80_0000, 0x8000_0001] {
        let mut f = fixture();
        f.ext.as_mut().unwrap().ifcs.jerk_profile.ang_acceleration_decay = NonNeg(bits);
        refused(raw(&f), "IFCSParams.jerkProfile.angAccelerationDecay");
    }
    // A Signed leaf takes any finite value, refuses NaN and infinity.
    let mut f = fixture();
    f.ext.as_mut().unwrap().ifcs.torque_distance_threshold = Signed((-1.0f32).to_bits());
    assert!(Bundle::decode(&pack(raw(&f))).is_ok());
    for bits in [0x7fc0_0000u32, 0xff80_0000] {
        f.ext.as_mut().unwrap().ifcs.torque_distance_threshold = Signed(bits);
        refused(raw(&f), "IFCSParams.torqueDistanceThreshold");
    }
    // A triple's component, and a curve point.
    let mut f = fixture();
    f.ext.as_mut().unwrap().thrusters.0[2].gimbal.pitch_axis.speed = NonNeg((-0.5f32).to_bits());
    refused(raw(&f), "SCItemThrusterParams[2].gimbal.pitchAxis.speed");
    let mut f = fixture();
    f.ext.as_mut().unwrap().ifcs.jerk_profile.lin_jerk_time[1] = NonNeg(0x7f80_0000);
    refused(raw(&f), "IFCSParams.jerkProfile.linJerkTime");
    let mut f = fixture();
    f.ext.as_mut().unwrap().ifcs.atmospheric_flight.aerodynamics.pitch_lift_coefficient.points.0[3][1] = Signed(0x7fc0_0001);
    refused(raw(&f), "IFCSParams.atmosphericFlightParams.aerodynamicsParams.pitchLiftCoefficient");
}

#[test]
fn a_flag_of_two_is_refused() {
    let mut f = fixture();
    f.ext.as_mut().unwrap().thrusters.0[0].fuel_burn_rate_per_10k_newton_rn = NonNeg(0x1234_5678);
    let mut p = raw(&f);
    // `onlyActiveInVTOL` follows `fuelBurnRatePer10KNewtonRN.standardResourceUnits`.
    let at = after(&p, 0x1234_5678);
    assert_eq!(p[at], 0);
    p[at] = 2;
    refused(p, "a flag of 2");
}

#[test]
fn an_enumeration_code_at_the_tables_length_is_refused() {
    let mut f = fixture();
    f.ext.as_mut().unwrap().ifcs.negative_angular_scale[2] = NonNeg(0x1234_5678);
    let mut p = raw(&f);
    // `linearLimiterType` follows `negativeAngularScale`.
    let at = after(&p, 0x1234_5678);
    p[at..at + 4].copy_from_slice(&(MOTION_LIMITER.len() as u32 - 1).to_le_bytes());
    assert!(Bundle::decode(&pack(p.clone())).is_ok(), "the last code is admitted");
    p[at..at + 4].copy_from_slice(&(MOTION_LIMITER.len() as u32).to_le_bytes());
    refused(p, "IFCSParams.linearLimiterType: code 6 is beyond its table of 6");
}

#[test]
fn a_curve_of_64_points_is_refused_and_63_admitted() {
    let mut f = fixture();
    let curve = &mut f.ext.as_mut().unwrap().ifcs.precision_accel_curve;
    curve.points = List((0..63).map(|i| [Signed((i as f32).to_bits()), Signed(0)]).collect());
    assert!(Bundle::decode(&pack(raw(&f))).is_ok());
    let curve = &mut f.ext.as_mut().unwrap().ifcs.precision_accel_curve;
    curve.points.0.push([Signed(64f32.to_bits()), Signed(0)]);
    refused(raw(&f), "IFCSParams.precisionAccelCurve: 64 points, more than 63");
}

#[test]
fn a_truncated_extension_and_invalid_utf8_are_refused() {
    let p = raw(&fixture());
    assert!(Bundle::decode(&pack(p[..p.len() - 1].to_vec())).is_err());
    // Schema 1's payload alone, read as schema 2, lacks the extension.
    let f = fixture();
    let v1 = (&f.hull, &f.controller, f.mass_g, f.bounding_box_record_mm, &f.ifcs, &f.thrusters, &f.aero, &f.quantum);
    refused(options().serialize(&v1).unwrap(), "flight schema 2");
    let mut p = p;
    let q = p.windows(4).position(|w| w == b"QQQQ").expect("the surface name");
    p[q..q + 4].copy_from_slice(&[0xff; 4]);
    assert!(Bundle::decode(&pack(p)).is_err(), "invalid UTF-8");
}

#[test]
fn the_sign_rule() {
    assert!(Sign::NonNeg.admits(0) && Sign::NonNeg.admits(0x8000_0000) && Sign::NonNeg.admits(0x0000_0001));
    assert!(!Sign::NonNeg.admits(0x8000_0001) && !Sign::NonNeg.admits(0xbf80_0000));
    assert!(Sign::Signed.admits(0xbf80_0000) && Sign::Signed.admits(0x7f7f_ffff));
    assert!(!Sign::Signed.admits(0x7f80_0000) && !Sign::Signed.admits(0xffc0_0000));
}
