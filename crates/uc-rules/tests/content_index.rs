//! Holistic review CORE-2 at the limit: a session over 65,536 environments (WP-F7's worldless fixture, each
//! environment its own content frame) is created, and a walker in the last environment's frame ticks, in time that
//! does not grow with the square of the sections. Before the content's section index a member lookup scanned every
//! section by id for every environment (about 4 × 10⁹ string compares for one walker tick), and the frames'
//! derivation scanned every section once per environment.
use std::sync::Arc;
use std::time::{Duration, Instant};
use uc_pack::{Body, Bundle, Layer, Object, Pack, Section};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{Code, Content, Create, Kind, Op, Requirements, World};

macro_rules! fixture {
    ($json:expr) => {
        serde_json::from_str($json).unwrap()
    };
}

/// One environment section with a single degenerate triangle at `at` (its box a point).
fn env(at: [i32; 3]) -> Pack {
    Pack {
        frame: "env".into(),
        objects: vec![Object { id: "floor".into(), layer: Layer::Deck, triangles: vec![[at, at, at]], aperture: None, open_triangles: None }],
        apertures: vec![],
        poses: vec![],
        supports: vec![],
    }
}

#[test]
fn a_session_over_65536_environments_is_created_and_ticks() {
    let n = 65_536u32;
    let mut sections = vec![
        Section::new("ship", Body::Vehicle(fixture!(include_str!("../../uc-pack/fixtures/vehicle.json")))),
        Section::new("ship", Body::Flight(fixture!(include_str!("../../uc-pack/fixtures/flight.json")))),
        Section::new("ship", Body::Quantum(fixture!(include_str!("../../uc-pack/fixtures/quantum.json")))),
        Section::new("Player", Body::Actor(fixture!(include_str!("../../uc-pack/fixtures/actor.json")))),
    ];
    sections.extend((0..n).map(|k| Section::new(format!("env/{k}.socpak"), Body::Environment(env([(k % 1000) as i32, 0, 0])))));
    let bundle = uc_rules::landing::with_inert_sections(Bundle { sections });

    let t = Instant::now();
    let content = Arc::new(Content::new(bundle, [7; 32], &Requirements::rules()).unwrap());
    let admitted = t.elapsed();
    assert_eq!((content.frames().len(), content.environments().len()), (n as usize, n as usize));
    // The lookups are the index's: the last environment is its own section.
    let last = content.environment(n - 1).unwrap();
    assert_eq!(last.objects[0].triangles[0][0], [((n - 1) % 1000) as i32, 0, 0]);
    assert!(content.environment(n).is_none());

    let t = Instant::now();
    let mut world: World = World::new(content, UniverseSeed([3; 32])).unwrap();
    let built = t.elapsed();

    // A walker in the last environment's frame (environment k is content frame k + 1): its contact set's own member
    // is that environment's section, looked up every tick.
    let walker = Op::Create(Create {
        id: Some(PersistId(7)),
        kind: Kind::Walker,
        frame: n,
        content: 0,
        pos_mm: [0, 0, 1_000],
        vel_mm_s: [0; 3],
        orientation: [0, 0, 0, 1 << 30],
    });
    assert_eq!(world.apply(&walker, Tick(1)).code, Code::Applied);
    let t = Instant::now();
    for tick in 1..=10 {
        world.advance(Tick(tick));
    }
    let ticked = t.elapsed();
    assert_eq!(world.entities()[&PersistId(7)].frame, n);
    println!("{n} environments: content {admitted:?}, world {built:?}, ten walker ticks {ticked:?}");
    // Generous ceilings for a shared machine and a dev build (measured: content 0.5 s, world 0.1 s, ten ticks 5 ms).
    assert!(admitted < Duration::from_secs(60), "content admitted in {admitted:?}");
    assert!(built < Duration::from_secs(60), "the world built in {built:?}");
    assert!(ticked < Duration::from_secs(10), "ten walker ticks took {ticked:?}");
}
