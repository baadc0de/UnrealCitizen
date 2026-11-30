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
/// Channels by exact source node name: the game binds a bone by the CRC of its case-sensitive name
/// (`FSCClipSampling::BoneHash`), so "body" never receives "Body". A name may carry one variant per source skeleton.
pub(super) type Keys = BTreeMap<String, Vec<Key>>;
/// A later clip layer over an earlier one: each channel the top layer keys replaces the same channel below (per source
/// skeleton).
pub(super) fn layer(base: &mut Keys, top: Keys) {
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
) -> Result<Keys> {
    let mut keys = Keys::new();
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
pub(super) fn local(node: &geometry::Node, keys: &Keys, receiver: &str) -> Result<M> {
    let Some(key) = keys.get(&node.name).and_then(|v| variant(v, receiver)) else {
        return Ok(node.local);
    };
    let (scale, bind, p) = node.local.to_scale_rotation_translation();
    let rotation = key
        .rotation
        .map(|q| match key.anchor {
            Some(a) if a.xyz().abs().max_element() > 1e-6 => bind * a.inverse() * q,
            _ => q,
        })
        .unwrap_or(bind);
    Ok(M::from_scale_rotation_translation(
        scale,
        rotation,
        key.position.unwrap_or(p),
    ))
}
