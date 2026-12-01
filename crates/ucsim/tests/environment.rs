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
