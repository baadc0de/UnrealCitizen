//! WP-F5 §2.6 through the C ABI: a spinning body's `UcFrame.orientation` is `q(t)` at the publication's tick (a fresh
//! session publishes `q(0)`, then `q(1)` after its first tick), a frame without spin publishes its stored words, the
//! world toy is a built-in content named by its digest, and `UC_CAP_ENVIRONMENT` is set.
use std::{mem::MaybeUninit, ptr};
use ucsim::*;

/// The latest publication's frames.
fn frames(session: *mut UcSession) -> (u64, Vec<UcFrame>) {
    let mut h = UcPublication::default();
    let probe = UcBuffers::empty();
    let rc = unsafe { uc_read(session, &UcCursor::default(), &probe, &mut h) };
    assert!(matches!(rc, UC_TOO_SMALL | UC_OK), "{rc}");
    let mut frames = vec![UcFrame::default(); h.frame_count as usize];
    let mut entities = vec![UcEntityView::default(); h.entity_count as usize];
    let mut motions = vec![UcMotion::default(); h.motion_count as usize];
    let mut b = UcBuffers::empty();
    b.frames = frames.as_mut_ptr();
    b.frame_capacity = frames.len() as u32;
    b.entities = entities.as_mut_ptr();
    b.entity_capacity = entities.len() as u32;
    b.motions = motions.as_mut_ptr();
    b.motion_capacity = motions.len() as u32;
    let mut h = UcPublication::default();
    assert_eq!(unsafe { uc_read(session, &UcCursor::default(), &b, &mut h) }, UC_OK);
    (h.tick, frames)
}

#[test]
fn a_spinning_frame_publishes_its_orientation_at_each_tick() {
    let mut storage = MaybeUninit::<UcApi>::uninit();
    assert_eq!(unsafe { uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, storage.as_mut_ptr()) }, UC_OK);
    let api = unsafe { storage.assume_init() };
    assert_ne!(api.capabilities & UC_CAP_ENVIRONMENT, 0);
    assert_eq!(UC_CAP_ENVIRONMENT, 16_384);

    let config = UcConfig { pack_digest: toy::world_digest(), ..UcConfig::toy() };
    let mut session = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&config, &mut session) }, UC_OK);
    let world = uc_rules::World::<uc_rules::Reference>::new(toy::world_content(), uc_protocol::UniverseSeed([0; 32]))
        .unwrap();
    let (body, city) = (3, 4);
    let at = |frames: &[UcFrame], id: u32| frames.iter().find(|f| f.frame == id).unwrap().orientation;
    let (tick, f0) = frames(session);
    assert_eq!(tick, 0);
    assert_eq!(at(&f0, body), world.content_orientation(body, 0).unwrap().0, "a fresh session publishes q(0)");
    let mut seen = vec![at(&f0, body)];
    for t in 1..=3u64 {
        assert_eq!(unsafe { uc_step(session, 1) }, UC_OK);
        let (tick, f) = frames(session);
        assert_eq!(tick, t);
        assert_eq!(at(&f, body), world.content_orientation(body, t).unwrap().0, "tick {t} publishes q({t})");
        assert!(!seen.contains(&at(&f, body)), "the body turns between publications");
        seen.push(at(&f, body));
        // The city on the pole does not spin of its own: its stored words.
        assert_eq!(at(&f, city), [0, 0, 0, 1 << 30]);
    }
    assert_eq!(unsafe { uc_destroy(session) }, UC_OK);
    // A digest naming no built-in content is refused.
    let unknown = UcConfig { pack_digest: [9; 32], ..UcConfig::toy() };
    let mut session = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&unknown, &mut session) }, UC_INCOMPATIBLE);
}

/// One publication's comparable content: its tick and state hash, every frame (a spinning body's orientation among
/// them), every entity view and every exact motion.
#[derive(Debug, PartialEq)]
struct Published {
    tick: u64,
    state_hash: [u8; 32],
    frames: Vec<UcFrame>,
    entities: Vec<UcEntityView>,
    motions: Vec<UcMotion>,
}
fn publication(session: *mut UcSession) -> Published {
    let mut h = UcPublication::default();
    let probe = UcBuffers::empty();
    let rc = unsafe { uc_read(session, &UcCursor::default(), &probe, &mut h) };
    assert!(matches!(rc, UC_TOO_SMALL | UC_OK), "{rc}");
    let mut frames = vec![UcFrame::default(); h.frame_count as usize];
    let mut entities = vec![UcEntityView::default(); h.entity_count as usize];
    let mut motions = vec![UcMotion::default(); h.motion_count as usize];
    let mut receipts = vec![UcReceipt::default(); h.receipt_count as usize];
    let mut events = vec![UcEvent::default(); h.event_count as usize];
    let mut tombstones = vec![UcTombstone::default(); h.tombstone_count as usize];
    let mut actuations = vec![UcActuation::default(); h.actuation_count as usize];
    let mut quantums = vec![UcQuantum::default(); h.quantum_count as usize];
    let mut b = UcBuffers::empty();
    b.frames = frames.as_mut_ptr();
    b.frame_capacity = frames.len() as u32;
    b.entities = entities.as_mut_ptr();
    b.entity_capacity = entities.len() as u32;
    b.motions = motions.as_mut_ptr();
    b.motion_capacity = motions.len() as u32;
    b.receipts = receipts.as_mut_ptr();
    b.receipt_capacity = receipts.len() as u32;
    b.events = events.as_mut_ptr();
    b.event_capacity = events.len() as u32;
    b.tombstones = tombstones.as_mut_ptr();
    b.tombstone_capacity = tombstones.len() as u32;
    b.actuations = actuations.as_mut_ptr();
    b.actuation_capacity = actuations.len() as u32;
    b.quantums = quantums.as_mut_ptr();
    b.quantum_capacity = quantums.len() as u32;
    let mut h = UcPublication::default();
    assert_eq!(unsafe { uc_read(session, &UcCursor::default(), &b, &mut h) }, UC_OK);
    Published { tick: h.tick, state_hash: h.state_hash, frames, entities, motions }
}
fn checkpoint(session: *mut UcSession) -> Vec<u8> {
    let mut len = 0;
    assert_eq!(unsafe { uc_checkpoint(session, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
    let mut bytes = vec![0; len as usize];
    assert_eq!(unsafe { uc_checkpoint(session, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
    bytes
}

/// WP-F5 §8 "Which tick": host checkpoints at k − 1, k and k + 1 around a crossing committed at tick k, each restored
/// into a fresh session and stepped, give the uninterrupted run's publications (the published spin orientation q(t),
/// every frame, entity view and motion) and state hashes, tick for tick.
#[test]
fn host_checkpoints_around_a_crossing_replay_the_publications() {
    let config = UcConfig { pack_digest: toy::world_digest(), ..UcConfig::toy() };
    let open = || {
        let mut session = ptr::null_mut();
        assert_eq!(unsafe { uc_create(&config, &mut session) }, UC_OK);
        session
    };
    // A body entity in the star frame, 2.5 km outside the body's 2,000 km grid, falling in at 1 km per tick.
    let a = open();
    let mut create = UcCommand::new(UC_CREATE, 1);
    create.header.source_seq = 1;
    create.header.request_id = 1;
    create.header.target_tick = 1;
    create.payload =
        UcPayload { raw: create_words(UC_KIND_BODY, 2, 0, [12_850_457_093_000 + 2_002_500_000, 0, 0], [-60_000_000, 0, 0]) };
    let mut admission = [UcAdmission::default()];
    assert_eq!(unsafe { uc_submit(a, &create, 1, admission.as_mut_ptr()) }, UC_OK);
    let (mut published, mut saved) = (vec![publication(a)], vec![checkpoint(a)]);
    for _ in 0..8 {
        assert_eq!(unsafe { uc_step(a, 1) }, UC_OK);
        published.push(publication(a));
        saved.push(checkpoint(a));
    }
    let frame_of = |p: &Published| p.entities.iter().find(|e| e.entity == 1).map_or(0, |e| e.frame);
    let k = published.iter().position(|p| frame_of(p) == 3).expect("a crossing") as u64;
    assert_eq!((frame_of(&published[k as usize - 1]), k), (2, 3), "entered at tick 3");
    assert!(k + 1 < 8);
    for b in [k - 1, k, k + 1] {
        let r = open();
        let bytes = &saved[b as usize];
        assert_eq!(unsafe { uc_restore(r, bytes.as_ptr(), bytes.len() as u32) }, UC_OK);
        for t in b + 1..=8 {
            assert_eq!(unsafe { uc_step(r, 1) }, UC_OK);
            let p = publication(r);
            assert_eq!(p, published[t as usize], "restored at {b}, tick {t}");
        }
        assert_eq!(unsafe { uc_destroy(r) }, UC_OK);
    }
    // The body's published orientation turns every tick of the run.
    let body = |p: &Published| p.frames.iter().find(|f| f.frame == 3).unwrap().orientation;
    assert!(published.windows(2).all(|w| body(&w[0]) != body(&w[1])));
    assert_eq!(unsafe { uc_destroy(a) }, UC_OK);
}
