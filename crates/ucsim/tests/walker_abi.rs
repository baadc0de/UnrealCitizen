//! WP-F8 §10 PR 2 through the C ABI: a `UC_CREATE` of a walker with F4's `[0, 0, 1, 2³⁰]` on the walk bundle publishes
//! `facing` 0 and the identity orientation in `UcWalker` and `UcEntityView`, also after a checkpoint and `uc_restore`
//! (finding r8-11); and the door and lift lane's receipts and their recovery (§7.3, finding r6-13).
use std::ptr;
use ucsim::*;

unsafe fn read(s: *mut UcSession) -> (Vec<UcEntityView>, Vec<UcWalker>) {
    let (e, w, _) = unsafe { read_all(s) };
    (e, w)
}

unsafe fn read_all(s: *mut UcSession) -> (Vec<UcEntityView>, Vec<UcWalker>, Vec<UcAperture>) {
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
    (entities, walkers, apertures)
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

/// A ship command on its lane (`UC_DOOR_ORDER`, `UC_LIFT_CALL`, `UC_DESTROY`): the header names the incarnation only.
fn ship_cmd(kind: u32, ship: u64, generation: u64, seq: u64, tick: u64, raw: [u64; 12]) -> UcCommand {
    let mut c = UcCommand::new(kind, ship);
    (c.header.generation, c.header.source_seq, c.header.request_id, c.header.target_tick) = (generation, seq, seq, tick);
    c.payload.raw = raw;
    c
}
fn door(actor: u64, aperture: u32, action: u32) -> [u64; 12] {
    let mut w = [0; 12];
    w[0] = actor;
    w[1] = u64::from(aperture) | (u64::from(action) << 32);
    w
}
fn lift(actor: u64, stop: u32) -> [u64; 12] {
    let mut w = [0; 12];
    w[0] = actor;
    w[1] = u64::from(stop) << 32;
    w
}
unsafe fn lane(s: *mut UcSession, ship: u64) -> UcReceipt {
    let mut r = UcReceipt::default();
    assert_eq!(unsafe { uc_lane_receipt(s, ship, &mut r) }, UC_OK);
    r
}

/// §7.3's lanes and recovery (finding r6-13), through the ABI on the walk bundle (unbound): an actor ordering a door and
/// calling a lift of a ship of another id — both receipts on the ship's lane; a lost receipt (never read) recovered exactly
/// by `uc_lane_receipt` while the order is the lane's latest; across a checkpoint and `uc_restore`; and **two histories with
/// the same final publication and different original receipts** — in one tick, an open `X` naming the current incarnation
/// (`APPLIED`) against the same `X` naming the destroyed one (`STALE`), each followed by an open `Y`: the lane receipt is
/// `Y`'s in both and the publications are equal, so reconciliation by current state reaches the same wanted state.
#[test]
fn door_and_lift_lanes_and_their_recovery() {
    unsafe {
        let config = UcConfig { pack_digest: toy::walk_digest(), ..UcConfig::toy() };
        let history = |stale: bool| -> (*mut UcSession, UcReceipt, Vec<UcAperture>) {
            let mut s = ptr::null_mut();
            assert_eq!(uc_create(&config, &mut s), UC_OK);
            let mut c = UcCommand::new(UC_CREATE, 40);
            (c.header.source_seq, c.header.request_id, c.header.target_tick) = (1, 1, 1);
            c.payload.raw = create_words(UC_KIND_SHIP, 1, 0, [0, -30_000, 0], [0; 3]);
            let mut a = UcAdmission::default();
            assert_eq!(uc_submit(s, &c, 1, &mut a), UC_OK);
            assert_eq!(uc_step(s, 2), UC_OK);
            // Destroyed and created again: generation 2.
            let mut a = [UcAdmission::default(); 1];
            let mut d = ship_cmd(UC_DESTROY, 40, 1, 2, 3, [0; 12]);
            (d.header.frame, d.header.frame_epoch) = (1, 1);
            assert_eq!(uc_submit(s, &d, 1, a.as_mut_ptr()), UC_OK);
            let mut c = UcCommand::new(UC_CREATE, 40);
            (c.header.source_seq, c.header.request_id, c.header.target_tick) = (3, 3, 4);
            c.payload.raw = create_words(UC_KIND_SHIP, 1, 0, [0, -30_000, 0], [0; 3]);
            assert_eq!(uc_submit(s, &c, 1, a.as_mut_ptr()), UC_OK);
            assert_eq!(uc_step(s, 3), UC_OK);
            assert_eq!(lane(s, 40).generation, 2, "destroyed and created again");
            // X then Y in one tick, ordered by actor 7 (another id than the ship's: the lane is the ship's).
            let x = ship_cmd(UC_DOOR_ORDER, 40, if stale { 1 } else { 2 }, 4, 7, door(7, 1, UC_DOOR_OPEN));
            let y = ship_cmd(UC_DOOR_ORDER, 40, 2, 5, 7, door(7, 1, UC_DOOR_OPEN));
            let mut a = [UcAdmission::default(); 2];
            assert_eq!(uc_submit(s, [x, y].as_ptr(), 2, a.as_mut_ptr()), UC_OK);
            assert_eq!((a[0].code, a[1].code), (UC_ACCEPTED, UC_ACCEPTED));
            assert_eq!(uc_step(s, 60), UC_OK);
            let r = lane(s, 40);
            let (_, _, apertures) = read_all(s);
            (s, r, apertures)
        };
        let (a, ra, pa) = history(false);
        let (b, rb, pb) = history(true);
        assert_eq!((ra.lane, ra.request_id, ra.code), (40, 5, UC_APPLIED), "the lane receipt is Y's");
        assert_eq!((rb.lane, rb.request_id, rb.code), (40, 5, UC_APPLIED));
        assert_eq!(pa, pb, "the same final publication");
        assert!(pa.iter().any(|v| v.ship == 40 && v.aperture == 1 && v.target_open == 1), "the wanted state holds: {pa:?}");
        // A lift call on the same lane, its receipt never read: recovered exactly while it is the lane's latest, also
        // after a checkpoint and a restore.
        let mut adm = [UcAdmission::default(); 1];
        assert_eq!(uc_submit(a, &ship_cmd(UC_LIFT_CALL, 40, 2, 6, 70, lift(7, 0)), 1, adm.as_mut_ptr()), UC_OK);
        assert_eq!(uc_step(a, 400), UC_OK);
        let r = lane(a, 40);
        assert_eq!((r.request_id, r.code, r.generation), (6, UC_APPLIED, 2));
        let mut len = 0;
        assert_eq!(uc_checkpoint(a, ptr::null_mut(), 0, &mut len), UC_TOO_SMALL);
        let mut bytes = vec![0u8; len as usize];
        assert_eq!(uc_checkpoint(a, bytes.as_mut_ptr(), len, &mut len), UC_OK);
        let mut t = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut t), UC_OK);
        assert_eq!(uc_restore(t, bytes.as_ptr(), len), UC_OK);
        assert_eq!(lane(t, 40), r, "the lane receipt survives the restore");
        for s in [a, b, t] {
            assert_eq!(uc_destroy(s), UC_OK);
        }
    }
}

/// Review r1 of PR #107, finding 3, through `uc_restore`: a checkpoint whose walker row carries `i64::MIN` (and
/// `i64::MAX`) on a velocity axis is `UC_INVALID`, never a panic, and the session keeps its state.
#[test]
fn uc_restore_refuses_extreme_walker_velocities() {
    unsafe {
        let config = UcConfig { pack_digest: toy::walk_digest(), ..UcConfig::toy() };
        let mut s = ptr::null_mut();
        assert_eq!(uc_create(&config, &mut s), UC_OK);
        let mut c = UcCommand::new(UC_CREATE, 7);
        (c.header.source_seq, c.header.request_id, c.header.target_tick) = (1, 1, 1);
        c.payload.raw = create_words(UC_KIND_WALKER, 1, 0, [0, 0, 10], [0; 3]);
        let mut a = UcAdmission::default();
        assert_eq!(uc_submit(s, &c, 1, &mut a), UC_OK);
        assert_eq!(uc_step(s, 3), UC_OK);
        let mut len = 0;
        assert_eq!(uc_checkpoint(s, ptr::null_mut(), 0, &mut len), UC_TOO_SMALL);
        let mut bytes = vec![0u8; len as usize];
        assert_eq!(uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len), UC_OK);
        // The registry after the 136-byte prefix (magic, versions, digests, seed, tick, watermark, its length).
        let at = 136;
        let n = u64::from_le_bytes(bytes[at - 8..at].try_into().unwrap()) as usize;
        for extreme in [i64::MIN, i64::MAX] {
            let mut d = uc_rules::encoding::decode(&bytes[at..at + n]).unwrap();
            d.entities.get_mut(&uc_protocol::PersistId(7)).unwrap().vel[0] = extreme;
            let registry = uc_rules::encoding::encode(&d.registry, d.entities.iter());
            assert_eq!(registry.len(), n, "the same layout");
            let mut forged = bytes.clone();
            forged[at..at + n].copy_from_slice(&registry);
            let r = uc_restore(s, forged.as_ptr(), forged.len() as u32);
            assert_eq!(r, UC_INVALID, "velocity {extreme}: refused (not a panic result, not admitted)");
        }
        assert_eq!(uc_restore(s, bytes.as_ptr(), len), UC_OK, "the unforged checkpoint restores");
        assert_eq!(uc_destroy(s), UC_OK);
    }
}
