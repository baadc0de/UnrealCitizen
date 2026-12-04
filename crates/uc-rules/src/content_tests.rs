//! The content's section index against the definitions it replaces (holistic review CORE-2): every accessor that
//! now reads a recorded position returns exactly what the scan of the bundle's sections by id returned, whatever the
//! order of the sections, and the frame derivations that take every interior in one pass give the same frames.
use super::*;
use uc_pack::{Body, Section};

/// The accessors as they were before the index: one scan of the sections per call.
mod scan {
    use super::*;

    pub fn environments(c: &Content) -> Vec<&uc_pack::Pack> {
        c.environments
            .iter()
            .filter_map(|id| {
                c.bundle.sections.iter().find_map(|s| match &s.body {
                    Body::Environment(p) if &s.id == id => Some(p),
                    _ => None,
                })
            })
            .collect()
    }
    pub fn vehicle(c: &Content, ordinal: u32) -> Option<&uc_pack::Pack> {
        let id = c.vehicle_id(ordinal)?;
        c.bundle.sections.iter().find_map(|s| match &s.body {
            Body::Vehicle(p) if s.id == id => Some(p),
            _ => None,
        })
    }
    pub fn flight(c: &Content, ordinal: u32) -> Option<&uc_pack::flight::Flight> {
        let id = c.vehicle_id(ordinal)?;
        c.bundle.sections.iter().find_map(|s| match &s.body {
            Body::Flight(f) if s.id == id => Some(f),
            _ => None,
        })
    }
    pub fn vehicle_interior(c: &Content, ordinal: u32) -> Option<&uc_pack::Interior> {
        crate::interior::interior_of(&c.bundle, c.vehicle_id(ordinal)?)
    }
    pub fn vehicle_landing(c: &Content, ordinal: u32) -> Option<&uc_pack::Landing> {
        crate::landing::section::landing_of(&c.bundle, c.vehicle_id(ordinal)?)
    }
    pub fn terrain(c: &Content, frame: u32) -> Option<&uc_pack::Terrain> {
        let w = c.bundle.sections.iter().find_map(|s| match &s.body {
            Body::World(w) => Some(w),
            _ => None,
        })?;
        let k = frame.checked_sub(1)?;
        c.bundle.sections.iter().find_map(|s| match &s.body {
            Body::Terrain(t) if w.resolve(&t.body) == Some(k) => Some(t),
            _ => None,
        })
    }
    pub fn drive(c: &Content, ordinal: u32) -> Option<crate::quantum::Drive> {
        let id = c.vehicle_id(ordinal)?;
        c.bundle
            .sections
            .iter()
            .find_map(|s| match &s.body {
                Body::Quantum(q) if s.id == id => Some(q),
                _ => None,
            })
            .map(|q| crate::quantum::Drive::admit(q).unwrap())
    }
    /// `environment_frames` with one `interior_of` scan per environment.
    pub fn environment_frames(bundle: &Bundle) -> Vec<ContentFrame> {
        bundle
            .sections
            .iter()
            .filter(|s| s.body.kind() == SectionKind::Environment)
            .enumerate()
            .map(|(i, s)| ContentFrame {
                id: i as u32 + 1,
                environment: Some(i as u32),
                grid: crate::interior::interior_of(bundle, &s.id)
                    .and_then(|interior| interior.grid.as_ref())
                    .map(crate::interior::interior_grid_rule),
                ..ContentFrame::default()
            })
            .collect()
    }
}

fn pack(json: &str) -> uc_pack::Pack {
    serde_json::from_str(json).unwrap()
}
fn terrain_on(body: Vec<uc_pack::world::Segment>) -> Section {
    use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw};
    let raw = |s: &str| Raw::parse_decimal(s).unwrap();
    let t = uc_pack::Terrain {
        body,
        width: 2,
        height: 1,
        samples: vec![16_384, 65_535],
        negative_offset: Interpreted::new(Field::TerrainOffset, raw("0.25"), Model::Fraction, Provenance::Declared, 0).unwrap(),
        scale_h: Interpreted::new(Field::TerrainScale, raw("4096"), Model::Metres, Provenance::Declared, 0).unwrap(),
        projection: uc_pack::terrain::Projection::N7ContainingTexel,
        projection_provenance: Provenance::Declared,
        projection_note: 0,
        notes: vec!["test".into()],
    };
    Section::new(uc_pack::world::path_id(&t.body), Body::Terrain(t))
}

/// Three ship assets (differing in their flight mass and their landing gear), the station and hangar environments, the
/// world fixture and a terrain on its first body: every kind the index records, each asset's sections apart.
fn bundle() -> Bundle {
    let world: uc_pack::World = serde_json::from_str(include_str!("../../uc-pack/fixtures/world.json")).unwrap();
    let body = world.frames.iter().find(|f| f.kind == uc_pack::world::FrameKind::Body).unwrap().path.clone();
    let mut hangar = pack(include_str!("../../uc-pack/fixtures/platform.json"));
    hangar.poses.push(uc_pack::Pose {
        id: "interior/0:a1/pad-guid".into(),
        kind: uc_pack::PoseKind::Pad,
        initial: uc_pack::Transform { origin: [0; 3], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: Some([30_000, 30_000, 10_000]),
    });
    let mut sections = Vec::new();
    for (k, id) in ["ship-a", "ship-b", "ship-c"].into_iter().enumerate() {
        let mut flight: uc_pack::Flight = serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap();
        flight.mass_g += k as i64;
        let mut vehicle = pack(include_str!("../../uc-pack/fixtures/vehicle.json"));
        // Each asset's contact section differs, so a lookup that returned another asset's would be seen.
        vehicle.frame = id.into();
        if k == 1 {
            vehicle.supports.clear();
        }
        sections.push(Section::new(id, Body::Vehicle(vehicle)));
        sections.push(Section::new(id, Body::Flight(flight)));
        sections.push(Section::new(id, Body::Quantum(serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap())));
    }
    sections.push(Section::new("env/station.socpak", Body::Environment(pack(include_str!("../../uc-pack/fixtures/platform.json")))));
    sections.push(Section::new("env/hangar.socpak", Body::Environment(hangar)));
    sections.push(Section::new("route", Body::World(world)));
    sections.push(terrain_on(body));
    crate::landing::with_inert_sections(Bundle { sections })
}

/// Every indexed accessor against its scan, over every ordinal and frame the content could be asked for, and a few
/// beyond.
fn compare(c: &Content, what: &str) {
    let same = |a: Option<*const ()>, b: Option<*const ()>, name: &str, k: u32| {
        assert_eq!(a, b, "{what}: {name}({k}) is the section the scan finds");
    };
    let p = |x: Option<&uc_pack::Pack>| x.map(|r| std::ptr::from_ref(r).cast::<()>());
    for k in 0..c.vehicles() as u32 + 2 {
        same(p(c.vehicle(k)), p(scan::vehicle(c, k)), "vehicle", k);
        same(
            c.flight(k).map(|r| std::ptr::from_ref(r).cast()),
            scan::flight(c, k).map(|r| std::ptr::from_ref(r).cast()),
            "flight",
            k,
        );
        same(
            c.vehicle_interior(k).map(|r| std::ptr::from_ref(r).cast()),
            scan::vehicle_interior(c, k).map(|r| std::ptr::from_ref(r).cast()),
            "vehicle_interior",
            k,
        );
        same(
            c.vehicle_landing(k).map(|r| std::ptr::from_ref(r).cast()),
            scan::vehicle_landing(c, k).map(|r| std::ptr::from_ref(r).cast()),
            "vehicle_landing",
            k,
        );
        assert_eq!(c.quantum(k).cloned(), scan::drive(c, k), "{what}: quantum({k})");
    }
    let (now, before) = (c.environments(), scan::environments(c));
    assert_eq!(now.len(), before.len(), "{what}: environments");
    for (e, (a, b)) in now.iter().zip(&before).enumerate() {
        same(p(Some(a)), p(Some(b)), "environments", e as u32);
        same(p(c.environment(e as u32)), p(Some(b)), "environment", e as u32);
    }
    assert!(c.environment(now.len() as u32).is_none(), "{what}: no environment beyond the last");
    for frame in 0..c.frames().len() as u32 + 3 {
        same(
            c.terrain(frame).map(|r| std::ptr::from_ref(r).cast()),
            scan::terrain(c, frame).map(|r| std::ptr::from_ref(r).cast()),
            "terrain",
            frame,
        );
    }
    assert!(c.terrain(u32::MAX).is_none() && scan::terrain(c, u32::MAX).is_none());
}

fn shuffled(mut b: Bundle, seed: u64) -> Bundle {
    let mut x = seed.wrapping_mul(0x9e37_79b9_7f4a_7c15) | 1;
    for i in (1..b.sections.len()).rev() {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        b.sections.swap(i, (x % (i as u64 + 1)) as usize);
    }
    b
}

#[test]
fn the_section_index_is_the_scan() {
    let c = Content::new(bundle(), [7; 32], &Requirements::rules()).unwrap();
    assert_eq!((c.vehicles(), c.environments().len()), (3, 2));
    assert!(c.terrain(3).is_some() || (1..8).any(|f| c.terrain(f).is_some()), "the fixture's terrain is found");
    assert!((0..3).all(|k| c.vehicle(k).is_some() && c.flight(k).is_some() && c.vehicle_interior(k).is_some() && c.vehicle_landing(k).is_some()));
    compare(&c, "bundle order");
    // Shuffled section orders: ordinals follow the order of the vehicle and environment sections, companions sit
    // anywhere. Every order the rules admit is compared, and most are admitted.
    let mut admitted = 0;
    for seed in 1..=60 {
        let b = shuffled(bundle(), seed);
        if let Ok(c) = Content::new(b, [7; 32], &Requirements::rules()) {
            admitted += 1;
            compare(&c, &format!("shuffle {seed}"));
        }
    }
    assert!(admitted >= 30, "{admitted} of 60 shuffled bundles admitted");
}

/// A bundle that is not the decoder's (given frames, `with_frames`): two sections of one kind and id. The index
/// records the first, as the scan found the first.
#[test]
fn a_repeated_section_resolves_to_the_first() {
    let mut b = bundle();
    b.sections.retain(|s| !matches!(s.body, Body::World(_) | Body::Terrain(_)));
    let mut again: uc_pack::Flight = serde_json::from_str(include_str!("../../uc-pack/fixtures/flight.json")).unwrap();
    again.mass_g = 1;
    b.sections.push(Section::new("ship-b", Body::Flight(again)));
    let mut twin = pack(include_str!("../../uc-pack/fixtures/platform.json"));
    twin.frame = "twin".into();
    (twin.poses, twin.apertures, twin.objects, twin.supports) = (vec![], vec![], vec![], vec![]);
    b.sections.push(Section::new("env/station.socpak", Body::Environment(twin)));
    let frames = scan::environment_frames(&b);
    assert_eq!(environment_frames(&b), frames, "the frames of the one-pass derivation");
    let c = Content::with_frames(b, [7; 32], &Requirements::rules(), frames).unwrap();
    assert_ne!(c.flight(1).unwrap().mass_g, 1, "the first flight section of ship-b");
    compare(&c, "repeated sections");
}

/// The worldless derivation over many environments, half of them with a grid: the one-pass frames are the per-scan
/// frames.
#[test]
fn environment_frames_are_the_scans_frames() {
    let mut sections = Vec::new();
    for k in 0..300 {
        let id = format!("env/{k}.socpak");
        let p = pack(include_str!("../../uc-pack/fixtures/platform.json"));
        let mut interior = uc_pack::Interior::inert(uc_pack::interior::Owner::Environment, p.apertures.len());
        if k % 2 == 0 {
            interior.grid = Some(uc_pack::interior::Grid { gravity_um_s2: [0, 0, -(k as i64)], inherit: k % 4 == 0, extent: None });
        }
        // Interiors before and after their environments.
        if k % 3 == 0 {
            sections.push(Section::new(id.clone(), Body::Interior(interior)));
            sections.push(Section::new(id, Body::Environment(p)));
        } else {
            sections.push(Section::new(id.clone(), Body::Environment(p)));
            sections.push(Section::new(id, Body::Interior(interior)));
        }
    }
    let b = Bundle { sections };
    let frames = environment_frames(&b);
    assert_eq!(frames, scan::environment_frames(&b));
    assert_eq!(frames.iter().filter(|f| f.grid.is_some()).count(), 150);
}

/// The derivations `f` ran: the landing admission, the body layout, the quantum destinations.
fn derivations<T>(f: impl FnOnce() -> T) -> ([u32; 3], T) {
    DERIVATIONS.with(|c| c.set([0; 3]));
    let out = f();
    (DERIVATIONS.with(std::cell::Cell::get), out)
}

/// Holistic review CORE-7: session creation runs the landing admission, the body layout and the quantum destinations
/// once each (they ran twice: in `bundle_frames` and again in `Content::checked`), and keeps what they derived; a
/// world's rules derive each vehicle's interior once (twice before: for its forest and for itself).
#[test]
fn a_session_derives_each_thing_once() {
    // With a world section.
    let (n, c) = derivations(|| Content::new(bundle(), [7; 32], &Requirements::rules()).unwrap());
    assert_eq!(n, [1, 1, 1], "landing admission, body layout, destinations: once each");
    // What it keeps is what the separate derivations give.
    let frames = bundle_frames(c.bundle()).unwrap();
    assert_eq!(c.frames(), frames);
    assert_eq!(*c.landing(), crate::landing::admit(c.bundle(), &frames).unwrap());
    let world = c.bundle().sections.iter().find_map(|s| match &s.body {
        Body::World(w) => Some(w),
        _ => None,
    });
    assert_eq!(c.destinations(), crate::quantum::destinations(world.unwrap(), &frames).unwrap());
    assert!(!c.destinations().is_empty() && !c.landing().pads.is_empty(), "the fixture has destinations and pads");
    // The bundle check alone runs the same derivations, once.
    let (n, _) = derivations(|| bundle_frames(c.bundle()).unwrap());
    assert_eq!(n, [1, 1, 1]);
    // Without a world section: no body, no destination.
    let mut worldless = bundle();
    worldless.sections.retain(|s| !matches!(s.body, Body::World(_) | Body::Terrain(_)));
    let (n, w) = derivations(|| Content::new(worldless, [7; 32], &Requirements::rules()).unwrap());
    assert_eq!(n, [1, 0, 0]);
    assert!(w.destinations().is_empty());
    assert_eq!(*w.landing(), crate::landing::admit(w.bundle(), w.frames()).unwrap());
    // Frames the caller gives (unit tests): computed and checked here, once.
    let (n, given) = derivations(|| Content::with_frames(c.bundle().clone(), [7; 32], &Requirements::rules(), frames.clone()).unwrap());
    assert_eq!(n, [1, 1, 1]);
    assert_eq!((given.destinations(), given.landing()), (c.destinations(), c.landing()));

    crate::INTERIORS_DERIVED.with(|n| n.set(0));
    let rules = crate::Rules::<crate::flight::Reference>::new(&c).unwrap();
    assert_eq!(crate::INTERIORS_DERIVED.with(std::cell::Cell::get), c.vehicles() as u32, "one derived interior a vehicle");
    assert!((0..c.vehicles() as u32).all(|k| rules.interior(k).is_some()));
}

/// The refusals of session creation are the bundle check's, message for message, whichever derivation refuses: a body
/// layout, a quantum destination, a landing section.
#[test]
fn refusals_are_the_same_through_both_entries() {
    let refusal = |edit: &dyn Fn(&mut Bundle)| -> String {
        let mut b = bundle();
        edit(&mut b);
        let frames = bundle_frames(&b).unwrap_err();
        let content = Content::new(b, [7; 32], &Requirements::rules()).unwrap_err();
        assert_eq!(frames, content, "one refusal through bundle_frames and Content::new");
        content
    };
    let world = |b: &mut Bundle| -> usize { b.sections.iter().position(|s| matches!(s.body, Body::World(_))).unwrap() };
    // A landing section whose sprung gears do not join the vehicle's supports.
    let e = refusal(&|b| {
        let at = b.sections.iter().position(|s| matches!(s.body, Body::Landing(_))).unwrap();
        b.sections[at].body = Body::Landing(uc_pack::Landing::none());
    });
    assert!(e.contains("landing"), "{e}");
    // A world frame whose orientation is not canonical.
    let e = refusal(&|b| {
        let k = world(b);
        if let Body::World(w) = &mut b.sections[k].body {
            w.frames[1].orientation = [0, 0, 0, 5];
        }
    });
    assert!(e.contains("orientation"), "{e}");
    // A destination that names no frame.
    let e = refusal(&|b| {
        let k = world(b);
        if let Body::World(w) = &mut b.sections[k].body {
            let n = w.frames.len() as u32;
            w.destinations[0].frame = n + 7;
        }
    });
    assert!(e.contains("world section"), "{e}");
}
