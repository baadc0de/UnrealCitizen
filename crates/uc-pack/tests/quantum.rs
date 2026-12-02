//! The `quantum` section (kind 6, schema 1; WP-F6 §3, §12 PR 1): round trip, the wire layout in the brief's field and
//! array order, the decoder's refusals, and the fixture's pinned `jump_range` bits.
use uc_pack::flight::ext::Signed;
use uc_pack::quantum::{EFFECTS, HEAT, Profile, Quantum};
use uc_pack::{Body, Bundle, Kind, Section};

fn quantum() -> Quantum {
    serde_json::from_str(include_str!("../fixtures/quantum.json")).unwrap()
}
fn flight() -> uc_pack::Flight {
    serde_json::from_str(include_str!("../fixtures/flight.json")).unwrap()
}
fn resealed(mut body: Vec<u8>) -> Vec<u8> {
    let checksum = blake3::hash(&body);
    body.extend(checksum.as_bytes());
    body
}
/// The single section's payload of an encoded one-section bundle, and where it starts.
fn payload(bytes: &[u8], id: &str) -> (usize, Vec<u8>) {
    // Magic (8), count (8), kind (4), schema (4), id length (8) and id, payload length (8), payload.
    let len_at = 8 + 8 + 4 + 4 + 8 + id.len();
    let len = u64::from_le_bytes(bytes[len_at..len_at + 8].try_into().unwrap()) as usize;
    (len_at + 8, bytes[len_at + 8..len_at + 8 + len].to_vec())
}

#[test]
fn round_trips_with_its_kind_schema_and_summary() {
    let bundle = Bundle::single("ship", Body::Quantum(quantum()));
    assert_eq!(bundle.sections[0].schema, 1);
    assert_eq!((Kind::Quantum.code(), Kind::Quantum.schema(), Kind::Quantum.schemas()), (6, 1, &[1][..]));
    assert_eq!(Kind::Quantum.name(), "quantum");
    let bytes = bundle.encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, bundle);
    assert!(decoded.sections[0].body.contact().is_none());
    let summary = decoded.summary().unwrap();
    println!("{summary}");
    assert!(summary.starts_with("section=quantum schema=1 id=ship "), "{summary}");
    assert!(summary.contains("jump_range_bits=0x7f7ffffd"), "{summary}");
}

/// WP-F6 §3 (review r4, finding 14): the fixture carries the Golem's extracted `jumpRange`, whose bits are `0x7f7ffffd`
/// (3.4028230607370965 × 10³⁸), not `f32::MAX` (`0x7f7fffff`); the two give different bytes and digests.
#[test]
fn the_fixture_pins_the_golems_jump_range_bits() {
    let q = quantum();
    assert_eq!(q.jump_range.0, 0x7f7f_fffd);
    assert_ne!(q.jump_range.0, f32::MAX.to_bits());
    assert_eq!(f64::from(q.jump_range.value()), 3.4028230607370965e38);
    let max = Quantum { jump_range: Signed(f32::MAX.to_bits()), ..q.clone() };
    let a = Section::new("ship", Body::Quantum(q)).digest().unwrap();
    let b = Section::new("ship", Body::Quantum(max)).digest().unwrap();
    assert_ne!(a, b);
}

/// The wire layout, written here field by field from WP-F6 §3 (not from the derive): the names, both profiles (F2's
/// seven integers, then the six calibration and interdiction bits, then the eleven effect bits), the jump range, the
/// disconnect range, the fuel requirement, the five heat bits and the tank. Five distinguishable heat values and
/// eleven distinguishable effect values each sit at, and decode at, their §3 index (review r3, finding 14).
#[test]
fn the_wire_follows_the_brief_and_each_array_value_sits_at_its_index() {
    let bits = |x: f32| Signed(x.to_bits());
    let profile = |base: f32| Profile {
        drive_speed_mm_s: 1,
        engage_speed_mm_s: 2,
        stage_one_accel_mm_s2: 3,
        stage_two_accel_mm_s2: 4,
        spool_up_us: 5,
        cooldown_us: 6,
        calibration_delay_us: 7,
        calibration_rate: bits(base + 0.25),
        min_calibration_requirement: bits(base + 0.5),
        max_calibration_requirement: bits(base + 0.75),
        calibration_process_angle_limit: bits(base + 1.25),
        calibration_warning_angle_limit: bits(base + 1.5),
        interdiction_effect_time: bits(base + 1.75),
        effects: std::array::from_fn(|i| bits(base + 100.0 + i as f32)),
    };
    let q = Quantum {
        drive: "d".into(),
        tank: "tt".into(),
        normal: profile(1000.0),
        spline: profile(2000.0),
        jump_range: bits(3.5),
        disconnect_range_mm: 8,
        quantum_fuel_requirement: bits(4.5),
        heat: std::array::from_fn(|i| bits(10.0 + i as f32)),
        tank_capacity_uscu: 9,
    };
    let mut want = Vec::new();
    let text = |w: &mut Vec<u8>, s: &str| {
        w.extend((s.len() as u64).to_le_bytes());
        w.extend(s.as_bytes());
    };
    let f = |w: &mut Vec<u8>, x: f32| w.extend(x.to_bits().to_le_bytes());
    text(&mut want, "d");
    text(&mut want, "tt");
    for base in [1000.0f32, 2000.0] {
        for i in 1..=7i64 {
            want.extend(i.to_le_bytes());
        }
        for d in [0.25, 0.5, 0.75, 1.25, 1.5, 1.75] {
            f(&mut want, base + d);
        }
        for i in 0..11 {
            f(&mut want, base + 100.0 + i as f32);
        }
    }
    f(&mut want, 3.5);
    want.extend(8i64.to_le_bytes());
    f(&mut want, 4.5);
    for i in 0..5 {
        f(&mut want, 10.0 + i as f32);
    }
    want.extend(9i64.to_le_bytes());
    let bytes = Bundle::single("ship", Body::Quantum(q.clone())).encode().unwrap();
    assert_eq!(payload(&bytes, "ship").1, want, "the payload is §3's layout");
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    let Body::Quantum(back) = &decoded.sections[0].body else { panic!() };
    for (i, name) in HEAT.iter().enumerate() {
        assert_eq!(back.heat[i].value(), 10.0 + i as f32, "heat {i} ({name})");
    }
    for (i, name) in EFFECTS.iter().enumerate() {
        assert_eq!(back.normal.effects[i].value(), 1100.0 + i as f32, "normal effect {i} ({name})");
        assert_eq!(back.spline.effects[i].value(), 2100.0 + i as f32, "spline effect {i} ({name})");
    }
    assert_eq!(back, &q);
    // The fixed order, as the brief lists it.
    assert_eq!(HEAT[0], "preRampUpThermalEnergyDraw");
    assert_eq!(HEAT[4], "postRampDownThermalEnergyDraw");
    assert_eq!(EFFECTS[0], "VFXSpoolEndVelocity");
    assert_eq!(EFFECTS[10], "ShaderNodeMaxStrengthVelocity");
}

#[test]
fn the_decoder_refuses_what_it_cannot_read() {
    let good = Bundle::single("ship", Body::Quantum(quantum())).encode().unwrap();
    let body = &good[..good.len() - 32];
    // A non-finite f32 field: refused on encode, and on decode of bytes patched after the writer.
    for (what, edit) in [
        ("an infinite jump range", Box::new(|q: &mut Quantum| q.jump_range = Signed(f32::INFINITY.to_bits())) as Box<dyn Fn(&mut Quantum)>),
        ("a NaN calibration rate", Box::new(|q: &mut Quantum| q.normal.calibration_rate = Signed(f32::NAN.to_bits()))),
        ("a NaN spline effect", Box::new(|q: &mut Quantum| q.spline.effects[7] = Signed(f32::NAN.to_bits()))),
        ("an infinite heat value", Box::new(|q: &mut Quantum| q.heat[4] = Signed(f32::NEG_INFINITY.to_bits()))),
        ("a negative converted speed", Box::new(|q: &mut Quantum| q.normal.drive_speed_mm_s = -1)),
        ("a converted tank beyond F2's range", Box::new(|q: &mut Quantum| q.tank_capacity_uscu = i64::MAX)),
        ("an empty drive name", Box::new(|q: &mut Quantum| q.drive.clear())),
    ] {
        let mut q = quantum();
        edit(&mut q);
        let e = Bundle::single("ship", Body::Quantum(q)).encode().expect_err(what);
        println!("{what}: {e:#}");
    }
    // The jump range's bits patched to +∞ in the encoded payload (resealed): the decoder's own check refuses it.
    let (at, p) = payload(body, "ship");
    let jr = 0x7f7f_fffdu32.to_le_bytes();
    let off = p.windows(4).position(|w| w == jr).expect("the jump range's bits");
    let mut patched = body.to_vec();
    patched[at + off..at + off + 4].copy_from_slice(&f32::INFINITY.to_bits().to_le_bytes());
    let e = Bundle::decode(&resealed(patched)).unwrap_err();
    assert!(format!("{e:#}").contains("jump_range"), "{e:#}");
    // Trailing bytes inside the section's payload: refused.
    let len_at = at - 8;
    let len = u64::from_le_bytes(body[len_at..at].try_into().unwrap());
    let mut longer = body[..len_at].to_vec();
    longer.extend((len + 1).to_le_bytes());
    longer.extend(&body[at..]);
    longer.push(0);
    assert!(Bundle::decode(&resealed(longer)).is_err());
    // An unknown schema: refused on decode (the wire's schema word set to 2) and on encode.
    let schema_at = 8 + 8 + 4;
    let mut two = body.to_vec();
    two[schema_at..schema_at + 4].copy_from_slice(&2u32.to_le_bytes());
    let e = Bundle::decode(&resealed(two)).unwrap_err();
    assert!(e.to_string().contains("unknown quantum section schema 2"), "{e:#}");
    let s2 = Bundle { sections: vec![Section { id: "ship".into(), schema: 2, body: Body::Quantum(quantum()) }] };
    assert!(s2.encode().is_err());
    assert!(s2.check_sections().is_err(), "in-memory admission applies the same rule");
}

/// WP-F6 §3 (review r18, finding 1): the committed fixtures agree where kind 3 mirrors kind 6, the Golem's spline
/// profile (500,000,000 mm/s) included.
#[test]
fn the_flight_fixture_mirrors_the_quantum_fixture() {
    let f = flight().quantum;
    let q = quantum();
    assert_eq!((f.drive.as_str(), f.tank.as_str()), (q.drive.as_str(), q.tank.as_str()));
    for (k3, k6) in [(&f.params, &q.normal), (&f.spline, &q.spline)] {
        assert_eq!(
            [k3.drive_speed_mm_s, k3.engage_speed_mm_s, k3.stage_one_accel_mm_s2, k3.stage_two_accel_mm_s2, k3.spool_up_us, k3.cooldown_us, k3.calibration_delay_us],
            [k6.drive_speed_mm_s, k6.engage_speed_mm_s, k6.stage_one_accel_mm_s2, k6.stage_two_accel_mm_s2, k6.spool_up_us, k6.cooldown_us, k6.calibration_delay_us]
        );
    }
    assert_eq!(f.spline.drive_speed_mm_s, 500_000_000);
    assert_eq!((f.disconnect_range_mm, f.tank_capacity_uscu), (q.disconnect_range_mm, q.tank_capacity_uscu));
}

/// WP-F2's writer stores a converted field only when its rounded magnitude is strictly below 9 × 10¹⁸ (`fixed`), so the
/// section's range is `0 ..< 9 × 10¹⁸`: the bound is refused by encode, by decode (bytes patched after the writer) and by
/// in-memory admission, and one below it is admitted (code review r1).
#[test]
fn converted_fields_stop_strictly_below_the_f2_bound() {
    use uc_pack::quantum::CONVERTED_MAX;
    let with = |v: i64| {
        let mut q = quantum();
        q.disconnect_range_mm = v;
        q.tank_capacity_uscu = v;
        Bundle::single("ship", Body::Quantum(q))
    };
    assert!(with(CONVERTED_MAX - 1).encode().is_ok());
    assert!(with(CONVERTED_MAX - 1).check_sections().is_ok());
    let e = with(CONVERTED_MAX).encode().unwrap_err();
    assert!(format!("{e:#}").contains("9 × 10¹⁸"), "{e:#}");
    assert!(with(CONVERTED_MAX).check_sections().is_err(), "in-memory admission applies the same rule");
    // Decode: the tank capacity patched from one below the bound to the bound itself.
    let below = with(CONVERTED_MAX - 1).encode().unwrap();
    let body = &below[..below.len() - 32];
    let (at, p) = payload(body, "ship");
    let needle = (CONVERTED_MAX - 1).to_le_bytes();
    let off = p.windows(8).rposition(|w| w == needle).expect("the tank capacity's bytes");
    let mut patched = body.to_vec();
    patched[at + off..at + off + 8].copy_from_slice(&CONVERTED_MAX.to_le_bytes());
    let e = Bundle::decode(&resealed(patched)).unwrap_err();
    assert!(format!("{e:#}").contains("9 × 10¹⁸"), "{e:#}");
}
