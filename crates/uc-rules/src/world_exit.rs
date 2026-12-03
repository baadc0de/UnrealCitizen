//! WP-F8 §8 at runtime (implementation note i29): where a seat's exit end puts the walker when the player stands up.
//!
//! A seated start creates no walker at prep time. The player may leave the seat **at any time** (owner, 2026-12-03): the
//! exit is never refused for want of a floor or of gravity. The walker is created at the exit end, decided by the motor's
//! own rules ([`crate::walk::start::exit_pose`]) against **the walker's full contact set** there — the ship and its
//! parent's geometry (the pad the ship rests on, a hangar deck) and the other ships near it — at the ship's pose as the
//! session holds it (no rest rule is applied):
//! - **Frame**: the ship's when the capsule at the exit end does not meet §5.2's exit condition, else the ship's parent.
//! - **Feet**: on the floor the initial support query finds within the step span where gravity pulls toward −Z (the
//!   walker is created grounded on it, with its transport, review r1 finding 2); otherwise the exit end rounded to the
//!   millimetre, airborne — the motor's
//!   ordinary airborne law takes over: it falls under its frame's gravity, or at exactly zero gravity drifts with its
//!   exit velocity (Declared, §12, until the EVA work package gives it a moveset).
//! - **Velocity**: the transport velocity of the exit point on the ship — the exit point at rest in the ship's frame,
//!   carried into the walker's frame by the frame links exactly as the walker relocation carries a walker (§5.2: the
//!   ship's velocity plus its rotation's `ω × r`); zero when the walker stays in the ship's frame.
//! - **Facing**: the exit rotation's forward axis carried into the walker's frame, F8-12's heading.
//!
//! The query is pure (nothing changes). It is refused only for the seat's own data, for a pose or velocity the walker
//! cannot hold (outside ±2²² mm or ±100 m/s per axis), or when the standing capsule at the exit meets geometry (`Blocked`,
//! Part B's SeatHold). Part B's `UC_SEATING` exit (B1) creates the walker at the returned pose.
use super::*;
use crate::walk::motor::Dims;
use crate::walk::start::{self, ExitRefusal, Floor};

/// Where a seat's exit puts the walker: the pose `UC_CREATE` takes (frame, feet in whole millimetres, facing, velocity
/// in mm/s, half away from the exact transport velocity `vel`), the floor and the support it is created grounded on
/// (`None`: airborne; [`World::exit_walker`] creates it).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SeatExit {
    pub frame: u32,
    pub feet_mm: [i64; 3],
    pub facing_udeg: u32,
    /// The exit point's transport velocity in the walker's frame, v-units (exact).
    pub vel: [i64; 3],
    pub vel_mm_s: [i64; 3],
    pub floor: Option<Floor>,
    /// The support the walker starts grounded on, with its transport (`None`: airborne).
    pub support: Option<crate::registry::Support>,
}

/// Why a seat exit is refused: never for want of a floor or of gravity.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum SeatExitRefused {
    /// The ship is not a live ship with a frame and an `interior` section, or the actor ordinal names no actor.
    NoShip,
    /// The pose ordinal names no `Seat` pose with an `interior` seat row (no exit route).
    NoSeat,
    /// The exit cannot be carried into the walker's frame, or its pose or velocity leaves what a walker holds (±2²² mm,
    /// ±100 m/s per axis).
    OutOfRange,
    /// The exit rotation's forward axis is vertical: no heading.
    NoHeading,
    /// The standing capsule at the exit meets geometry, or a query could not be built (Part B's SeatHold).
    Exit(ExitRefusal),
}

impl<M: FlightModel> World<M> {
    /// The exit of seat `pose` (a `Seat` pose ordinal of ship `ship`'s contact section) for actor ordinal `actor`, in the
    /// state labelled `tick − 1` (the exit would execute at tick `tick`): pure, no state changes.
    pub fn seat_exit(&self, ship: PersistId, pose: u32, actor: u32, tick: u64) -> Result<SeatExit, SeatExitRefused> {
        let e = self.exec.states().get(&ship).ok_or(SeatExitRefused::NoShip)?;
        let part = e.ship.as_ref().ok_or(SeatExitRefused::NoShip)?;
        let si = self.exec.ruleset().interior(e.content).ok_or(SeatExitRefused::NoShip)?;
        let pack = self.content.vehicle(e.content).ok_or(SeatExitRefused::NoShip)?;
        let a = self.content.actor(actor).ok_or(SeatExitRefused::NoShip)?;
        if pack.poses.get(pose as usize).is_none_or(|p| p.kind != uc_pack::PoseKind::Seat) {
            return Err(SeatExitRefused::NoSeat);
        }
        let row = si.interior.seats.iter().find(|s| s.pose == pose).ok_or(SeatExitRefused::NoSeat)?;
        let dims = Dims::of(&a.stances[uc_pack::actor::STAND]);
        let e_ship: Exact = row.exit_position_um.map(|v| i128::from(v) * position::PER_UM);
        let forward = start::exit_forward(row.exit_rotation);
        let spins = self.queried_spins(tick.saturating_sub(1));

        // The walker's frame, the exit point there and its transport velocity.
        let sf = part.frame;
        let (frame, e_w, vel, fwd) = if self.exit_condition_at(ship, &dims, e_ship) {
            let parent = self.registry.frames.get(&sf).ok_or(SeatExitRefused::NoShip)?.parent;
            let at_rest = Motion { pos: e_ship, vel: [0; 3], q: Quat::IDENTITY, w: [0; 3] };
            let m = self.carry(at_rest, sf, parent, &spins).ok_or(SeatExitRefused::OutOfRange)?;
            let up = crate::walk::scene::Carrier {
                steps: vec![crate::walk::scene::Step::Up(self.frame_lk(sf, false).ok_or(SeatExitRefused::OutOfRange)?)],
            };
            (parent, m.pos, m.vel, up.direction_f64(forward))
        } else {
            (sf, e_ship, [0; 3], forward)
        };
        let lim = i128::from(crate::walk::input::VEL_MAX);
        let bound = i128::from(crate::walk::POSITION_MAX_MM) * position::PER_MM;
        if e_w.iter().any(|v| v.abs() > bound) || vel.iter().any(|v| v.abs() > lim) {
            return Err(SeatExitRefused::OutOfRange);
        }
        let vel = vel.map(|v| v as i64);
        let facing = crate::walk::input::facing_of_direction(fwd).ok_or(SeatExitRefused::NoHeading)?;

        // The contact set at the exit, every member's start geometry its end geometry (nothing is swept), and the
        // frame's gravity there (stage 2's sample of a walker standing at the exit end).
        let mut members = self.members(frame, tick).ok_or(SeatExitRefused::OutOfRange)?;
        for m in &mut members {
            m.start = m.end.clone();
            m.carriage_start = m.carriage_end.clone();
        }
        let probe = Entity {
            generation: 1,
            kind: Kind::Walker,
            content: actor,
            frame,
            membership: 0,
            pos: e_w,
            vel,
            orientation: Quat::IDENTITY,
            angular: [0; 3],
            ship: None,
            walker: Some(crate::registry::WalkerPart::created(facing)),
        };
        let (env, _) = self.sample(&probe, &spins);
        let cos_climb = libm::cos(f64::from(a.max_climb_angle_udeg) * (core::f64::consts::PI / 180_000_000.0));
        let ctx = crate::walk::motor::Ctx { members, actor: a, gravity: env.gravity, tick, cos_climb, refused: false, memo: Default::default() };
        let (feet, floor) = start::exit_pose(&ctx, &dims, e_w).map_err(SeatExitRefused::Exit)?;
        // The final feet within ±2²² mm (review r1 of PR #107, finding 4: a floor may raise them past the bound).
        if feet.iter().any(|v| v.abs() > bound) {
            return Err(SeatExitRefused::OutOfRange);
        }
        // The support the walker starts grounded on (review r1, finding 2): the floor's triangle and its transport of the
        // feet — structural on the walker frame's own geometry (zero, or a carriage's step), else the floor member's
        // point velocity at the feet carried into the walker's frame (the relocation's carry). A transport beyond `V_sup`
        // is no support (§4.6): the walker starts airborne.
        let support = match floor {
            None => None,
            Some(f) => {
                let m = ctx.members.iter().find(|m| m.section_kind == f.section_kind && m.owner == f.owner).ok_or(SeatExitRefused::OutOfRange)?;
                let carriage = m.carriage(f.object).map(|l| {
                    let owner = &self.exec.states()[&PersistId(m.owner)];
                    let rows = &owner.ship.as_ref().expect("a ship member").lifts;
                    let mut d = [0i128; 3];
                    d[m.carriage_axis(l)] = i128::from(m.interior.expect("a ship member").lift(rows, l).disp);
                    d
                });
                let sv: [i128; 3] = if m.frame == frame {
                    carriage.unwrap_or([0; 3])
                } else {
                    let at = m.end.point(feet).ok_or(SeatExitRefused::OutOfRange)?;
                    let carried = self.carry(Motion { pos: at, vel: [0; 3], q: Quat::IDENTITY, w: [0; 3] }, m.frame, frame, &spins).ok_or(SeatExitRefused::OutOfRange)?;
                    let d = carriage.map_or([0; 3], |d| m.end.inverse().vector(d));
                    std::array::from_fn(|i| carried.vel[i] + d[i])
                };
                (sv.iter().all(|v| v.abs() <= crate::walk::motor::V_SUP)).then(|| crate::registry::Support {
                    section_kind: f.section_kind,
                    owner: f.owner,
                    generation: f.generation,
                    object: f.object,
                    endpoint: f.endpoint,
                    triangle: f.triangle,
                    support_vel: sv.map(|v| v as i64),
                })
            }
        };
        Ok(SeatExit {
            frame,
            feet_mm: feet.map(|v| (v / position::PER_MM) as i64),
            facing_udeg: facing,
            vel,
            vel_mm_s: position::velocity_mm_s(vel),
            floor: support.map(|_| floor.expect("a support has its floor")),
            support,
        })
    }

    /// Part B's seat release (B1) creates the walker where [`Self::seat_exit`] puts it, at stage 1 of `tick`: as
    /// `UC_CREATE` makes a walker (Walking, Stand, pose epoch 1), then with the exit's exact transport velocity and — when the
    /// exit found a floor — **grounded on it** with its transport (review r1 of PR #107, finding 2: never left to the first
    /// tick's crossing). The code `UC_CREATE` would return.
    pub fn exit_walker(&mut self, id: PersistId, actor: u32, exit: &SeatExit) -> Code {
        let q = crate::walk::input::facing_quat(exit.facing_udeg);
        let c = Create { id: Some(id), kind: Kind::Walker, frame: exit.frame, content: actor, pos_mm: exit.feet_mm, vel_mm_s: [0; 3], orientation: q.0 };
        let out = self.create(c);
        if out.code == Code::Applied {
            self.exec.update(id, |e| {
                e.vel = exit.vel;
                e.orientation = q;
                let w = e.walker.as_mut().expect("a walker");
                w.facing = exit.facing_udeg;
                w.grounded = exit.support.is_some();
                w.support = exit.support;
            });
        }
        out.code
    }
}
