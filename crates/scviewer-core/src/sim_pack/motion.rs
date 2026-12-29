//! Bind a door's authored fragment to its rig and bake the first and last local keys.
use super::*;
pub(super) fn clip<'a>(clips: &'a [J], owner: &str, port: &J, tag: &str) -> Option<&'a J> {
    clip_with(clips, owner, port, |f| has_tag(f, tag))
}
/// The instance's own clip, first by name, with a fragment that `chosen` accepts.
pub(super) fn clip_with<'a>(clips: &'a [J], owner: &str, port: &J, chosen: impl Fn(&J) -> bool) -> Option<&'a J> {
    let port = super::doors::port_key(port);
    clips
        .iter()
        .filter(|c| {
            c["owner_entity"]
                .as_str()
                .is_some_and(|s| super::doors::same_owner(s, owner))
        })
        .filter(|c| at_port(c, port.as_ref()))
        .filter(|c| arr(&c["fragments"]).iter().any(&chosen))
        .min_by_key(|c| c["name"].as_str())
}
/// Whether a clip's receiving ports, when it has any, include `port`.
fn at_port(c: &J, port: Option<&String>) -> bool {
    c.get("receiver_port_paths").is_none_or(|paths| {
        port.is_some_and(|port| arr(paths).iter().any(|path| super::doors::port_key(path).as_ref() == Some(port)))
    })
}
/// Whether a scene entry's clip is one for the instance of `owner` at `port`, bones aside (`doors::Clip::is_for`):
/// `root` is the scene's root, whose clips play on every part.
pub(super) fn is_for(c: &J, root: &str, owner: &str, port: &J) -> bool {
    if c.get("receiver_port_paths").is_some() {
        return at_port(c, super::doors::port_key(port).as_ref());
    }
    let items = items(c, root);
    items.is_empty() || items.iter().any(|item| super::doors::same_owner(item, owner))
}
/// The items that a clip is for: the parts that share it (`receiver_entities`) or its owner; none when it is the vehicle's.
pub(super) fn items(c: &J, root: &str) -> Vec<String> {
    if let Some(parts) = c["receiver_entities"].as_array() {
        return parts.iter().filter_map(|part| part.as_str().map(str::to_owned)).collect();
    }
    c["owner_entity"].as_str().filter(|o| !o.is_empty() && !super::doors::same_owner(o, root)).map(str::to_owned).into_iter().collect()
}
/// A clip's name (`name`, else `id`).
pub(super) fn name(c: &J) -> Option<&str> {
    c["name"].as_str().or(c["id"].as_str())
}
/// The names, in first-appearance order, of the clips with a fragment named `fragment` that carries `tag` among its
/// fragment tags, whatever their owner. The importer merges the clips of one name (`FSCImportedClip`), so a name
/// selected here takes every entry of that name: a vehicle-wide clip binds its bones by name across the root and its
/// items (the landing gear).
pub(super) fn fragment_names(clips: &[J], fragment: &str, tag: &str) -> Vec<String> {
    let mut out: Vec<String> = vec![];
    for c in clips {
        let tagged = arr(&c["fragments"]).iter().any(|f| {
            f["fragment"]
                .as_str()
                .is_some_and(|s| s.eq_ignore_ascii_case(fragment))
                && arr(&f["frag_tags"])
                    .iter()
                    .any(|v| v.as_str().is_some_and(|s| s.eq_ignore_ascii_case(tag)))
        });
        if let Some(n) = name(c).filter(|_| tagged)
            && !out.iter().any(|o| o == n)
        {
            out.push(n.to_owned());
        }
    }
    out
}
/// The sidecar bucket a receiving node reads (`DeriveBinding`, `SCAnimImporter.cpp:176`): `0x%X` of the standard CRC32
/// of its case-sensitive UTF-8 name (`FSCClipSampling::BoneHash`), so "body" never receives "Body", while a channel named
/// otherwise in that bucket (CHR/SKIN and LOD names) binds (review round 3, Kimi finding 2).
pub(super) fn bucket(name: &str) -> String {
    let mut crc = !0u32;
    for b in name.bytes() {
        crc ^= u32::from(b);
        for _ in 0..8 {
            crc = (crc >> 1) ^ if crc & 1 == 1 { 0xedb8_8320 } else { 0 };
        }
    }
    format!("0x{:X}", !crc)
}
/// The runtime's variant score for a receiving node (`FSCAnimImporter::ProvenanceScore`): 1,000 when the channel's node
/// name equals the receiver's (ignoring case), 4 per shared path token, −20 per front/rear/back/left/right on one side
/// only.
pub(super) fn provenance_score(receiver_name: &str, receiver_path: &str, source_name: &str, source_path: &str) -> i64 {
    let (a, b) = (tokens(receiver_path), tokens(source_path));
    let named = if receiver_name.eq_ignore_ascii_case(source_name) { 1000 } else { 0 };
    let shared = a.intersection(&b).count() as i64 * 4;
    let sided = ["front", "rear", "back", "left", "right"].iter().filter(|d| a.contains(**d) != b.contains(**d)).count() as i64 * 20;
    named + shared - sided
}
/// The best of a bucket's variants for a receiver by [`provenance_score`]; a tie keeps the earlier unless the later's
/// `path/name` is smaller (`FString`'s case-insensitive order).
pub(super) fn best_variant<T>(variants: &[T], score: impl Fn(&T) -> i64, key: impl Fn(&T) -> String) -> Option<&T> {
    let mut best: Option<(&T, i64, String)> = None;
    for v in variants {
        let (s, k) = (score(v), key(v).to_ascii_lowercase());
        if best.as_ref().is_none_or(|(_, bs, bk)| s > *bs || (s == *bs && k < *bk)) {
            best = Some((v, s, k));
        }
    }
    best.map(|(v, _, _)| v)
}
/// One clip's channels by sidecar bucket (the receiving node's hash, [`bucket`]); a bucket may carry one variant per
/// source skeleton.
pub(super) type Channels = BTreeMap<String, Vec<Key>>;
/// Clips layered in start order. The runtime binds each clip to a receiving rig on its own (`DeriveBinding`: per keyed
/// node, the variant whose source path scores best against the receiver) and layers a later clip's channels over an
/// earlier one's (`EvaluateClips`), so each layer's variant is chosen for the receiver before the layers combine
/// (review round 1, Terra finding 2), in [`local`].
#[derive(Default)]
pub(super) struct Keys {
    layers: Vec<Channels>,
}
impl Keys {
    pub(super) fn new() -> Self {
        Self::default()
    }
    /// One clip's channels.
    pub(super) fn of(clip: Channels) -> Self {
        Self { layers: vec![clip] }
    }
    /// A later clip over the earlier ones.
    pub(super) fn push(&mut self, clip: Channels) {
        self.layers.push(clip);
    }
    /// Whether a layer has the bucket of the receiving node `node`.
    pub(super) fn contains_key(&self, node: &str) -> bool {
        let b = bucket(node);
        self.layers.iter().any(|l| l.contains_key(&b))
    }
}
/// An option that the importer leaves out: no scope of its controller chooses it (an explicit empty `scopes`), or only in
/// a state of the running game that nothing here sets (`when_tags`: a weapon's fire mode, a seat's `AI`).
pub(super) fn never_chosen(f: &J) -> bool {
    f["scopes"].as_array().is_some_and(Vec::is_empty) || !arr(&f["when_tags"]).is_empty()
}
/// The clips the runtime plays for one fragment and tag on one instance (`ASCVehicle::PlayFragmentAt`): fragments named
/// `fragment` that carry `tag` (in tags or fragment tags) with a positive option weight, on clips that bind the instance,
/// never an alias (a fragment naming another existing clip's animation); only the instance's own clips when it has any.
/// `binds` leaves out another item's clips ([`is_for`]).
/// The candidates group into options (`guid`, else the fragment itself); of those that share a scope the runtime draws one
/// by weight from an actor-local stream, which a pack cannot reproduce, so the heaviest option is taken (ties by key, the
/// runtime's sort order), then the heaviest of those in other scopes. Each clip comes with whether it ends on its last keys (speed >= 0) or its first (played backwards).
pub(super) fn fragment_play<'a>(
    clips: &'a [J],
    owner: &str,
    fragment: &str,
    tag: &str,
    binds: impl Fn(&J) -> bool,
) -> Vec<(&'a J, bool)> {
    let names: Vec<&str> = clips.iter().filter_map(name).collect();
    fn animations(f: &J) -> Vec<&str> {
        arr(&f["animations"])
            .iter()
            .filter_map(|a| a["name"].as_str())
            .collect()
    }
    let matches = |c: &J, f: &J| {
        let tagged = arr(&f["frag_tags"])
            .iter()
            .chain(arr(&f["tags"]))
            .any(|v| v.as_str().is_some_and(|s| s.eq_ignore_ascii_case(tag)));
        let alias = name(c).is_some_and(|n| {
            let anims = animations(f);
            !anims.contains(&n) && anims.iter().any(|a| names.contains(a))
        });
        f["fragment"].as_str() == Some(fragment)
            && option_weight(f) > 0.
            && tagged
            && !alias
            && !never_chosen(f)
    };
    let candidates: Vec<(&J, &J)> = clips
        .iter()
        .filter(|c| binds(c))
        .flat_map(|c| {
            arr(&c["fragments"])
                .iter()
                .filter(|f| matches(c, f))
                .map(move |f| (c, f))
        })
        .collect();
    let own = |c: &J| {
        !owner.is_empty() && c["owner_entity"].as_str().is_some_and(|o| super::doors::same_owner(o, owner))
    };
    let only_own = candidates.iter().any(|(c, _)| own(c));
    struct Alternative<'c> {
        weight: f64,
        scopes: Vec<String>,
        clips: Vec<(&'c J, bool)>,
    }
    let mut options: BTreeMap<String, Alternative<'a>> = BTreeMap::new();
    for (c, f) in candidates.into_iter().filter(|(c, _)| !only_own || own(c)) {
        let key = f["guid"]
            .as_str()
            .filter(|g| !g.is_empty())
            .map(str::to_owned)
            .unwrap_or_else(|| f.to_string());
        let speed = fragment_speed(f, name(c).unwrap_or_default());
        let entry = options
            .entry(key)
            .or_insert_with(|| Alternative { weight: f64::from(option_weight(f)), scopes: super::doors::strings(&f["scopes"]), clips: vec![] });
        entry.clips.push((c, speed >= 0.));
    }
    let mut options: Vec<Alternative> = options.into_values().collect();
    let mut played = vec![];
    while let Some(best) = options.iter().enumerate().rev().max_by(|(_, a), (_, b)| a.weight.total_cmp(&b.weight)).map(|(i, _)| i) {
        let chosen = options.remove(best);
        options.retain(|o| !super::doors::conflicts(&chosen.scopes, &o.scopes));
        played.extend(chosen.clips);
    }
    played
}
/// A clip's speed in a fragment entry as the importer reads it (`FSCAnimImporter::Read`, `SCAnimImporter.cpp:108`): every
/// animation whose name equals the clip's as an `FString` (case-insensitive) sets it from its finite `speed`, in order,
/// so the last such wins; else 1 (review round 4, Astra finding 6). Binary32, as `FSCClipFragment::Speed`.
pub(super) fn fragment_speed(f: &J, clip: &str) -> f32 {
    arr(&f["animations"])
        .iter()
        .filter(|a| a["name"].as_str().is_some_and(|n| n.eq_ignore_ascii_case(clip)))
        .filter_map(|a| a["speed"].as_f64().filter(|s| s.is_finite()))
        .next_back()
        .map_or(1., |s| s as f32)
}
/// A fragment entry's option weight as the runtime holds it (`FSCClipFragment::OptionWeight`, a float,
/// `SCAnimImporter.cpp:102`): a finite number, at least 0, rounded to binary32 (1e-50 is 0), else 1 (review round 2, Kimi
/// finding 4).
pub(super) fn option_weight(f: &J) -> f32 {
    f["option_weight"].as_f64().filter(|w| w.is_finite()).map_or(1., |w| w.max(0.) as f32)
}
/// The entries of one clip name merged as the importer merges them into one clip (`FSCImportedClip`): each channel a
/// later entry keys replaces the same channel of an earlier one per source skeleton, and the merged clip then binds as
/// one.
pub(super) fn merge(base: &mut Channels, top: Channels) {
    for (name, keys) in top {
        let variants = base.entry(name).or_default();
        for key in keys {
            if let Some(below) = variants.iter_mut().find(|k| k.source == key.source) {
                if key.position.is_some() {
                    below.position = key.position;
                    below.first_position = key.first_position;
                    below.cyclic = key.cyclic;
                }
                if key.rotation.is_some() {
                    below.rotation = key.rotation;
                    below.anchor = key.anchor;
                }
            } else {
                variants.push(key);
            }
        }
    }
}
#[derive(Default)]
pub(super) struct Key {
    source: String,
    /// The channel's own node name (`source_node_name`), scored against the receiving node's.
    name: String,
    position: Option<V>,
    /// The channel's first position key, and whether its clip is cyclic (a cyclic position is a delta from it).
    first_position: Option<V>,
    cyclic: bool,
    rotation: Option<Q>,
    anchor: Option<Q>,
}
/// A sidecar rotation `[w, x, y, z]` in the pack's axes (`FSCClipSampling::SidecarRotation`), normalised; `None` for a
/// zero quaternion.
pub(super) fn sidecar_rotation([w, x, y, z]: [f64; 4]) -> Option<Q> {
    let q = Q::from_xyzw(x, z, -y, w);
    (q.length_squared() > 0.).then(|| q.normalize())
}
/// A sidecar position in the pack's axes (`FSCClipSampling::SidecarPosition`).
pub(super) fn sidecar_position([x, y, z]: [f64; 3]) -> V {
    V::new(x, z, -y)
}
/// A keyed rotation on a receiver node whose bind rotation is `bind` (`SCAnimImporter.cpp:313`): relative to the source's
/// start rotation when that is not the identity, else absolute.
pub(super) fn resolved_rotation(q: Q, anchor: Option<Q>, bind: Q) -> Q {
    match anchor {
        Some(a) if a.xyz().abs().max_element() > 1e-6 => bind * a.inverse() * q,
        _ => q,
    }
}
/// A keyed position on a receiver node whose bind translation is `bind` (`SCAnimImporter.cpp:321`): a cyclic clip's
/// is a delta from its first key about the bind, any other clip's absolute (review round 2, Terra finding 4).
pub(super) fn resolved_position(p: V, first: V, cyclic: bool, bind: V) -> V {
    if cyclic { bind + p - first } else { p }
}
/// Whether a clip is cyclic (`FSCAnimImporter::Read`, `SCAnimImporter.cpp:120`): every channel with more than one key
/// ends within 0.1° (rotation) or 0.0001 (position, per component) of its first key, and some key moves beyond that. Read
/// from the raw sidecar keys of every channel variant, never from a name.
pub(super) fn cyclic(sidecar: &J) -> bool {
    let quat = |v: &J| -> Q {
        serde_json::from_value::<[f64; 4]>(v.clone())
            .ok()
            .map(|[w, x, y, z]| Q::from_xyzw(x, y, z, w))
            .filter(|q| q.length_squared() > 0.)
            .map_or(Q::IDENTITY, Q::normalize)
    };
    let vec3 = |v: &J| -> [f64; 3] { serde_json::from_value(v.clone()).unwrap_or_default() };
    let angle = |a: Q, b: Q| (2. * a.dot(b).powi(2) - 1.).clamp(-1., 1.).acos();
    let same = |a: [f64; 3], b: [f64; 3]| (0..3).all(|k| (a[k] - b[k]).abs() <= 0.0001);
    let limit = 0.1f64.to_radians();
    let (mut cyclic, mut moving) = (true, false);
    for value in sidecar["bones"].as_object().map(|o| o.values().collect::<Vec<_>>()).unwrap_or_default() {
        for c in value.as_array().map(Vec::as_slice).unwrap_or(std::slice::from_ref(value)).iter().filter(|c| c.is_object()) {
            let r = arr(&c["rotation"]);
            if r.len() > 1 {
                let first = quat(&r[0]);
                cyclic &= angle(first, quat(&r[r.len() - 1])) < limit;
                moving |= r.iter().any(|k| angle(first, quat(k)) > limit);
            }
            let p = arr(&c["position"]);
            if p.len() > 1 {
                let first = vec3(&p[0]);
                cyclic &= same(first, vec3(&p[p.len() - 1]));
                moving |= p.iter().any(|k| !same(first, vec3(k)));
            }
        }
    }
    cyclic && moving
}
fn rotation(v: &J) -> Result<Q> {
    sidecar_rotation(serde_json::from_value(v.clone())?).context("zero sidecar quaternion")
}
pub(super) fn channels<'a>(
    clip: Option<&J>,
    files: &impl Fn(&str) -> Result<&'a [u8]>,
    last: bool,
) -> Result<Channels> {
    let mut keys = Channels::new();
    let Some(clip) = clip else { return Ok(keys) };
    let sidecar: J = serde_json::from_slice(files(string(clip, "sidecar")?)?)?;
    let cyclic = cyclic(&sidecar);
    for (bucket_key, value) in sidecar["bones"].as_object().context("missing clip bones")? {
        for c in value
            .as_array()
            .map(Vec::as_slice)
            .unwrap_or(std::slice::from_ref(value))
        {
            if !c.is_object() {
                continue;
            }
            let sample = |field: &str| {
                let a = arr(&c[field]);
                if last { a.last() } else { a.first() }
            };
            let mut key = Key {
                source: c["source_skeleton_path"]
                    .as_str()
                    .unwrap_or_default()
                    .to_owned(),
                name: c["source_node_name"].as_str().unwrap_or_default().to_owned(),
                ..Key::default()
            };
            if c["has_position"] != false
                && let Some(p) = sample("position")
            {
                key.position = Some(sidecar_position(vector(p)?.to_array()));
                key.first_position = arr(&c["position"]).first().map(vector).transpose()?.map(|f| sidecar_position(f.to_array()));
                key.cyclic = cyclic;
            }
            if c["has_rotation"] != false
                && let Some(q) = sample("rotation")
            {
                key.rotation = Some(rotation(q)?);
                let source = c["source"]
                    .as_u64()
                    .and_then(|i| sidecar["sources"].get(i as usize))
                    .unwrap_or(&sidecar);
                if !source["start_rotation"].is_null() {
                    key.anchor = Some(rotation(&source["start_rotation"])?);
                }
            }
            keys.entry(bucket_key.clone()).or_default().push(key);
        }
    }
    Ok(keys)
}
fn tokens(path: &str) -> std::collections::BTreeSet<String> {
    path.to_ascii_lowercase()
        .split(|c: char| !c.is_ascii_alphanumeric())
        .filter(|t| !t.is_empty())
        .map(str::to_owned)
        .collect()
}
/// The variant the game binds to a receiving node of an asset (`DeriveBinding`: [`provenance_score`], ties by `path/name`).
fn variant<'k>(keys: &'k [Key], receiver: &str, node: &str) -> Option<&'k Key> {
    best_variant(keys, |k| provenance_score(node, receiver, &k.name, &k.source), |k| format!("{}/{}", k.source, k.name))
}
/// A node's local transform under the layered clips: each layer's variant chosen for the receiver, then each channel
/// (position with its first key and cyclic flag; rotation with its anchor) taken from the latest layer that keys it. An
/// alias node (`animate` false) receives no channel.
pub(super) fn local(node: &geometry::Node, keys: &Keys, receiver: &str) -> Result<M> {
    if !node.animate {
        return Ok(node.local);
    }
    let mut keyed = false;
    let (mut position, mut rotation) = (None, None);
    let b = bucket(&node.name);
    for key in keys.layers.iter().filter_map(|l| l.get(&b).and_then(|v| variant(v, receiver, &node.name))) {
        keyed = true;
        if let Some(p) = key.position {
            position = Some((p, key.first_position.unwrap_or(p), key.cyclic));
        }
        if let Some(q) = key.rotation {
            rotation = Some((q, key.anchor));
        }
    }
    if !keyed {
        return Ok(node.local);
    }
    let (scale, bind, p) = node.local.to_scale_rotation_translation();
    let rotation = rotation.map_or(bind, |(q, anchor)| resolved_rotation(q, anchor, bind));
    let translation = position.map_or(p, |(key, first, cyclic)| resolved_position(key, first, cyclic, p));
    Ok(M::from_scale_rotation_translation(scale, rotation, translation))
}
/// Whether the layered clips key a node that receives channels.
pub(super) fn keys_node(keys: &Keys, node: &geometry::Node) -> bool {
    node.animate && keys.contains_key(&node.name)
}
