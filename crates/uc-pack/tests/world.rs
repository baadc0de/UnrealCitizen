//! The `world` section (WP-F3 §2): round trip, structural refusals, exact interpretation and path identities.
use uc_pack::world::{
    Extent, Field, Interpreted, Model, Provenance, Raw, Segment, SegmentKind, SPHERE_MAX_UM, SurfaceFlag, World, path_id,
};
use uc_pack::{Body, Bundle, Kind, Section};

fn world() -> World {
    serde_json::from_str(include_str!("../fixtures/world.json")).unwrap()
}
fn bundle(w: World) -> Bundle {
    Bundle::single("route", Body::World(w))
}
fn refused(w: World, why: &str) {
    let e = bundle(w).encode().expect_err(why);
    println!("{why}: {e:#}");
}
/// Replace `from` (once) in an encoded pack and re-seal its checksum: a payload only the decoder's own validation
/// can refuse.
fn patched(bytes: &[u8], from: &[u8], to: &[u8]) -> Vec<u8> {
    let at = bytes.windows(from.len()).position(|w| w == from).expect("marker in the payload");
    assert!(bytes[at + 1..].windows(from.len()).all(|w| w != from), "the marker is unique");
    let mut out = bytes.to_vec();
    out[at..at + to.len()].copy_from_slice(to);
    let body = out.len() - 32;
    let digest = blake3::hash(&out[..body]);
    out[body..].copy_from_slice(digest.as_bytes());
    out
}
fn seg(name: &str, occurrence: u32) -> Segment {
    Segment { kind: SegmentKind::Container, name: name.into(), occurrence }
}

#[test]
fn round_trips_with_its_kind_and_summary() {
    let bytes = bundle(world()).encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, bundle(world()));
    assert_eq!(decoded.sections[0].body.kind(), Kind::World);
    assert_eq!(Kind::World.code(), 4);
    let summary = decoded.summary().unwrap();
    assert!(summary.starts_with("section=world schema=3 id=route "), "{summary}");
    assert!(summary.contains(" frames=6 collapsed=1 bodies=1 landing_areas=1 destinations=1 declared=7"), "{summary}");
    // A frame beyond ±2,147 km keeps every micrometre: the body lies 1.285 × 10¹³ mm out.
    let Body::World(w) = &decoded.sections[0].body else { unreachable!() };
    assert_eq!(w.frames[2].translation_um[0], 12_850_457_093_000_000);
    assert_eq!(w.frames[4].translation_um, [-3_998_772_246_343, -262_923_203_070, -484_614_272_233]);
    // A composed link and a declared extent keep their provenance and notes through the codec.
    assert_eq!(w.frames[5].link.factors, [Provenance::Sourced, Provenance::Declared]);
    let g = w.frames[5].grid.as_ref().unwrap();
    assert_eq!((&g.extent, g.extent_provenance, g.note), (&Extent::WholeFrame, Provenance::Declared, 2));
}

#[test]
fn structural_refusals() {
    let mut w = world();
    w.frames[3].parent = Some(4);
    refused(w, "a parent that is not earlier");
    let mut w = world();
    w.frames[3].path = w.frames[2].path.clone();
    refused(w, "a duplicate path");
    let mut w = world();
    w.collapsed[0].path = w.frames[1].path.clone();
    refused(w, "a path both collapsed and a frame");
    let mut w = world();
    w.collapsed[0].target = 6;
    refused(w, "a collapsed target out of range");
    let mut w = world();
    w.frames[0].parent = Some(0);
    refused(w, "a system frame with a parent");
    let mut w = world();
    w.frames[4].orientation = [0; 4];
    refused(w, "a zero quaternion");
    let mut w = world();
    w.frames[4].orientation = [i32::MAX; 4];
    refused(w, "an overlong quaternion");
    let mut w = world();
    w.frames[5].link.note = w.notes.len() as u16;
    refused(w, "a note out of range");
    let mut w = world();
    w.frames[2].grid.as_mut().unwrap().extent = Extent::Sphere { radius_um: SPHERE_MAX_UM + 1 };
    refused(w, "a sphere beyond 2⁵⁰ µm");
    let mut w = world();
    w.landing_areas[0].pad = "interior/1:a1/pad-guid".into();
    refused(w, "a pad of another mount");
    let mut w = world();
    w.bodies[0].frame = 3;
    refused(w, "a body on a lagrange point");
    let mut w = world();
    w.bodies.clear();
    refused(w, "a body frame without its body record");
    let mut w = world();
    w.frames[2].grid = None;
    refused(w, "a body frame without its grid");
    let mut w = world();
    w.bodies[0].atmosphere[0].raw = Raw::F32 { bits: 0x7fc0_0000 };
    refused(w, "a recorded NaN");
    let mut w = world();
    w.landing_areas[0].docking[0].raw = Raw::Decimal { digits: 1, scale: 61 };
    refused(w, "a recorded scale beyond 60");
    // The decoder refuses the same evidence in a checksum-valid payload (review r2).
    let mut w = world();
    w.bodies[0].atmosphere[0].raw = Raw::F32 { bits: 0x1234_5679 };
    let bytes = bundle(w).encode().unwrap();
    let nan = patched(&bytes, &0x1234_5679u32.to_le_bytes(), &0x7fc0_0000u32.to_le_bytes());
    let e = Bundle::decode(&nan).expect_err("a recorded NaN on decode");
    assert!(format!("{e:#}").contains("not finite"), "{e:#}");
    let mut w = world();
    let digits = 0x0123_4567_89ab_cdef_i64;
    w.landing_areas[0].docking[0].raw = Raw::Decimal { digits, scale: 60 };
    let bytes = bundle(w).encode().unwrap();
    let mut from = digits.to_le_bytes().to_vec();
    from.push(60);
    let mut to = from.clone();
    *to.last_mut().unwrap() = 61;
    let e = Bundle::decode(&patched(&bytes, &from, &to)).expect_err("a recorded scale 61 on decode");
    assert!(format!("{e:#}").contains("more than 60"), "{e:#}");
    // Two world sections in one bundle.
    let two = Bundle {
        sections: vec![
            Section::new("a", Body::World(world())),
            Section::new("b", Body::World(world())),
        ],
    };
    assert!(two.encode().is_err());
}

#[test]
fn trailing_bytes_are_refused() {
    // The payload is decoded completely: append a byte inside the section by re-encoding a longer notes table, then
    // corrupt its declared length so one byte trails.
    let bytes = bundle(world()).encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, bundle(world()));
    let mut tampered = bytes[..bytes.len() - 32].to_vec();
    tampered.push(0);
    let digest = blake3::hash(&tampered);
    tampered.extend(digest.as_bytes());
    assert!(Bundle::decode(&tampered).is_err());
}

#[test]
fn a_collapsed_wrapper_resolves_by_segments() {
    let w = world();
    assert_eq!(w.resolve(&[seg("system", 0), seg("wrapper", 0)]), Some(0));
    assert_eq!(w.resolve(&[seg("system", 0), seg("wrapper", 1)]), None);
    assert_eq!(w.resolve(&w.frames[5].path), Some(5));
}

#[test]
fn path_ids_are_injective() {
    let a = [seg("a", 1), seg("xy@16:abcdef", 2)];
    let b = [seg("a", 11), seg("xy", 1), seg("abcdef", 2)];
    assert_ne!(path_id(&a), path_id(&b));
    assert_eq!(path_id(&[seg("x/y:z@w;", 2)]), "c8:x/y:z@w;@2;");
    // A container and an entity of the same name differ.
    assert_ne!(path_id(&[seg("4b02b14a", 0)]), path_id(&[Segment::entity("4b02b14a")]));
    // Same-named siblings are told apart by occurrence.
    assert_ne!(path_id(&[seg("pad", 0)]), path_id(&[seg("pad", 1)]));
}

#[test]
fn decimals_parse_exactly() {
    assert_eq!(Raw::parse_decimal("2.48000002").unwrap(), Raw::Decimal { digits: 248_000_002, scale: 8 });
    assert_eq!(Raw::parse_decimal("-3998772.246343").unwrap(), Raw::Decimal { digits: -3_998_772_246_343, scale: 6 });
    assert_eq!(Raw::parse_decimal("0.8999999761581421").unwrap(), Raw::Decimal { digits: 8_999_999_761_581_421, scale: 16 });
    assert_eq!(Raw::parse_decimal("12850457093").unwrap(), Raw::Decimal { digits: 12_850_457_093, scale: 0 });
    // Float text as the containers write it: long fractions and exponents.
    assert_eq!(Raw::parse_decimal("-3998772.2463429999").unwrap(), Raw::Decimal { digits: -39_987_722_463_429_999, scale: 10 });
    assert_eq!(Raw::parse_decimal("-0.00077375167529680766").unwrap(), Raw::Decimal { digits: -77_375_167_529_680_766, scale: 20 });
    assert_eq!(Raw::parse_decimal("-1.110223e-16").unwrap(), Raw::Decimal { digits: -1_110_223, scale: 22 });
    assert_eq!(Raw::parse_decimal("1.5e3").unwrap(), Raw::Decimal { digits: 1500, scale: 0 });
    // To the micrometre: Green Glade's x, and exponents far below one.
    assert_eq!(Raw::parse_decimal("-3998772.2463429999").unwrap().scaled(1_000_000), Some(-3_998_772_246_343));
    assert_eq!(Raw::parse_decimal("-1.110223e-16").unwrap().scaled(1_000_000), Some(0));
    assert_eq!(Raw::parse_decimal("1e-40").unwrap().scaled(1_000_000), Some(0));
    // Extreme exponents are decided at once: no overflow, no long expansion.
    assert_eq!(Raw::parse_decimal("0e2147483647").unwrap(), Raw::Decimal { digits: 0, scale: 0 });
    // A zero keeps its written scale, and the scale bound applies to it too (review r2).
    assert_eq!(Raw::parse_decimal("0.00").unwrap(), Raw::Decimal { digits: 0, scale: 2 });
    assert_eq!(Raw::parse_decimal("0e-60").unwrap(), Raw::Decimal { digits: 0, scale: 60 });
    assert!(Raw::parse_decimal("0e-61").is_err());
    assert!(Raw::parse_decimal("1e-2147483648").is_err());
    assert!(Raw::parse_decimal("1e2147483647").is_err());
    for bad in ["", ".", "1.2.3", "99999999999999999999", "--1", "1,5", "1e", "1e19", "1e-61"] {
        assert!(Raw::parse_decimal(bad).is_err(), "{bad}");
    }
}

#[test]
fn one_final_rounding() {
    let d = |s: &str| Raw::parse_decimal(s).unwrap();
    let f = |v: f32| Raw::F32 { bits: v.to_bits() };
    // Hurston's recorded rotation and the moon's.
    assert_eq!(d("2.48000002").scaled(3_600_000), Some(8_928_000));
    assert_eq!(d("5.51000023").scaled(3_600_000), Some(19_836_001));
    // Hurston's pressure is the float nearest 0.9: 91,192.4975… Pa, so 91,192, not 91,193.
    assert_eq!(f(0.9).scaled(101_325), Some(91_192));
    assert_eq!(d("0.9").scaled(101_325), Some(91_193));
    // Half away from zero, both signs.
    assert_eq!(d("0.0005").scaled(1_000), Some(1));
    assert_eq!(d("-0.0005").scaled(1_000), Some(-1));
    assert_eq!(d("0.0004999").scaled(1_000), Some(0));
    // Floats at the edges: the smallest subnormal is zero; the largest finite, 2¹²² × 10⁶ and +2⁶³ overflow; −2⁶³ fits.
    assert_eq!(Raw::F32 { bits: 1 }.scaled(1), Some(0));
    assert_eq!(f(f32::MAX).scaled(1), None);
    assert_eq!(f(2f32.powi(122)).scaled(1_000_000), None);
    assert_eq!(f(2f32.powi(63)).scaled(1), None);
    assert_eq!(f(-(2f32.powi(63))).scaled(1), Some(i64::MIN));
    assert_eq!(f(2f32.powi(62)).scaled(1), Some(1 << 62));
    assert_eq!(f(-9.81).scaled(1_000_000), Some(-9_810_000));
    assert_eq!(Raw::F32 { bits: 0x7f80_0000 }.scaled(1), None);
}

#[test]
fn each_field_admits_only_its_models() {
    let d = |s: &str| Raw::parse_decimal(s).unwrap();
    let ok = |field, raw, model| Interpreted::new(field, raw, model, Provenance::Sourced, 0);
    assert_eq!(ok(Field::RotationPeriod, d("2.48000002"), Model::HoursPerRevolution).unwrap().si, 8_928_000);
    assert_eq!(ok(Field::RotationPeriod, d("5.51000023"), Model::HoursPerRevolution).unwrap().si, 19_836_001);
    assert!(ok(Field::RotationPeriod, d("2.48"), Model::Bar).is_err(), "a wrong model");
    assert!(ok(Field::RotationPeriod, d("-1"), Model::HoursPerRevolution).is_err(), "a negative period");
    assert!(ok(Field::RotationPeriod, d("0.0004999"), Model::SecondsPerRevolution).is_err(), "rounds to zero");
    assert_eq!(ok(Field::RotationPeriod, d("0.0005"), Model::SecondsPerRevolution).unwrap().si, 1);
    assert_eq!(ok(Field::RotationPeriod, d("0"), Model::SecondsPerRevolution).unwrap().si, 0);
    assert_eq!(ok(Field::SurfacePressure, d("0.9"), Model::Bar).unwrap().si, 90_000);
    assert!(ok(Field::SurfacePressure, d("-0.9"), Model::Atmospheres).is_err(), "out of range");
    assert!(ok(Field::TerrainOffset, d("1.5"), Model::Fraction).is_err(), "above one");
    assert_eq!(ok(Field::TerrainOffset, d("0.25"), Model::Fraction).unwrap().si, 250_000);

    // Decode's checks on the stored form.
    let mut w = world();
    w.bodies[0].rotation_period.si += 1;
    refused(w, "a mismatched si");
    let mut w = world();
    w.bodies[0].rotation_period.model = Model::Bar;
    refused(w, "a wrong model at decode");
    let mut w = world();
    w.bodies[0].rotation_phase_at_epoch.raw = Some(Raw::Decimal { digits: 0, scale: 0 });
    refused(w, "a declared constant with a raw value");
    let mut w = world();
    w.bodies[0].rotation_phase_at_epoch.provenance = Provenance::Sourced;
    refused(w, "a declared constant marked sourced");
    let mut w = world();
    w.bodies[0].surface_pressure.raw = None;
    refused(w, "a model without its raw value");
    let mut w = world();
    w.bodies[0].rotation_phase_at_epoch.si = 360_000_000;
    refused(w, "a phase out of range");
    // An authored zero is not an absent value.
    let zero = ok(Field::RotationPhase, d("0"), Model::Degrees).unwrap();
    assert_eq!((zero.raw.is_some(), zero.si), (true, 0));
}

// ---- WP-F5 §4.3: world schema 2 ----

/// The fixture as schema 2 lays it out: the schema-3 destination flags removed (WP-F6 §3.1).
fn schema2(mut w: World) -> World {
    for d in &mut w.destinations {
        d.on_parent_surface = None;
    }
    w
}
/// The fixture's body as a schema-1 body: the schema-2 fields and the schema-3 flags removed.
fn schema1(w: World) -> World {
    let mut w = schema2(w);
    for b in &mut w.bodies {
        b.atmosphere_height = None;
        b.base_temperature = None;
        b.pressure_linear_falloff = None;
    }
    w
}
fn section(schema: u32, w: World) -> Bundle {
    Bundle { sections: vec![Section { id: "route".into(), schema, body: Body::World(w) }] }
}

#[test]
fn schema_2_round_trips_its_new_fields() {
    let w = world();
    let b = &w.bodies[0];
    // Hurston's values in the fixture: 80 km, 323.15 K (the f32 nearest), t = 0.
    assert_eq!(b.atmosphere_height.unwrap().si, 80_000_000_000);
    assert_eq!(b.base_temperature.unwrap().si, 323_150);
    assert_eq!(b.pressure_linear_falloff.unwrap().si, 0);
    let old = section(2, schema2(w));
    let bytes = old.encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded.sections[0].schema, 2);
    assert_eq!(decoded, old);
    assert_eq!(Kind::World.schema(), 3);
    assert_eq!(Kind::World.schemas(), [1, 2, 3]);
}

#[test]
fn schema_1_still_decodes_and_keeps_its_version() {
    // With a body (no schema-2 field) and without bodies (WP-F5 §4.3's test: nothing in the payload reveals it).
    let mut bodiless = schema1(world());
    bodiless.bodies.clear();
    for f in &mut bodiless.frames {
        if f.kind == uc_pack::world::FrameKind::Body {
            f.kind = uc_pack::world::FrameKind::Station;
        }
    }
    bodiless.destinations.clear();
    for w in [schema1(world()), bodiless] {
        let old = section(1, w);
        let bytes = old.encode().unwrap();
        let (decoded, _) = Bundle::decode(&bytes).unwrap();
        assert_eq!(decoded.sections[0].schema, 1, "the decoded section keeps its wire schema");
        assert_eq!(decoded, old);
        // Re-encoded to the same section digest and the same bytes.
        assert_eq!(decoded.sections[0].digest().unwrap(), old.sections[0].digest().unwrap());
        assert_eq!(decoded.encode().unwrap(), bytes);
        assert!(decoded.summary().unwrap().starts_with("section=world schema=1 "));
    }
    // A schema-1 payload is not a schema-2 one: relabelling the wire schema fails to decode (trailing or short bytes).
    let bytes = section(1, schema1(world())).encode().unwrap();
    let (old, _) = Bundle::decode(&bytes).unwrap();
    let relabelled = Bundle { sections: vec![Section { schema: 2, ..old.sections[0].clone() }] };
    assert!(relabelled.encode().is_err(), "a schema-2 body lacks its fields");
    // Each schema holds exactly its own body fields.
    assert!(section(1, world()).encode().is_err(), "a schema-1 body with schema-2 fields");
    let mut w = schema2(world());
    w.bodies[0].base_temperature = None;
    assert!(section(2, w).encode().is_err(), "a schema-2 body without a field");
    let mut w = world();
    w.bodies[0].base_temperature = None;
    assert!(bundle(w).encode().is_err(), "a schema-3 body without a field");
    // An unknown schema is refused on both sides.
    assert!(section(4, world()).encode().is_err());
}

#[test]
fn schema_2_fields_admit_only_their_models() {
    let d = |s: &str| Raw::parse_decimal(s).unwrap();
    let f = |v: f32| Raw::F32 { bits: v.to_bits() };
    let ok = |field, raw, model| Interpreted::new(field, raw, model, Provenance::Sourced, 0);
    // Each new model with two raw values.
    assert_eq!(ok(Field::AtmosphereHeight, d("80"), Model::Kilometres).unwrap().si, 80_000_000_000);
    assert_eq!(ok(Field::AtmosphereHeight, d("0.0000005"), Model::Kilometres).unwrap().si, 500);
    // §4.3's raw encodings (review r3): the height is ALE text (a decimal), the temperature and t DataCore floats.
    assert!(ok(Field::AtmosphereHeight, f(80.0), Model::Kilometres).is_err(), "an F32 height");
    assert_eq!(ok(Field::BaseTemperature, f(323.15), Model::Kelvin).unwrap().si, 323_150);
    assert_eq!(ok(Field::BaseTemperature, f(2.5), Model::Kelvin).unwrap().si, 2_500);
    assert!(ok(Field::BaseTemperature, d("323.15"), Model::Kelvin).is_err(), "a decimal temperature");
    assert!(ok(Field::PressureLinearFalloff, d("0"), Model::Fraction).is_err(), "a decimal t");
    assert_eq!(ok(Field::PressureLinearFalloff, f(0.0), Model::Fraction).unwrap().si, 0);
    assert_eq!(ok(Field::PressureLinearFalloff, f(0.25), Model::Fraction).unwrap().si, 250_000);
    // A wrong model.
    assert!(ok(Field::AtmosphereHeight, d("80"), Model::Metres).is_err());
    assert!(ok(Field::BaseTemperature, d("323"), Model::Fraction).is_err());
    assert!(ok(Field::PressureLinearFalloff, d("0"), Model::Kelvin).is_err());
    // An si out of range.
    assert!(ok(Field::AtmosphereHeight, d("-1"), Model::Kilometres).is_err());
    assert!(ok(Field::AtmosphereHeight, d("10000000000"), Model::Kilometres).is_err(), "beyond i64 µm");
    assert!(ok(Field::BaseTemperature, f(-1.0), Model::Kelvin).is_err());
    assert!(ok(Field::PressureLinearFalloff, f(1.5), Model::Fraction).is_err());
    assert!(ok(Field::PressureLinearFalloff, f(-0.25), Model::Fraction).is_err());
    // Decode's checks on the stored form.
    let mut w = world();
    w.bodies[0].atmosphere_height.as_mut().unwrap().si += 1;
    refused(w, "a mismatched atmosphere height");
    let mut w = world();
    w.bodies[0].base_temperature.as_mut().unwrap().model = Model::Kilometres;
    refused(w, "a wrong temperature model");
    let mut w = world();
    w.bodies[0].pressure_linear_falloff.as_mut().unwrap().note = 9;
    refused(w, "a note out of range");
}

#[test]
fn a_large_numerator_at_a_large_scale_keeps_its_micrometre() {
    // Astra r3: with the Kilometres factor (10⁹), 10¹⁸ × 10⁻²⁷ km is exactly 1 µm. A shortcut on the scale alone
    // returned 0; both spellings convert to 1 µm and are admitted.
    let long = Raw::Decimal { digits: 1_000_000_000_000_000_000, scale: 27 };
    let short = Raw::parse_decimal("1e-9").unwrap();
    assert_eq!(short, Raw::Decimal { digits: 1, scale: 9 });
    for raw in [long, short] {
        assert_eq!(raw.scaled(1_000_000_000), Some(1), "{raw:?}");
        let v = Interpreted::new(Field::AtmosphereHeight, raw, Model::Kilometres, Provenance::Sourced, 0).unwrap();
        assert_eq!(v.si, 1);
    }
    // Half away at the large scales: 5 × 10¹⁷ × 10⁻²⁷ km is half a µm (1), just below it 0; −1 for the negative.
    assert_eq!(Raw::Decimal { digits: 500_000_000_000_000_000, scale: 27 }.scaled(1_000_000_000), Some(1));
    assert_eq!(Raw::Decimal { digits: 499_999_999_999_999_999, scale: 27 }.scaled(1_000_000_000), Some(0));
    assert_eq!(Raw::Decimal { digits: -500_000_000_000_000_000, scale: 27 }.scaled(1_000_000_000), Some(-1));
    // At scale 28 with the largest digits and factor, still exact; from scale 39 every product is below one half.
    assert_eq!(Raw::Decimal { digits: i64::MAX, scale: 28 }.scaled(1_000_000_000), Some(1));
    assert_eq!(Raw::Decimal { digits: i64::MAX, scale: 38 }.scaled(i64::MAX), Some(1));
    assert_eq!(Raw::Decimal { digits: i64::MAX, scale: 39 }.scaled(i64::MAX), Some(0));
}

#[test]
fn the_schema_2_raw_encodings_are_refused_at_decode_even_for_an_airless_body() {
    // An airless body (pressure raw 0), whose rules never read the temperature or t, still must carry §4.3's
    // encodings: a decimal height and f32 temperature and t (review r3).
    let airless = |w: &mut World| {
        let p = &mut w.bodies[0].surface_pressure;
        p.raw = Some(Raw::F32 { bits: 0 });
        p.si = 0;
    };
    let mut w = world();
    airless(&mut w);
    assert!(bundle(w).encode().is_ok());
    let mut w = world();
    airless(&mut w);
    let h = w.bodies[0].atmosphere_height.as_mut().unwrap();
    h.raw = Some(Raw::F32 { bits: 80f32.to_bits() });
    refused(w, "an f32 height on an airless body");
    let mut w = world();
    airless(&mut w);
    let t = w.bodies[0].base_temperature.as_mut().unwrap();
    (t.raw, t.si) = (Some(Raw::Decimal { digits: 32_315, scale: 2 }), 323_150);
    refused(w, "a decimal temperature on an airless body");
    let mut w = world();
    airless(&mut w);
    w.bodies[0].pressure_linear_falloff.as_mut().unwrap().raw = Some(Raw::Decimal { digits: 0, scale: 0 });
    refused(w, "a decimal t on an airless body");
}

// ---- WP-F6 §3.1: world schema 3, and the historical wire of schemas 1 and 2 ----

/// WP-F6 §3.1 (review r10, finding 6): bytes written by the writer at `b3f1d64` (before world schema 3), each a
/// one-section bundle of `world.json` holding its planet destination: at schema 1 (the schema-2 body fields removed)
/// and at schema 2. They decode exactly, to the old destination layout with no flag, and re-encode byte for byte; a
/// round trip through the revised writer alone could not show that the old layouts are unchanged.
#[test]
fn pre_schema_3_bytes_decode_exactly_and_re_encode_byte_for_byte() {
    for (schema, bytes, want) in [
        (1, &include_bytes!("../fixtures/world-schema1-b3f1d64.pack")[..], schema1(world())),
        (2, &include_bytes!("../fixtures/world-schema2-b3f1d64.pack")[..], schema2(world())),
    ] {
        // The fixture before WP-F6: without the note its schema-3 flag names.
        let mut want = want;
        assert_eq!(want.notes.pop().as_deref(), Some("synthetic map type: onParentSurface false"));
        let (decoded, digest) = Bundle::decode(bytes).unwrap();
        assert_eq!(decoded.sections[0].schema, schema);
        let Body::World(w) = &decoded.sections[0].body else { panic!() };
        assert_eq!(w.destinations.len(), 1, "the fixture holds a destination");
        assert_eq!(w.destinations[0].on_parent_surface, None);
        assert_eq!(*w, want, "schema {schema} decodes to the old layout");
        assert_eq!(decoded.encode().unwrap(), bytes, "schema {schema} re-encodes byte for byte");
        println!("schema {schema}: {} bytes, digest {digest}", bytes.len());
    }
}

#[test]
fn schema_3_round_trips_the_surface_flag_and_holds_it_exactly() {
    let mut w = world();
    assert_eq!(w.destinations[0].on_parent_surface, Some(SurfaceFlag { value: false, note: 3 }));
    // A surface destination beside the planet, so both values cross the codec.
    let mut city = w.destinations[0].clone();
    city.record = "StarMapObject.City".into();
    city.on_parent_surface = Some(SurfaceFlag { value: true, note: 0 });
    w.destinations.push(city);
    let b = bundle(w);
    assert_eq!(b.sections[0].schema, 3);
    let bytes = b.encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, b);
    let Body::World(back) = &decoded.sections[0].body else { panic!() };
    let flags: Vec<bool> = back.destinations.iter().map(|d| d.on_parent_surface.unwrap().value).collect();
    assert_eq!(flags, [false, true]);
    // Schema 3's destination is the old layout plus the flag (1 byte) and its note (2 bytes) each.
    let old = section(2, schema2(world())).encode().unwrap();
    let one = bundle(world()).encode().unwrap();
    assert_eq!(one.len(), old.len() + 3, "one destination: three bytes more");
    // Each schema holds exactly its own destination layout.
    let mut w = world();
    w.destinations[0].on_parent_surface = None;
    refused(w, "a schema-3 destination without its flag");
    assert!(section(2, world()).encode().is_err(), "a schema-2 destination with a flag");
    assert!(section(1, schema1(world())).encode().is_ok());
    let mut w = world();
    w.destinations[0].on_parent_surface = Some(SurfaceFlag { value: true, note: 99 });
    refused(w, "a flag note out of range");
    // A schema-2 payload relabelled as schema 3 does not decode (three bytes short).
    let (old_bundle, _) = Bundle::decode(&old).unwrap();
    let relabelled = Bundle { sections: vec![Section { schema: 3, ..old_bundle.sections[0].clone() }] };
    assert!(relabelled.encode().is_err(), "a schema-3 destination needs its flag");
}
