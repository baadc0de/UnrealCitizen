//! The runtime's doors, re-derived from the decomposed package (WP-F8 §3.2, the `interior` section's aperture rows).
//!
//! The Unreal runtime (`plugins/SCBridge`, Read) builds a clip catalog from the package's clips (`SCAnimImporter.cpp`:
//! a clip's `LastFrame` is `⌈frame_count⌉` at its whole `fps`; a fragment's speed defaults to 1), binds a clip to every
//! rig whose mesh has a node the clip keys (`DeriveBinding`; a rig is an instance whose mesh some clip binds,
//! `SCImportJob.cpp`), and makes a door interaction for a fragment and a rig by `ASCVehicle::CollectDoors`
//! (`SCExploration.cpp`): the data predicate (a valid door record's transition tag alone, or its open tag on a rig that
//! [closes](Catalog::closes)) across every rig the clip binds, else the Mannequin `Open` tag on a rig that closes by
//! `Close`, then the joint stage (a driven joint present on a bound rig). A door call plays the options
//! `ASCVehicle::PlayFragmentAt` gathers (`SCVehicle.cpp:408`): fragment and tag, positive weight, binding the rig, the
//! rig's own clips first, else the vehicle's and never another item's ([`Clip::is_for`]), aliases left out, each clip
//! at `F.Speed × SpeedScale` in binary32.
//!
//! This module re-implements those rules over plain data (no archive), and from them gives each door unit its role, its
//! completion and playback ticks (WP-F8 §3.2's single door rule: `⌈60 × LastFrame ÷ (fps × |rate|)⌉`, exact from the
//! binary32 composed rate), its playable ends, authored lock and start, its close mode, and, per qualifying rig, the
//! clips that bake that rig's two endpoints by the signed playback (the open endpoint where the open playback ends, the
//! closed one where the close playback ends, or where the open playback starts for a reversible call). Every refusal of
//! §3.2 that one aperture row cannot represent is an error naming the unit, the rigs and the values, in rig-id order.
use super::*;
use std::collections::BTreeSet;

/// Prep's bound on one scope component (WP-F8 §3.2, Declared: at most 3^⌈16/3⌉ = 729 maximal sets).
pub(crate) const COMPONENT_OPTIONS: usize = 16;

fn ci(a: &str, b: &str) -> bool {
    a.eq_ignore_ascii_case(b)
}
pub(super) fn strings(v: &J) -> Vec<String> {
    arr(v).iter().filter_map(|s| s.as_str().map(str::to_owned)).collect()
}

/// One channel variant of a sidecar bucket (`bones[*]`, one per source skeleton).
#[derive(Clone, Debug)]
pub(crate) struct Channel {
    pub source_path: String,
    /// The channel's own node name (`source_node_name`), scored against the receiving node's.
    pub name: String,
    pub rotation: Option<([f64; 4], [f64; 4])>,
    pub position: Option<([f64; 3], [f64; 3])>,
    /// The channel's own animation: `⌈frame_count⌉` frames at `fps` (its listed source, else the clip's).
    pub own_last: u32,
    pub own_fps: u32,
    /// Its source animation's `start_rotation` (sidecar `[w, x, y, z]`): a rotation is relative to it when it is not the
    /// identity (`SCAnimImporter.cpp:313`).
    pub anchor: Option<[f64; 4]>,
    /// It has a rotation or a position channel (`HR || HP`): selected without either, the node takes no track
    /// (`SCAnimImporter.cpp:217`; review round 4, Astra finding 5 and Kimi finding 3).
    pub keyed: bool,
    /// It passes the importer's checks (`DeriveBinding`: values and key times, a listed source with a valid timing, keys
    /// within its animation and the animation within its clip): selected and failing, the whole binding is discarded.
    pub valid: bool,
}
/// One fragment entry of a clip.
#[derive(Clone, Debug)]
pub(crate) struct Frag {
    pub fragment: String,
    /// The option identity: its `guid`, else the fragment's JSON.
    pub key: String,
    pub weight: f64,
    pub tags: Vec<String>,
    pub frag_tags: Vec<String>,
    pub scopes: Vec<String>,
    /// The characters it plays on (`FSCClipFragment::Contexts`): empty for every rig, else [`Rig::context`]s.
    pub contexts: Vec<String>,
    /// The speed of this clip in the fragment (`animations[name == clip].speed`, default 1), binary32 as the runtime holds it.
    pub speed: f32,
    pub animations: Vec<String>,
    pub joints: Vec<String>,
    /// The game sets the time of its layer itself ([`manual`]).
    pub manual: bool,
}
/// Whether the game sets the time of a fragment's layer itself (its `LayerManualUpdate` procedural), forth and back.
fn manual(f: &J) -> bool {
    arr(&f["procedurals"]).iter().any(|p| p["type"].as_str().is_some_and(|t| ci(t, "LayerManualUpdate")))
}
impl Frag {
    pub fn has_tag(&self, tag: &str) -> bool {
        !tag.is_empty() && self.frag_tags.iter().chain(&self.tags).any(|t| ci(t, tag))
    }
    /// Whether the option plays on the rig (`FSCClipFragment::PlaysOn`).
    fn plays_on(&self, rig: &Rig) -> bool {
        self.contexts.is_empty() || self.contexts.iter().any(|c| ci(c, &rig.context))
    }
}
/// A clip of the catalog (`FSCImportedClip`).
#[derive(Clone, Debug)]
pub(crate) struct Clip {
    /// Its index among the scene's `root_entity.animations`.
    pub entry: usize,
    pub name: String,
    pub owner: String,
    /// The items that it is for (`FSCImportedClip::Items`, [`items`](super::motion::items)); none: the vehicle's, for every part.
    items: Vec<String>,
    receiver_ports: Vec<String>,
    pub fps: u32,
    pub last_frame: u32,
    pub frags: Vec<Frag>,
    /// By sidecar bucket: the receiving node's hash (`motion::bucket`, review round 3, Kimi finding 2).
    pub channels: BTreeMap<String, Vec<Channel>>,
    /// `FSCImportedClip::bCyclic`: its positions are deltas about the receiver's bind (`motion::cyclic`).
    pub cyclic: bool,
}
/// A door record (`SCItemDoorParams` via the instance's `door`).
#[derive(Clone, Debug, Default)]
pub(crate) struct DoorRecord {
    pub speed: Option<f32>,
    pub transition_tag: Option<String>,
    pub open_tag: Option<String>,
    pub close_tag: Option<String>,
    pub is_opened: Option<bool>,
    pub is_locked: Option<bool>,
}
impl DoorRecord {
    pub fn read(door: &J) -> Option<Self> {
        if !door.is_object() {
            return None;
        }
        let tag = |k: &str| door[k].as_str().filter(|s| !s.is_empty()).map(str::to_owned);
        Some(DoorRecord {
            speed: door["animation_speed"].as_f64().filter(|s| s.is_finite()).map(|s| s as f32),
            transition_tag: tag("transition_tag"),
            open_tag: tag("open_tag"),
            close_tag: tag("close_tag"),
            is_opened: door["is_opened"].as_bool(),
            is_locked: door["is_locked"].as_bool(),
        })
    }
    /// The rig's effective speed (`SCExploration.cpp:185`): a known, positive `DoorAnimationSpeed`, else 1.
    pub fn effective_speed(&self) -> f32 {
        self.speed.filter(|s| *s > 0.).unwrap_or(1.)
    }
}
/// A rig: an instance whose mesh some clip binds (`USCRigComponent`).
#[derive(Clone, Debug)]
pub(crate) struct Rig {
    /// The instance's pack id (`child/3:…`, `interior/2:…/17:…`, the root's name): rig-id order is this string's.
    pub id: String,
    /// `OwnerEntity`: the child's entity name, a placement's geometry path, the root's name.
    pub owner: String,
    pub loadout_port: Option<String>,
    pub mesh: String,
    /// The character it is for the ship's controller: its `scope_context` (a landing gear leg), else `Self`.
    pub context: String,
    /// Every node name (sockets) and the animated ones (an identically named ancestor's alias is not animated).
    pub nodes: Vec<String>,
    pub animate: Vec<bool>,
    pub door: Option<DoorRecord>,
    /// The instance's origin, mm, pack basis.
    pub origin_mm: [i32; 3],
    /// Per node, its bind rotation and translation (the mesh's local transform, pack axes): an anchored rotation and a
    /// cyclic position resolve against it.
    pub bind: Vec<(glam::DQuat, glam::DVec3)>,
}
/// Whether two owners are one: entity names, or geometry paths with or without `Data/` (`FSCImportedClip::SameOwner`).
pub(super) fn same_owner(a: &str, b: &str) -> bool {
    let byte = |c: u8| if c == b'\\' { b'/' } else { c.to_ascii_lowercase() };
    let same = |a: &str, b: &str| a.len() == b.len() && a.bytes().zip(b.bytes()).all(|(a, b)| byte(a) == byte(b));
    fn path(p: &str) -> &str {
        p.get(..5).filter(|start| start.eq_ignore_ascii_case("Data/") || start.eq_ignore_ascii_case("Data\\")).map_or(p, |_| &p[5..])
    }
    same(path(a), path(b))
}

/// The same port key the runtime's clip importer and scene instance use.
pub(super) fn port_key(path: &J) -> Option<String> {
    let segments = path.as_array()?;
    if segments.is_empty() { return None; }
    let segments: Vec<_> = segments.iter().map(|v| v.as_str().filter(|s| !s.is_empty() && !s.contains('/'))).collect::<Option<_>>()?;
    Some(segments.join("/").to_ascii_lowercase())
}

impl Clip {
    /// Whether the clip is one for the rig, bones aside: a mount's at its ports, an item's on that item, the vehicle's on
    /// every part (`FSCImportedClip::IsFor`).
    fn is_for(&self, rig: &Rig) -> bool {
        if !self.receiver_ports.is_empty() {
            return rig.loadout_port.as_ref().is_some_and(|port| self.receiver_ports.contains(port));
        }
        self.items.is_empty() || self.items.iter().any(|item| same_owner(item, &rig.owner))
    }
}
/// The importer's `Validate` of one channel's keys (`SCAnimImporter.cpp:217`): as many key times as values when any,
/// each value `size` finite numbers (a quaternion's squared norm at least `SMALL_NUMBER`), the times finite,
/// non-decreasing and not negative.
fn importable(values: &[J], times: &[J], size: usize) -> bool {
    if !times.is_empty() && times.len() != values.len() {
        return false;
    }
    let mut previous = -1f64;
    for (k, v) in values.iter().enumerate() {
        let Some(a) = v.as_array().filter(|a| a.len() == size) else { return false };
        let Some(n) = a.iter().map(J::as_f64).collect::<Option<Vec<f64>>>() else { return false };
        if n.iter().any(|x| !x.is_finite()) || (size == 4 && n.iter().map(|x| x * x).sum::<f64>() < 1e-8) {
            return false;
        }
        let t = if times.is_empty() { k as f64 } else { times[k].as_f64().unwrap_or(f64::NAN) };
        if !t.is_finite() || t < previous || t < 0. {
            return false;
        }
        previous = t;
    }
    true
}
/// A track of a binding: the node, its channels and its own end.
#[derive(Clone, Debug)]
pub(crate) struct Track {
    pub bone: String,
    pub channel: Channel,
}

pub(crate) struct Catalog {
    pub clips: Vec<Clip>,
}
impl Catalog {
    /// The clips the runtime reads (`FSCAnimImporter::Read`): a sidecar with a whole `fps` in [1, 1000] and a
    /// `frame_count` in [0, 100000]; any other is skipped, as the importer warns and skips it.
    pub fn read<'a>(clips: &[J], root: &str, files: &impl Fn(&str) -> Result<&'a [u8]>) -> Result<Self> {
        let mut out = vec![];
        for (entry, c) in clips.iter().enumerate() {
            let Some(path) = c["sidecar"].as_str() else { continue };
            let Ok(bytes) = files(path) else { continue };
            let side: J = serde_json::from_slice(bytes).with_context(|| format!("clip sidecar {path}"))?;
            if let Some(mut clip) = Self::clip(c, &side, root) {
                clip.entry = entry;
                out.push(clip);
            }
        }
        Ok(Catalog { clips: out })
    }
    fn timing(o: &J) -> Option<(u32, u32)> {
        let fps = o["fps"].as_f64()?;
        let frames = o["frame_count"].as_f64()?;
        (fps.is_finite() && fps >= 1. && fps.fract() == 0. && fps <= 1000. && frames.is_finite() && (0. ..=100_000.).contains(&frames))
            .then(|| (fps as u32, frames.ceil() as u32))
    }
    /// One clip from its scene entry and its sidecar (fragments from the sidecar, as the importer reads them).
    pub fn clip(entry: &J, side: &J, root: &str) -> Option<Clip> {
        let (fps, last_frame) = Self::timing(side)?;
        let name = entry["name"].as_str().or(entry["id"].as_str()).or(side["name"].as_str())?.to_owned();
        // `Clip.Owner`: the sidecar's `owner_entity`, else the root entity's name (`SCImportJob.cpp`, `FSCAnimImporter::Read`).
        let owner = side["owner_entity"].as_str().filter(|o| !o.is_empty()).unwrap_or(root).to_owned();
        let items = super::motion::items(side, root);
        let receiver_ports = match side.get("receiver_port_paths") {
            Some(paths) => paths.as_array().filter(|paths| !paths.is_empty())?.iter().map(port_key).collect::<Option<_>>()?,
            None => Vec::new(),
        };
        let frag_source = if side["fragments"].is_array() { &side["fragments"] } else { &entry["fragments"] };
        let frags = arr(frag_source)
            .iter()
            .filter(|f| f.is_object() && !super::motion::never_chosen(f))
            .map(|f| {
                let animations: Vec<String> = arr(&f["animations"]).iter().filter_map(|a| a["name"].as_str().map(str::to_owned)).collect();
                let speed = super::motion::fragment_speed(f, &name);
                let joints = arr(&f["procedurals"])
                    .iter()
                    .filter_map(|p| p["params"]["AttachmentJoint"].as_str())
                    .filter(|j| !j.is_empty())
                    .fold(Vec::<String>::new(), |mut v, j| {
                        if !v.iter().any(|x| x == j) {
                            v.push(j.to_owned());
                        }
                        v
                    });
                Frag {
                    fragment: f["fragment"].as_str().unwrap_or_default().to_owned(),
                    key: f["guid"].as_str().filter(|g| !g.is_empty()).map(str::to_owned).unwrap_or_else(|| f.to_string()),
                    weight: f64::from(super::motion::option_weight(f)),
                    tags: strings(&f["tags"]),
                    frag_tags: strings(&f["frag_tags"]),
                    scopes: strings(&f["scopes"]),
                    contexts: strings(&f["contexts"]),
                    speed,
                    animations,
                    joints,
                    manual: manual(f),
                }
            })
            .collect();
        let sources = side["sources"].as_array();
        // A source list of any other shape fails every binding (`SCAnimImporter.cpp:170`).
        let listed = side.get("sources").is_none_or(J::is_array);
        let mut channels: BTreeMap<String, Vec<Channel>> = BTreeMap::new();
        for (bucket, value) in side["bones"].as_object().into_iter().flatten() {
            for c in value.as_array().map(Vec::as_slice).unwrap_or(std::slice::from_ref(value)).iter().filter(|c| c.is_object()) {
                let rot = arr(&c["rotation"]);
                let pos = arr(&c["position"]);
                let quat = |v: &J| -> Option<[f64; 4]> { serde_json::from_value(v.clone()).ok() };
                let vec3 = |v: &J| -> Option<[f64; 3]> { serde_json::from_value(v.clone()).ok() };
                let (has_rotation, has_position) = (c["has_rotation"] != false && !rot.is_empty(), c["has_position"] != false && !pos.is_empty());
                let rotation = has_rotation.then(|| Some((quat(&rot[0])?, quat(rot.last()?)?))).flatten();
                let position = has_position.then(|| Some((vec3(&pos[0])?, vec3(pos.last()?)?))).flatten();
                // The channel's own animation: a whole, listed index into the source list (no rounding), with a valid timing.
                let source = sources.and_then(|list| {
                    c["source"].as_f64().filter(|i| i.fract() == 0. && *i >= 0.).and_then(|i| list.get(i as usize)).filter(|s| s.is_object())
                });
                let timed = if sources.is_some() { source.and_then(Self::timing) } else { Some((fps, last_frame)) };
                let (own_fps, own_last) = timed.unwrap_or((fps, last_frame));
                let anchor = quat(&source.unwrap_or(side)["start_rotation"]);
                let times = |k: &str| arr(&c[k]);
                let (rt, pt) = (times("rotation_time"), times("position_time"));
                let last = |values: &[J], times: &[J]| {
                    if values.is_empty() { Some(0.) } else if times.is_empty() { Some((values.len() - 1) as f64) } else { times.last().and_then(J::as_f64) }
                };
                let valid = listed
                    && timed.is_some()
                    && importable(rot, rt, 4)
                    && importable(pos, pt, 3)
                    && last(rot, rt).zip(last(pos, pt)).is_some_and(|(r, p)| r.max(p) <= f64::from(own_last))
                    && u64::from(own_last) * u64::from(fps) <= u64::from(last_frame) * u64::from(own_fps);
                channels.entry(bucket.clone()).or_default().push(Channel {
                    source_path: c["source_skeleton_path"].as_str().unwrap_or_default().to_owned(),
                    name: c["source_node_name"].as_str().unwrap_or_default().to_owned(),
                    rotation,
                    position,
                    own_last,
                    own_fps,
                    anchor,
                    keyed: has_rotation || has_position,
                    valid,
                });
            }
        }
        Some(Clip { entry: 0, name, owner, items, receiver_ports, fps, last_frame, frags, channels, cyclic: super::motion::cyclic(side) })
    }
    /// The variant of a clip's bucket a receiving node binds: the one `ProvenanceScore` ranks first (the exact node name,
    /// then the rig's mesh path; ties to the smaller `path/name`).
    fn selected<'c>(clip: &'c Clip, rig: &Rig, node: &str) -> Option<&'c Channel> {
        let variants = clip.channels.get(&super::motion::bucket(node))?;
        if let [only] = variants.as_slice() {
            return Some(only);
        }
        super::motion::best_variant(
            variants,
            |ch| super::motion::provenance_score(node, &rig.mesh, &ch.name, &ch.source_path),
            |ch| format!("{}/{}", ch.source_path, ch.name),
        )
    }
    /// The binding of a clip to a rig (`DeriveBinding`, `SCAnimImporter.cpp:176`): per animated node, the sidecar bucket of
    /// its hash and in it the [`Catalog::selected`] variant. A selected variant with neither channel gives the node no
    /// track; one that fails the importer's checks discards the whole binding, so the clip binds nothing (review round 4,
    /// Astra finding 5 and Kimi finding 3).
    pub fn binding(&self, clip: usize, rig: &Rig) -> Vec<Track> {
        let c = &self.clips[clip];
        let mut out = vec![];
        if !c.is_for(rig) { return out; }
        for (i, node) in rig.nodes.iter().enumerate() {
            let Some(best) = Self::selected(c, rig, node).filter(|ch| rig.animate[i] && ch.keyed) else { continue };
            if !best.valid {
                return vec![];
            }
            out.push(Track { bone: node.clone(), channel: best.clone() });
        }
        out
    }
    /// Whether [`Catalog::binding`] is not empty, without building it (a bucket whose variants agree on being keyed and
    /// valid needs no ranking).
    pub fn binds(&self, clip: usize, rig: &Rig) -> bool {
        let c = &self.clips[clip];
        if !c.is_for(rig) { return false; }
        let mut any = false;
        for (i, node) in rig.nodes.iter().enumerate().filter(|(i, _)| rig.animate[*i]) {
            let Some(variants) = c.channels.get(&super::motion::bucket(node)) else { continue };
            let agreed = variants.iter().all(|v| (v.keyed, v.valid) == (variants[0].keyed, variants[0].valid));
            let best = if agreed { &variants[0] } else { Self::selected(c, rig, &rig.nodes[i]).expect("a bucket has a variant") };
            if !best.keyed {
                continue;
            }
            if !best.valid {
                return false;
            }
            any = true;
        }
        any
    }
    fn alias(&self, clip: &Clip, f: &Frag) -> bool {
        !f.animations.iter().any(|a| ci(a, &clip.name)) && f.animations.iter().any(|a| self.clips.iter().any(|o| ci(&o.name, a)))
    }
    /// Whether the rig's door closes: a clip that is for the rig has the fragment's close tag (another item's says nothing
    /// about it), or it [closes by its open clip](Self::closes_in_reverse).
    fn closes(&self, fragment: &str, open: &str, close: &str, rig: &Rig) -> bool {
        self.clips.iter().any(|c| c.is_for(rig) && c.frags.iter().any(|f| ci(&f.fragment, fragment) && f.has_tag(close)))
            || self.closes_in_reverse(fragment, open, close, rig)
    }
    /// A door that opens and has no close of its own (nor one of the vehicle's that is for it), whose layer's time the game
    /// sets itself, closes by its open clip backwards, as by a transition.
    fn closes_in_reverse(&self, fragment: &str, open: &str, close: &str, rig: &Rig) -> bool {
        self.options(fragment, close, rig, 1.).is_empty()
            && self
                .options(fragment, open, rig, 1.)
                .iter()
                .flat_map(|o| o.clips.keys())
                .any(|&c| self.clips[c].frags.iter().any(|f| ci(&f.fragment, fragment) && f.has_tag(open) && f.manual))
    }
    /// `PlayFragmentAt`'s options for a fragment and tag on a rig, each clip at `F.Speed × scale` in binary32.
    pub fn options(&self, fragment: &str, tag: &str, rig: &Rig, scale: f32) -> Vec<Opt> {
        let matches = |f: &Frag| ci(&f.fragment, fragment) && f.weight > 0. && (tag.is_empty() || f.has_tag(tag)) && f.plays_on(rig);
        let own = |c: &Clip| !rig.owner.is_empty() && same_owner(&c.owner, &rig.owner);
        let candidates = |c: usize| self.binds(c, rig) && self.clips[c].frags.iter().any(|f| matches(f) && !self.alias(&self.clips[c], f));
        let only_own = (0..self.clips.len()).any(|c| candidates(c) && own(&self.clips[c]));
        let mut options: Vec<Opt> = vec![];
        for (index, c) in self.clips.iter().enumerate() {
            if !self.binds(index, rig) || (only_own && !own(c)) {
                continue;
            }
            for f in &c.frags {
                if !matches(f) || self.alias(c, f) {
                    continue;
                }
                let o = match options.iter_mut().position(|o| o.key == f.key) {
                    Some(i) => &mut options[i],
                    None => {
                        options.push(Opt { key: f.key.clone(), weight: f.weight, scopes: f.scopes.clone(), clips: BTreeMap::new() });
                        options.last_mut().unwrap()
                    }
                };
                o.clips.insert(index, f.speed * scale);
            }
        }
        options.sort_by(|a, b| a.key.cmp(&b.key));
        options
    }
}

/// An option of a door call: its clips by catalog index with their composed rates.
#[derive(Clone, Debug, PartialEq)]
pub(crate) struct Opt {
    pub key: String,
    pub weight: f64,
    pub scopes: Vec<String>,
    pub clips: BTreeMap<usize, f32>,
}
pub(super) fn conflicts(a: &[String], b: &[String]) -> bool {
    a.is_empty() || b.is_empty() || a.iter().any(|s| b.iter().any(|t| ci(s, t)))
}

/// A recorded door with one clip per action replaces the preceding action on the same scopes.
fn replaces_door_scope(rig: &Rig, open: Option<&Call>, close: Option<&Call>) -> bool {
    let (Some(open), Some(close)) = (open, close) else { return false };
    let ([open], [close]) = (open.options.as_slice(), close.options.as_slice()) else { return false };
    let contains = |a: &[String], b: &[String]| b.iter().all(|scope| a.iter().any(|s| ci(s, scope)));
    rig.door.is_some()
        && open.clips.len() == 1 && close.clips.len() == 1
        && !open.scopes.is_empty() && contains(&open.scopes, &close.scopes) && contains(&close.scopes, &open.scopes)
}

/// `⌈60 × last ÷ (fps × |rate|)⌉`, exact from the binary32 rate (WP-F8 §3.2, row F8-1's door rule): 0 for a zero-length
/// clip at any rate; `None` for a rate of zero or one that is not finite (refused by name before, [`check_rates`]) and
/// for a duration beyond `u64` (a rate so slow the bound refuses it anyway).
pub(crate) fn door_ticks(last: u32, fps: u32, rate: f32) -> Option<u64> {
    if rate == 0. || !rate.is_finite() || fps == 0 {
        return None;
    }
    // `0 < num < 2³⁸` (`last` a u32), `0 < den < 2⁵⁶` (`fps` a u32, `m < 2²⁴`).
    let num = 60 * u128::from(last);
    if num == 0 {
        return Some(0);
    }
    let bits = rate.abs().to_bits();
    let (exp, frac) = ((bits >> 23) & 0xff, bits & 0x7f_ffff);
    // |rate| = m × 2^e exactly.
    let (m, e): (u128, i32) = if exp == 0 { (u128::from(frac), -149) } else { (u128::from(frac | 0x80_0000), exp as i32 - 150) };
    let den = u128::from(fps) * m;
    // A shift fits u128 exactly when it is at most the operand's leading zeros (review round 1, Terra finding 5:
    // `checked_shl` checks the shift amount, not the bits shifted out).
    if e >= 0 {
        // `den × 2^e ≥ 2¹²⁸ > num`: the ceiling of a positive fraction below 1.
        if e as u32 > den.leading_zeros() {
            return Some(1);
        }
        u64::try_from(num.div_ceil(den << e)).ok()
    } else {
        // `num × 2^shift ≥ 2¹²⁸`: the quotient exceeds `2¹²⁸ ÷ 2⁵⁶`, beyond u64.
        let shift = (-e) as u32;
        if shift > num.leading_zeros() {
            return None;
        }
        u64::try_from((num << shift).div_ceil(den)).ok()
    }
}

/// What prep reads of one door call on one rig.
#[derive(Clone, Debug)]
pub(crate) struct Call {
    pub options: Vec<Opt>,
    /// The agreeing combined endpoint's clips in layering order (option then catalog index) with the end each reaches
    /// (`true`: `LastFrame`).
    pub ends: Vec<(usize, bool)>,
    pub completion: u64,
    pub playback: u64,
    /// The largest scope component (options).
    pub largest_component: usize,
    pub outcomes_per_component: Vec<usize>,
}
/// A unit's door, as the row and the bake need it.
#[derive(Clone, Debug)]
pub(crate) struct Door {
    pub qualifying: Vec<usize>,
    pub open_ticks: u32,
    pub close_ticks: u32,
    pub open_play_ticks: u32,
    pub close_play_ticks: u32,
    pub playable: u8,
    pub locked: bool,
    pub starts_open: bool,
    pub close_mode: CloseMode,
    /// Per qualifying rig (by rig id, which is its instance's id): the clips that bake its endpoints. Each rig plays its
    /// own door calls (`PlayDoor` on the interaction's rig), so each is baked from its own agreeing outcome and binding
    /// (review round 1, Terra finding 1).
    pub bakes: BTreeMap<String, Bake>,
    pub has_record: bool,
    pub report: Vec<String>,
}
/// One rig's endpoint bake: each clip with the end its signed playback reaches (`true`: `LastFrame`), in layering order.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub(crate) struct Bake {
    /// Where the open playback ends.
    pub open: Vec<(usize, bool)>,
    /// Where the forward close playback ends, or where the open playback starts (a reversible call, an inert close, no
    /// close).
    pub closed: Vec<(usize, bool)>,
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum CloseMode {
    /// A single-procedural door, or one that closes by its open clip alone: that clip played backward.
    Reversed,
    /// The close-tag options played forward at their own signed rates.
    Forward,
    /// One clip carries both tags and the two signed calls end at opposite frames: closes like a reversed door.
    ReversibleShared,
    /// One clip carries both tags and both calls end at the same frame: the close is inert (`playable` bit 1 clear).
    InertShared,
    /// No playable close.
    None,
}
impl CloseMode {
    pub fn name(self) -> &'static str {
        match self {
            CloseMode::Reversed => "reversed open clip",
            CloseMode::Forward => "forward close clip",
            CloseMode::ReversibleShared => "reversible shared clip",
            CloseMode::InertShared => "inert shared clip",
            CloseMode::None => "no close",
        }
    }
}
/// A runtime door interaction (`FSCDoorInteraction`): a rig and a fragment.
#[derive(Clone, Debug, PartialEq, Eq)]
pub(crate) struct Interaction {
    pub rig: usize,
    pub fragment: String,
    pub joint: String,
}
impl Interaction {
    pub(crate) fn matches_gateway(&self, cat: &Catalog, rig: &Rig, fragment: &str, open: &str, close: &str) -> bool {
        let tags = tags(cat, rig, fragment);
        ci(&self.fragment, fragment) && ci(&tags.open, open) && ci(&tags.close, close)
    }
}
/// `ASCVehicle::CollectDoors`, over every clip and fragment of the catalog and every rig (both tag branches, the data
/// predicate across every bound rig, then the joint stage).
pub(crate) fn collect_doors(cat: &Catalog, rigs: &[Rig]) -> Vec<Interaction> {
    let mut doors: Vec<Interaction> = vec![];
    for (ci_, clip) in cat.clips.iter().enumerate() {
        for f in &clip.frags {
            let mut data = false;
            for r in rigs {
                if let Some(d) = &r.door
                    && cat.binds(ci_, r)
                {
                    data |= match (&d.transition_tag, &d.open_tag, &d.close_tag) {
                        (Some(transition), _, _) => f.has_tag(transition),
                        (None, Some(open), Some(close)) => f.has_tag(open) && cat.closes(&f.fragment, open, close, r),
                        _ => false,
                    };
                }
            }
            if !data && !f.has_tag("Open") {
                continue;
            }
            for (ri, r) in rigs.iter().enumerate() {
                let tracks = cat.binding(ci_, r);
                if tracks.is_empty() || (!data && !cat.closes(&f.fragment, "Open", "Close", r)) {
                    continue;
                }
                let driven: Vec<String> = if f.joints.is_empty() { tracks.iter().map(|t| t.bone.clone()).collect() } else { f.joints.clone() };
                for joint in driven {
                    if !r.nodes.iter().any(|n| ci(n, &joint)) {
                        continue;
                    }
                    if !doors.iter().any(|d| d.rig == ri && ci(&d.fragment, &f.fragment)) {
                        doors.push(Interaction { rig: ri, fragment: f.fragment.clone(), joint });
                    }
                    break;
                }
            }
        }
    }
    doors
}

/// A door unit: one aperture of the pack whose clips may make it a runtime door.
#[derive(Clone, Debug)]
pub(crate) struct Unit {
    /// The aperture's id, for messages.
    pub id: String,
    pub fragment: String,
    /// The rigs it may play on (its instance's rig, or the rigs a root fragment's clips bind).
    pub rigs: Vec<usize>,
    /// Per rig, the bones that pose the aperture's objects (their nodes and ancestors).
    pub bones: BTreeMap<usize, BTreeSet<String>>,
}

/// The tags a rig's door plays (`CollectDoors`' interaction fields).
struct Tags {
    open: String,
    close: String,
    reverse: bool,
    speed: f32,
}
fn tags(cat: &Catalog, r: &Rig, fragment: &str) -> Tags {
    let record = r.door.as_ref();
    let transition = record.and_then(|d| d.transition_tag.clone());
    let open = transition.clone().or_else(|| record?.open_tag.clone()).unwrap_or_else(|| "Open".into());
    let close = record.and_then(|d| d.close_tag.clone()).unwrap_or_else(|| "Close".into());
    let reverse = transition.is_some() || cat.closes_in_reverse(fragment, &open, &close, r);
    Tags { open, close, reverse, speed: record.map_or(1., DoorRecord::effective_speed) }
}

/// The channels (bone, rotation 0 / position 1) a clip drives on a rig.
fn channels(cat: &Catalog, clip: usize, rig: &Rig) -> Vec<(String, u8, Track)> {
    let mut out = vec![];
    for t in cat.binding(clip, rig) {
        if t.channel.rotation.is_some() {
            out.push((t.bone.clone(), 0, t.clone()));
        }
        if t.channel.position.is_some() {
            out.push((t.bone.clone(), 1, t));
        }
    }
    out
}

/// Maximal non-conflicting sets of the options `members` (indices), by brute force within one component.
fn maximal_sets(options: &[Opt], members: &[usize]) -> Vec<Vec<usize>> {
    let n = members.len();
    let conflict = |a: usize, b: usize| conflicts(&options[members[a]].scopes, &options[members[b]].scopes);
    let mut out = vec![];
    for mask in 1u32..(1 << n) {
        let set: Vec<usize> = (0..n).filter(|i| mask & (1 << i) != 0).collect();
        // An option with an empty scope list conflicts with itself, but is drawn alone: a set is non-conflicting when
        // no two distinct members conflict.
        let independent = set.iter().all(|&a| set.iter().all(|&b| a == b || !conflict(a, b)));
        if !independent {
            continue;
        }
        let maximal = (0..n).filter(|i| mask & (1 << i) == 0).all(|o| set.iter().any(|&s| conflict(s, o)));
        if maximal {
            out.push(set.into_iter().map(|i| members[i]).collect());
        }
    }
    out
}

/// The composed rates of a door call's options: zero (which never finishes) and a rate that is not finite (a binary32
/// product that overflows, or `0 × ∞`; WP-F8 implementation note i17) refused by name.
fn check_rates(cat: &Catalog, rig: &Rig, unit: &Unit, what: &str, options: &[Opt]) -> Result<()> {
    for o in options {
        for (c, r) in &o.clips {
            ensure!(
                *r != 0. && r.is_finite(),
                "{}: {what} on rig {}: clip {} has a composed rate of {r}, {} (WP-F8 §3.2, implementation note i17)",
                unit.id,
                rig.id,
                cat.clips[*c].name,
                if *r == 0. { "which never finishes" } else { "which is not finite" }
            );
        }
    }
    Ok(())
}

/// A channel's pose at one end of a clip on a rig, as the runtime samples it (`SCAnimImporter.cpp:313`, `:321`): the
/// rotation relative to its source's start rotation about the node's bind when that is not the identity, the position a
/// delta about the bind for a cyclic clip, in the pack's axes; for comparing complete outcomes (review round 2, Terra
/// findings 3 and 4: raw keys equal under different anchors are different poses). Rounded to 1e-9 (a quaternion with
/// its sign fixed), so one pose reached by two exact routes compares equal.
fn endpoint(rig: &Rig, clip: &Clip, t: &Track, kind: u8, at_last: bool) -> String {
    let (bind_q, bind_t) = rig.nodes.iter().position(|n| *n == t.bone).and_then(|i| rig.bind.get(i).copied()).unwrap_or_default();
    let fixed = |v: &[f64]| -> Vec<i64> { v.iter().map(|x| (x * 1e9).round() as i64).collect() };
    let value = match kind {
        0 => t.channel.rotation.and_then(|(f, l)| {
            let q = super::motion::sidecar_rotation(if at_last { l } else { f })?;
            let anchor = t.channel.anchor.and_then(super::motion::sidecar_rotation);
            let r = super::motion::resolved_rotation(q, anchor, bind_q);
            let r = if [r.w, r.x, r.y, r.z].into_iter().find(|v| *v != 0.).unwrap_or(1.) < 0. { -r } else { r };
            Some(fixed(&[r.w, r.x, r.y, r.z]))
        }),
        _ => t.channel.position.map(|(f, l)| {
            let p = super::motion::sidecar_position(if at_last { l } else { f });
            fixed(&super::motion::resolved_position(p, super::motion::sidecar_position(f), clip.cyclic, bind_t).to_array())
        }),
    };
    value.map_or_else(String::new, |v| format!("{v:?}"))
}

/// One door call on one rig: its options factored into scope components, each component's maximal sets agreeing on
/// the aperture's channels, and the complete outcomes on their completion and playback; the refusals of §3.2 named.
fn call(cat: &Catalog, rig: &Rig, unit: &Unit, ri: usize, what: &str, options: Vec<Opt>, reversible: bool) -> Result<Call> {
    let bones = unit.bones.get(&ri).cloned().unwrap_or_default();
    let name = |o: &Opt| -> String {
        let clips: Vec<String> = o.clips.iter().map(|(c, r)| format!("{}@{r}", cat.clips[*c].name)).collect();
        format!("[{}]", clips.join(", "))
    };
    check_rates(cat, rig, unit, what, &options)?;
    let ticks = |c: usize, r: f32| -> Result<u64> {
        let clip = &cat.clips[c];
        door_ticks(clip.last_frame, clip.fps, r).with_context(|| format!("{}: {what}: clip {} at rate {r} has no representable duration", unit.id, clip.name))
    };
    // Components of the conflict relation.
    let n = options.len();
    let mut comp: Vec<usize> = (0..n).collect();
    fn root(c: &mut [usize], i: usize) -> usize {
        let mut i = i;
        while c[i] != i {
            c[i] = c[c[i]];
            i = c[i];
        }
        i
    }
    for a in 0..n {
        for b in a + 1..n {
            if conflicts(&options[a].scopes, &options[b].scopes) {
                let (x, y) = (root(&mut comp, a), root(&mut comp, b));
                comp[x] = y;
            }
        }
    }
    let mut components: BTreeMap<usize, Vec<usize>> = BTreeMap::new();
    for i in 0..n {
        let r = root(&mut comp, i);
        components.entry(r).or_default().push(i);
    }
    let components: Vec<Vec<usize>> = components.into_values().collect();
    for c in &components {
        ensure!(
            c.len() <= COMPONENT_OPTIONS,
            "{}: {what} on rig {}: a scope component of {} options exceeds the {COMPONENT_OPTIONS} prep enumerates (WP-F8 §3.2): {}",
            unit.id,
            rig.id,
            c.len(),
            c.iter().map(|&i| name(&options[i])).collect::<Vec<_>>().join(" ")
        );
    }
    // Options of different components always play together: no common channel of the aperture's bones, and one rate per
    // clip.
    let drives = |o: &Opt| -> BTreeSet<(String, u8)> {
        o.clips.keys().flat_map(|&c| channels(cat, c, rig)).filter(|(b, _, _)| bones.contains(b)).map(|(b, k, _)| (b, k)).collect()
    };
    let check_pair = |a: &Opt, b: &Opt| -> Result<()> {
        for (c, ra) in &a.clips {
            if let Some(rb) = b.clips.get(c) {
                ensure!(
                    ra == rb,
                    "{}: {what} on rig {}: clip {} is started by options {} and {} at rates {ra} and {rb}; one clip plays at one rate per outcome (WP-F8 §3.2, finding r38-a2)",
                    unit.id,
                    rig.id,
                    cat.clips[*c].name,
                    name(a),
                    name(b)
                );
            }
        }
        if let Some(ch) = drives(a).intersection(&drives(b)).next() {
            bail!(
                "{}: {what} on rig {}: options {} and {} both drive channel {} {} of the aperture's bones; the pose would depend on the draw order (WP-F8 §3.2)",
                unit.id,
                rig.id,
                name(a),
                name(b),
                ch.0,
                if ch.1 == 0 { "rotation" } else { "position" }
            );
        }
        Ok(())
    };
    for (x, cx) in components.iter().enumerate() {
        for cy in &components[x + 1..] {
            for &a in cx {
                for &b in cy {
                    check_pair(&options[a], &options[b])?;
                }
            }
        }
    }
    // Within each component: its maximal sets, their endpoint (channel values), completion and playback.
    type Sig = BTreeMap<(String, u8), String>;
    let mut completion_lo = 0u64;
    let mut completion_hi = 0u64;
    let mut playback_lo = 0u64;
    let mut playback_hi = 0u64;
    let mut ends: Vec<(usize, bool)> = vec![];
    let mut per_component = vec![];
    // Every component's outcomes with their ticks, for a refusal of the complete outcomes' ticks.
    let mut described: Vec<String> = vec![];
    for c in &components {
        let sets = maximal_sets(&options, c);
        per_component.push(sets.len());
        let mut results: Vec<(Sig, u64, u64, Vec<usize>)> = vec![];
        for set in &sets {
            for (i, &a) in set.iter().enumerate() {
                for &b in &set[i + 1..] {
                    check_pair(&options[a], &options[b])?;
                }
            }
            let mut sig = Sig::new();
            let (mut done, mut played) = (0u64, 0u64);
            for &o in set {
                for (&clip, &rate) in &options[o].clips {
                    let at_last = rate > 0.;
                    let d = ticks(clip, rate)?;
                    played = played.max(d);
                    let mut relevant = false;
                    for (bone, kind, t) in channels(cat, clip, rig) {
                        if !bones.contains(&bone) {
                            continue;
                        }
                        relevant = true;
                        sig.insert((bone, kind), endpoint(rig, &cat.clips[clip], &t, kind, at_last));
                    }
                    if relevant {
                        done = done.max(d);
                    }
                }
            }
            results.push((sig, done, played, set.clone()));
        }
        // Undriven channels differ from driven ones: compare over the union of keys.
        let keys: BTreeSet<(String, u8)> = results.iter().flat_map(|r| r.0.keys().cloned()).collect();
        let full = |s: &Sig| -> Vec<String> { keys.iter().map(|k| s.get(k).cloned().unwrap_or_else(|| "rest".into())).collect() };
        let describe = |r: &(Sig, u64, u64, Vec<usize>)| -> String {
            format!("{} (completion {}, playback {})", r.3.iter().map(|&o| name(&options[o])).collect::<Vec<_>>().join("+"), r.1, r.2)
        };
        let first = &results[0];
        for r in &results[1..] {
            ensure!(
                full(&r.0) == full(&first.0),
                "{}: {what} on rig {}: complete outcomes reach different endpoints: {} and {} (WP-F8 §3.2, findings r32-3, r33-4)",
                unit.id,
                rig.id,
                describe(first),
                describe(r)
            );
        }
        let (lo_d, hi_d) = (results.iter().map(|r| r.1).min().unwrap(), results.iter().map(|r| r.1).max().unwrap());
        let (lo_p, hi_p) = (results.iter().map(|r| r.2).min().unwrap(), results.iter().map(|r| r.2).max().unwrap());
        // A complete outcome is one maximal set per component: its ticks are the largest of its components'. The
        // outcomes agree exactly when the largest of the components' longest equals the largest of their shortest,
        // compared once every component is in (review round 1, Terra finding 3: not component by component, which made
        // the verdict depend on the components' order).
        completion_lo = completion_lo.max(lo_d);
        completion_hi = completion_hi.max(hi_d);
        playback_lo = playback_lo.max(lo_p);
        playback_hi = playback_hi.max(hi_p);
        described.push(results.iter().map(describe).collect::<Vec<_>>().join("; "));
        if reversible {
            let played: Vec<BTreeMap<usize, u32>> = results
                .iter()
                .map(|r| r.3.iter().flat_map(|&o| options[o].clips.iter().map(|(c, x)| (*c, x.to_bits()))).collect())
                .collect();
            ensure!(
                played.iter().all(|p| p == &played[0]),
                "{}: {what} on rig {}: a reversible call's complete outcomes are not one effective playback: {} (WP-F8 §3.2, finding r39-a2)",
                unit.id,
                rig.id,
                results.iter().map(describe).collect::<Vec<_>>().join("; ")
            );
        }
        for &o in &first.3 {
            for (&clip, &rate) in &options[o].clips {
                ends.push((clip, rate > 0.));
            }
        }
    }
    ensure!(
        completion_lo == completion_hi && playback_lo == playback_hi,
        "{}: {what} on rig {}: complete outcomes disagree on their ticks: completion {completion_lo} to {completion_hi}, playback {playback_lo} to {playback_hi}, over the components {} (WP-F8 §3.2, findings r32-3, r33-4)",
        unit.id,
        rig.id,
        described.iter().map(|d| format!("{{{d}}}")).collect::<Vec<_>>().join(" ")
    );
    Ok(Call {
        largest_component: components.iter().map(Vec::len).max().unwrap_or(0),
        outcomes_per_component: per_component,
        options,
        ends,
        completion: completion_hi,
        playback: playback_hi,
    })
}

/// The unequal-track refusal for a reversible call (finding r38-a1, r41-a2): every track of its clips on the rig ends
/// at the clip's last frame.
fn equal_tracks(cat: &Catalog, rig: &Rig, unit: &Unit, call: &Call) -> Result<()> {
    for o in &call.options {
        for &c in o.clips.keys() {
            let clip = &cat.clips[c];
            for t in cat.binding(c, rig) {
                ensure!(
                    u64::from(t.channel.own_last) * u64::from(clip.fps) >= u64::from(clip.last_frame) * u64::from(t.channel.own_fps),
                    "{}: rig {}: the reversible clip {}'s track {} ends at frame {} of {} fps, before the clip's last frame {} of {} fps; a reversed call would resume elsewhere (WP-F8 §3.2, findings r38-a1, r41-a2)",
                    unit.id,
                    rig.id,
                    clip.name,
                    t.bone,
                    t.channel.own_last,
                    t.channel.own_fps,
                    clip.last_frame,
                    clip.fps
                );
            }
        }
    }
    Ok(())
}

fn tick32(unit: &str, what: &str, v: u64) -> Result<u32> {
    ensure!(
        v <= u64::from(uc_pack::interior::bounds::DOOR_TICKS),
        "{unit}: {what} {v} ticks exceed the {} a door row admits (WP-F8 §3.4, finding r35-a8)",
        uc_pack::interior::bounds::DOOR_TICKS
    );
    Ok(v as u32)
}

/// One unit's door, or `None` when no rig of it qualifies (the aperture is `other`).
pub(crate) fn analyse(cat: &Catalog, rigs: &[Rig], interactions: &[Interaction], unit: &Unit) -> Result<Option<Door>> {
    let mut qualifying: Vec<usize> =
        unit.rigs.iter().copied().filter(|r| interactions.iter().any(|d| d.rig == *r && ci(&d.fragment, &unit.fragment))).collect();
    qualifying.sort_by(|a, b| rigs[*a].id.cmp(&rigs[*b].id));
    qualifying.dedup();
    if qualifying.is_empty() {
        return Ok(None);
    }
    struct PerRig {
        ri: usize,
        open: Option<Call>,
        close: Option<Call>,
        mode: CloseMode,
    }
    let mut per = vec![];
    for &ri in &qualifying {
        let rig = &rigs[ri];
        let t = tags(cat, rig, &unit.fragment);
        let open_options = cat.options(&unit.fragment, &t.open, rig, t.speed);
        check_rates(cat, rig, unit, "the open call", &open_options)?;
        let (close_options, reverse) = if t.reverse {
            (cat.options(&unit.fragment, &t.open, rig, -t.speed), true)
        } else {
            (cat.options(&unit.fragment, &t.close, rig, t.speed), false)
        };
        // Before the close is classified by its rates' signs (an inert close is never timed).
        check_rates(cat, rig, unit, "the close call", &close_options)?;
        // A shared clip: the close call plays the open call's clips; classified by the ends both signed calls reach.
        let shared = !reverse
            && !close_options.is_empty()
            && !open_options.is_empty()
            && {
                let open_clips: BTreeSet<usize> = open_options.iter().flat_map(|x| x.clips.keys().copied()).collect();
                let close_clips: BTreeSet<usize> = close_options.iter().flat_map(|x| x.clips.keys().copied()).collect();
                open_clips == close_clips
            };
        let mut mode = if reverse { CloseMode::Reversed } else { CloseMode::Forward };
        if shared {
            // Each clip's sign over every selectable option of the call: the runtime draws any of them, so a clip played
            // forward by one option and backward by another makes the close mode depend on the draw (review round 3,
            // Astra finding 3).
            let sign = |what: &str, opts: &[Opt]| -> Result<BTreeMap<usize, bool>> {
                let mut m: BTreeMap<usize, bool> = BTreeMap::new();
                for (c, r) in opts.iter().flat_map(|x| &x.clips) {
                    if let Some(before) = m.insert(*c, *r > 0.) {
                        ensure!(
                            before == (*r > 0.),
                            "{}: rig {}: its {what} plays the shared clip {} forward in some options and backward in others; the runtime's draw decides whether the door closes (WP-F8 §3.2, implementation note i20)",
                            unit.id,
                            rig.id,
                            cat.clips[*c].name
                        );
                    }
                }
                Ok(m)
            };
            let (a, b) = (sign("open call", &open_options)?, sign("close call", &close_options)?);
            let opposite = a.iter().all(|(c, s)| b.get(c) != Some(s));
            let same = a.iter().all(|(c, s)| b.get(c) == Some(s));
            ensure!(
                opposite || same,
                "{}: rig {}: its shared open/close clips end some at opposite and some at equal frames (WP-F8 §3.2, finding r40-a2)",
                unit.id,
                rig.id
            );
            mode = if opposite { CloseMode::ReversibleShared } else { CloseMode::InertShared };
        }
        // Both calls of a reversible door are drawn afresh and resumed by pose, so each must be one effective playback
        // (finding r39-a2), a reversible shared clip's open call included (review round 2, Kimi finding 1).
        let reversible = matches!(mode, CloseMode::Reversed | CloseMode::ReversibleShared);
        let open = if open_options.is_empty() { None } else { Some(call(cat, rig, unit, ri, "the open call", open_options, reversible)?) };
        let close = if close_options.is_empty() || mode == CloseMode::InertShared {
            if close_options.is_empty() {
                mode = CloseMode::None;
            }
            None
        } else {
            Some(call(cat, rig, unit, ri, "the close call", close_options, reversible)?)
        };
        if reversible {
            for c in open.iter().chain(close.iter()) {
                equal_tracks(cat, rig, unit, c)?;
            }
            // A reversible open (an open/close pair is checked by its own call) and its reversal: one playback.
            if let (Some(o), Some(c)) = (&open, &close) {
                let a: BTreeMap<usize, u32> = o.options.iter().flat_map(|x| x.clips.iter().map(|(c, r)| (*c, r.abs().to_bits()))).collect();
                let b: BTreeMap<usize, u32> = c.options.iter().flat_map(|x| x.clips.iter().map(|(c, r)| (*c, r.abs().to_bits()))).collect();
                if mode == CloseMode::Reversed {
                    ensure!(a == b, "{}: rig {}: its reversed close plays other clips or rates than its open (WP-F8 §3.2, finding r39-a2)", unit.id, rig.id);
                }
            }
        }
        per.push(PerRig { ri, open, close, mode });
    }
    // Across qualifying rigs: one value each, refused by name in rig-id order.
    let list = |f: &dyn Fn(&PerRig) -> String| per.iter().map(|p| format!("{} {}", rigs[p.ri].id, f(p))).collect::<Vec<_>>().join(", ");
    let agree = |what: &str, f: &dyn Fn(&PerRig) -> String| -> Result<()> {
        let first = f(&per[0]);
        ensure!(
            per.iter().all(|p| f(p) == first),
            "{}: its qualifying rigs disagree on {what}: {} (WP-F8 §3.2)",
            unit.id,
            list(f)
        );
        Ok(())
    };
    let ticks_of = |c: &Option<Call>| c.as_ref().map_or((0, 0), |c| (c.completion, c.playback));
    agree("their ticks (finding r22-6)", &|p| {
        let (a, b) = ticks_of(&p.open);
        let (c, d) = ticks_of(&p.close);
        format!("open {a}/{b} close {c}/{d}")
    })?;
    agree("their close mode (finding r36-k2)", &|p| p.mode.name().to_owned())?;
    let lock = |p: &PerRig| rigs[p.ri].door.as_ref().and_then(|d| d.is_locked).unwrap_or(false);
    agree("their authored lock (findings r35-a7, r35-k3)", &|p| format!("locked={}", lock(p)))?;
    let opened = |p: &PerRig| rigs[p.ri].door.as_ref().and_then(|d| d.is_opened).unwrap_or(false);
    agree("their authored start (finding r38-a3)", &|p| format!("opened={}", opened(p)))?;
    let playable = |p: &PerRig| u8::from(p.open.is_some()) | (u8::from(p.close.is_some() && p.mode != CloseMode::InertShared) << 1);
    let all_playable = per.iter().map(playable).fold(uc_pack::interior::playable::BOTH, |a, b| a & b);
    let p0 = &per[0];
    let (open_ticks, open_play) = ticks_of(&p0.open);
    let (close_ticks, close_play) = ticks_of(&p0.close);
    let bakes: BTreeMap<String, Bake> = per
        .iter()
        .map(|p| {
            let open: Vec<(usize, bool)> = p.open.as_ref().map(|c| c.ends.clone()).unwrap_or_default();
            let closed = match p.mode {
                CloseMode::Forward => p.close.as_ref().map(|c| c.ends.clone()).unwrap_or_default(),
                // A door with a record that starts closed and has no close option: `ApplyDoorRestPoses` finds nothing to
                // play and leaves the rig at its bind pose (`SCExploration.cpp:215`), and no close ever moves it back there,
                // so that is its closed endpoint: no clip (review round 4, Kimi finding 4). A record-less door keeps the
                // open playback's start (declared, finding r38-a3).
                CloseMode::None if rigs[p.ri].door.is_some() && !opened(p) => vec![],
                // The open playback's start.
                _ => open.iter().map(|(c, last)| (*c, !last)).collect(),
            };
            (rigs[p.ri].id.clone(), Bake { open, closed })
        })
        .collect();
    // A replacement on the same scopes samples missing channels from the bind pose. Other pairs can hold a channel
    // from a previous action, so both calls must key the same collision channels for one aperture to represent them.
    for p in per.iter().filter(|p| p.mode == CloseMode::Forward) {
        let rig = &rigs[p.ri];
        if replaces_door_scope(rig, p.open.as_ref(), p.close.as_ref()) {
            continue;
        }
        let bones = unit.bones.get(&p.ri).cloned().unwrap_or_default();
        let bake = &bakes[&rig.id];
        let keyed = |ends: &[(usize, bool)]| -> BTreeSet<(String, u8)> {
            ends.iter()
                .flat_map(|(c, _)| channels(cat, *c, rig))
                .filter(|(b, _, _)| bones.contains(b))
                .map(|(b, k, _)| (b, k))
                .collect()
        };
        let (open, closed) = (keyed(&bake.open), keyed(&bake.closed));
        let list = |s: &mut dyn Iterator<Item = &(String, u8)>| -> String {
            let v: Vec<String> = s.map(|(b, k)| format!("{b} {}", if *k == 0 { "rotation" } else { "position" })).collect();
            if v.is_empty() { "none".into() } else { v.join(", ") }
        };
        ensure!(
            open == closed,
            "{}: rig {}: its open and closed endpoints key different channels of its collision bones (open only: {}; closed only: {}); the runtime holds a finished playback, so such a channel's pose depends on the door's history, which one aperture cannot carry (WP-F8 §3.2, implementation note i18)",
            unit.id,
            rig.id,
            list(&mut open.difference(&closed)),
            list(&mut closed.difference(&open))
        );
    }
    let mut report = vec![];
    for p in &per {
        let line = |what: &str, c: &Option<Call>| match c {
            Some(c) => format!(
                "{what}: options {} components {:?} largest {} completion {} playback {} ends {}",
                c.options.len(),
                c.outcomes_per_component,
                c.largest_component,
                c.completion,
                c.playback,
                c.ends.iter().map(|(x, l)| format!("{}@{}", cat.clips[*x].name, if *l { "last" } else { "0" })).collect::<Vec<_>>().join(",")
            ),
            None => format!("{what}: none"),
        };
        report.push(format!("rig {} close_mode={} {} | {}", rigs[p.ri].id, p.mode.name(), line("open", &p.open), line("close", &p.close)));
    }
    Ok(Some(Door {
        open_ticks: tick32(&unit.id, "open_ticks", open_ticks)?,
        close_ticks: tick32(&unit.id, "close_ticks", close_ticks)?,
        open_play_ticks: tick32(&unit.id, "open_play_ticks", open_play)?,
        close_play_ticks: tick32(&unit.id, "close_play_ticks", close_play)?,
        playable: all_playable,
        locked: lock(p0),
        starts_open: opened(p0),
        close_mode: p0.mode,
        bakes,
        has_record: rigs[qualifying[0]].door.is_some(),
        report,
        qualifying,
    }))
}

/// A pair of `door` units (indices into the list given) that one rig cannot play independently, with the refusal.
#[derive(Clone, Debug)]
pub(crate) struct Conflict {
    pub a: usize,
    pub b: usize,
    pub message: String,
}
/// Two `door` units with a common qualifying rig (findings r36-k5, r40-a5, r41-a1): refused on a vehicle with a lift;
/// elsewhere their door calls' options must not conflict and their clips must drive no common channel. The calls are
/// the ones the runtime plays (`ClipDrivesDoor`, `SCVehicle.cpp:312`): the open tag, and the close tag unless the door
/// closes by its transition backwards (review round 2, Kimi finding 3). Every conflicting pair is returned, one per pair
/// and rig, with the report.
pub(crate) fn shared_rig_conflicts(cat: &Catalog, rigs: &[Rig], units: &[(&Unit, &Door)], has_lift: bool) -> (Vec<String>, Vec<Conflict>) {
    let mut report = vec![];
    let mut found = vec![];
    for (i, (ua, da)) in units.iter().enumerate() {
        for (j, (ub, db)) in units.iter().enumerate().skip(i + 1) {
            for &ri in da.qualifying.iter().filter(|r| db.qualifying.contains(r)) {
                let rig = &rigs[ri];
                report.push(format!("rig {} qualifies for {} and {} (vehicle lift: {has_lift})", rig.id, ua.id, ub.id));
                let conflict = || -> Option<String> {
                    if has_lift {
                        return Some(format!(
                            "rig {} qualifies for two door apertures, {} and {}, on a vehicle with a lift (WP-F8 §3.2, finding r36-k5)",
                            rig.id, ua.id, ub.id
                        ));
                    }
                    let calls = |u: &Unit| -> Vec<Opt> {
                        let t = tags(cat, rig, &u.fragment);
                        let mut v = cat.options(&u.fragment, &t.open, rig, t.speed);
                        if !t.reverse {
                            v.extend(cat.options(&u.fragment, &t.close, rig, t.speed));
                        }
                        v
                    };
                    let (oa, ob) = (calls(ua), calls(ub));
                    for a in &oa {
                        for b in &ob {
                            if conflicts(&a.scopes, &b.scopes) {
                                return Some(format!(
                                    "rig {}: door apertures {} and {} have conflicting scopes {:?} and {:?}; their strokes would interrupt each other (WP-F8 §3.2, finding r40-a5)",
                                    rig.id, ua.id, ub.id, a.scopes, b.scopes
                                ));
                            }
                        }
                    }
                    let drives = |o: &[Opt]| -> BTreeSet<(String, u8)> {
                        o.iter().flat_map(|x| x.clips.keys().flat_map(|&c| channels(cat, c, rig))).map(|(b, k, _)| (b, k)).collect()
                    };
                    drives(&oa).intersection(&drives(&ob)).next().map(|ch| {
                        format!(
                            "rig {}: door apertures {} and {} both drive channel {} {} (WP-F8 §3.2, finding r41-a1)",
                            rig.id,
                            ua.id,
                            ub.id,
                            ch.0,
                            if ch.1 == 0 { "rotation" } else { "position" }
                        )
                    })
                };
                if let Some(message) = conflict() {
                    found.push(Conflict { a: i, b: j, message });
                }
            }
        }
    }
    (report, found)
}
/// [`shared_rig_conflicts`], refusing the first conflict (a vehicle's rule; the writer refuses in `plan`).
#[cfg(test)]
pub(crate) fn shared_rigs(cat: &Catalog, rigs: &[Rig], units: &[(&Unit, &Door)], has_lift: bool) -> Result<Vec<String>> {
    let (report, conflicts) = shared_rig_conflicts(cat, rigs, units, has_lift);
    match conflicts.into_iter().next() {
        Some(c) => bail!("{}", c.message),
        None => Ok(report),
    }
}

pub(crate) enum SeatPlayback {
    Unanimated,
    MissingOption,
    Played { ticks: u64, clips: String },
}

/// A rig-timed action (a seat's Retract or Deploy, WP-F8 §3.2): the playback tick of the fragment's options for `tag` on
/// the rig at speed 1, by the door playback rule, when the seat runtime animates the rig: a clip of its own that binds it
/// has a fragment `fragment` (`HasSeatAnimation`, `SCSeatRuntime.cpp:104`). Each tag then plays as `PlayFragmentAt` plays
/// it. The options' complete outcomes must agree on the tick.
pub(crate) fn playback(cat: &Catalog, rig: &Rig, fragment: &str, tag: &str) -> Result<SeatPlayback> {
    let animated = !rig.owner.is_empty()
        && cat
            .clips
            .iter()
            .enumerate()
            .any(|(i, c)| same_owner(&c.owner, &rig.owner) && cat.binds(i, rig) && c.frags.iter().any(|f| ci(&f.fragment, fragment)));
    if !animated {
        return Ok(SeatPlayback::Unanimated);
    }
    let options = cat.options(fragment, tag, rig, 1.);
    if options.is_empty() {
        return Ok(SeatPlayback::MissingOption);
    }
    let unit = Unit { id: format!("{} {fragment}/{tag}", rig.id), fragment: fragment.to_owned(), rigs: vec![0], bones: BTreeMap::new() };
    let c = call(cat, rig, &unit, 0, tag, options, false)?;
    let clips = c.ends.iter().map(|(x, _)| cat.clips[*x].name.clone()).collect::<Vec<_>>().join(",");
    Ok(SeatPlayback::Played { ticks: c.playback, clips })
}

/// A single reversible call can have two fragment names when the item and hull publish the same motion.
pub(crate) fn same_reversible_call(cat: &Catalog, rig: &Rig, a: &str, b: &str) -> bool {
    let one_clip = |fragment| {
        let tags = tags(cat, rig, fragment);
        if !tags.reverse {
            return None;
        }
        let options = cat.options(fragment, &tags.open, rig, tags.speed);
        let [option] = options.as_slice() else { return None };
        let (&clip, &rate) = option.clips.first_key_value()?;
        (option.clips.len() == 1).then_some((clip, rate))
    };
    let (Some((a, rate_a)), Some((b, rate_b))) = (one_clip(a), one_clip(b)) else { return false };
    let (clip_a, clip_b) = (&cat.clips[a], &cat.clips[b]);
    let (tracks_a, tracks_b) = (cat.binding(a, rig), cat.binding(b, rig));
    rate_a == rate_b && clip_a.fps == clip_b.fps && clip_a.last_frame == clip_b.last_frame && clip_a.cyclic == clip_b.cyclic
        && tracks_a.len() == tracks_b.len()
        && tracks_a.iter().zip(&tracks_b).all(|(a, b)| {
            a.bone == b.bone && a.channel.rotation == b.channel.rotation && a.channel.position == b.channel.position
                && a.channel.anchor == b.channel.anchor && a.channel.own_last == b.channel.own_last && a.channel.own_fps == b.channel.own_fps
        })
}

/// The clips a rig's door calls for `fragment` select (`PlayFragmentAt`'s options: the open tag, and the close tag unless
/// the door closes by its transition backwards), each bound to the rig: the clips whose channels pose its collision
/// (review round 3, Astra finding 1 and Kimi finding 1).
pub(crate) fn call_clips(cat: &Catalog, rig: &Rig, fragment: &str) -> BTreeSet<usize> {
    let t = tags(cat, rig, fragment);
    let mut options = cat.options(fragment, &t.open, rig, t.speed);
    if !t.reverse {
        options.extend(cat.options(fragment, &t.close, rig, t.speed));
    }
    options.iter().flat_map(|o| o.clips.keys().copied()).collect()
}

/// The scene entry of the clip that the call `tag` plays on a rig, the first by name.
pub(crate) fn call_entry(cat: &Catalog, rig: &Rig, fragment: &str, tag: &str) -> Option<usize> {
    let options = cat.options(fragment, tag, rig, 1.);
    let clips = options.iter().flat_map(|o| o.clips.keys()).map(|&c| &cat.clips[c]);
    clips.min_by_key(|c| c.name.as_str()).map(|c| c.entry)
}

#[cfg(test)]
#[path = "doors_tests.rs"]
mod tests;
