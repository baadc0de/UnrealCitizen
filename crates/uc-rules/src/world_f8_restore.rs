//! WP-F8's restore checks (§2.4, §6.2, §6.3): every field of the walker part, the ships' sparse aperture and lift rows
//! and the global reserves, validated against the content at the checkpoint's tick `K`. Each refusal names what it
//! checked.
use super::*;
use crate::aboard::{ShipInterior, phase};
use crate::lift::{Plan, final_step_bound};
use crate::walk::input as winput;

impl<M: FlightModel> World<M> {
    pub(super) fn validate_f8(&self, k: u64) -> Result<(), &'static str> {
        let (mut apertures, mut lifts) = (0usize, 0usize);
        for (id, e) in self.exec.states() {
            if let Some(part) = &e.ship {
                let si = self.ship_interior(e.content);
                apertures += si.interior.apertures.len();
                lifts += si.interior.lifts.len();
                self.validate_doors(&si, part, k)?;
                self.validate_lifts(&si, part, k)?;
            }
            if e.walker.is_some() {
                self.validate_walker(*id, e, k)?;
            }
        }
        if apertures > crate::aboard::APERTURES_RESERVED || lifts > crate::aboard::LIFTS_RESERVED {
            return Err("the live ships' apertures or lifts exceed the global reserves (WP-F8 §2.4)");
        }
        Ok(())
    }

    fn validate_doors(&self, si: &ShipInterior, part: &ShipPart, k: u64) -> Result<(), &'static str> {
        let n = si.interior.apertures.len() as u32;
        for (&a, r) in &part.apertures {
            if a >= n {
                return Err("an aperture ordinal is out of range");
            }
            if *r == si.initial_door(a) {
                return Err("an aperture entry equals its initial row");
            }
            let row = si.row(a);
            if row.role != uc_pack::interior::role::DOOR {
                return Err("a gear or other aperture has a row");
            }
            if r.since > k || r.sensor_last > k {
                return Err("an aperture row's tick is in the future");
            }
            if r.settled && (r.credit != 0 || r.ccredit != 0) {
                return Err("a settled aperture row holds credits");
            }
            if r.deferred && (r.target_open || r.settled) {
                return Err("a deferred aperture row is open or settled");
            }
            if r.deferred && (r.credit > row.open_play_ticks || r.ccredit != row.open_ticks) {
                return Err("a deferred row's held progress is out of range");
            }
            if row.open_play_ticks == row.open_ticks && row.close_play_ticks == row.close_ticks && r.credit != r.ccredit {
                return Err("a door whose two clocks coincide has unequal credits");
            }
            if !r.settled && !r.deferred {
                let (play, completion) = si.ticks(a, r.target_open);
                if r.credit > play || r.ccredit > completion {
                    return Err("an unsettled row's credit exceeds its stroke");
                }
                let age = k - r.since;
                if !(age < u64::from(play - r.credit) || age < u64::from(completion - r.ccredit)) {
                    return Err("an unsettled row whose strokes are both done (it would have settled)");
                }
            }
            let bound = !si.sensors_of[a as usize].is_empty() && si.free_door(a);
            if bound {
                let delays: Vec<u32> = si.sensors_of[a as usize].iter().map(|&s| si.interior.sensors[s as usize].exit_delay_ticks).collect();
                let never = r.sensor_last == 0 && r.sensor_delay == 0;
                if !never && !delays.contains(&r.sensor_delay) {
                    return Err("an aperture's sensor delay is not one of its sensors'");
                }
                if r.by_sensor && k - r.sensor_last > u64::from(r.sensor_delay) {
                    return Err("a sensor-opened door past its window");
                }
            } else if r.by_sensor || r.sensor_last != 0 || r.sensor_delay != 0 {
                return Err("sensor fields on an aperture no sensor binds");
            }
            if si.lift_of[a as usize].is_some() && r.locked {
                return Err("a lift-bound aperture is locked");
            }
            if r.target_open != si.initial_open[a as usize] && !si.playable(a, r.target_open) {
                return Err("a target names an end the door cannot play");
            }
        }
        Ok(())
    }

    fn validate_lifts(&self, si: &ShipInterior, part: &ShipPart, k: u64) -> Result<(), &'static str> {
        let n = si.interior.lifts.len() as u32;
        for (&l, r) in &part.lifts {
            if l >= n {
                return Err("a lift ordinal is out of range");
            }
            if *r == si.initial_lift(l) {
                return Err("a lift entry equals its initial row");
            }
            let data = &si.interior.lifts[l as usize];
            let ld = &si.lifts[l as usize];
            let stops = data.stops.len() as u32;
            if r.phase > phase::OPEN || r.at >= stops || r.dest >= stops || r.start > k {
                return Err("a lift row's phase, stop or start is out of range");
            }
            if r.queue.len() > crate::aboard::QUEUE_MAX {
                return Err("a lift queue is too long");
            }
            let mut seen = std::collections::BTreeSet::new();
            let mut last = 0u64;
            for q in &r.queue {
                if u32::from(q.stop) >= stops || !seen.insert(q.stop) || q.since > k || q.since < last {
                    return Err("a queued stop is out of range, repeated or out of order");
                }
                last = q.since;
                if q.source != 0 && data.sources.get(usize::from(q.source) - 1).is_none_or(|s| s.stop != u32::from(q.stop)) {
                    return Err("a queued source is not a call source of that stop");
                }
            }
            if !(-1..=1).contains(&r.dir) {
                return Err("a lift's direction is not −1, 0 or +1");
            }
            let o = |s: u32| ld.offsets[s as usize];
            let moving = r.phase == phase::MOVING;
            let leg = matches!(r.phase, phase::WAITING | phase::MOVING);
            if leg {
                if r.dest == r.at || !r.queue.iter().any(|q| u32::from(q.stop) == r.dest) {
                    return Err("a Waiting or Moving lift's destination is its stop or not queued");
                }
            } else if r.dest != r.at || r.to_offset != r.at_offset {
                return Err("a resting lift's destination is not its stop");
            }
            if r.phase == phase::WAITING && r.to_offset != o(r.dest) {
                return Err("a Waiting lift's target offset is not its destination's");
            }
            if moving {
                let want = if o(r.dest) > r.at_offset { 1 } else { -1 };
                if r.dir != want || r.retry_stop != 0 {
                    return Err("a Moving lift's direction or retry");
                }
                let (lo, hi) = (r.at_offset.min(o(r.dest)), r.at_offset.max(o(r.dest)));
                let on_leg = r.to_offset == o(r.dest)
                    || ((i128::from(o(r.dest)) - i128::from(r.at_offset)).abs() >= 10 * position::PER_MM
                        && (lo..=hi).contains(&r.to_offset)
                        && (i128::from(o(r.dest)) - i128::from(r.to_offset)).abs() > 3_960_000);
                if !on_leg {
                    return Err("a Moving lift's endpoint is not on its leg");
                }
                let len = (i128::from(r.to_offset) - i128::from(r.at_offset)).abs();
                let plan_n = if len == 0 { 0 } else { Plan::new(len, data.max_speed_um_s, data.easing_distance_um).ticks() };
                if i128::from(r.n) != plan_n || k - r.start >= u64::from(r.n.max(1)) {
                    return Err("a Moving lift's plan");
                }
                let j = i128::from(k - r.start);
                let plan = Plan::new(len.max(1), data.max_speed_um_s, data.easing_distance_um);
                let step = if j == 0 || len == 0 { 0 } else { plan.s(j) - plan.s(j - 1) };
                if i128::from(r.disp) != i128::from(r.dir) * step {
                    return Err("a Moving lift's displacement");
                }
            } else {
                let expected_n = if r.phase == phase::OPEN { data.open_wait_ticks } else { 0 };
                if r.n != expected_n {
                    return Err("a lift row's duration");
                }
                if r.retry_stop != 0 && (u32::from(r.retry_stop) > stops || u32::from(r.retry_stop) == r.at + 1) {
                    return Err("a lift's retry names its own stop or no stop");
                }
                let entered_now = r.start == k;
                if r.phase == phase::OPENING && entered_now {
                    if r.disp != 0 && (i128::from(r.disp).signum() != i128::from(r.dir) || i128::from(r.disp).abs() > final_step_bound(data.max_speed_um_s, data.easing_distance_um)) {
                        return Err("an arrival's displacement");
                    }
                } else if r.disp != 0 {
                    return Err("a stationary lift moved");
                }
            }
            if r.dir == 0 && (r.at != data.rest || r.at_offset != 0) {
                return Err("a lift that never left is not at its rest stop");
            }
            let travel = ld.offsets.iter().copied();
            let (lo, hi) = (travel.clone().min().unwrap_or(0), travel.max().unwrap_or(0));
            if !(lo..=hi).contains(&r.at_offset) || !(lo..=hi).contains(&r.to_offset) {
                return Err("a lift offset beyond its travel");
            }
            if r.phase == phase::IDLE && !r.queue.is_empty() && r.start != k {
                return Err("an Idle lift with a queue it would have served");
            }
            if r.phase == phase::OPEN && r.queue.iter().any(|q| u32::from(q.stop) == r.at) && r.start != k {
                return Err("an Open lift with its own stop queued");
            }
        }
        // The lift's own doors by phase (findings r36-a2, r40-a3): the gate and `at`'s landing doors — every lift, rows
        // initial or not.
        for l in 0..n {
            let r = si.lift(&part.lifts, l);
            let data = &si.interior.lifts[l as usize];
            let Some(stop) = data.stops.get(r.at as usize) else { continue };
            for &a in data.gates.iter().chain(&stop.landing_doors) {
                if a as usize >= si.interior.apertures.len() {
                    continue;
                }
                let d = si.door(&part.apertures, a);
                let authored = d.target_open == si.initial_open[a as usize];
                let settled = d.settled && !d.deferred;
                let ok = match r.phase {
                    phase::CLOSING => !d.target_open,
                    phase::MOVING => !d.target_open && settled,
                    phase::WAITING if r.start == k => !d.target_open || authored,
                    phase::WAITING => !d.target_open,
                    phase::OPENING => d.target_open,
                    phase::OPEN => d.target_open && settled,
                    _ => !d.target_open || authored,
                };
                if !ok {
                    return Err("a lift's gate or landing door is inconsistent with its phase (findings r36-a2, r40-a3)");
                }
            }
        }
        Ok(())
    }

    fn validate_walker(&self, id: PersistId, e: &Entity, k: u64) -> Result<(), &'static str> {
        let w = e.walker.as_ref().expect("a walker");
        if w.mode != 0 || w.pose_epoch != 1 || w.transition_seq != 0 {
            return Err("a walker's mode, pose epoch or transition sequence (PR 2: Walking, 1, 0)");
        }
        if w.stance > 1 || w.facing >= 360_000_000 {
            return Err("a walker's stance or facing");
        }
        if e.angular != [0; 3] || e.orientation != winput::facing_quat(w.facing) {
            return Err("a walker's orientation is not its facing's, or it spins");
        }
        if w.reacquire && w.grounded {
            return Err("a grounded walker with reacquire set");
        }
        if w.grounded != w.support.is_some() {
            return Err("a walker's grounded flag and support disagree");
        }
        // Inclusive signed ranges (review r1 of PR #107, finding 3): `abs` of `i64::MIN` (or `i128::MIN`) overflows.
        if e.vel.iter().any(|v| !(-winput::VEL_MAX..=winput::VEL_MAX).contains(v)) {
            return Err("a walker's velocity beyond ±100 m/s");
        }
        let bound = i128::from(crate::walk::POSITION_MAX_MM) * position::PER_MM;
        if e.pos.iter().any(|p| !(-bound..=bound).contains(p)) {
            return Err("a walker's position beyond ±2²² mm of its frame's origin");
        }
        if let Some(i) = &w.input {
            if i.latched_at > k || k - i.latched_at >= u64::from(i.hold_ticks) || !(1..=60).contains(&i.hold_ticks) {
                return Err("an input latch's tick or hold");
            }
            if i.pose_epoch != w.pose_epoch || i.membership > e.membership {
                return Err("an input latch's fence is from the future or another pose");
            }
            if i.membership == e.membership && i.frame != e.frame {
                return Err("an input latch at the walker's membership names another frame");
            }
            if i.membership < e.membership && i.frame >= self.registry.next_frame && !self.registry.frames.contains_key(&i.frame) {
                return Err("an input latch names a frame never issued");
            }
            let in_range = |v: i32| (-1_000_000..=1_000_000).contains(&v);
            if !in_range(i.move_ppm[0]) || !in_range(i.move_ppm[1]) || i.facing >= 360_000_000 || i.gait > 5 || i.crouch > 1 {
                return Err("an input latch's values");
            }
        }
        if let Some(s) = &w.support {
            let members = self.members(e.frame, k).ok_or("a walker's contact set cannot be carried")?;
            let m = members
                .iter()
                .find(|m| m.section_kind == s.section_kind && m.owner == s.owner && m.generation == s.generation)
                .ok_or("a support's owner is not a live member of the walker's contact set")?;
            let o = m.pack.objects.get(s.object as usize).ok_or("a support's object")?;
            if o.layer == uc_pack::Layer::Grid {
                return Err("a support on a Grid object (finding r38-a4)");
            }
            let tris = match s.endpoint {
                0 => &o.triangles,
                1 if o.aperture.is_some() => o.open_triangles.as_ref().ok_or("a support's open endpoint")?,
                _ => return Err("a support's endpoint"),
            };
            let t = tris.get(s.triangle as usize).ok_or("a support's triangle")?;
            if crate::broad::degenerate(t) {
                return Err("a degenerate support triangle");
            }
            if s.support_vel.iter().any(|v| i128::from(*v).abs() > crate::walk::motor::V_SUP) {
                return Err("a support's transport beyond V_sup");
            }
            // Exactly the transport wherever it is structurally known (finding r39-a3).
            if m.role == crate::walk::scene::Role::Own {
                let expected: [i64; 3] = match m.carriage(s.object) {
                    None => [0; 3],
                    Some(l) => {
                        let si = m.interior.expect("a ship");
                        let mut v = [0i64; 3];
                        v[si.lifts[l as usize].axis] = si.lift(&self.exec.states()[&PersistId(s.owner)].ship.as_ref().expect("a ship").lifts, l).disp;
                        v
                    }
                };
                if s.support_vel != expected {
                    return Err("a support's transport is not its structural one");
                }
            }
            let up = m.end.up();
            let key = crate::broad::Key { object: s.object, endpoint: s.endpoint as u8, triangle: s.triangle };
            let tri = crate::broad::triangle(m.pack, key).map(|p| p.map(f64::from));
            let n = crate::walk::geom::normalise(crate::walk::geom::cross(
                crate::walk::geom::sub(tri[1], tri[0]),
                crate::walk::geom::sub(tri[2], tri[0]),
            ))
            .ok_or("a support's normal")?;
            let actor = self.content.actor(e.content).expect("an actor");
            let cos = libm::cos(f64::from(actor.max_climb_angle_udeg) * (core::f64::consts::PI / 180_000_000.0));
            if crate::walk::geom::dot(n, up).abs() < cos {
                return Err("a support triangle that is not walkable");
            }
        }
        let _ = id;
        Ok(())
    }
}
