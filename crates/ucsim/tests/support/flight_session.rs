//! A flight driver through the session's C ABI (WP-F4 §5: measurements read the publications). Test support, shared by
//! `ucsim`'s flight tests and `scviewer-core`'s real-ship data match: one offline session holding one piloted ship,
//! stepped one tick per demand, each tick's `UcEntityView` and `UcMotion` read through `uc_read` (v3.2).
#![allow(dead_code)]
use std::ptr;
use ucsim::*;

pub struct Driver {
    session: *mut UcSession,
    seq: u64,
    tick: u64,
}

const SHIP: u64 = 1;

impl Driver {
    /// A session over `pack` (an encoded bundle; the toy content when `None`) with ship 1 (vehicle ordinal 0) created
    /// at rest with `orientation`, and piloted by actor 7 at epoch 1.
    pub fn new(pack: Option<&[u8]>, orientation: [i32; 4]) -> Self {
        let mut session = ptr::null_mut();
        unsafe {
            match pack {
                None => assert_eq!(uc_create(&UcConfig::toy(), &mut session), UC_OK),
                Some(bytes) => {
                    let config = UcConfig {
                        pack_digest: *blake3::hash(&bytes[..bytes.len() - 32]).as_bytes(),
                        ..UcConfig::toy()
                    };
                    assert_eq!(uc_create_with_pack(&config, bytes.as_ptr(), bytes.len() as u32, &mut session), UC_OK);
                }
            }
        }
        let mut d = Self {
            session,
            seq: 0,
            tick: 0,
        };
        let mut create = d.command(UC_CREATE);
        create.payload.create = UcCreate {
            kind: UC_KIND_SHIP,
            orientation,
            ..Default::default()
        };
        create.header.generation = 0;
        d.submit(&[create]);
        d.step();
        let mut pilot = d.command(UC_PILOT);
        pilot.payload.pilot = UcPilot {
            actor: 7,
            flight_epoch: 1,
        };
        d.submit(&[pilot]);
        d.step();
        d
    }
    fn command(&mut self, kind: u32) -> UcCommand {
        self.seq += 1;
        let mut c = UcCommand::new(kind, SHIP);
        c.header.source_seq = self.seq;
        c.header.request_id = self.seq;
        c.header.target_tick = self.tick + 1;
        c.header.generation = 1;
        c
    }
    fn submit(&self, commands: &[UcCommand]) {
        let mut a = vec![UcAdmission::default(); commands.len()];
        assert_eq!(
            unsafe { uc_submit(self.session, commands.as_ptr(), commands.len() as u32, a.as_mut_ptr()) },
            UC_OK
        );
        assert!(a.iter().all(|a| a.code == UC_ACCEPTED), "{a:?}");
    }
    fn step(&mut self) {
        assert_eq!(unsafe { uc_step(self.session, 1) }, UC_OK);
        self.tick += 1;
    }
    /// One tick under `demand` (held one tick), then the ship's published view and exact motion.
    pub fn tick(&mut self, linear: [i64; 3], angular: [i32; 3], mode: u32) -> (UcEntityView, UcMotion) {
        let mut c = self.command(UC_DEMAND);
        c.payload.demand = UcDemand {
            pilot: 7,
            flight_epoch: 1,
            linear,
            angular,
            mode,
            hold_ticks: 1,
            ..Default::default()
        };
        self.submit(&[c]);
        self.step();
        self.read()
    }
    pub fn read(&self) -> (UcEntityView, UcMotion) {
        let mut frames = [UcFrame::default(); 4];
        let mut entities = [UcEntityView::default(); 2];
        let mut receipts = [UcReceipt::default(); 8];
        let mut events = [UcEvent::default(); 8];
        let mut tombstones = [UcTombstone::default(); 2];
        let mut motions = [UcMotion::default(); 2];
        let mut actuations = [UcActuation::default(); 2];
        let mut quantums = [UcQuantum::default(); 2];
        let mut b = UcBuffers::empty();
        b.frames = frames.as_mut_ptr();
        b.frame_capacity = 4;
        b.entities = entities.as_mut_ptr();
        b.entity_capacity = 2;
        b.receipts = receipts.as_mut_ptr();
        b.receipt_capacity = 8;
        b.events = events.as_mut_ptr();
        b.event_capacity = 8;
        b.tombstones = tombstones.as_mut_ptr();
        b.tombstone_capacity = 2;
        b.motions = motions.as_mut_ptr();
        b.motion_capacity = 2;
        b.actuations = actuations.as_mut_ptr();
        b.actuation_capacity = 2;
        b.quantums = quantums.as_mut_ptr();
        b.quantum_capacity = 2;
        let mut h = UcPublication::default();
        assert_eq!(unsafe { uc_read(self.session, &UcCursor::default(), &b, &mut h) }, UC_OK);
        assert_eq!((h.entity_count, h.motion_count, h.tick), (1, 1, self.tick));
        assert!(receipts[..h.receipt_count as usize].iter().all(|r| r.code == UC_APPLIED), "{receipts:?}");
        (entities[0], motions[0])
    }
}
impl Drop for Driver {
    fn drop(&mut self) {
        unsafe { uc_destroy(self.session) };
    }
}

/// The exact position from the publication: `pos_mm × 3,600,000 + s_um3600`.
pub fn exact(view: &UcEntityView, motion: &UcMotion) -> [i128; 3] {
    std::array::from_fn(|i| i128::from(view.pos_mm[i]) * 3_600_000 + i128::from(motion.s_um3600[i]))
}
