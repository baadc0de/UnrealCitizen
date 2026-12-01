//! The world (WP-F1 §1–2, WP-F4): the executor's entities, the registry, and the session's content, under one flight
//! model. `apply` is the tick's first stage, one command at a time in log order against the state the previous command
//! left; `advance` runs stages 2–6 per entity in persistent-id order. Every precondition is checked here, at execution.
//!
//! Reframes carry an entity's pose, velocity, orientation and rates link by link through the frame tree (WP-F4 §2
//! "Rotating frames"): up from its frame to the common ancestor, then down to the target. Ship frames rotate with their
//! owner; content frames are static rigid transforms (WP-F3 §6), exact translations and F4's quantised rotation.
use crate::{
    Never, Rules,
    command::{Code, Create, Fence, Incarnation, Op, Outcome},
    content::{Content, Extent},
    encoding,
    flight::{
        self, Capabilities, Demand, Environment, FlightModel, HOLD_MAX, Kinematics, Mat, Quat, Reference,
        rotation::cross_term,
    },
    position::{self, Exact},
    registry::{Entity, Frame, FrameKind, Holder, Kind, Latched, ModelState, Pilot, ROOT, Registry, ShipPart, limits},
};
use std::{collections::BTreeMap, sync::Arc};
use uc_core::{executor::Executor, ruleset::CodecError};
use uc_protocol::{PersistId, Tick, UniverseSeed};

/// The rotating-link bounds (WP-F4 §2): `|r| ≤ 2⁵²` s-units and `|Ω| ≤ 2⁴⁰` w-units when the link rotates.
const LINK_OFFSET: i128 = 1 << 52;
const LINK_RATE: i128 = 1 << 40;
/// An intermediate velocity's bound between links, v-units (rotations need `|v| < 2⁸⁶`).
const VEL_WIDE: i128 = 1 << 66;

pub struct World<M: FlightModel = Reference> {
    exec: Executor<Rules<M>>,
    registry: Registry,
    content: Arc<Content>,
}

/// An entity's motion in some frame, during a reframe.
#[derive(Clone, Copy, Debug)]
struct Motion {
    pos: Exact,
    vel: [i128; 3],
    q: Quat,
    /// Body angular velocity, w-units.
    w: [i128; 3],
}

/// One frame's transform in its parent.
enum Link {
    Static(Exact),
    /// A rotated content frame (WP-F3 §6): rotation then translation, no motion.
    Rigid { t: Exact, m: Mat, q: Quat },
    Ship {
        p: Exact,
        m: Mat,
        q: Quat,
        v: [i64; 3],
        w: [i64; 3],
    },
}

fn sq_norm_within(v: [i128; 3], bound: i128) -> bool {
    v.iter().all(|c| c.abs() <= bound) && v.iter().map(|c| c * c).sum::<i128>() <= bound * bound
}

impl Link {
    /// `Ω = R_s ω_s` (rounded, row 9), checked against the rotating-link bound.
    fn omega(m: &Mat, w: [i64; 3]) -> Option<[i64; 3]> {
        let o = m.rotate(w.map(i128::from));
        sq_norm_within(o, LINK_RATE).then(|| o.map(|c| c as i64))
    }
    /// `Ω × d`, zero when the link does not rotate; `None` beyond the offset bound.
    fn cross(omega: [i64; 3], d: [i128; 3]) -> Option<[i128; 3]> {
        if omega == [0; 3] {
            return Some([0; 3]);
        }
        sq_norm_within(d, LINK_OFFSET).then(|| cross_term(omega, d))
    }

    /// Child to parent: `r' = p + R r`, `u' = v + R u + Ω × (R r)`, `Q' = Q_s Q`, `ω' = ω + Q⁻¹ ω_s`.
    fn up(&self, m: Motion) -> Option<Motion> {
        match *self {
            Link::Static(t) => Some(Motion {
                pos: position::add(m.pos, t)?,
                ..m
            }),
            Link::Rigid { t, m: r, q } => Some(Motion {
                pos: position::add(t, r.rotate(m.pos))?,
                vel: r.rotate(m.vel),
                q: q.compose(m.q),
                w: m.w,
            }),
            Link::Ship { p, m: r, q, v, w } => {
                let rr = r.rotate(m.pos);
                let ru = r.rotate(m.vel);
                let omega = Self::omega(&r, w)?;
                let cross = Self::cross(omega, rr)?;
                let into_body = m.q.matrix().rotate_t(w.map(i128::from));
                Some(Motion {
                    pos: position::add(p, rr)?,
                    vel: std::array::from_fn(|i| i128::from(v[i]) + ru[i] + cross[i]),
                    q: q.compose(m.q),
                    w: std::array::from_fn(|i| m.w[i] + into_body[i]),
                })
            }
        }
    }

    /// A position alone, child to parent (WP-F3 §5.3's walk): no velocity, rate or offset bound is involved, so a
    /// rotating ship frame never decides a gravity query.
    fn up_position(&self, pos: Exact) -> Option<Exact> {
        match *self {
            Link::Static(t) => position::add(pos, t),
            Link::Rigid { t, m: r, .. } => position::add(t, r.rotate(pos)),
            Link::Ship { p, m: r, .. } => position::add(p, r.rotate(pos)),
        }
    }

    /// Parent to child, the inverse through the transposed matrix: `r = Rᵀ(r' − p)`,
    /// `u = Rᵀ(u' − v − Ω × (r' − p))`, `Q = Q_s⁻¹ Q'`, `ω = ω' − Q⁻¹ ω_s`.
    fn down(&self, m: Motion) -> Option<Motion> {
        match *self {
            Link::Static(t) => Some(Motion {
                pos: position::sub(m.pos, t)?,
                ..m
            }),
            Link::Rigid { t, m: r, q } => {
                // The difference is rotated wide (< 2⁸⁷, row sums < 2¹¹⁹); only the result is admitted (WP-F3 §6).
                let d: [i128; 3] = std::array::from_fn(|i| m.pos[i] - t[i]);
                let pos = r.rotate_t(d);
                position::in_range(pos).then(|| Motion {
                    pos,
                    vel: r.rotate_t(m.vel),
                    q: q.conjugate().compose(m.q),
                    w: m.w,
                })
            }
            Link::Ship { p, m: r, q, v, w } => {
                let d = position::sub(m.pos, p)?;
                let omega = Self::omega(&r, w)?;
                let cross = Self::cross(omega, d)?;
                let rel: [i128; 3] = std::array::from_fn(|i| m.vel[i] - i128::from(v[i]) - cross[i]);
                let q_child = q.conjugate().compose(m.q);
                let into_body = q_child.matrix().rotate_t(w.map(i128::from));
                Some(Motion {
                    pos: r.rotate_t(d),
                    vel: r.rotate_t(rel),
                    q: q_child,
                    w: std::array::from_fn(|i| m.w[i] - into_body[i]),
                })
            }
        }
    }
}

/// The gravity source at a point (WP-F3 §5.3): the source only; F5 implements the law.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GravitySource {
    /// A body's gravity, inside its body grid (row 1).
    Body { frame: u32, surface_um_s2: i64 },
    /// A grid's authored vector, in that frame's coordinates (row 4).
    Grid { frame: u32, gravity_um_s2: [i64; 3] },
    /// No gravity: a non-inheriting zero grid (row 5) or past the system root (row 8).
    Zero,
    /// The walk left the admitted range at some step (F5 treats it like a refused reframe).
    OutOfRange,
}

/// Closed containment in a grid's extent (WP-F3 §5.3): per axis first, so the sphere's squares stay within `i128`.
fn contains(extent: Extent, p: Exact) -> bool {
    match extent {
        Extent::WholeFrame => true,
        Extent::Box(lo, hi) => (0..3).all(|k| lo[k] <= p[k] && p[k] <= hi[k]),
        Extent::Sphere(r) => p.iter().all(|c| c.abs() <= r) && p.iter().map(|c| c * c).sum::<i128>() <= r * r,
    }
}

/// Whether an intermediate motion stays where the next link's arithmetic is defined.
fn bounded(m: &Motion) -> bool {
    // Inclusive bounds (WP-F3 §6): |v| ≤ 2⁶⁶ between links.
    position::in_range(m.pos)
        && m.vel.iter().all(|v| v.abs() <= VEL_WIDE)
        && m.w.iter().all(|w| w.abs() <= 4 * i128::from(flight::ANGULAR_MAX))
}

impl<M: FlightModel> World<M> {
    /// An empty registry: the root frame and the content frames. Content outside the model's parameter bounds, or
    /// without its required sections, is refused.
    pub fn new(content: Arc<Content>, seed: UniverseSeed) -> Result<Self, String> {
        let rules = Rules::<M>::new(&content)?;
        let mut frames = BTreeMap::from([(
            ROOT,
            Frame {
                parent: ROOT,
                epoch: 1,
                kind: FrameKind::Root,
            },
        )]);
        for f in content.frames() {
            frames.insert(
                f.id,
                Frame {
                    parent: f.parent,
                    epoch: 1,
                    kind: FrameKind::Content {
                        translation: f.translation(),
                        orientation: f.orientation,
                        environment: f.environment,
                    },
                },
            );
        }
        let next_frame = frames.keys().next_back().map_or(1, |&id| id.saturating_add(1));
        Ok(Self {
            exec: Executor::new(rules, seed),
            registry: Registry {
                mint: 1,
                next_frame,
                tombstones: BTreeMap::new(),
                frames,
            },
            content,
        })
    }
    pub fn entities(&self) -> &BTreeMap<PersistId, Entity> {
        self.exec.states()
    }
    /// An id's current generation: the live one, else its tombstone's, else zero (never created).
    pub fn generation_of(&self, id: PersistId) -> u32 {
        self.exec
            .states()
            .get(&id)
            .map(|e| e.generation)
            .or_else(|| self.registry.tombstones.get(&id).copied())
            .unwrap_or(0)
    }
    pub fn registry(&self) -> &Registry {
        &self.registry
    }
    pub fn content(&self) -> &Arc<Content> {
        &self.content
    }
    pub fn seed(&self) -> UniverseSeed {
        self.exec.seed()
    }
    /// The canonical encoding (WP-F1 §4, version 2 from WP-F4).
    pub fn encode(&self) -> Vec<u8> {
        encoding::encode(&self.registry, self.exec.states().iter())
    }
    pub fn state_hash(&self) -> [u8; 32] {
        *blake3::hash(&self.encode()).as_bytes()
    }

    /// The capability query (WP-F4 §1) for a ship at `tick`, in the effective mode of its demand, against a stage-2
    /// sample. `None` for an id that is not a live ship.
    pub fn capabilities(&self, ship: PersistId, tick: u64, env: &Environment) -> Option<Capabilities> {
        let e = self.exec.states().get(&ship)?;
        let part = e.ship.as_ref()?;
        let params = self.exec.ruleset().params(e.content)?;
        let state = M::decode_state(&part.model.bytes).ok()?;
        let kinematics = Kinematics {
            position: e.pos,
            orientation: e.orientation,
            matrix: e.orientation.matrix(),
            velocity: e.vel,
            angular: e.angular,
        };
        let mode = flight::effective(part, tick).mode;
        Some(M::capabilities(params, &state, &kinematics, mode, env))
    }

    /// Stages 2–6 for every entity, in persistent-id order. Each reads only its own state.
    pub fn advance(&mut self, tick: Tick) {
        let ids: Vec<PersistId> = self.exec.states().keys().copied().collect();
        let content = &*self.content;
        for id in ids {
            self.exec
                .step_entity(id, tick, &[], content)
                .expect("a listed entity steps");
        }
    }

    /// Stage 1 of `tick`: one command, applied completely.
    pub fn apply(&mut self, op: &Op, tick: Tick) -> Outcome {
        match *op {
            Op::Create(c) => self.create(c),
            Op::Destroy(f) => self.destroy(f),
            Op::Reframe(f, frame) => self.reframe(f, frame),
            Op::Thrust(f, dv) => match self.fence(&f) {
                Err(o) => o,
                Ok(e) => {
                    let generation = e.generation;
                    self.exec.update(f.entity, |e| {
                        for (v, d) in e.vel.iter_mut().zip(dv) {
                            // Exact in i128 (an i64 times 60,000 plus an i64), then one clamp to the velocity range.
                            let sum = i128::from(*v) + i128::from(d) * i128::from(position::V_PER_MM_S);
                            *v = sum.clamp(i128::from(i64::MIN), i128::from(i64::MAX)) as i64;
                        }
                    });
                    Outcome::of(Code::Applied, f.entity, generation)
                }
            },
            Op::Claim {
                claimant,
                ship,
                ship_generation,
            } => self.seat(claimant, ship, ship_generation, true),
            Op::Release {
                claimant,
                ship,
                ship_generation,
            } => self.seat(claimant, ship, ship_generation, false),
            Op::Pilot { ship, actor, epoch } => self.pilot(ship, actor, epoch),
            Op::Demand {
                ship,
                pilot,
                epoch,
                demand,
                hold,
            } => self.demand(ship, pilot, epoch, demand, hold, tick.0),
        }
    }

    /// The subject's fence: `STALE` when it no longer matches (or the id was destroyed), `DENIED` when the id was
    /// never created.
    fn fence(&self, f: &Fence) -> Result<&Entity, Outcome> {
        self.incarnation(f.entity, f.generation).and_then(|e| {
            if e.frame == f.frame && e.membership == f.membership {
                Ok(e)
            } else {
                Err(Outcome::of(Code::Stale, f.entity, e.generation))
            }
        })
    }

    fn incarnation(&self, id: PersistId, generation: u64) -> Result<&Entity, Outcome> {
        match self.exec.states().get(&id) {
            Some(e) if u64::from(e.generation) == generation => Ok(e),
            Some(e) => Err(Outcome::of(Code::Stale, id, e.generation)),
            None => Err(match self.registry.tombstones.get(&id) {
                Some(&g) => Outcome::of(Code::Stale, id, g),
                None => Outcome::of(Code::Denied, id, 0),
            }),
        }
    }

    /// A live ship incarnation, or the outcome that refuses it (`DENIED` for a body).
    fn ship(&self, s: Incarnation) -> Result<(u32, &ShipPart), Outcome> {
        let e = self.incarnation(s.entity, s.generation)?;
        match &e.ship {
            Some(part) => Ok((e.generation, part)),
            None => Err(Outcome::of(Code::Denied, s.entity, e.generation)),
        }
    }

    /// `UC_PILOT` (WP-F4 §3): applied only when its epoch advances the ship's; a delayed copy is `STALE`.
    fn pilot(&mut self, s: Incarnation, actor: u64, epoch: u64) -> Outcome {
        let (generation, part) = match self.ship(s) {
            Ok(v) => v,
            Err(o) => return o,
        };
        if epoch <= part.pilot.epoch {
            return Outcome::of(Code::Stale, s.entity, generation);
        }
        self.exec.update(s.entity, |e| {
            e.ship.as_mut().expect("a ship").pilot = Pilot { holder: actor, epoch };
        });
        Outcome::of(Code::Applied, s.entity, generation)
    }

    /// `UC_DEMAND` (WP-F4 §3): latched only when the ship's pilot is occupied and `(pilot, epoch)` is its own.
    fn demand(&mut self, s: Incarnation, pilot: u64, epoch: u64, demand: Demand, hold: u32, tick: u64) -> Outcome {
        let (generation, part) = match self.ship(s) {
            Ok(v) => v,
            Err(o) => return o,
        };
        if pilot == 0 || !demand.valid() || !(1..=HOLD_MAX).contains(&hold) {
            return Outcome::of(Code::Denied, s.entity, generation);
        }
        if part.pilot.holder == 0 || (pilot, epoch) != (part.pilot.holder, part.pilot.epoch) {
            return Outcome::of(Code::Stale, s.entity, generation);
        }
        let latched = Latched {
            pilot,
            epoch,
            demand,
            expires: tick.saturating_add(u64::from(hold)),
        };
        self.exec
            .update(s.entity, |e| e.ship.as_mut().expect("a ship").demand = Some(latched));
        Outcome::of(Code::Applied, s.entity, generation)
    }

    fn depth(&self, mut frame: u32) -> Option<usize> {
        let mut depth = 0;
        while frame != ROOT {
            frame = self.registry.frames.get(&frame)?.parent;
            depth += 1;
            if depth > limits::DEPTH + 1 {
                return None;
            }
        }
        Some(depth)
    }

    /// Whether `ancestor` is `frame` or lies on its parent chain.
    fn within(&self, frame: u32, ancestor: u32) -> bool {
        let mut f = frame;
        for _ in 0..=limits::DEPTH + 1 {
            if f == ancestor {
                return true;
            }
            if f == ROOT {
                return false;
            }
            match self.registry.frames.get(&f) {
                Some(frame) => f = frame.parent,
                None => return false,
            }
        }
        false
    }

    /// How many levels the frames below `frame` reach under it (0 when it has none).
    fn height(&self, frame: u32) -> usize {
        let mut height = 0;
        for &id in self.registry.frames.keys() {
            let mut f = id;
            for level in 0..=limits::DEPTH {
                if f == frame {
                    height = height.max(level);
                    break;
                }
                if f == ROOT {
                    break;
                }
                f = self.registry.frames[&f].parent;
            }
        }
        height
    }

    /// A frame's chain to the root, the frame first (the root excluded).
    fn chain(&self, mut frame: u32) -> Option<Vec<u32>> {
        let mut out = Vec::new();
        while frame != ROOT {
            out.push(frame);
            frame = self.registry.frames.get(&frame)?.parent;
            if out.len() > limits::DEPTH + 1 {
                return None;
            }
        }
        Some(out)
    }

    /// A frame's transform in its parent.
    fn link(&self, frame: u32) -> Option<Link> {
        Some(match self.registry.frames.get(&frame)?.kind {
            FrameKind::Root => Link::Static([0; 3]),
            FrameKind::Content { translation, orientation, .. } if orientation == Quat::IDENTITY => {
                Link::Static(translation)
            }
            FrameKind::Content { translation, orientation, .. } => Link::Rigid {
                t: translation,
                m: orientation.matrix(),
                q: orientation,
            },
            FrameKind::Ship { owner } => {
                let e = self.exec.states().get(&owner)?;
                Link::Ship {
                    p: e.pos,
                    m: e.orientation.matrix(),
                    q: e.orientation,
                    v: e.vel,
                    w: e.angular,
                }
            }
        })
    }

    /// Which gravity source governs a point (WP-F3 §5.3, declared): walk from `frame` up through its ancestors,
    /// nearest first, carrying the position into each one's coordinates; at each frame the first matching row of the
    /// decision table decides. Ship frames and frames without a grid pass the walk on.
    pub fn gravity_source(&self, frame: u32, pos: Exact) -> GravitySource {
        let grid = |f: u32| self.content.frames().iter().find(|c| c.id == f).and_then(|c| c.grid);
        let mut f = frame;
        let mut p = pos;
        if !position::in_range(pos) || !self.registry.frames.contains_key(&frame) {
            return GravitySource::OutOfRange;
        }
        loop {
            if let Some(g) = grid(f) {
                let inside = contains(g.extent, p);
                match (g.body_gravity_um_s2, inside) {
                    (Some(surface_um_s2), true) => return GravitySource::Body { frame: f, surface_um_s2 },
                    (None, true) if g.gravity_um_s2 != [0; 3] => {
                        return GravitySource::Grid { frame: f, gravity_um_s2: g.gravity_um_s2 };
                    }
                    (None, true) if !g.inherit => return GravitySource::Zero,
                    _ => {}
                }
            }
            if f == ROOT {
                return GravitySource::Zero;
            }
            let Some(next) = self.link(f).and_then(|l| l.up_position(p)).filter(|&q| position::in_range(q)) else {
                return GravitySource::OutOfRange;
            };
            p = next;
            f = self.registry.frames[&f].parent;
        }
    }

    /// An entity's motion carried from frame `from` to frame `to`, link by link through their common ancestor.
    fn carry(&self, m: Motion, from: u32, to: u32) -> Option<Motion> {
        let up = self.chain(from)?;
        let down = self.chain(to)?;
        // The common ancestor: the first frame of `to`'s chain (or the root) that is on `from`'s.
        let common = down.iter().copied().find(|f| up.contains(f)).unwrap_or(ROOT);
        let mut m = m;
        for &f in up.iter().take_while(|&&f| f != common) {
            m = self.link(f)?.up(m)?;
            if !bounded(&m) {
                return None;
            }
        }
        let below: Vec<u32> = down.iter().copied().take_while(|&f| f != common).collect();
        for &f in below.iter().rev() {
            m = self.link(f)?.down(m)?;
            if !bounded(&m) {
                return None;
            }
        }
        Some(m)
    }

    fn slots(&self) -> usize {
        self.exec.states().len() + self.registry.tombstones.len()
    }

    fn create(&mut self, c: Create) -> Outcome {
        let denied = |id: Option<PersistId>| Outcome::of(Code::Denied, id.unwrap_or(PersistId(0)), 0);
        let Some(depth) = self.depth(c.frame) else {
            return denied(c.id);
        };
        let (Some(orientation), Some(vel)) = (Quat::from_raw(c.orientation), position::velocity_from_mm_s(c.vel_mm_s))
        else {
            return denied(c.id);
        };
        let ship_frame = match c.kind {
            Kind::Ship => {
                if c.content as usize >= self.content.vehicles()
                    || depth + 1 > limits::DEPTH
                    || self.registry.next_frame == u32::MAX
                {
                    return denied(c.id);
                }
                Some(self.registry.next_frame)
            }
            Kind::Body => {
                if c.content != 0 {
                    return denied(c.id);
                }
                None
            }
        };
        if self.exec.states().len() >= limits::LIVE {
            return denied(c.id);
        }
        let states = self.exec.states();
        let tombstones = &self.registry.tombstones;
        let (id, generation, minted) = match c.id {
            Some(id) => {
                if id.0 == 0 || states.contains_key(&id) {
                    return denied(c.id);
                }
                match tombstones.get(&id) {
                    Some(&g) => match g.checked_add(1) {
                        Some(g) => (id, g, false),
                        None => return denied(c.id),
                    },
                    None if self.slots() >= limits::IDENTITY_SLOTS => return denied(c.id),
                    None => (id, 1, false),
                }
            }
            None => {
                if self.slots() >= limits::IDENTITY_SLOTS {
                    return denied(None);
                }
                let mut candidate = self.registry.mint;
                while states.contains_key(&PersistId(candidate))
                    || tombstones.contains_key(&PersistId(candidate))
                {
                    match candidate.checked_add(1) {
                        Some(next) => candidate = next,
                        None => return denied(None),
                    }
                }
                // The cursor must move past the minted id, so u64::MAX is never minted: exhaustion.
                if candidate == u64::MAX {
                    return denied(None);
                }
                (PersistId(candidate), 1, true)
            }
        };
        // Every precondition holds: allocate.
        if minted {
            self.registry.mint = id.0 + 1;
        }
        self.registry.tombstones.remove(&id);
        let model = ship_frame.map(|_| ModelState {
            tag: M::TAG,
            bytes: flight::initial_bytes::<M>(
                self.exec.ruleset().params(c.content).expect("the content ordinal was checked"),
            ),
        });
        let ship = ship_frame.zip(model).map(|(frame, model)| {
            self.registry.frames.insert(
                frame,
                Frame {
                    parent: c.frame,
                    epoch: 1,
                    kind: FrameKind::Ship { owner: id },
                },
            );
            self.registry.next_frame = frame + 1;
            ShipPart {
                frame,
                seat: Holder::VACANT,
                pilot: Pilot::default(),
                demand: None,
                actuation: Default::default(),
                model,
            }
        });
        self.exec.insert(
            id,
            Entity {
                generation,
                kind: c.kind,
                content: c.content,
                frame: c.frame,
                membership: 1,
                pos: position::from_mm(c.pos_mm),
                vel,
                orientation,
                angular: [0; 3],
                ship,
            },
        );
        Outcome {
            result: id.0,
            ..Outcome::of(Code::Applied, id, generation)
        }
    }

    fn destroy(&mut self, f: Fence) -> Outcome {
        let e = match self.fence(&f) {
            Err(o) => return o,
            Ok(e) => e,
        };
        let generation = e.generation;
        let own = e.ship.as_ref().map(|s| s.frame);
        if let Some(own) = own
            && self.exec.states().values().any(|m| m.frame == own)
        {
            return Outcome::of(Code::Denied, f.entity, generation);
        }
        let holder = Holder {
            id: f.entity,
            generation,
        };
        let held: Vec<PersistId> = self
            .exec
            .states()
            .iter()
            .filter(|(_, s)| s.ship.as_ref().is_some_and(|p| p.seat == holder))
            .map(|(&id, _)| id)
            .collect();
        for ship in held {
            self.exec.update(ship, |s| {
                if let Some(p) = &mut s.ship {
                    p.seat = Holder::VACANT;
                }
            });
        }
        self.exec.remove(f.entity);
        if let Some(own) = own {
            self.registry.frames.remove(&own);
        }
        self.registry.tombstones.insert(f.entity, generation);
        Outcome {
            destroyed: Some((f.entity, generation)),
            ..Outcome::of(Code::Applied, f.entity, generation)
        }
    }

    fn reframe(&mut self, f: Fence, to: u32) -> Outcome {
        let e = match self.fence(&f) {
            Err(o) => return o,
            Ok(e) => e.clone(),
        };
        let denied = Outcome::of(Code::Denied, f.entity, e.generation);
        let Some(depth) = self.depth(to) else {
            return denied;
        };
        if to == e.frame {
            return denied;
        }
        if let Some(ship) = &e.ship {
            if self.within(to, ship.frame) || depth + 1 + self.height(ship.frame) > limits::DEPTH {
                return denied;
            }
        }
        let start = Motion {
            pos: e.pos,
            vel: e.vel.map(i128::from),
            q: e.orientation,
            w: e.angular.map(i128::from),
        };
        let Some(m) = self.carry(start, e.frame, to) else {
            return denied;
        };
        let max = i128::from(flight::ANGULAR_MAX);
        if !position::in_range(m.pos) || m.w.iter().any(|w| w.abs() > max) {
            return denied;
        }
        let mut vel = [0i64; 3];
        for (out, &v) in vel.iter_mut().zip(&m.vel) {
            match i64::try_from(v) {
                Ok(v) => *out = v,
                Err(_) => return denied,
            }
        }
        let angular = m.w.map(|w| w as i64);
        let Some(membership) = e.membership.checked_add(1) else {
            return denied;
        };
        let own_epoch = match &e.ship {
            Some(ship) => match self.registry.frames[&ship.frame].epoch.checked_add(1) {
                Some(epoch) => Some((ship.frame, epoch)),
                None => return denied,
            },
            None => None,
        };
        if let Some((own, epoch)) = own_epoch {
            let frame = self.registry.frames.get_mut(&own).expect("a ship's frame exists");
            frame.parent = to;
            frame.epoch = epoch;
        }
        self.exec.update(f.entity, |e| {
            e.frame = to;
            e.membership = membership;
            e.pos = m.pos;
            e.vel = vel;
            e.orientation = m.q;
            e.angular = angular;
        });
        Outcome::of(Code::Applied, f.entity, e.generation)
    }

    fn seat(&mut self, claimant: Fence, ship: PersistId, ship_generation: u64, claim: bool) -> Outcome {
        let c = match self.fence(&claimant) {
            Err(o) => return o,
            Ok(c) => c,
        };
        let generation = c.generation;
        let denied = Outcome::of(Code::Denied, claimant.entity, generation);
        if c.kind != Kind::Body {
            return denied;
        }
        let s = match self.incarnation(ship, ship_generation) {
            Err(o) => {
                return Outcome::of(o.code, claimant.entity, generation);
            }
            Ok(s) => s,
        };
        let Some(part) = &s.ship else {
            return denied;
        };
        let me = Holder {
            id: claimant.entity,
            generation,
        };
        let (next, code) = match (claim, part.seat) {
            (true, seat) if seat.is_vacant() => (me, Code::Granted),
            (false, seat) if seat == me => (Holder::VACANT, Code::Released),
            _ => return denied,
        };
        self.exec.update(ship, |s| s.ship.as_mut().expect("a ship").seat = next);
        Outcome::of(code, claimant.entity, generation)
    }

    /// Install a decoded registry after validating it against the content, the model and the limits (WP-F1 §3
    /// checkpoint, WP-F4 §2).
    pub fn restore(content: Arc<Content>, seed: UniverseSeed, bytes: &[u8]) -> Result<Self, CodecError> {
        let decoded = encoding::decode(bytes)?;
        let fresh = World::<M>::new(content.clone(), seed).map_err(|_| CodecError("content refused by the rules"))?;
        let (registry, entities) = (decoded.registry, decoded.entities);
        let bad = |what: &'static str| Err(CodecError(what));

        // Frames: the root and the content frames exactly as the content gives them; every other frame a ship's.
        for (id, frame) in &fresh.registry.frames {
            if registry.frames.get(id) != Some(frame) {
                return bad("root or content frames differ from the content");
            }
        }
        if registry.mint == 0 {
            return bad("mint cursor");
        }
        let content_top = fresh.registry.next_frame;
        if registry.next_frame < content_top {
            return bad("frame allocator below the content frames");
        }
        let mut world = World {
            exec: fresh.exec,
            registry,
            content,
        };
        for (&id, frame) in &world.registry.frames {
            // Root and content frames are exactly the content's; nothing else may claim those kinds.
            if !matches!(frame.kind, FrameKind::Ship { .. }) && fresh.registry.frames.get(&id) != Some(frame) {
                return bad("a root or content frame the content does not give");
            }
            if id == ROOT {
                continue;
            }
            if world.depth(id).is_none_or(|d| d > limits::DEPTH) {
                return bad("frame chain does not reach the root within the depth limit");
            }
            if let FrameKind::Ship { owner } = frame.kind {
                if id < content_top || id >= world.registry.next_frame || frame.epoch == 0 {
                    return bad("ship frame id or epoch");
                }
                let Some(e) = entities.get(&owner) else {
                    return bad("ship frame without its ship");
                };
                if e.ship.as_ref().map(|s| s.frame) != Some(id) || e.frame != frame.parent {
                    return bad("ship frame does not match its ship");
                }
            }
        }
        if entities.len() > limits::LIVE
            || entities.len() + world.registry.tombstones.len() > limits::IDENTITY_SLOTS
        {
            return bad("entity limits");
        }
        for (&id, generation) in &world.registry.tombstones {
            if id.0 == 0 || *generation == 0 || entities.contains_key(&id) {
                return bad("tombstone");
            }
        }
        let max = flight::ANGULAR_MAX;
        for (id, e) in &entities {
            let ship_ok = match (&e.kind, &e.ship) {
                (Kind::Ship, Some(p)) => {
                    (e.content as usize) < world.content.vehicles()
                        && world.registry.frames.get(&p.frame).map(|f| f.kind)
                            == Some(FrameKind::Ship { owner: *id })
                        && p.model.tag == M::TAG
                        && M::decode_state(&p.model.bytes).is_ok()
                        && p.demand.is_none_or(|l| l.demand.valid())
                        && p.actuation.valid()
                        && (p.seat == Holder::VACANT
                            || entities.get(&p.seat.id).is_some_and(|h| {
                                h.kind == Kind::Body && h.generation == p.seat.generation
                            }))
                }
                (Kind::Body, None) => e.content == 0,
                _ => false,
            };
            if !ship_ok
                || e.generation == 0
                || e.membership == 0
                || !world.registry.frames.contains_key(&e.frame)
                || !position::in_range(e.pos)
                || !e.orientation.is_canonical()
                || e.angular.iter().any(|w| !(-max..=max).contains(w))
            {
                return bad("entity");
            }
        }
        for (id, e) in entities {
            world.exec.insert(id, e);
        }
        // The encoding is canonical: what was restored encodes to the same bytes.
        if world.encode() != bytes {
            return bad("registry encoding is not canonical");
        }
        Ok(world)
    }
}

impl uc_core::ruleset::CoreCodec for Never {
    fn encode(&self, _: &mut Vec<u8>) {
        match *self {}
    }
    fn decode(_: &[u8]) -> Result<Self, CodecError> {
        Err(CodecError("no per-entity inputs or events"))
    }
}

#[cfg(test)]
#[path = "world_frames_tests.rs"]
mod frames_tests;
