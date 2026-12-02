//! WP-F6 PR 2's corpus cases (`docs/work-packages/WP-F6-quantum-leg.md` §12 "Corpus"), all on the route bundle
//! (`ucsim::toy::route_digest`), listed in `rebaseline::NEW_IN_F6`. Only what the bundle's content and millimetre
//! placements can produce: the Golem (content 0), its zero-delay twin (1) and its 1,000 km-range twin (2). Content
//! frames: system 1, star 2, planet 3, L1 4, station 5, hangar 6, city 7, moon 8, remote 9; ship frames from 10.
//! Destinations: station 0, planet 1, moon 2, city 3, remote 4. Every order is by pilot 7 at epoch 1.
use super::*;

const STAR: FrameRef = FrameRef::Id(2);
const PLANET: FrameRef = FrameRef::Id(3);
const STATION: FrameRef = FrameRef::Id(5);
const HANGAR: FrameRef = FrameRef::Id(6);
const D_STATION: u32 = 0;
const D_PLANET: u32 = 1;
const D_MOON: u32 = 2;
const D_CITY: u32 = 3;
/// The planet's centre in the star frame, mm, and a kilometre.
const PLANET_X: i64 = 12_850_457_093_000;
const KM: i64 = 1_000_000;
const MINUS_X: [i32; 4] = [0, 0, 1 << 30, 0];
/// 90° about +Y: body +X along −Z.
const DOWN: [i32; 4] = [0, 759_250_125, 0, 759_250_125];
const ZERO_DELAY: u32 = 1;

fn craft(content: u32, frame: FrameRef, pos: [i64; 3], orientation: [i32; 4]) -> Action {
    Action::Create { kind: UC_KIND_SHIP, frame, content, pos, vel: STILL, orientation }
}
fn order(action: u32, destination: u32) -> Action {
    Action::Quantum(7, 1, action, destination)
}
impl Script {
    /// Create ship `id` at tick `t` and give it pilot (7, 1) in the same tick (its generation 1, explicitly).
    fn piloted(&mut self, t: u64, id: u64, content: u32, frame: FrameRef, pos: [i64; 3], q: [i32; 4]) {
        self.at(t, id, craft(content, frame, pos, q));
        self.at(t, id, Action::Pilot(7, 1)).fence = FenceSpec::Explicit(1, 0, 0);
    }
    /// A quantum order at tick `t` (on a ship created in this tick: generation 1, explicitly).
    fn order(&mut self, t: u64, id: u64, action: u32, destination: u32) -> &mut Planned {
        let p = self.at(t, id, order(action, destination));
        p.fence = FenceSpec::Explicit(1, 0, 0);
        p
    }
    /// Spool and Target `destination` at tick `t`.
    fn ready(&mut self, t: u64, id: u64, destination: u32) {
        self.order(t, id, UC_QT_SPOOL, 0);
        self.order(t, id, UC_QT_TARGET, destination);
    }
}

pub(super) fn scripts() -> Vec<Script> {
    let mut out = Vec::new();

    // The fixture's route (§12, F0's exit check at the corpus level): the Golem 1 km from Green Glade's pivot toward the
    // planet; Spool and Target at tick 1; spooled at 318 and calibrated at 390; Engage at 391 = k_min; one arrival
    // crossing into the planet's frame at 1,548. A restore inside the ramp.
    let mut s = Script::on_route("quantum-leg", 1_600, Some(600));
    s.piloted(1, 1, 0, STATION, [1_000_000, 0, 0], [0; 4]);
    s.ready(1, 1, D_PLANET);
    s.order(391, 1, UC_QT_ENGAGE, 0);
    out.push(s);

    // Stage 3q's order (§7.3): the Golem targeted at 1 and spooled from 73 ends its spool and its calibration at 390,
    // QT_SPOOLED then QT_CALIBRATED; the zero-delay twin's retarget at 320 loses calibration and takes its first new
    // step in the same tick.
    let mut s = Script::on_route("quantum-calibration", 400, Some(200));
    s.piloted(1, 1, 0, STATION, [1_000_000, 0, 0], [0; 4]);
    s.order(1, 1, UC_QT_TARGET, D_PLANET);
    s.order(73, 1, UC_QT_SPOOL, 0);
    s.piloted(1, 2, ZERO_DELAY, STATION, [1_100_000, 0, 0], [0; 4]);
    s.ready(1, 2, D_PLANET);
    s.order(320, 2, UC_QT_TARGET, D_PLANET);
    out.push(s);

    // Orders and their receipts (§4.2–§4.4): refusals 1, 2, 3, 5, 6, 15, 17, 19 on one ship, 4 after an index-0 drop-out,
    // the generic subject outcomes (an id never created: DENIED, result 0) and a stale pilot tuple (STALE).
    let mut s = Script::on_route("quantum-states", 330, Some(100));
    s.piloted(1, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    s.order(2, 1, UC_QT_ENGAGE, 0); // 1
    s.order(2, 1, UC_QT_ABORT, 0); // 15
    s.order(2, 1, UC_QT_UNSPOOL, 0); // 17
    s.order(3, 1, UC_QT_SPOOL, 0);
    s.order(3, 1, UC_QT_SPOOL, 0); // 17
    s.order(3, 1, UC_QT_ENGAGE, 0); // 1 (Spooling)
    s.order(3, 1, UC_QT_TARGET, 9); // 6
    s.order(321, 1, UC_QT_ENGAGE, 0); // 2: Spooled, no target
    s.order(321, 1, UC_QT_TARGET, D_PLANET);
    s.order(321, 1, UC_QT_ENGAGE, 0); // 3: progress 0
    s.at(5, 99, order(UC_QT_SPOOL, 0)); // never created: DENIED, result 0
    s.at(5, 1, Action::Quantum(8, 1, UC_QT_SPOOL, 0)).fence = FenceSpec::Explicit(1, 0, 0); // stale pilot
    // A second ship departs and aborts at index 0 in one batch, then finds Cooldown (4) and no leg (15).
    s.piloted(1, 2, ZERO_DELAY, STATION, [1_100_000, 0, 0], [0; 4]);
    s.ready(1, 2, D_PLANET);
    s.order(321, 2, UC_QT_ENGAGE, 0);
    s.order(321, 2, UC_QT_SPOOL, 0); // 5
    s.order(321, 2, UC_QT_ABORT, 0);
    s.order(321, 2, UC_QT_ABORT, 0); // 15: dropped out at once
    s.order(322, 2, UC_QT_SPOOL, 0); // 4
    // A third departs, aborts at index 1 (N_eff 2), and a second Abort in that batch finds the cut (19).
    s.piloted(1, 3, ZERO_DELAY, STATION, [1_200_000, 0, 0], [0; 4]);
    s.ready(1, 3, D_PLANET);
    s.order(321, 3, UC_QT_ENGAGE, 0);
    s.order(322, 3, UC_QT_ABORT, 0);
    s.order(322, 3, UC_QT_ABORT, 0); // 19
    out.push(s);

    // §4.4's one-batch table on ships ready at 321: Spool then Engage (1); Target then Engage (3); Engage then Thrust and
    // Reframe (DENIED; with the pre-departure fence STALE); Engage, Abort, Thrust, Reframe, Target (4), Abort (15);
    // Engage, Abort, Destroy, Create of the same id (a new incarnation, Idle, stepped).
    let mut s = Script::on_route("quantum-batch", 330, Some(321));
    for id in 1..=6u64 {
        s.piloted(1, id, ZERO_DELAY, STATION, [1_000_000 + id as i64 * 100_000, 0, 0], [0; 4]);
        if id != 1 {
            s.ready(1, id, D_PLANET);
        }
    }
    s.order(321, 1, UC_QT_SPOOL, 0);
    s.order(321, 1, UC_QT_ENGAGE, 0); // 1
    s.order(321, 2, UC_QT_TARGET, D_PLANET);
    s.order(321, 2, UC_QT_ENGAGE, 0); // 3
    s.order(321, 3, UC_QT_ENGAGE, 0);
    s.at(321, 3, Action::Thrust([1, 0, 0])); // the pre-departure fence: STALE
    s.at(321, 3, Action::Reframe(STATION));
    s.at(321, 3, Action::Thrust([1, 0, 0])).fence = FenceSpec::Next(STAR); // the current fence: DENIED
    s.at(321, 3, Action::Reframe(STATION)).fence = FenceSpec::Next(STAR);
    s.order(321, 4, UC_QT_ENGAGE, 0);
    s.order(321, 4, UC_QT_ABORT, 0);
    s.at(321, 4, Action::Thrust([1, 0, 0])).fence = FenceSpec::Next(STAR); // settled: DENIED
    s.at(321, 4, Action::Reframe(STATION)).fence = FenceSpec::Next(STAR);
    s.order(321, 4, UC_QT_TARGET, D_STATION); // 4
    s.order(321, 4, UC_QT_ABORT, 0); // 15
    s.order(321, 5, UC_QT_ENGAGE, 0);
    s.order(321, 5, UC_QT_ABORT, 0);
    s.at(321, 5, Action::Destroy).fence = FenceSpec::Next(STAR);
    s.at(321, 5, craft(ZERO_DELAY, STATION, [5_000_000, 0, 0], [0; 4]));
    s.order(321, 6, UC_QT_ENGAGE, 0);
    s.at(321, 6, Action::Destroy); // the pre-departure fence: STALE
    out.push(s);

    // Short legs (§12 "Short and long routes"): 30 km to the planet from 1,080 km, and a 40 m leg with h = 1 (N = 2), on
    // which an Abort at index 1 is refused (16).
    let mut s = Script::on_route("quantum-short", 340, Some(322));
    s.piloted(1, 1, ZERO_DELAY, PLANET, [-1_080 * KM, 0, 0], [0; 4]);
    s.ready(1, 1, D_PLANET);
    s.order(321, 1, UC_QT_ENGAGE, 0);
    s.piloted(1, 2, ZERO_DELAY, PLANET, [-1_050_040_000, 0, 0], [0; 4]);
    s.ready(1, 2, D_PLANET);
    s.order(321, 2, UC_QT_ENGAGE, 0);
    s.order(322, 2, UC_QT_ABORT, 0); // 16
    out.push(s);

    // A long cruise: 10 Gm to the planet from the star frame (h 758, c 2,083, N 3,599), uncut.
    let place = PLANET_X + 10_001_050 * KM;
    let mut s = Script::on_route("quantum-long", 3_930, Some(2_000));
    s.piloted(1, 1, ZERO_DELAY, STAR, [place, 0, 0], MINUS_X);
    s.ready(1, 1, D_PLANET);
    s.order(321, 1, UC_QT_ENGAGE, 0);
    out.push(s);

    // Aborts (§6.6): at index 0, at index 1 (N_eff 2: Cooldown on the command tick), mid-ramp (300), at h − 1 (578), and
    // both late-cruise cuts on 10 Gm legs (1,800 and 2,840); a restore at the first cruise cut's own tick.
    let mut s = Script::on_route("quantum-abort", 3_930, Some(2_121));
    for (id, at) in [(1u64, 321u64), (2, 322), (3, 621), (4, 899)] {
        s.piloted(1, id, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
        s.ready(1, id, D_PLANET);
        s.order(321, id, UC_QT_ENGAGE, 0);
        s.order(at, id, UC_QT_ABORT, 0);
    }
    for (id, at) in [(5u64, 321 + 1_800u64), (6, 321 + 2_840)] {
        s.piloted(1, id, ZERO_DELAY, STAR, [place, 0, id as i64 * 1_000], MINUS_X);
        s.ready(1, id, D_PLANET);
        s.order(321, id, UC_QT_ENGAGE, 0);
        s.order(at, id, UC_QT_ABORT, 0);
    }
    out.push(s);

    // The refusals an order on these placements can produce (§4.4): 1–13, 15–19 and 21 (14 and 20 need forged or
    // extreme states: rules tests).
    let mut s = Script::on_route("quantum-refusals", 700, Some(400));
    // 1, 2, 3, 5, 6, 15, 17, 19 (as quantum-states), on ship 1.
    s.piloted(1, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    s.order(2, 1, UC_QT_ENGAGE, 0);
    s.order(2, 1, UC_QT_ABORT, 0);
    s.order(2, 1, UC_QT_UNSPOOL, 0);
    s.order(3, 1, UC_QT_SPOOL, 0);
    s.order(3, 1, UC_QT_SPOOL, 0);
    s.order(321, 1, UC_QT_ENGAGE, 0);
    s.order(321, 1, UC_QT_TARGET, 9);
    s.order(321, 1, UC_QT_TARGET, D_PLANET);
    s.order(321, 1, UC_QT_ENGAGE, 0);
    s.order(621, 1, UC_QT_ENGAGE, 0);
    s.order(621, 1, UC_QT_SPOOL, 0); // 5
    s.order(622, 1, UC_QT_ABORT, 0);
    s.order(622, 1, UC_QT_ABORT, 0); // 19
    // 16: the 40 m leg (h = 1) at index 1.
    s.piloted(1, 2, ZERO_DELAY, PLANET, [-1_050_040_000, 0, 0], [0; 4]);
    s.ready(1, 2, D_PLANET);
    s.order(321, 2, UC_QT_ENGAGE, 0);
    s.order(322, 2, UC_QT_ABORT, 0);
    // 4: after an index-0 drop-out.
    s.piloted(1, 3, ZERO_DELAY, STATION, [1_200_000, 0, 0], [0; 4]);
    s.ready(1, 3, D_PLANET);
    s.order(321, 3, UC_QT_ENGAGE, 0);
    s.order(321, 3, UC_QT_ABORT, 0);
    s.order(322, 3, UC_QT_SPOOL, 0);
    // 7: calibrated on the planet's obstruction sphere (not strictly inside), then a precision creep of 1 mm/s toward
    // the centre for 60 ticks before Engage.
    s.piloted(1, 4, ZERO_DELAY, PLANET, [-1_008_900_000, 0, 0], MINUS_X);
    s.ready(1, 4, D_STATION);
    s.at(321, 4, demand(7, 1, [-60_000, 0, 0], [0; 3], UC_MODE_PRECISION, 60));
    s.order(390, 4, UC_QT_ENGAGE, 0);
    // 8: from the hangar.
    s.piloted(1, 5, ZERO_DELAY, HANGAR, [0, 0, 100_000], [0; 4]);
    s.ready(1, 5, D_PLANET);
    s.order(321, 5, UC_QT_ENGAGE, 0);
    // 9: carried by an unpiloted ship (its frame, 10 + 6 − 1 = 15: ships 1–5 took frames 10 … 14).
    s.at(1, 6, craft(0, STATION, [3_000_000, 0, 0], [0; 4]));
    s.piloted(1, 7, ZERO_DELAY, FrameRef::Id(15), [0, 50_000, 0], [0; 4]);
    s.ready(1, 7, D_PLANET);
    s.order(321, 7, UC_QT_ENGAGE, 0);
    // 10: the station from within its arrival radius, facing its marker.
    s.piloted(1, 8, ZERO_DELAY, STATION, [1_000_000, 0, 0], MINUS_X);
    s.ready(1, 8, D_STATION);
    s.order(321, 8, UC_QT_ENGAGE, 0);
    // 11: the city (on its parent's surface).
    s.piloted(1, 9, ZERO_DELAY, PLANET, [0, 0, 1_050 * KM], [0; 4]);
    s.ready(1, 9, D_CITY);
    s.order(321, 9, UC_QT_ENGAGE, 0);
    // 12: from above the city toward the moon, through the planet's obstruction sphere.
    s.piloted(1, 10, ZERO_DELAY, PLANET, [0, 0, 1_050 * KM], DOWN);
    s.ready(1, 10, D_MOON);
    s.order(321, 10, UC_QT_ENGAGE, 0);
    // 13: a millimetre start beyond §9's 2⁶¹ µm in the star frame.
    s.piloted(1, 11, ZERO_DELAY, STAR, [2_400_000_000_000_000, 0, 0], MINUS_X);
    s.ready(1, 11, D_PLANET);
    s.order(321, 11, UC_QT_ENGAGE, 0);
    // 18: calibrated, then turned into the stall band (a full yaw demand held 9 ticks, about 6.4° under the reference
    // model) before Engage.
    s.piloted(1, 12, ZERO_DELAY, STATION, [1_300_000, 0, 0], [0; 4]);
    s.ready(1, 12, D_PLANET);
    s.at(306, 12, demand(7, 1, [0; 3], [0, 0, 1_000_000], UC_MODE_SCM, 9));
    s.order(330, 12, UC_QT_ENGAGE, 0);
    // 21: the 1,000 km drive toward the planet, calibrated to its maximum requirement (its delay is the Golem's 90 ticks:
    // 90 + 600 steps, so its k_dep is 691).
    s.piloted(1, 13, 2, STATION, [1_400_000, 0, 0], [0; 4]);
    s.ready(1, 13, D_PLANET);
    s.order(692, 13, UC_QT_ENGAGE, 0);
    out.push(s);

    // Drop-outs: a cut at index 2 (N_eff 4); and the clearable refused arrival: a leg carrying a chain of 13 ships at the
    // depth limit (frames 10 … 23), QT_DROPPED, then the deepest passenger leaves and F5 enters the planet, unevented.
    let mut s = Script::on_route("quantum-dropped", 420, Some(360));
    s.piloted(1, 1, ZERO_DELAY, STATION, [1_000_000, 0, 0], [0; 4]);
    s.ready(1, 1, D_PLANET);
    s.order(321, 1, UC_QT_ENGAGE, 0);
    s.order(323, 1, UC_QT_ABORT, 0);
    s.piloted(1, 2, ZERO_DELAY, STAR, [PLANET_X - 2_500 * KM, 0, 0], [0; 4]);
    for i in 0..13u32 {
        s.at(1, 100 + u64::from(i), craft(0, FrameRef::Id(11 + i), [0, 10_000, 0], [0; 4]));
    }
    s.ready(1, 2, D_PLANET);
    s.order(321, 2, UC_QT_ENGAGE, 0);
    s.at(400, 112, Action::Reframe(ROOT));
    out.push(s);

    // The same-frame arrival (§7.2 G = F): from 1,500 km inside the planet's frame; no epoch moves.
    let mut s = Script::on_route("quantum-same-frame", 360, Some(330));
    s.piloted(1, 1, ZERO_DELAY, PLANET, [1_500 * KM, 0, 0], MINUS_X);
    s.ready(1, 1, D_PLANET);
    s.order(321, 1, UC_QT_ENGAGE, 0);
    out.push(s);

    out
}
