//! The world (WP-F1 §1–2, WP-F4, WP-F5): the executor's entities, the registry, and the session's content, under one
//! flight model. `apply` is the tick's first stage, one command at a time in log order against the state the previous
//! command left; `advance` runs stage 2 for every entity from the stage-1 snapshot, stages 3–5 per entity in
//! persistent-id order, then stage 6's grid crossings. Every precondition is checked here, at execution.
//!
//! Reframes carry an entity's pose, velocity, orientation and rates link by link through the frame tree (WP-F4 §2
//! "Rotating frames"): up from its frame to the common ancestor, then down to the target. Ship frames rotate with their
//! owner; content frames are static rigid transforms (WP-F3 §6), exact translations and F4's quantised rotation, except
//! a spinning body frame, whose orientation is a function of the tick (WP-F5 §2): the state labelled tick `k` uses
//! `q(k)`, so tick `k`'s stages 1–5 read `q(k − 1)` and its stage 6 `q(k)`.
use crate::{
    Never, Rules,
    command::{Code, Create, Fence, Incarnation, Op, Outcome},
    content::{Content, Extent},
    encoding,
    environment::{LINK_RATE_MAX, link_product_admitted, max_abs},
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

/// An intermediate velocity's bound between links, v-units (rotations need `|v| < 2⁸⁶`).
const VEL_WIDE: i128 = 1 << 66;

/// Each spinning body's link for one state label, computed once per body per tick (WP-F5 §2.1): its orientation, the
/// quantised matrix (row 5) and its rate in its own axes `R⁻¹ Ω` (row 6).
#[derive(Clone, Debug, Default)]
pub(crate) struct Spins {
    frames: BTreeMap<u32, (Quat, Mat, [i64; 3])>,
}

pub struct World<M: FlightModel = Reference> {
    exec: Executor<Rules<M>>,
    registry: Registry,
    content: Arc<Content>,
    /// The spinning bodies' links by state label, the latest two (WP-F5 row F5-6: each body's spin is evaluated once
    /// per tick and shared by stage 1's commands, stage 2's samples, stage 6's crossings and the publication). Derived
    /// from content and the label alone, so never part of the state.
    spin_cache: std::sync::Mutex<Vec<(u64, Arc<Spins>)>>,
    /// How many body-label spin evaluations this world has made (a diagnostic for F5-6).
    spin_evaluations: std::sync::atomic::AtomicU64,
    /// The incarnations an `index = 0` Abort settled in the executing tick (WP-F6 §6.6), and that tick: never state,
    /// never in a checkpoint; cleared when the tick ends.
    settled: (u64, std::collections::BTreeSet<(PersistId, u32)>),
    /// Spatial work counters (WP-F6 §12 "No spatial work"): diagnostics, never state.
    counters: Counters,
    /// WP-F8: the tick's snapshots the walkers read, the walker diagnostics, and the last tick whose stage 1 began (never
    /// state).
    walk_tick: walk_rules::WalkTick,
    walk_counts: walk_rules::WalkCounts,
    begun: u64,
    /// The entities the doors' and lifts' walker queries have examined (a diagnostic, never state).
    walker_scans: std::sync::atomic::AtomicU64,
    /// The state hash's scratch buffer: the last encoding it hashed, kept so that the next one is written into the same
    /// allocation (holistic review CORE-6). Derived, never state; its length is also `encode`'s reservation.
    hash_scratch: std::sync::Mutex<Vec<u8>>,
}

/// Spatial work and a leg's operations, counted for WP-F6 §12's transit test. Diagnostics only.
#[derive(Debug, Default)]
pub struct Counters {
    /// Stage-2 samples, gravity walks, frame links built, carries (motion and positions-only), containment tests and
    /// stage-6 crossing evaluations.
    pub samples: std::sync::atomic::AtomicU64,
    pub walks: std::sync::atomic::AtomicU64,
    pub links: std::sync::atomic::AtomicU64,
    pub carries: std::sync::atomic::AtomicU64,
    pub contains: std::sync::atomic::AtomicU64,
    pub crossings: std::sync::atomic::AtomicU64,
    /// A leg's step operations: closed-form speeds, 256-bit divisions, progress steps.
    pub speeds: std::sync::atomic::AtomicU64,
    pub divisions: std::sync::atomic::AtomicU64,
    pub progress: std::sync::atomic::AtomicU64,
}
/// A snapshot of [`Counters`].
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    pub samples: u64,
    pub walks: u64,
    pub links: u64,
    pub carries: u64,
    pub contains: u64,
    pub crossings: u64,
    pub speeds: u64,
    pub divisions: u64,
    pub progress: u64,
}
impl Counters {
    fn bump(c: &std::sync::atomic::AtomicU64) {
        c.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    }
    pub fn snapshot(&self) -> Counts {
        let r = |c: &std::sync::atomic::AtomicU64| c.load(std::sync::atomic::Ordering::Relaxed);
        Counts {
            samples: r(&self.samples),
            walks: r(&self.walks),
            links: r(&self.links),
            carries: r(&self.carries),
            contains: r(&self.contains),
            crossings: r(&self.crossings),
            speeds: r(&self.speeds),
            divisions: r(&self.divisions),
            progress: r(&self.progress),
        }
    }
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

/// A carried motion's commit, checked (`World::committable`): the narrowed velocity and rates, and the epochs it sets.
#[derive(Clone, Copy, Debug)]
struct Committable {
    vel: [i64; 3],
    angular: [i64; 3],
    membership: u64,
    own_epoch: Option<(u32, u64)>,
}

/// A position carried down a link once (WP-F5 §2.5): its parent-frame offset from the link's origin and the admitted
/// child position. An entry tests the position for containment and commits that same value.
#[derive(Clone, Copy, Debug)]
struct Candidate {
    d: Exact,
    pos: Exact,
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
    /// A spinning body frame (WP-F5 §2.4): `q = q(tick)`, `Ω` its fixed parent-frame rate (row F5-5) and `w = R⁻¹ Ω`
    /// its rate in its own axes; F4's ship-link equations with zero translation velocity.
    Spin {
        t: Exact,
        m: Mat,
        q: Quat,
        omega: [i64; 3],
        w: [i64; 3],
    },
}

fn sq_norm_within(v: [i128; 3], bound: i128) -> bool {
    v.iter().all(|c| c.abs() <= bound) && v.iter().map(|c| c * c).sum::<i128>() <= bound * bound
}

impl Link {
    /// `Ω = R_s ω_s` (rounded, row 9), checked against the rotating-link rate bound `‖Ω‖ ≤ 2⁴⁰`.
    fn omega(m: &Mat, w: [i64; 3]) -> Option<[i64; 3]> {
        let o = m.rotate(w.map(i128::from));
        sq_norm_within(o, LINK_RATE_MAX).then(|| o.map(|c| c as i64))
    }
    /// `Ω × d`, zero when the link does not rotate; `None` beyond the product bound (WP-F5 §2.4, replacing F4's
    /// `‖d‖ ≤ 2⁵²`): `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²`, one exact `u128` product. `Ω` has passed the rate check, so its
    /// largest component is at most 2⁴⁰, and `d` is a difference of admitted positions (below 2⁸⁷).
    fn cross(omega: [i64; 3], d: [i128; 3]) -> Option<[i128; 3]> {
        if omega == [0; 3] {
            return Some([0; 3]);
        }
        link_product_admitted(max_abs(omega.map(i128::from)), max_abs(d)).then(|| cross_term(omega, d))
    }

    /// The rotating part of a link: its matrix, orientation, translation velocity, parent-frame rate and own-axes
    /// rate; `None` for a link that does not rotate, `Some(None)` when a ship's rate fails the rate check.
    fn rotating(&self) -> Option<Option<(Mat, Quat, [i64; 3], [i64; 3], [i64; 3])>> {
        match *self {
            Link::Static(_) | Link::Rigid { .. } => None,
            Link::Ship { m, q, v, w, .. } => Some(Self::omega(&m, w).map(|omega| (m, q, v, omega, w))),
            Link::Spin { m, q, omega, w, .. } => Some(Some((m, q, [0; 3], omega, w))),
        }
    }
    fn origin(&self) -> Exact {
        match *self {
            Link::Static(t) | Link::Rigid { t, .. } | Link::Spin { t, .. } => t,
            Link::Ship { p, .. } => p,
        }
    }

    /// The link's orientation in its parent, `None` for a static (identity) link: what [`Link::up`] composes and
    /// [`Link::down`] composes with its conjugate (WP-F6 §5.2, §7.2: orientation alone, F4 row 9).
    fn quat(&self) -> Option<Quat> {
        match *self {
            Link::Static(_) => None,
            Link::Rigid { q, .. } | Link::Ship { q, .. } | Link::Spin { q, .. } => Some(q),
        }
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
            Link::Ship { .. } | Link::Spin { .. } => {
                let (r, q, v, omega, w) = self.rotating()??;
                let rr = r.rotate(m.pos);
                let ru = r.rotate(m.vel);
                let cross = Self::cross(omega, rr)?;
                let into_body = m.q.matrix().rotate_t(w.map(i128::from));
                Some(Motion {
                    pos: position::add(self.origin(), rr)?,
                    vel: std::array::from_fn(|i| i128::from(v[i]) + ru[i] + cross[i]),
                    q: q.compose(m.q),
                    w: std::array::from_fn(|i| m.w[i] + into_body[i]),
                })
            }
        }
    }

    /// A position alone, child to parent (WP-F3 §5.3's walk): no velocity, rate or offset bound is involved, so a
    /// rotating frame never decides a gravity query.
    fn up_position(&self, pos: Exact) -> Option<Exact> {
        match *self {
            Link::Static(t) => position::add(pos, t),
            Link::Rigid { t, m: r, .. } | Link::Spin { t, m: r, .. } => position::add(t, r.rotate(pos)),
            Link::Ship { p, m: r, .. } => position::add(p, r.rotate(pos)),
        }
    }

    /// A position alone, parent to child: exactly the position [`Link::down`] gives, admitted or `None`, with the offset
    /// from the link's origin it came from. An entry tests it (WP-F5 §2.5) and [`Link::down_from`] commits it.
    fn down_candidate(&self, pos: Exact) -> Option<Candidate> {
        let d = position::sub(pos, self.origin())?;
        let p = match *self {
            Link::Static(_) => d,
            Link::Rigid { m: r, .. } | Link::Spin { m: r, .. } | Link::Ship { m: r, .. } => r.rotate_t(d),
        };
        position::in_range(p).then_some(Candidate { d, pos: p })
    }

    /// [`Link::down`] with the position already carried: the candidate's position is the result's, and its offset
    /// gives the rate term; velocity, orientation and angular rate follow `down`'s formulas and checks.
    fn down_from(&self, m: Motion, c: Candidate) -> Option<Motion> {
        match *self {
            Link::Static(_) => Some(Motion { pos: c.pos, ..m }),
            Link::Rigid { m: r, q, .. } => Some(Motion {
                pos: c.pos,
                vel: r.rotate_t(m.vel),
                q: q.conjugate().compose(m.q),
                w: m.w,
            }),
            Link::Ship { .. } | Link::Spin { .. } => {
                let (r, q, v, omega, w) = self.rotating()??;
                let cross = Self::cross(omega, c.d)?;
                let rel: [i128; 3] = std::array::from_fn(|i| m.vel[i] - i128::from(v[i]) - cross[i]);
                let q_child = q.conjugate().compose(m.q);
                let into_body = q_child.matrix().rotate_t(w.map(i128::from));
                Some(Motion {
                    pos: c.pos,
                    vel: r.rotate_t(rel),
                    q: q_child,
                    w: std::array::from_fn(|i| m.w[i] - into_body[i]),
                })
            }
        }
    }

    /// A vector carried down this link: rotated by the transposed matrix (row 6, WP-F5 row F5-4), no translation and no
    /// rate term.
    fn rotate_down(&self, v: [i128; 3]) -> [i128; 3] {
        match *self {
            Link::Static(_) => v,
            Link::Rigid { m, .. } | Link::Spin { m, .. } | Link::Ship { m, .. } => m.rotate_t(v),
        }
    }

    /// A point and its linear velocity alone, parent to child (WP-F5 §4.4, row F5-12): exactly [`Link::down`]'s position
    /// and velocity, with its rate and product checks, but no orientation or angular rate is carried (code review r3:
    /// a carried rate could leave its bound through spinning links whose terms are all zero).
    fn down_point(&self, pos: Exact, vel: [i128; 3]) -> Option<(Exact, [i128; 3])> {
        match *self {
            Link::Static(t) => Some((position::sub(pos, t)?, vel)),
            Link::Rigid { t, m: r, .. } => {
                let d: [i128; 3] = std::array::from_fn(|i| pos[i] - t[i]);
                Some((r.rotate_t(d), r.rotate_t(vel)))
            }
            Link::Ship { .. } | Link::Spin { .. } => {
                let (r, _, v, omega, _) = self.rotating()??;
                let d = position::sub(pos, self.origin())?;
                let cross = Self::cross(omega, d)?;
                let rel: [i128; 3] = std::array::from_fn(|i| vel[i] - i128::from(v[i]) - cross[i]);
                Some((r.rotate_t(d), r.rotate_t(rel)))
            }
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
            Link::Ship { m: r, .. } | Link::Spin { m: r, .. } => {
                let d = position::sub(m.pos, self.origin())?;
                self.down_from(m, Candidate { d, pos: r.rotate_t(d) })
            }
        }
    }
}

/// The gravity source at a point (WP-F3 §5.3 as WP-F5 §3.1 amends it to the client's grid rule).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GravitySource {
    /// A body's gravity: inside its body grid and within its gravity range `R_out` (row 1).
    Body { frame: u32, surface_um_s2: i64 },
    /// A grid's own authored vector, nonzero and not inheriting, in that frame's coordinates (row 4).
    Grid { frame: u32, gravity_um_s2: [i64; 3] },
    /// No gravity: past the system root (row 7).
    Zero,
    /// The walk left the admitted range at some step: the sample is the vacuum and stage 6 skips the entity.
    OutOfRange,
}

/// A walk's result: the source, the frames whose links it climbed (the entity's frame first), and the position in the
/// source frame.
struct Walk {
    source: GravitySource,
    climbed: Chain,
    at: Exact,
}

/// Frames in chain order, held on the stack (holistic review CORE-3: the gravity walk and the frame chains run for
/// every entity every tick). A chain to the root holds at most `limits::DEPTH + 1` frames, and [`World::chain`] refuses
/// one longer after pushing one more.
#[derive(Clone, Copy, Debug)]
pub(crate) struct Chain {
    len: usize,
    frames: [u32; limits::DEPTH + 2],
}
impl Default for Chain {
    fn default() -> Self {
        Self { len: 0, frames: [0; limits::DEPTH + 2] }
    }
}
impl Chain {
    fn push(&mut self, frame: u32) {
        self.frames[self.len] = frame;
        self.len += 1;
    }
}
impl std::ops::Deref for Chain {
    type Target = [u32];
    fn deref(&self) -> &[u32] {
        &self.frames[..self.len]
    }
}
impl IntoIterator for Chain {
    type Item = u32;
    type IntoIter = std::iter::Take<std::array::IntoIter<u32, { limits::DEPTH + 2 }>>;
    fn into_iter(self) -> Self::IntoIter {
        self.frames.into_iter().take(self.len)
    }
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
/// An entity's motion as a carry's start.
fn motion_of(e: &Entity) -> Motion {
    Motion {
        pos: e.pos,
        vel: e.vel.map(i128::from),
        q: e.orientation,
        w: e.angular.map(i128::from),
    }
}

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
            spin_cache: Default::default(),
            spin_evaluations: Default::default(),
            settled: Default::default(),
            counters: Default::default(),
            walk_tick: Default::default(),
            walk_counts: Default::default(),
            walker_scans: Default::default(),
            hash_scratch: Default::default(),
            begun: 0,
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
    /// The canonical encoding (WP-F1 §4; `encoding::VERSION`).
    pub fn encode(&self) -> Vec<u8> {
        // As long as the last state hashed: a state's encoding rarely grows much between two calls.
        let reserve = self.hash_scratch.lock().map_or(0, |s| s.len());
        let mut out = Vec::with_capacity(reserve);
        encoding::encode_into(&mut out, &self.registry, self.exec.states().iter());
        out
    }
    /// The state hash: BLAKE3 over the canonical encoding (`docs/04-persistent-universe.md` §3), which is written into
    /// this world's scratch buffer and hashed in one piece, so a publication allocates nothing for it once the buffer
    /// holds a state of this size.
    pub fn state_hash(&self) -> [u8; 32] {
        let mut scratch = self.hash_scratch.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
        encoding::encode_into(&mut scratch, &self.registry, self.exec.states().iter());
        *blake3::hash(&scratch).as_bytes()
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

    /// Stages 2–6 of tick `k` (WP-F5 §2.4, §3.1):
    /// - stage 2 for every entity first, from the state stage 1 left (the stage-1 snapshot) and the state label
    ///   `k − 1`, so a passenger's sample never depends on which entity steps first;
    /// - stages 3–5 per entity in persistent-id order, each with its own sample as its one input;
    /// - stage 6, the rule-generated grid crossings at `q(k)`, in persistent-id order, each reading only its own state
    ///   and the content frames.
    ///
    /// WP-F6 §7.3: a ship in Transit skips stages 2, 3 and 5 and F5's crossings; its leg's tick (stage 4q) replaces
    /// stage 4, and on the leg's last tick its arrival or drop-out replaces stage 6. Stage 3q (spool, calibration,
    /// cooldown) runs for every other ship after stage 2, in persistent-id order, from the stage-1 snapshot. A ship
    /// settled in stage 1 (an `index = 0` Abort) skips stages 2–6. Returns the quantum events of stages 3q and 6, in
    /// emission order.
    pub fn advance(&mut self, tick: Tick) -> Vec<crate::quantum::Event> {
        self.begin_tick(tick.0);
        // WP-F8: the snapshots the walkers read — each ship's pose after stage 1, each lift's offset before stage 4.
        let mut snapshot = walk_rules::WalkTick { tick: tick.0, ..Default::default() };
        for (id, e) in self.exec.states() {
            if let Some(part) = &e.ship {
                snapshot.poses.insert(*id, (e.pos, e.orientation));
                let si = self.ship_interior(e.content);
                if !si.lifts.is_empty() {
                    let offsets = (0..si.lifts.len() as u32)
                        .map(|l| Self::carriage_offset(&si, l, &si.lift(&part.lifts, l), tick.0.saturating_sub(1)))
                        .collect();
                    snapshot.carriages.insert(*id, offsets);
                }
            }
        }
        self.walk_tick = snapshot;
        let ids: Vec<PersistId> = self.exec.states().keys().copied().collect();
        let before = self.spins(tick.0.saturating_sub(1));
        if self.settled.0 != tick.0 {
            self.settled = (tick.0, Default::default());
        }
        #[derive(Clone, Copy, PartialEq, Eq)]
        enum Column {
            Ordinary,
            Transit,
            Settled,
        }
        let columns: Vec<Column> = ids
            .iter()
            .map(|id| {
                let e = &self.exec.states()[id];
                if self.settled.1.contains(&(*id, e.generation)) {
                    Column::Settled
                } else if e.ship.as_ref().is_some_and(|s| s.quantum.in_transit()) {
                    Column::Transit
                } else {
                    Column::Ordinary
                }
            })
            .collect();
        let samples: Vec<(Environment, bool)> = ids
            .iter()
            .zip(&columns)
            .map(|(id, c)| match c {
                Column::Ordinary => self.sample(&self.exec.states()[id], &before),
                _ => (Environment::default(), true),
            })
            .collect();
        let mut events = Vec::new();
        for (id, c) in ids.iter().zip(&columns) {
            if *c == Column::Ordinary && self.exec.states()[id].ship.is_some() {
                self.stage_3q(*id, tick.0, &before, &mut events);
            }
        }
        let walkers: std::collections::BTreeSet<PersistId> =
            ids.iter().copied().filter(|id| self.exec.states()[id].walker.is_some()).collect();
        for ((id, (env, _)), c) in ids.iter().zip(&samples).zip(&columns) {
            match c {
                Column::Ordinary if walkers.contains(id) => {}
                Column::Ordinary => {
                    let content = &*self.content;
                    self.exec.step_entity(*id, tick, &[*env], content).expect("a listed entity steps");
                }
                Column::Transit => self.stage_4q(*id),
                Column::Settled => {}
            }
        }
        // WP-F8 §4.1: stage 4 the lifts, then the walkers' stages 3–5 in persistent-id order.
        self.stage_4_lifts(tick.0);
        let walker_samples: BTreeMap<PersistId, (Environment, bool)> =
            ids.iter().zip(&samples).filter(|(id, _)| walkers.contains(id)).map(|(id, s)| (*id, *s)).collect();
        self.stage_walkers(tick.0, &walker_samples);
        let after = self.spins(tick.0);
        let grounded_at_start: BTreeMap<PersistId, bool> = walkers
            .iter()
            .filter_map(|id| self.exec.states().get(id).map(|e| (*id, e.walker.as_ref().is_some_and(|w| w.grounded))))
            .collect();
        let contact_before = self.contact_ships(tick.0);
        let ship_frames = |w: &Self| -> Vec<(PersistId, u32)> { w.exec.states().iter().filter(|(_, e)| e.ship.is_some()).map(|(id, e)| (*id, e.frame)).collect() };
        let ships_before = ship_frames(self);
        let mut skip_walkers = std::collections::BTreeSet::new();
        for ((id, (_, skip)), c) in ids.iter().zip(&samples).zip(&columns) {
            match c {
                Column::Ordinary if *skip && walkers.contains(id) => {
                    skip_walkers.insert(*id);
                }
                Column::Ordinary if !skip => self.crossings(*id, &after, grounded_at_start.get(id).copied()),
                Column::Transit => self.stage_6q(*id, tick.0, &after, &mut events),
                _ => {}
            }
        }
        // WP-F8 §4.1 stage 6: the walker membership crossings, then the sensors, deferred closes and settling.
        self.walker_crossings(&after, &grounded_at_start, &skip_walkers);
        // Only a ship that changed frames can take a support out of a walker's contact set (a relocated walker's is cleared).
        if ship_frames(self) != ships_before {
            self.reconcile_supports(tick.0);
        }
        self.stage_6_doors(tick.0);
        self.arrival_check(&contact_before, &skip_walkers, tick.0);
        self.settled.1.clear();
        events
    }

    /// The spatial work counters (WP-F6 §12): diagnostics.
    pub fn counters(&self) -> Counts {
        self.counters.snapshot()
    }

    /// Stage 1 of `tick`: one command, applied completely. A reframe reads the state labelled `tick − 1`.
    pub fn apply(&mut self, op: &Op, tick: Tick) -> Outcome {
        if self.settled.0 != tick.0 {
            self.settled = (tick.0, Default::default());
        }
        self.begin_tick(tick.0);
        match *op {
            Op::Walk(f, w) => self.walk_op(f, w, tick.0),
            Op::DoorOrder { ship, aperture, action, access, .. } => self.door_order(ship, aperture, action, access, tick.0),
            Op::LiftCall { ship, lift, stop, close, source, .. } => self.lift_call(ship, lift, stop, close, source, tick.0),
            Op::Create(c) => self.create(c),
            Op::Destroy(f) => self.destroy(f),
            Op::Reframe(f, frame) => match self.fence(&f) {
                Ok(e) if self.immovable(f.entity, e) => Outcome::of(Code::Denied, f.entity, e.generation),
                _ => self.reframe(f, frame, &self.spins(tick.0.saturating_sub(1))),
            },
            Op::Quantum { ship, pilot, epoch, action, destination } => {
                self.quantum_order(ship, pilot, epoch, action, destination, tick.0)
            }
            Op::Thrust(f, dv) => match self.fence(&f) {
                Err(o) => o,
                Ok(e) if self.immovable(f.entity, e) => Outcome::of(Code::Denied, f.entity, e.generation),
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
    fn chain(&self, mut frame: u32) -> Option<Chain> {
        let mut out = Chain::default();
        while frame != ROOT {
            out.push(frame);
            frame = self.registry.frames.get(&frame)?.parent;
            if out.len() > limits::DEPTH + 1 {
                return None;
            }
        }
        Some(out)
    }

    /// The spinning bodies' links for a label the simulation steps through (WP-F5 §2.1, §2.4, row F5-6): tick `k`'s
    /// stage 1 and stage 2 use `k − 1`, its stage 6 and publication `k`. Computed once per label and pinned: the cache
    /// holds the two latest simulation labels, which only the simulation replaces, so a tick's commands, samples,
    /// crossings and publication share them.
    pub(crate) fn spins(&self, tick: u64) -> Arc<Spins> {
        let mut cache = self.spin_cache.lock().unwrap_or_else(|e| e.into_inner());
        if let Some((_, s)) = cache.iter().find(|(t, _)| *t == tick) {
            return s.clone();
        }
        let s = Arc::new(self.evaluate_spins(tick));
        if cache.len() == 2 {
            cache.remove(0);
        }
        cache.push((tick, s.clone()));
        s
    }

    /// Pin the label of the state a host publishes (WP-F5 §2.6): the simulation's current label, which the next
    /// tick's stages 1 and 2 read. A host calls it once before its publication reads each frame's
    /// [`World::content_orientation`], so a fresh or restored world evaluates each spinning body once for that label
    /// and the next step reuses it (code review r5).
    pub fn pin_label(&self, tick: u64) {
        self.spins(tick);
    }

    /// The links for a public query at any label (`content_orientation`, `environment`, `gravity_source`): a pinned
    /// simulation label is shared; any other label is evaluated without entering the cache, so a query never evicts
    /// the simulation's labels (code review r4).
    fn queried_spins(&self, tick: u64) -> Arc<Spins> {
        let cached = self.spin_cache.lock().unwrap_or_else(|e| e.into_inner()).iter().find(|(t, _)| *t == tick).map(|(_, s)| s.clone());
        cached.unwrap_or_else(|| Arc::new(self.evaluate_spins(tick)))
    }

    /// How many times a spinning body's orientation has been evaluated (one per body per new state label).
    pub fn spin_evaluations(&self) -> u64 {
        self.spin_evaluations.load(std::sync::atomic::Ordering::Relaxed)
    }

    fn evaluate_spins(&self, tick: u64) -> Spins {
        let n = self.content.spinning().count() as u64;
        self.spin_evaluations.fetch_add(n, std::sync::atomic::Ordering::Relaxed);
        let frames = self
            .content
            .spinning()
            .map(|f| {
                let body = f.body.expect("a spinning frame is a body");
                let q = body.orientation(f.orientation, tick);
                let m = q.matrix();
                let w = m.rotate_t(body.omega.map(i128::from)).map(|c| c as i64);
                (f.id, (q, m, w))
            })
            .collect();
        Spins { frames }
    }

    /// A content frame's orientation in its parent for the state labelled `tick`: `q(tick)` for a spinning body, its
    /// stored words otherwise (WP-F5 §2.6: what `UcFrame.orientation` publishes). `None` for a frame that is not a
    /// content frame.
    pub fn content_orientation(&self, frame: u32, tick: u64) -> Option<Quat> {
        let f = self.content.frame(frame)?;
        Some(match f.body {
            Some(b) if b.period_ms != 0 => self.queried_spins(tick).frames[&frame].0,
            _ => f.orientation,
        })
    }

    /// A frame's transform in its parent, for the state the spins were computed for.
    fn link(&self, frame: u32, spins: &Spins) -> Option<Link> {
        Counters::bump(&self.counters.links);
        Some(match self.registry.frames.get(&frame)?.kind {
            FrameKind::Root => Link::Static([0; 3]),
            FrameKind::Content { translation, .. } if spins.frames.contains_key(&frame) => {
                let (q, m, w) = spins.frames[&frame];
                let omega = self.content.body(frame).expect("a spinning frame is a body").omega;
                Link::Spin { t: translation, m, q, omega, w }
            }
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

    /// The gravity walk (WP-F3 §5.3 as WP-F5 §3.1 amends it): from `frame` up through its ancestors, nearest first,
    /// carrying the position into each one's coordinates (positions only, so no rate or offset bound decides it); at
    /// each frame the first matching row decides:
    /// 1. a body frame, inside its grid and within `R_out`: **Body**;
    /// 2. a body frame otherwise: continue to the parent;
    /// 3. another frame with a grid, outside its extent: continue;
    /// 4. inside, with a nonzero vector that does not inherit: **Grid** (the client's grid rule, Sourced);
    /// 5. inside, with a zero vector or inheriting: continue to the parent (the parent's gravity, rotated in, never
    ///    added);
    /// 6. a frame without a grid: continue;
    /// 7. past the system root: **Zero**.
    fn walk(&self, frame: u32, pos: Exact, spins: &Spins, skip_own_ship: bool) -> Walk {
        Counters::bump(&self.counters.walks);
        let out = |climbed| Walk { source: GravitySource::OutOfRange, climbed, at: [0; 3] };
        if !position::in_range(pos) || !self.registry.frames.contains_key(&frame) {
            return out(Chain::default());
        }
        let mut climbed = Chain::default();
        let (mut f, mut p) = (frame, pos);
        loop {
            // WP-F8 §5.1: a ship frame whose `interior` grid has a nonzero, non-inheriting gravity is its source over the
            // whole frame — skipped for a walker at its own frame that meets the exit condition (finding r11-8).
            if let Some(FrameKind::Ship { owner }) = self.registry.frames.get(&f).map(|x| x.kind)
                && !(skip_own_ship && f == frame)
                && let Some(e) = self.exec.states().get(&owner)
                && let Some(g) = self.content.vehicle_interior(e.content).and_then(|i| i.grid.as_ref())
                && g.gravity_um_s2 != [0; 3]
                && !g.inherit
            {
                return Walk { source: GravitySource::Grid { frame: f, gravity_um_s2: g.gravity_um_s2 }, climbed, at: p };
            }
            if let Some(c) = self.content.frame(f) {
                match (c.body, c.grid) {
                    (Some(b), Some(g)) => {
                        if contains(g.extent, p) && !b.beyond_atmosphere(p) {
                            let source = GravitySource::Body { frame: f, surface_um_s2: b.surface_gravity_um_s2 };
                            return Walk { source, climbed, at: p };
                        }
                    }
                    (None, Some(g)) if contains(g.extent, p) && g.gravity_um_s2 != [0; 3] && !g.inherit => {
                        let source = GravitySource::Grid { frame: f, gravity_um_s2: g.gravity_um_s2 };
                        return Walk { source, climbed, at: p };
                    }
                    _ => {}
                }
            }
            if f == ROOT {
                return Walk { source: GravitySource::Zero, climbed, at: p };
            }
            let Some(next) = self.link(f, spins).and_then(|l| l.up_position(p)).filter(|&q| position::in_range(q))
            else {
                return out(climbed);
            };
            climbed.push(f);
            p = next;
            f = self.registry.frames[&f].parent;
        }
    }

    /// Which gravity source governs a point of `frame` in the state labelled `tick` (WP-F3 §5.3, WP-F5 §3.1).
    pub fn gravity_source(&self, frame: u32, pos: Exact, tick: u64) -> GravitySource {
        self.walk(frame, pos, &self.queried_spins(tick), false).source
    }

    /// A point of `frame` carried link by link into frame `to` in the state labelled `tick`, exactly as a reframe
    /// carries an entity at rest there (WP-F1, WP-F5 §2.4); `None` where a link refuses it. For F7's rules, the bots and
    /// the star-frame trajectory checks (code review r5); `None` for an input outside the admitted range (r6).
    pub fn carry_position(&self, frame: u32, pos: Exact, to: u32, tick: u64) -> Option<Exact> {
        // The input is admitted first (code review r6): a same-frame query crosses no link, and a link's products are
        // bounded only for admitted operands.
        if !position::in_range(pos) {
            return None;
        }
        let m = Motion { pos, vel: [0; 3], q: Quat::IDENTITY, w: [0; 3] };
        self.carry(m, frame, to, &self.queried_spins(tick)).map(|m| m.pos)
    }

    /// The environment sample of `entity` in the state labelled `tick` (WP-F5 §3.1): what stage 2 hands its flight
    /// model, and what F7's rules and the bots ask. During tick `k`'s stages 2–5 the state is labelled `k − 1`.
    pub fn environment(&self, entity: PersistId, tick: u64) -> Option<Environment> {
        let e = self.exec.states().get(&entity)?;
        // WP-F6 §7.3: a ship in Transit has no environment: the vacuum, computed from nothing.
        if e.ship.as_ref().is_some_and(|s| s.quantum.in_transit()) {
            return Some(Environment::default());
        }
        Some(self.sample(e, &self.queried_spins(tick)).0)
    }

    /// Stage 2 for one entity (WP-F5 §3.1, §4.1, §4.4), and whether stage 6 skips it (an `OutOfRange` walk).
    /// - **Gravity:** the walk's source; a body's law at the walk's position in the body frame, or a grid's authored
    ///   vector; carried down each climbed link with `rotate_t` (row F5-4), no translation and no rate term.
    /// - **Atmosphere:** the nearest body ancestor's, decided by position: outside its `R_out` sphere (per axis first),
    ///   an airless body, or a position that cannot be carried up is the vacuum. Inside, the air at rest in the body
    ///   frame carried down to the entity's frame with F4's link algebra is the wind (exactly zero through content
    ///   links); a refused carry or a wind beyond `i64` is the atmospheric vacuum, gravity kept. The density is the
    ///   body's law at the position in the body frame (§4.2 steps 3–5), computed before the air's velocity (step 6).
    fn sample(&self, e: &Entity, spins: &Spins) -> (Environment, bool) {
        Counters::bump(&self.counters.samples);
        let skip = e.walker.is_some() && matches!(self.registry.frames.get(&e.frame).map(|f| f.kind), Some(FrameKind::Ship { .. })) && self.exit_condition(e);
        let walk = self.walk(e.frame, e.pos, spins, skip);
        let vector = match walk.source {
            GravitySource::OutOfRange => return (Environment::default(), true),
            GravitySource::Zero => None,
            GravitySource::Body { frame, .. } => {
                let b = self.content.body(frame).expect("a body source is a body frame");
                Some(b.gravity(walk.at).map(i128::from))
            }
            GravitySource::Grid { gravity_um_s2, .. } => Some(gravity_um_s2.map(i128::from)),
        };
        let mut env = Environment::default();
        if let Some(mut g) = vector {
            for &f in walk.climbed.iter().rev() {
                g = self.link(f, spins).expect("a climbed frame has a link").rotate_down(g);
            }
            // Bounded below 2³¹ by admission (§3.1): authored components ≤ 2³⁰, sixteen quantised rotations.
            env.gravity = g.map(|c| c as i64);
        }
        self.atmosphere(e, spins, &mut env);
        (env, false)
    }

    /// §4.1–4.4: the atmosphere's membership and the air's velocity in the entity's frame.
    fn atmosphere(&self, e: &Entity, spins: &Spins, env: &mut Environment) {
        let Some(chain) = self.chain(e.frame) else { return };
        let Some(depth) = chain.iter().position(|&f| self.content.body(f).is_some()) else { return };
        let body_frame = chain[depth];
        let rule = self.content.body(body_frame).expect("a body frame");
        let mut p = e.pos;
        for &f in &chain[..depth] {
            match self.link(f, spins).and_then(|l| l.up_position(p)).filter(|&q| position::in_range(q)) {
                Some(next) => p = next,
                None => return,
            }
        }
        if rule.atmosphere.is_none() || rule.beyond_atmosphere(p) {
            return;
        }
        let density = rule.density_mg(p);
        // The air at rest at that point, carried down link by link to the entity's frame: the position stays admitted
        // and the velocity within 2⁶⁶ between links, as in a reframe.
        let (mut at, mut air) = (p, [0i128; 3]);
        for &f in chain[..depth].iter().rev() {
            match self.link(f, spins).and_then(|l| l.down_point(at, air)) {
                Some((q, v)) if position::in_range(q) && v.iter().all(|c| c.abs() <= VEL_WIDE) => (at, air) = (q, v),
                _ => return,
            }
        }
        let mut wind = [0i64; 3];
        for (out, v) in wind.iter_mut().zip(air) {
            match i64::try_from(v) {
                Ok(v) => *out = v,
                Err(_) => return,
            }
        }
        env.in_atmosphere = true;
        env.density = density;
        env.wind = wind;
    }

    /// Stage 6 for one entity (WP-F5 §2.5): exits first, while its frame is a body frame and its position lies beyond
    /// `r + h`; then entries, while a child body of its frame contains its position carried down that body's link.
    /// Each step is one ordinary reframe at `q(k)`, committed on its own; the first refused step ends the loop. Each
    /// phase is bounded by the frame depth on its own.
    /// A walker's crossings use the walker relocation (WP-F8 §5.2): `walker` is its grounded flag at the start of this
    /// stage 6 (`None` for any other entity).
    fn crossings(&mut self, id: PersistId, spins: &Spins, walker: Option<bool>) {
        Counters::bump(&self.counters.crossings);
        // The entity is read in place and copied only for a step that is taken (holistic review CORE-3: almost no
        // tick crosses anything).
        for _ in 0..=limits::DEPTH {
            let e = &self.exec.states()[&id];
            let Some(rule) = self.content.body(e.frame) else { break };
            if !rule.beyond_exit_band(e.pos) {
                break;
            }
            let parent = self.registry.frames[&e.frame].parent;
            let moved = match walker {
                Some(grounded) => self.walker_relocate(id, parent, spins, true, grounded),
                None => {
                    let e = e.clone();
                    self.relocate(id, &e, parent, spins)
                }
            };
            if !moved {
                return;
            }
        }
        for _ in 0..=limits::DEPTH {
            let e = &self.exec.states()[&id];
            // The containment test's candidate is the position committed (code review r4): carried once.
            let into = self.content.child_bodies(e.frame).iter().copied().find_map(|b| {
                let rule = self.content.body(b).expect("a child body");
                let link = self.link(b, spins)?;
                let c = link.down_candidate(e.pos)?;
                Counters::bump(&self.counters.contains);
                contains(Extent::Sphere(rule.grid_radius()), c.pos).then_some((b, link, c))
            });
            let Some((into, link, c)) = into else { break };
            let moved = match walker {
                Some(grounded) => self.walker_relocate(id, into, spins, true, grounded),
                None => {
                    let e = e.clone();
                    self.enter(id, &e, into, &link, c)
                }
            };
            if !moved {
                return;
            }
        }
    }

    /// An entity's motion carried from frame `from` to frame `to`, link by link through their common ancestor.
    fn carry(&self, m: Motion, from: u32, to: u32, spins: &Spins) -> Option<Motion> {
        Counters::bump(&self.counters.carries);
        let up = self.chain(from)?;
        let down = self.chain(to)?;
        // The common ancestor: the first frame of `to`'s chain (or the root) that is on `from`'s.
        let common = down.iter().copied().find(|f| up.contains(f)).unwrap_or(ROOT);
        let mut m = m;
        for &f in up.iter().take_while(|&&f| f != common) {
            m = self.link(f, spins)?.up(m)?;
            if !bounded(&m) {
                return None;
            }
        }
        let below = down.iter().take_while(|&&f| f != common).count();
        for &f in down[..below].iter().rev() {
            m = self.link(f, spins)?.down(m)?;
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
        let (Some(mut orientation), Some(vel)) = (Quat::from_raw(c.orientation), position::velocity_from_mm_s(c.vel_mm_s))
        else {
            return denied(c.id);
        };
        let mut walker = None;
        let ship_frame = match c.kind {
            Kind::Ship => {
                if c.content as usize >= self.content.vehicles()
                    || depth + 1 > limits::DEPTH
                    || self.registry.next_frame == u32::MAX
                    || !self.within_reserves(c.content)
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
            // WP-F8 §7.1: an actor ordinal, a pure yaw (its facing, the stored orientation F8-3's quaternion of it), the
            // velocity within ±100 m/s per axis and the feet within ±2²² mm of the frame's origin.
            Kind::Walker => {
                let Some(facing) = crate::walk::input::facing_of_create(c.orientation) else {
                    return denied(c.id);
                };
                if c.content as usize >= self.content.actors()
                    || vel.iter().any(|v| v.abs() > crate::walk::input::VEL_MAX)
                    || c.pos_mm.iter().any(|p| p.unsigned_abs() > crate::walk::POSITION_MAX_MM as u64)
                {
                    return denied(c.id);
                }
                orientation = crate::walk::input::facing_quat(facing);
                walker = Some(crate::registry::WalkerPart::created(facing));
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
                quantum: Default::default(),
                apertures: BTreeMap::new(),
                lifts: BTreeMap::new(),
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
                walker,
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

    fn reframe(&mut self, f: Fence, to: u32, spins: &Spins) -> Outcome {
        let e = match self.fence(&f) {
            Err(o) => return o,
            Ok(e) => e.clone(),
        };
        let code = if self.relocate(f.entity, &e, to, spins) { Code::Applied } else { Code::Denied };
        Outcome::of(code, f.entity, e.generation)
    }

    /// Move an entity into frame `to`, carrying its motion link by link at the spins' state: the one rule behind a
    /// command reframe (WP-F1) and a stage-6 crossing (WP-F5 §2.5). Every denial leaves the state untouched: the
    /// depth limit, a cycle, a carry the links refuse, a result beyond the admitted range or the angular bound, an
    /// exhausted membership or own-frame epoch.
    fn relocate(&mut self, id: PersistId, e: &Entity, to: u32, spins: &Spins) -> bool {
        if !self.may_move(e, to) {
            return false;
        }
        let Some(m) = self.carry(motion_of(e), e.frame, to, spins) else {
            return false;
        };
        self.commit(id, e, to, m)
    }

    /// A stage-6 entry into the child body `to` of the entity's frame (WP-F5 §2.5): the one-link carry from the
    /// candidate its containment test computed, then [`World::relocate`]'s checks and commit.
    fn enter(&mut self, id: PersistId, e: &Entity, to: u32, link: &Link, c: Candidate) -> bool {
        if !self.may_move(e, to) {
            return false;
        }
        match link.down_from(motion_of(e), c) {
            Some(m) if bounded(&m) => self.commit(id, e, to, m),
            _ => false,
        }
    }

    /// The frame checks of a move to `to`: the depth limit, the same frame, a ship into its own subtree.
    fn may_move(&self, e: &Entity, to: u32) -> bool {
        let Some(depth) = self.depth(to) else {
            return false;
        };
        if to == e.frame {
            return false;
        }
        match &e.ship {
            Some(ship) => !self.within(to, ship.frame) && depth + 1 + self.height(ship.frame) <= limits::DEPTH,
            None => true,
        }
    }

    /// Commit a carried motion to `to`, or refuse it untouched: the admitted range, the angular bound, the velocity
    /// width, an exhausted membership or own-frame epoch.
    fn commit(&mut self, id: PersistId, e: &Entity, to: u32, m: Motion) -> bool {
        match self.committable(e, m) {
            Some(c) => {
                self.apply_commit(id, to, m, c);
                true
            }
            None => false,
        }
    }

    /// Every check of [`World::commit`] without committing (WP-F6 §7.1: refusal 14 computes the departure reframe
    /// first): the admitted range, the angular bound, the velocity width, an exhausted membership or own-frame epoch.
    fn committable(&self, e: &Entity, m: Motion) -> Option<Committable> {
        let max = i128::from(flight::ANGULAR_MAX);
        if !position::in_range(m.pos) || m.w.iter().any(|w| w.abs() > max) {
            return None;
        }
        let mut vel = [0i64; 3];
        for (out, &v) in vel.iter_mut().zip(&m.vel) {
            *out = i64::try_from(v).ok()?;
        }
        let angular = m.w.map(|w| w as i64);
        let membership = e.membership.checked_add(1)?;
        let own_epoch = match &e.ship {
            Some(ship) => Some((ship.frame, self.registry.frames[&ship.frame].epoch.checked_add(1)?)),
            None => None,
        };
        Some(Committable { vel, angular, membership, own_epoch })
    }

    fn apply_commit(&mut self, id: PersistId, to: u32, m: Motion, c: Committable) {
        let Committable { vel, angular, membership, own_epoch } = c;
        if let Some((own, epoch)) = own_epoch {
            let frame = self.registry.frames.get_mut(&own).expect("a ship's frame exists");
            frame.parent = to;
            frame.epoch = epoch;
        }
        self.exec.update(id, |e| {
            e.frame = to;
            e.membership = membership;
            e.pos = m.pos;
            e.vel = vel;
            e.orientation = m.q;
            e.angular = angular;
        });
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
    /// checkpoint, WP-F4 §2), as the state at the end of tick `tick` (`K`, the checkpoint's tick): WP-F6 §8.2's quantum
    /// checks and §15's F4 amendments read it.
    pub fn restore(content: Arc<Content>, seed: UniverseSeed, bytes: &[u8], tick: u64) -> Result<Self, CodecError> {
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
            spin_cache: Default::default(),
            spin_evaluations: Default::default(),
            settled: Default::default(),
            counters: Default::default(),
            walk_tick: Default::default(),
            walk_counts: Default::default(),
            walker_scans: Default::default(),
            hash_scratch: Default::default(),
            begun: tick,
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
                (Kind::Body, None) => e.content == 0 && e.walker.is_none(),
                (Kind::Walker, None) => e.walker.is_some() && (e.content as usize) < world.content.actors(),
                _ => false,
            } && (e.kind == Kind::Walker) == e.walker.is_some();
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
            // WP-F6 §15's amendments to F4's restore checks: every live ship's membership and own-frame epochs are
            // equal; a pilot epoch of 0 has no holder; a present latch's remaining hold is at most F4's limit, its pilot
            // non-zero and its epoch in `1 ..= ship.pilot.epoch`.
            if let Some(p) = &e.ship {
                if world.registry.frames[&p.frame].epoch != e.membership {
                    return bad("a ship's membership and frame epochs differ");
                }
                if p.pilot.epoch == 0 && p.pilot.holder != 0 {
                    return bad("a pilot holder at epoch 0");
                }
                if let Some(l) = p.demand
                    && (l.expires.saturating_sub(tick) > u64::from(HOLD_MAX)
                        || l.pilot == 0
                        || !(1..=p.pilot.epoch).contains(&l.epoch))
                {
                    return bad("a latched demand's hold or authority");
                }
            }
        }
        for (id, e) in entities {
            world.exec.insert(id, e);
        }
        // The encoding is canonical: what was restored encodes to the same bytes.
        if world.encode() != bytes {
            return bad("registry encoding is not canonical");
        }
        // WP-F6 §8.2: every ship's quantum state, well-formed and closed under stepping.
        for (id, e) in world.exec.states() {
            if e.ship.is_some() {
                world.validate_quantum(*id, e, tick).map_err(CodecError)?;
            }
        }
        // WP-F8 §2.4, §6.2, §6.3: the walkers, the ships' sparse rows and the global reserves.
        world.validate_f8(tick).map_err(CodecError)?;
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

/// The quantum drive's stages (WP-F6): orders and departure (stage 1), spool, calibration and cooldown (3q), the leg's
/// tick (4q), arrival and drop-out (6), and restore's quantum checks.
#[path = "world_quantum.rs"]
mod quantum_rules;
pub use quantum_rules::QuantumView;

/// WP-F8: doors and lifts in the tick (stage 1 orders and calls, stage 4 lifts, stage 6 sensors and settling).
#[path = "world_aboard.rs"]
mod aboard_rules;
pub use aboard_rules::{ApertureView, LiftView};

/// WP-F8: the walkers in the tick (`UC_WALK`, stages 3–5, stage 6 crossings, the walker relocation).
#[path = "world_walk.rs"]
mod walk_rules;

#[cfg(test)]
#[path = "world_stage_tests.rs"]
mod stage_tests;
pub use walk_rules::WalkCounts;

/// WP-F8 §8 at runtime (note i29): a seat exit's floor against the walker's full contact set.
#[path = "world_exit.rs"]
mod exit_rules;
pub use exit_rules::{SeatExit, SeatExitRefused};

#[cfg(test)]
#[path = "world_frames_tests.rs"]
mod frames_tests;

#[cfg(test)]
#[path = "world_env_tests.rs"]
mod env_tests;

/// WP-F8: restore's checks of the walkers, the ships' sparse rows and the global reserves.
#[path = "world_f8_restore.rs"]
mod f8_restore;
