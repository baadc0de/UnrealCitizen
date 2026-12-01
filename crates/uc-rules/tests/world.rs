//! The registry's limits, exhaustion, restore validation, the canonical encoding and the content checks (WP-F1 §1–4).
use std::sync::Arc;
use uc_pack::{Body as Section, Bundle, Kind as SectionKind, Pack};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, ContentFrame, Create, Fence, Kind, Op, Outcome, Requirements, World, encoding, limits,
};

/// A synthetic flight section (the uc-pack codec test's).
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
    }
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
                    uc_pack::Section {
                        id: (*id).into(),
                        body: Section::Vehicle(pack(id)),
                    },
                    uc_pack::Section {
                        id: (*id).into(),
                        body: Section::Flight(flight()),
                    },
                ]
            })
            .collect(),
    }
}
/// Vehicle sections only, without their flight sections.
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
    Arc::new(Content::with_frames(bundle(vehicles), [7; 32], &Requirements::rules(), vec![]).unwrap())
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
    let flight_for = |id: &str| uc_pack::Section {
        id: id.into(),
        body: Section::Flight(flight()),
    };
    let needs_flight = Requirements {
        ship: vec![(SectionKind::Flight, 1)],
        session: vec![],
    };
    // Both assets with their flight section: accepted.
    let mut b = bare(&["a", "b"]);
    b.sections.push(flight_for("a"));
    b.sections.push(flight_for("b"));
    assert!(Content::with_frames(b.clone(), [0; 32], &needs_flight, vec![]).is_ok());
    // A missing companion.
    let mut missing = bare(&["a", "b"]);
    missing.sections.push(flight_for("a"));
    assert!(Content::with_frames(missing, [0; 32], &needs_flight, vec![]).unwrap_err().contains("ship asset b"));
    // A companion at another schema than required.
    let schema2 = Requirements {
        ship: vec![(SectionKind::Flight, 2)],
        session: vec![],
    };
    assert!(Content::with_frames(b.clone(), [0; 32], &schema2, vec![]).is_err());
    // An orphan: a flight section for an asset with no vehicle section.
    let mut orphan = bare(&["a"]);
    orphan.sections.push(flight_for("z"));
    let none = Requirements { ship: vec![], session: vec![] };
    assert!(Content::with_frames(orphan, [0; 32], &none, vec![]).unwrap_err().contains("no vehicle"));
    // The production rules require each ship's flight section (WP-F4 §1).
    assert!(Content::with_frames(bare(&["a"]), [0; 32], &Requirements::rules(), vec![]).unwrap_err().contains("flight"));
    // A session-level requirement.
    let session = Requirements {
        ship: vec![],
        session: vec![(SectionKind::Environment, 1)],
    };
    assert!(Content::with_frames(bare(&["a"]), [0; 32], &session, vec![]).is_err());
    // A reordered bundle is other content: the ordinals follow its order.
    let reordered = Content::with_frames(bundle(&["b", "a"]), [1; 32], &Requirements::rules(), vec![]).unwrap();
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
        <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), &bytes).unwrap()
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
    w = <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), &crafted).unwrap();
    applied(w.apply0(&create(Some(1), Kind::Body, 0, 0)));
    applied(w.apply0(&create(Some(2), Kind::Body, 0, 0)));
    // Every slot is taken: a new id is denied; a tombstoned one can come back; destroy is never denied.
    assert_eq!(w.apply0(&create(Some(3), Kind::Body, 0, 0)).code, Code::Denied);
    applied(w.apply0(&create(Some(1_000_000), Kind::Body, 0, 0)));
    applied(w.apply0(&Op::Destroy(fence(&w, 1))));
    applied(w.apply0(&create(Some(1), Kind::Body, 0, 0)));
    let again = <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), &w.encode()).unwrap();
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
    let restore = |bytes: &[u8]| <World>::restore(content(&["a", "b", "c"]), UniverseSeed([3; 32]), bytes);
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
        Content::with_frames(
            bundle(&["a", "b", "c"]),
            [7; 32],
            &Requirements::rules(),
            vec![ContentFrame {
                id: 1,
                parent: 0,
                translation_um: uc_rules::content::um([1, 2, 3]),
                environment: None,
            ..ContentFrame::default()
            }],
        )
        .unwrap(),
    );
    assert!(<World>::restore(framed, UniverseSeed([3; 32]), &good).is_err());
    // Trailing bytes.
    let mut long = good.clone();
    long.push(0);
    assert!(restore(&long).is_err());
}

#[test]
fn content_frames_carry_their_translation_through_a_reframe() {
    let framed = Arc::new(
        Content::with_frames(
            bundle(&["a"]),
            [7; 32],
            &Requirements::rules(),
            vec![
                ContentFrame {
                    id: 1,
                    parent: 0,
                    translation_um: uc_rules::content::um([1000, 0, 0]),
                    environment: None,
                ..ContentFrame::default()
                },
                ContentFrame {
                    id: 2,
                    parent: 1,
                    translation_um: uc_rules::content::um([0, -250, 0]),
                    environment: None,
                ..ContentFrame::default()
                },
            ],
        )
        .unwrap(),
    );
    let mut w: World = World::new(framed, UniverseSeed([0; 32])).unwrap();
    applied(w.apply0(&create(Some(1), Kind::Body, 0, 0)));
    applied(w.apply0(&Op::Reframe(fence(&w, 1), 2)));
    assert_eq!(uc_rules::position::mm(w.entities()[&PersistId(1)].pos), [-1000, 250, 0]);
    w.advance(Tick(1));
    // Content frames may not repeat, skip their parent or nest too deep.
    let bad = |frames| Content::with_frames(bundle(&["a"]), [0; 32], &Requirements::rules(), frames).is_err();
    assert!(bad(vec![ContentFrame { id: 1, parent: 5, translation_um: uc_rules::content::um([0; 3]), environment: None, ..ContentFrame::default() }]));
    assert!(bad(vec![
        ContentFrame { id: 1, parent: 0, translation_um: uc_rules::content::um([0; 3]), environment: None, ..ContentFrame::default() },
        ContentFrame { id: 1, parent: 0, translation_um: uc_rules::content::um([0; 3]), environment: None, ..ContentFrame::default() },
    ]));
    let chain: Vec<_> = (1..=limits::DEPTH as u32 + 1)
        .map(|id| ContentFrame { id, parent: id - 1, translation_um: uc_rules::content::um([0; 3]), environment: None, ..ContentFrame::default() })
        .collect();
    assert!(bad(chain));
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
    let mut golden = 3u32.to_le_bytes().to_vec();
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
            // The reference model's tag and its empty state.
            &0x5245_4601u32.to_le_bytes(), &0u32.to_le_bytes(),
        ]),
    );
    assert_eq!(bytes, golden, "the registry encoding differs from its specification");
    assert_eq!(bytes.len(), 4 + 20 + 24 + 196 + 396);
    assert_eq!(
        blake3::hash(&bytes).to_hex().as_str(),
        "e7870e91f8b910bc6c2d9612632c325c5db476dff31667f95486b7d5c3a1ad7a"
    );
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
