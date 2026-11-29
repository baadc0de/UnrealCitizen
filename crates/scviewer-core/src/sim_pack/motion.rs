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
#[derive(Default)]
pub(super) struct Key {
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
) -> Result<BTreeMap<String, Key>> {
    let mut keys = BTreeMap::new();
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
            let mut key = Key::default();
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
            keys.insert(name.to_ascii_lowercase(), key);
        }
    }
    Ok(keys)
}
pub(super) fn local(node: &geometry::Node, keys: &BTreeMap<String, Key>) -> Result<M> {
    let Some(key) = keys.get(&node.name.to_ascii_lowercase()) else {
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
