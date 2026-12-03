//! WP-F8 §10 PR 2 through the C ABI (finding r8-11): a `UC_CREATE` of a walker with F4's `[0, 0, 1, 2³⁰]` on the walk
//! bundle publishes `facing` 0 and the identity orientation in `UcWalker` and `UcEntityView`, and the same after a
//! checkpoint and `uc_restore`.
use std::ptr;
use ucsim::*;

unsafe fn read(s: *mut UcSession) -> (Vec<UcEntityView>, Vec<UcWalker>) {
    let mut h = UcPublication::default();
    let rc = unsafe { uc_read(s, &UcCursor::default(), &UcBuffers::empty(), &mut h) };
    assert!(matches!(rc, UC_OK | UC_TOO_SMALL), "{rc}");
    let mut frames = vec![UcFrame::default(); h.frame_count as usize];
    let mut entities = vec![UcEntityView::default(); h.entity_count as usize];
    let mut receipts = vec![UcReceipt::default(); h.receipt_count as usize];
    let mut events = vec![UcEvent::default(); h.event_count as usize];
    let mut tombstones = vec![UcTombstone::default(); h.tombstone_count as usize];
    let mut motions = vec![UcMotion::default(); h.motion_count as usize];
    let mut actuations = vec![UcActuation::default(); h.actuation_count as usize];
    let mut quantums = vec![UcQuantum::default(); h.quantum_count as usize];
    let mut walkers = vec![UcWalker::default(); h.walker_count as usize];
    let mut lifts = vec![UcLiftState::default(); h.lift_count as usize];
    let mut apertures = vec![UcAperture::default(); h.aperture_count as usize];
    let mut b = UcBuffers::empty();
    (b.frames, b.frame_capacity) = (frames.as_mut_ptr(), frames.len() as u32);
    (b.entities, b.entity_capacity) = (entities.as_mut_ptr(), entities.len() as u32);
    (b.receipts, b.receipt_capacity) = (receipts.as_mut_ptr(), receipts.len() as u32);
    (b.events, b.event_capacity) = (events.as_mut_ptr(), events.len() as u32);
    (b.tombstones, b.tombstone_capacity) = (tombstones.as_mut_ptr(), tombstones.len() as u32);
    (b.motions, b.motion_capacity) = (motions.as_mut_ptr(), motions.len() as u32);
    (b.actuations, b.actuation_capacity) = (actuations.as_mut_ptr(), actuations.len() as u32);
    (b.quantums, b.quantum_capacity) = (quantums.as_mut_ptr(), quantums.len() as u32);
    (b.walkers, b.walker_capacity) = (walkers.as_mut_ptr(), walkers.len() as u32);
    (b.lifts, b.lift_capacity) = (lifts.as_mut_ptr(), lifts.len() as u32);
    (b.apertures, b.aperture_capacity) = (apertures.as_mut_ptr(), apertures.len() as u32);
    let mut h = UcPublication::default();
    assert_eq!(unsafe { uc_read(s, &UcCursor::default(), &b, &mut h) }, UC_OK);
    (entities, walkers)
}

#[test]
fn a_walker_created_with_the_identity_word_faces_zero_through_a_restore() {
    unsafe {
        let config = UcConfig { pack_digest: toy::walk_digest(), ..UcConfig::toy() };
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let mut c = UcCommand::new(UC_CREATE, 7);
        (c.header.source_seq, c.header.request_id, c.header.target_tick) = (1, 1, 1);
        c.payload.raw = create_words(UC_KIND_WALKER, 1, 0, [0, 0, 10], [0; 3]);
        let word = |a: i32, b: i32| u64::from(a as u32) | (u64::from(b as u32) << 32);
        c.payload.raw[8] = word(0, 0);
        c.payload.raw[9] = word(1, 1 << 30);
        let mut a = UcAdmission::default();
        assert_eq!(uc_submit(s, &c, 1, &mut a), UC_OK);
        assert_eq!(a.code, UC_ACCEPTED);
        assert_eq!(uc_step(s, 3), UC_OK);
        let check = |s: *mut UcSession, what: &str| {
            let (entities, walkers) = read(s);
            let e = entities.iter().find(|e| e.entity == 7).unwrap_or_else(|| panic!("{what}: the walker is live"));
            let w = walkers.iter().find(|w| w.entity == 7).unwrap_or_else(|| panic!("{what}: its UcWalker"));
            assert_eq!(w.facing, 0, "{what}: facing");
            assert_eq!(e.orientation, [0, 0, 0, 1 << 30], "{what}: the identity");
            assert_eq!((w.mode, w.stance, w.pose_epoch), (0, 0, 1), "{what}: Walking, Stand, epoch 1");
        };
        check(s, "live");
        let mut len = 0;
        assert_eq!(uc_checkpoint(s, ptr::null_mut(), 0, &mut len), UC_TOO_SMALL);
        let mut bytes = vec![0u8; len as usize];
        assert_eq!(uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len), UC_OK);
        let mut t = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut t), UC_OK);
        assert_eq!(uc_restore(t, bytes.as_ptr(), len), UC_OK);
        check(t, "restored");
        assert_eq!(uc_destroy(s), UC_OK);
        assert_eq!(uc_destroy(t), UC_OK);
    }
}
