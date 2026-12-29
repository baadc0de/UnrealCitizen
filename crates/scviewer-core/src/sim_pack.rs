//! Compile decomposed scene instances and their CryPhysics records into local millimetres.
//!
//! WP-F8 PR 1: before placing anything, the writer re-derives the runtime's doors (`doors`: the clip catalog, the rigs,
//! `CollectDoors` and each door call's complete outcomes), and bakes a door's two endpoints by the signed playback
//! (the open endpoint where its open playback ends, the closed one where its close playback ends, or where the open
//! playback starts for a reversible call); everything the `interior` writer needs of the placement (aperture units,
//! instance origins, object owners, container frames, placements by entity id) is kept in a [`Model`].
mod doors;
pub(crate) mod geometry;
mod metadata;
mod motion;
#[cfg(test)]
mod plan_tests;
pub(crate) use doors::{CloseMode, Door, SeatPlayback, Unit};
use crate::{DecomposedOptions, Materials, Session};
use anyhow::{Context, Result, bail, ensure};
use geometry::{Asset, bake};
use glam::{DMat4 as M, DQuat as Q, DVec3 as V};
use serde_json::Value as J;
use std::{collections::{BTreeMap, BTreeSet}, rc::Rc};
use uc_pack::{Aperture, Layer, Object, Pack, Point, Pose, PoseKind, Support, Triangle};
/// The pack codec, for callers that hold no dependency of their own on it (the CLI).
pub use uc_pack;
fn arr(v: &J) -> &[J] {
    v.as_array().map(Vec::as_slice).unwrap_or_default()
}
fn string<'a>(v: &'a J, k: &str) -> Result<&'a str> {
    v[k].as_str().with_context(|| format!("missing {k}"))
}
fn number(v: &J, k: &str) -> Result<f64> {
    v[k].as_f64().with_context(|| format!("missing {k}"))
}
fn vector(v: &J) -> Result<V> {
    Ok(V::from_array(serde_json::from_value(v.clone())?))
}
fn mat(v: &J) -> Result<M> {
    if v.is_null() {
        return Ok(M::IDENTITY);
    }
    Ok(M::from_cols_array_2d(&serde_json::from_value(v.clone())?))
}
fn basis(x: V, y: V, z: V) -> M {
    M::from_cols(x.extend(0.), y.extend(0.), z.extend(0.), glam::DVec4::W)
}
fn cry() -> M {
    basis(V::X, -V::Z, V::Y)
}
fn canonical() -> M {
    basis(V::Y, V::Z, -V::X)
}
fn quant(p: V, scale: f64) -> Result<Point> {
    let v = (p * scale).round();
    ensure!(
        v.is_finite()
            && v.min_element() >= f64::from(i32::MIN)
            && v.max_element() <= f64::from(i32::MAX),
        "frame coordinate outside v1 range"
    );
    Ok(v.to_array().map(|x| x as i32))
}
/// Input matrix maps Cry local metres to glTF scene metres; both ends of the pose use canonical axes.
fn transform(m: M) -> Result<uc_pack::Transform> {
    let p = canonical() * m * (canonical() * cry()).inverse();
    let [a, b, c] = [V::X, V::Y, V::Z].map(|v| quant(p.transform_vector3(v), 1e6));
    Ok(uc_pack::Transform {
        origin: quant(p.transform_point3(V::ZERO), 1000.)?,
        axes: [a?, b?, c?],
    })
}
fn pose(id: String, kind: PoseKind, m: Mount) -> Result<Pose> {
    let motion = m
        .open
        .map(|(aperture, open)| -> Result<_> {
            Ok(uc_pack::PoseMotion {
                aperture,
                open: transform(open)?,
                closed: transform(m.closed)?,
            })
        })
        .transpose()?;
    Ok(Pose {
        id,
        kind,
        initial: transform(m.initial())?,
        motion,
        dimensions_mm: None,
    })
}

/// A source frame can ride one independently controlled aperture. A nested door
/// starts in its parent's authored initial pose, then follows its own controls.
#[derive(Clone, Copy)]
struct Mount {
    closed: M,
    open: Option<(u32, M)>,
    starts_open: bool,
    /// The moving apertures that actually move this frame (a node on its chain keyed by them), by index into
    /// `Builder::movers` (0: none). An instance door's unkeyed nodes (a fixed bracket beside its leaf) carry its aperture
    /// without moving (review round 4, Astra finding 2), and an attached instance inherits exactly these (confirmation
    /// round, Astra finding 1).
    movers: usize,
    /// The deepest node on the frame's chain that its aperture moves: `(rig, node index in the rig's mesh)`, by index into
    /// `Builder::carriers`. Collision hanging on the frame poses that node's chain (review round 4, Astra finding 1).
    carrier: Option<usize>,
}
impl Mount {
    fn fixed(m: M) -> Self {
        Self {
            closed: m,
            open: None,
            starts_open: false,
            movers: 0,
            carrier: None,
        }
    }
    fn initial(self) -> M {
        if self.starts_open {
            self.open.map_or(self.closed, |(_, m)| m)
        } else {
            self.closed
        }
    }
    fn then(self, m: M) -> Self {
        Self {
            closed: self.closed * m,
            open: self.open.map(|(id, world)| (id, world * m)),
            ..self
        }
    }
}
#[derive(Clone)]
struct Instance {
    anchor: Mount,
    attachment_root: Option<Mount>,
    helpers: BTreeMap<String, Mount>,
}
type Placed = BTreeMap<(usize, String), Rc<Instance>>;
impl Instance {
    fn parent(&self, name: Option<&str>) -> (Mount, bool) {
        name.filter(|n| !n.is_empty())
            .and_then(|n| {
                self.helpers
                    .get(&n.to_ascii_lowercase())
                    .copied()
                    .or(self.attachment_root)
            })
            .map(|m| (m, true))
            .unwrap_or((self.anchor, false))
    }
}
/// A vehicle-wide clip aperture (the landing gear, a door or panel of the root itself): its index, the instances whose
/// nodes ride it with their closed and open channels, and whether it starts open.
struct ClipAperture {
    index: u32,
    riders: Riders,
    starts_open: bool,
    /// The catalog clips it plays (the landing gear's, a runtime door's bakes): a node it moves on a rig is one these
    /// clips' surviving tracks bind (confirmation round, Astra finding 2).
    clips: Vec<usize>,
}
enum Riders {
    /// Every instance without an aperture of its own, bound by node name (a root fragment the runtime makes no door of,
    /// whose initial row is all F8 uses).
    All { closed: motion::Keys, open: motion::Keys },
    /// The landing gear: each rig its own clips (`AppliesTo`). A runtime door: only its qualifying rigs play its door
    /// calls, each its own outcome (review round 1, Terra finding 1). By instance id: (closed, open).
    Rigs(BTreeMap<String, (motion::Keys, motion::Keys)>),
}
impl ClipAperture {
    /// The closed and open channels an instance's nodes take from this aperture, if it rides it.
    fn keys(&self, instance: &str) -> Option<(&motion::Keys, &motion::Keys)> {
        match &self.riders {
            Riders::All { closed, open } => Some((closed, open)),
            Riders::Rigs(rigs) => rigs.get(instance).map(|(c, o)| (c, o)),
        }
    }
    /// [`ClipAperture::keys`] when either endpoint keys the node.
    fn keying(&self, instance: &str, node: &geometry::Node) -> Option<(&motion::Keys, &motion::Keys)> {
        self.keys(instance).filter(|(closed, open)| motion::keys_node(open, node) || motion::keys_node(closed, node))
    }
}
struct Builder<'a, F> {
    files: F,
    clips: &'a [J],
    assets: BTreeMap<String, Rc<Asset>>,
    pack: Pack,
    clip_apertures: Vec<ClipAperture>,
    /// A seat's port path (JSON) -> the SeatState tag its empty pose plays (Deploy or Retract).
    seat_rest: BTreeMap<String, String>,
    /// A root fragment aperture's unit, by fragment.
    root_units: BTreeMap<String, usize>,
    /// A vehicle (refusals) rather than an environment (whose doors one row cannot represent are written `other`).
    vehicle: bool,
    /// The nodes [`Mount::carrier`] names: (rig, node index in the rig's mesh).
    carriers: Vec<(usize, usize)>,
    /// Per moving aperture, the carriers its collision hangs on, for [`Builder::retime`].
    carried: BTreeSet<(u32, usize)>,
    /// The sets [`Mount::movers`] names, the empty set first.
    movers: Vec<BTreeSet<u32>>,
    model: Model,
}
/// What the `interior` writer reads of an assembled scene (WP-F8 §3.2).
pub(crate) struct Model {
    pub catalog: doors::Catalog,
    pub rigs: Vec<doors::Rig>,
    pub interactions: Vec<doors::Interaction>,
    /// Extra fragment names for the same reversible motion, keyed by rig and lower-case fragment.
    door_aliases: BTreeMap<(usize, String), usize>,
    pub units: Vec<Unit>,
    /// Per unit: its door, or `None` when no rig qualifies (`other`).
    pub doors: Vec<Option<Door>>,
    /// Rigs that qualify for two `door` units (finding r36-k5), as checked.
    pub shared: Vec<String>,
    /// Per pack aperture: its unit; `None` for the landing gear.
    pub aperture_unit: Vec<Option<usize>>,
    /// Instance id → unit (an instance that is its own aperture).
    pub instance_unit: BTreeMap<String, usize>,
    /// Instance id → its origin, mm, pack basis.
    pub origins: BTreeMap<String, [i32; 3]>,
    /// Per pack object: the id of the instance that placed it (`grid` for the physics grid).
    pub object_instance: Vec<String>,
    /// (interior, lower-case entity id) → instance id.
    pub placements: BTreeMap<(usize, String), String>,
    /// Per interior container: its frame in the pack basis (container-local CryEngine metres → pack millimetres ÷ 1000).
    pub containers: Vec<M>,
    /// Instance id → its pack-basis transform (CryEngine-local metres of the instance → pack metres).
    pub frames: BTreeMap<String, M>,
    /// Child port path (JSON) → instance id.
    pub ports: BTreeMap<String, String>,
    /// A vehicle with a lift (WP-F8 §3.2: one origin and one door per rig).
    pub has_lift: bool,
    /// Per record-less door aperture: the largest vertex distance (mm) between its bind-pose and closed-endpoint
    /// triangles (finding r38-a3: F8 starts it at its closed endpoint, the runtime at its bind pose).
    pub bind_deviation: BTreeMap<u32, f64>,
    /// An environment's doors one row cannot represent, written `other` (implementation note i15).
    pub unrepresentable: Vec<String>,
    /// Per support point, in support order: its gear's bone and the helper frame it was derived in (`canonical()` ×
    /// the helper's initial transform: CryEngine-local metres → pack metres), for WP-F7's archive test to re-derive the
    /// point from the record's sanitised target independently of the writer.
    pub gear_frames: Vec<(String, M)>,
    /// Per `Seat` pose id: its initial attachment frame before quantisation (the pose's `initial` matrix in metres, pack
    /// basis), for the seat's exit end, composed and rounded once (review round 3, Astra finding 7).
    pub seat_frames: BTreeMap<String, M>,
    /// Mesh helpers on seat access instances, keyed by port path.
    pub seat_access_helpers: BTreeMap<String, BTreeSet<String>>,
}
impl Model {
    pub(crate) fn door_unit(&self, door: &doors::Interaction) -> Option<usize> {
        self.units.iter().position(|u| u.rigs.contains(&door.rig) && u.fragment.eq_ignore_ascii_case(&door.fragment))
            .or_else(|| self.door_aliases.get(&(door.rig, door.fragment.to_ascii_lowercase())).copied())
    }
}
/// Every instance's record by the id `place` gives it.
pub(crate) fn instance_records(scene: &J) -> BTreeMap<String, &J> {
    instances(scene).into_iter().map(|(id, record, _)| (id, record)).collect()
}
/// A seat's rig-timed action (WP-F8 §3.2's seats row): the playback ticks of the `SeatState` fragment's options for
/// `tag` on a rig at speed 1 (`PlayRigs`, `SCSeatRuntime.cpp:519`), when the rig has such clips of its own.
pub(crate) fn seat_rig_playback(model: &Model, rig: usize, tag: &str) -> Result<SeatPlayback> {
    doors::playback(&model.catalog, &model.rigs[rig], "SeatState", tag)
}
impl<'a, F: Fn(&str) -> Result<&'a [u8]>> Builder<'_, F> {
    /// The keys of a door endpoint: each clip at the end its signed playback reaches, a layer of its own in order.
    fn bake(&self, ends: &[(usize, bool)]) -> Result<motion::Keys> {
        let mut keys = motion::Keys::new();
        for (clip, last) in ends {
            let entry = &self.clips[self.model.catalog.clips[*clip].entry];
            keys.push(motion::channels(Some(entry), &self.files, *last)?);
        }
        Ok(keys)
    }
    /// Collision that hangs on another instance's frame poses the chain that carries it (review round 4, Astra finding 1):
    /// a child's collider on a door's bare helper moves with the door although it is no shape of the door's mesh. Once
    /// everything is placed, each door's bones on the carrying rig gain that node and its ancestors, and a door whose bones
    /// grew is analysed again: its completion then counts the clips that move the collider, and every rule that reads its
    /// bones (endpoint agreement, independent components, both endpoints keying the same channels) applies to them. The
    /// bakes do not read the bones, so the geometry placed stands (checked).
    fn retime(&mut self) -> Result<()> {
        let mut grown: BTreeSet<usize> = BTreeSet::new();
        for (a, k) in std::mem::take(&mut self.carried) {
            let Some(Some(u)) = self.model.aperture_unit.get(a as usize).copied() else { continue };
            if self.model.doors[u].is_none() {
                continue;
            }
            let (r, node) = self.carriers[k];
            let mesh = self.model.rigs[r].mesh.clone();
            let asset = self.asset(&mesh)?;
            let bones = self.model.units[u].bones.entry(r).or_default();
            let mut at = Some(node);
            while let Some(i) = at {
                if bones.insert(asset.nodes[i].name.clone()) {
                    grown.insert(u);
                }
                at = asset.nodes[i].parent;
            }
        }
        for u in grown {
            let unit = &self.model.units[u];
            match doors::analyse(&self.model.catalog, &self.model.rigs, &self.model.interactions, unit) {
                Ok(Some(d)) => {
                    let before = self.model.doors[u].as_ref().expect("a door");
                    ensure!(d.bakes == before.bakes && d.qualifying == before.qualifying, "{}: its endpoints changed when its bones grew", unit.id);
                    self.model.doors[u] = Some(d);
                }
                Ok(None) => bail!("{}: no longer a door when its bones grew", unit.id),
                Err(e) if !self.vehicle => {
                    self.model.unrepresentable.push(format!("{}: {e:#}", unit.id));
                    self.model.doors[u] = None;
                }
                Err(e) => return Err(e),
            }
        }
        Ok(())
    }
    fn asset(&mut self, path: &str) -> Result<Rc<Asset>> {
        if let Some(asset) = self.assets.get(path) {
            return Ok(asset.clone());
        }
        let asset = Rc::new(Asset::read((self.files)(path)?).with_context(|| format!("reading {path}"))?);
        self.assets.insert(path.into(), asset.clone());
        Ok(asset)
    }
    fn place(
        &mut self,
        id: String,
        record: &J,
        parent: Mount,
        helper: bool,
        local: M,
        layer: Layer,
    ) -> Result<Instance> {
        let Some(path) = record["mesh_asset"].as_str() else {
            let anchor = parent.then(local);
            self.model.origins.insert(id.clone(), quant((canonical() * anchor.closed).transform_point3(V::ZERO), 1000.)?);
            self.model.frames.insert(id.clone(), canonical() * anchor.closed);
            return Ok(Instance {
                anchor,
                attachment_root: None,
                helpers: BTreeMap::new(),
            });
        };
        let asset = self.asset(path)?;
        let anchor = parent.then(if helper {
            local * asset.root.inverse()
        } else {
            cry() * local * cry().inverse()
        });
        // WP-F8 §3.2: a door entity's origin (its placement's translation) and frame, pack basis.
        self.model.origins.insert(id.clone(), quant((canonical() * anchor.closed).transform_point3(V::ZERO), 1000.)?);
        self.model.frames.insert(id.clone(), canonical() * anchor.closed);
        let mut instance = Instance {
            attachment_root: Some(anchor.then(asset.attachment_root)),
            anchor,
            helpers: BTreeMap::new(),
        };
        // SOC placements identify a shared clip owner by source geometry. Loadout and
        // promoted children identify their controller by entity class.
        let owner = record["cgf_path"]
            .as_str()
            .map(|p| p.strip_prefix("Data/").unwrap_or(p))
            .or(record["entity_name"].as_str())
            .unwrap_or_default();
        let (door, port) = (&record["door"], &record["port_path"]);
        // `plan` decided which instances have an aperture. Its tags, and the clips that pose it where its unit is no
        // runtime door: a record's by its tags, the instance's own; otherwise the ones that the door's calls play.
        let unit = self.model.instance_unit.get(&id).copied();
        let clips = self.clips;
        let (open_tag, close_tag, clip, close_clip) = match unit {
            None => (None, None, None, None),
            Some(_) if door.is_object() => {
                let own = |tag: &str| motion::clip(clips, owner, port, tag);
                let transition = door["transition_tag"].as_str();
                let open_tag = transition.or(door["open_tag"].as_str());
                let clip = own(open_tag.unwrap_or("Open"));
                let close_tag = door["close_tag"].as_str().or_else(|| own("Close").map(|_| "Close"));
                let close_clip = close_tag.filter(|_| door["transition_tag"].is_null()).and_then(own);
                (open_tag.or(clip.map(|_| "Open")), close_tag, clip, close_clip)
            }
            Some(u) => {
                let Unit { fragment, rigs, .. } = &self.model.units[u];
                let called = |tag: &str| doors::call_entry(&self.model.catalog, &self.model.rigs[rigs[0]], fragment, tag).map(|entry| &clips[entry]);
                let close_clip = called("Close");
                (Some("Open"), close_clip.map(|_| "Close"), called("Open"), close_clip)
            }
        };
        // One reversible clip can carry both Open and Close: the game closes it by playing it backwards to its first frame.
        let close_clip = close_clip.filter(|c| !clip.is_some_and(|open| std::ptr::eq(open, *c)));
        let aperture = if unit.is_some() {
            let index = self.pack.apertures.len().try_into()?;
            self.pack.apertures.push(Aperture {
                id: id.clone(),
                initial_open: door["is_opened"].as_bool(),
                open_tag: open_tag.map(str::to_owned),
                close_tag: close_tag.map(str::to_owned),
            });
            self.model.aperture_unit.push(unit);
            Some(index)
        } else {
            None
        };
        let open = motion::Keys::of(motion::channels(clip, &self.files, true)?);
        let closed = motion::Keys::of(motion::channels(close_clip.or(clip), &self.files, close_clip.is_some())?);
        // A runtime door (WP-F8 §3.2) bakes its endpoints by the signed playback of its agreeing complete outcome on
        // this instance's rig; an aperture the runtime does not treat as a door keeps the bake above (its initial row is
        // all F8 uses of it).
        let plan = unit
            .and_then(|u| self.model.doors[u].as_ref())
            .and_then(|d| d.bakes.get(&id))
            .cloned();
        let (open, closed) = match plan {
            Some(b) => (self.bake(&b.open)?, self.bake(&b.closed)?),
            None => (open, closed),
        };
        let mut worlds: Vec<Mount> = Vec::new();
        // Geometry rides a door that either endpoint keys (review round 2, Terra finding 5; an alias node receives nothing).
        let driven = aperture.filter(|_| asset.nodes.iter().any(|node| motion::keys_node(&open, node) || motion::keys_node(&closed, node)));
        let starts_open = door["is_opened"].as_bool() == Some(true);
        // Without a door of its own, an instance's nodes follow the vehicle-wide clip apertures (the landing gear, the
        // root's own doors and panels) that key them, node by node; an unkeyed node rides its parent.
        let clip_apertures = std::mem::take(&mut self.clip_apertures);
        // The empty seat holds the endpoint of its setup action, if any (see simulation-pack.md, Seat routes).
        // The clips are chosen as the runtime chooses them (`motion::fragment_play`: the SeatState fragment only, the seat's
        // own clips first, one option, each at the end its speed reaches).
        let rest_tag = serde_json::to_string(&record["port_path"])
            .ok()
            .and_then(|port| self.seat_rest.get(&port))
            .cloned();
        let mut none = motion::Keys::new();
        if let Some(tag) = rest_tag {
            let binds = |c: &J| {
                motion::is_for(c, &self.pack.frame, owner, port) && motion::channels(Some(c), &self.files, true)
                    .is_ok_and(|keys| asset.nodes.iter().any(|n| n.animate && keys.contains_key(&motion::bucket(&n.name))))
            };
            for (clip, last) in motion::fragment_play(self.clips, owner, "SeatState", &tag, binds) {
                none.push(motion::channels(Some(clip), &self.files, last)?);
            }
        }
        let base = if aperture.is_some() {
            Mount::fixed(anchor.initial())
        } else {
            anchor
        };
        // The bind pose, for a record-less door's deviation from its baked closed endpoint (WP-F8 §3.2, finding r38-a3).
        let mut binds: Vec<M> = Vec::new();
        // Per node, the moving apertures (the landing gear, runtime doors) that actually move it: those that key it or an
        // ancestor, and those that move the frame it hangs on. An object two of them move has a pose one aperture cannot
        // carry, and an object one moves rides that one (review round 2, Terra finding 1; implementation note i18;
        // confirmation round, Astra finding 1: the sets are carried through nodes and attachments, never assumed).
        let moving: Vec<bool> = self.model.aperture_unit.iter().map(|u| u.is_none_or(|u| self.model.doors[u].is_some())).collect();
        let is_moving = |a: u32| moving.get(a as usize).copied().unwrap_or(false);
        // This instance's rig: a node of it that a door moves carries whatever hangs on it (`Mount::carrier`).
        let rig = self.model.rigs.iter().position(|r| r.id == id);
        // Per moving clip aperture, the nodes of this rig its clips' surviving tracks bind (`DeriveBinding`): a bucket whose
        // selected variant the importer discards moves nothing (confirmation round, Astra finding 2).
        let tracked: BTreeMap<u32, BTreeSet<String>> = clip_apertures
            .iter()
            .filter(|c| is_moving(c.index))
            .map(|c| {
                let bones = rig
                    .map(|r| c.clips.iter().flat_map(|&k| self.model.catalog.binding(k, &self.model.rigs[r])).map(|t| t.bone).collect())
                    .unwrap_or_default();
                (c.index, bones)
            })
            .collect();
        let moves_node = |c: &ClipAperture, node: &geometry::Node| c.keying(&id, node).is_some() && tracked.get(&c.index).is_some_and(|t| t.contains(&node.name));
        let own_moving = aperture.filter(|a| is_moving(*a));
        let mut node_movers: Vec<BTreeSet<u32>> = Vec::new();
        let mut shared_objects: Vec<(String, BTreeSet<u32>)> = Vec::new();
        for (k, node) in asset.nodes.iter().enumerate() {
            let parent = node.parent.map(|i| worlds[i]).unwrap_or(base);
            // The instance's root takes what moves its anchor (the frame it hangs on), even where its own door places it
            // at that frame's initial pose.
            let mut movers = node.parent.map_or_else(|| self.movers[anchor.movers].clone(), |i| node_movers[i].clone());
            let own_keys = driven.is_some() && (motion::keys_node(&open, node) || motion::keys_node(&closed, node));
            if own_keys && let Some(a) = own_moving {
                movers.insert(a);
            }
            // The landing gear and the root's runtime doors, an instance with a door of its own included: the untargeted gear
            // poses every rig it binds (`AppliesTo`, `SCVehicle.cpp:95`; review round 4, Astra finding 4 and Kimi finding 1).
            let mut moving_clip = None;
            for c in clip_apertures.iter().filter(|c| is_moving(c.index)) {
                if moves_node(c, node) {
                    movers.insert(c.index);
                    moving_clip = moving_clip.or(Some(c));
                }
            }
            let bind_m = node.parent.map(|i| binds[i]).unwrap_or(base.closed) * node.local;
            binds.push(bind_m);
            let own_moves = own_moving.is_some_and(|a| movers.contains(&a));
            let parent_moves = !self.movers[parent.movers].is_empty();
            // A fixed aperture (`other`) keying the node: it takes the node only where nothing moves it; under a moving frame
            // it holds its initial transform and the moving owner stays (review round 4, Astra finding 3; confirmation round,
            // Astra finding 4).
            let fixed = clip_apertures.iter().filter(|c| aperture.is_none() && !is_moving(c.index)).find_map(|c| {
                let (c_closed, c_open) = c.keying(&id, node)?;
                Some((c.index, c_closed, c_open, c.starts_open))
            });
            let own_door = || driven.map(|index| (&closed, Some((index, &open, starts_open))));
            let (closed_keys, mount_open, keyed_here) = if own_moves || (driven.is_some() && moving_clip.is_none() && !parent_moves) {
                // The node rides the instance's own door (an unkeyed node of it: as before, its aperture without motion).
                let (c, o) = own_door().expect("driven");
                (c, o, own_keys)
            } else if let Some(c) = moving_clip {
                let (c_closed, c_open) = c.keying(&id, node).expect("keys the node");
                (c_closed, Some((c.index, c_open, c.starts_open)), true)
            } else if let Some((index, c_closed, c_open, c_starts_open)) = fixed {
                if parent_moves { (c_closed, None, false) } else { (c_closed, Some((index, c_open, c_starts_open)), true) }
            } else {
                (if aperture.is_some() { &closed } else { &none }, None, false)
            };
            let closed_m = parent.closed * motion::local(node, closed_keys, path)?;
            let interned = if movers == self.movers[parent.movers] {
                parent.movers
            } else {
                self.movers.push(movers.clone());
                self.movers.len() - 1
            };
            let mut mount = if let Some((index, keys, starts_open)) = mount_open {
                let carrier = match rig.filter(|_| keyed_here) {
                    Some(r) => {
                        self.carriers.push((r, k));
                        Some(self.carriers.len() - 1)
                    }
                    None => parent.carrier,
                };
                Mount {
                    closed: closed_m,
                    open: Some((
                        index,
                        parent.open.map_or(parent.closed, |(_, m)| m)
                            * motion::local(node, keys, path)?,
                    )),
                    starts_open,
                    movers: 0,
                    carrier,
                }
            } else {
                parent.then(motion::local(node, closed_keys, path)?)
            };
            mount.movers = interned;
            worlds.push(mount);
            instance
                .helpers
                .entry(node.name.to_ascii_lowercase())
                .or_insert(mount);
            for (part, faces) in &node.shapes {
                let triangles = bake(faces, canonical() * closed_m)?;
                if triangles.is_empty() {
                    continue;
                }
                self.model.object_instance.push(id.clone());
                // An object rides the moving aperture that moves it (a gear-moved bracket of a door instance rides the gear),
                // else its instance's aperture, else its frame's.
                let object_aperture = match mount.open {
                    Some((a, _)) if Some(a) != aperture && is_moving(a) => Some(a),
                    open => aperture.or(open.map(|(i, _)| i)),
                };
                if !movers.iter().all(|m| Some(*m) == object_aperture) {
                    let mut all = movers.clone();
                    all.extend(object_aperture.filter(|a| is_moving(*a)));
                    shared_objects.push((format!("{id}/{}:{}#{part}", node.gltf_index, node.name), all));
                }
                if let (Some(a), Some(c)) = (object_aperture.filter(|a| is_moving(*a)), mount.carrier) {
                    self.carried.insert((a, c));
                }
                // A door that closes in reverse is posed at its first frame (`ApplyDoorRestPoses`), with a record or without.
                if let Some(a) = object_aperture
                    && let Some(Some(u)) = self.model.aperture_unit.get(a as usize)
                    && self.model.doors[*u].as_ref().is_some_and(|d| !d.has_record && d.close_mode != CloseMode::Reversed)
                {
                    let bind = bake(faces, canonical() * bind_m)?;
                    let deviation = bind
                        .iter()
                        .flatten()
                        .zip(triangles.iter().flatten())
                        .map(|(p, q)| (0..3).map(|k| f64::from(p[k] - q[k]).powi(2)).sum::<f64>().sqrt())
                        .fold(0f64, f64::max);
                    let e = self.model.bind_deviation.entry(a).or_insert(0.);
                    *e = e.max(deviation);
                }
                self.pack.objects.push(Object {
                    id: format!("{id}/{}:{}#{part}", node.gltf_index, node.name),
                    layer,
                    triangles,
                    aperture: object_aperture,
                    open_triangles: mount
                        .open
                        .map(|(_, m)| bake(faces, canonical() * m))
                        .transpose()?,
                });
            }
            node_movers.push(movers);
        }
        self.clip_apertures = clip_apertures;
        for (object, apertures) in shared_objects {
            let names: Vec<&str> = apertures.iter().map(|a| self.pack.apertures[*a as usize].id.as_str()).collect();
            let message = format!(
                "{object}: moved by {} apertures, {}; one object rides one aperture (WP-F8 §3.2, implementation note i18)",
                apertures.len(),
                names.join(" and ")
            );
            ensure!(!self.vehicle, "{message}");
            // An environment's doors are fixed in Phase 1 (note i15): those doors are written `other` and listed.
            self.model.unrepresentable.push(message.clone());
            for a in apertures {
                if let Some(Some(u)) = self.model.aperture_unit.get(a as usize).copied()
                    && self.model.doors[u].take().is_some()
                {
                    self.model.unrepresentable.push(format!("{}: {message}", self.model.units[u].id));
                }
            }
        }
        if !arr(&record["seat_access"]["entrances"]).is_empty() && !arr(&record["port_path"]).is_empty() {
            self.model.seat_access_helpers.insert(serde_json::to_string(&record["port_path"])?, instance.helpers.keys().cloned().collect());
        }
        Ok(instance)
    }
}

/// Read a decomposed scene using package-root mesh paths and manifest-relative animation paths.
pub fn from_files<'a>(scene: &[u8], files: impl Fn(&str) -> Result<&'a [u8]>) -> Result<Pack> {
    let scene: J = serde_json::from_slice(scene)?;
    Ok(assemble(&scene, files, None, true)?.0)
}
/// A decomposed scene's contact pack and the model the `interior` writer reads (WP-F8 §3.2), from package files.
#[cfg(test)]
pub(crate) fn model_from_files<'a>(
    scene: &J,
    files: impl Fn(&str) -> Result<&'a [u8]>,
    vehicle: bool,
) -> Result<(Pack, Model)> {
    let (pack, _, model) = assemble(scene, files, None, vehicle)?;
    Ok((pack, model))
}
/// The scene's instances in placement order (the root, its children, each container's placements), with the id
/// `place` gives each, its record and its owner (`OwnerEntity`: a child's entity name, a placement's geometry path).
fn instances(scene: &J) -> Vec<(String, &J, String)> {
    let root = &scene["root_entity"];
    let owner = |r: &J| {
        r["cgf_path"]
            .as_str()
            .map(|p| p.strip_prefix("Data/").unwrap_or(p))
            .or(r["entity_name"].as_str())
            .unwrap_or_default()
            .to_owned()
    };
    let name = root["entity_name"].as_str().unwrap_or_default();
    let mut out = vec![(name.to_owned(), root, owner(root))];
    for (i, c) in arr(&scene["children"]).iter().enumerate() {
        out.push((format!("child/{i}:{}", c["entity_name"].as_str().unwrap_or_default()), c, owner(c)));
    }
    for (i, container) in arr(&scene["interiors"]).iter().enumerate() {
        let cname = container["name"].as_str().unwrap_or_default();
        for (j, p) in arr(&container["placements"]).iter().enumerate() {
            let label = p["entity_name"].as_str().or(p["mesh_asset"].as_str()).unwrap_or_default();
            out.push((format!("interior/{i}:{cname}/{j}:{label}"), p, owner(p)));
        }
    }
    out
}
fn has_tag(f: &J, tag: &str) -> bool {
    arr(&f["frag_tags"]).iter().chain(arr(&f["tags"])).any(|v| v.as_str().is_some_and(|s| s.eq_ignore_ascii_case(tag)))
}
impl<'s, 'a, F: Fn(&str) -> Result<&'a [u8]>> Builder<'s, F> {
    /// The pre-pass (WP-F8 §3.2): the rigs, the runtime's door interactions, the door units (each instance that is its
    /// own aperture, each root fragment aperture) and each unit's door, before anything is placed.
    fn plan(&mut self, scene: &'s J, name: &str, vehicle: bool) -> Result<()> {
        self.model.has_lift = vehicle && arr(&scene["interiors"]).iter().any(|i| !arr(&i["lifts"]).is_empty());
        let mut rigs = vec![];
        let mut own: BTreeMap<String, (usize, Option<String>)> = BTreeMap::new(); // instance → (rig or MAX, fragment)
        let mut free: BTreeMap<String, usize> = BTreeMap::new(); // instance without an aperture of its own → rig
        let mut shapes: BTreeMap<String, BTreeSet<String>> = BTreeMap::new();
        // The helpers that carry another instance's collision, resolved before any door is analysed: they pose the
        // collision of a door that moves them (confirmation round, Astra finding 3).
        let carrying = self.attached_collision(scene, name)?;
        for (id, record, owner) in instances(scene) {
            let (door, port) = (&record["door"], &record["port_path"]);
            let mut rig_index = usize::MAX;
            if let Some(path) = record["mesh_asset"].as_str() {
                let asset = self.asset(path)?;
                let nodes: Vec<String> = asset.nodes.iter().map(|n| n.name.clone()).collect();
                let animate: Vec<bool> = asset.nodes.iter().map(|n| n.animate).collect();
                let bind: Vec<(Q, V)> = asset
                    .nodes
                    .iter()
                    .map(|n| {
                        let (_, r, t) = n.local.to_scale_rotation_translation();
                        (r, t)
                    })
                    .collect();
                let mut with_shapes = BTreeSet::new();
                let carried = carrying.get(&id);
                for (i, n) in asset.nodes.iter().enumerate() {
                    if !n.shapes.is_empty() || carried.is_some_and(|c| c.contains(&i)) {
                        let mut p = Some(n);
                        while let Some(x) = p {
                            with_shapes.insert(x.name.clone());
                            p = x.parent.map(|i| &asset.nodes[i]);
                        }
                    }
                }
                shapes.insert(id.clone(), with_shapes);
                let rig = doors::Rig {
                    id: id.clone(),
                    owner: owner.clone(),
                    loadout_port: doors::port_key(port),
                    mesh: path.to_owned(),
                    context: record["scope_context"].as_str().unwrap_or("Self").to_owned(),
                    nodes,
                    animate,
                    door: doors::DoorRecord::read(door),
                    origin_mm: [0; 3],
                    bind,
                };
                if (0..self.model.catalog.clips.len()).any(|c| self.model.catalog.binds(c, &rig)) {
                    rig_index = rigs.len();
                    rigs.push(rig);
                }
            }
            if door.is_object() {
                let tag = door["transition_tag"].as_str().or(door["open_tag"].as_str()).unwrap_or("Open");
                let fragment = motion::clip(self.clips, &owner, port, tag)
                    .and_then(|c| arr(&c["fragments"]).iter().find(|f| has_tag(f, tag)))
                    .and_then(|f| f["fragment"].as_str())
                    .map(str::to_owned);
                own.insert(id, (rig_index, fragment));
            } else if rig_index != usize::MAX {
                free.insert(id, rig_index);
            }
        }
        // The runtime's door interactions (`CollectDoors`). They alone decide which instance without a door record is a
        // door, whoever's clips it plays: it has an aperture of its own for the first one that no root fragment holds.
        let interactions = doors::collect_doors(&self.model.catalog, &rigs);
        let root_fragments = self.root_fragments(name);
        free.retain(|id, rig| {
            let its_own = |d: &&doors::Interaction| d.rig == *rig && !root_fragments.iter().any(|f| f.eq_ignore_ascii_case(&d.fragment));
            let Some(door) = interactions.iter().find(its_own) else { return true };
            own.insert(id.clone(), (*rig, Some(door.fragment.clone())));
            false
        });
        // Instance units. With a record: the fragment of its own open clip, else (a rig that plays the vehicle's clips, as
        // the runtime lets a rig without clips of its own) the fragment of its first runtime door interaction. Every other
        // interaction is accounted for after the analysis.
        let mut units: Vec<Unit> = vec![];
        for (id, (rig, fragment)) in &own {
            let mut bones = BTreeMap::new();
            let mut unit_rigs = vec![];
            if *rig != usize::MAX {
                unit_rigs.push(*rig);
                bones.insert(*rig, shapes.get(id).cloned().unwrap_or_default());
            }
            self.model.instance_unit.insert(id.clone(), units.len());
            let fragment = fragment.clone().or_else(|| interactions.iter().find(|d| d.rig == *rig).map(|d| d.fragment.clone()));
            units.push(Unit { id: id.clone(), fragment: fragment.unwrap_or_default(), rigs: unit_rigs, bones });
        }
        // Root fragment units (`<root>/<fragment>`, the fragment an FName, case-insensitive: review round 3, Kimi finding 3):
        // the rigs without an aperture of their own the runtime makes a door of for the fragment (its `CollectDoors`
        // interactions, whichever clips bind them: review round 4, Kimi finding 2); per rig, the bones that pose the
        // aperture's collision: the shape nodes the clips its door calls select move (a node they key, or a keyed
        // ancestor's descendant) and their ancestors (review round 3, Astra finding 1 and Kimi finding 1: not every bone
        // the root's clips key, which counted a light without collision and missed a rig's own clips).
        for fragment in root_fragments {
            let mut unit_rigs = vec![];
            let mut bones = BTreeMap::new();
            for &r in free.values() {
                if !interactions.iter().any(|d| d.rig == r && d.fragment.eq_ignore_ascii_case(&fragment)) {
                    continue;
                }
                let keyed: BTreeSet<String> = doors::call_clips(&self.model.catalog, &rigs[r], &fragment)
                    .into_iter()
                    .flat_map(|c| self.model.catalog.binding(c, &rigs[r]))
                    .map(|t| t.bone)
                    .collect();
                let asset = self.asset(&rigs[r].mesh)?;
                let mut set = BTreeSet::new();
                let carried = carrying.get(&rigs[r].id);
                for (i, _) in asset.nodes.iter().enumerate().filter(|(i, n)| !n.shapes.is_empty() || carried.is_some_and(|c| c.contains(i))) {
                    let mut chain = vec![];
                    let mut p = Some(i);
                    while let Some(x) = p {
                        chain.push(asset.nodes[x].name.clone());
                        p = asset.nodes[x].parent;
                    }
                    if chain.iter().any(|n| keyed.contains(n)) {
                        set.extend(chain);
                    }
                }
                unit_rigs.push(r);
                bones.insert(r, set);
            }
            self.root_units.insert(fragment.to_ascii_lowercase(), units.len());
            units.push(Unit { id: format!("{name}/{fragment}"), fragment, rigs: unit_rigs, bones });
        }
        let mut found = vec![];
        for u in &units {
            // An environment's doors are fixed in Phase 1 (WP-F8 §6.2, implementation note i15): a door one row cannot
            // represent is written `other` (fixed at its initial row) and reported, where a vehicle's is refused.
            match doors::analyse(&self.model.catalog, &rigs, &interactions, u) {
                Ok(d) => found.push(d),
                Err(e) if !vehicle => {
                    self.model.unrepresentable.push(format!("{}: {e:#}", u.id));
                    found.push(None);
                }
                Err(e) => return Err(e),
            }
        }
        // Every runtime door interaction is a unit's (review round 1, Terra finding 4; implementation note i16): a unit
        // holds an interaction when the rig is among its rigs and the fragment is its own or an equivalent alias. An instance is one aperture
        // with one fragment, so a rig the runtime makes a door of for a second fragment (shared bone names, a root
        // fragment on an instance with an aperture of its own) has motion no row carries: refused on a vehicle; in an
        // environment, whose doors are fixed in Phase 1 (note i15), its doors are written `other` and listed.
        let mut lost: BTreeSet<usize> = BTreeSet::new();
        for i in &interactions {
            if units.iter().any(|u| u.rigs.contains(&i.rig) && u.fragment.eq_ignore_ascii_case(&i.fragment)) {
                continue;
            }
            let aliases = units.iter().enumerate().filter(|(index, u)| {
                vehicle && found[*index].as_ref().is_some_and(|d| d.qualifying.contains(&i.rig))
                    && doors::same_reversible_call(&self.model.catalog, &rigs[i.rig], &u.fragment, &i.fragment)
            }).map(|(index, _)| index).collect::<Vec<_>>();
            if let [unit] = aliases.as_slice() {
                self.model.door_aliases.insert((i.rig, i.fragment.to_ascii_lowercase()), *unit);
                continue;
            }
            let held: Vec<String> = units.iter().filter(|u| u.rigs.contains(&i.rig)).map(|u| format!("{} (fragment {})", u.id, u.fragment)).collect();
            let message = format!(
                "rig {}: the runtime's door interaction for fragment {} (joint {}) has no aperture row; the rig's apertures: {} (WP-F8 §3.2, implementation note i16)",
                rigs[i.rig].id,
                i.fragment,
                i.joint,
                if held.is_empty() { "none".to_owned() } else { held.join(", ") }
            );
            ensure!(!vehicle, "{message}");
            self.model.unrepresentable.push(message);
            lost.insert(i.rig);
        }
        for (u, d) in units.iter().zip(found.iter_mut()) {
            if let Some(rig) = d.as_ref().and_then(|d| d.qualifying.iter().find(|r| lost.contains(r))) {
                self.model
                    .unrepresentable
                    .push(format!("{}: rig {} is also the runtime's door for a fragment no row holds (implementation note i16)", u.id, rigs[*rig].id));
                *d = None;
            }
        }
        // Doors sharing a rig (findings r36-k5, r40-a5, r41-a1): refused on a vehicle; in an environment each conflicting
        // pair is written `other` and listed, like every environment door one row cannot represent (note i15; review
        // round 2, Terra finding 6 and Kimi finding 2).
        let indexed: Vec<usize> = (0..units.len()).filter(|&u| found[u].is_some()).collect();
        let pairs: Vec<(&Unit, &Door)> = indexed.iter().map(|&u| (&units[u], found[u].as_ref().unwrap())).collect();
        let (shared, conflicts) = doors::shared_rig_conflicts(&self.model.catalog, &rigs, &pairs, self.model.has_lift);
        if vehicle && let Some(c) = conflicts.first() {
            bail!("{}", c.message);
        }
        for c in conflicts {
            for u in [indexed[c.a], indexed[c.b]] {
                self.model.unrepresentable.push(format!("{}: {}", units[u].id, c.message));
                found[u] = None;
            }
        }
        self.model.shared = shared;
        self.model.rigs = rigs;
        self.model.interactions = interactions;
        self.model.units = units;
        self.model.doors = found;
        Ok(())
    }
    /// Per instance, the nodes of its mesh another instance's collision hangs on (directly, or through instances and
    /// containers hung on it in turn), resolved as `assemble` resolves attachments: a child by its parent port, else its
    /// parent entity, on `parent_node_name`; a container on its parent entity's `parent_node_name`; a placement on its
    /// `parent_attachment` target when that resolves, else its container (confirmation round, Astra finding 3).
    fn attached_collision(&mut self, scene: &J, name: &str) -> Result<BTreeMap<String, BTreeSet<usize>>> {
        // The frames something hangs on, in placement order: (what hangs, the instance and node it hangs on).
        enum Hanger {
            Instance(String),
            Container(usize),
        }
        let mut edges: Vec<(Hanger, String, Option<usize>)> = vec![];
        let mut collision: BTreeSet<String> = BTreeSet::new();
        let mut meshes: BTreeMap<String, Rc<Asset>> = BTreeMap::new();
        for (id, record, _) in instances(scene) {
            if let Some(path) = record["mesh_asset"].as_str() {
                let asset = self.asset(path)?;
                if asset.nodes.iter().any(|n| !n.shapes.is_empty()) {
                    collision.insert(id.clone());
                }
                meshes.insert(id, asset);
            }
        }
        // A helper by name on an instance (its first node of that name, ignoring case, as `Instance::helpers` keeps it).
        let helper = |meshes: &BTreeMap<String, Rc<Asset>>, on: &str, node: Option<&str>| -> Option<usize> {
            let node = node.filter(|n| !n.is_empty())?;
            meshes.get(on)?.nodes.iter().position(|n| n.name.eq_ignore_ascii_case(node))
        };
        let mut entities: BTreeMap<String, String> = BTreeMap::from([(name.to_ascii_lowercase(), name.to_owned()), (String::new(), name.to_owned())]);
        let mut ports: BTreeMap<String, String> = BTreeMap::new();
        let mut placed: BTreeMap<(usize, String), String> = BTreeMap::new();
        for (i, c) in arr(&scene["children"]).iter().enumerate() {
            let id = format!("child/{i}:{}", c["entity_name"].as_str().unwrap_or_default());
            let path = arr(&c["port_path"]);
            let by_port = path.split_last().and_then(|(_, parents)| serde_json::to_string(parents).ok()).and_then(|k| ports.get(&k).cloned());
            let named = c["parent_entity_name"].as_str().unwrap_or_default().to_ascii_lowercase();
            if let Some(parent) = by_port.or_else(|| entities.get(&named).cloned()) {
                let node = helper(&meshes, &parent, c["parent_node_name"].as_str());
                edges.push((Hanger::Instance(id.clone()), parent, node));
            }
            if let (Some(interior), Some(guid)) = (c.pointer("/placement/interior").and_then(J::as_u64), c.pointer("/placement/entity_id").and_then(J::as_str)) {
                placed.insert((usize::try_from(interior)?, guid.to_ascii_lowercase()), id.clone());
            }
            if !path.is_empty() {
                ports.insert(serde_json::to_string(path)?, id.clone());
            }
            entities.insert(c["entity_name"].as_str().unwrap_or_default().to_ascii_lowercase(), id);
        }
        for (i, container) in arr(&scene["interiors"]).iter().enumerate() {
            let owner = entities.get(&container["parent_entity_name"].as_str().unwrap_or_default().to_ascii_lowercase()).cloned();
            if let Some(owner) = &owner {
                let node = helper(&meshes, owner, container["parent_node_name"].as_str());
                edges.push((Hanger::Container(i), owner.clone(), node));
            }
            let cname = container["name"].as_str().unwrap_or_default();
            for (j, p) in arr(&container["placements"]).iter().enumerate() {
                let label = p["entity_name"].as_str().or(p["mesh_asset"].as_str()).unwrap_or_default();
                let id = format!("interior/{i}:{cname}/{j}:{label}");
                let attachment = &p["parent_attachment"];
                let target = attachment["parent_entity_id"]
                    .as_str()
                    .and_then(|guid| placed.get(&(i, guid.to_ascii_lowercase())))
                    .and_then(|on| helper(&meshes, on, attachment["attachment_target"].as_str()).map(|n| (on.clone(), n)));
                match target {
                    Some((on, n)) => edges.push((Hanger::Instance(id.clone()), on, Some(n))),
                    None => edges.push((Hanger::Instance(id.clone()), format!("\u{0}container:{i}"), None)),
                }
                if let Some(guid) = p["entity_id"].as_str() {
                    placed.insert((i, guid.to_ascii_lowercase()), id);
                }
            }
        }
        // Collision propagates from what hangs to what it hangs on, last placed first; a container is a frame of its own.
        let mut bearing = collision;
        let mut out: BTreeMap<String, BTreeSet<usize>> = BTreeMap::new();
        for (hanger, on, node) in edges.into_iter().rev() {
            let key = match hanger {
                Hanger::Instance(id) => id,
                Hanger::Container(i) => format!("\u{0}container:{i}"),
            };
            if !bearing.contains(&key) {
                continue;
            }
            bearing.insert(on.clone());
            if let Some(n) = node {
                out.entry(on).or_default().insert(n);
            }
        }
        Ok(out)
    }
    /// The root's own door and panel fragments (N6b): each fragment of a root-owned clip that carries `Open` in either
    /// tag array (`CollectDoors`' `HasTag`, finding r34-k10), the landing gear's apart, in first-appearance order; one
    /// fragment whatever its case (an FName), under its first spelling (review round 3, Kimi finding 3).
    fn root_fragments(&self, name: &str) -> Vec<String> {
        let mut fragments: Vec<String> = vec![];
        for c in self.clips.iter().filter(|c| root_owned(c, name)) {
            for f in arr(&c["fragments"]) {
                if let Some(fragment) = f["fragment"].as_str()
                    && !fragment.eq_ignore_ascii_case("Landing_Gear")
                    && has_tag(f, "Open")
                    && !fragments.iter().any(|x| x.eq_ignore_ascii_case(fragment))
                {
                    fragments.push(fragment.to_owned());
                }
            }
        }
        fragments
    }
}
/// A clip the root entity owns: no owner in the decomposed scene (the importer gives it the root), or the root's name.
fn root_owner(owner: &str, name: &str) -> bool {
    owner.is_empty() || owner.eq_ignore_ascii_case(name) || name.rsplit('.').next().is_some_and(|n| owner.eq_ignore_ascii_case(n))
}
/// A clip that only parts bring names those (`receiver_entities`) and is not the root's.
fn root_owned(c: &J, name: &str) -> bool {
    c["receiver_entities"].is_null() && c["owner_entity"].as_str().is_none_or(|o| root_owner(o, name))
}
fn assemble<'s, 'a>(
    scene: &'s J,
    files: impl Fn(&str) -> Result<&'a [u8]>,
    landing: Option<&crate::landing_data::Parsed>,
    vehicle: bool,
) -> Result<(Pack, Placed, Model)> {
    ensure!(
        matches!(scene["version"].as_u64(), Some(1 | 2))
            && scene["export_kind"]
                .as_str()
                .is_some_and(|s| s.eq_ignore_ascii_case("decomposed")),
        "unknown scene format"
    );
    let root = &scene["root_entity"];
    let name = string(root, "entity_name")?;
    let catalog = doors::Catalog::read(arr(&root["animations"]), name, &files)?;
    let mut b = Builder {
        files,
        clips: arr(&root["animations"]),
        assets: BTreeMap::new(),
        pack: Pack {
            frame: name.into(),
            objects: vec![],
            apertures: vec![],
            poses: vec![pose(name.into(), PoseKind::Frame, Mount::fixed(cry()))?],
            supports: vec![],
        },
        clip_apertures: vec![],
        seat_rest: BTreeMap::new(),
        root_units: BTreeMap::new(),
        vehicle,
        carriers: vec![],
        carried: BTreeSet::new(),
        movers: vec![BTreeSet::new()],
        model: Model {
            catalog,
            rigs: vec![],
            interactions: vec![],
            door_aliases: BTreeMap::new(),
            units: vec![],
            doors: vec![],
            shared: vec![],
            aperture_unit: vec![],
            instance_unit: BTreeMap::new(),
            origins: BTreeMap::new(),
            object_instance: vec![],
            placements: BTreeMap::new(),
            containers: vec![],
            frames: BTreeMap::new(),
            ports: BTreeMap::new(),
            has_lift: false,
            bind_deviation: BTreeMap::new(),
            unrepresentable: vec![],
            gear_frames: vec![],
            seat_frames: BTreeMap::new(),
            seat_access_helpers: BTreeMap::new(),
        },
    };
    b.plan(scene, name, vehicle)?;
    // The landing gear as an aperture (N6b), open as the prep step presents a parked ship (ASCVehicle::RestOnLandingGear):
    // every clip whose Landing_Gear fragment carries Compress, merged by name as the importer merges clips, at its last
    // keys, layered in order, each on the rigs that it binds. Closed is the rest pose. A parked ship starts landed.
    let gear_clips = motion::fragment_names(b.clips, "Landing_Gear", "Compress");
    if !gear_clips.is_empty() {
        let catalog = &b.model.catalog;
        let clips: Vec<usize> = (0..catalog.clips.len()).filter(|&k| gear_clips.contains(&catalog.clips[k].name)).collect();
        let mut rigs = BTreeMap::new();
        for rig in &b.model.rigs {
            let bound: Vec<usize> = clips.iter().copied().filter(|&k| catalog.binds(k, rig)).collect();
            let mut landed = motion::Keys::new();
            for clip_name in &gear_clips {
                let mut merged = motion::Channels::new();
                for clip in bound.iter().map(|&k| &catalog.clips[k]).filter(|c| c.name == *clip_name) {
                    motion::merge(&mut merged, motion::channels(Some(&b.clips[clip.entry]), &b.files, true)?);
                }
                landed.push(merged);
            }
            if !bound.is_empty() {
                rigs.insert(rig.id.clone(), (motion::Keys::new(), landed));
            }
        }
        let index = b.pack.apertures.len().try_into()?;
        b.pack.apertures.push(Aperture {
            id: format!("{name}/Landing_Gear"),
            initial_open: Some(true),
            open_tag: Some("Compress".into()),
            close_tag: None,
        });
        b.model.aperture_unit.push(None);
        b.clip_apertures.push(ClipAperture {
            index,
            riders: Riders::Rigs(rigs),
            starts_open: true,
            clips,
        });
    }
    // The root's own doors and panels (N6b, the Golem's entry door and component panels): each fragment of a clip the
    // root entity owns that carries Open (in either tag array, finding r34-k10) is an aperture `<root>/<fragment>`. A
    // runtime door moves its qualifying rigs only, each baked by the signed playback of its own agreeing complete
    // outcome (WP-F8 §3.2: open where the open playback ends; closed where its forward close ends, or where the open
    // playback starts when the call is reversible or its close inert; review round 1, Terra finding 1); any other keeps
    // the earlier bake for every instance (open: that clip's last keys; closed: a separate Close clip's last keys, or the
    // same clip's first keys). They start closed, as the game spawns a door without data.
    let root_clips: Vec<&J> = b.clips.iter().filter(|c| root_owned(c, name)).collect();
    let tagged = |c: &J, fragment: &str, tag: &str| {
        arr(&c["fragments"]).iter().any(|f| f["fragment"].as_str().is_some_and(|x| x.eq_ignore_ascii_case(fragment)) && has_tag(f, tag))
    };
    for fragment in b.root_fragments(name) {
        let Some(open_clip) = root_clips.iter().copied().find(|c| tagged(c, &fragment, "Open")) else {
            continue;
        };
        let close_clip = root_clips.iter().copied().find(|c| tagged(c, &fragment, "Close") && !std::ptr::eq(*c, open_clip));
        let unit = b.root_units.get(&fragment.to_ascii_lowercase()).copied();
        let plan = unit.and_then(|u| b.model.doors[u].as_ref()).map(|d| d.bakes.clone());
        let clips: Vec<usize> = plan.iter().flat_map(|bakes| bakes.values().flat_map(|b| b.open.iter().chain(&b.closed).map(|(c, _)| *c))).collect();
        let riders = match plan {
            Some(bakes) => {
                let mut rigs = BTreeMap::new();
                for (rig, bake) in bakes {
                    rigs.insert(rig, (b.bake(&bake.closed)?, b.bake(&bake.open)?));
                }
                Riders::Rigs(rigs)
            }
            None => Riders::All {
                open: motion::Keys::of(motion::channels(Some(open_clip), &b.files, true)?),
                closed: motion::Keys::of(match close_clip {
                    Some(c) => motion::channels(Some(c), &b.files, true)?,
                    None => motion::channels(Some(open_clip), &b.files, false)?,
                }),
            },
        };
        let index = b.pack.apertures.len().try_into()?;
        b.pack.apertures.push(Aperture {
            id: format!("{name}/{fragment}"),
            initial_open: None,
            open_tag: Some("Open".into()),
            close_tag: close_clip.map(|_| "Close".into()),
        });
        b.model.aperture_unit.push(unit);
        b.clip_apertures.push(ClipAperture { index, riders, starts_open: false, clips });
    }
    let root_instance = b.place(
        name.into(),
        root,
        Mount::fixed(M::IDENTITY),
        false,
        M::IDENTITY,
        Layer::Hull,
    )?;
    if let Some(landing) = landing {
        metadata::supports(&mut b.pack, &mut b.model.gear_frames, &root_instance, landing)?;
    }
    for (i, s) in arr(&root["physics_grid"]["shapes"]).iter().enumerate() {
        let faces = geometry::shape(s, |_| bail!("grid requires inline vertices"))?;
        b.model.object_instance.push("grid".into());
        b.pack.objects.push(Object {
            id: format!("{name}/grid/{i}"),
            layer: Layer::Grid,
            triangles: bake(&faces, canonical() * cry())?,
            aperture: None,
            open_triangles: None,
        });
    }
    let mut entities = BTreeMap::from([(name.to_ascii_lowercase(), root_instance.clone())]);
    entities.insert(String::new(), root_instance.clone());
    let mut ports = BTreeMap::new();
    let mut placed = Placed::new();
    // The seats' empty poses, from the seat access entrances that name them by port path.
    for c in arr(&scene["children"]) {
        for e in arr(&c["seat_access"]["entrances"]) {
            if let Some(tag) = crate::interior_data::SeatSkip::read(&e["enter"]["skip_state"]).and_then(|s| s.rest_tag()) {
                b.seat_rest.insert(serde_json::to_string(&e["seat_port_path"])?, tag.to_owned());
            }
        }
    }
    for (i, c) in arr(&scene["children"]).iter().enumerate() {
        let path = arr(&c["port_path"]);
        let owner = match path.split_last() {
            Some((_, [])) => Some(&root_instance),
            Some((_, parents)) => ports.get(&serde_json::to_string(parents)?),
            None => None,
        };
        let named = c["parent_entity_name"].as_str().unwrap_or_default();
        let parent = owner.filter(|_| path.len() > 1)
            .or_else(|| entities.get(&named.to_ascii_lowercase()))
            .with_context(|| format!("unresolved parent {named} for child {i}"))?;
        let (parent, helper) = parent.parent(c["parent_node_name"].as_str());
        let entity = string(c, "entity_name")?;
        let id = format!("child/{i}:{entity}");
        let instance = b.place(
            id.clone(),
            c,
            parent,
            helper,
            mat(&c["local_transform_sc"])?,
            Layer::Deck,
        )?;
        let attachment = &c["seat"]["attachment"];
        let socket_owner = match crate::interior_data::seat_name(&attachment["type"]) {
            None => Some(&instance),
            Some(kind) if kind.eq_ignore_ascii_case("Seat") => Some(&instance),
            Some(kind) if kind.eq_ignore_ascii_case("Host") => owner,
            _ => None,
        };
        if let Some(bone) = attachment["bone"].as_str().filter(|s| !s.is_empty())
            && let Some(mount) = socket_owner.and_then(|owner| owner.helpers.get(&bone.to_ascii_lowercase()))
        {
            let pose_id = format!("{id}/{bone}");
            let frame = canonical() * mount.initial() * (canonical() * cry()).inverse();
            b.model.seat_frames.insert(pose_id.clone(), frame);
            b.pack.poses.push(pose(pose_id, PoseKind::Seat, *mount)?);
        }
        if let (Some(interior), Some(guid)) = (
            c.pointer("/placement/interior").and_then(J::as_u64),
            c.pointer("/placement/entity_id").and_then(J::as_str),
        ) {
            placed.insert(
                (interior.try_into()?, guid.to_ascii_lowercase()),
                Rc::new(instance.clone()),
            );
            b.model.placements.insert((interior.try_into()?, guid.to_ascii_lowercase()), id.clone());
        }
        if !path.is_empty() {
            ports.insert(serde_json::to_string(path)?, instance.clone());
            b.model.ports.insert(serde_json::to_string(path)?, id);
        }
        entities.insert(entity.to_ascii_lowercase(), instance);
    }
    for (i, container) in arr(&scene["interiors"]).iter().enumerate() {
        let parent_name = container["parent_entity_name"].as_str().unwrap_or_default();
        let owner = entities
            .get(&parent_name.to_ascii_lowercase())
            .with_context(|| format!("unresolved parent {parent_name} for container {i}"))?;
        let (parent, helper) = owner.parent(container["parent_node_name"].as_str());
        let local = mat(&container["container_transform"])?;
        let anchor = parent.then(if helper {
            local
        } else {
            cry() * local * cry().inverse()
        });
        let frame = if helper { anchor } else { anchor.then(cry()) };
        let id = format!("interior/{i}:{}", string(container, "name")?);
        b.pack.poses.push(pose(id.clone(), PoseKind::Frame, frame)?);
        b.model.containers.push(canonical() * frame.closed);
        for (j, p) in arr(&container["placements"]).iter().enumerate() {
            let label = p["entity_name"]
                .as_str()
                .or(p["mesh_asset"].as_str())
                .unwrap_or_default();
            let attachment = &p["parent_attachment"];
            let attached = attachment["parent_entity_id"]
                .as_str()
                .and_then(|guid| placed.get(&(i, guid.to_ascii_lowercase())))
                .and_then(|instance| {
                    attachment["attachment_target"]
                        .as_str()
                        .and_then(|n| instance.helpers.get(&n.to_ascii_lowercase()))
                });
            let (parent, helper, local) = if let Some(m) = attached {
                (*m, true, metadata::offset(attachment)?)
            } else {
                (anchor, helper, mat(&p["transform"])?)
            };
            let instance = b.place(
                format!("{id}/{j}:{label}"),
                p,
                parent,
                helper,
                local,
                Layer::Deck,
            )?;
            if let Some(guid) = p["entity_id"].as_str() {
                placed.insert((i, guid.to_ascii_lowercase()), Rc::new(instance));
                b.model.placements.insert((i, guid.to_ascii_lowercase()), format!("{id}/{j}:{label}"));
            }
        }
    }
    b.retime()?;
    // The rigs' origins, now that every instance is placed (WP-F8 §3.2: a door's origin, one per aperture).
    for rig in &mut b.model.rigs {
        rig.origin_mm = b.model.origins.get(&rig.id).copied().unwrap_or_default();
    }
    debug_assert_eq!(b.model.aperture_unit.len(), b.pack.apertures.len());
    debug_assert_eq!(b.model.object_instance.len(), b.pack.objects.len());
    Ok((b.pack, placed, b.model))
}
/// One section for the source: its contact frame, as a `vehicle` (an entity record) or an `environment` (a `.socpak`),
/// with the source as given as its id.
pub fn export(session: &Session, source: &str) -> Result<uc_pack::Section> {
    Ok(export_model(session, source)?.section)
}
/// A source's contact section with what the `interior` writer reads of it (WP-F8 §3.2).
pub(crate) struct Exported {
    pub section: uc_pack::Section,
    pub model: Model,
    pub scene: J,
    pub environment: bool,
    /// A ship's landing system as read once (WP-F7 §2): its support points were written from these springs.
    pub landing: Option<crate::landing_data::Parsed>,
}
/// [`export`], keeping the model and the parsed scene.
pub(crate) fn export_model(session: &Session, source: &str) -> Result<Exported> {
    let id = source.to_string();
    // The writer's own package: no materials, no lights. PIPE-1 (one package per source: read the prep package the
    // editor's export wrote, `DecomposedOptions::prep`) is held back: it leaves six of the seven scenario sources'
    // packs byte-identical and changes the rest stop's (`rs_ext_hur-l1`: same length, another digest), and the
    // difference is not explained yet. Until it is, a pack keeps the bytes this option set gives it.
    let mut options = DecomposedOptions::default();
    options.geometry.materials = Materials::None;
    options.geometry.lights = false;
    let environment = source.to_ascii_lowercase().ends_with(".socpak");
    let qualified;
    let source = if environment || source.contains('.') {
        source
    } else {
        qualified = format!("EntityClassDefinition.{source}");
        &qualified
    };
    let bytes = if environment {
        session
            .export_environment_decomposed_mem_cached(source, &options, None)?
            .value
    } else {
        session.export_entity_decomposed_mem(
            source
                .split_once('.')
                .context("expected entity record name")?
                .1,
            &options,
            None,
        )?
    };
    let mut files = BTreeMap::new();
    let mut scene = None;
    for entry in tar::Archive::new(bytes.as_slice()).entries()? {
        let entry = entry?;
        let path = entry.path()?.to_string_lossy().replace('\\', "/");
        let start = usize::try_from(entry.raw_file_position())?;
        let len = usize::try_from(entry.size())?;
        let data = bytes
            .get(start..start.checked_add(len).context("tar size overflow")?)
            .context("truncated package")?;
        if path.ends_with("/scene.json") {
            ensure!(scene.is_none(), "multiple manifests");
            scene = Some((path.clone(), data));
        }
        ensure!(files.insert(path, data).is_none(), "duplicate package path");
    }
    let (path, scene) = scene.context("no scene.json")?;
    let prefix = path.strip_suffix("scene.json").unwrap();
    let scene: J = serde_json::from_slice(scene)?;
    // WP-F7 §2: the landing system read once (`crate::landing_data`); the support points and the `landing` section are
    // both written from these sanitised springs (review r1 of PR #111, finding 3).
    let landing = if environment {
        None
    } else {
        let hull = source.trim_start_matches("EntityClassDefinition.");
        Some(crate::landing_data::parse(metadata::gear_record(session, source)?.as_ref(), hull)?)
    };
    let (mut pack, placed, model) = assemble(
        &scene,
        |p| {
            let key = p
                .split(['/', '\\'])
                .filter(|s| !s.is_empty())
                .collect::<Vec<_>>()
                .join("/");
            files
                .get(&key)
                .or_else(|| files.get(&format!("{prefix}{key}")))
                .copied()
                .with_context(|| format!("missing package file {p}"))
        },
        landing.as_ref(),
        !environment,
    )?;
    if environment {
        metadata::pads(session, source, &mut pack, &placed)?;
    }
    let section = uc_pack::Section::new(id, if environment { uc_pack::Body::Environment(pack) } else { uc_pack::Body::Vehicle(pack) });
    Ok(Exported { section, model, scene, environment, landing })
}

/// The pack the writer publishes for a source: its contact section, then, for a ship, its `flight` section (WP-F2,
/// `crate::flight_data`), its `quantum` section (WP-F6 §3, `crate::quantum_data`) and its `landing` section (WP-F7 §2,
/// `crate::landing_data`, joined to the vehicle section's support points by ordinal), and its `interior` section
/// (WP-F8 §3.2, `crate::interior_data`), all under the same id; for an environment, its `environment` and `interior`
/// sections.
pub fn export_pack(session: &Session, source: &str) -> Result<uc_pack::Bundle> {
    Ok(export_pack_with_notices(session, source)?.0)
}

/// Export a simulation pack and return the omitted-seat notices separately from the bundle.
pub fn export_pack_with_notices(session: &Session, source: &str) -> Result<(uc_pack::Bundle, Vec<String>)> {
    let mut exported = export_model(session, source)?;
    let (interior, omitted_seats) = crate::interior_data::interior(session, source, &mut exported)?;
    let contact = exported.section;
    let mut sections = Vec::new();
    if matches!(contact.body, uc_pack::Body::Vehicle(_)) {
        let hull = source.trim_start_matches("EntityClassDefinition.");
        let flight = crate::flight_data::flight(session, hull)?;
        let quantum = crate::quantum_data::quantum(session, hull)?;
        // The landing system `export_model` read once and wrote the support points from (review r1 of PR #111, finding 3).
        let landing = exported.landing.clone().context("a vehicle's export carries its landing system")?.landing;
        if let uc_pack::Body::Vehicle(p) = &contact.body {
            crate::landing_data::check_join(hull, p, &landing)?;
        }
        sections.push(contact.clone());
        sections.push(uc_pack::Section::new(contact.id.clone(), uc_pack::Body::Flight(flight)));
        sections.push(uc_pack::Section::new(contact.id.clone(), uc_pack::Body::Quantum(quantum)));
        sections.push(uc_pack::Section::new(contact.id.clone(), uc_pack::Body::Landing(landing)));
    } else {
        sections.push(contact.clone());
    }
    sections.push(uc_pack::Section::new(contact.id, uc_pack::Body::Interior(interior)));
    Ok((uc_pack::Bundle { sections }, omitted_seats))
}

/// WP-F7 §17 PR 1's archive test: a ship's support points with the helper frame each was derived in (bone, then the
/// frame as a column-major 4 × 4 of pack metres per CryEngine-local metre), in support order.
pub fn support_frames(session: &Session, source: &str) -> Result<Vec<(String, uc_pack::Support, [f64; 16])>> {
    let exported = export_model(session, source)?;
    let uc_pack::Body::Vehicle(p) = &exported.section.body else { bail!("{source} is not a vehicle") };
    ensure!(p.supports.len() == exported.model.gear_frames.len(), "{source}: one frame per support");
    Ok(p.supports
        .iter()
        .zip(&exported.model.gear_frames)
        .map(|(s, (bone, m))| (bone.clone(), s.clone(), m.to_cols_array()))
        .collect())
}

/// Resolve existing ancestors (including symlinks) before creating any output directories.
pub fn destination(path: &std::path::Path, cache: &std::path::Path) -> Result<std::path::PathBuf> {
    use std::path::{Component, Path, PathBuf};
    fn resolved(path: &Path) -> Result<PathBuf> {
        let absolute = std::path::absolute(path)?;
        ensure!(
            !absolute.components().any(|c| c == Component::ParentDir),
            "parent traversal in pack destination"
        );
        if absolute.try_exists()? {
            return Ok(absolute.canonicalize()?);
        }
        if std::fs::symlink_metadata(&absolute).is_ok() {
            bail!("unresolved link in output path");
        }
        let parent = absolute.parent().context("missing output root")?;
        Ok(resolved(parent)?.join(absolute.file_name().context("missing output name")?))
    }
    let path = resolved(path)?;
    ensure!(
        [resolved(Path::new("out"))?, resolved(cache)?]
            .iter()
            .any(|root| path != *root && path.starts_with(root)),
        "pack destination must be under ./out/ or the cache"
    );
    Ok(path)
}
/// Atomically install the entire encoded pack (a v2 bundle) under a game-derived output root.
pub fn publish(
    path: &std::path::Path,
    cache: &std::path::Path,
    pack: &uc_pack::Bundle,
) -> Result<(uc_pack::Digest, usize)> {
    use std::io::Write;
    let path = destination(path, cache)?;
    let bytes = pack.encode()?;
    let digest = uc_pack::Digest::from_bytes(bytes[bytes.len() - 32..].try_into()?);
    let parent = path.parent().context("missing destination directory")?;
    std::fs::create_dir_all(parent)?;
    let mut file = tempfile::NamedTempFile::new_in(parent)?;
    file.write_all(&bytes)?;
    file.persist(path)?;
    Ok((digest, bytes.len()))
}
