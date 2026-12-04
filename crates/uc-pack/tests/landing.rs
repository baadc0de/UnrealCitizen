//! The `landing` section (kind 9, schema 1; WP-F7 §2, §17 PR 1): round trip, the golden bytes of §2's wire layout
//! (written here field by field, not from the derive), the client's sanitation as the decoder recomputes it, and the
//! codec's refusals (non-finite bits, lengths out of order or not the sanitised raw lengths, more than 32 gears, an
//! inconsistent empty system, a support id on a springless gear, trailing bytes, an unknown schema).
use uc_pack::flight::ext::Signed;
use uc_pack::landing::{GEARS_MAX, Gear, Landing, Spring, lengths_mm, sanitise};
use uc_pack::{Body, Bundle, Kind, Section};

fn bits(x: f32) -> Signed {
    Signed(x.to_bits())
}
fn spring(raw: [f32; 3], base: f32) -> Spring {
    Spring {
        raw_lengths: raw.map(bits),
        lengths_mm: lengths_mm(raw.map(bits)).unwrap(),
        stiffness: bits(base + 1.0),
        damping: bits(base + 2.0),
        offset: [bits(base + 3.0), bits(base + 4.0), bits(base + 5.0)],
        rotational_offset: [bits(base + 6.0), bits(base + 7.0), bits(base + 8.0)],
        spring_bone: format!("spring_{base}"),
        follow_bone_animation: base > 150.0,
    }
}
/// §2's synthetic system: `allowReverseDockingRequest` true, a command module present, two sprung gears and one
/// springless gear of mass 12.5.
fn synthetic() -> Landing {
    Landing {
        system: "TEST_LandingSystem".into(),
        system_guid: std::array::from_fn(|i| i as u8 + 1),
        altitude_to_extra_gears: bits(25.0),
        allow_reverse_docking_request: true,
        command_module: true,
        gears: vec![
            Gear { support: "gear_front".into(), bone: "gear_front".into(), mass: bits(100.0), spring: Some(spring([0.3, 0.69, 1.0], 100.0)) },
            Gear { support: "gear_rear".into(), bone: "gear_rear".into(), mass: bits(200.0), spring: Some(spring([0.826, 1.21, 1.527], 200.0)) },
            Gear { support: String::new(), bone: "gear_spare".into(), mass: bits(12.5), spring: None },
        ],
        null_slots: 1,
    }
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
fn text(w: &mut Vec<u8>, s: &str) {
    w.extend((s.len() as u64).to_le_bytes());
    w.extend(s.as_bytes());
}
fn f(w: &mut Vec<u8>, x: f32) {
    w.extend(x.to_bits().to_le_bytes());
}

#[test]
fn round_trips_with_its_kind_schema_and_summary() {
    assert_eq!((Kind::Landing.code(), Kind::Landing.schema(), Kind::Landing.schemas()), (9, 1, &[1][..]));
    assert_eq!(Kind::Landing.name(), "landing");
    for l in [synthetic(), Landing::none()] {
        let bundle = Bundle::single("ship", Body::Landing(l));
        let bytes = bundle.encode().unwrap();
        let (decoded, _) = Bundle::decode(&bytes).unwrap();
        assert_eq!(decoded, bundle);
        assert!(decoded.sections[0].body.contact().is_none());
        let summary = decoded.summary().unwrap();
        println!("{summary}");
        assert!(summary.starts_with("section=landing schema=1 id=ship "), "{summary}");
    }
    let l = synthetic();
    assert_eq!(l.n(), 2, "the springless gear is not counted");
    assert_eq!(l.sprung().map(|(g, _)| g.support.as_str()).collect::<Vec<_>>(), ["gear_front", "gear_rear"]);
}

/// The golden bytes of §2's wire layout for the synthetic system and the empty one (findings r3-12, r4-6).
#[test]
fn the_wire_is_the_briefs_layout() {
    let mut want = Vec::new();
    text(&mut want, "TEST_LandingSystem");
    want.extend((1..=16u8).collect::<Vec<_>>());
    f(&mut want, 25.0);
    want.push(1); // allowReverseDockingRequest
    want.push(1); // command module present
    want.extend(3u64.to_le_bytes());
    for (name, mass, raw, base, mm) in [
        ("gear_front", 100.0f32, [0.3f32, 0.69, 1.0], 100.0f32, [300i64, 690, 1_000]),
        ("gear_rear", 200.0, [0.826, 1.21, 1.527], 200.0, [826, 1_210, 1_527]),
    ] {
        text(&mut want, name); // support
        text(&mut want, name); // bone
        f(&mut want, mass);
        want.push(1); // Some(spring)
        for r in raw {
            f(&mut want, r);
        }
        for v in mm {
            want.extend(v.to_le_bytes());
        }
        for d in [1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0] {
            f(&mut want, base + d);
        }
        text(&mut want, &format!("spring_{base}"));
        want.push(u8::from(base > 150.0));
    }
    text(&mut want, "");
    text(&mut want, "gear_spare");
    f(&mut want, 12.5);
    want.push(0); // None
    want.extend(1u32.to_le_bytes()); // null_slots
    let bytes = Bundle::single("ship", Body::Landing(synthetic())).encode().unwrap();
    assert_eq!(payload(&bytes, "ship").1, want, "the payload is §2's layout");

    // The empty system: an empty name, a zero GUID, zero bits, both flags false, no gears, no null slots.
    let mut empty = Vec::new();
    text(&mut empty, "");
    empty.extend([0u8; 16]);
    empty.extend(0u32.to_le_bytes());
    empty.extend([0u8, 0u8]);
    empty.extend(0u64.to_le_bytes());
    empty.extend(0u32.to_le_bytes());
    let bytes = Bundle::single("ship", Body::Landing(Landing::none())).encode().unwrap();
    assert_eq!(payload(&bytes, "ship").1, empty);
}

/// The client's sanitation, then F2's rounding (row F7-7): a reversed min and max are swapped, a target ≤ 0 becomes the
/// min, a target outside `[min, max]` is clamped; ordered lengths pass unchanged.
#[test]
fn the_sanitation_is_the_clients_order() {
    assert_eq!(sanitise([0.3, 0.69, 1.0]), [0.3, 0.69, 1.0]);
    assert_eq!(sanitise([1.0, 0.69, 0.3]), [0.3, 0.69, 1.0], "a reversed min and max swapped");
    assert_eq!(sanitise([0.3, 0.0, 1.0]), [0.3, 0.3, 1.0], "a zero target becomes the min");
    assert_eq!(sanitise([0.3, -0.5, 1.0]), [0.3, 0.3, 1.0], "a negative target becomes the min");
    assert_eq!(sanitise([0.3, -0.0, 1.0]), [0.3, 0.3, 1.0], "−0 is ≤ 0");
    assert_eq!(sanitise([0.3, 2.0, 1.0]), [0.3, 1.0, 1.0], "a target above the max is clamped");
    assert_eq!(sanitise([0.3, 0.1, 1.0]), [0.3, 0.3, 1.0], "a target below the min is clamped");
    assert_eq!(sanitise([1.0, -1.0, 0.3]), [0.3, 0.3, 1.0], "swap, then the min");
    // F2's rounding of the widened f32: 0.69 is 0.68999999761… → 690 mm; half away at an exact half.
    assert_eq!(lengths_mm([0.69f32, 0.69, 0.69].map(bits)).unwrap(), [690; 3]);
    assert_eq!(lengths_mm([0.0005f32, 0.0015, 0.0025].map(bits)).unwrap().map(|v| v.signum()), [1; 3]);
    assert_eq!(lengths_mm([-0.5f32, 0.0, 0.25].map(bits)).unwrap(), [-500, -500, 250], "a negative min is the rules' to refuse");
    assert!(lengths_mm([f32::NAN, 0.5, 1.0].map(bits)).is_err());
}

#[test]
fn the_decoder_refuses_what_it_cannot_read() {
    type Edit = Box<dyn Fn(&mut Landing)>;
    for (what, edit, needle) in [
        ("an infinite mass", Box::new(|l: &mut Landing| l.gears[2].mass = bits(f32::INFINITY)) as Edit, "mass"),
        ("a NaN stiffness", Box::new(|l: &mut Landing| l.gears[0].spring.as_mut().unwrap().stiffness = Signed(f32::NAN.to_bits())), "stiffness"),
        ("a NaN raw length", Box::new(|l: &mut Landing| l.gears[1].spring.as_mut().unwrap().raw_lengths[1] = Signed(f32::NAN.to_bits())), "lengthTarget"),
        ("an infinite altitude", Box::new(|l: &mut Landing| l.altitude_to_extra_gears = bits(f32::NEG_INFINITY)), "altitudeToExtraGears"),
        ("a NaN rotational offset", Box::new(|l: &mut Landing| l.gears[0].spring.as_mut().unwrap().rotational_offset[2] = Signed(0x7fc0_0001)), "rotationalOffset"),
        ("lengths out of order", Box::new(|l: &mut Landing| l.gears[0].spring.as_mut().unwrap().lengths_mm = [300, 1_000, 690]), "out of order"),
        ("lengths not the sanitised raw ones", Box::new(|l: &mut Landing| l.gears[0].spring.as_mut().unwrap().lengths_mm = [300, 691, 1_000]), "sanitation"),
        ("a springless gear naming a support", Box::new(|l: &mut Landing| l.gears[2].support = "gear_spare".into()), "springless"),
        ("a sprung gear without its support", Box::new(|l: &mut Landing| l.gears[0].support.clear()), "names its support"),
        ("an empty bone", Box::new(|l: &mut Landing| l.gears[2].bone.clear()), "bone"),
        ("an empty system with gears", Box::new(|l: &mut Landing| l.system.clear()), "empty form"),
        (
            "33 gears",
            Box::new(|l: &mut Landing| {
                let g = l.gears[2].clone();
                l.gears = vec![g; GEARS_MAX + 1];
            }),
            "33 gears",
        ),
    ] {
        let mut l = synthetic();
        edit(&mut l);
        let e = Bundle::single("ship", Body::Landing(l.clone())).encode().expect_err(what);
        let msg = format!("{e:#}");
        println!("{what}: {msg}");
        assert!(msg.contains(needle), "{what}: {msg}");
        assert!(Bundle::single("ship", Body::Landing(l)).check_sections().is_err(), "{what}: in-memory admission");
    }
    // 32 gears are admitted.
    let mut l = synthetic();
    l.gears = vec![l.gears[2].clone(); GEARS_MAX];
    Bundle::single("ship", Body::Landing(l)).encode().unwrap();

    let good = Bundle::single("ship", Body::Landing(synthetic())).encode().unwrap();
    let body = &good[..good.len() - 32];
    let (at, p) = payload(body, "ship");
    // The front gear's target (690 mm) patched to 691 after the writer: the decoder recomputes it and refuses.
    let target = 690i64.to_le_bytes();
    let off = p.windows(8).position(|w| w == target).expect("the front gear's target");
    let mut patched = body.to_vec();
    patched[at + off..at + off + 8].copy_from_slice(&691i64.to_le_bytes());
    let e = Bundle::decode(&resealed(patched)).unwrap_err();
    assert!(format!("{e:#}").contains("sanitation"), "{e:#}");
    // A bool byte of 2 (allowReverseDockingRequest): refused.
    let flag_at = at + 8 + "TEST_LandingSystem".len() + 16 + 4;
    assert_eq!(body[flag_at], 1);
    let mut two = body.to_vec();
    two[flag_at] = 2;
    assert!(Bundle::decode(&resealed(two)).is_err());
    // Trailing bytes inside the section's payload: refused.
    let len_at = at - 8;
    let len = u64::from_le_bytes(body[len_at..at].try_into().unwrap());
    let mut longer = body[..len_at].to_vec();
    longer.extend((len + 1).to_le_bytes());
    longer.extend(&body[at..]);
    longer.push(0);
    assert!(Bundle::decode(&resealed(longer)).is_err());
    // An unknown schema: refused on decode and on encode.
    let schema_at = 8 + 8 + 4;
    let mut s2 = body.to_vec();
    s2[schema_at..schema_at + 4].copy_from_slice(&2u32.to_le_bytes());
    let e = Bundle::decode(&resealed(s2)).unwrap_err();
    assert!(e.to_string().contains("unknown landing section schema 2"), "{e:#}");
    let s2 = Bundle { sections: vec![Section { id: "ship".into(), schema: 2, body: Body::Landing(synthetic()) }] };
    assert!(s2.encode().is_err());
}

/// Review round 3 of PR #111 (Astra, finding 5): a length whose rounded millimetres leave `i64` is refused by the
/// shared conversion (no saturating cast), so the codec never certifies a wrong raw-to-mm conversion; the largest
/// representable length converts exactly.
#[test]
fn an_unrepresentable_length_is_refused() {
    let big = 2f32.powi(54); // 1.8 × 10¹⁹ mm
    assert!(uc_pack::landing::mm(big).is_err());
    assert!(lengths_mm([0.0, 0.0, big].map(bits)).is_err());
    let mut l = synthetic();
    let s = l.gears[0].spring.as_mut().unwrap();
    s.raw_lengths = [0.0f32, 0.0, big].map(bits);
    s.lengths_mm = [0, 0, i64::MAX];
    let e = Bundle::single("ship", Body::Landing(l)).encode().unwrap_err();
    println!("{e:#}");
    // 2⁵² m is 4.5 × 10¹⁸ mm: below 2⁶³, exact.
    assert_eq!(uc_pack::landing::mm(2f32.powi(52)).unwrap(), 4_503_599_627_370_496_000);
}
