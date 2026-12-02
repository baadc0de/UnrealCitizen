//! Synthetic geometry is independent of the archive and the host text conventions; the v2 container refuses what it
//! cannot read completely.
use uc_pack::{Body, Bundle, Kind, Pack};

fn platform() -> Pack {
    let source = include_str!("../fixtures/platform.json").replace("\r\n", "\n");
    serde_json::from_str(&source).unwrap()
}
fn vehicle() -> Pack {
    serde_json::from_str(&include_str!("../fixtures/vehicle.json").replace("\r\n", "\n")).unwrap()
}
/// Recompute the trailer after editing the bytes before it, so only the edit can make decoding fail.
fn resealed(mut body: Vec<u8>) -> Vec<u8> {
    let checksum = blake3::hash(&body);
    body.extend(checksum.as_bytes());
    body
}

#[test]
fn content_identity_and_codec() {
    let source = include_str!("../fixtures/platform.json").replace("\r\n", "\n");
    let crlf: Pack = serde_json::from_str(&source.replace('\n', "\r\n")).unwrap();
    let bundle = Bundle::single("platform", Body::Environment(platform()));
    let bytes = bundle.encode().unwrap();
    assert_eq!(
        bytes,
        Bundle::single("platform", Body::Environment(crlf))
            .encode()
            .unwrap()
    );
    assert_eq!(&bytes[..8], b"UCPACK\0\x02");
    let (decoded, digest) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, bundle);
    assert_eq!(digest.as_bytes(), &bytes[bytes.len() - 32..]);
    assert_eq!(
        digest.to_hex().as_str(),
        "54f4415bfd7ac9b4a412c90c31090cc3dd71c10cd6c27f48a946141b6f5805ef"
    );
    // Extra bytes must fail even with a newly computed, valid checksum.
    let mut extra = bytes[..bytes.len() - 32].to_vec();
    extra.push(0);
    assert!(Bundle::decode(&resealed(extra)).is_err());
    for i in [0, 7, 8, bytes.len() / 2, bytes.len() - 1] {
        let mut damaged = bytes.clone();
        damaged[i] ^= 1;
        assert!(Bundle::decode(&damaged).is_err(), "byte {i} flipped");
    }
    assert!(Bundle::decode(&bytes[..bytes.len() - 1]).is_err());
}

#[test]
fn refuses_v1_and_unknown_sections() {
    let bytes = Bundle::single("platform", Body::Environment(platform()))
        .encode()
        .unwrap();
    // A v1 file (its magic) is refused by name, whatever follows.
    let mut v1 = bytes[..bytes.len() - 32].to_vec();
    v1[7] = 1;
    let err = Bundle::decode(&resealed(v1)).unwrap_err().to_string();
    assert!(err.contains("v1"), "{err}");
    // Layout: magic (8), section count (u64), then the first section's kind (u32) and schema (u32).
    let body = &bytes[..bytes.len() - 32];
    assert_eq!(&body[16..20], &Kind::Environment.code().to_le_bytes());
    assert_eq!(&body[20..24], &Kind::Environment.schema().to_le_bytes());
    let mut kind = body.to_vec();
    kind[16..20].copy_from_slice(&99u32.to_le_bytes());
    let err = Bundle::decode(&resealed(kind)).unwrap_err().to_string();
    assert!(err.contains("unknown section kind 99"), "{err}");
    let mut schema = body.to_vec();
    schema[20..24].copy_from_slice(&2u32.to_le_bytes());
    let err = Bundle::decode(&resealed(schema)).unwrap_err().to_string();
    assert!(err.contains("schema 2"), "{err}");
    // A vehicle payload read as an environment is still a contact frame: kinds are the writer's word, so swapping
    // them changes the identity, which is why the digest covers the kind.
    let mut swapped = body.to_vec();
    swapped[16..20].copy_from_slice(&Kind::Vehicle.code().to_le_bytes());
    let (other, digest) = Bundle::decode(&resealed(swapped)).unwrap();
    assert_eq!(other.sections[0].body.kind(), Kind::Vehicle);
    assert_ne!(digest, Bundle::decode(&bytes).unwrap().1);
}

fn flight() -> uc_pack::Flight {
    use uc_pack::flight::*;
    let profile = QuantumProfile {
        drive_speed_mm_s: 219_200_000_000,
        engage_speed_mm_s: 1_500_000,
        stage_one_accel_mm_s2: 10_246_910_000,
        stage_two_accel_mm_s2: 24_495_000_000,
        spool_up_us: 5_300_000,
        cooldown_us: 14_400_000,
        calibration_delay_us: 1_500_000,
    };
    let afterburner = Afterburner {
        accel_positive_ppm: [1_550_000, 1_300_000, 1_300_000],
        accel_negative_ppm: [1_400_000, 1_300_000, 1_350_000],
        speed_positive_ppm: [1_000_000; 3],
        speed_negative_ppm: [1_000_000; 3],
        angular_accel_ppm: [1_200_000; 3],
        angular_velocity_ppm: [1_200_000; 3],
        linear_time_to_full_ppm: [1_000_000; 3],
        angular_time_to_full_ppm: [1_000_000; 3],
    };
    Flight {
        hull: "synthetic_hull".into(),
        controller: "synthetic_controller".into(),
        mass_g: 69_217_000,
        bounding_box_record_mm: [15_500, 7_000, 5_000],
        ifcs: Ifcs {
            scm_speed_mm_s: 203_000,
            boost_forward_mm_s: 280_000,
            boost_backward_mm_s: 210_000,
            max_speed_mm_s: 1_010_000,
            max_angular_udeg_s: [140_000_000, 43_000_000, 43_000_000],
            profile_angular_udeg_s: [200_000_000, 60_000_000, 60_000_000],
            linear_max_accel_mm_s2: 400_000,
            rotation_max_accel_udeg_s2: [400_000_000; 3],
            afterburner: afterburner.clone(),
            afterburner_new: Some(afterburner),
        },
        thrusters: vec![
            Thruster {
                port: "main".into(),
                item: "synthetic_main".into(),
                group: "Main".into(),
                capacity_mn: 3_352_000_000,
                capacity_new_mn: 0,
                flags: "main rear uneditable".into(),
                axes: vec![],
                retro: false,
                main_rear: true,
            },
            Thruster {
                port: "retro".into(),
                item: "synthetic_retro".into(),
                group: "Retro".into(),
                capacity_mn: 1_305_000_000,
                capacity_new_mn: 0,
                flags: "-y retro uneditable".into(),
                axes: vec![Direction::NegX],
                retro: true,
                main_rear: false,
            },
        ],
        aero: Aero {
            base_drag_ppm: 1_200_000,
            base_lift_ppm: 8_000_000,
            drag_multiplier_ppm: 5_000_000,
            lift_multiplier_ppm: 7_000_000,
            control_surface_min_lin_speed_mm_s: 30_000,
            surfaces: vec![AeroSurface {
                name: "HorizontalFuselage".into(),
                size_mm: [4_500, 16_000],
                offset_mm: [0; 3],
                orientation_record_udeg: [0, 90_000_000, 0],
                peak_lift_ppm: 1_100_000,
                critical_angle_udeg: 16_000_000,
                fully_stalled_angle_udeg: 20_000_000,
                parent_part: String::new(),
            }],
        },
        quantum: Quantum {
            drive: "synthetic_drive".into(),
            tank: "synthetic_tank".into(),
            params: profile.clone(),
            spline: profile,
            disconnect_range_mm: 20_646_000,
            tank_capacity_uscu: 1_000_000,
        },
        ext: Some(ext(1, 2)),
    }
}

/// The fixture's schema-2 extension with `surfaces` and `thrusters` entries (the fixture's first ones, repeated).
fn ext(surfaces: usize, thrusters: usize) -> uc_pack::flight::FlightExt {
    use uc_pack::flight::ext::*;
    let fixture: uc_pack::Flight = serde_json::from_str(include_str!("../fixtures/flight.json")).unwrap();
    let mut ext = fixture.ext.expect("the fixture is schema 2");
    let surface = SurfaceExt {
        detach_parent_part_name: Name(String::new()),
        flat_plate_surface: Flag(true),
        flat_plate_multiplier: NonNeg(0.5f32.to_bits()),
        min_lift: NonNeg(0.6f32.to_bits()),
        lift_level_flight: NonNeg(0),
        negative_aoa_multiplier: NonNeg(1f32.to_bits()),
        torque_multiplier: [NonNeg(1f32.to_bits()); 3],
    };
    ext.surfaces = List(vec![surface; surfaces]);
    ext.thrusters = List(vec![ext.thrusters.0[0].clone(); thrusters]);
    ext
}

#[test]
fn flight_sections_round_trip_and_validate() {
    let ship = Bundle::merge([
        Bundle::single("ship", Body::Vehicle(vehicle())),
        Bundle::single("ship", Body::Flight(flight())),
    ])
    .unwrap();
    let bytes = ship.encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, ship);
    assert_eq!(decoded.sections[1].body.kind(), Kind::Flight);
    assert_eq!(Kind::Flight.code(), 3);
    // A flight section is not a contact frame: the vehicle lookup still finds the one contact section.
    assert!(decoded.sections[1].body.contact().is_none());
    assert_eq!(decoded.contact(Kind::Vehicle).unwrap().0, "ship");
    // Validation on write and read: a repeated port, no mass.
    let mut repeated = flight();
    repeated.thrusters[1].port = "main".into();
    assert!(
        Bundle::single("ship", Body::Flight(repeated))
            .encode()
            .is_err()
    );
    let mut massless = flight();
    massless.mass_g = 0;
    assert!(
        Bundle::single("ship", Body::Flight(massless))
            .encode()
            .is_err()
    );
    // A flight payload is decoded completely: a byte more inside the section (resealed) is refused.
    let single = Bundle::single("ship", Body::Flight(flight()))
        .encode()
        .unwrap();
    let body = &single[..single.len() - 32];
    // Layout: magic (8), count (8), kind (4), schema (4), id length (8) + "ship" (4), payload length (8), payload.
    let len_at = 8 + 8 + 4 + 4 + 8 + 4;
    let len = u64::from_le_bytes(body[len_at..len_at + 8].try_into().unwrap());
    let mut longer = body[..len_at].to_vec();
    longer.extend((len + 1).to_le_bytes());
    longer.extend(&body[len_at + 8..]);
    longer.push(0);
    assert!(Bundle::decode(&resealed(longer)).is_err());
}

#[test]
fn sections_are_unique_and_merge_in_order() {
    let room = Bundle::single("room", Body::Environment(platform()));
    let ship = Bundle::single("ship", Body::Vehicle(vehicle()));
    let merged = Bundle::merge([ship.clone(), room.clone()]).unwrap();
    assert_eq!(merged.sections.len(), 2);
    assert_eq!(merged.sections[0].id, "ship");
    assert_eq!(merged.sections[1].id, "room");
    let (decoded, digest) = Bundle::decode(&merged.encode().unwrap()).unwrap();
    assert_eq!(decoded, merged);
    // Order is part of the identity.
    let reversed = Bundle::merge([room.clone(), ship.clone()]).unwrap();
    assert_ne!(
        Bundle::decode(&reversed.encode().unwrap()).unwrap().1,
        digest
    );
    // A section's own digest does not depend on its neighbours.
    assert_eq!(
        merged.sections[1].digest().unwrap(),
        room.sections[0].digest().unwrap()
    );
    assert_eq!(merged.contact(Kind::Vehicle).unwrap().0, "ship");
    assert_eq!(merged.contact(Kind::Environment).unwrap().0, "room");
    // The same (kind, id) twice is refused; the same id under another kind is not.
    assert!(Bundle::merge([room.clone(), room.clone()]).is_err());
    let same_id = Bundle::single("room", Body::Vehicle(vehicle()));
    let both = Bundle::merge([room.clone(), same_id]).unwrap();
    assert!(both.encode().is_ok());
    // Several sections of one kind: a contact lookup must not pick one silently.
    let two_rooms =
        Bundle::merge([room, Bundle::single("hall", Body::Environment(platform()))]).unwrap();
    assert!(two_rooms.contact(Kind::Environment).is_err());
    assert!(two_rooms.contact(Kind::Vehicle).is_err());
    // Nothing to write, or a section without an id.
    assert!(Bundle { sections: vec![] }.encode().is_err());
    assert!(
        Bundle::single("", Body::Vehicle(vehicle()))
            .encode()
            .is_err()
    );
}

/// Flight schema 1's fields as WP-F2 wrote them: its derived struct, so schema 1's bytes are compared with the layout
/// they had before schema 2 existed.
#[derive(serde::Serialize)]
struct Schema1<'a> {
    hull: &'a str,
    controller: &'a str,
    mass_g: i64,
    bounding_box_record_mm: [i64; 3],
    ifcs: &'a uc_pack::flight::Ifcs,
    thrusters: &'a [uc_pack::flight::Thruster],
    aero: &'a uc_pack::flight::Aero,
    quantum: &'a uc_pack::flight::Quantum,
}
/// The payload of a single-section bundle's section.
fn payload(bytes: &[u8]) -> Vec<u8> {
    // Layout: magic (8), count (8), kind (4), schema (4), id length (8) + id, payload length (8), payload.
    let id_len = u64::from_le_bytes(bytes[24..32].try_into().unwrap()) as usize;
    let at = 32 + id_len;
    let len = u64::from_le_bytes(bytes[at..at + 8].try_into().unwrap()) as usize;
    bytes[at + 8..at + 8 + len].to_vec()
}

/// WP-F5 §5.2: schema 1 still encodes exactly as WP-F2 did and still decodes; schema 2 is schema 1's bytes followed by
/// the extension; the writer's current flight schema is 2, and a section keeps the schema its wire named.
#[test]
fn flight_schema_2_extends_schema_1_which_still_decodes() {
    use bincode::Options;
    use uc_pack::Section;
    assert_eq!(Kind::Flight.schema(), 2);
    assert_eq!(Kind::Flight.schemas(), &[1, 2]);
    let f2 = flight();
    let f1 = uc_pack::Flight { ext: None, ..f2.clone() };
    let one = Bundle { sections: vec![Section { id: "ship".into(), schema: 1, body: Body::Flight(f1.clone()) }] };
    let two = Bundle::single("ship", Body::Flight(f2.clone()));
    assert_eq!(two.sections[0].schema, 2);
    let (b1, b2) = (one.encode().unwrap(), two.encode().unwrap());
    let old = Schema1 {
        hull: &f1.hull,
        controller: &f1.controller,
        mass_g: f1.mass_g,
        bounding_box_record_mm: f1.bounding_box_record_mm,
        ifcs: &f1.ifcs,
        thrusters: &f1.thrusters,
        aero: &f1.aero,
        quantum: &f1.quantum,
    };
    let options = bincode::DefaultOptions::new().with_fixint_encoding().with_little_endian();
    let (p1, p2) = (payload(&b1), payload(&b2));
    assert_eq!(p1, options.serialize(&old).unwrap(), "schema 1's payload is WP-F2's");
    assert_eq!(p2[..p1.len()], p1[..], "schema 2 starts with schema 1");
    assert_eq!(p2[p1.len()..], options.serialize(f2.ext.as_ref().unwrap()).unwrap()[..]);
    for (bytes, bundle, schema) in [(&b1, &one, 1), (&b2, &two, 2)] {
        let (decoded, _) = Bundle::decode(bytes).unwrap();
        assert_eq!(&decoded, bundle);
        assert_eq!(decoded.sections[0].schema, schema);
        assert_eq!(decoded.encode().unwrap(), *bytes, "re-encodes to the same bytes");
    }
    assert_ne!(one.sections[0].digest().unwrap(), two.sections[0].digest().unwrap());
    // Each schema holds the extension exactly in schema 2; every refusal names it, on encode and in memory alike.
    let refusals = [
        (Section { id: "ship".into(), schema: 1, body: Body::Flight(f2.clone()) }, "schema-1 flight section holds"),
        (Section { id: "ship".into(), schema: 2, body: Body::Flight(f1.clone()) }, "lacks its extension"),
        (
            Section::new("ship", Body::Flight(uc_pack::Flight { ext: Some(ext(0, 2)), ..f2.clone() })),
            "0 surface entries for 1",
        ),
        (
            Section::new("ship", Body::Flight(uc_pack::Flight { ext: Some(ext(1, 3)), ..f2.clone() })),
            "3 thruster entries for 2",
        ),
        (
            Section::new("ship", Body::Flight({
                let mut f = f2.clone();
                f.ifcs.afterburner_new = None;
                f
            })),
            "afterburnerNew",
        ),
    ];
    for (section, why) in refusals {
        let e = format!("{:#}", Bundle { sections: vec![section.clone()] }.encode().unwrap_err());
        assert!(e.contains(why), "{e}");
        let e = format!("{:#}", Bundle { sections: vec![section] }.check_sections().unwrap_err());
        assert!(e.contains(why), "{e}");
    }
}

/// WP-F5 §8 "Unused fields": C leaves round-trip bit for bit, −0.0 and a subnormal included; changing one changes the
/// section digest.
#[test]
fn carried_leaves_round_trip_bit_for_bit() {
    let mut f = flight();
    let ext = f.ext.as_mut().unwrap();
    ext.ifcs.scm_max_drag_multiplier.0 = 0x8000_0000; // −0.0
    ext.ifcs.torque_distance_threshold.0 = 0x8000_0001; // the smallest negative subnormal (Signed)
    ext.ifcs.precision_landing_multiplier.0 = 0x0000_0001; // the smallest positive subnormal
    ext.ifcs.atmospheric_flight.aerodynamics.stall_speed_modifier.0 = 0x3f80_0001; // 1 + 2⁻²³
    let bundle = Bundle::single("ship", Body::Flight(f.clone()));
    let (decoded, digest) = Bundle::decode(&bundle.encode().unwrap()).unwrap();
    let Body::Flight(back) = &decoded.sections[0].body else { panic!() };
    let back = back.ext.as_ref().unwrap();
    assert_eq!(back.ifcs.scm_max_drag_multiplier.0, 0x8000_0000);
    assert_eq!(back.ifcs.torque_distance_threshold.0, 0x8000_0001);
    assert_eq!(back.ifcs.precision_landing_multiplier.0, 0x0000_0001);
    assert_eq!(back.ifcs.atmospheric_flight.aerodynamics.stall_speed_modifier.0, 0x3f80_0001);
    assert_eq!(decoded, bundle);
    let mut g = f;
    g.ext.as_mut().unwrap().ifcs.atmospheric_flight.aerodynamics.stall_speed_modifier.0 = 0x3f80_0000;
    let other = Bundle::single("ship", Body::Flight(g));
    assert_ne!(Bundle::decode(&other.encode().unwrap()).unwrap().1, digest);
    assert_ne!(other.sections[0].digest().unwrap(), bundle.sections[0].digest().unwrap());
}
