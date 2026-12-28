//! WP-F8 PR 2's corpus cases (`docs/work-packages/WP-F8-capsule-motor.md` §10 PR 2 "ABI, checkpoint, corpus"), all on
//! the walk bundle (`ucsim::toy::walk_digest`), listed in `rebaseline::NEW_IN_F8`. Content frame 1 is the hangar (a
//! floor, a 0.2 m staircase at x = 20 m, a 30° ramp at x = 30 m, a 0.5 m box at x = −21…−20 m, a wall at x = −30 m);
//! the ship (content 0) is created by each case that needs it, its frame named by the ship. The walker is lane 7 (the
//! actor, content 0); the ship lane 40; door and lift orders by actor 7. Each case restores mid-run.
use super::*;

const HANGAR: FrameRef = FrameRef::Id(1);
const SHIP: u64 = 40;
const WALKER: u64 = 7;
/// Facings, µdeg: +X, +Y, −X.
const EAST: u32 = 0;
const NORTH: u32 = 90_000_000;
const WEST: u32 = 180_000_000;
/// Gaits: RunFast and Sprint (WP-F8 §4.2).
const RUN: u32 = 4;
const SPRINT: u32 = 5;
/// 10° about +X, as `UC_CREATE` carries an orientation (`[x, y, z, w]`, 2³⁰ units).
const ROLL_10: [i32; 4] = [93_582_766, 0, 0, 1_069_655_912];
/// `walk-jump-rising`: the call back up after the ride down has arrived, and the jump while the carriage rises.
const RISE_CALL: u64 = 610;
const RISE_JUMP: u64 = 980;

fn walker(frame: FrameRef, pos: [i64; 3]) -> Action {
    Action::Create { kind: UC_KIND_WALKER, frame, content: 0, pos, vel: STILL, orientation: [0; 4] }
}
fn input(move_ppm: [i32; 2], facing: u32, gait: u32) -> WalkInput {
    WalkInput { pose_epoch: 1, move_ppm, facing, gait, hold_ticks: 60, ..Default::default() }
}
fn go(facing: u32, gait: u32) -> Action {
    Action::Walk(input([FULL as i32, 0], facing, gait))
}
fn halt() -> Action {
    Action::Walk(input([0, 0], EAST, RUN))
}
fn jump(seq: u32, facing: u32) -> Action {
    Action::Walk(WalkInput { jump_seq: seq, ..input([0, 0], facing, RUN) })
}

impl Script {
    /// The walker's input from tick `from` for `ticks` ticks, re-sent every 30 ticks (the latch holds 60).
    fn hold(&mut self, from: u64, ticks: u64, action: Action) {
        let mut t = from;
        while t < from + ticks {
            self.at(t, WALKER, action);
            t += 30;
        }
    }
}

pub fn scripts() -> Vec<Script> {
    let mut out = Vec::new();

    // A walker created a few millimetres above the floor falls, lands, runs 2 s along +Y, stops.
    let mut s = Script::on_walk("walk-flat", 180, Some(90));
    s.at(1, WALKER, walker(HANGAR, [0, 10_000, 5]));
    s.hold(10, 120, go(NORTH, RUN));
    s.at(130, WALKER, halt());
    out.push(s);

    // Up the 0.2 m staircase onto its 1 m landing at RunFast, then back down.
    let mut s = Script::on_walk("walk-stairs", 240, Some(120));
    s.at(1, WALKER, walker(HANGAR, [19_000, 0, 0]));
    s.at(5, WALKER, go(EAST, RUN));
    s.at(45, WALKER, go(WEST, RUN));
    s.hold(75, 120, go(WEST, RUN));
    out.push(s);

    // Up the 30° ramp onto its landing, then down across it.
    let mut s = Script::on_walk("walk-slope", 200, Some(100));
    s.at(1, WALKER, walker(HANGAR, [28_500, 0, 0]));
    s.at(5, WALKER, go(EAST, RUN));
    s.at(45, WALKER, go(WEST, SPRINT));
    s.hold(75, 90, go(WEST, SPRINT));
    out.push(s);

    // Up the 45° ramp (§9.3's slope witness) onto its landing, then down across it (Astra r4 of PR #107, finding 11).
    let mut s = Script::on_walk("walk-slope-45", 200, Some(100));
    s.at(1, WALKER, walker(HANGAR, [28_500, 6_000, 0]));
    s.at(5, WALKER, go(EAST, RUN));
    s.at(45, WALKER, go(WEST, SPRINT));
    s.hold(75, 90, go(WEST, SPRINT));
    out.push(s);

    // A standing jump (the §4.3 witness), then a running jump onto the 0.5 m box.
    let mut s = Script::on_walk("walk-jump", 200, Some(45));
    s.at(1, WALKER, walker(HANGAR, [-17_000, 0, 0]));
    s.at(10, WALKER, jump(1, WEST));
    s.hold(80, 60, go(WEST, RUN));
    s.at(100, WALKER, Action::Walk(WalkInput { jump_seq: 2, ..input([FULL as i32, 0], WEST, RUN) }));
    out.push(s);

    // Into the wall at x = −30 m at Sprint, then sliding along it.
    let mut s = Script::on_walk("walk-wall", 160, Some(80));
    s.at(1, WALKER, walker(HANGAR, [-27_000, 3_000, 0]));
    s.hold(5, 60, go(WEST, SPRINT));
    s.hold(65, 90, Action::Walk(input([700_000, 700_000], WEST, RUN)));
    out.push(s);

    // `Place` (§4.10): the walker relocated across the hangar, its fence then stale in the same tick.
    let mut s = Script::on_walk("walk-place", 60, Some(30));
    s.at(1, WALKER, walker(HANGAR, [0, -5_000, 0]));
    s.at(10, WALKER, Action::Walk(WalkInput { action: UC_WALK_PLACE, action_ref: 1, place_mm: [5_000, -5_000, 100], ..input([0, 0], NORTH, RUN) }));
    s.at(10, WALKER, go(NORTH, RUN));
    s.hold(20, 30, go(NORTH, RUN));
    out.push(s);

    // The ship parked on the hangar floor away from the fixtures; a walker aboard walks off its grid (the frame switch
    // into the hangar), lands on the hangar floor, and walks back in.
    let mut s = Script::on_walk("walk-frame-switch", 240, Some(120));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 0], STILL));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [8_000, 6_000, 0]));
    s.hold(10, 90, go(EAST, RUN));
    s.hold(110, 120, go(WEST, RUN));
    out.push(s);

    // §9.3's frame switch both ways on a rolled ship (Astra r4 of PR #107, finding 11): the ship rolled 10° about +X, so
    // the walker's lane along y = 1.5 m is 260 mm above the hangar floor; it walks off the deck's edge (out of the grid,
    // a 260 mm drop onto the floor) and back up onto it (into the grid).
    let mut s = Script::on_walk("walk-frame-switch-rolled", 260, Some(130));
    s.at(1, SHIP, oriented(HANGAR, [0, -30_000, 0], STILL, ROLL_10));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [8_000, 1_500, 0]));
    s.hold(10, 90, go(EAST, RUN));
    s.hold(110, 90, go(WEST, RUN));
    s.at(200, WALKER, halt());
    out.push(s);

    // The ship's free door: opened by an order, walked through, closed behind the walker; a close while the walker
    // stands in the doorway is deferred.
    let mut s = Script::on_walk("walk-door", 240, Some(100));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 0], STILL));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [0, 3_000, 0]));
    s.at(5, SHIP, Action::DoorOrder(WALKER, 1, UC_DOOR_OPEN));
    s.hold(40, 40, go(NORTH, RUN));
    s.at(58, SHIP, Action::DoorOrder(WALKER, 1, UC_DOOR_CLOSE));
    s.at(80, WALKER, halt());
    s.at(150, SHIP, Action::DoorOrder(WALKER, 1, UC_DOOR_CLOSE));
    out.push(s);

    // The door's sensor: a walker walking into its box opens it, the window closes it after the walker leaves.
    let mut s = Script::on_walk("walk-sensor", 240, Some(120));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 0], STILL));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [-5_000, 4_500, 0]));
    s.hold(10, 50, go(EAST, RUN));
    s.hold(60, 60, go(EAST, SPRINT));
    s.at(125, WALKER, halt());
    out.push(s);

    // A rider on the carriage called down 6 m: the leg's plan, the arrival, the doors.
    let mut s = Script::on_walk("walk-lift", 730, Some(150));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 10_000], STILL));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [3_000, 0, 0]));
    s.at(10, SHIP, Action::LiftCall(WALKER, 0, 0, UC_LIFT_CALL_STOP, 0));
    out.push(s);

    // A jump from the moving carriage (the takeoff moves the carriage's step plus the impulse).
    let mut s = Script::on_walk("walk-jump-carriage", 200, Some(60));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 10_000], STILL));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [3_000, 0, 0]));
    s.at(10, SHIP, Action::LiftCall(WALKER, 0, 0, UC_LIFT_CALL_STOP, 0));
    s.at(50, WALKER, jump(1, EAST));
    out.push(s);

    // §9.3's jump from a rising carriage (Astra r4 of PR #107, finding 11): the rider rides down 6 m, calls the carriage
    // back up (it leaves after its open wait), and jumps while it rises.
    let mut s = Script::on_walk("walk-jump-rising", 1_200, Some(940));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 10_000], STILL));
    s.at(3, WALKER, walker(FrameRef::ShipOf(SHIP), [3_000, 0, 0]));
    s.at(10, SHIP, Action::LiftCall(WALKER, 0, 0, UC_LIFT_CALL_STOP, 0));
    s.at(RISE_CALL, SHIP, Action::LiftCall(WALKER, 0, 1, UC_LIFT_CALL_STOP, 0));
    s.at(RISE_JUMP, WALKER, jump(1, EAST));
    out.push(s);

    // The ground contact (F8-17): the ship 3 m above the hangar floor, the carriage called down 6 m — the box cast
    // meets the floor and shortens the leg.
    let mut s = Script::on_walk("walk-ground-contact", 300, Some(120));
    s.at(1, SHIP, ship(HANGAR, [0, -30_000, 3_000], STILL));
    s.at(10, SHIP, Action::LiftCall(WALKER, 0, 0, UC_LIFT_CALL_STOP, 0));
    out.push(s);

    out
}
