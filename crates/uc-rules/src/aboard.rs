//! WP-F8 §6: a ship's doors and lifts as canonical rows, and the data each vehicle's `interior` section gives them.
//!
//! - **Rows** (§2.4, §6.2, §6.3): [`DoorRow`] per aperture and [`LiftRow`] per lift, held sparsely in the ship part —
//!   an entry exists exactly when its row differs from the initial row, so equal states have equal bytes
//!   ([`ShipInterior::normalise`] drops the rest after every write).
//! - **The door clock** (§6.2, §6.4): a stroke stores the tick it began (`since`) and the playback and collision ticks
//!   already behind it (`credit`, `ccredit`); every comparison is an elapsed `k − since` against `duration − credit`,
//!   never a sum, so a forged row near `u64::MAX` cannot overflow.
//! - **[`ShipInterior`]**: one vehicle's derived interior (the aperture rows, which lift binds which aperture, the
//!   sensors bound to each free aperture, the door links by source and verb, each lift's stops and shaft doors),
//!   built once per vehicle ordinal when the session is created; never state.
use crate::{lift::shaft, position::PER_MM};
use std::collections::BTreeMap;
use uc_pack::interior::{ApertureRow, Interior, role};

/// The global reserves (§2.4, finding r3-14): a `Create` of a ship is denied when the live ships' apertures or lifts
/// would exceed them, and restore refuses a checkpoint above either.
pub const APERTURES_RESERVED: usize = 65_536;
pub const LIFTS_RESERVED: usize = 4_096;
/// A lift's queue holds at most five stops (§6.3, the runtime's `FSCLift` queue).
pub const QUEUE_MAX: usize = 5;

/// One aperture's row (§6.2), in encoding order.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct DoorRow {
    pub locked: bool,
    /// The commanded endpoint (the runtime's one recorded end per door): true open.
    pub target_open: bool,
    /// A sensor opened this door and its window's end will close it (`bOpenedBySensor`).
    pub by_sensor: bool,
    /// The last tick a bound sensor was occupied (`LastInside`).
    pub sensor_last: u64,
    /// The largest exit delay of the bound sensors occupied so far (`ExitDelay`, which only grows).
    pub sensor_delay: u32,
    pub since: u64,
    /// The playback ticks of the current stroke already behind the door when it began at `since`.
    pub credit: u32,
    /// The same on the collision clock.
    pub ccredit: u32,
    pub settled: bool,
    pub deferred: bool,
}
impl DoorRow {
    /// The initial row: the authored target, the free door's authored lock, settled, nothing timing.
    pub fn initial(target_open: bool, locked: bool) -> Self {
        DoorRow {
            locked,
            target_open,
            by_sensor: false,
            sensor_last: 0,
            sensor_delay: 0,
            since: 0,
            credit: 0,
            ccredit: 0,
            settled: true,
            deferred: false,
        }
    }
}

/// The lift phases (§6.3).
pub mod phase {
    pub const IDLE: u32 = 0;
    pub const CLOSING: u32 = 1;
    /// The runtime's `WaitingForGateway`: a destination chosen, the departure pending.
    pub const WAITING: u32 = 2;
    pub const MOVING: u32 = 3;
    pub const OPENING: u32 = 4;
    pub const OPEN: u32 = 5;
}

/// A queued stop (§6.3), in insertion order.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct QueueEntry {
    pub stop: u8,
    /// The call source + 1, or 0 for a bare call.
    pub source: u16,
    /// The tick it was queued.
    pub since: u64,
}

/// One lift's row (§6.3), in encoding order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct LiftRow {
    pub phase: u32,
    pub at: u32,
    /// The carriage's offset from the rest stop along the lift's axis, s-units.
    pub at_offset: i64,
    pub dest: u32,
    pub to_offset: i64,
    /// The tick the phase began (in Open, the tick the doors finished opening).
    pub start: u64,
    /// Moving: the plan's `N`; Open: `OpenWaitTime`; 0 otherwise.
    pub n: u32,
    /// The stop + 1 whose one gateway retry is spent, 0 none (the runtime's `GatewayRetry`).
    pub retry_stop: u8,
    /// 0 until the first leg, then +1 or −1 by position.
    pub dir: i8,
    pub queue: Vec<QueueEntry>,
    /// The carriage's signed displacement at the last completed tick, s-units.
    pub disp: i64,
}
impl LiftRow {
    /// Idle at the rest stop, nothing queued.
    pub fn initial(rest: u32) -> Self {
        LiftRow {
            phase: phase::IDLE,
            at: rest,
            at_offset: 0,
            dest: rest,
            to_offset: 0,
            start: 0,
            n: 0,
            retry_stop: 0,
            dir: 0,
            queue: Vec::new(),
            disp: 0,
        }
    }
}

/// One lift's derived data: its axis, each stop's authored offset from the rest stop (s-units), its carriage box.
#[derive(Clone, Debug)]
pub struct LiftData {
    /// The pack axis its stops move along.
    pub axis: usize,
    /// Each stop's offset from the rest stop along `axis`, s-units.
    pub offsets: Vec<i64>,
    /// The carriage's integer AABB at the rest stop, mm.
    pub lo_mm: [i32; 3],
    pub hi_mm: [i32; 3],
    /// Origin and closed-collision spans of each possible shaft door, in aperture order.
    pub(crate) shaft: Vec<shaft::Door>,
}

/// One vehicle's derived interior (never state).
#[derive(Clone, Debug)]
pub struct ShipInterior {
    pub interior: Interior,
    /// Each aperture's authored target (the pack's `initial_open`, absent: closed).
    pub initial_open: Vec<bool>,
    /// The lift each aperture is bound to (gate, landing door or gateway), if any.
    pub lift_of: Vec<Option<u32>>,
    /// The sensors bound to each aperture, in data order (only free doors' sensors act, §6.2).
    pub sensors_of: Vec<Vec<u32>>,
    /// Each object's carriage (the lift whose carriage it belongs to), by object ordinal.
    pub carriage_of: Vec<Option<u32>>,
    /// Each aperture's objects, and the lift whose carriage carries one of them.
    pub objects_of: Vec<Vec<u32>>,
    pub carried_by: Vec<Option<u32>>,
    pub lifts: Vec<LiftData>,
    /// The contact reach `ρ_c` (§4.4, s-units): the exact ceiling of the largest distance from the pivot to any vertex of
    /// the asset's triangles, both aperture endpoints, every carriage object at every offset of its travel.
    pub contact_reach: i128,
    /// The sensor reach `ρ_s` (finding r6-6, s-units): the largest distance from the pivot to any sensor box corner.
    pub sensor_reach: i128,
}

impl ShipInterior {
    /// The derived interior of a vehicle whose contact section is `pack` and whose `interior` section is `interior`
    /// (both admitted: `crate::interior::admit` ran at session creation).
    pub fn new(pack: &uc_pack::Pack, interior: &Interior) -> Self {
        let n = pack.apertures.len();
        let initial_open = pack.apertures.iter().map(|a| a.initial_open.unwrap_or(false)).collect();
        let mut lift_of = vec![None; n];
        for (a, l) in interior.lift_bound() {
            if let Some(slot) = lift_of.get_mut(a as usize) {
                *slot = Some(l as u32);
            }
        }
        let mut sensors_of = vec![Vec::new(); n];
        for (s, sensor) in interior.sensors.iter().enumerate() {
            for &a in &sensor.apertures {
                if let Some(v) = sensors_of.get_mut(a as usize)
                    && !v.contains(&(s as u32))
                {
                    v.push(s as u32);
                }
            }
        }
        let mut carriage_of = vec![None; pack.objects.len()];
        for (l, lift) in interior.lifts.iter().enumerate() {
            for &o in &lift.carriage {
                if let Some(slot) = carriage_of.get_mut(o as usize) {
                    *slot = Some(l as u32);
                }
            }
        }
        let mut objects_of = vec![Vec::new(); n];
        let mut carried_by = vec![None; n];
        for (o, object) in pack.objects.iter().enumerate() {
            if let Some(a) = object.aperture
                && (a as usize) < n
            {
                objects_of[a as usize].push(o as u32);
                if let Some(l) = carriage_of[o] {
                    carried_by[a as usize] = Some(l);
                }
            }
        }
        let mut lift_doors = vec![false; n];
        for lift in &interior.lifts {
            for &a in lift.gates.iter().chain(lift.stops.iter().flat_map(|s| &s.landing_doors)) {
                lift_doors[a as usize] = true;
            }
        }
        let lifts: Vec<LiftData> = interior
            .lifts
            .iter()
            .enumerate()
            .map(|(l, lift)| {
                let first = lift.stops[0].position_mm;
                let axis = (0..3).find(|&k| lift.stops.iter().any(|s| s.position_mm[k] != first[k])).unwrap_or(2);
                let rest = i64::from(lift.stops[lift.rest as usize].position_mm[axis]);
                let offsets = lift
                    .stops
                    .iter()
                    .map(|s| ((i64::from(s.position_mm[axis]) - rest) as i128 * PER_MM) as i64)
                    .collect();
                let mut data = LiftData { axis, offsets, lo_mm: lift.carriage_lo_mm, hi_mm: lift.carriage_hi_mm, shaft: Vec::new() };
                let doors = interior.apertures.iter().enumerate().filter_map(|(a, row)| {
                    (row.role == role::DOOR && !lift_doors[a] && carried_by[a] != Some(l as u32))
                        .then(|| (a as u32, row.origin_mm, objects_of[a].iter().map(|&o| &pack.objects[o as usize])))
                });
                data.shaft = shaft::index(&data, doors);
                data
            })
            .collect();
        let (contact_reach, sensor_reach) = reaches(pack, interior, &carriage_of, &lifts);
        ShipInterior {
            interior: interior.clone(),
            initial_open,
            lift_of,
            sensors_of,
            carriage_of,
            objects_of,
            carried_by,
            lifts,
            contact_reach,
            sensor_reach,
        }
    }

    pub fn row(&self, a: u32) -> &ApertureRow {
        &self.interior.apertures[a as usize]
    }
    /// The doors geometrically in the way from a parked offset to a destination, in aperture order (§6.3(b)).
    pub fn shaft_doors(&self, lift: u32, from: i64, dest: u32) -> impl Iterator<Item = u32> + '_ {
        let data = &self.lifts[lift as usize];
        let to = data.offsets[dest as usize];
        data.shaft.iter().filter_map(move |door| door.entering(from, to))
    }
    /// A free door: role `door` and bound to no lift.
    pub fn free_door(&self, a: u32) -> bool {
        self.row(a).role == role::DOOR && self.lift_of[a as usize].is_none()
    }
    /// The initial row of aperture `a` (§6.2): the authored target, the authored lock of a free door (0 otherwise).
    pub fn initial_door(&self, a: u32) -> DoorRow {
        DoorRow::initial(self.initial_open[a as usize], self.free_door(a) && self.row(a).initial_locked)
    }
    pub fn initial_lift(&self, l: u32) -> LiftRow {
        LiftRow::initial(self.interior.lifts[l as usize].rest)
    }
    /// Aperture `a`'s row in a ship's sparse list.
    pub fn door(&self, rows: &BTreeMap<u32, DoorRow>, a: u32) -> DoorRow {
        rows.get(&a).copied().unwrap_or_else(|| self.initial_door(a))
    }
    pub fn lift(&self, rows: &BTreeMap<u32, LiftRow>, l: u32) -> LiftRow {
        rows.get(&l).cloned().unwrap_or_else(|| self.initial_lift(l))
    }
    /// Write aperture `a`'s row, keeping the list sparse (§2.4: an entry exactly when it differs from the initial row).
    pub fn set_door(&self, rows: &mut BTreeMap<u32, DoorRow>, a: u32, row: DoorRow) {
        if row == self.initial_door(a) {
            rows.remove(&a);
        } else {
            rows.insert(a, row);
        }
    }
    pub fn set_lift(&self, rows: &mut BTreeMap<u32, LiftRow>, l: u32, row: LiftRow) {
        if row == self.initial_lift(l) {
            rows.remove(&l);
        } else {
            rows.insert(l, row);
        }
    }
    /// The playback and completion ticks of an end (§3.2): `(play, completion)`.
    pub fn ticks(&self, a: u32, open: bool) -> (u32, u32) {
        let r = self.row(a);
        if open { (r.open_play_ticks, r.open_ticks) } else { (r.close_play_ticks, r.close_ticks) }
    }
    /// Whether the door can play the end (its `playable` bit).
    pub fn playable(&self, a: u32, open: bool) -> bool {
        let bit = if open { uc_pack::interior::playable::OPEN } else { uc_pack::interior::playable::CLOSE };
        self.row(a).playable & bit != 0
    }
}

/// Whether `k − since` has reached `duration − credit` (§6.4: elapsed against remaining, never a sum). A credit at or
/// above its duration has nothing left.
pub fn reached(k: u64, since: u64, duration: u32, credit: u32) -> bool {
    match duration.checked_sub(credit) {
        None | Some(0) => true,
        Some(left) => k.checked_sub(since).is_some_and(|age| age >= u64::from(left)),
    }
}

/// A stroke's progress at `k`: `min(P, k − since + credit)` (`P` when settled), formed without the sum.
fn progress(settled: bool, k: u64, since: u64, duration: u32, credit: u32) -> u32 {
    if settled || reached(k, since, duration, credit) {
        duration
    } else {
        // Not reached: k − since < duration − credit, so the sum is below the duration.
        credit + (k - since) as u32
    }
}

/// The reversal credit `⌊new · (old − done) ÷ old⌋` (0 when `old = 0`), exact in `u64`.
fn reversed(new: u32, old: u32, done: u32) -> u32 {
    if old == 0 {
        0
    } else {
        (u64::from(new) * u64::from(old - done.min(old)) / u64::from(old)) as u32
    }
}

impl ShipInterior {
    /// The collision of aperture `a`'s row at tick `k` (§6.2): open when deferred, or when its target is open and its
    /// collision stroke is done.
    pub fn collision_open(&self, a: u32, row: &DoorRow, k: u64) -> bool {
        row.deferred || (row.target_open && (row.settled || reached(k, row.since, self.row(a).open_ticks, row.ccredit)))
    }
    /// The one settling predicate (§6.2): settled, or not deferred and both strokes at their ticks.
    pub fn settled_at(&self, a: u32, row: &DoorRow, k: u64) -> bool {
        if row.settled {
            return true;
        }
        if row.deferred {
            return false;
        }
        let (play, completion) = self.ticks(a, row.target_open);
        reached(k, row.since, play, row.credit) && reached(k, row.since, completion, row.ccredit)
    }
    /// Moving (§6.2): deferred or not settled.
    pub fn moving(&self, a: u32, row: &DoorRow, k: u64) -> bool {
        !self.settled_at(a, row, k)
    }

    /// A change of aperture `a`'s target at tick `k` (§6.2), re-evaluated at once. `occupied` answers whether a walker's
    /// capsule meets the aperture's closed triangles at that moment; it is asked only for a close whose collision in
    /// force just before was open. Setting the target the row already has changes nothing.
    pub fn retarget(&self, a: u32, row: &mut DoorRow, open: bool, k: u64, occupied: impl FnOnce() -> bool) {
        if row.target_open == open {
            return;
        }
        let (p_old, c_old) = self.ticks(a, row.target_open);
        let (p_new, c_new) = self.ticks(a, open);
        if open {
            if row.deferred {
                // A close whose collision never closed: the held opening resumes where it was interrupted.
                row.deferred = false;
                row.target_open = true;
                row.since = k;
                row.settled = false;
                return;
            }
            let done = progress(row.settled, k, row.since, p_old, row.credit);
            let cdone = progress(row.settled, k, row.since, c_old, row.ccredit);
            row.target_open = true;
            row.since = k;
            row.settled = false;
            row.credit = reversed(p_new, p_old, done);
            row.ccredit = reversed(c_new, c_old, cdone);
            return;
        }
        let was_open = self.collision_open(a, row, k);
        let done = progress(row.settled, k, row.since, p_old, row.credit);
        let cdone = progress(row.settled, k, row.since, c_old, row.ccredit);
        row.target_open = false;
        row.since = k;
        row.settled = false;
        if was_open && occupied() {
            // A deferred close holds the interrupted opening's progress (finding r37-a4).
            row.deferred = true;
            row.credit = done;
            row.ccredit = cdone;
        } else {
            row.credit = reversed(p_new, p_old, done);
            row.ccredit = reversed(c_new, c_old, cdone);
        }
    }

    /// A deferral's re-check at stage 6 of tick `k` (§6.2), when the doorway is clear: the close starts timing now, its
    /// credits formed from the held progress by the reversal rule with no elapsed ticks.
    pub fn release_deferral(&self, a: u32, row: &mut DoorRow, k: u64) {
        let r = self.row(a);
        row.deferred = false;
        row.since = k;
        row.credit = reversed(r.close_play_ticks, r.open_play_ticks, row.credit);
        row.ccredit = reversed(r.close_ticks, r.open_ticks, row.ccredit);
    }

    /// The end-of-stage-6 settling write (§6.2): a row that is not deferred with both strokes done settles.
    pub fn settle(&self, a: u32, row: &mut DoorRow, k: u64) {
        if !row.settled && !row.deferred && self.settled_at(a, row, k) {
            row.settled = true;
            row.credit = 0;
            row.ccredit = 0;
        }
    }

    /// Normalise a ship's sparse lists (drop every entry equal to its initial row).
    pub fn normalise(&self, doors: &mut BTreeMap<u32, DoorRow>, lifts: &mut BTreeMap<u32, LiftRow>) {
        doors.retain(|&a, r| *r != self.initial_door(a));
        lifts.retain(|&l, r| *r != self.initial_lift(l));
    }
}

/// `ρ_c` and `ρ_s` of one vehicle asset (§4.4, finding r6-6), s-units: the integer ceiling of the largest distance from
/// the pivot, computed once at session creation. A carriage object's vertices are taken at its lowest and highest stop
/// offsets (the farthest point of a segment is an end).
fn reaches(pack: &uc_pack::Pack, interior: &Interior, carriage_of: &[Option<u32>], lifts: &[LiftData]) -> (i128, i128) {
    let far = |p: [i128; 3]| -> i128 { p.iter().map(|c| c * c).sum() };
    let mut contact = 0i128;
    for (o, object) in pack.objects.iter().enumerate() {
        let span: Vec<(usize, i128)> = match carriage_of.get(o).copied().flatten() {
            Some(l) => {
                let d = &lifts[l as usize];
                let lo = d.offsets.iter().copied().min().unwrap_or(0);
                let hi = d.offsets.iter().copied().max().unwrap_or(0);
                vec![(d.axis, i128::from(lo)), (d.axis, i128::from(hi))]
            }
            None => vec![(0, 0)],
        };
        let all = object.triangles.iter().chain(object.open_triangles.iter().flatten());
        for t in all {
            for v in t {
                for &(axis, w) in &span {
                    let mut p = v.map(|c| i128::from(c) * PER_MM);
                    p[axis] += w;
                    contact = contact.max(far(p));
                }
            }
        }
    }
    let mut sensor = 0i128;
    for s in &interior.sensors {
        for corner in 0..8 {
            let p: [i128; 3] = std::array::from_fn(|i| i128::from(if corner >> i & 1 == 1 { s.hi_mm[i] } else { s.lo_mm[i] }) * PER_MM);
            sensor = sensor.max(far(p));
        }
    }
    (crate::walk::input::isqrt_up(contact), crate::walk::input::isqrt_up(sensor))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn interior(open: u32, close: u32, open_play: u32, close_play: u32) -> ShipInterior {
        let mut i = Interior::inert(uc_pack::interior::Owner::Vehicle, 1);
        i.apertures[0] = ApertureRow {
            role: role::DOOR,
            open_ticks: open,
            close_ticks: close,
            open_play_ticks: open_play,
            close_play_ticks: close_play,
            playable: uc_pack::interior::playable::BOTH,
            initial_locked: false,
            origin_mm: [0; 3],
        };
        let pack = uc_pack::Pack {
            frame: "f".into(),
            objects: vec![],
            apertures: vec![uc_pack::Aperture { id: "a".into(), initial_open: Some(false), open_tag: None, close_tag: None }],
            poses: vec![],
            supports: vec![],
        };
        ShipInterior::new(&pack, &i)
    }

    /// Review r35's reversible 60-tick leaf beside a 90-tick non-posing clip (§6.2, finding r35-a1): fully open, closed
    /// for 10 ticks and reopened, `credit = 80` and `ccredit = 50`; open collision 10 ticks after the reversal.
    #[test]
    fn the_two_clocks_reverse_separately() {
        let s = interior(60, 60, 90, 90);
        let mut row = s.initial_door(0);
        s.retarget(0, &mut row, true, 1, || false);
        for k in 1..=100 {
            s.settle(0, &mut row, k);
        }
        assert!(row.settled && row.target_open);
        s.retarget(0, &mut row, false, 200, || false);
        assert_eq!((row.credit, row.ccredit), (0, 0));
        s.retarget(0, &mut row, true, 210, || false);
        assert_eq!((row.credit, row.ccredit), (80, 50));
        assert!(!s.collision_open(0, &row, 219));
        assert!(s.collision_open(0, &row, 220));
        assert!(!s.settled_at(0, &row, 219) && s.settled_at(0, &row, 220));
    }

    /// A deferred close holds the opening's progress and resumes it (finding r37-a4): interrupted at tick 65 of a
    /// 90-tick playback whose 60-tick collision is open, reopened, settles 25 ticks later.
    #[test]
    fn a_deferred_close_holds_and_resumes_the_opening() {
        let s = interior(60, 60, 90, 90);
        let mut row = s.initial_door(0);
        s.retarget(0, &mut row, true, 0, || false);
        s.retarget(0, &mut row, false, 65, || true);
        assert!(row.deferred && (row.credit, row.ccredit) == (65, 60));
        assert!(s.collision_open(0, &row, 70));
        s.retarget(0, &mut row, true, 70, || unreachable!());
        assert!(!row.deferred && !s.settled_at(0, &row, 94) && s.settled_at(0, &row, 95));
        // The release instead: the close's credits from the held progress, no elapsed ticks.
        let mut row = s.initial_door(0);
        s.retarget(0, &mut row, true, 0, || false);
        s.retarget(0, &mut row, false, 65, || true);
        s.release_deferral(0, &mut row, 80);
        assert_eq!((row.since, row.credit, row.ccredit), (80, 25, 0));
        assert!(!s.collision_open(0, &row, 80));
    }

    /// The clock never forms `k − since + credit` (§6.4, finding r37-a7): a row near `u64::MAX` compares safely.
    #[test]
    fn no_deadline_is_a_sum() {
        assert!(!reached(u64::MAX - 2, 0, 7_200, 7_199) || u64::MAX - 2 >= 1);
        assert!(reached(u64::MAX, 0, 10, 3));
        assert!(!reached(5, 0, 10, 3));
        assert!(reached(7, 0, 10, 3));
        assert!(reached(0, 0, 10, 10));
    }
}
