//! Bind a door's authored fragment to its rig and bake the first and last local keys.
use super::*;
pub(super) fn clip<'a>(clips: &'a [J], owner: &str, tag: &str) -> Option<&'a J> {
    clips
        .iter()
        .filter(|c| {
            c["owner_entity"]
                .as_str()
                .is_some_and(|s| s.eq_ignore_ascii_case(owner))
        })
        .filter(|c| {
            arr(&c["fragments"]).iter().any(|f| {
                arr(&f["frag_tags"])
                    .iter()
                    .chain(arr(&f["tags"]))
                    .any(|v| v.as_str().is_some_and(|s| s.eq_ignore_ascii_case(tag)))
            })
        })
        .min_by_key(|c| c["name"].as_str())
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
/// One clip's channels by exact source node name: the game binds a bone by the CRC of its case-sensitive name
/// (`FSCClipSampling::BoneHash`), so "body" never receives "Body". A name may carry one variant per source skeleton.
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
    pub(super) fn contains_key(&self, node: &str) -> bool {
        self.layers.iter().any(|l| l.contains_key(node))
    }
}
/// The clips the runtime plays for one fragment and tag on one instance (`ASCVehicle::PlayFragmentAt`): fragments named
/// `fragment` that carry `tag` (in tags or fragment tags) with a positive option weight, on clips that bind the instance,
/// never an alias (a fragment naming another existing clip's animation); only the instance's own clips when it has any.
/// The candidates group into options (`guid`, else the fragment itself); the runtime draws one by weight from an
/// actor-local stream, which a pack cannot reproduce, so the heaviest option is taken (ties by key, the runtime's sort
/// order). Each clip comes with whether it ends on its last keys (speed >= 0) or its first (played backwards).
pub(super) fn fragment_play<'a>(
    clips: &'a [J],
    owner: &str,
    fragment: &str,
    tag: &str,
    binds: impl Fn(&J) -> bool,
) -> Vec<(&'a J, bool)> {
    let own_path = |p: &str| {
        let p = p.replace('\\', "/");
        match p.get(..5) {
            Some(prefix) if prefix.eq_ignore_ascii_case("Data/") => p[5..].to_ascii_lowercase(),
            _ => p.to_ascii_lowercase(),
        }
    };
    let target = own_path(owner);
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
            .any(|v| v.as_str() == Some(tag));
        let alias = name(c).is_some_and(|n| {
            let anims = animations(f);
            !anims.contains(&n) && anims.iter().any(|a| names.contains(a))
        });
        f["fragment"].as_str() == Some(fragment)
            && f["option_weight"].as_f64().unwrap_or(1.) > 0.
            && tagged
            && !alias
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
        !target.is_empty()
            && c["owner_entity"]
                .as_str()
                .is_some_and(|o| own_path(o) == target)
    };
    let only_own = candidates.iter().any(|(c, _)| own(c));
    type Played<'c> = Vec<(&'c J, bool)>;
    let mut options: BTreeMap<String, (f64, Played<'a>)> = BTreeMap::new();
    for (c, f) in candidates.into_iter().filter(|(c, _)| !only_own || own(c)) {
        let key = f["guid"]
            .as_str()
            .filter(|g| !g.is_empty())
            .map(str::to_owned)
            .unwrap_or_else(|| f.to_string());
        let speed = arr(&f["animations"])
            .iter()
            .find(|a| a["name"].as_str() == name(c))
            .and_then(|a| a["speed"].as_f64())
            .unwrap_or(1.);
        let entry = options
            .entry(key)
            .or_insert((f["option_weight"].as_f64().unwrap_or(1.), vec![]));
        entry.1.push((c, speed >= 0.));
    }
    options
        .into_iter()
        .fold(
            None::<(f64, Vec<(&J, bool)>)>,
            |best, (_, (w, clips))| match best {
                Some((bw, _)) if bw >= w => best,
                _ => Some((w, clips)),
            },
        )
        .map(|(_, clips)| clips)
        .unwrap_or_default()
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
    position: Option<V>,
    rotation: Option<Q>,
    anchor: Option<Q>,
}
fn rotation(v: &J) -> Result<Q> {
    let [w, x, y, z]: [f64; 4] = serde_json::from_value(v.clone())?;
    let q = Q::from_xyzw(x, z, -y, w);
    ensure!(q.length_squared() > 0., "zero sidecar quaternion");
    Ok(q.normalize())
}
pub(super) fn channels<'a>(
    clip: Option<&J>,
    files: &impl Fn(&str) -> Result<&'a [u8]>,
    last: bool,
) -> Result<Channels> {
    let mut keys = Channels::new();
    let Some(clip) = clip else { return Ok(keys) };
    let sidecar: J = serde_json::from_slice(files(string(clip, "sidecar")?)?)?;
    for value in sidecar["bones"]
        .as_object()
        .context("missing clip bones")?
        .values()
    {
        for c in value
            .as_array()
            .map(Vec::as_slice)
            .unwrap_or(std::slice::from_ref(value))
        {
            let Some(name) = c["source_node_name"].as_str() else {
                continue;
            };
            let sample = |field: &str| {
                let a = arr(&c[field]);
                if last { a.last() } else { a.first() }
            };
            let mut key = Key {
                source: c["source_skeleton_path"]
                    .as_str()
                    .unwrap_or_default()
                    .to_owned(),
                ..Key::default()
            };
            if c["has_position"] != false
                && let Some(p) = sample("position")
            {
                let p = vector(p)?;
                key.position = Some(V::new(p.x, p.z, -p.y));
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
            keys.entry(name.to_owned()).or_default().push(key);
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
/// The variant the game binds to a receiving asset (`FSCAnimImporter::ProvenanceScore`): shared path tokens score 4
/// each, a front/rear/back/left/right on one side only costs 20; ties take the smaller source path.
fn variant<'k>(keys: &'k [Key], receiver: &str) -> Option<&'k Key> {
    let a = tokens(receiver);
    let score = |k: &Key| {
        let b = tokens(&k.source);
        let shared = a.intersection(&b).count() as i64 * 4;
        let sided = ["front", "rear", "back", "left", "right"]
            .iter()
            .filter(|d| a.contains(**d) != b.contains(**d))
            .count() as i64
            * 20;
        shared - sided
    };
    keys.iter().min_by(|x, y| {
        score(y)
            .cmp(&score(x))
            .then_with(|| x.source.cmp(&y.source))
    })
}
/// A node's local transform under the layered clips: each layer's variant chosen for the receiver, then each channel
/// (position; rotation with its anchor) taken from the latest layer that keys it.
pub(super) fn local(node: &geometry::Node, keys: &Keys, receiver: &str) -> Result<M> {
    let mut keyed = false;
    let (mut position, mut rotation, mut anchor) = (None, None, None);
    for key in keys.layers.iter().filter_map(|l| l.get(&node.name).and_then(|v| variant(v, receiver))) {
        keyed = true;
        if key.position.is_some() {
            position = key.position;
        }
        if key.rotation.is_some() {
            rotation = key.rotation;
            anchor = key.anchor;
        }
    }
    if !keyed {
        return Ok(node.local);
    }
    let (scale, bind, p) = node.local.to_scale_rotation_translation();
    let rotation = rotation
        .map(|q| match anchor {
            Some(a) if a.xyz().abs().max_element() > 1e-6 => bind * a.inverse() * q,
            _ => q,
        })
        .unwrap_or(bind);
    Ok(M::from_scale_rotation_translation(scale, rotation, position.unwrap_or(p)))
}
