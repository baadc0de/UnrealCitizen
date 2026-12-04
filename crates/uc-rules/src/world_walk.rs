//! WP-F8 §4–§5 in the tick: `UC_WALK` and `Place` at stage 1, the walkers' stages 3–5 after the lifts (§4.1 step 5),
//! their crossings at stage 6 (§5.2), the walker relocation, and the walker queries doors and lifts ask (a doorway's
//! occupancy, the sensors' boxes, the lift's leg) and the lift's ground contact.
//!
//! The walker's contact set (§4.4) is built per query from the frame tree: member 1 the walker frame's own geometry,
//! member 2 its parent's when it is a ship frame, then every ship whose frame's parent is the walker's frame (and, in a
//! ship frame, every other ship whose frame's parent is its parent), in persistent-id order.
use super::*;
use crate::aboard::ShipInterior;
use crate::command::Walk;
use crate::registry::Input;
use crate::walk::input as winput;
use crate::walk::motor::{self, Ctx, Dims, Walker};
use crate::walk::query;
use crate::walk::scene::{Carrier, Lk, Member, Role, Step};
use crate::walk::sweep::{self, Frame64, Query};

/// The tick's snapshots the walkers read (never state): each ship's pose after stage 1 and each lift's carriage offset
/// before stage 4's arm.
#[derive(Clone, Debug, Default)]
pub(crate) struct WalkTick {
    pub tick: u64,
    pub poses: BTreeMap<PersistId, (Exact, Quat)>,
    pub carriages: BTreeMap<PersistId, Vec<i64>>,
    /// The walkers already counted in `walk_overlaps` this tick (one per walker-tick).
    pub overlapped: std::collections::BTreeSet<PersistId>,
}

/// Each frame's ships `(owner, ship frame)`, in persistent-id order ([`World::ship_index`]).
pub(crate) type ShipIndex = BTreeMap<u32, Vec<(PersistId, u32)>>;

/// Each walker's contact-set ships before stage 6 (the arrival check's baseline): one set a frame, shared by the frame's
/// walkers.
#[derive(Debug, Default)]
pub(crate) struct ContactShips {
    frames: BTreeMap<u32, std::collections::BTreeSet<u64>>,
    walkers: BTreeMap<PersistId, u32>,
}
impl ContactShips {
    /// The ships that were in walker `id`'s contact set, `None` for a walker that was not there.
    pub(super) fn get(&self, id: &PersistId) -> Option<&std::collections::BTreeSet<u64>> {
        self.frames.get(self.walkers.get(id)?)
    }
}

/// The walkers by frame, for the stages in which no walker moves (stage 4's lifts, stage 6's doors; holistic review
/// CORE-4): built by one pass over the entities, so a ship's near walkers are read from the few frames whose walkers can
/// have it in their contact set, never by a scan of every entity per ship. Derived, never state.
#[derive(Debug, Default)]
pub(crate) struct WalkerIndex {
    /// Each frame's walkers, in persistent-id order.
    by_frame: BTreeMap<u32, Vec<PersistId>>,
    /// The ship frames that hold a walker, by their parent frame.
    under: BTreeMap<u32, Vec<u32>>,
}

/// The walkers whose contact set includes a ship, each with its capsule's axis segment in the ship's frame (s-units)
/// and its dimensions, in persistent-id order ([`World::walkers_near`]).
pub(crate) type NearWalkers = Vec<(PersistId, [Exact; 2], Dims)>;

/// One ship's near walkers for one command or one stage: found when first asked for and kept, since nothing a command's
/// doors or a stage's lifts and doors write moves a walker or a ship. With an index (stages 4 and 6) the walkers come
/// from it, the index itself built on first use; without one (a stage-1 command) by one scan of the entities.
pub(super) struct Near<'a> {
    ship: PersistId,
    index: Option<&'a std::cell::OnceCell<WalkerIndex>>,
    found: std::cell::OnceCell<NearWalkers>,
}
impl<'a> Near<'a> {
    pub(super) fn scan(ship: PersistId) -> Self {
        Self { ship, index: None, found: Default::default() }
    }
    pub(super) fn indexed(ship: PersistId, index: &'a std::cell::OnceCell<WalkerIndex>) -> Self {
        Self { ship, index: Some(index), found: Default::default() }
    }
}

#[cfg(test)]
thread_local! {
    /// Test only: stages 4 and 6 as they ran before the walker index — every ship, each ship's near walkers by a scan of
    /// the entities — the reference the indexed stages are compared with.
    pub(crate) static REFERENCE_STAGES: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
}
/// Whether stages 4 and 6 take the reference path (never outside this crate's unit tests).
pub(super) fn reference_stages() -> bool {
    #[cfg(test)]
    {
        REFERENCE_STAGES.with(std::cell::Cell::get)
    }
    #[cfg(not(test))]
    {
        false
    }
}

/// The walker diagnostics (`UcStatus` v3.4): walker-ticks, never state.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct WalkCounts {
    pub carry_refusals: u64,
    pub overlaps: u64,
    pub blocked: u64,
}

impl<M: FlightModel> World<M> {
    /// The walker diagnostics so far (§7.4: host diagnostics, zero at creation and after a restore).
    pub fn walk_counts(&self) -> WalkCounts {
        self.walk_counts
    }

    /// The start of tick `k`'s stage 1 (idempotent): every input latch whose hold has ended is cleared (§2.2, §6.4).
    pub(super) fn begin_tick(&mut self, k: u64) {
        if self.begun == k {
            return;
        }
        self.begun = k;
        let ids: Vec<PersistId> = self.exec.states().iter().filter(|(_, e)| e.walker.is_some()).map(|(id, _)| *id).collect();
        for id in ids {
            self.exec.update(id, |e| {
                let w = e.walker.as_mut().expect("a walker");
                if let Some(i) = w.input
                    && (k.saturating_sub(i.latched_at) >= u64::from(i.hold_ticks) || i.pose_epoch != w.pose_epoch)
                {
                    w.input = None;
                }
            });
        }
    }

    /// A ship frame's link (pose `pos`, `q`).
    fn ship_link(pos: Exact, q: Quat) -> Lk {
        Lk::new(pos, q)
    }

    /// The link of frame `f` in its parent, at the end (current) or the start (snapshot) pose.
    pub(super) fn frame_lk(&self, f: u32, start: bool) -> Option<Lk> {
        let frame = self.registry.frames.get(&f)?;
        match frame.kind {
            FrameKind::Ship { owner } => {
                let e = self.exec.states().get(&owner)?;
                let (p, q) = if start {
                    self.walk_tick.poses.get(&owner).copied().unwrap_or((e.pos, e.orientation))
                } else {
                    (e.pos, e.orientation)
                };
                Some(Self::ship_link(p, q))
            }
            FrameKind::Content { translation, .. } => {
                let q = self.content_orientation(f, self.walk_tick.tick).unwrap_or(Quat::IDENTITY);
                Some(Lk::new(translation, q))
            }
            FrameKind::Root => None,
        }
    }

    /// One member: the frame `f`'s contact section seen through `end` and `start`, with its collisions and carriage
    /// offsets at tick `k`.
    pub(super) fn member_for(&self, role: Role, f: u32, end: Carrier, start: Carrier, k: u64, index: u32) -> Option<Member<'_>> {
        let rules = self.exec.ruleset();
        match self.registry.frames.get(&f)?.kind {
            FrameKind::Content { environment: Some(env), .. } => {
                let pack = self.content.environment(env).expect("a content frame's environment");
                Some(Member {
                    index,
                    role,
                    section_kind: 2,
                    owner: u64::from(f),
                    generation: 0,
                    frame: f,
                    pack,
                    forest: rules.env_forest(env),
                    interior: None,
                    end,
                    start,
                    open: pack.apertures.iter().map(|a| a.initial_open.unwrap_or(false)).collect(),
                    carriage_end: vec![],
                    carriage_start: vec![],
                })
            }
            FrameKind::Ship { owner } => {
                let e = self.exec.states().get(&owner)?;
                let part = e.ship.as_ref()?;
                let si = rules.interior(e.content)?;
                let pack = self.content.vehicle(e.content)?;
                let open = (0..pack.apertures.len() as u32).map(|a| si.collision_open(a, &si.door(&part.apertures, a), k)).collect();
                let carriage_end: Vec<i64> =
                    (0..si.lifts.len() as u32).map(|l| Self::carriage_offset(si, l, &si.lift(&part.lifts, l), k)).collect();
                let carriage_start = self
                    .walk_tick
                    .carriages
                    .get(&owner)
                    .cloned()
                    .filter(|_| self.walk_tick.tick == k)
                    .unwrap_or_else(|| carriage_end.clone());
                Some(Member {
                    index,
                    role,
                    section_kind: 1,
                    owner: owner.0,
                    generation: e.generation,
                    frame: f,
                    pack,
                    forest: rules.vehicle_forest(e.content),
                    interior: Some(si),
                    end,
                    start,
                    open,
                    carriage_end,
                    carriage_start,
                })
            }
            _ => None,
        }
    }

    /// The member list of a walker in frame `w` (§4.4), for queries at tick `k` (`start` poses read the snapshot).
    pub(crate) fn members(&self, w: u32, k: u64) -> Option<Vec<Member<'_>>> {
        self.members_in(w, k, &self.ship_index())
    }

    /// Each frame's ships `(owner, ship frame)` in persistent-id order: the member lists' index, built once per pass over
    /// the walkers (one scan of the entities, not one per walker).
    pub(crate) fn ship_index(&self) -> ShipIndex {
        let mut out = ShipIndex::new();
        for (id, e) in self.exec.states() {
            if let Some(s) = &e.ship {
                out.entry(e.frame).or_default().push((*id, s.frame));
            }
        }
        out
    }

    /// [`Self::members`] with the ship index of the current state.
    pub(crate) fn members_in(&self, w: u32, k: u64, index: &ShipIndex) -> Option<Vec<Member<'_>>> {
        let mut out = Vec::new();
        self.member_slots(w, index, |role, f, end, start| {
            let index = out.len() as u32;
            if let Some(m) = self.member_for(role, f, Carrier { steps: end.to_vec() }, Carrier { steps: start.to_vec() }, k, index) {
                out.push(m);
            }
        })?;
        Some(out)
    }

    /// The member list of a walker in frame `w` (§4.4) before any member is built: `visit` is given each candidate's
    /// role, its frame and its end and start carriers' steps, in the list's order — the walker frame's own geometry,
    /// its parent's when `w` is a ship frame, then the ships, in persistent-id order. `None` when a link the list needs
    /// is missing, whatever was visited before. The one definition behind [`Self::members_in`] and
    /// [`Self::member_ids_in`].
    fn member_slots(&self, w: u32, index: &ShipIndex, mut visit: impl FnMut(Role, u32, &[Step], &[Step])) -> Option<()> {
        let frame = self.registry.frames.get(&w)?;
        visit(Role::Own, w, &[], &[]);
        let ship_frames = |parent: u32| -> &[(PersistId, u32)] { index.get(&parent).map_or(&[], Vec::as_slice) };
        if let FrameKind::Ship { .. } = frame.kind {
            let parent = frame.parent;
            let up_end = Step::Up(self.frame_lk(w, false)?);
            let up_start = Step::Up(self.frame_lk(w, true)?);
            visit(Role::Parent, parent, &[up_end], &[up_start]);
            let mut ships: Vec<(PersistId, u32)> = ship_frames(w).to_vec();
            ships.extend(ship_frames(parent).iter().copied().filter(|(_, f)| *f != w));
            ships.sort();
            for (_, f) in ships {
                let down_end = Step::Down(self.frame_lk(f, false)?);
                let down_start = Step::Down(self.frame_lk(f, true)?);
                if self.registry.frames[&f].parent == w {
                    visit(Role::Ship, f, &[down_end], &[down_start]);
                } else {
                    visit(Role::Ship, f, &[up_end, down_end], &[up_start, down_start]);
                }
            }
        } else {
            for &(_, f) in ship_frames(w) {
                let down_end = Step::Down(self.frame_lk(f, false)?);
                let down_start = Step::Down(self.frame_lk(f, true)?);
                visit(Role::Ship, f, &[down_end], &[down_start]);
            }
        }
        Some(())
    }

    /// The identity of the member frame `f` gives — its section kind, owner and generation — exactly when
    /// [`Self::member_for`] gives a member, and nothing else of it.
    fn member_id(&self, f: u32) -> Option<(u32, u64, u32)> {
        match self.registry.frames.get(&f)?.kind {
            FrameKind::Content { environment: Some(_), .. } => Some((2, u64::from(f), 0)),
            FrameKind::Ship { owner } => {
                let e = self.exec.states().get(&owner)?;
                e.ship.as_ref()?;
                let rules = self.exec.ruleset();
                rules.interior(e.content)?;
                self.content.vehicle(e.content)?;
                Some((1, owner.0, e.generation))
            }
            _ => None,
        }
    }

    /// The members of a walker in frame `w` as [`Self::members_in`] lists them, by identity only (section kind, owner,
    /// generation): for the questions that ask who is in a contact set, not for geometry (holistic review CORE-5: no
    /// collision list, carriage offsets or carrier is built).
    pub(crate) fn member_ids_in(&self, w: u32, index: &ShipIndex) -> Option<Vec<(u32, u64, u32)>> {
        let mut out = Vec::new();
        self.member_slots(w, index, |_, f, _, _| out.extend(self.member_id(f)))?;
        Some(out)
    }

    /// [`Self::member_ids_in`] for stage 6's questions; under the unit tests' reference path, the identities of the
    /// members built in full, as they were read before.
    fn contact_ids(&self, w: u32, k: u64, index: &ShipIndex) -> Option<Vec<(u32, u64, u32)>> {
        if reference_stages() {
            return self.members_in(w, k, index).map(|ms| ms.iter().map(|m| (m.section_kind, m.owner, m.generation)).collect());
        }
        self.member_ids_in(w, index)
    }

    /// A walker's stance dimensions.
    fn dims(&self, e: &Entity) -> Dims {
        let a = self.content.actor(e.content).expect("an actor ordinal");
        let w = e.walker.as_ref().expect("a walker");
        Dims::of(&a.stances[if w.stance == 1 { uc_pack::actor::CROUCH } else { uc_pack::actor::STAND }])
    }

    /// The walkers whose contact set includes ship `ship`, each with its capsule's axis segment carried into the ship's
    /// frame (s-units) and its dimensions, by a scan of every entity: the definition, used by a stage-1 command (one scan
    /// per command) and as the reference of [`Self::walkers_near_in`].
    pub(crate) fn walkers_near(&self, ship: PersistId) -> NearWalkers {
        let Some(s) = self.exec.states().get(&ship) else { return vec![] };
        let sf = s.ship.as_ref().expect("a ship").frame;
        let reach = self.exec.ruleset().interior(s.content).map_or(0, |si| si.contact_reach.max(si.sensor_reach));
        let mut out = Vec::new();
        self.walker_scans.fetch_add(self.exec.states().len() as u64, std::sync::atomic::Ordering::Relaxed);
        for (id, e) in self.exec.states().iter().filter(|(_, e)| e.walker.is_some()) {
            self.near_walker(*id, e, sf, reach, &mut out);
        }
        out
    }

    /// One walker of [`Self::walkers_near`]: pushed when ship frame `sf` is a member of its contact set and it lies
    /// within `reach`.
    fn near_walker(&self, id: PersistId, e: &Entity, sf: u32, reach: i128, out: &mut NearWalkers) {
        let Some(carrier) = self.carrier_to(e.frame, sf) else { return };
        let d = self.dims(e);
        let c = d.centre(e.pos);
        if !query::near(&carrier, reach, c, [0; 3], d.h_mm + d.r_mm) {
            return;
        }
        let half = (d.h_mm * sweep::S_PER_MM) as i128;
        let (a, b) = ([c[0], c[1], c[2] - half], [c[0], c[1], c[2] + half]);
        let (Some(a), Some(b)) = (carrier.point(a), carrier.point(b)) else { return };
        out.push((id, [a, b], d));
    }

    /// The walkers by frame (one pass over the entities).
    pub(crate) fn walker_index(&self) -> WalkerIndex {
        let mut index = WalkerIndex::default();
        self.walker_scans.fetch_add(self.exec.states().len() as u64, std::sync::atomic::Ordering::Relaxed);
        for (id, e) in self.exec.states().iter().filter(|(_, e)| e.walker.is_some()) {
            index.by_frame.entry(e.frame).or_default().push(*id);
        }
        for &frame in index.by_frame.keys() {
            if let Some(Frame { kind: FrameKind::Ship { .. }, parent, .. }) = self.registry.frames.get(&frame) {
                index.under.entry(*parent).or_default().push(frame);
            }
        }
        index
    }

    /// [`Self::walkers_near`] from the walker index: the same walkers in the same order. A walker has ship frame `sf` in
    /// its contact set exactly when [`Self::carrier_to`] gives a carrier from its frame, which it does for four kinds of
    /// frame: `sf` itself, a ship frame whose parent is `sf`, `sf`'s parent, and another ship frame under that parent.
    /// Only those frames' walkers are examined, each by the scan's own test.
    pub(crate) fn walkers_near_in(&self, ship: PersistId, index: &WalkerIndex) -> NearWalkers {
        let Some(s) = self.exec.states().get(&ship) else { return vec![] };
        let sf = s.ship.as_ref().expect("a ship").frame;
        let mut out = Vec::new();
        if index.by_frame.is_empty() {
            return out;
        }
        let reach = self.exec.ruleset().interior(s.content).map_or(0, |si| si.contact_reach.max(si.sensor_reach));
        let mut visit = |frame: u32| {
            for id in index.by_frame.get(&frame).into_iter().flatten() {
                self.walker_scans.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                self.near_walker(*id, &self.exec.states()[id], sf, reach, &mut out);
            }
        };
        visit(sf);
        if let Some(parent) = self.registry.frames.get(&sf).map(|f| f.parent) {
            for &child in index.under.get(&sf).into_iter().flatten() {
                visit(child);
            }
            visit(parent);
            for &sibling in index.under.get(&parent).into_iter().flatten().filter(|&&f| f != sf) {
                visit(sibling);
            }
        }
        out.sort_by_key(|(id, ..)| *id);
        out
    }

    /// `near`'s walkers, found on the first call.
    pub(super) fn near<'n>(&self, near: &'n Near<'_>) -> &'n NearWalkers {
        near.found.get_or_init(|| match near.index {
            Some(index) => self.walkers_near_in(near.ship, index.get_or_init(|| self.walker_index())),
            None => self.walkers_near(near.ship),
        })
    }

    /// How many entities the walker queries of doors and lifts have examined (a diagnostic for CORE-4, never state): a
    /// scan counts every entity, the index one pass over the entities and then each walker it hands out.
    pub fn walker_scans(&self) -> u64 {
        self.walker_scans.load(std::sync::atomic::Ordering::Relaxed)
    }

    /// The carrier from frame `from` to frame `to` when `to` is a member of a walker in `from` (§4.4), else `None`.
    fn carrier_to(&self, from: u32, to: u32) -> Option<Carrier> {
        if from == to {
            return Some(Carrier::identity());
        }
        let fp = self.registry.frames.get(&from)?.parent;
        let tp = self.registry.frames.get(&to)?.parent;
        let from_ship = matches!(self.registry.frames[&from].kind, FrameKind::Ship { .. });
        let to_ship = matches!(self.registry.frames[&to].kind, FrameKind::Ship { .. });
        if from_ship && fp == to {
            return Some(Carrier { steps: vec![Step::Up(self.frame_lk(from, false)?)] });
        }
        if to_ship && tp == from {
            return Some(Carrier { steps: vec![Step::Down(self.frame_lk(to, false)?)] });
        }
        if from_ship && to_ship && fp == tp {
            return Some(Carrier { steps: vec![Step::Up(self.frame_lk(from, false)?), Step::Down(self.frame_lk(to, false)?)] });
        }
        None
    }

    /// §6.2's occupancy: some walker's capsule meets aperture `a`'s closed triangles (within `r` of its axis segment).
    pub(super) fn doorway_occupied(
        &self,
        ship: PersistId,
        si: &ShipInterior,
        lifts: &BTreeMap<u32, crate::aboard::LiftRow>,
        a: u32,
        k: u64,
        near: &Near<'_>,
    ) -> bool {
        !self.walkers_meeting(ship, si, lifts, a, false, 0.0, k, true, near).is_empty()
    }

    /// The walkers whose capsule axis lies within `r − slack` of aperture `a`'s triangles of one endpoint (`open`: its
    /// open triangles, objects without them skipped; else its rest triangles), at tick `k`; `first` stops at one.
    #[allow(clippy::too_many_arguments)]
    pub(super) fn walkers_meeting(
        &self,
        ship: PersistId,
        si: &ShipInterior,
        lifts: &BTreeMap<u32, crate::aboard::LiftRow>,
        a: u32,
        open: bool,
        slack_mm: f64,
        k: u64,
        first: bool,
        near: &Near<'_>,
    ) -> Vec<PersistId> {
        let mut out = Vec::new();
        let Some(e) = self.exec.states().get(&ship) else { return out };
        let pack = self.content.vehicle(e.content).expect("a vehicle");
        let walkers = self.near(near);
        if walkers.is_empty() {
            return out;
        }
        for &o in &si.objects_of[a as usize] {
            let object = &pack.objects[o as usize];
            if object.layer == uc_pack::Layer::Grid {
                continue;
            }
            let tris = match (open, &object.open_triangles) {
                (false, _) => &object.triangles,
                (true, Some(t)) => t,
                (true, None) => continue,
            };
            let offset = si.carriage_of[o as usize].map(|l| {
                (si.lifts[l as usize].axis, Self::carriage_offset(si, l, &si.lift(lifts, l), k))
            });
            for t in tris {
                let v: [Exact; 3] = t.map(|p| {
                    let mut v = p.map(|c| i128::from(c) * position::PER_MM);
                    if let Some((axis, w)) = offset {
                        v[axis] += i128::from(w);
                    }
                    v
                });
                for (id, [sa, sb], d) in walkers {
                    if out.contains(id) {
                        continue;
                    }
                    let c: Exact = std::array::from_fn(|i| (sa[i] + sb[i]) / 2);
                    let q = Query { c, axis: [0.0, 0.0, 1.0], h_mm: 0.0, r_mm: d.r_mm, d: [0; 3] };
                    let f = Frame64 { a: rel(&Frame64::of(&q), *sa), b: rel(&Frame64::of(&q), *sb), ..Frame64::of(&q) };
                    let tri = v.map(|p| rel(&f, p));
                    if f.closest(0.0, &tri).0 <= d.r_mm - slack_mm {
                        out.push(*id);
                        if first {
                            return out;
                        }
                    }
                }
            }
        }
        out
    }

    /// The capsule AABBs (ship frame, s-units) of the walkers whose contact set includes ship `ship` (§6.2's sensors).
    pub(super) fn walker_boxes(&self, near: &Near<'_>) -> Vec<BoxS> {
        self.near(near)
            .iter()
            .map(|(_, [a, b], d)| {
                let r = (d.r_mm * sweep::S_PER_MM) as i128;
                BoxS {
                    lo: std::array::from_fn(|i| a[i].min(b[i]) - r),
                    hi: std::array::from_fn(|i| a[i].max(b[i]) + r),
                }
            })
            .collect()
    }

    /// §6.3 step 3c (F8's own, Declared): a walker's capsule, other than a rider grounded on the carriage, meeting the
    /// carriage's swept AABB over the leg.
    pub(super) fn walkers_in_leg(&self, ship: PersistId, si: &ShipInterior, l: u32, row: &crate::aboard::LiftRow, near: &Near<'_>) -> bool {
        let ld = &si.lifts[l as usize];
        let target = ld.offsets[row.dest as usize];
        let (lo_off, hi_off) = (row.at_offset.min(target), row.at_offset.max(target));
        let mut lo = ld.lo_mm.map(|v| i128::from(v) * position::PER_MM);
        let mut hi = ld.hi_mm.map(|v| i128::from(v) * position::PER_MM);
        lo[ld.axis] += i128::from(lo_off);
        hi[ld.axis] += i128::from(hi_off);
        let carriage: std::collections::BTreeSet<u32> = si.interior.lifts[l as usize].carriage.iter().copied().collect();
        for (id, [a, b], d) in self.near(near) {
            let e = &self.exec.states()[id];
            let rider = e.walker.as_ref().and_then(|w| w.support).is_some_and(|s| {
                s.section_kind == 1 && s.owner == ship.0 && carriage.contains(&s.object)
            });
            if rider {
                continue;
            }
            let r = (d.r_mm * sweep::S_PER_MM) as i128;
            let meets = (0..3).all(|i| a[i].min(b[i]) - r <= hi[i] && lo[i] <= a[i].max(b[i]) + r);
            if meets {
                return true;
            }
        }
        false
    }

    /// §6.3's ground contact (F8-17): the carriage box cast along the leg against the parent frame's geometry, exact.
    /// `Some(to_offset)` when a counted hit shortens the leg.
    pub(super) fn ground_contact(&self, ship: PersistId, si: &ShipInterior, l: u32, at_offset: i64, target: i64) -> Option<i64> {
        let e = self.exec.states().get(&ship)?;
        let ld = &si.lifts[l as usize];
        let len = i128::from(target) - i128::from(at_offset);
        if len.abs() < 10 * position::PER_MM {
            return None;
        }
        let mut d = [0i128; 3];
        d[ld.axis] = len;
        let m = e.orientation.matrix();
        if m.rotate(d)[2] >= 0 {
            return None;
        }
        // The parent frame's geometry (§6.3): an environment's section at its authored collisions, or a parent ship's
        // contact section at its collisions and carriage offsets for this tick (a ship carried in another's hold).
        let k_now = self.walk_tick.tick;
        let parent = self.registry.frames.get(&e.frame)?;
        let (pack, forest, open, carriages): (&uc_pack::Pack, &crate::broad::Forest, Vec<bool>, Vec<(usize, i64)>) = match parent.kind {
            FrameKind::Content { environment: Some(env), .. } => {
                let pack = self.content.environment(env).expect("a content frame's environment");
                let open = pack.apertures.iter().map(|a| a.initial_open.unwrap_or(false)).collect();
                (pack, self.exec.ruleset().env_forest(env), open, vec![])
            }
            FrameKind::Ship { owner } => {
                let p = self.exec.states().get(&owner)?;
                let part = p.ship.as_ref()?;
                let psi = self.exec.ruleset().interior(p.content)?;
                let pack = self.content.vehicle(p.content)?;
                let open = (0..pack.apertures.len() as u32).map(|a| psi.collision_open(a, &psi.door(&part.apertures, a), k_now)).collect();
                let carriages = (0..psi.lifts.len() as u32)
                    .map(|pl| (psi.lifts[pl as usize].axis, Self::carriage_offset(psi, pl, &psi.lift(&part.lifts, pl), k_now)))
                    .collect();
                (pack, self.exec.ruleset().vehicle_forest(p.content), open, carriages)
            }
            _ => return None,
        };
        let parent_si = match parent.kind {
            FrameKind::Ship { owner } => self.exec.states().get(&owner).and_then(|p| self.exec.ruleset().interior(p.content)),
            _ => None,
        };
        let mut lo = ld.lo_mm.map(|v| i128::from(v) * position::PER_MM);
        let mut hi = ld.hi_mm.map(|v| i128::from(v) * position::PER_MM);
        lo[ld.axis] += i128::from(at_offset);
        hi[ld.axis] += i128::from(at_offset);
        let w: [i128; 3] = std::array::from_fn(|i| hi[i] - lo[i]);
        // The swept box carried up into the parent (its eight corners), for locality.
        let (mut plo, mut phi) = ([i128::MAX; 3], [i128::MIN; 3]);
        for corner in 0..8 {
            let mut p: Exact = std::array::from_fn(|i| if corner >> i & 1 == 1 { hi[i] } else { lo[i] });
            for end in [0, len] {
                let mut q = p;
                q[ld.axis] += end;
                let up = position::add(e.pos, m.rotate(q))?;
                for i in 0..3 {
                    plo[i] = plo[i].min(up[i]);
                    phi[i] = phi[i].max(up[i]);
                }
            }
            p[0] += 0;
        }
        let mm = |v: i128, up: bool| (if up { v.div_euclid(position::PER_MM) + 1 } else { v.div_euclid(position::PER_MM) - 1 }) as i64;
        let (qlo, qhi) = (plo.map(|v| mm(v, false)), phi.map(|v| mm(v, true)));
        let mut keys: Vec<(crate::broad::Key, Option<usize>)> = Vec::new();
        let mut found = Vec::new();
        forest.section.query(pack, qlo, qhi, &mut found);
        keys.extend(found.drain(..).map(|k| (k, None)));
        for (pl, tree) in forest.carriages.iter().enumerate() {
            let (axis, w) = carriages[pl];
            let w = i128::from(w);
            let (mut a, mut b) = (qlo, qhi);
            a[axis] -= (w.div_euclid(position::PER_MM) + 1) as i64;
            b[axis] -= (w.div_euclid(position::PER_MM) - 1) as i64;
            tree.query(pack, a, b, &mut found);
            keys.extend(found.drain(..).map(|k| (k, Some(pl))));
        }
        keys.sort();
        keys.dedup();
        let mut best: Option<crate::lift::BoxHit> = None;
        for (k, carriage) in keys {
            let o = &pack.objects[k.object as usize];
            if o.layer == uc_pack::Layer::Grid {
                continue;
            }
            // The aperture collisions: an object with open triangles uses them when open, its rest triangles when closed.
            let eligible = match (o.aperture, &o.open_triangles) {
                (Some(a), Some(_)) => (k.endpoint == 1) == open[a as usize],
                _ => k.endpoint == 0,
            };
            if !eligible || carriage.is_some() != parent_si.is_some_and(|s| s.carriage_of[k.object as usize].is_some()) {
                continue;
            }
            let t = crate::broad::triangle(pack, k);
            let mut v = [[0i128; 3]; 3];
            for (j, p) in t.iter().enumerate() {
                let mut parent = p.map(|c| i128::from(c) * position::PER_MM);
                if let Some(pl) = carriage {
                    parent[carriages[pl].0] += i128::from(carriages[pl].1);
                }
                let local = m.rotate_t(position::sub(parent, e.pos)?);
                v[j] = std::array::from_fn(|i| local[i] - lo[i]);
            }
            if let Some(hit) = crate::lift::box_cast(w, v, ld.axis, len)
                && best.as_ref().is_none_or(|b| crate::lift::earlier(&hit, b))
            {
                best = Some(hit);
            }
        }
        let hit = best?;
        let c = crate::lift::contact_travel(&hit, len.abs());
        if c >= len.abs() - 360_000 {
            return None;
        }
        Some((i128::from(at_offset) + len.signum() * (c - position::PER_MM).max(0)) as i64)
    }

    /// `UC_WALK` at stage 1 (§7.2): fence and pose epoch, the mode's table (§2.3), the latch, then the action.
    pub(super) fn walk_op(&mut self, f: Fence, w: Walk, tick: u64) -> Outcome {
        self.begin_tick(tick);
        let e = match self.fence(&f) {
            Err(o) => return o,
            Ok(e) => e.clone(),
        };
        let generation = e.generation;
        let Some(part) = e.walker else { return Outcome::of(Code::Denied, f.entity, generation) };
        // The payload's shape, as the ABI's admission checks it (Astra r4 of PR #107, finding 9).
        if !w.shape_ok() {
            return Outcome::of(Code::Denied, f.entity, generation);
        }
        if w.pose_epoch != part.pose_epoch {
            return Outcome::of(Code::Stale, f.entity, generation);
        }
        if w.action == 1 {
            return Outcome::of(Code::Denied, f.entity, generation);
        }
        if w.action == 2 && !self.place_allowed(&e, &w) {
            return Outcome::of(Code::Denied, f.entity, generation);
        }
        let input = Input {
            move_ppm: w.move_ppm,
            facing: w.facing,
            gait: w.gait,
            jump_seq: w.jump_seq,
            crouch: w.crouch,
            hold_ticks: w.hold_ticks,
            frame: e.frame,
            membership: e.membership,
            pose_epoch: part.pose_epoch,
            latched_at: tick,
        };
        self.exec.update(f.entity, |x| x.walker.as_mut().expect("a walker").input = Some(input));
        if w.action == 2 {
            self.place(f.entity, &w);
        }
        Outcome::of(Code::Applied, f.entity, generation)
    }

    /// `Place`'s preconditions (§4.10): a target frame that is the walker's, its parent, or a ship frame whose parent is
    /// one of those; the feet within ±2²² mm; the discontinuity and membership not exhausted.
    fn place_allowed(&self, e: &Entity, w: &Walk) -> bool {
        let to = w.action_ref;
        let Some(frame) = self.registry.frames.get(&to) else { return false };
        let parent = self.registry.frames.get(&e.frame).map(|f| f.parent);
        let ok_frame = to == e.frame
            || Some(to) == parent.filter(|_| e.frame != ROOT)
            || (matches!(frame.kind, FrameKind::Ship { .. }) && (frame.parent == e.frame || Some(frame.parent) == parent));
        let part = e.walker.as_ref().expect("a walker");
        ok_frame
            && w.place_mm.iter().all(|v| v.unsigned_abs() <= crate::walk::POSITION_MAX_MM as u64)
            && part.discontinuity != u64::MAX
            && e.membership != u64::MAX
            && self.depth(to).is_some()
    }

    /// `Place` (§4.10): a walker relocation to the target pose.
    fn place(&mut self, id: PersistId, w: &Walk) {
        let facing = w.facing;
        self.exec.update(id, |e| {
            e.frame = w.action_ref;
            e.membership += 1;
            e.pos = position::from_mm(w.place_mm);
            e.vel = [0; 3];
            e.orientation = winput::facing_quat(facing);
            e.angular = [0; 3];
            let p = e.walker.as_mut().expect("a walker");
            p.facing = facing;
            p.grounded = false;
            p.support = None;
            p.reacquire = false;
            p.mode = 0;
            p.stance = 0;
            p.discontinuity += 1;
        });
    }

    /// The walkers' stages 3–5 of tick `k` (§4.1 step 5), in persistent-id order, each with its stage-2 sample.
    pub(super) fn stage_walkers(&mut self, k: u64, samples: &BTreeMap<PersistId, (Environment, bool)>) {
        let ids: Vec<PersistId> = self.exec.states().iter().filter(|(_, e)| e.walker.is_some()).map(|(id, _)| *id).collect();
        // Stage 5 moves walkers only, so one ship index serves the whole pass, and each frame's contact set is built once
        // (no member depends on a walker; the cost pass). No walker reads another's state, so the moves are applied after
        // the pass, in the same order.
        let index = self.ship_index();
        let mut sets: BTreeMap<u32, Option<Vec<Member<'_>>>> = BTreeMap::new();
        let mut moved = Vec::with_capacity(ids.len());
        for id in ids {
            let e = &self.exec.states()[&id];
            let mut part = e.walker.clone().expect("a walker");
            // The latched facing applies while its (frame, membership) are the walker's (§4.2).
            if let Some(i) = part.input
                && i.live(k, part.pose_epoch)
                && i.frame == e.frame
                && i.membership == e.membership
            {
                part.facing = i.facing;
            }
            let (env, _) = samples.get(&id).copied().unwrap_or_default();
            let actor = self.content.actor(e.content).expect("an actor");
            let cos_climb = libm::cos(f64::from(actor.max_climb_angle_udeg) * (core::f64::consts::PI / 180_000_000.0));
            let members = sets.entry(e.frame).or_insert_with(|| self.members_in(e.frame, k, &index));
            let refused = members.is_none();
            let ctx = Ctx { members: members.as_deref().unwrap_or_default(), actor, gravity: env.gravity, tick: k, cos_climb, refused, memo: Default::default(), bound_met: Default::default() };
            let mut walker = Walker { pos: e.pos, vel: e.vel, part: &mut part };
            let counted = motor::step(&ctx, &mut walker);
            let (pos, vel) = (walker.pos, walker.vel);
            moved.push((id, pos, vel, part, counted));
        }
        drop(sets);
        for (id, pos, vel, part, counted) in moved {
            let facing = part.facing;
            self.exec.update(id, |x| {
                x.pos = pos;
                x.vel = vel;
                x.orientation = winput::facing_quat(facing);
                x.walker = Some(part);
            });
            if counted.overlap {
                self.walk_tick.overlapped.insert(id);
            }
            self.count(counted);
        }
    }

    fn count(&mut self, c: motor::Counted) {
        let bump = |v: &mut u64, on: bool| {
            if on {
                *v = v.saturating_add(1);
            }
        };
        bump(&mut self.walk_counts.carry_refusals, c.carry_refusal);
        bump(&mut self.walk_counts.overlaps, c.overlap);
        bump(&mut self.walk_counts.blocked, c.blocked);
    }

    /// The walker relocation (§5.2): one commit or nothing. `automatic` relocations (crossings) check the destination
    /// capsule's clearance; `reacquire` is set when the walker was grounded at the start of this stage 6.
    pub(super) fn walker_relocate(&mut self, id: PersistId, to: u32, spins: &Spins, automatic: bool, reacquire: bool) -> bool {
        let e = self.exec.states()[&id].clone();
        if !self.may_move(&e, to) {
            return false;
        }
        let Some(m) = self.carry(motion_of(&e), e.frame, to, spins) else { return false };
        let lim = i128::from(winput::VEL_MAX);
        let bound = i128::from(crate::walk::POSITION_MAX_MM) * position::PER_MM;
        if m.vel.iter().any(|v| v.abs() > lim) || m.pos.iter().any(|p| p.abs() > bound) {
            return false;
        }
        let Some(membership) = e.membership.checked_add(1) else { return false };
        let part = e.walker.expect("a walker");
        let fwd = m.q.matrix().rotate([1 << 30, 0, 0]).map(|c| c as f64);
        let facing = winput::facing_of_direction(fwd).unwrap_or(part.facing);
        if automatic {
            let dims = self.dims(&e);
            let Some(members) = self.members(to, self.walk_tick.tick) else { return false };
            let centre = dims.centre(m.pos);
            for mm in &members {
                if !query::local(mm, centre, [0; 3], dims.h_mm + dims.r_mm) {
                    continue;
                }
                let Some(q) = query::carry(mm, centre, [0; 3], dims.h_mm, dims.r_mm) else { return false };
                let hull = query::hull_active(mm, &q);
                let tris = query::gather(mm, &q, query::Geo::End, &Default::default(), hull);
                let f = Frame64::of(&q);
                if tris.iter().any(|t| matches!(sweep::start_class(&f, &f.tri(t)), sweep::Start::Penetrated)) {
                    return false;
                }
            }
        }
        self.exec.update(id, |x| {
            x.frame = to;
            x.membership = membership;
            x.pos = m.pos;
            x.vel = m.vel.map(|v| v as i64);
            x.orientation = winput::facing_quat(facing);
            x.angular = [0; 3];
            let p = x.walker.as_mut().expect("a walker");
            p.facing = facing;
            p.grounded = false;
            p.support = None;
            if automatic {
                p.reacquire = p.reacquire || reacquire;
            }
        });
        true
    }

    /// A ship's member for grid tests (§5.2), at the end pose, seen from its own frame.
    fn ship_member(&self, ship: PersistId) -> Option<Member<'_>> {
        let e = self.exec.states().get(&ship)?;
        let part = e.ship.as_ref()?;
        let rules = self.exec.ruleset();
        Some(Member {
            index: 0,
            role: Role::Own,
            section_kind: 1,
            owner: ship.0,
            generation: e.generation,
            frame: part.frame,
            pack: self.content.vehicle(e.content)?,
            forest: rules.vehicle_forest(e.content),
            interior: rules.interior(e.content).map(|a| &**a),
            end: Carrier::identity(),
            start: Carrier::identity(),
            open: vec![],
            carriage_end: vec![],
            carriage_start: vec![],
        })
    }

    /// The ship's capsule's axis segment for feet `feet_s` (ship frame): `feet + hc ∓ h` along the ship's +Z.
    fn ship_axis(dims: &Dims, feet_s: Exact) -> (Exact, Exact) {
        let c = dims.centre(feet_s);
        let h = (dims.h_mm * sweep::S_PER_MM) as i128;
        ([c[0], c[1], c[2] - h], [c[0], c[1], c[2] + h])
    }

    /// Whether a walker in ship frame `S` meets the exit condition (§5.1, §5.2): not inside and farther than `r`.
    pub(crate) fn exit_condition(&self, e: &Entity) -> bool {
        let FrameKind::Ship { owner } = self.registry.frames[&e.frame].kind else { return false };
        self.exit_condition_at(owner, &self.dims(e), e.pos)
    }

    /// The exit condition of a walker of `dims` with feet `feet_s` in ship `ship`'s frame.
    pub(super) fn exit_condition_at(&self, ship: PersistId, dims: &Dims, feet_s: Exact) -> bool {
        let Some(m) = self.ship_member(ship) else { return false };
        let (a, b) = Self::ship_axis(dims, feet_s);
        !query::inside(&m, a, b) && query::grid_distance(&m, a, b, dims.r_mm).is_none_or(|d| d > dims.r_mm)
    }

    /// The ships in each walker's contact set (member owners), before stage 6 (the arrival check's baseline).
    pub(super) fn contact_ships(&self, k: u64) -> ContactShips {
        let mut out = ContactShips::default();
        let index = self.ship_index();
        // One set a frame (it depends on the frame alone), shared by the frame's walkers and read from the members'
        // identities (holistic review CORE-5).
        for (id, e) in self.exec.states().iter().filter(|(_, e)| e.walker.is_some()) {
            out.frames.entry(e.frame).or_insert_with(|| {
                self.contact_ids(e.frame, k, &index)
                    .map(|ms| ms.iter().filter(|&&(kind, ..)| kind == 1).map(|&(_, owner, _)| owner).collect())
                    .unwrap_or_default()
            });
            out.walkers.insert(*id, e.frame);
        }
        out
    }

    /// The supports reconciled with the frame tree stage 6 leaves (Astra r4 of PR #107, finding 1): a walker whose
    /// recorded support's owner is no longer a live member of its contact set (a sibling ship that crossed into another
    /// frame in stage 6) is airborne, its support cleared — what restore requires of every published tick, and what the
    /// next tick's revalidation would decide.
    pub(super) fn reconcile_supports(&mut self, k: u64) {
        let index = self.ship_index();
        let mut lost = Vec::new();
        // One contact set a frame (the cost pass), by identity.
        let mut sets: BTreeMap<u32, Option<Vec<(u32, u64, u32)>>> = BTreeMap::new();
        for (id, e) in self.exec.states().iter() {
            let Some(s) = e.walker.as_ref().and_then(|w| w.support) else { continue };
            let set = sets.entry(e.frame).or_insert_with(|| self.contact_ids(e.frame, k, &index));
            let live = set.as_ref().is_some_and(|ms| ms.iter().any(|&(kind, owner, generation)| kind == s.section_kind && owner == s.owner && generation == s.generation));
            if !live {
                lost.push(*id);
            }
        }
        for id in lost {
            self.exec.update(id, |e| {
                let w = e.walker.as_mut().expect("a walker");
                w.grounded = false;
                w.support = None;
            });
        }
    }

    /// The arrival check (§4.1 stage 6, §4.5, finding r23-5): after stage 6's crossings, sensors and settling, a walker
    /// that a ship newly in its contact set now penetrates (closer than `r − 0.5 mm`, at the tick's end geometry) is
    /// counted once in `walk_overlaps`; no walker is moved.
    pub(super) fn arrival_check(
        &mut self,
        before: &ContactShips,
        skip: &std::collections::BTreeSet<PersistId>,
        k: u64,
    ) {
        let mut counted = Vec::new();
        let index = self.ship_index();
        // One contact set a frame (the cost pass): its identities first, and its members only when a ship of it is new to
        // some walker — almost never (holistic review CORE-5).
        let mut ids: BTreeMap<u32, Option<Vec<(u32, u64, u32)>>> = BTreeMap::new();
        let mut sets: BTreeMap<u32, Option<Vec<Member<'_>>>> = BTreeMap::new();
        for (id, e) in self.exec.states().iter().filter(|(_, e)| e.walker.is_some()) {
            if self.walk_tick.overlapped.contains(id) || skip.contains(id) {
                continue;
            }
            let known = before.get(id);
            let Some(list) = ids.entry(e.frame).or_insert_with(|| self.contact_ids(e.frame, k, &index)) else { continue };
            if !reference_stages() && !list.iter().any(|&(kind, owner, _)| kind == 1 && known.is_none_or(|s| !s.contains(&owner))) {
                continue;
            }
            let Some(members) = sets.entry(e.frame).or_insert_with(|| self.members_in(e.frame, k, &index)) else { continue };
            let dims = self.dims(e);
            let centre = dims.centre(e.pos);
            let hit = members.iter().filter(|m| m.section_kind == 1 && known.is_none_or(|s| !s.contains(&m.owner))).any(|m| {
                if !query::local(m, centre, [0; 3], dims.h_mm + dims.r_mm) {
                    return false;
                }
                let Some(q) = query::carry(m, centre, [0; 3], dims.h_mm, dims.r_mm) else { return false };
                let hull = query::hull_active(m, &q);
                let tris = query::gather(m, &q, query::Geo::End, &Default::default(), hull);
                let f = Frame64::of(&q);
                tris.iter().any(|t| matches!(sweep::start_class(&f, &f.tri(t)), sweep::Start::Penetrated))
            });
            if hit {
                counted.push(*id);
            }
        }
        for id in counted {
            self.walk_tick.overlapped.insert(id);
            self.walk_counts.overlaps = self.walk_counts.overlaps.saturating_add(1);
        }
    }

    /// Stage 6's walker membership crossings (§5.2), after F5's and F6's steps: at most one ship crossing per walker.
    pub(super) fn walker_crossings(&mut self, spins: &Spins, grounded_at_start: &BTreeMap<PersistId, bool>, skip: &std::collections::BTreeSet<PersistId>) {
        let ids: Vec<PersistId> = self.exec.states().iter().filter(|(_, e)| e.walker.is_some()).map(|(id, _)| *id).collect();
        // Walker relocations move walkers only, so one ship index serves the whole pass.
        let index = self.ship_index();
        for id in ids {
            if skip.contains(&id) {
                continue;
            }
            // The walker is read in place (holistic review CORE-3): a relocation takes its own copy.
            let e = &self.exec.states()[&id];
            let grounded = grounded_at_start.get(&id).copied().unwrap_or(false);
            // Exit, when due (one crossing per tick); otherwise entry into a child ship, a walker already in a ship's frame
            // included (a shuttle in a carrier's hold; Astra r3 of PR #107, finding 8).
            if let FrameKind::Ship { .. } = self.registry.frames[&e.frame].kind
                && self.exit_condition(e)
            {
                let parent = self.registry.frames[&e.frame].parent;
                self.walker_relocate(id, parent, spins, true, grounded);
                continue;
            }
            // Entry: the first ship, in persistent-id order, whose frame's parent is the walker's frame and whose grid
            // holds the walker's axis; a refused relocation is retried next tick, never handed to the next ship (§5.2;
            // r3 finding 8). A ship whose contact reach cannot meet the walker's capsule is passed over in the walker's
            // frame before its link is used (r3 finding 4).
            let ships: &[(PersistId, u32)] = index.get(&e.frame).map_or(&[], Vec::as_slice);
            let dims = self.dims(e);
            let pos = e.pos;
            let extent = dims.hc + ((dims.h_mm + dims.r_mm) * sweep::S_PER_MM) as i128 + position::PER_MM;
            for &(sid, sf) in ships {
                let Some(ship) = self.exec.states().get(&sid) else { continue };
                let reach = self.exec.ruleset().interior(ship.content).map_or(0, |si| si.contact_reach) + extent;
                if (0..3).any(|i| (pos[i] - ship.pos[i]).abs() > reach) {
                    continue;
                }
                let Some(link) = self.frame_lk(sf, false) else { continue };
                let Some(feet_s) = Carrier { steps: vec![Step::Down(link)] }.point(pos) else { continue };
                let Some(m) = self.ship_member(sid) else { continue };
                let (a, b) = Self::ship_axis(&dims, feet_s);
                if query::inside(&m, a, b) {
                    drop(m);
                    self.walker_relocate(id, sf, spins, true, grounded);
                    break;
                }
            }
        }
    }
}

/// An s-unit box.
#[derive(Clone, Copy, Debug)]
pub(crate) struct BoxS {
    pub lo: [i128; 3],
    pub hi: [i128; 3],
}

/// A point relative to a rebased frame, mm.
fn rel(f: &Frame64, p: Exact) -> crate::walk::geom::V {
    std::array::from_fn(|i| (p[i] - f.origin[i]) as f64 / sweep::S_PER_MM)
}
