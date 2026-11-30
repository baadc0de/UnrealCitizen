//! The corpus cases, authored as scripts and resolved into explicit commands (WP-F1 §5). A script names entities by
//! id and frames by their ship; the resolver drives a toy session through the ABI and fills each command's fence
//! (generation, frame, membership epoch), frame and sequence numbers from the latest publication, as a client would.
use crate::{Case, Command};
use std::{collections::BTreeMap, ptr};
use ucsim::*;

/// A frame named by what it is.
#[derive(Clone, Copy, Debug)]
pub enum FrameRef {
    Root,
    /// The frame of a ship, by the ship's id.
    ShipOf(u64),
    /// A frame id given directly (one the resolver cannot see yet, such as a ship created in the same tick).
    Id(u32),
}

#[derive(Clone, Copy, Debug)]
pub enum Action {
    Create {
        kind: u32,
        frame: FrameRef,
        content: u32,
        pos: [i64; 3],
        vel: [i64; 3],
    },
    Destroy,
    Reframe(FrameRef),
    Thrust([i64; 3]),
    Claim(u64),
    Release(u64),
}

/// How the subject's fence is written.
#[derive(Clone, Copy, Debug)]
pub enum FenceSpec {
    /// As published before submission (generation, frame, membership epoch); zeros for a non-live subject.
    Current,
    /// As it will be after one earlier frame change in the same tick: the new frame, membership plus one.
    Next(FrameRef),
    /// Given explicitly: generation, frame, membership.
    Explicit(u64, u32, u64),
    /// The current fence with another generation.
    Generation(u64),
}

#[derive(Clone, Debug)]
pub struct Planned {
    pub admit_after: u64,
    pub target: u64,
    pub lane: u64,
    pub action: Action,
    pub fence: FenceSpec,
    /// A sequence and request number given explicitly (duplicates); otherwise the lane's next.
    pub seq: Option<u64>,
    /// A record version other than v3 (malformed input).
    pub version: Option<u32>,
    /// Payload words to set after building (a non-zero reserved byte).
    pub dirty: Option<(usize, u64)>,
}

pub struct Script {
    pub name: &'static str,
    pub ticks: u32,
    pub restore_after: Option<u32>,
    pub plan: Vec<Planned>,
}

impl Script {
    fn new(name: &'static str, ticks: u32, restore_after: Option<u32>) -> Self {
        Self {
            name,
            ticks,
            restore_after,
            plan: Vec::new(),
        }
    }
    /// A command submitted after `target - 1` is sealed.
    fn at(&mut self, target: u64, lane: u64, action: Action) -> &mut Planned {
        self.after(target - 1, target, lane, action)
    }
    fn after(&mut self, admit_after: u64, target: u64, lane: u64, action: Action) -> &mut Planned {
        self.plan.push(Planned {
            admit_after,
            target,
            lane,
            action,
            fence: FenceSpec::Current,
            seq: None,
            version: None,
            dirty: None,
        });
        self.plan.last_mut().unwrap()
    }
}

fn ship(frame: FrameRef, pos: [i64; 3], vel: [i64; 3]) -> Action {
    Action::Create {
        kind: UC_KIND_SHIP,
        frame,
        content: 0,
        pos,
        vel,
    }
}
fn body(frame: FrameRef, pos: [i64; 3], vel: [i64; 3]) -> Action {
    Action::Create {
        kind: UC_KIND_BODY,
        frame,
        content: 0,
        pos,
        vel,
    }
}
const ROOT: FrameRef = FrameRef::Root;
const STILL: [i64; 3] = [0; 3];

/// The scripted cases, in file order.
pub fn scripts() -> Vec<Script> {
    let mut out = Vec::new();

    // A body coasting at a fractional speed: 7 sixtieths of a millimetre per tick on X, −1 on Y.
    let mut s = Script::new("coast", 4, None);
    s.at(1, 1, body(ROOT, [0, 0, 0], [7, -1, 0]));
    out.push(s);

    // Three-axis increments; a valid thrust then a stale one in one tick (the first applies).
    let mut s = Script::new("thrust", 5, None);
    s.at(1, 1, body(ROOT, STILL, STILL));
    s.at(1, 2, body(ROOT, [100, 0, 0], STILL));
    s.at(2, 2, Action::Thrust([-7, 3, 120]));
    s.at(3, 1, Action::Thrust([15, 0, 0]));
    s.at(3, 1, Action::Thrust([31, -2, 0]));
    s.at(3, 1, Action::Thrust([1000, 0, 0])).fence = FenceSpec::Generation(9);
    out.push(s);

    // Boarding a moving ship at fractional offsets, riding, a nested ship, crossings in the tick the parent moves,
    // parent-then-child and double reframes in one tick, a cycle and the range limits.
    let mut s = Script::new("frames", 12, Some(6));
    s.at(1, 10, ship(ROOT, [1000, -2000, 0], [90, -45, 0])); // frame 1
    s.at(1, 20, body(ROOT, [1000, 500, 0], STILL));
    s.at(1, 30, ship(ROOT, [-5000, 0, 0], STILL)); // frame 2
    s.at(2, 20, Action::Reframe(FrameRef::ShipOf(10)));
    s.at(3, 11, ship(FrameRef::ShipOf(10), [200, 0, 0], [30, 0, 0])); // frame 3, nested in 10
    s.at(4, 20, Action::Reframe(FrameRef::ShipOf(11)));
    // A ship created and entered in the same tick: its frame (4) is not published yet.
    s.at(5, 40, ship(ROOT, [0, 0, 1000], [0, 0, -60])); // frame 4
    s.at(5, 50, body(ROOT, [0, 0, 1000], STILL));
    s.at(5, 50, Action::Reframe(FrameRef::Id(4))).fence = FenceSpec::Explicit(1, 0, 1);
    // A parent reframed, then its child, in one tick: 10 into 30's frame, then 20 (in 11, in 10) to the root.
    s.at(7, 10, Action::Reframe(FrameRef::ShipOf(30)));
    s.at(7, 20, Action::Reframe(ROOT));
    // Two reframes of one entity in one tick: 50 out of 40 and back in.
    s.at(8, 50, Action::Reframe(ROOT));
    s.at(8, 50, Action::Reframe(FrameRef::ShipOf(40))).fence = FenceSpec::Next(ROOT);
    // A cycle: 10 into its own child 11's frame.
    s.at(9, 10, Action::Reframe(FrameRef::ShipOf(11)));
    // Range: a body at the top of the range saturates; a reframe whose result would leave the range is denied.
    s.at(9, 60, body(ROOT, [i64::MAX - 1, 0, 0], [600, 0, 0]));
    s.at(10, 70, ship(ROOT, [i64::MIN + 10, 0, 0], STILL)); // frame 5
    s.at(11, 60, Action::Reframe(FrameRef::ShipOf(70)));
    out.push(s);

    // Command order within a tick, and commands admitted early across a destroy, a re-create and a reframe.
    let mut s = Script::new("ordering", 8, Some(4));
    s.at(1, 1, ship(ROOT, STILL, [60, 0, 0])); // frame 1
    s.at(1, 2, body(ROOT, STILL, STILL));
    s.at(1, 3, body(ROOT, STILL, STILL));
    // Thrust then reframe, and reframe then thrust (the thrust after a reframe carries the new fence).
    s.at(2, 2, Action::Thrust([5, 0, 0]));
    s.at(2, 2, Action::Reframe(FrameRef::ShipOf(1)));
    s.at(2, 3, Action::Reframe(FrameRef::ShipOf(1)));
    s.at(2, 3, Action::Thrust([5, 0, 0])).fence = FenceSpec::Next(FrameRef::ShipOf(1));
    // Admitted at tick 2 for tick 6: by then 3 has left the ship (stale frame), 2 has been destroyed and re-created.
    s.after(2, 6, 3, Action::Thrust([1, 1, 1]));
    s.after(2, 6, 2, Action::Thrust([1, 1, 1]));
    s.at(4, 3, Action::Reframe(ROOT));
    s.at(4, 2, Action::Destroy);
    s.at(5, 2, body(ROOT, STILL, STILL));
    // A requested-id create and a command on it in the same tick.
    s.at(7, 4, body(ROOT, [5, 5, 5], STILL));
    s.at(7, 4, Action::Thrust([0, 0, 60])).fence = FenceSpec::Explicit(1, 0, 1);
    out.push(s);

    // Admission refusals are witnesses: duplicate, late, malformed, a full queue; stale and unknown targets are
    // terminal receipts.
    let mut s = Script::new("admission", 4, None);
    s.at(1, 1, body(ROOT, STILL, STILL));
    s.at(2, 1, Action::Thrust([1, 0, 0]));
    s.at(2, 1, Action::Thrust([2, 0, 0])).seq = Some(2); // duplicate of the previous
    s.after(1, 1, 1, Action::Thrust([3, 0, 0])); // late: tick 1 is sealed
    s.at(2, 1, Action::Thrust([4, 0, 0])).version = Some(2);
    s.at(2, 1, Action::Thrust([5, 0, 0])).dirty = Some((11, 1));
    s.at(2, 9, Action::Thrust([6, 0, 0])); // never created: denied at execution
    s.at(2, 1, Action::Thrust([7, 0, 0])).fence = FenceSpec::Generation(2);
    for _ in 0..UC_QUEUE_CAPACITY + 1 {
        s.at(3, 0, body(ROOT, STILL, STILL)); // 128 accepted, the last refused (full)
    }
    out.push(s);

    // Identity: requested and minted ids on one space, re-creation after destruction, a collision, many entities.
    let mut s = Script::new("identity", 10, Some(5));
    s.at(1, 3, body(ROOT, STILL, STILL));
    for _ in 0..4 {
        s.at(1, 0, body(ROOT, STILL, STILL)); // minted 1, 2, 4, 5
    }
    s.at(2, 4, body(ROOT, STILL, STILL)); // collides with minted 4: denied
    s.at(2, 3, Action::Destroy);
    s.at(3, 3, body(ROOT, [1, 2, 3], STILL)); // generation 2
    s.at(3, u64::MAX - 7, ship(ROOT, STILL, STILL)); // a high requested id
    // Many entities: 32 ships, then a body aboard each (its ship's frame is published by then); a third of them
    // destroyed (a ship with its body aboard is denied) and some re-requested.
    for i in (0..64u64).step_by(2) {
        s.at(4, 1000 + i, ship(ROOT, [i as i64 * 10, 0, 0], [i as i64, 0, 0]));
        s.at(5, 1001 + i, body(FrameRef::ShipOf(1000 + i), [0, 1, 0], STILL));
    }
    for i in (1..64u64).step_by(3) {
        s.at(6, 1000 + i, Action::Destroy);
    }
    for i in (1..64u64).step_by(6) {
        s.at(7, 1000 + i, body(ROOT, STILL, [0, 0, 1]));
    }
    s.at(8, 0, body(ROOT, STILL, STILL)); // the mint cursor skips nothing it should not
    out.push(s);

    // The test seat: fenced by incarnation; a ship with a member cannot be destroyed.
    let mut s = Script::new("seat", 8, Some(3));
    s.at(1, 1, ship(ROOT, STILL, STILL));
    s.at(1, 2, body(ROOT, STILL, STILL));
    s.at(1, 3, body(ROOT, STILL, STILL));
    s.at(2, 2, Action::Claim(1));
    s.at(2, 3, Action::Claim(1));
    s.at(4, 2, Action::Destroy);
    s.at(4, 2, body(ROOT, STILL, STILL));
    // The old incarnation's release arrives late: stale.
    s.at(5, 2, Action::Release(1)).fence = FenceSpec::Explicit(1, 0, 1);
    s.at(5, 3, Action::Reframe(FrameRef::ShipOf(1)));
    s.at(6, 1, Action::Destroy);
    s.at(7, 3, Action::Reframe(ROOT));
    s.at(8, 1, Action::Destroy);
    out.push(s);

    out
}

/// The negative control: `thrust` with one increment changed.
pub fn perturbed() -> Case {
    let mut script = scripts().into_iter().find(|s| s.name == "thrust").unwrap();
    script.plan[2].action = Action::Thrust([-8, 3, 120]);
    resolve(&script)
}

pub fn resolve_all() -> Vec<Case> {
    scripts().iter().map(resolve).collect()
}

struct Session(*mut UcSession);
impl Drop for Session {
    fn drop(&mut self) {
        unsafe { uc_destroy(self.0) };
    }
}
impl Session {
    /// The latest publication's entities and frames.
    fn view(&self) -> (Vec<UcEntityView>, Vec<UcFrame>) {
        let mut h = UcPublication::default();
        let probe = UcBuffers::empty();
        let rc = unsafe { uc_read(self.0, &UcCursor::default(), &probe, &mut h) };
        assert!(matches!(rc, UC_TOO_SMALL | UC_OK), "{rc}");
        let mut entities = vec![UcEntityView::default(); h.entity_count as usize];
        let mut frames = vec![UcFrame::default(); h.frame_count as usize];
        let mut receipts = vec![UcReceipt::default(); h.receipt_count as usize];
        let mut events = vec![UcEvent::default(); h.event_count as usize];
        let mut tombstones = vec![UcTombstone::default(); h.tombstone_count as usize];
        let mut b = UcBuffers::empty();
        b.entities = entities.as_mut_ptr();
        b.entity_capacity = entities.len() as u32;
        b.frames = frames.as_mut_ptr();
        b.frame_capacity = frames.len() as u32;
        b.receipts = receipts.as_mut_ptr();
        b.receipt_capacity = receipts.len() as u32;
        b.events = events.as_mut_ptr();
        b.event_capacity = events.len() as u32;
        b.tombstones = tombstones.as_mut_ptr();
        b.tombstone_capacity = tombstones.len() as u32;
        let mut h = UcPublication::default();
        assert_eq!(unsafe { uc_read(self.0, &UcCursor::default(), &b, &mut h) }, UC_OK);
        (entities, frames)
    }
}

/// Drive a toy session through the script, filling each command from the latest publication.
pub fn resolve(script: &Script) -> Case {
    let mut handle = ptr::null_mut();
    assert_eq!(unsafe { uc_create(&UcConfig::toy(), &mut handle) }, UC_OK);
    let session = Session(handle);
    let mut seqs: BTreeMap<u64, u64> = BTreeMap::new();
    let mut commands = Vec::new();
    for sealed in 0..u64::from(script.ticks) {
        let (entities, frames) = session.view();
        let frame_of = |r: FrameRef| match r {
            FrameRef::Root => 0,
            FrameRef::Id(id) => id,
            FrameRef::ShipOf(ship) => frames
                .iter()
                .find(|f| f.kind == UC_FRAME_SHIP && f.owner == ship)
                .map_or(u32::MAX, |f| f.frame),
        };
        let live = |id: u64| entities.iter().find(|e| e.entity == id);
        let mut batch = Vec::new();
        for p in script.plan.iter().filter(|p| p.admit_after == sealed) {
            let (kind, payload) = match p.action {
                Action::Create {
                    kind,
                    frame,
                    content,
                    pos,
                    vel,
                } => (UC_CREATE, create_words(kind, frame_of(frame), content, pos, vel)),
                Action::Destroy => (UC_DESTROY, [0; 12]),
                Action::Reframe(frame) => {
                    let mut w = [0; 12];
                    w[0] = u64::from(frame_of(frame));
                    (UC_REFRAME, w)
                }
                Action::Thrust(dv) => {
                    let mut w = [0; 12];
                    for i in 0..3 {
                        w[i] = dv[i] as u64;
                    }
                    (UC_THRUST, w)
                }
                Action::Claim(ship) | Action::Release(ship) => {
                    let mut w = [0; 12];
                    w[0] = ship;
                    w[1] = live(ship).map_or(0, |e| e.generation);
                    let kind = if matches!(p.action, Action::Claim(_)) { UC_CLAIM } else { UC_RELEASE };
                    (kind, w)
                }
            };
            let current = live(p.lane).map_or((0, 0, 0), |e| (e.generation, e.frame, e.membership_epoch));
            let (generation, frame, membership) = if kind == UC_CREATE {
                (0, 0, 0)
            } else {
                match p.fence {
                    FenceSpec::Current => current,
                    FenceSpec::Next(f) => (current.0, frame_of(f), current.2 + 1),
                    FenceSpec::Explicit(g, f, m) => (g, f, m),
                    FenceSpec::Generation(g) => (g, current.1, current.2),
                }
            };
            let seq = match p.seq {
                Some(seq) => seq,
                None => {
                    let next = seqs.entry(p.lane).or_default();
                    *next += 1;
                    *next
                }
            };
            let mut c = UcCommand::new(kind, p.lane);
            c.header.generation = generation;
            c.header.frame = frame;
            c.header.frame_epoch = membership;
            c.header.source_seq = seq;
            c.header.request_id = seq;
            c.header.target_tick = p.target;
            if let Some(v) = p.version {
                c.header.version = v;
            }
            let mut payload = payload;
            if let Some((at, value)) = p.dirty {
                payload[at] = value;
            }
            c.payload = UcPayload { raw: payload };
            batch.push(c);
            commands.push(Command::from_abi(&UcCorpusCommand {
                admit_after: sealed,
                command: c,
            }));
        }
        for chunk in batch.chunks(UC_QUEUE_CAPACITY as usize) {
            let mut admissions = vec![UcAdmission::default(); chunk.len()];
            assert_eq!(
                unsafe { uc_submit(session.0, chunk.as_ptr(), chunk.len() as u32, admissions.as_mut_ptr()) },
                UC_OK
            );
        }
        assert_eq!(unsafe { uc_step(session.0, 1) }, UC_OK);
    }
    Case {
        name: script.name.to_owned(),
        ticks: script.ticks,
        restore_after: script.restore_after,
        commands,
    }
}
