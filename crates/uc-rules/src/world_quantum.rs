//! The quantum drive's stages in the world (WP-F6 §4–§8, `docs/work-packages/WP-F6-quantum-leg.md`):
//! - **stage 1**: `UC_QUANTUM` orders (§4.2–§4.4): Spool, Unspool, Target, ClearTarget, Engage (the departure, §7.1)
//!   and Abort (§6.6), each refusal tagged with its code; an `index = 0` Abort drops out at once and settles the ship
//!   for the rest of the tick;
//! - **stage 3q**: the cooldown, the spool and calibration with its stored sample (§5), per ship not in Transit;
//! - **stage 4q**: the leg's tick (§6.5): progress along the route, never through cells;
//! - **stage 6**: the arrival into the deepest containing body grid below the destination (§7.2), or the drop-out;
//! - **restore** (§8.2): every quantum field well-formed and closed under stepping, by execution's own predicates.
//!
//! Every "positions only" carry is F3's walk of a point (§5.2, review r13): `up_position` with the range checked after
//! each upward link, then `down_candidate`; only the departure and the arrival carry motion.
use super::*;
use crate::flight::{Actuation, num::{I256, div_half_away}};
use crate::position::PER_UM;
use crate::quantum;
use crate::quantum::{
    Action, Code as QCode, Destination, Drive, Event, Events, Leg, Phase, Profile, QuantumState, Refusal, Sample,
    geometry as geo,
    plan::{Ops, Plan},
    state::{SAMPLE_DELAY, SAMPLE_OBSTRUCTED, SAMPLE_UNAVAILABLE},
};

/// What the calibration measures toward a destination (§5.2): in the route frame `F`, the ship's position `p_F`, the
/// marker `M`, the ship's orientation composed up, the angle and the requirement; and refusal 7's test.
struct Measure {
    route: u32,
    p_f: Exact,
    marker: Exact,
    q_f: Quat,
    aim: geo::Aim,
    requirement: u64,
    obstructed: bool,
}

/// A checked departure (§7.1), computed before anything is committed.
struct Departure {
    route: u32,
    carried: Option<(Motion, Committable)>,
    start: Exact,
    held: Quat,
    delta: Exact,
    plan: Plan,
    v0: i128,
}

/// What `UcQuantum` publishes for one ship (§8.1): a function of the stored state and the content.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct QuantumView {
    pub state: u32,
    pub phase: u32,
    pub destination: u32,
    pub flags: u32,
    pub spool: u32,
    pub spool_ticks: u32,
    pub calibration_ppm: u32,
    pub route_frame: u32,
    pub departure_tick: u64,
    pub arrival_tick: u64,
    pub cooldown_end: u64,
    pub travelled_mm: i64,
    pub length_mm: i64,
    pub speed_mm_s: i64,
}

/// The plan a leg stores, rebuilt from its fields (§8.2: the plan is a function of `v0`, `length` and the profile; the
/// stored `(n1, n2, h, c, t)` are checked equal on restore).
pub(crate) fn leg_plan(p: &Profile, leg: &Leg) -> Plan {
    let law = p.law();
    let ramp = law.ramp(i128::from(leg.v0), u64::from(leg.n1), u64::from(leg.n2));
    Plan { ramp, h: leg.h, c: leg.c, t: leg.t, length: leg.length, ramp_distance: (leg.t - i128::from(leg.c) * law.d_v) / 2 }
}

/// The exit velocity `eᵢ = round_half_away(v₀ Δᵢ ÷ L)` in the route frame (row F6-8).
fn exit_velocity(leg: &Leg) -> [i128; 3] {
    leg.delta.map(|d| div_half_away(i128::from(leg.v0) * d, leg.length))
}

fn sub(a: Exact, b: Exact) -> Exact {
    std::array::from_fn(|i| a[i] - b[i])
}

impl<M: FlightModel> World<M> {
    /// Whether nothing may move this incarnation this tick (§6.6, §7.3): a ship in Transit, or one settled in stage 1.
    /// WP-F8 §2.3: a walker too — `UC_THRUST` and `UC_REFRAME` naming one are `DENIED` (its moves are the motor's).
    pub(super) fn immovable(&self, id: PersistId, e: &Entity) -> bool {
        e.walker.is_some()
            || e.ship.as_ref().is_some_and(|s| s.quantum.in_transit()) || self.settled.1.contains(&(id, e.generation))
    }

    /// The lowest common ancestor of two frames (the frame F4's carry turns at).
    fn common_ancestor(&self, a: u32, b: u32) -> Option<u32> {
        let up = self.chain(a)?;
        let down = self.chain(b)?;
        Some(down.iter().copied().find(|f| up.contains(f)).unwrap_or(ROOT))
    }

    /// F3's walk of a point from frame `from` to frame `to` (§5.2): up to the common ancestor, the admitted range checked
    /// after each upward link, then down by [`Link::down_candidate`]; `None` where any step leaves the range.
    fn walk_point(&self, from: u32, pos: Exact, to: u32, spins: &Spins) -> Option<Exact> {
        Counters::bump(&self.counters.carries);
        if !position::in_range(pos) {
            return None;
        }
        let up = self.chain(from)?;
        let down = self.chain(to)?;
        let common = down.iter().copied().find(|f| up.contains(f)).unwrap_or(ROOT);
        let mut p = pos;
        for &f in up.iter().take_while(|&&f| f != common) {
            p = self.link(f, spins)?.up_position(p).filter(|q| position::in_range(*q))?;
        }
        let below: Vec<u32> = down.iter().copied().take_while(|&f| f != common).collect();
        for &f in below.iter().rev() {
            p = self.link(f, spins)?.down_candidate(p)?.pos;
        }
        Some(p)
    }

    /// An orientation composed up from `from` to its ancestor `to`, as a reframe composes it (F4 row 9).
    fn compose_up(&self, from: u32, q: Quat, to: u32, spins: &Spins) -> Option<Quat> {
        let mut q = q;
        for f in self.chain(from)?.into_iter().take_while(|&f| f != to) {
            if let Some(lq) = self.link(f, spins)?.quat() {
                q = lq.compose(q);
            }
        }
        Some(q)
    }

    /// The nearest body frame on `frame`'s chain, the frame itself included.
    fn nearest_body(&self, frame: u32) -> Option<u32> {
        self.chain(frame)?.into_iter().find(|&f| self.content.body(f).is_some())
    }

    /// Refusal 7's test (§4.4 "The plumbing"): strictly inside the sphere about the nearest body ancestor's origin with
    /// the largest obstruction radius among that body's destinations; `None` when the position cannot be walked up to
    /// it. No body ancestor, no destination on it, or a radius of 0: outside.
    fn within_obstruction(&self, frame: u32, pos: Exact, spins: &Spins) -> Option<bool> {
        let Some(body) = self.nearest_body(frame) else { return Some(false) };
        let r = self.content.destinations().iter().filter(|d| d.frame == body).map(|d| d.obstruction_um).max();
        let r = i128::from(r.unwrap_or(0)) * PER_UM;
        if r == 0 {
            return Some(false);
        }
        let p = self.walk_point(frame, pos, body, spins)?;
        Counters::bump(&self.counters.contains);
        Some(p.iter().all(|c| c.abs() < r) && p.iter().map(|c| c * c).sum::<i128>() < r * r)
    }

    /// Whether `frame` or an ancestor is an `Interior` content frame (refusal 8).
    fn enclosed(&self, frame: u32) -> bool {
        self.chain(frame).unwrap_or_default().into_iter().any(|f| {
            self.content.frame(f).is_some_and(|c| c.kind == Some(uc_pack::world::FrameKind::Interior))
        })
    }

    /// §6.1's fixed-marker rule: on the path from `route` (exclusive) down to the destination's frame (inclusive) no
    /// frame spins, or exactly one does and it is the destination's own frame with its marker at the origin.
    fn marker_fixed(&self, route: u32, d: &Destination) -> bool {
        let Some(chain) = self.chain(d.frame) else { return false };
        let spinning: Vec<u32> = chain
            .into_iter()
            .take_while(|&f| f != route)
            .filter(|&f| self.content.body(f).is_some_and(|b| b.period_ms != 0))
            .collect();
        spinning.is_empty() || (spinning == [d.frame] && d.marker == [0; 3])
    }

    /// The calibration's measurement toward `d` from a pose (§5.2), in the route frame the departure would use;
    /// `None` when a carry fails (the sample is unavailable; Engage is refused 20).
    fn measure(&self, frame: u32, pos: Exact, q: Quat, d: &Destination, drive: &Drive, spins: &Spins) -> Option<Measure> {
        let route = self.common_ancestor(frame, d.frame)?;
        let p_f = self.walk_point(frame, pos, route, spins)?;
        let marker = self.walk_point(d.frame, d.marker, route, spins)?;
        let obstructed = self.within_obstruction(frame, pos, spins)?;
        let q_f = self.compose_up(frame, q, route, spins)?;
        let m = q_f.matrix();
        let aim = geo::aim([m.0[0][0], m.0[1][0], m.0[2][0]], &sub(marker, p_f));
        let p = &drive.normal;
        let requirement = geo::requirement(&aim, drive.jump_range_bits, p.min_ppm, p.max_ppm);
        Some(Measure { route, p_f, marker, q_f, aim, requirement, obstructed })
    }

    /// Every destination's obstruction sphere (§6.2) carried into `route` at `spins` and rounded to µm, with its
    /// radius in µm. A centre the walk cannot carry lies beyond the admitted range of `route`, so it can touch no route
    /// there and is left out (as the relevance filter would discard it).
    fn spheres(&self, route: u32, spins: &Spins) -> Vec<(Exact, [i128; 3], i128)> {
        self.content
            .destinations()
            .iter()
            .filter(|o| o.obstruction_um > 0)
            .filter_map(|o| {
                let at = if self.content.body(o.frame).is_some() { [0; 3] } else { o.marker };
                let c = self.walk_point(o.frame, at, route, spins)?;
                Some((c, geo::to_um(&c), i128::from(o.obstruction_um)))
            })
            .collect()
    }

    /// §9's coordinate cap and §6.2's predicate for a route `[start, a]` with marker `m` in `route` at `spins`: `Err(13)`
    /// past the cap, `Err(12)` when obstructed. The spheres too far from the segment's box are discarded first. The cap
    /// is decided on the exact s-unit coordinates of `S`, `M`, `A` and each relevant centre (code review r4, finding 1:
    /// a coordinate one s-unit beyond it rounds back to it in µm); relevance and obstruction use the rounded µm points.
    fn route_clear(&self, route: u32, start: Exact, m: Exact, a: Exact, spins: &Spins) -> Result<(), Refusal> {
        let cap = quantum::COORD_MAX_UM * PER_UM;
        let capped = |p: &Exact| p.iter().all(|c| c.abs() <= cap);
        if !(capped(&start) && capped(&m) && capped(&a)) {
            return Err(Refusal::RouteBounds);
        }
        let (s_um, a_um) = (geo::to_um(&start), geo::to_um(&a));
        let relevant: Vec<_> =
            self.spheres(route, spins).into_iter().filter(|(_, c, r)| geo::relevant(&s_um, &a_um, c, *r)).collect();
        if relevant.iter().any(|(exact, _, _)| !capped(exact)) {
            return Err(Refusal::RouteBounds);
        }
        if relevant.iter().any(|(_, c, r)| geo::obstructs(&s_um, &a_um, c, *r)) {
            return Err(Refusal::Obstructed);
        }
        Ok(())
    }

    /// The plan's bounds at a departure tick `k0` (§9): the progress product and the last tick of the leg and its cooldown.
    fn plan_bounds(plan: &Plan, delta: &Exact, k0: u64, p: &Profile) -> Result<(), Refusal> {
        let max = delta.iter().map(|c| c.unsigned_abs()).max().unwrap_or(0);
        match max.checked_mul((plan.w_max() + 1) as u128) {
            Some(x) if x <= quantum::PROGRESS_MAX => {}
            _ => return Err(Refusal::RouteBounds),
        }
        if u128::from(k0) + u128::from(plan.n()) - 1 + u128::from(p.ticks.cool) >= 1 << 64 {
            return Err(Refusal::RouteBounds);
        }
        Ok(())
    }

    /// Stage 1: one `UC_QUANTUM` order (§4.2–§4.4). F1's lookup first (generic `DENIED`/`STALE`, result 0), then the
    /// pilot fence (`STALE`), then the action's checks in §4.4's order; a refusal is `DENIED` with its tagged code and
    /// changes nothing.
    pub(super) fn quantum_order(
        &mut self,
        s: Incarnation,
        pilot: u64,
        epoch: u64,
        action: Action,
        destination: u32,
        tick: u64,
    ) -> Outcome {
        let (generation, part) = match self.ship(s) {
            Ok(v) => v,
            Err(o) => return o,
        };
        let id = s.entity;
        if pilot == 0 || part.pilot.holder == 0 || (pilot, epoch) != (part.pilot.holder, part.pilot.epoch) {
            return Outcome::of(Code::Stale, id, generation);
        }
        let e = self.exec.states()[&id].clone();
        let Some(drive) = self.content.quantum(e.content).copied() else {
            return Outcome::of(Code::Denied, id, generation);
        };
        let ev = |code| Event { entity: id, generation, code };
        let refuse = |r: Refusal| Outcome { result: r.result(), ..Outcome::of(Code::Denied, id, generation) };
        let mut q = part.quantum;
        let mut events = Events::default();
        let gate = |q: &QuantumState| match q.phase {
            Phase::Transit => Some(Refusal::InTransit),
            Phase::Cooldown => Some(Refusal::InCooldown),
            _ => None,
        };
        let mut lose = |q: &mut QuantumState| {
            if q.calibration != 0 {
                events.push(ev(QCode::CalibrationLost));
            }
            q.calibration = 0;
        };
        match action {
            Action::Engage => return self.engage(id, &e, &drive, tick),
            Action::Abort => return self.abort(id, &e, &drive, tick),
            Action::Spool => {
                if let Some(r) = gate(&q) {
                    return refuse(r);
                }
                if q.phase != Phase::Idle {
                    return refuse(Refusal::WrongSpoolState);
                }
                q.phase = Phase::Spooling;
                q.spool = 0;
            }
            Action::Unspool => {
                if let Some(r) = gate(&q) {
                    return refuse(r);
                }
                if !matches!(q.phase, Phase::Spooling | Phase::Spooled) {
                    return refuse(Refusal::WrongSpoolState);
                }
                q.phase = Phase::Idle;
                q.spool = 0;
                lose(&mut q);
            }
            Action::Target => {
                if let Some(r) = gate(&q) {
                    return refuse(r);
                }
                if destination as usize >= self.content.destinations().len() {
                    return refuse(Refusal::UnknownDestination);
                }
                q.target = destination + 1;
                q.target_tick = tick;
                lose(&mut q);
            }
            Action::ClearTarget => {
                if let Some(r) = gate(&q) {
                    return refuse(r);
                }
                q.target = 0;
                q.target_tick = 0;
                q.sample = Sample::default();
                lose(&mut q);
            }
        }
        self.exec.update(id, |e| e.ship.as_mut().expect("a ship").quantum = q);
        Outcome { events, ..Outcome::of(Code::Applied, id, generation) }
    }

    /// Engage's checks in §4.4's order, computed against the state the previous command left, nothing committed.
    fn departure(&self, e: &Entity, drive: &Drive, tick: u64) -> Result<Departure, Refusal> {
        let q = &e.ship.as_ref().expect("a ship").quantum;
        match q.phase {
            Phase::Transit => return Err(Refusal::InTransit),
            Phase::Cooldown => return Err(Refusal::InCooldown),
            Phase::Spooled => {}
            _ => return Err(Refusal::NotSpooled),
        }
        if q.target == 0 {
            return Err(Refusal::NoTarget);
        }
        let d = &self.content.destinations()[(q.target - 1) as usize];
        if d.on_parent_surface {
            return Err(Refusal::UnsupportedDestination);
        }
        let spins = self.spins(tick.saturating_sub(1));
        let m = self.measure(e.frame, e.pos, e.orientation, d, drive, &spins).ok_or(Refusal::Unreachable)?;
        let p = &drive.normal;
        if q.calibration < m.requirement {
            return Err(Refusal::NotCalibrated);
        }
        if i64::from(m.aim.cos_ppm) < p.c_process {
            return Err(Refusal::NotAligned);
        }
        if matches!(self.registry.frames.get(&e.frame).map(|f| f.kind), Some(FrameKind::Ship { .. })) {
            return Err(Refusal::Docked);
        }
        if self.enclosed(e.frame) {
            return Err(Refusal::Enclosed);
        }
        if m.obstructed {
            return Err(Refusal::WithinObstruction);
        }
        if !self.marker_fixed(m.route, d) {
            return Err(Refusal::UnsupportedDestination);
        }
        let route = m.route;
        let carried = if e.frame == route {
            None
        } else {
            if !self.may_move(e, route) {
                return Err(Refusal::Reframe);
            }
            let mo = self.carry(motion_of(e), e.frame, route, &spins).ok_or(Refusal::Reframe)?;
            let c = self.committable(e, mo).ok_or(Refusal::Reframe)?;
            Some((mo, c))
        };
        let (start, held) = carried.map_or((e.pos, e.orientation), |(mo, _)| (mo.pos, mo.q));
        let dm = sub(start, m.marker);
        if geo::within_radius(&dm, d.arrival_um) {
            return Err(Refusal::AtDestination);
        }
        if geo::beyond_range(&dm, drive.range2) {
            return Err(Refusal::BeyondRange);
        }
        let a = geo::arrival_point(m.marker, dm, d.arrival_um);
        // §9 (13), then §6.2 (12): the coordinate caps first, on the same relevant spheres.
        let clear = self.route_clear(route, start, m.marker, a, &spins);
        if clear == Err(Refusal::RouteBounds) {
            return Err(Refusal::RouteBounds);
        }
        let delta = sub(a, start);
        let length = geo::route_length(&delta);
        if length < quantum::LENGTH_MIN {
            return Err(Refusal::RouteBounds);
        }
        let law = p.law();
        let v0 = e.orientation.matrix().rotate_t(e.vel.map(i128::from))[0].clamp(0, law.e_v);
        let plan = Plan::new(&law, v0, length).map_err(|_| Refusal::RouteBounds)?;
        Self::plan_bounds(&plan, &delta, tick, p)?;
        clear?;
        Ok(Departure { route, carried, start, held, delta, plan, v0 })
    }

    /// Engage (§7.1): the checks, then the departure as one atomic change: the reframe into `F` (when the ship is not
    /// there), angular velocity 0, the orientation held, the actuation summary zero, Transit with the leg; `QT_DEPARTED`.
    fn engage(&mut self, id: PersistId, e: &Entity, drive: &Drive, tick: u64) -> Outcome {
        let generation = e.generation;
        let dep = match self.departure(e, drive, tick) {
            Ok(d) => d,
            Err(r) => return Outcome { result: r.result(), ..Outcome::of(Code::Denied, id, generation) },
        };
        if let Some((mo, c)) = dep.carried {
            self.apply_commit(id, dep.route, mo, c);
        }
        let q = e.ship.as_ref().expect("a ship").quantum;
        let plan = dep.plan;
        let leg = Leg {
            route_frame: dep.route,
            destination: q.target - 1,
            departure_tick: tick,
            start: dep.start,
            delta: dep.delta,
            length: plan.length,
            v0: dep.v0 as i64,
            n1: plan.ramp.n1 as u32,
            n2: plan.ramp.n2 as u32,
            h: plan.h,
            c: plan.c,
            t: plan.t,
            cut: 0,
            index: 0,
            w: 0,
            wb: 0,
            rem: [0; 3],
            origin_frame: e.frame,
            origin_pos: e.pos,
            origin_q: e.orientation,
        };
        self.exec.update(id, |s| {
            s.angular = [0; 3];
            s.orientation = dep.held;
            let ship = s.ship.as_mut().expect("a ship");
            ship.actuation = Actuation::default();
            ship.quantum = QuantumState { phase: Phase::Transit, leg: Some(leg), ..QuantumState::default() };
        });
        let mut events = Events::default();
        events.push(Event { entity: id, generation, code: QCode::Departed });
        Outcome { events, ..Outcome::of(Code::Applied, id, generation) }
    }

    /// Abort (§6.6): accepted in Transit, once, while the next tick is a ramp or cruise tick; the cut recorded against
    /// the original plan. At `index = 0` the cut leaves no tick: the drop-out at once, and the ship settled.
    fn abort(&mut self, id: PersistId, e: &Entity, drive: &Drive, tick: u64) -> Outcome {
        let generation = e.generation;
        let refuse = |r: Refusal| Outcome { result: r.result(), ..Outcome::of(Code::Denied, id, generation) };
        let q = e.ship.as_ref().expect("a ship").quantum;
        let Some(mut leg) = q.leg.filter(|_| q.phase == Phase::Transit) else {
            return refuse(Refusal::NotInTransit);
        };
        if leg.cut != 0 {
            return refuse(Refusal::AlreadyAborted);
        }
        let plan = leg_plan(&drive.normal, &leg);
        let i = u64::from(leg.index);
        if i >= u64::from(leg.h) + u64::from(leg.c) {
            return refuse(Refusal::Braking);
        }
        leg.cut = leg.index + 1;
        leg.wb = if i <= u64::from(leg.h) { leg.w } else { plan.ramp_distance };
        let mut events = Events::default();
        events.push(Event { entity: id, generation, code: QCode::Aborted });
        if plan.n_eff(leg.cut) == i {
            let t = drive.normal.abort_cooldown(plan.abort_speed(i));
            self.drop_out(id, &leg, tick, t);
            self.settled.1.insert((id, generation));
            events.push(Event { entity: id, generation, code: QCode::Dropped });
        } else {
            self.exec.update(id, |s| s.ship.as_mut().expect("a ship").quantum.leg = Some(leg));
        }
        Outcome { events, ..Outcome::of(Code::Applied, id, generation) }
    }

    /// A leg ends where the ship is, in the route frame (§6.6, §7.2 failure): the exit velocity, angular velocity 0,
    /// Cooldown for `cooldown` ticks.
    fn drop_out(&mut self, id: PersistId, leg: &Leg, tick: u64, cooldown: u64) {
        let exit = exit_velocity(leg).map(|v| v as i64);
        self.exec.update(id, |s| {
            s.vel = exit;
            s.angular = [0; 3];
            s.ship.as_mut().expect("a ship").quantum =
                QuantumState { phase: Phase::Cooldown, cooldown_end: tick + cooldown, ..QuantumState::default() };
        });
    }

    /// Stage 3q for one ship not in Transit (§5, §7.3): the cooldown step, the spool step, then the calibration step and
    /// its sample, from the stage-1 snapshot at `q(k − 1)`.
    pub(super) fn stage_3q(&mut self, id: PersistId, tick: u64, spins: &Spins, events: &mut Vec<Event>) {
        let e = &self.exec.states()[&id];
        let Some(drive) = self.content.quantum(e.content).copied() else { return };
        let p = drive.normal;
        let mut q = e.ship.as_ref().expect("a ship").quantum;
        let ev = |code| Event { entity: id, generation: e.generation, code };
        if q.phase == Phase::Cooldown && tick >= q.cooldown_end {
            q.phase = Phase::Idle;
            q.cooldown_end = 0;
            events.push(ev(QCode::Ready));
        }
        if q.phase == Phase::Spooling {
            q.spool += 1;
            if u64::from(q.spool) == p.ticks.spool {
                q.phase = Phase::Spooled;
                events.push(ev(QCode::Spooled));
            }
        }
        if q.target != 0 && matches!(q.phase, Phase::Idle | Phase::Spooling | Phase::Spooled) {
            let delay = tick - q.target_tick >= p.ticks.delay;
            let d = &self.content.destinations()[(q.target - 1) as usize];
            let mut flags = if delay { SAMPLE_DELAY } else { 0 };
            match self.measure(e.frame, e.pos, e.orientation, d, &drive, spins) {
                None => {
                    flags |= SAMPLE_UNAVAILABLE;
                    q.sample = Sample { requirement: 0, cos_ppm: 0, flags };
                }
                Some(m) => {
                    if m.obstructed {
                        flags |= SAMPLE_OBSTRUCTED;
                    }
                    q.sample = Sample { requirement: m.requirement, cos_ppm: m.aim.cos_ppm, flags };
                    if matches!(q.phase, Phase::Spooling | Phase::Spooled) && delay && !m.obstructed {
                        let cos = i64::from(m.aim.cos_ppm);
                        if cos >= p.c_process {
                            let before = q.calibration;
                            q.calibration = (q.calibration + p.step(cos)).min(m.requirement);
                            if before < m.requirement && q.calibration >= m.requirement {
                                events.push(ev(QCode::Calibrated));
                            }
                        } else if cos < p.c_warning {
                            if q.calibration != 0 {
                                events.push(ev(QCode::CalibrationLost));
                            }
                            q.calibration = 0;
                        }
                    }
                }
            }
        } else {
            q.sample = Sample::default();
        }
        self.exec.update(id, |e| e.ship.as_mut().expect("a ship").quantum = q);
    }

    /// Stage 4q (§6.5): one tick of the leg. Only the effective plan's displacement, the per-axis progress with its
    /// exact remainder and the velocity along the line: no sample, walk, link, carry, containment or crossing.
    pub(super) fn stage_4q(&mut self, id: PersistId) {
        let e = &self.exec.states()[&id];
        let Some(drive) = self.content.quantum(e.content) else { return };
        let mut leg = e.ship.as_ref().expect("a ship").quantum.leg.expect("a leg in Transit");
        let plan = leg_plan(&drive.normal, &leg);
        let mut ops = Ops::default();
        let (u, w, wb) = plan.advance(leg.cut, u64::from(leg.index), leg.w, leg.wb, &mut ops);
        let mut pos = e.pos;
        let mut vel = [0i64; 3];
        for i in 0..3 {
            let t = leg.delta[i] * u + leg.rem[i];
            pos[i] += t.div_euclid(leg.length);
            leg.rem[i] = t.rem_euclid(leg.length);
            vel[i] = div_half_away(leg.delta[i] * u, leg.length) as i64;
        }
        ops.progress += 1;
        leg.index += 1;
        leg.w = w;
        leg.wb = wb;
        self.exec.update(id, |s| {
            s.pos = pos;
            s.vel = vel;
            s.angular = [0; 3];
            let ship = s.ship.as_mut().expect("a ship");
            ship.actuation = Actuation::default();
            ship.quantum.leg = Some(leg);
        });
        let c = &self.counters;
        c.speeds.fetch_add(ops.speeds, std::sync::atomic::Ordering::Relaxed);
        c.divisions.fetch_add(ops.divisions, std::sync::atomic::Ordering::Relaxed);
        c.progress.fetch_add(ops.progress, std::sync::atomic::Ordering::Relaxed);
    }

    /// Stage 6 for a ship in Transit (§7.2, §6.6): on the leg's last tick, the drop-out of a cut leg, or the arrival:
    /// one frame change from `F` down to the deepest body grid below the destination that contains the endpoint, at
    /// `q(k)`, or a refused arrival. Nothing on the other ticks.
    pub(super) fn stage_6q(&mut self, id: PersistId, tick: u64, spins: &Spins, events: &mut Vec<Event>) {
        let e = self.exec.states()[&id].clone();
        let Some(drive) = self.content.quantum(e.content).copied() else { return };
        let leg = e.ship.as_ref().expect("a ship").quantum.leg.expect("a leg in Transit");
        let plan = leg_plan(&drive.normal, &leg);
        if u64::from(leg.index) < plan.n_eff(leg.cut) {
            return;
        }
        let ev = |code| Event { entity: id, generation: e.generation, code };
        if leg.cut != 0 {
            // u_abort = d(cut − 1), in constant time from the retained `w = Wc(cut − 1)` (code review r2, finding 1).
            let mut ops = Ops::default();
            let u = plan.abort_speed_from(u64::from(leg.cut - 1), leg.w, &mut ops);
            self.counters.speeds.fetch_add(ops.speeds, std::sync::atomic::Ordering::Relaxed);
            self.counters.divisions.fetch_add(ops.divisions, std::sync::atomic::Ordering::Relaxed);
            let t = drive.normal.abort_cooldown(u);
            self.drop_out(id, &leg, tick, t);
            events.push(ev(QCode::Dropped));
            return;
        }
        let cool = drive.normal.ticks.cool;
        let exit = exit_velocity(&leg);
        let arrived = self.arrival(&e, &leg, exit, spins).and_then(|(g, m)| {
            if g == leg.route_frame {
                return Some(None);
            }
            if !self.may_move(&e, g) {
                return None;
            }
            self.committable(&e, m).map(|c| Some((g, m, c)))
        });
        match arrived {
            Some(commit) => {
                if let Some((g, m, c)) = commit {
                    self.apply_commit(id, g, m, c);
                } else {
                    self.exec.update(id, |s| s.vel = exit.map(|v| v as i64));
                }
                self.exec.update(id, |s| {
                    s.angular = [0; 3];
                    s.ship.as_mut().expect("a ship").quantum =
                        QuantumState { phase: Phase::Cooldown, cooldown_end: tick + cool, ..QuantumState::default() };
                });
                events.push(ev(QCode::Arrived));
            }
            None => {
                self.drop_out(id, &leg, tick, cool);
                events.push(ev(QCode::Dropped));
            }
        }
    }

    /// One link down for the arrival (row F6-9): the position by `down_candidate`, the orientation composed with the
    /// link's conjugate, the velocity rotated with `rotate_t` and no rate term, angular velocity 0.
    fn descend(&self, m: Motion, to: u32, spins: &Spins) -> Option<Motion> {
        let link = self.link(to, spins)?;
        let c = link.down_candidate(m.pos)?;
        let q = link.quat().map_or(m.q, |lq| lq.conjugate().compose(m.q));
        Some(Motion { pos: c.pos, vel: link.rotate_down(m.vel), q, w: [0; 3] })
    }

    /// The arrival's carry (§7.2) from the route frame down to the destination's frame, every body grid on the path
    /// checked on the carried position, then F5's entry loop below it; the final containing frame `G` and the motion
    /// there. `None` for a refused carry or a failed grid check.
    fn arrival(&self, e: &Entity, leg: &Leg, exit: [i128; 3], spins: &Spins) -> Option<(u32, Motion)> {
        let d = &self.content.destinations()[leg.destination as usize];
        let mut m = Motion { pos: e.pos, vel: exit, q: e.orientation, w: [0; 3] };
        let path: Vec<u32> = self.chain(d.frame)?.into_iter().take_while(|&f| f != leg.route_frame).collect();
        let mut frame = leg.route_frame;
        for &to in path.iter().rev() {
            m = self.descend(m, to, spins)?;
            if let Some(b) = self.content.body(to) {
                Counters::bump(&self.counters.contains);
                if !contains(Extent::Sphere(b.grid_radius()), m.pos) {
                    return None;
                }
            }
            frame = to;
        }
        for _ in 0..=limits::DEPTH {
            let into = self.content.child_bodies(frame).iter().copied().find(|&b| {
                let rule = self.content.body(b).expect("a child body");
                Counters::bump(&self.counters.contains);
                self.link(b, spins)
                    .and_then(|l| l.down_candidate(m.pos))
                    .is_some_and(|c| contains(Extent::Sphere(rule.grid_radius()), c.pos))
            });
            let Some(b) = into else { break };
            m = self.descend(m, b, spins)?;
            frame = b;
        }
        Some((frame, m))
    }

    /// The `UcQuantum` view of a ship (§8.1), from its stored state and the content; `None` for a body.
    pub fn quantum_view(&self, e: &Entity) -> Option<QuantumView> {
        let ship = e.ship.as_ref()?;
        let drive = self.content.quantum(e.content)?;
        let p = &drive.normal;
        let q = &ship.quantum;
        let mut v = QuantumView { state: q.phase.code(), spool_ticks: p.ticks.spool as u32, ..Default::default() };
        if let Some(leg) = q.leg.filter(|_| q.phase == Phase::Transit) {
            let plan = leg_plan(p, &leg);
            let mut ops = Ops::default();
            let index = u64::from(leg.index);
            v.phase = if index == 0 { 0 } else { plan.phase(leg.cut, index) };
            v.destination = leg.destination + 1;
            v.flags = if leg.cut != 0 { 1 << 5 } else { 0 };
            v.route_frame = leg.route_frame;
            v.departure_tick = leg.departure_tick;
            v.arrival_tick = leg.departure_tick + plan.n_eff(leg.cut) - 1;
            let travelled = plan.travelled(leg.cut, index, leg.w, leg.wb, &mut ops);
            v.travelled_mm = travelled.div_euclid(position::PER_MM) as i64;
            v.length_mm = leg.length.div_euclid(position::PER_MM) as i64;
            if index >= 1 {
                let u = plan.last(leg.cut, index, leg.w, leg.wb, &mut ops);
                v.speed_mm_s = div_half_away(u, i128::from(position::V_PER_MM_S)) as i64;
            }
            return Some(v);
        }
        v.destination = q.target;
        v.spool = q.spool;
        v.cooldown_end = q.cooldown_end;
        let s = q.sample;
        if s.flags & SAMPLE_UNAVAILABLE != 0 {
            v.flags |= 1 << 6;
        }
        if s.requirement >= 1 {
            let cos = i64::from(s.cos_ppm);
            v.flags |= u32::from(q.calibration >= s.requirement)
                | u32::from(cos >= p.c_process) << 1
                | u32::from(cos >= p.c_warning) << 2
                | u32::from(s.flags & SAMPLE_DELAY != 0) << 3
                | u32::from(s.flags & SAMPLE_OBSTRUCTED != 0) << 4;
            v.calibration_ppm =
                (1_000_000u128 * u128::from(q.calibration) / u128::from(s.requirement)).min(1_000_000) as u32;
        }
        Some(v)
    }

    /// Restore's quantum checks for one ship (§8.2), as the state at the end of tick `k`: representation first, then
    /// recomputation, then comparison; every predicate that mirrors an execution rule is that rule's own expression.
    pub(super) fn validate_quantum(&self, id: PersistId, e: &Entity, k: u64) -> Result<(), &'static str> {
        let ship = e.ship.as_ref().expect("a ship");
        let q = &ship.quantum;
        let dests = self.content.destinations();
        // The created state while the pilot epoch is 0 (no order can have applied).
        if ship.pilot.epoch == 0 && !q.is_created() {
            return Err("a quantum state without a pilot epoch");
        }
        if q.is_created() {
            return Ok(());
        }
        let drive = self.content.quantum(e.content).ok_or("a quantum state without a drive")?;
        let p = &drive.normal;
        let t = &p.ticks;
        if q.leg.is_some() != (q.phase == Phase::Transit) {
            return Err("a leg outside Transit");
        }
        if q.target as usize > dests.len() || q.target_tick > k || (q.target_tick == 0) != (q.target == 0) {
            return Err("quantum target");
        }
        if q.calibration > p.max_ppm as u64 {
            return Err("calibration above the maximum requirement");
        }
        match q.phase {
            Phase::Transit | Phase::Cooldown => {
                if q.target != 0 || q.calibration != 0 || q.spool != 0 || q.sample != Sample::default() {
                    return Err("target, calibration, spool or sample in Transit or Cooldown");
                }
            }
            _ => {}
        }
        match q.phase {
            Phase::Transit => return self.validate_leg(id, e, k, drive),
            Phase::Cooldown => return self.validate_cooldown(q, k, drive),
            _ => {}
        }
        if q.cooldown_end != 0 {
            return Err("cooldown_end outside Cooldown");
        }
        // The spool, bounded by the time it takes.
        let spool = u64::from(q.spool);
        let ok = match q.phase {
            Phase::Idle => spool == 0,
            Phase::Spooling => (1..t.spool).contains(&spool) && spool <= k,
            _ => spool == t.spool && k >= t.spool,
        };
        if !ok {
            return Err("spool");
        }
        // The sample.
        let s = q.sample;
        if q.target == 0 {
            if s != Sample::default() || q.calibration != 0 {
                return Err("a sample or calibration without a target");
            }
            return Ok(());
        }
        let delay = k - q.target_tick >= t.delay;
        if s.flags & !7 != 0 || (s.flags & SAMPLE_DELAY != 0) != delay {
            return Err("sample flags");
        }
        let unavailable = s.flags & SAMPLE_UNAVAILABLE != 0;
        if unavailable {
            if s.requirement != 0 || s.cos_ppm != 0 || s.flags & SAMPLE_OBSTRUCTED != 0 {
                return Err("an unavailable sample's values");
            }
        } else if !(p.min_ppm as u64..=p.max_ppm as u64).contains(&s.requirement) || s.cos_ppm.unsigned_abs() > 1_000_000 {
            return Err("sample range");
        }
        // Calibration that could not have happened yet, and what this tick's sample decided.
        if q.phase == Phase::Idle || !delay {
            return if q.calibration == 0 { Ok(()) } else { Err("calibration before it could run") };
        }
        let after = k - q.target_tick - t.delay + 1;
        let n = if q.phase == Phase::Spooling { spool.min(after) } else { after };
        let cal = u128::from(q.calibration);
        let step_max = u128::from(t.step_max);
        if cal > u128::from(n) * step_max {
            return Err("calibration above what the ticks allow");
        }
        let before = u128::from(n - 1) * step_max;
        let eligible = !unavailable && s.flags & SAMPLE_OBSTRUCTED == 0;
        let cos = i64::from(s.cos_ppm);
        let req = u128::from(s.requirement);
        if eligible && cos < p.c_warning {
            if cal != 0 {
                return Err("progress kept beyond the warning angle");
            }
        } else if eligible && cos >= p.c_process {
            let step = u128::from(p.step(cos));
            if !(step.min(req) <= cal && cal <= (before + step).min(req)) {
                return Err("calibration against this tick's step");
            }
        } else if cal > before {
            return Err("calibration above the progress before a stall");
        }
        Ok(())
    }

    /// Restore's Cooldown checks (§8.2): `k ≥ k_min`, a destination the drive can reach, and the remaining cooldown
    /// bounded by what can have ended by `k` from the asset's own speeds.
    fn validate_cooldown(&self, q: &QuantumState, k: u64, drive: &Drive) -> Result<(), &'static str> {
        let p = &drive.normal;
        let t = &p.ticks;
        if q.cooldown_end <= k || k < t.k_min || q.spool != 0 {
            return Err("cooldown timing");
        }
        let reachable = self.content.destinations().iter().any(|d| {
            let r = (i128::from(d.arrival_um) * PER_UM) as u128;
            !d.on_parent_surface && drive.range2.is_none_or(|r2| r2 > crate::flight::num::U256::square(r))
        });
        if !reachable {
            return Err("a cooldown no destination can have produced");
        }
        let e = k - t.k_min;
        let bound = if e + 1 >= t.n_min {
            t.cool
        } else {
            let i_max = ((e + 1) / 2).min(t.top_e).max((e + 1).saturating_sub(t.top_e));
            let law = p.law();
            let u = if i_max == 0 {
                law.e_v
            } else {
                law.ramp_from(law.e_v).speed(i_max, &mut Ops::default()).min(law.d_v)
            };
            p.abort_cooldown(u)
        };
        if q.cooldown_end - k > bound {
            return Err("a cooldown longer than any leg can have left");
        }
        Ok(())
    }

    /// Restore's Transit checks (§8.2).
    fn validate_leg(&self, id: PersistId, e: &Entity, k: u64, drive: &Drive) -> Result<(), &'static str> {
        let ship = e.ship.as_ref().expect("a ship");
        let q = &ship.quantum;
        let leg = q.leg.expect("a leg");
        let p = &drive.normal;
        let t = &p.ticks;
        let law = p.law();
        let _ = id;
        // Representation, before any stored value is an operand.
        let d = self.content.destinations().get(leg.destination as usize).ok_or("leg destination")?;
        if d.on_parent_surface {
            return Err("a surface destination's leg");
        }
        if leg.origin_frame != ROOT && self.content.frame(leg.origin_frame).is_none() {
            return Err("origin frame");
        }
        if !self.registry.frames.contains_key(&leg.route_frame) {
            return Err("route frame");
        }
        if !(1..=k).contains(&leg.departure_tick) {
            return Err("departure tick");
        }
        if !position::in_range(leg.origin_pos) || !position::in_range(leg.start) {
            return Err("a departure position beyond the admitted range");
        }
        if !leg.origin_q.is_canonical() {
            return Err("origin orientation");
        }
        if !(0..=law.e_v).contains(&i128::from(leg.v0)) || leg.length < quantum::LENGTH_MIN || leg.cut > leg.index {
            return Err("leg v0, length or cut");
        }
        if q.cooldown_end != 0 || ship.actuation != Actuation::default() || e.angular != [0; 3] {
            return Err("cooldown, actuation or angular velocity in Transit");
        }
        // Identity: the route frame is the ship's frame and the lowest common ancestor of the origin and the
        // destination; the marker fixed in it; the epochs agree with the departure.
        let route = leg.route_frame;
        if e.frame != route || self.common_ancestor(leg.origin_frame, d.frame) != Some(route) || !self.marker_fixed(route, d)
        {
            return Err("route frame");
        }
        if leg.origin_frame != route && e.membership < 2 {
            return Err("epochs that never departed");
        }
        // The departure reproduced at q(departure_tick − 1): the carries (20), the requirement and angle in F (3's
        // requirement, 18), the frame tests (8, 9), the obstruction of the ship's position (7), the reframe's pose.
        let spins = self.queried_spins(leg.departure_tick - 1);
        let m = self
            .measure(leg.origin_frame, leg.origin_pos, leg.origin_q, d, drive, &spins)
            .ok_or("the departure's carries")?;
        if m.p_f != leg.start || m.q_f != e.orientation {
            return Err("the departure pose does not carry to the leg's start");
        }
        if i64::from(m.aim.cos_ppm) < p.c_process {
            return Err("a departure beyond the process angle");
        }
        if self.enclosed(leg.origin_frame) || m.obstructed {
            return Err("a departure enclosed or within an obstruction sphere");
        }
        if leg.origin_frame != route {
            let at_rest = Motion { pos: leg.origin_pos, vel: [0; 3], q: leg.origin_q, w: [0; 3] };
            let mo = self.carry(at_rest, leg.origin_frame, route, &spins).ok_or("the departure reframe")?;
            if mo.pos != leg.start || mo.q != e.orientation {
                return Err("the departure reframe does not give the leg's start");
            }
        }
        // Geometry: the radius, range, surface and obstruction refusals re-run; A, Δ and L recomputed.
        let dm = sub(leg.start, m.marker);
        if geo::within_radius(&dm, d.arrival_um) || geo::beyond_range(&dm, drive.range2) {
            return Err("a route within the arrival radius or beyond the range");
        }
        let a = geo::arrival_point(m.marker, dm, d.arrival_um);
        if sub(a, leg.start) != leg.delta || geo::route_length(&leg.delta) != leg.length {
            return Err("route delta or length");
        }
        self.route_clear(route, leg.start, m.marker, a, &spins).map_err(|_| "route bounds or obstruction")?;
        // The plan.
        let plan = Plan::new(&law, i128::from(leg.v0), leg.length).map_err(|_| "plan length")?;
        if (plan.ramp.n1, plan.ramp.n2, plan.h, plan.c, plan.t)
            != (u64::from(leg.n1), u64::from(leg.n2), leg.h, leg.c, leg.t)
        {
            return Err("plan");
        }
        Self::plan_bounds(&plan, &leg.delta, leg.departure_tick, p).map_err(|_| "plan bounds")?;
        // Timing: no earlier than the leg's own k_dep; the index is the ticks since departure.
        let k_dep = 1 + t.spool.max(t.delay + m.requirement.div_ceil(t.step_max));
        if leg.departure_tick < k_dep {
            return Err("a departure before its spool and calibration could finish");
        }
        let index = u64::from(leg.index);
        if index != k - leg.departure_tick + 1 {
            return Err("leg index");
        }
        if leg.cut != 0 && !(u64::from(leg.cut) - 1 < u64::from(leg.h) + u64::from(leg.c)) {
            return Err("a cut the Abort's predicate refuses");
        }
        if !(1..plan.n_eff(leg.cut)).contains(&index) {
            return Err("leg index beyond its end");
        }
        // Progress: the cursors, the remainder, the position by the exact invariant, the velocity of tick `index`.
        if (leg.w, leg.wb) != plan.cursors(leg.cut, index) {
            return Err("leg cursors");
        }
        let mut ops = Ops::default();
        let travelled = plan.travelled(leg.cut, index, leg.w, leg.wb, &mut ops);
        let u = plan.last(leg.cut, index, leg.w, leg.wb, &mut ops);
        for i in 0..3 {
            if !(0..leg.length).contains(&leg.rem[i]) {
                return Err("leg remainder");
            }
            let lhs = I256::mul(leg.length, e.pos[i] - leg.start[i]).add(I256::from_i128(leg.rem[i]));
            if lhs != I256::mul(leg.delta[i], travelled) {
                return Err("leg position");
            }
            if i128::from(e.vel[i]) != div_half_away(leg.delta[i] * u, leg.length) {
                return Err("leg velocity");
            }
        }
        Ok(())
    }
}
