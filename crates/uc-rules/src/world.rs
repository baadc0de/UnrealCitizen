//! The world (WP-F1 §1–2): the executor's entities, the registry, and the session's content. `apply` is the tick's
//! first stage, one command at a time in log order against the state the previous command left; `advance` runs stages
//! 2–6 per entity in persistent-id order. Every precondition is checked here, at execution.
use crate::{
    Never, Rules,
    command::{Code, Create, Fence, Op, Outcome},
    content::Content,
    encoding,
    position::{self, Exact},
    registry::{Entity, Frame, FrameKind, Holder, Kind, ModelState, ROOT, Registry, ShipPart, limits},
};
use std::{collections::BTreeMap, sync::Arc};
use uc_core::{executor::Executor, ruleset::CodecError};
use uc_protocol::{PersistId, Tick, UniverseSeed};

pub struct World {
    exec: Executor<Rules>,
    registry: Registry,
    content: Arc<Content>,
}

impl World {
    /// An empty registry: the root frame and the content frames.
    pub fn new(content: Arc<Content>, seed: UniverseSeed) -> Self {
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
                    },
                },
            );
        }
        let next_frame = frames.keys().next_back().map_or(1, |&id| id.saturating_add(1));
        Self {
            exec: Executor::new(Rules, seed),
            registry: Registry {
                mint: 1,
                next_frame,
                tombstones: BTreeMap::new(),
                frames,
            },
            content,
        }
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
    /// The canonical encoding (WP-F1 §4).
    pub fn encode(&self) -> Vec<u8> {
        encoding::encode(&self.registry, self.exec.states().iter())
    }
    pub fn state_hash(&self) -> [u8; 32] {
        *blake3::hash(&self.encode()).as_bytes()
    }

    /// Stages 2–6 for every entity, in persistent-id order. In F1 only integration acts.
    pub fn advance(&mut self, tick: Tick) {
        let ids: Vec<PersistId> = self.exec.states().keys().copied().collect();
        let content = &*self.content;
        for id in ids {
            self.exec
                .step_entity(id, tick, &[], content)
                .expect("a listed entity steps");
        }
    }

    /// Stage 1: one command, applied completely.
    pub fn apply(&mut self, op: &Op) -> Outcome {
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
                            *v = v.saturating_add(d);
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

    /// A frame's origin and velocity relative to the root: the sum of its chain's translations (sixtieths) and of its
    /// ship frames' velocities (content frames do not move in F1).
    fn chain(&self, mut frame: u32) -> Option<(Exact, [i128; 3])> {
        let mut pos = [0i128; 3];
        let mut vel = [0i128; 3];
        while frame != ROOT {
            let f = self.registry.frames.get(&frame)?;
            match f.kind {
                FrameKind::Ship { owner } => {
                    let e = self.exec.states().get(&owner)?;
                    pos = position::add(pos, e.pos)?;
                    vel = position::add(vel, e.vel.map(i128::from))?;
                }
                FrameKind::Content { translation } => pos = position::add(pos, translation)?,
                FrameKind::Root => {}
            }
            frame = f.parent;
        }
        Some((pos, vel))
    }

    fn slots(&self) -> usize {
        self.exec.states().len() + self.registry.tombstones.len()
    }

    fn create(&mut self, c: Create) -> Outcome {
        let denied = |id: Option<PersistId>| Outcome::of(Code::Denied, id.unwrap_or(PersistId(0)), 0);
        let Some(depth) = self.depth(c.frame) else {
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
        let ship = ship_frame.map(|frame| {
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
                model: ModelState::default(),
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
                vel: c.vel_mm_s,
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
        let (Some((from_pos, from_vel)), Some((to_pos, to_vel))) = (self.chain(e.frame), self.chain(to))
        else {
            return denied;
        };
        let Some(pos) = position::add(e.pos, from_pos).and_then(|root| position::sub(root, to_pos)) else {
            return denied;
        };
        if !position::in_range(pos) {
            return denied;
        }
        let mut vel = [0i64; 3];
        for i in 0..3 {
            let v = i128::from(e.vel[i])
                .checked_add(from_vel[i])
                .and_then(|v| v.checked_sub(to_vel[i]));
            match v.and_then(|v| i64::try_from(v).ok()) {
                Some(v) => vel[i] = v,
                None => return denied,
            }
        }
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
            e.pos = pos;
            e.vel = vel;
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

    /// Install a decoded registry after validating it against the content and the limits (WP-F1 §3 checkpoint).
    pub fn restore(content: Arc<Content>, seed: UniverseSeed, bytes: &[u8]) -> Result<Self, CodecError> {
        let decoded = encoding::decode(bytes)?;
        let fresh = World::new(content.clone(), seed);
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
            exec: Executor::new(Rules, seed),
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
        for (id, e) in &entities {
            let ship_ok = match (&e.kind, &e.ship) {
                (Kind::Ship, Some(p)) => {
                    (e.content as usize) < world.content.vehicles()
                        && world.registry.frames.get(&p.frame).map(|f| f.kind)
                            == Some(FrameKind::Ship { owner: *id })
                        && p.model == ModelState::default()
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
        Err(CodecError("no per-entity inputs or events in F1"))
    }
}
