//! The registry's limits, exhaustion, restore validation, the canonical encoding and the content checks (WP-F1 §1–4).
#[path = "support/frames.rs"]
mod frames;
use std::sync::Arc;
use uc_pack::{Body as Section, Bundle, Kind as SectionKind, Pack};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, Create, Fence, Kind, Op, Outcome, Requirements, World, encoding, limits,
};

/// A synthetic flight section of schema 1 (the uc-pack codec test's).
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
            surfaces: vec![],
        },
        quantum: Quantum {
            drive: "synthetic_drive".into(),
            tank: "synthetic_tank".into(),
            params: profile.clone(),
            spline: profile,
            disconnect_range_mm: 20_646_000,
            tank_capacity_uscu: 1_000_000,
        },
        ext: None,
    }
}
/// The same flight at schema 2: the fixture's extension for its two thrusters.
fn quantum() -> uc_pack::Quantum {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap()
}
fn flight2() -> uc_pack::Flight {
    let fixture: uc_pack::Flight = serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap();
    let mut ext = fixture.ext.unwrap();
    ext.thrusters.0.truncate(2);
    uc_pack::Flight { ext: Some(ext), ..flight() }
}

fn pack(frame: &str) -> Pack {
    Pack {
        frame: frame.into(),
        objects: vec![],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    }
}
fn bundle(vehicles: &[&str]) -> Bundle {
    Bundle {
        sections: vehicles
            .iter()
            .flat_map(|id| {
                [
                    uc_pack::Section::new(*id, Section::Vehicle(pack(id))),
                    uc_pack::Section::new(*id, Section::Flight(flight2())),
                    uc_pack::Section::new(*id, Section::Quantum(quantum())),
                ]
            })
            .collect(),
    }
}
/// Vehicle sections only, without their flight sections.
/// The bundle with a synthetic world section giving these content frames.
fn with_world(mut b: Bundle, f: &[frames::F]) -> Bundle {
    b.sections.push(frames::world(f));
    b
}
fn bare(vehicles: &[&str]) -> Bundle {
    let mut b = bundle(vehicles);
    b.sections.retain(|s| s.body.kind() == SectionKind::Vehicle);
    b
}
/// Stage 1 at tick 0 (these tests do not depend on the tick).
trait ApplyNow {
    fn apply0(&mut self, op: &Op) -> Outcome;
}
impl ApplyNow for World {
    fn apply0(&mut self, op: &Op) -> Outcome {
        self.apply(op, Tick(0))
    }
}
fn content(vehicles: &[&str]) -> Arc<Content> {
    Arc::new(Content::new(uc_rules::landing::with_inert_sections(bundle(vehicles)), [7; 32], &Requirements::rules()).unwrap())
}
fn world() -> World {
    World::new(content(&["a", "b", "c"]), UniverseSeed([3; 32])).unwrap()
}
fn create(id: Option<u64>, kind: Kind, frame: u32, content: u32) -> Op {
    Op::Create(Create {
        id: id.map(PersistId),
        kind,
        frame,
        content,
        pos_mm: [0; 3],
        vel_mm_s: [0; 3],
        orientation: [0; 4],
    })
}
fn fence(w: &World, id: u64) -> Fence {
    let e = &w.entities()[&PersistId(id)];
    Fence {
        entity: PersistId(id),
        generation: u64::from(e.generation),
        frame: e.frame,
        membership: e.membership,
    }
}
fn ship_frame(w: &World, id: u64) -> u32 {
    w.entities()[&PersistId(id)].ship.as_ref().unwrap().frame
}
fn applied(o: Outcome) -> Outcome {
    assert_eq!(o.code, Code::Applied, "{o:?}");
    o
}

#[test]
fn ordinals_name_vehicle_assets_first_to_last() {
    let mut w = world();
    for ordinal in 0..3 {
        applied(w.apply0(&create(None, Kind::Ship, 0, ordinal)));
    }
    assert_eq!(w.apply0(&create(None, Kind::Ship, 0, 3)).code, Code::Denied);
    assert_eq!(w.apply0(&create(None, Kind::Body, 0, 1)).code, Code::Denied);
    assert_eq!(w.content().vehicle_id(2), Some("c"));
}

#[test]
fn required_sections_are_checked_by_asset_and_schema() {
    let flight_for = |id: &str| uc_pack::Section { id: id.into(), schema: 1, body: Section::Flight(flight()) };
    let needs_flight = Requirements {
        ship: vec![(SectionKind::Flight, 1)],
        environment: vec![],
        session: vec![],
    };
    // Both assets with their flight section: accepted.
    let mut b = bare(&["a", "b"]);
    b.sections.push(flight_for("a"));
    b.sections.push(flight_for("b"));
    assert!(Content::new(b.clone(), [0; 32], &needs_flight).is_ok());
    // A missing companion.
    let mut missing = bare(&["a", "b"]);
    missing.sections.push(flight_for("a"));
    assert!(Content::new(missing, [0; 32], &needs_flight).unwrap_err().contains("ship asset b"));
    // A companion at another schema than required.
    let schema2 = Requirements {
        ship: vec![(SectionKind::Flight, 2)],
        environment: vec![],
        session: vec![],
    };
    assert!(Content::new(b.clone(), [0; 32], &schema2).is_err());
    // An orphan: a flight section for an asset with no vehicle section.
    let mut orphan = bare(&["a"]);
    orphan.sections.push(flight_for("z"));
    let none = Requirements { ship: vec![], environment: vec![], session: vec![] };
    assert!(Content::new(orphan, [0; 32], &none).unwrap_err().contains("no vehicle"));
    // The production rules require each ship's flight section (WP-F4 §1).
    assert!(Content::new(uc_rules::landing::with_inert_sections(bare(&["a"])), [0; 32], &Requirements::rules()).unwrap_err().contains("flight"));
    // A session-level requirement.
    let session = Requirements {
        ship: vec![],
        environment: vec![],
        session: vec![(SectionKind::Environment, 1)],
    };
    assert!(Content::new(bare(&["a"]), [0; 32], &session).is_err());
    // A reordered bundle is other content: the ordinals follow its order.
    let reordered = Content::new(uc_rules::landing::with_inert_sections(bundle(&["b", "a"])), [1; 32], &Requirements::rules()).unwrap();
    assert_eq!(reordered.vehicle_id(0), Some("b"));
}

#[test]
fn depth_is_limited_for_the_whole_moved_subtree() {
    let mut w = world();
    // A chain of 16 nested ships: each ship's own frame is one level deeper.
    let mut frame = 0;
    for id in 1..=limits::DEPTH as u64 {
        applied(w.apply0(&create(Some(id), Kind::Ship, frame, 0)));
        frame = ship_frame(&w, id);
    }
    // A 17th ship would put its frame below the limit; a body there is fine.
    assert_eq!(w.apply0(&create(Some(99), Kind::Ship, frame, 0)).code, Code::Denied);
    applied(w.apply0(&create(Some(98), Kind::Body, frame, 0)));
    // Ship 2's frame is at depth 2 with 14 levels below it. One level deeper (into ship 50's frame, at depth 2) is
    // denied; up into the root it is allowed.
    applied(w.apply0(&create(Some(50), Kind::Ship, ship_frame(&w, 1), 0)));
    let deep = ship_frame(&w, 50);
    assert_eq!(w.apply0(&Op::Reframe(fence(&w, 2), deep)).code, Code::Denied);
    applied(w.apply0(&Op::Reframe(fence(&w, 2), 0)));
    // A cycle: ship 3 (now under 2) into the frame of 5, which lies under 3.
    assert_eq!(w.apply0(&Op::Reframe(fence(&w, 3), ship_frame(&w, 5))).code, Code::Denied);
}

#[test]
fn live_limit_and_churn_beyond_it() {
    let mut w = world();
    for _ in 0..limits::LIVE {
        applied(w.apply0(&create(None, Kind::Body, 0, 0)));
    }
    assert_eq!(w.apply0(&create(None, Kind::Body, 0, 0)).code, Code::Denied);
    // Churn: destroy and create again, well past the live limit in total creations.
    for id in 1..=10_000u64 {
        applied(w.apply0(&Op::Destroy(fence(&w, id))));
        applied(w.apply0(&create(None, Kind::Body, 0, 0)));
    }
    assert_eq!(w.entities().len(), limits::LIVE);
    assert_eq!(w.registry().tombstones.len(), 10_000);
}

#[test]
fn exhaustion_denies_without_wrapping_or_consuming() {
    // Crafted registries, restored through the validated path.
    let base = {
        let mut w = world();
        applied(w.apply0(&create(Some(5), Kind::Ship, 0, 0)));
        applied(w.apply0(&Op::Destroy(fence(&w, 5))));
        w.encode()
    };
    let decoded = encoding::decode(&base).unwrap();
    let rewrite = |mint: u64, next_frame: u32, tomb_gen: u32| {
        let mut registry = decoded.registry.clone();
        registry.mint = mint;
        registry.next_frame = next_frame;
        registry.tombstones.insert(PersistId(5), tomb_gen);
        let bytes = encoding::encode(&registry, decoded.entities.iter());
        <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), &bytes, 0).unwrap()
    };
    // The mint cursor at its end: no id is minted, and the cursor does not move.
    let mut w = rewrite(u64::MAX, 2, 1);
    assert_eq!(w.apply0(&create(None, Kind::Body, 0, 0)).code, Code::Denied);
    assert_eq!(w.registry().mint, u64::MAX);
    applied(w.apply0(&create(Some(77), Kind::Body, 0, 0)));
    // A generation at its end: the id cannot be re-created.
    let mut w = rewrite(1, 2, u32::MAX);
    assert_eq!(w.apply0(&create(Some(5), Kind::Ship, 0, 0)).code, Code::Denied);
    assert!(w.registry().tombstones.contains_key(&PersistId(5)));
    // The frame allocator at its end: no ship, but a body.
    let mut w = rewrite(1, u32::MAX, 1);
    assert_eq!(w.apply0(&create(Some(6), Kind::Ship, 0, 0)).code, Code::Denied);
    applied(w.apply0(&create(Some(6), Kind::Body, 0, 0)));
}

#[test]
fn identity_slots_survive_destroy_recreate_and_restore() {
    let mut w = world();
    let crafted = {
        let decoded = encoding::decode(&w.encode()).unwrap();
        let mut registry = decoded.registry;
        // All but two slots taken by tombstones of ids 1_000_000 and up.
        for i in 0..(limits::IDENTITY_SLOTS - 2) as u64 {
            registry.tombstones.insert(PersistId(1_000_000 + i), 1);
        }
        encoding::encode(&registry, decoded.entities.iter())
    };
    w = <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), &crafted, 0).unwrap();
    applied(w.apply0(&create(Some(1), Kind::Body, 0, 0)));
    applied(w.apply0(&create(Some(2), Kind::Body, 0, 0)));
    // Every slot is taken: a new id is denied; a tombstoned one can come back; destroy is never denied.
    assert_eq!(w.apply0(&create(Some(3), Kind::Body, 0, 0)).code, Code::Denied);
    applied(w.apply0(&create(Some(1_000_000), Kind::Body, 0, 0)));
    applied(w.apply0(&Op::Destroy(fence(&w, 1))));
    applied(w.apply0(&create(Some(1), Kind::Body, 0, 0)));
    let again = <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), &w.encode(), 0).unwrap();
    assert_eq!(again.state_hash(), w.state_hash());
}

#[test]
fn restore_refuses_malformed_registries() {
    let mut w = world();
    applied(w.apply0(&create(Some(1), Kind::Ship, 0, 0)));
    applied(w.apply0(&create(Some(2), Kind::Ship, ship_frame(&w, 1), 0)));
    applied(w.apply0(&create(Some(3), Kind::Body, 0, 0)));
    let claim = w.apply0(&Op::Claim {
        claimant: fence(&w, 3),
        ship: PersistId(1),
        ship_generation: 1,
    });
    assert_eq!(claim.code, Code::Granted);
    let good = w.encode();
    let restore = |bytes: &[u8]| <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), bytes, 0);
    assert_eq!(restore(&good).unwrap().state_hash(), w.state_hash());
    let decoded = || encoding::decode(&good).unwrap();
    // A cycle away from the root: ship 1's frame parented under ship 2's.
    let mut d = decoded();
    let (f1, f2) = (ship_frame(&w, 1), ship_frame(&w, 2));
    d.registry.frames.get_mut(&f1).unwrap().parent = f2;
    assert!(restore(&encoding::encode(&d.registry, d.entities.iter())).is_err());
    // A ship as a seat holder.
    let mut d = decoded();
    d.entities.get_mut(&PersistId(1)).unwrap().ship.as_mut().unwrap().seat.id = PersistId(2);
    assert!(restore(&encoding::encode(&d.registry, d.entities.iter())).is_err());
    // A tombstone of a live id.
    let mut d = decoded();
    d.registry.tombstones.insert(PersistId(3), 1);
    assert!(restore(&encoding::encode(&d.registry, d.entities.iter())).is_err());
    // A mint cursor of zero.
    let mut d = decoded();
    d.registry.mint = 0;
    assert!(restore(&encoding::encode(&d.registry, d.entities.iter())).is_err());
    // An extra content frame the content does not give.
    let mut d = decoded();
    d.registry.frames.insert(
        999,
        uc_rules::Frame {
            parent: 0,
            epoch: 1,
            kind: uc_rules::FrameKind::Content { translation: [0; 3], orientation: uc_rules::flight::Quat::IDENTITY, environment: None },
        },
    );
    assert!(restore(&encoding::encode(&d.registry, d.entities.iter())).is_err());
    // Other content frames than the content gives.
    let framed = Arc::new(
        Content::new(uc_rules::landing::with_inert_sections(
            with_world(bundle(&["a", "b", "c"]), &[frames::F { parent: None, translation_um: uc_rules::content::um([1, 2, 3]), environment: None }])),
            [7; 32],
            &Requirements::rules(),
        )
        .unwrap(),
    );
    assert!(<World>::restore(framed, UniverseSeed([3; 32]), &good, 0).is_err());
    // Trailing bytes.
    let mut long = good.clone();
    long.push(0);
    assert!(restore(&long).is_err());
}

#[test]
fn content_frames_carry_their_translation_through_a_reframe() {
    let framed = Arc::new(
        Content::new(uc_rules::landing::with_inert_sections(
            with_world(
                bundle(&["a"]),
                &[
                    frames::F { parent: None, translation_um: uc_rules::content::um([1000, 0, 0]), environment: None },
                    frames::F { parent: Some(0), translation_um: uc_rules::content::um([0, -250, 0]), environment: None },
                ],
            )),
            [7; 32],
            &Requirements::rules(),
        )
        .unwrap(),
    );
    let mut w: World = World::new(framed, UniverseSeed([0; 32])).unwrap();
    applied(w.apply0(&create(Some(1), Kind::Body, 0, 0)));
    applied(w.apply0(&Op::Reframe(fence(&w, 1), 2)));
    assert_eq!(uc_rules::position::mm(w.entities()[&PersistId(1)].pos), [-1000, 250, 0]);
    w.advance(Tick(1));
    // Content frames may not skip their parent or nest too deep (repeated ids cannot arise from a world section; the
    // shape checks on caller frames are uc-rules' unit tests).
    let bad = |f: &[frames::F]| Content::new(uc_rules::landing::with_inert_sections(with_world(bundle(&["a"]), f)), [0; 32], &Requirements::rules()).is_err();
    assert!(bad(&[
        frames::F { parent: None, translation_um: [0; 3], environment: None },
        frames::F { parent: Some(5), translation_um: [0; 3], environment: None },
    ]));
    let chain: Vec<_> = (0..=limits::DEPTH as u32)
        .map(|i| frames::F { parent: i.checked_sub(1), translation_um: [0; 3], environment: None })
        .collect();
    assert!(bad(&chain));
    assert!(!bad(&chain[..limits::DEPTH]));
}

/// The canonical encoding, pinned: a change to it is a reviewed change to every state hash.
#[test]
fn canonical_encoding_golden_bytes() {
    let mut w = world();
    applied(w.apply0(&Op::Create(Create {
        id: Some(PersistId(9)),
        kind: Kind::Ship,
        frame: 0,
        content: 1,
        pos_mm: [-1, 2, 3],
        vel_mm_s: [30, 0, -1],
        orientation: [0; 4],
    })));
    applied(w.apply0(&create(None, Kind::Body, ship_frame(&w, 9), 0)));
    applied(w.apply0(&create(Some(4), Kind::Body, 0, 0)));
    applied(w.apply0(&Op::Destroy(fence(&w, 4))));
    w.advance(Tick(1));
    let bytes = w.encode();
    // The golden bytes, written from the specification (docs/04-persistent-universe.md §3), not from the encoder.
    fn part(out: &mut Vec<u8>, body: Vec<u8>) {
        out.extend((body.len() as u64).to_le_bytes());
        out.extend(body);
    }
    let cat = |fields: &[&[u8]]| fields.concat();
    let mut golden = 5u32.to_le_bytes().to_vec();
    // Counters: the mint cursor (one id minted) and the frame allocator (one ship frame given).
    part(&mut golden, cat(&[&2u64.to_le_bytes(), &2u32.to_le_bytes()]));
    // Tombstones: id 4 at generation 1.
    part(&mut golden, cat(&[&1u32.to_le_bytes(), &4u64.to_le_bytes(), &1u32.to_le_bytes()]));
    // Frames: the root, then ship 9's frame 1, each with the identity orientation words (encoding v3, WP-F3).
    let zero3 = [0u8; 48];
    let identity: Vec<u8> = [0i32, 0, 0, 1 << 30].iter().flat_map(|x| x.to_le_bytes()).collect();
    part(
        &mut golden,
        cat(&[
            &2u32.to_le_bytes(),
            &0u32.to_le_bytes(), &0u32.to_le_bytes(), &0u32.to_le_bytes(), &0u64.to_le_bytes(), &1u64.to_le_bytes(), &zero3, &identity,
            &1u32.to_le_bytes(), &0u32.to_le_bytes(), &2u32.to_le_bytes(), &9u64.to_le_bytes(), &1u64.to_le_bytes(), &zero3, &identity,
        ]),
    );
    // Entities in id order: body 1 (minted, aboard frame 1, at rest, identity), then ship 9 after one tick of the
    // reference model with no demand (SCM, target zero): (-1, 2, 3) mm at (30, 0, -1) mm/s. Its -X limit (row 1,
    // retro only) brakes X to zero in one tick; it has no Z thrust, so Z keeps -1 mm/s; the position then moves by the
    // new velocity.
    let i128s = |v: [i128; 3]| v.iter().flat_map(|x| x.to_le_bytes()).collect::<Vec<u8>>();
    let i64s = |v: [i64; 3]| v.iter().flat_map(|x| x.to_le_bytes()).collect::<Vec<u8>>();
    let i32s = |v: &[i32]| v.iter().flat_map(|x| x.to_le_bytes()).collect::<Vec<u8>>();
    let identity = i32s(&[0, 0, 0, 1 << 30]);
    let (s, v) = (3_600_000i128, 60_000i64);
    let a_neg_x = (1_305_000_000i128 * 1_000_000 * 2 + 69_217_000) / (2 * 69_217_000);
    let applied_x = (-30 * i128::from(v) * 1_000_000 / a_neg_x) as i32;
    part(
        &mut golden,
        cat(&[
            &2u32.to_le_bytes(),
            &1u64.to_le_bytes(), &1u32.to_le_bytes(), &2u32.to_le_bytes(), &0u32.to_le_bytes(), &1u32.to_le_bytes(),
            &1u64.to_le_bytes(), &i128s([0, 0, 0]), &i64s([0, 0, 0]), &identity, &i64s([0, 0, 0]),
            &9u64.to_le_bytes(), &1u32.to_le_bytes(), &1u32.to_le_bytes(), &1u32.to_le_bytes(), &0u32.to_le_bytes(),
            &1u64.to_le_bytes(), &i128s([-s, 2 * s, 3 * s - i128::from(v)]), &i64s([0, 0, -v]), &identity,
            &i64s([0, 0, 0]),
            // Ship part: frame 1, vacant seat, vacant pilot at epoch 0, no latched demand.
            &1u32.to_le_bytes(), &0u64.to_le_bytes(), &0u32.to_le_bytes(), &0u64.to_le_bytes(), &0u64.to_le_bytes(),
            &0u32.to_le_bytes(),
            // Actuation: SCM, nothing demanded, X braking at its -X limit's fraction.
            &0u32.to_le_bytes(), &i32s(&[0; 6]), &i32s(&[applied_x, 0, 0, 0, 0, 0]),
            // The reference model's tag (version 2 since WP-F5 PR 2) and its empty state.
            &0x5245_4602u32.to_le_bytes(), &0u32.to_le_bytes(),
            // Its quantum state (encoding 4, WP-F6 §8.2): the created one, Idle with every field 0 and no leg (56 bytes).
            &[0u8; 56],
            // Encoding 5 (WP-F8 §2.4): its sparse aperture and lift lists, empty (every row initial).
            &0u32.to_le_bytes(), &0u32.to_le_bytes(),
        ]),
    );
    assert_eq!(bytes, golden, "the registry encoding differs from its specification");
    assert_eq!(bytes.len(), 4 + 20 + 24 + 196 + 404 + 56);
    assert_eq!(
        blake3::hash(&bytes).to_hex().as_str(),
        "a141f31fb657c9583b29bd4a4642a718810232d128cc3d7ff8d7b4572ddccf67"
    );
}

/// WP-F6 §8.2 (code review r2, finding 5): encoding 4's quantum state in three non-default vectors written from the wire
/// layout (§8.2's field order, little-endian), every field a distinguishable value: a ship with a stage-3q sample, one
/// in Transit on an uncut leg and one on a cut leg. Each is checked both ways in the golden world's ship row (ship 9, the
/// last entity, so its quantum state ends the encoding): the struct encodes to exactly these bytes, and these bytes
/// decode to exactly the struct. A swap of two same-width fields in both the encoder and the decoder fails here.
#[test]
fn encoding_four_quantum_vectors() {
    use uc_rules::flight::Quat;
    use uc_rules::quantum::{Leg, Phase, QuantumState, Sample};
    let mut w = world();
    applied(w.apply0(&Op::Create(Create {
        id: Some(PersistId(9)),
        kind: Kind::Ship,
        frame: 0,
        content: 1,
        pos_mm: [-1, 2, 3],
        vel_mm_s: [30, 0, -1],
        orientation: [0; 4],
    })));
    applied(w.apply0(&create(None, Kind::Body, ship_frame(&w, 9), 0)));
    w.advance(Tick(1));
    let base = w.encode();
    // Encoding 5 (WP-F8 §2.4): the ship row ends with its two empty sparse lists (two u32 counts) after the quantum state.
    assert!(base.ends_with(&[0u8; 64]), "the created state and the empty lists end the encoding");
    // The base with its last 56 bytes (ship 9's created quantum state) replaced by `tail`, the entities part's length
    // adjusted: the bytes the specification gives for that state.
    let splice = |tail: &[u8]| {
        let mut off = 4;
        for _ in 0..3 {
            off += 8 + u64::from_le_bytes(base[off..off + 8].try_into().unwrap()) as usize;
        }
        let len = u64::from_le_bytes(base[off..off + 8].try_into().unwrap()) - 56 + tail.len() as u64;
        let mut out = base[..base.len() - 64].to_vec();
        out[off..off + 8].copy_from_slice(&len.to_le_bytes());
        out.extend_from_slice(tail);
        out.extend_from_slice(&[0u8; 8]);
        out
    };
    let i128s = |v: &[i128]| v.iter().flat_map(|x| x.to_le_bytes()).collect::<Vec<u8>>();
    // The sample: Spooled, targeted, calibrating, cooled, with a sample; no leg.
    let sample = QuantumState {
        phase: Phase::Spooled,
        spool: 0x0102_0304,
        target: 0x1112_1314,
        target_tick: 0x2122_2324_2526_2728,
        calibration: 0x3132_3334_3536_3738,
        cooldown_end: 0x4142_4344_4546_4748,
        sample: Sample { requirement: 0x5152_5354_5556_5758, cos_ppm: -0x6162_6364, flags: 0x7172_7374 },
        leg: None,
    };
    let state_bytes = |phase: u32, q: &QuantumState, flag: u32| {
        [
            &phase.to_le_bytes()[..],
            &q.spool.to_le_bytes(),
            &q.target.to_le_bytes(),
            &q.target_tick.to_le_bytes(),
            &q.calibration.to_le_bytes(),
            &q.cooldown_end.to_le_bytes(),
            &q.sample.requirement.to_le_bytes(),
            &q.sample.cos_ppm.to_le_bytes(),
            &q.sample.flags.to_le_bytes(),
            &flag.to_le_bytes(),
        ]
        .concat()
    };
    let sample_bytes = state_bytes(2, &sample, 0);
    assert_eq!(sample_bytes.len(), 56);
    // The legs: every field its own pattern; the uncut one has cut 0 and wb 0.
    let big = |k: i128| (0x0F0E_0D0C_0B0A_0908_0706_0504_0302_0100 + (k << 120)) * if k % 2 == 0 { 1 } else { -1 };
    let leg = |cut: u32, wb: i128| Leg {
        route_frame: 0x8182_8384,
        destination: 0x9192_9394,
        departure_tick: 0xA1A2_A3A4_A5A6_A7A8,
        start: [big(1), big(2), big(3)],
        delta: [big(4), big(5), big(6)],
        length: big(7),
        v0: -0x0B0C_0D0E_0F10_1112,
        n1: 0xC1C2_C3C4,
        n2: 0xD1D2_D3D4,
        h: 0xE1E2_E3E4,
        c: 0xF1F2_F3F4,
        t: big(8),
        cut,
        index: 0x1A1B_1C1D,
        w: big(9),
        wb,
        rem: [big(10), big(11), big(12)],
        origin_frame: 0x2A2B_2C2D,
        origin_pos: [big(13), big(14), big(15)],
        origin_q: Quat([0x3A3B_3C3D, -0x4A4B_4C4D, 0x5A5B_5C5D, -0x6A6B_6C6D]),
    };
    let leg_bytes = |l: &Leg| {
        [
            &l.route_frame.to_le_bytes()[..],
            &l.destination.to_le_bytes(),
            &l.departure_tick.to_le_bytes(),
            &i128s(&l.start),
            &i128s(&l.delta),
            &l.length.to_le_bytes(),
            &l.v0.to_le_bytes(),
            &l.n1.to_le_bytes(),
            &l.n2.to_le_bytes(),
            &l.h.to_le_bytes(),
            &l.c.to_le_bytes(),
            &l.t.to_le_bytes(),
            &l.cut.to_le_bytes(),
            &l.index.to_le_bytes(),
            &l.w.to_le_bytes(),
            &l.wb.to_le_bytes(),
            &i128s(&l.rem),
            &l.origin_frame.to_le_bytes(),
            &i128s(&l.origin_pos),
            &l.origin_q.0.iter().flat_map(|v| v.to_le_bytes()).collect::<Vec<u8>>(),
        ]
        .concat()
    };
    let transit = |cut: u32, wb: i128| {
        let q = QuantumState { phase: Phase::Transit, leg: Some(leg(cut, wb)), ..sample };
        let bytes = [state_bytes(3, &q, 1), leg_bytes(&leg(cut, wb))].concat();
        (q, bytes)
    };
    let cases = [("sample", sample, sample_bytes), {
        let (q, b) = transit(0, 0);
        ("uncut Transit", q, b)
    }, {
        let (q, b) = transit(0x7B7C_7D7E, big(16));
        ("cut Transit", q, b)
    }];
    for (name, q, bytes) in cases {
        assert_eq!(bytes.len(), if q.leg.is_some() { 56 + 324 } else { 56 }, "{name}");
        let spliced = splice(&bytes);
        // Encode: the struct gives exactly the specification's bytes.
        let mut d = encoding::decode(&base).unwrap();
        d.entities.get_mut(&PersistId(9)).unwrap().ship.as_mut().unwrap().quantum = q;
        assert_eq!(encoding::encode(&d.registry, d.entities.iter()), spliced, "{name}: encode");
        // Decode: the specification's bytes give exactly the struct.
        let back = encoding::decode(&spliced).unwrap();
        assert_eq!(back.entities[&PersistId(9)].ship.as_ref().unwrap().quantum, q, "{name}: decode");
    }
}

/// Each part of the encoding has its own hash, and a change to one part changes that part's hash alone.
#[test]
fn a_change_names_its_part() {
    let base = {
        let mut w = world();
        applied(w.apply0(&create(Some(1), Kind::Ship, 0, 0)));
        applied(w.apply0(&create(Some(2), Kind::Body, 0, 0)));
        applied(w.apply0(&Op::Destroy(fence(&w, 2))));
        w
    };
    let before = encoding::part_hashes(&base.encode()).unwrap();
    let decoded = encoding::decode(&base.encode()).unwrap();
    let changed = |edit: &dyn Fn(&mut encoding::Decoded)| {
        let mut d = encoding::decode(&base.encode()).unwrap();
        edit(&mut d);
        encoding::part_hashes(&encoding::encode(&d.registry, d.entities.iter())).unwrap()
    };
    let cases: [(usize, Box<dyn Fn(&mut encoding::Decoded)>); 4] = [
        (0, Box::new(|d| d.registry.mint += 1)),
        (1, Box::new(|d| *d.registry.tombstones.get_mut(&PersistId(2)).unwrap() += 1)),
        (2, Box::new(|d| d.registry.frames.get_mut(&1).unwrap().epoch += 1)),
        (3, Box::new(|d| d.entities.get_mut(&PersistId(1)).unwrap().vel[0] += 1)),
    ];
    assert_eq!(decoded.entities.len(), 1);
    for (index, edit) in cases {
        let after = changed(&*edit);
        for part in 0..4 {
            assert_eq!(after[part] != before[part], part == index, "{} changed {}", encoding::PARTS[index], encoding::PARTS[part]);
        }
    }
}

/// A measurement, not a contract (WP-F1 exit check, for information; F4 owns the 3 µs budget of §2.4): stages 2–6 for
/// 1,000 entities (500 ships with a body aboard each), in µs per entity-tick. Run explicitly, in release:
/// `cargo test --release -p uc-rules --test world -- --ignored --nocapture step_cost`.
#[test]
#[ignore]
fn step_cost_with_1000_entities() {
    let mut w = world();
    for i in 0..500u64 {
        applied(w.apply0(&Op::Create(Create {
            id: Some(PersistId(1 + 2 * i)),
            kind: Kind::Ship,
            frame: 0,
            content: 0,
            pos_mm: [i as i64 * 1000, 0, 0],
            vel_mm_s: [90, -45, 7],
            orientation: [0; 4],
        })));
        let frame = ship_frame(&w, 1 + 2 * i);
        applied(w.apply0(&Op::Create(Create {
            id: Some(PersistId(2 + 2 * i)),
            kind: Kind::Body,
            frame,
            content: 0,
            pos_mm: [0, 500, 0],
            vel_mm_s: [-3, 1, 0],
            orientation: [0; 4],
        })));
    }
    let ticks = 2_000u64;
    let start = std::time::Instant::now();
    for t in 1..=ticks {
        w.advance(Tick(t));
    }
    let per_entity_tick = start.elapsed().as_secs_f64() * 1e6 / (ticks as f64 * 1000.0);
    let hash = start.elapsed().as_nanos() as u64 ^ u64::from_le_bytes(w.state_hash()[..8].try_into().unwrap());
    println!("UCRULES_STEP_COST entities=1000 ticks={ticks} us_per_entity_tick={per_entity_tick:.4} ({hash:x})");
}

/// Holistic review CORE-6: the state hash is BLAKE3 of the canonical encoding however it is computed (streamed into
/// the hasher, never built). The golden registry and 200 random ones (ships, bodies aboard them, tombstones, reframes,
/// velocities), each at every tick: `state_hash() == blake3(encode())`, and `encode()` is what the registry's decoded
/// form encodes to.
#[test]
fn the_state_hash_is_blake3_of_the_encoding() {
    let check = |w: &World, what: &str| {
        let bytes = w.encode();
        assert_eq!(w.state_hash(), *blake3::hash(&bytes).as_bytes(), "{what}: state_hash is BLAKE3 of encode");
        let d = encoding::decode(&bytes).unwrap();
        assert_eq!(encoding::encode(&d.registry, d.entities.iter()), bytes, "{what}: the encoding round-trips");
        // The parts' length prefixes are the parts' lengths: the part hashes read the whole encoding.
        encoding::part_hashes(&bytes).unwrap();
    };
    // The golden registry of `canonical_encoding_golden_bytes`.
    let mut w = world();
    applied(w.apply0(&Op::Create(Create {
        id: Some(PersistId(9)),
        kind: Kind::Ship,
        frame: 0,
        content: 1,
        pos_mm: [-1, 2, 3],
        vel_mm_s: [30, 0, -1],
        orientation: [0; 4],
    })));
    applied(w.apply0(&create(None, Kind::Body, ship_frame(&w, 9), 0)));
    applied(w.apply0(&create(Some(4), Kind::Body, 0, 0)));
    applied(w.apply0(&Op::Destroy(fence(&w, 4))));
    check(&w, "golden, before its tick");
    w.advance(Tick(1));
    check(&w, "golden");
    // Random registries: a xorshift stream per registry, every command's outcome whatever the rules decide.
    let (mut tombstones, mut ships, mut aboard) = (0, 0, 0);
    for seed in 1..=200u64 {
        let mut x = seed.wrapping_mul(0x9e37_79b9_7f4a_7c15) | 1;
        let mut next = move |n: u64| {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            x % n
        };
        let mut w = world();
        for tick in 1..=6u64 {
            for _ in 0..next(8) {
                let live: Vec<u64> = w.entities().keys().map(|id| id.0).collect();
                let pick = |n: u64| live.get(n as usize % live.len().max(1)).copied();
                let op = match next(6) {
                    0 | 1 => Op::Create(Create {
                        id: (next(3) != 0).then(|| PersistId(1 + next(40))),
                        kind: Kind::Ship,
                        frame: 0,
                        content: next(3) as u32,
                        pos_mm: [next(9_000) as i64 - 4_500, next(9_000) as i64, -(next(500) as i64)],
                        vel_mm_s: [next(200) as i64 - 100, 0, next(50) as i64],
                        orientation: [next(1 << 20) as i32, 0, next(1 << 20) as i32, 1 << 29],
                    }),
                    2 => {
                        let frame = pick(next(64)).and_then(|id| w.entities()[&PersistId(id)].ship.as_ref().map(|s| s.frame)).unwrap_or(0);
                        create((next(2) == 0).then(|| 1 + next(40)), Kind::Body, frame, 0)
                    }
                    3 => match pick(next(64)) {
                        Some(id) => Op::Destroy(fence(&w, id)),
                        None => continue,
                    },
                    4 => match (pick(next(64)), pick(next(64))) {
                        (Some(id), Some(to)) => {
                            let frame = w.entities()[&PersistId(to)].ship.as_ref().map_or(0, |s| s.frame);
                            Op::Reframe(fence(&w, id), frame)
                        }
                        _ => continue,
                    },
                    _ => match pick(next(64)) {
                        Some(id) => Op::Thrust(fence(&w, id), [next(2_000) as i64 - 1_000, next(2_000) as i64 - 1_000, 0]),
                        None => continue,
                    },
                };
                w.apply(&op, Tick(tick));
            }
            w.advance(Tick(tick));
            check(&w, &format!("registry {seed} tick {tick}"));
        }
        tombstones += w.registry().tombstones.len();
        ships += w.entities().values().filter(|e| e.ship.is_some()).count();
        aboard += w.entities().values().filter(|e| e.frame != 0).count();
    }
    // The random registries reach every part: tombstones, ship frames and entities aboard them.
    assert!(tombstones > 100 && ships > 400 && aboard > 100, "{tombstones} tombstones, {ships} ships, {aboard} aboard");
}
