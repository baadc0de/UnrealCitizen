//! WP-F8 §6 in the tick: `UC_DOOR_ORDER` and `UC_LIFT_CALL` at stage 1, the lifts' phase machine at stage 4 and the
//! sensors, deferred closes and settling at stage 6. Every write goes through [`ShipInterior::set_door`] and
//! [`ShipInterior::set_lift`], so a ship's lists stay sparse (§2.4).
//!
//! The lift follows the runtime's `FSCLift` step for step (§6.3): one arm per lift per tick, its queue in insertion order,
//! its target chosen only once its doors have closed, its call sources and their one gateway retry; what F8 adds is
//! Declared — walkers in the leg's path hold the departure, and a door's settling is the canonical stroke of §6.2.
use super::*;
use crate::aboard::{QUEUE_MAX, QueueEntry, ShipInterior, phase};
use crate::command::DoorAction;
use crate::lift::Plan;
use walk_rules::{Near, reference_stages};

/// What the lift's departure check found among the shaft doors (§6.3 step 3b).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Shaft {
    Clear,
    Wait,
    Blocked,
}

impl<M: FlightModel> World<M> {
    /// The derived interior of vehicle `content`.
    pub(crate) fn ship_interior(&self, content: u32) -> Arc<ShipInterior> {
        self.exec.ruleset().interior(content).expect("a vehicle ordinal").clone()
    }

    /// §2.4: whether a ship of vehicle `content` fits the global reserves beside the live ships.
    pub(super) fn within_reserves(&self, content: u32) -> bool {
        let (mut apertures, mut lifts) = (0usize, 0usize);
        let mut count = |c: u32| {
            let si = self.ship_interior(c);
            apertures += si.interior.apertures.len();
            lifts += si.interior.lifts.len();
        };
        for e in self.exec.states().values().filter(|e| e.ship.is_some()) {
            count(e.content);
        }
        count(content);
        apertures <= crate::aboard::APERTURES_RESERVED && lifts <= crate::aboard::LIFTS_RESERVED
    }

    /// One ship's interior rows, read and written as a unit.
    fn rows(&self, id: PersistId) -> (Arc<ShipInterior>, BTreeMap<u32, crate::aboard::DoorRow>, BTreeMap<u32, crate::aboard::LiftRow>) {
        let e = &self.exec.states()[&id];
        let part = e.ship.as_ref().expect("a ship");
        (self.ship_interior(e.content), part.apertures.clone(), part.lifts.clone())
    }
    fn put_rows(&mut self, id: PersistId, doors: BTreeMap<u32, crate::aboard::DoorRow>, lifts: BTreeMap<u32, crate::aboard::LiftRow>) {
        self.exec.update(id, |e| {
            let part = e.ship.as_mut().expect("a ship");
            part.apertures = doors;
            part.lifts = lifts;
        });
    }

    /// "The lift (an order, a link, a sensor) sets `a`": its target written and re-evaluated at once (§6.2), a close
    /// deferred while a walker's capsule meets the aperture's closed triangles.
    #[allow(clippy::too_many_arguments)]
    fn set_target(
        &self,
        id: PersistId,
        si: &ShipInterior,
        doors: &mut BTreeMap<u32, crate::aboard::DoorRow>,
        lifts: &BTreeMap<u32, crate::aboard::LiftRow>,
        a: u32,
        open: bool,
        tick: u64,
        near: &Near<'_>,
    ) {
        let mut row = si.door(doors, a);
        si.retarget(a, &mut row, open, tick, || self.doorway_occupied(id, si, lifts, a, tick, near));
        si.set_door(doors, a, row);
    }

    /// `UC_DOOR_ORDER` at stage 1 (§6.2, §7.3), in §6.2's execution order (finding r38-a7): an order for the end the
    /// aperture already targets is `APPLIED` with only its lock change and runs no link; an order to an end the door
    /// cannot play is `DENIED`; otherwise the target is set and the links for its verb run depth-first.
    pub(super) fn door_order(&mut self, s: Incarnation, aperture: u32, action: DoorAction, access: u32, tick: u64) -> Outcome {
        let (generation, _) = match self.ship(s) {
            Ok(v) => v,
            Err(o) => return o,
        };
        let applied = Outcome::of(Code::Applied, s.entity, generation);
        let denied = Outcome::of(Code::Denied, s.entity, generation);
        let (si, mut doors, lifts) = self.rows(s.entity);
        if aperture as usize >= si.interior.apertures.len() || !si.free_door(aperture) {
            return denied;
        }
        let mut row = si.door(&doors, aperture);
        let Some(open) = action.verb() else {
            row.locked = action.lock(row.locked);
            si.set_door(&mut doors, aperture, row);
            self.put_rows(s.entity, doors, lifts);
            return applied;
        };
        if row.target_open == open {
            row.locked = action.lock(row.locked);
            si.set_door(&mut doors, aperture, row);
            self.put_rows(s.entity, doors, lifts);
            return applied;
        }
        if !si.playable(aperture, open) {
            return denied;
        }
        row.locked = action.lock(row.locked);
        si.set_door(&mut doors, aperture, row);
        // One scan of the walkers for the whole order, however many link targets it sets (holistic review CORE-4).
        let near = Near::scan(s.entity);
        self.set_target(s.entity, &si, &mut doors, &lifts, aperture, open, tick, &near);
        let mut set = std::collections::BTreeSet::from([aperture]);
        self.run_links(s.entity, &si, &mut doors, &lifts, aperture, open, access, tick, &mut set, &near);
        self.put_rows(s.entity, doors, lifts);
        applied
    }

    /// The links whose source is `source` for the verb `open`, depth-first in link order (§6.2, finding r33-5): each
    /// target authorised on its own, set at most once per order.
    #[allow(clippy::too_many_arguments)]
    fn run_links(
        &self,
        id: PersistId,
        si: &ShipInterior,
        doors: &mut BTreeMap<u32, crate::aboard::DoorRow>,
        lifts: &BTreeMap<u32, crate::aboard::LiftRow>,
        source: u32,
        open: bool,
        access: u32,
        tick: u64,
        set: &mut std::collections::BTreeSet<u32>,
        near: &Near<'_>,
    ) {
        let on = if open { 1 } else { 2 };
        let links: Vec<uc_pack::interior::Link> =
            si.interior.links.iter().filter(|l| l.source == source && l.on == on).copied().collect();
        for link in links {
            let t = link.target;
            if set.contains(&t) {
                continue;
            }
            let row = si.door(doors, t);
            let wanted = match link.verb {
                1 => true,
                2 => false,
                _ => !row.target_open,
            };
            if row.target_open == wanted {
                continue;
            }
            // In PR 2 `access` is reserved and 0: every locked target refuses a linked open (§6.2, finding r34-a2).
            if wanted && row.locked && access & 1 == 0 {
                continue;
            }
            if !si.playable(t, wanted) {
                continue;
            }
            set.insert(t);
            self.set_target(id, si, doors, lifts, t, wanted, tick, near);
            self.run_links(id, si, doors, lifts, t, wanted, access, tick, set, near);
        }
    }

    /// `UC_LIFT_CALL` at stage 1 (§6.3): a call in the runtime's order (`RequestStop`), or the stationary close.
    pub(super) fn lift_call(&mut self, s: Incarnation, lift: u32, stop: u32, close: bool, source: u32, tick: u64) -> Outcome {
        let (generation, _) = match self.ship(s) {
            Ok(v) => v,
            Err(o) => return o,
        };
        let applied = Outcome::of(Code::Applied, s.entity, generation);
        let denied = Outcome::of(Code::Denied, s.entity, generation);
        let (si, mut doors, mut lifts) = self.rows(s.entity);
        let Some(data) = si.interior.lifts.get(lift as usize) else { return denied };
        if stop as usize >= data.stops.len() {
            return denied;
        }
        let mut row = si.lift(&lifts, lift);
        let near = Near::scan(s.entity);
        if close {
            if stop != row.at || !matches!(row.phase, phase::OPENING | phase::OPEN) {
                return denied;
            }
            self.lift_doors(s.entity, &si, &mut doors, &lifts, lift, row.at, false, tick, &near);
            row.phase = phase::CLOSING;
            row.start = tick;
            row.n = 0;
            si.set_lift(&mut lifts, lift, row);
            self.put_rows(s.entity, doors, lifts);
            return applied;
        }
        if source != 0 && data.sources.get(source as usize - 1).is_none_or(|src| src.stop != stop) {
            return denied;
        }
        let queued = row.queue.iter().any(|q| u32::from(q.stop) == stop);
        if row.queue.len() >= QUEUE_MAX && !queued {
            return denied;
        }
        if source != 0 {
            for v in data.sources[source as usize - 1].verbs.clone() {
                let current = si.door(&doors, v.aperture).target_open;
                let open = match v.verb {
                    1 => true,
                    2 => false,
                    _ => !current,
                };
                self.set_target(s.entity, &si, &mut doors, &lifts, v.aperture, open, tick, &near);
            }
        }
        if !queued {
            row.queue.push(QueueEntry { stop: stop as u8, source: source as u16, since: tick });
        }
        si.set_lift(&mut lifts, lift, row);
        self.put_rows(s.entity, doors, lifts);
        applied
    }

    /// The lift sets its gate and `at`'s landing doors to `open` (`OpenDoors`, `CloseDoors`).
    #[allow(clippy::too_many_arguments)]
    fn lift_doors(
        &self,
        id: PersistId,
        si: &ShipInterior,
        doors: &mut BTreeMap<u32, crate::aboard::DoorRow>,
        lifts: &BTreeMap<u32, crate::aboard::LiftRow>,
        lift: u32,
        at: u32,
        open: bool,
        tick: u64,
        near: &Near<'_>,
    ) {
        let data = &si.interior.lifts[lift as usize];
        for &a in data.gates.iter().chain(&data.stops[at as usize].landing_doors) {
            self.set_target(id, si, doors, lifts, a, open, tick, near);
        }
    }

    /// The gate and `at`'s landing doors have settled `open` (`DoorsSettled`, §6.3).
    fn doors_settled(si: &ShipInterior, doors: &BTreeMap<u32, crate::aboard::DoorRow>, lift: u32, at: u32, open: bool, k: u64) -> bool {
        let data = &si.interior.lifts[lift as usize];
        data.gates.iter().chain(&data.stops[at as usize].landing_doors).all(|&a| {
            let r = si.door(doors, a);
            r.target_open == open && !r.deferred && si.settled_at(a, &r, k)
        })
    }

    /// `ChooseTarget` (§6.3): among the queued stops other than `at`, in queue order, the nearest ahead, else the nearest.
    fn choose_target(si: &ShipInterior, lift: u32, row: &crate::aboard::LiftRow) -> Option<u32> {
        let o = &si.lifts[lift as usize].offsets;
        let mut ahead: Option<(i64, u32)> = None;
        let mut any: Option<(i64, u32)> = None;
        for q in &row.queue {
            let s = u32::from(q.stop);
            if s == row.at {
                continue;
            }
            let delta = o[s as usize] - row.at_offset;
            let dist = delta.abs();
            if i64::from(row.dir) * delta > 0 && ahead.is_none_or(|(d, _)| dist < d) {
                ahead = Some((dist, s));
            }
            if any.is_none_or(|(d, _)| dist < d) {
                any = Some((dist, s));
            }
        }
        ahead.or(any).map(|(_, s)| s)
    }

    /// The carriage's offset at tick `k` as `row` gives it (§6.3): `at_offset ± s(k − start)` in Moving.
    pub(crate) fn carriage_offset(si: &ShipInterior, lift: u32, row: &crate::aboard::LiftRow, k: u64) -> i64 {
        if row.phase != phase::MOVING {
            return row.at_offset;
        }
        let data = &si.interior.lifts[lift as usize];
        let l = i128::from(row.to_offset) - i128::from(row.at_offset);
        if l == 0 {
            return row.at_offset;
        }
        let plan = Plan::new(l.abs(), data.max_speed_um_s, data.easing_distance_um);
        let j = i128::from(k.saturating_sub(row.start));
        (i128::from(row.at_offset) + l.signum() * plan.s(j)) as i64
    }

    /// Stage 4 of tick `k` (§4.1, §6.3): every live ship's lifts, one arm each, in persistent-id then lift order. Ships in
    /// Transit and settled ships included (F8's interior steps are not among the stages F6 skips).
    pub(super) fn stage_4_lifts(&mut self, k: u64) {
        let reference = reference_stages();
        let rules = self.exec.ruleset();
        // A ship whose lift rows are all initial is passed over (holistic review CORE-4): an initial row is Idle at its
        // rest stop with an empty queue, so its arm does nothing, its displacement is zero and the row written back is
        // the initial row again — no door is touched and the sparse lists stay as they are.
        let ids: Vec<PersistId> = self
            .exec
            .states()
            .iter()
            .filter(|(_, e)| {
                e.ship.as_ref().is_some_and(|part| {
                    rules.interior(e.content).is_some_and(|si| !si.interior.lifts.is_empty()) && (reference || !part.lifts.is_empty())
                })
            })
            .map(|(id, _)| *id)
            .collect();
        // No lift moves a walker or a ship: the walkers are indexed once for the stage, when a lift first asks.
        let index = std::cell::OnceCell::new();
        for id in ids {
            let near = if reference { Near::scan(id) } else { Near::indexed(id, &index) };
            let near = &near;
            let (si, mut doors, mut lifts) = self.rows(id);
            for l in 0..si.interior.lifts.len() as u32 {
                let before = si.lift(&lifts, l);
                let mut row = before.clone();
                self.lift_arm(id, &si, &mut doors, &lifts, l, &mut row, k, near);
                let disp = Self::carriage_offset(&si, l, &row, k) - Self::carriage_offset(&si, l, &before, k.saturating_sub(1));
                row.disp = disp;
                si.set_lift(&mut lifts, l, row);
            }
            self.put_rows(id, doors, lifts);
        }
    }

    /// One arm of lift `l`'s phase machine at tick `k` (`FSCLift::Tick`).
    #[allow(clippy::too_many_arguments)]
    fn lift_arm(
        &self,
        id: PersistId,
        si: &ShipInterior,
        doors: &mut BTreeMap<u32, crate::aboard::DoorRow>,
        lifts: &BTreeMap<u32, crate::aboard::LiftRow>,
        l: u32,
        row: &mut crate::aboard::LiftRow,
        k: u64,
        near: &Near<'_>,
    ) {
        let data = &si.interior.lifts[l as usize];
        let offsets = &si.lifts[l as usize].offsets;
        let begin = |row: &mut crate::aboard::LiftRow, p: u32| {
            row.phase = p;
            row.start = k;
            row.n = 0;
        };
        match row.phase {
            phase::IDLE | phase::OPEN => {
                if let Some(i) = row.queue.iter().position(|q| u32::from(q.stop) == row.at) {
                    row.queue.remove(i);
                    if row.phase == phase::IDLE {
                        self.lift_doors(id, si, doors, lifts, l, row.at, true, k, near);
                        begin(row, phase::OPENING);
                    }
                    return;
                }
                let Some(first) = row.queue.first().copied() else { return };
                if row.phase == phase::OPEN {
                    let dwell = k.saturating_sub(row.start) >= u64::from(data.open_wait_ticks);
                    let batch = k.saturating_sub(first.since) >= u64::from(data.queue_wait_ticks);
                    if dwell && batch {
                        self.lift_doors(id, si, doors, lifts, l, row.at, false, k, near);
                        begin(row, phase::CLOSING);
                    }
                } else if let Some(s) = Self::choose_target(si, l, row) {
                    begin(row, phase::WAITING);
                    row.dest = s;
                    row.to_offset = offsets[s as usize];
                }
            }
            phase::CLOSING => {
                if !Self::doors_settled(si, doors, l, row.at, false, k) {
                    return;
                }
                match Self::choose_target(si, l, row) {
                    Some(s) => {
                        begin(row, phase::WAITING);
                        row.dest = s;
                        row.to_offset = offsets[s as usize];
                    }
                    None => begin(row, phase::IDLE),
                }
            }
            phase::WAITING => {
                // (a) its own doors.
                if !Self::doors_settled(si, doors, l, row.at, false, k) {
                    if k == row.start.saturating_add(1) {
                        self.lift_doors(id, si, doors, lifts, l, row.at, false, k, near);
                    }
                    return;
                }
                // (b) the shaft doors, one aggregate result.
                match self.shaft(si, doors, l, row, k) {
                    Shaft::Wait => return,
                    Shaft::Blocked => {
                        let mut started = false;
                        if u32::from(row.retry_stop) != row.dest + 1 {
                            let entry = row.queue.iter().find(|q| u32::from(q.stop) == row.dest).copied();
                            if let Some(src) = entry.and_then(|q| q.source.checked_sub(1)) {
                                for v in data.sources[usize::from(src)].verbs.clone() {
                                    let r = si.door(doors, v.aperture);
                                    let opens = match v.verb {
                                        1 => true,
                                        3 => !r.target_open,
                                        _ => false,
                                    };
                                    if opens && !r.target_open && !si.moving(v.aperture, &r, k) {
                                        self.set_target(id, si, doors, lifts, v.aperture, true, k, near);
                                        started = true;
                                    }
                                }
                            }
                        }
                        row.retry_stop = (row.dest + 1) as u8;
                        if !started {
                            let dest = row.dest;
                            row.queue.retain(|q| u32::from(q.stop) != dest);
                            begin(row, phase::IDLE);
                            row.dest = row.at;
                            row.to_offset = row.at_offset;
                        }
                        return;
                    }
                    Shaft::Clear => {}
                }
                // (c) walkers in the leg's path (F8's own, Declared).
                if self.walkers_in_leg(id, si, l, row, near) {
                    return;
                }
                // (d) the departure, with the ground contact.
                let target = offsets[row.dest as usize];
                row.to_offset = self.ground_contact(id, si, l, row.at_offset, target).unwrap_or(target);
                row.dir = if target > row.at_offset { 1 } else { -1 };
                row.retry_stop = 0;
                let len = (i128::from(row.to_offset) - i128::from(row.at_offset)).unsigned_abs();
                begin(row, phase::MOVING);
                row.n = if len == 0 {
                    0
                } else {
                    Plan::new(len as i128, data.max_speed_um_s, data.easing_distance_um).ticks() as u32
                };
            }
            phase::MOVING => {
                if k.saturating_sub(row.start) < u64::from(row.n) {
                    return;
                }
                row.at = row.dest;
                row.at_offset = row.to_offset;
                for g in &data.gateways {
                    if (g.arrived >> row.at) & 1 == 1 {
                        self.set_target(id, si, doors, lifts, g.aperture, false, k, near);
                    }
                }
                let at = row.at;
                row.queue.retain(|q| u32::from(q.stop) != at);
                self.lift_doors(id, si, doors, lifts, l, row.at, true, k, near);
                begin(row, phase::OPENING);
            }
            phase::OPENING if Self::doors_settled(si, doors, l, row.at, true, k) => {
                begin(row, phase::OPEN);
                row.n = data.open_wait_ticks;
            }
            _ => {}
        }
    }

    /// §6.3 step 3b: the shaft doors' one aggregate result (`SweepLiftLeg`).
    fn shaft(&self, si: &ShipInterior, doors: &BTreeMap<u32, crate::aboard::DoorRow>, l: u32, row: &crate::aboard::LiftRow, k: u64) -> Shaft {
        let ld = &si.lifts[l as usize];
        let bounded_by_lift = |a: u32| {
            si.interior.lifts.iter().any(|x| x.gates.contains(&a) || x.stops.iter().any(|s| s.landing_doors.contains(&a)))
        };
        let box_at = |offset: i64| {
            let mut lo = ld.lo_mm.map(|v| i128::from(v) * position::PER_MM);
            let mut hi = ld.hi_mm.map(|v| i128::from(v) * position::PER_MM);
            lo[ld.axis] += i128::from(offset);
            hi[ld.axis] += i128::from(offset);
            (lo, hi)
        };
        let (a_lo, a_hi) = box_at(row.at_offset);
        let (b_lo, b_hi) = box_at(ld.offsets[row.dest as usize]);
        let path_lo: [i128; 3] = std::array::from_fn(|i| a_lo[i].min(b_lo[i]));
        let path_hi: [i128; 3] = std::array::from_fn(|i| a_hi[i].max(b_hi[i]));
        let mut result = Shaft::Clear;
        for (a, r) in si.interior.apertures.iter().enumerate() {
            let a = a as u32;
            if r.role != uc_pack::interior::role::DOOR || bounded_by_lift(a) || si.carried_by[a as usize] == Some(l) {
                continue;
            }
            let o = r.origin_mm.map(|v| i128::from(v) * position::PER_MM);
            let inside = |lo: [i128; 3], hi: [i128; 3]| (0..3).all(|i| lo[i] <= o[i] && o[i] <= hi[i]);
            if !inside(path_lo, path_hi) || inside(a_lo, a_hi) {
                continue;
            }
            let d = si.door(doors, a);
            if !d.target_open && si.settled_at(a, &d, k) {
                return Shaft::Blocked;
            }
            if si.moving(a, &d, k) {
                result = Shaft::Wait;
            }
        }
        result
    }

    /// Stage 6's door work for every live ship (§6.2), in persistent-id order: sensor occupancy, expiry, the deferral
    /// re-checks, then the settling write.
    pub(super) fn stage_6_doors(&mut self, k: u64) {
        let reference = reference_stages();
        let ids: Vec<PersistId> =
            self.exec.states().iter().filter(|(_, e)| e.ship.is_some()).map(|(id, _)| *id).collect();
        // Nothing here moves a walker or a ship: the walkers are indexed once for the stage (holistic review CORE-4).
        let index = std::cell::OnceCell::new();
        for id in ids {
            let near = if reference { Near::scan(id) } else { Near::indexed(id, &index) };
            let near = &near;
            if !reference {
                let e = &self.exec.states()[&id];
                let part = e.ship.as_ref().expect("a ship");
                let si = self.exec.ruleset().interior(e.content).expect("a vehicle ordinal");
                // A ship without apertures has no door work. A ship whose aperture rows are all initial and which has
                // no sensor, or which no walker is near, has none either: no sensor is occupied; an initial row was
                // not opened by a sensor, is not deferred and is settled, so expiry, the deferral re-check and the
                // settling write leave it as it is; and no collision changes, so the activation check finds nothing.
                // Walkers are asked for only when a sensor could see one (review r3 of #115).
                if si.interior.apertures.is_empty()
                    || (part.apertures.is_empty()
                        && (si.interior.sensors.is_empty() || self.near(near).is_empty()))
                {
                    continue;
                }
            }
            let (si, mut doors, lifts) = self.rows(id);
            if si.interior.apertures.is_empty() {
                continue;
            }
            let before = doors.clone();
            // (1) occupancy, per sensor in data order.
            if !si.interior.sensors.is_empty() {
                let boxes = self.walker_boxes(near);
                for sensor in &si.interior.sensors {
                    let lo = sensor.lo_mm.map(|v| i128::from(v) * position::PER_MM);
                    let hi = sensor.hi_mm.map(|v| i128::from(v) * position::PER_MM);
                    let occupied = boxes.iter().any(|b| (0..3).all(|i| b.lo[i] <= hi[i] && lo[i] <= b.hi[i]));
                    if !occupied {
                        continue;
                    }
                    for &a in &sensor.apertures {
                        if !si.free_door(a) {
                            continue;
                        }
                        let mut row = si.door(&doors, a);
                        row.sensor_last = k;
                        row.sensor_delay = row.sensor_delay.max(sensor.exit_delay_ticks);
                        if !row.target_open && !row.locked {
                            si.retarget(a, &mut row, true, k, || false);
                            row.by_sensor = true;
                        }
                        si.set_door(&mut doors, a, row);
                    }
                }
                // (2) expiry, per free aperture in ordinal order.
                for a in 0..si.interior.apertures.len() as u32 {
                    let row = si.door(&doors, a);
                    if row.by_sensor && row.sensor_last < k && k - row.sensor_last > u64::from(row.sensor_delay) {
                        if row.target_open {
                            self.set_target(id, &si, &mut doors, &lifts, a, false, k, near);
                        }
                        let mut row = si.door(&doors, a);
                        row.by_sensor = false;
                        si.set_door(&mut doors, a, row);
                    }
                }
            }
            // The deferral re-checks, at this tick's end.
            for a in 0..si.interior.apertures.len() as u32 {
                let mut row = si.door(&doors, a);
                if row.deferred && !self.doorway_occupied(id, &si, &lifts, a, k, near) {
                    si.release_deferral(a, &mut row, k);
                    si.set_door(&mut doors, a, row);
                }
            }
            // The settling write.
            for a in 0..si.interior.apertures.len() as u32 {
                let mut row = si.door(&doors, a);
                si.settle(a, &mut row, k);
                si.set_door(&mut doors, a, row);
            }
            // The activation check (§4.5, finding r11-3): a walker within `r − 0.5 mm` of a triangle newly in force for
            // this tick is counted once in `walk_overlaps`; no walker is moved.
            for a in 0..si.interior.apertures.len() as u32 {
                let was = si.collision_open(a, &si.door(&before, a), k);
                let now = si.collision_open(a, &si.door(&doors, a), k);
                if was != now {
                    for w in self.walkers_meeting(id, &si, &lifts, a, now, 0.5, k, false, near) {
                        if self.walk_tick.overlapped.insert(w) {
                            self.walk_counts.overlaps = self.walk_counts.overlaps.saturating_add(1);
                        }
                    }
                }
            }
            self.put_rows(id, doors, lifts);
        }
    }
}

/// A lift as published (§7.4): its row, its carriage offset at the tick and its queue's stops.
#[derive(Clone, Debug)]
pub struct LiftView {
    pub ship: PersistId,
    pub generation: u32,
    pub lift: u32,
    pub row: crate::aboard::LiftRow,
    pub offset: i64,
    pub queue: Vec<u8>,
}
/// An aperture row that differs from its initial row, as published (§7.4).
#[derive(Clone, Copy, Debug)]
pub struct ApertureView {
    pub ship: PersistId,
    pub generation: u32,
    pub aperture: u32,
    pub row: crate::aboard::DoorRow,
    pub collision_open: bool,
    pub lift_bound: bool,
}

impl<M: FlightModel> World<M> {
    /// Every lift of every live ship and every aperture row that differs from its initial row, ship then ordinal order,
    /// at tick `k`: each published field stored state or a pure function of it.
    pub fn interior_views(&self, k: u64) -> (Vec<LiftView>, Vec<ApertureView>) {
        let (mut lifts, mut apertures) = (Vec::new(), Vec::new());
        for (id, e) in self.exec.states() {
            let Some(part) = &e.ship else { continue };
            let si = self.ship_interior(e.content);
            for l in 0..si.interior.lifts.len() as u32 {
                let row = si.lift(&part.lifts, l);
                let offset = Self::carriage_offset(&si, l, &row, k);
                let queue = row.queue.iter().map(|q| q.stop).collect();
                lifts.push(LiftView { ship: *id, generation: e.generation, lift: l, row, offset, queue });
            }
            for (&a, row) in &part.apertures {
                apertures.push(ApertureView {
                    ship: *id,
                    generation: e.generation,
                    aperture: a,
                    row: *row,
                    collision_open: si.collision_open(a, row, k),
                    lift_bound: si.lift_of[a as usize].is_some(),
                });
            }
        }
        (lifts, apertures)
    }
}
