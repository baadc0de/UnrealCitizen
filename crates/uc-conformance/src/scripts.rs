//! The corpus cases, authored as scripts and resolved into explicit commands (WP-F1 §5). A script names entities by
//! id and frames by their ship; the resolver drives a toy session through the ABI and fills each command's fence
//! (generation, frame, membership epoch), frame and sequence numbers from the latest publication, as a client would.
//! WP-F4 adds pilot and demand commands, created orientations, and the flight cases: pilot authority, modes, a turn,
//! rotating-frame reframes and a short docking creep. Ships without a pilot brake to rest under the reference model,
//! so F1's cases keep their scripts while their moving ships' witnesses change.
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
        orientation: [i32; 4],
    },
    Destroy,
    Reframe(FrameRef),
    Thrust([i64; 3]),
    Claim(u64),
    Release(u64),
    /// UC_PILOT: actor (zero clears) and epoch.
    Pilot(u64, u64),
    /// UC_DEMAND.
    Demand(Demand),
    /// UC_QUANTUM (WP-F6): pilot, epoch, action, destination.
    Quantum(u64, u64, u32, u32),
    /// UC_WALK (WP-F8 §7.2).
    Walk(WalkInput),
    /// UC_DOOR_ORDER (WP-F8 §7.3): actor, aperture, action.
    DoorOrder(u64, u32, u32),
    /// UC_LIFT_CALL (WP-F8 §7.3): actor, lift, stop, action (0 call, 1 close), source.
    LiftCall(u64, u32, u32, u32, u32),
}

/// A walk command's payload fields (WP-F8 §7.2).
#[derive(Clone, Copy, Debug, Default)]
pub struct WalkInput {
    pub pose_epoch: u64,
    pub move_ppm: [i32; 2],
    pub facing: u32,
    pub gait: u32,
    pub jump_seq: u32,
    pub crouch: u32,
    pub hold_ticks: u32,
    pub action: u32,
    pub action_ref: u32,
    pub place_mm: [i64; 3],
}

/// A demand's payload fields.
#[derive(Clone, Copy, Debug)]
pub struct Demand {
    pub pilot: u64,
    pub epoch: u64,
    pub linear: [i64; 3],
    pub angular: [i32; 3],
    pub mode: u32,
    pub hold: u32,
}
fn demand(pilot: u64, epoch: u64, linear: [i64; 3], angular: [i32; 3], mode: u32, hold: u32) -> Action {
    Action::Demand(Demand {
        pilot,
        epoch,
        linear,
        angular,
        mode,
        hold,
    })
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

/// The built-in contents a case can name (`ucsim::toy::built_in`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Pack {
    Toy,
    /// WP-F5: a spinning body, its city and hangar.
    World,
    /// WP-F6: the quantum route fixture (`uc-pack/fixtures/route.json`) and its three ships.
    Route,
    /// WP-F8: the walk bundle (`ucsim::toy::walk_digest`): a hangar, a ship with a door and a lift, the Player.
    Walk,
}

pub struct Script {
    pub name: &'static str,
    pub ticks: u32,
    pub restore_after: Option<u32>,
    pub plan: Vec<Planned>,
    /// The built-in content the case runs on.
    pub pack: Pack,
}

impl Script {
    fn new(name: &'static str, ticks: u32, restore_after: Option<u32>) -> Self {
        Self {
            name,
            ticks,
            restore_after,
            plan: Vec::new(),
            pack: Pack::Toy,
        }
    }
    fn on_world(name: &'static str, ticks: u32, restore_after: Option<u32>) -> Self {
        Self { pack: Pack::World, ..Self::new(name, ticks, restore_after) }
    }
    fn on_route(name: &'static str, ticks: u32, restore_after: Option<u32>) -> Self {
        Self { pack: Pack::Route, ..Self::new(name, ticks, restore_after) }
    }
    fn on_walk(name: &'static str, ticks: u32, restore_after: Option<u32>) -> Self {
        Self { pack: Pack::Walk, ..Self::new(name, ticks, restore_after) }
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
    oriented(frame, pos, vel, [0; 4])
}
fn oriented(frame: FrameRef, pos: [i64; 3], vel: [i64; 3], orientation: [i32; 4]) -> Action {
    Action::Create {
        kind: UC_KIND_SHIP,
        frame,
        content: 0,
        pos,
        vel,
        orientation,
    }
}
/// The world toy's glider (content 1): the synthetic ship without thrusters (WP-F5 PR 2).
fn glider(frame: FrameRef, pos: [i64; 3], vel: [i64; 3]) -> Action {
    Action::Create {
        kind: UC_KIND_SHIP,
        frame,
        content: 1,
        pos,
        vel,
        orientation: [0; 4],
    }
}
fn body(frame: FrameRef, pos: [i64; 3], vel: [i64; 3]) -> Action {
    Action::Create {
        kind: UC_KIND_BODY,
        frame,
        content: 0,
        pos,
        vel,
        orientation: [0; 4],
    }
}
/// An orientation about a unit axis, as `UC_CREATE` carries it (scaled by 2³⁰, rounded once here).
fn turned(axis: [f64; 3], deg: f64) -> [i32; 4] {
    let h = deg.to_radians() / 2.0;
    let s = (1u64 << 30) as f64;
    [axis[0] * h.sin() * s, axis[1] * h.sin() * s, axis[2] * h.sin() * s, h.cos() * s].map(|v| v.round() as i32)
}
const FULL: i64 = 1_000_000;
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
    // A ship created and entered in the same tick: its frame (5, after the toy's content frame 1) is not published yet.
    s.at(5, 40, ship(ROOT, [0, 0, 1000], [0, 0, -60])); // frame 5
    s.at(5, 50, body(ROOT, [0, 0, 1000], STILL));
    s.at(5, 50, Action::Reframe(FrameRef::Id(5))).fence = FenceSpec::Explicit(1, 0, 1);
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

    // Pilot authority (WP-F4 §3): epoch fences, delayed copies, a vacant pilot keeps its epoch across a restore, a
    // handoff stops the old demand, a zero pilot is refused at admission, and a re-created ship has no pilot.
    let mut s = Script::new("pilot", 16, Some(6));
    s.at(1, 1, ship(ROOT, STILL, STILL));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(3, 1, Action::Pilot(7, 1)); // a delayed copy: stale
    s.at(3, 1, demand(7, 1, [FULL, 0, 0], [0; 3], UC_MODE_SCM, 3));
    s.at(4, 1, Action::Pilot(0, 2)); // cleared: the demand stops
    s.at(5, 1, Action::Pilot(7, 1)); // a delayed grant: stale, the ship stays vacant
    s.at(5, 1, demand(7, 1, [FULL, 0, 0], [0; 3], UC_MODE_SCM, 10)); // vacant: stale
    s.at(7, 1, Action::Pilot(0, 2)); // after the restore: still stale
    s.at(7, 1, Action::Pilot(8, 3));
    s.at(7, 1, demand(8, 3, [0, FULL, 0], [0; 3], UC_MODE_SCM, 600));
    s.at(8, 1, demand(0, 3, [0, FULL, 0], [0; 3], UC_MODE_SCM, 600)); // a zero pilot: refused at admission
    s.at(8, 1, demand(8, 2, [0, FULL, 0], [0; 3], UC_MODE_SCM, 600)); // an old epoch: stale
    s.at(10, 1, Action::Pilot(9, 4)); // a handoff: the held demand stops at this tick
    s.at(12, 1, Action::Destroy);
    s.at(13, 1, ship(ROOT, STILL, STILL));
    s.at(14, 1, Action::Pilot(9, 5)).fence = FenceSpec::Generation(1); // the old incarnation: stale
    s.at(14, 1, Action::Pilot(9, 1)); // a new incarnation starts at epoch zero
    out.push(s);

    // Modes: SCM, boost, maximum and precision demands, a diagonal under the cap, and expiry without refresh.
    let mut s = Script::new("modes", 40, Some(20));
    s.at(1, 1, ship(ROOT, STILL, STILL));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [FULL, FULL, FULL], [0; 3], UC_MODE_SCM, 8));
    s.at(10, 1, demand(7, 1, [-FULL, FULL, -FULL], [0; 3], UC_MODE_BOOST, 8));
    s.at(18, 1, demand(7, 1, [FULL, 0, 0], [0; 3], UC_MODE_MAXIMUM, 8));
    s.at(26, 1, demand(7, 1, [60_000, -7 * 60_000, i64::MAX], [0; 3], UC_MODE_PRECISION, 6));
    out.push(s);

    // A turn: an oriented ship yaws and rolls under demand, then brakes its rates to an exact zero after expiry.
    let mut s = Script::new("turn", 60, Some(25));
    s.at(1, 1, oriented(ROOT, [100, -200, 300], STILL, turned([0.0, 0.0, 1.0], 30.0)));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [500_000, 0, 0], [400_000, 0, -1_000_000], UC_MODE_SCM, 30));
    out.push(s);

    // Rotating frames: a body aboard a spinning ship leaves it with the ship's velocity, ω × r included, and boards
    // again; a body at an offset beyond the rotating-link bound cannot leave. WP-F5 §2.4 re-registers the bound as
    // max |Ωᵢ| · max |dᵢ| ≤ 2⁹²: at the ship's rate at tick 8 (2.4 × 10⁹ w-units, the substitute's 2.29 × 10⁹) the
    // threshold is about 600,000 km, so the third body sits 1,000,000 km out (F4 had 1,300 km under ‖d‖ ≤ 2⁵²).
    let mut s = Script::new("rotating", 30, Some(12));
    s.at(1, 1, ship(ROOT, [5_000, 0, 0], STILL)); // frame 1
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [0; 3], [0, 0, 1_000_000], UC_MODE_SCM, 600));
    s.at(2, 2, body(FrameRef::ShipOf(1), [1_000, 0, 0], STILL));
    s.at(2, 3, body(FrameRef::ShipOf(1), [1_000_000_000_000, 0, 0], STILL));
    s.at(8, 2, Action::Reframe(ROOT));
    s.at(8, 3, Action::Reframe(ROOT)); // denied: max |Ω| · max |d| above 2⁹² in a rotating link
    s.at(16, 2, Action::Reframe(FrameRef::ShipOf(1)));
    out.push(s);

    // Contact (WP-F4 §6): a ship in content frame 1 (the platform environment) descends onto the deck at speed and
    // rests on it, then slides along it; a second ship lands on the closed shutter's top edge.
    const PAD: FrameRef = FrameRef::Id(1);
    let mut s = Script::new("contact", 60, Some(30));
    s.at(1, 1, ship(PAD, [300, -600, 3_000], [0, 0, -20_000]));
    s.at(1, 2, ship(PAD, [0, 0, 1_500], [0, 0, -5_000]));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [0, 0, -FULL], [0; 3], UC_MODE_SCM, 40));
    s.at(42, 1, demand(7, 1, [300 * 60_000, 0, -60_000], [0; 3], UC_MODE_PRECISION, 18));
    out.push(s);

    // A turn beside the closed shutter (the plane x = 0): the box's corner would swing into it, so the turn stops.
    let mut s = Script::new("contact-turn", 40, Some(20));
    s.at(1, 1, ship(PAD, [-110, 0, 500], STILL));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [0; 3], [0, 0, FULL as i32], UC_MODE_SCM, 38));
    out.push(s);

    // An initial intersection: created straddling the closed shutter (the plane x = 0), it may move along and out
    // (+X, its centre's side), never in.
    let mut s = Script::new("contact-overlap", 40, Some(20));
    s.at(1, 1, ship(PAD, [50, 0, 500], STILL));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [-100 * 60_000, 0, 0], [0; 3], UC_MODE_PRECISION, 10));
    s.at(12, 1, demand(7, 1, [0, 0, 20 * 60_000], [0; 3], UC_MODE_PRECISION, 10));
    s.at(22, 1, demand(7, 1, [200 * 60_000, 0, 0], [0; 3], UC_MODE_PRECISION, 18));
    out.push(s);

    // A short docking creep: precision demands of 1, 7 and 30 mm/s on an oriented ship, reversing.
    let mut s = Script::new("creep", 120, Some(60));
    let q = turned([0.0, 0.0, 1.0], 30.0);
    s.at(1, 1, oriented(ROOT, STILL, STILL, q));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [60_000, 7 * 60_000, 30 * 60_000], [0; 3], UC_MODE_PRECISION, 50));
    s.at(52, 1, demand(7, 1, [-60_000, -7 * 60_000, -30 * 60_000], [0; 3], UC_MODE_PRECISION, 60));
    out.push(s);

    // WP-F5, on the world toy (`uc-pack/fixtures/body.json`): content frames system 1, star 2, the spinning body 3
    // (Hurston's values, its grid 2,000 km), a city 4 on its +Z pole (866 m up) and a hangar 5 (−9.81 m/s² along −Z).
    const STAR: FrameRef = FrameRef::Id(2);
    const BODY: FrameRef = FrameRef::Id(3);
    const CITY: FrameRef = FrameRef::Id(4);
    const HANGAR: FrameRef = FrameRef::Id(5);
    // The body's centre in the star frame, its grid radius and its pole's pivot height above the centre, mm.
    const C: i64 = 12_850_457_093_000;
    const R: i64 = 2_000_000_000;
    const PIVOT: i64 = 1_000_866_000;

    // Grid crossings of body entities (model-independent, WP-F5 §2.5): out through the 1 m band (a dwell at r + 0.5 and
    // r + 1 m, the exit at r + 1.5 m); in from the star frame, entering at exactly r; a chord through the sphere within
    // one tick (nothing committed); a fast pass in and out (from 3,000 km to 500 km in one tick, then out in one).
    // Code review r3 adds, in the body frame: a tangential pass (from 200 m before the tangent point at 100 m per tick,
    // inside the band; it leaves once y² > 2rh + h², at tick 23) and an oscillation of ±0.5 m about r (never beyond
    // r + h: no crossing, membership 1 throughout).
    let mut s = Script::on_world("crossing", 30, Some(10));
    s.at(1, 1, body(BODY, [R - 1_000, 0, 0], [30_000, 0, 0]));
    s.at(1, 2, body(STAR, [C + R + 2_000, 0, 0], [-60_000, 0, 0]));
    s.at(1, 3, body(STAR, [C - R - 1_000_000, 0, 0], [(2 * R + 2_000_000) * 60, 0, 0]));
    s.at(1, 4, body(STAR, [C + 3_000_000_000, 0, 0], [-2_500_000_000 * 60, 0, 0]));
    s.at(2, 4, Action::Thrust([5_000_000_000 * 60, 0, 0]));
    s.at(1, 5, body(BODY, [R, -200_000, 0], [0, 6_000_000, 0]));
    s.at(1, 6, body(BODY, [R - 500, 0, 0], [60_000, 0, 0]));
    for t in 2..=30 {
        s.at(t, 6, Action::Thrust([if t % 2 == 0 { -120_000 } else { 120_000 }, 0, 0]));
    }
    out.push(s);

    // Hover under a body's gravity (WP-F5 §3.3): above the pole's pivot in the body frame, in the city frame, and turned
    // 90° about X (gravity on the body's Y axis).
    let mut s = Script::on_world("hover-body", 30, Some(15));
    s.at(1, 1, ship(BODY, [0, 0, PIVOT], STILL));
    s.at(1, 2, ship(CITY, [0, 0, 10_000], STILL));
    s.at(1, 3, oriented(BODY, [0, 0, PIVOT + 50_000], STILL, turned([1.0, 0.0, 0.0], 90.0)));
    out.push(s);

    // Hover under a hangar's grid gravity, level and yawed 45°.
    let mut s = Script::on_world("hover-grid", 30, Some(15));
    s.at(1, 1, ship(HANGAR, [0, 0, 10_000], STILL));
    s.at(1, 2, oriented(HANGAR, [20_000, 0, 10_000], STILL, turned([0.0, 0.0, 1.0], 45.0)));
    out.push(s);

    // The spinning frame (WP-F5 §2.1, §2.4): body entities at rest on the equator and in the city keep their local pose;
    // one in the star frame inside the sphere enters at tick 1; a command reframe to the star at tick 5 reads q(4), and
    // stage 6 brings it back at q(5); at tick 8 it returns to the city. Code review r5: a ship 10 m above the city flies
    // along its +Y at full maximum-mode demand from tick 2 and takes the same reframes, so its flight model steps before,
    // across and after them (flight-dependent: the two models' goldens differ).
    let mut s = Script::on_world("body-spin", 30, Some(15));
    s.at(1, 1, body(BODY, [PIVOT, 0, 0], STILL));
    s.at(1, 2, body(CITY, [5_000, 0, 0], STILL));
    s.at(1, 3, body(STAR, [C + PIVOT, 0, 0], STILL));
    s.at(5, 2, Action::Reframe(STAR));
    s.at(8, 2, Action::Reframe(CITY));
    s.at(1, 4, ship(CITY, [0, 0, 10_000], STILL));
    s.at(2, 4, Action::Pilot(9, 1));
    s.at(2, 4, demand(9, 1, [0, FULL, 0], [0; 3], UC_MODE_MAXIMUM, 600));
    s.at(5, 4, Action::Reframe(STAR));
    s.at(8, 4, Action::Reframe(CITY));
    out.push(s);

    // A flown exit and entry at the grid's edge (flight-dependent): a ship 5 m inside the sphere flies out at full
    // maximum-mode demand; a ship 10 m outside, in the star frame, flies in.
    let mut s = Script::on_world("grid-crossing", 70, Some(35));
    s.at(1, 1, ship(BODY, [R - 5_000, 0, 0], STILL));
    s.at(1, 2, ship(STAR, [C + R + 10_000, 0, 0], STILL));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [FULL, 0, 0], [0; 3], UC_MODE_MAXIMUM, 600));
    s.at(2, 2, Action::Pilot(8, 1));
    s.at(2, 2, demand(8, 1, [-FULL, 0, 0], [0; 3], UC_MODE_MAXIMUM, 600));
    out.push(s);

    // WP-F5 PR 2 (§8 "Corpus"), flight-dependent, in the world toy's Hurston-like air (0.9 atm, 323.15 K, 80 km): on the
    // body's +Z pole, where body +Z is level, the glider falling from rest 1 km above the datum; the glider started at
    // its terminal speed 100 m up (34.766 m/s, §5.3); and the toy ship cruising along +X at its SCM target 1 km up
    // (piloted from tick 2), its controller compensating the drag and the lift. Under the substitute the density
    // damps them instead (§5.5).
    const DATUM: i64 = 1_000_000_000;
    let mut s = Script::on_world("free-fall", 120, Some(60));
    s.at(1, 1, glider(BODY, [0, 0, DATUM + 1_000_000], STILL));
    out.push(s);
    let mut s = Script::on_world("terminal", 60, Some(30));
    s.at(1, 1, glider(BODY, [0, 0, DATUM + 100_000], [0, 0, -34_766]));
    out.push(s);
    let mut s = Script::on_world("aero-cruise", 120, Some(60));
    s.at(1, 1, ship(BODY, [0, 0, DATUM + 1_000_000], [203_000, 0, 0]));
    s.at(2, 1, Action::Pilot(7, 1));
    s.at(2, 1, demand(7, 1, [FULL, 0, 0], [0; 3], UC_MODE_SCM, 600));
    out.push(s);

    // WP-F6 PR 2: the quantum cases, on the route bundle.
    out.extend(quantum_cases::scripts());

    // WP-F8 PR 2: the walker cases, on the walk bundle.
    out.extend(walk_cases::scripts());

    out
}

#[path = "quantum_cases.rs"]
mod quantum_cases;

#[path = "walk_cases.rs"]
mod walk_cases;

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
        let mut motions = vec![UcMotion::default(); h.motion_count as usize];
        let mut actuations = vec![UcActuation::default(); h.actuation_count as usize];
        let mut quantums = vec![UcQuantum::default(); h.quantum_count as usize];
        let mut walkers = vec![UcWalker::default(); h.walker_count as usize];
        let mut lifts = vec![UcLiftState::default(); h.lift_count as usize];
        let mut apertures = vec![UcAperture::default(); h.aperture_count as usize];
        let mut b = UcBuffers::empty();
        b.motions = motions.as_mut_ptr();
        b.motion_capacity = motions.len() as u32;
        b.actuations = actuations.as_mut_ptr();
        b.actuation_capacity = actuations.len() as u32;
        b.quantums = quantums.as_mut_ptr();
        b.quantum_capacity = quantums.len() as u32;
        b.walkers = walkers.as_mut_ptr();
        b.walker_capacity = walkers.len() as u32;
        b.lifts = lifts.as_mut_ptr();
        b.lift_capacity = lifts.len() as u32;
        b.apertures = apertures.as_mut_ptr();
        b.aperture_capacity = apertures.len() as u32;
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
    let pack = match script.pack {
        Pack::Toy => None,
        Pack::World => Some(toy::world_digest()),
        Pack::Route => Some(toy::route_digest()),
        Pack::Walk => Some(toy::walk_digest()),
    };
    let config = UcConfig { pack_digest: pack.unwrap_or_else(toy::digest), ..UcConfig::toy() };
    assert_eq!(unsafe { uc_create(&config, &mut handle) }, UC_OK);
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
                    orientation,
                } => {
                    let mut w = create_words(kind, frame_of(frame), content, pos, vel);
                    let word = |a: i32, b: i32| u64::from(a as u32) | (u64::from(b as u32) << 32);
                    w[8] = word(orientation[0], orientation[1]);
                    w[9] = word(orientation[2], orientation[3]);
                    (UC_CREATE, w)
                }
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
                Action::Pilot(actor, epoch) => {
                    let mut w = [0; 12];
                    w[0] = actor;
                    w[1] = epoch;
                    (UC_PILOT, w)
                }
                Action::Demand(d) => {
                    let mut c = UcCommand::new(UC_DEMAND, 0);
                    c.payload.demand = UcDemand {
                        pilot: d.pilot,
                        flight_epoch: d.epoch,
                        linear: d.linear,
                        angular: d.angular,
                        mode: d.mode,
                        hold_ticks: d.hold,
                        ..Default::default()
                    };
                    (UC_DEMAND, c.payload.words())
                }
                Action::Quantum(pilot, epoch, action, destination) => {
                    let mut w = [0; 12];
                    w[0] = pilot;
                    w[1] = epoch;
                    w[2] = u64::from(action) | (u64::from(destination) << 32);
                    (UC_QUANTUM, w)
                }
                Action::Walk(i) => {
                    let word = |a: u32, b: u32| u64::from(a) | (u64::from(b) << 32);
                    let mut w = [0; 12];
                    w[0] = i.pose_epoch;
                    w[1] = word(i.move_ppm[0] as u32, i.move_ppm[1] as u32);
                    w[2] = word(i.facing, i.gait);
                    w[3] = word(i.jump_seq, i.crouch);
                    w[4] = word(i.hold_ticks, i.action);
                    w[5] = u64::from(i.action_ref);
                    for k in 0..3 {
                        w[6 + k] = i.place_mm[k] as u64;
                    }
                    (UC_WALK, w)
                }
                Action::DoorOrder(actor, aperture, action) => {
                    let mut w = [0; 12];
                    w[0] = actor;
                    w[1] = u64::from(aperture) | (u64::from(action) << 32);
                    (UC_DOOR_ORDER, w)
                }
                Action::LiftCall(actor, lift, stop, action, source) => {
                    let mut w = [0; 12];
                    w[0] = actor;
                    w[1] = u64::from(lift) | (u64::from(stop) << 32);
                    w[2] = u64::from(action) | (u64::from(source) << 32);
                    (UC_LIFT_CALL, w)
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
            // Pilot, demand and quantum orders name the ship incarnation only: no frame or membership fence.
            let (frame, membership) =
                if matches!(kind, UC_PILOT | UC_DEMAND | UC_QUANTUM | UC_DOOR_ORDER | UC_LIFT_CALL) { (0, 0) } else { (frame, membership) };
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
        pack: pack.map(|d| blake3::Hash::from_bytes(d).to_hex().to_string()),
        commands,
    }
}
