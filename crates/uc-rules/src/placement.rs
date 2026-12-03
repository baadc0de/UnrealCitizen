//! The world extractor's archive-independent seam (WP-F3 §1, §4): the steps that depend on the target (exact decimal
//! parsing, the basis change `K`, F4's quaternion rounding, integer link composition) and the ones that decide
//! identity (matching a path segment among a container's children, the traversal order, the nearest kept ancestor).
//! `scviewer-core::world_pack` calls these on what it read from the archive; `uc-conformance`'s world witness runs them
//! over synthetic inputs on Windows and Linux. Nothing here reads an archive or parses XML.
//!
//! **`K`.** Cry `(x, y, z)` becomes pack `(y, x, z)` (det −1, a reflection). A rotation becomes `K R K⁻¹`: Cry
//! `(w, x, y, z)` becomes pack `(w, −y, −x, −z)`, F4's layout `[−y, −x, −z, w]`, normalised by [`Quat::normalise`].
use crate::flight::Quat;
use uc_pack::world::{Raw, Segment, SegmentKind, path_id};

/// `Cry (x, y, z) → pack (y, x, z)`.
pub fn k<T: Copy>(v: [T; 3]) -> [T; 3] {
    [v[1], v[0], v[2]]
}
fn split3(text: &str) -> Result<[&str; 3], String> {
    let parts: Vec<&str> = text.split(',').map(str::trim).collect();
    parts.try_into().map_err(|_| format!("expected three components: {text:?}"))
}
/// Each component of a decimal triple times `factor`, rounded once half away from zero, in the source (Cry) basis.
pub fn scaled3(text: &str, factor: i64) -> Result<[i64; 3], String> {
    let mut out = [0; 3];
    for (o, s) in out.iter_mut().zip(split3(text)?) {
        *o = Raw::parse_decimal(s)
            .map_err(|e| format!("{e:#}"))?
            .scaled(factor)
            .ok_or_else(|| format!("{s} out of range"))?;
    }
    Ok(out)
}
/// An authored `@pos` as pack micrometres: exact decimal, half away from zero, then `K`.
pub fn position_um(text: &str) -> Result<[i64; 3], String> {
    Ok(k(scaled3(text, 1_000_000)?))
}
/// An authored `(w, x, y, z)` rotation as F4's `(x, y, z, w)` in the pack basis, before normalisation: `[−y, −x, −z, w]`.
pub fn pack_quat_f64(text: &str) -> Result<[f64; 4], String> {
    let c: Vec<f64> = text
        .split(',')
        .map(|v| v.trim().parse::<f64>().map_err(|e| format!("{v:?}: {e}")))
        .collect::<Result<_, _>>()?;
    let [w, x, y, z]: [f64; 4] = c.try_into().map_err(|_| format!("expected four components: {text:?}"))?;
    Ok([-y, -x, -z, w])
}
/// An authored rotation as F4's canonical quaternion in the pack basis.
pub fn orientation(text: &str) -> Result<Quat, String> {
    Quat::normalise(pack_quat_f64(text)?).ok_or_else(|| format!("degenerate rotation {text:?}"))
}

/// A rigid transform in its parent: pack micrometres and F4's quaternion.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Rigid {
    pub t: [i64; 3],
    pub q: Quat,
}
impl Rigid {
    pub const IDENTITY: Rigid = Rigid { t: [0; 3], q: Quat::IDENTITY };
    /// An authored placement (`@pos`, `@rot` text).
    pub fn authored(pos: &str, rot: &str) -> Result<Rigid, String> {
        Ok(Rigid { t: position_um(pos)?, q: orientation(rot)? })
    }
    /// `self ∘ other`: `other` maps C into B and `self` maps B into A; the result maps C into A. The translation is
    /// `t₁ + round_half_away(M₁ · t₂ ÷ 2³⁰)` with F4's quantised matrix, exact in integers; `q = q₁ ⊗ q₂`.
    pub fn then(self, other: Rigid) -> Result<Rigid, String> {
        let r = self.q.matrix().rotate(other.t.map(i128::from));
        let mut t = [0; 3];
        for i in 0..3 {
            t[i] = i64::try_from(i128::from(self.t[i]) + r[i]).map_err(|_| "composed translation overflows")?;
        }
        Ok(Rigid { t, q: self.q.compose(other.q) })
    }
}
/// A link through several placements, outermost first: the first alone is copied exactly; each later one is composed.
pub fn compose(links: &[Rigid]) -> Result<Rigid, String> {
    let (first, rest) = links.split_first().ok_or("a link has at least one placement")?;
    rest.iter().try_fold(*first, |acc, r| acc.then(*r))
}

/// Where a path segment was found in its parent: its kind and its source index. Containers are indexed over the
/// inline children (nested under the parent in its own parent's manifest) first, then the parent's own manifest's
/// children; entities over the parent's SOC in document order. The kind orders before the index, so a container and
/// an entity at the same index never collide.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct Step {
    pub kind: SegmentKind,
    pub index: u32,
}
fn unique(seg: &Segment, hits: Vec<usize>, among: &str) -> Result<u32, String> {
    match hits.as_slice() {
        [i] if seg.occurrence == 0 => Ok(*i as u32),
        [_] => Err(format!("{:?}: occurrence {} of a unique name", seg.name, seg.occurrence)),
        _ => Err(format!("{} {among} named {:?}, expected exactly one", hits.len(), seg.name)),
    }
}
/// Match a container segment by `@entityName` (never `@name`) among the inline children, then the manifest's.
/// `None` is a child without an `@entityName`. Exactly one match, at occurrence 0, else an error.
pub fn select_container(seg: &Segment, inline: &[Option<&str>], manifest: &[Option<&str>]) -> Result<Step, String> {
    if seg.kind != SegmentKind::Container {
        return Err(format!("{:?} is not a container segment", seg.name));
    }
    let hits = inline.iter().chain(manifest).enumerate().filter(|(_, n)| **n == Some(seg.name.as_str())).map(|(i, _)| i);
    Ok(Step { kind: SegmentKind::Container, index: unique(seg, hits.collect(), "children")? })
}
/// Match an entity segment by `EntityCryGUID` (any case) among the SOC's entities in document order.
pub fn select_entity(seg: &Segment, guids: &[&str]) -> Result<Step, String> {
    if seg.kind != SegmentKind::Entity {
        return Err(format!("{:?} is not an entity segment", seg.name));
    }
    let hits = guids.iter().enumerate().filter(|(_, g)| g.eq_ignore_ascii_case(&seg.name)).map(|(i, _)| i);
    Ok(Step { kind: SegmentKind::Entity, index: unique(seg, hits.collect(), "entities")? })
}

/// The kept frames in traversal order (depth first, children in source order, containers before entities at one
/// index), each with its nearest kept ancestor by structured path (`None`: the system root). Input: each frame's path
/// below the root and the steps that resolved it. Output: `(input index, parent position in the output)`.
pub fn order(frames: &[(&[Segment], &[Step])]) -> Result<Vec<(usize, Option<usize>)>, String> {
    for (path, steps) in frames {
        if path.is_empty()
            || path.len() != steps.len()
            || path.iter().zip(steps.iter()).any(|(s, k)| s.kind != k.kind)
        {
            return Err(format!("{}: its steps do not match its path", path_id(path)));
        }
    }
    let mut sorted: Vec<usize> = (0..frames.len()).collect();
    sorted.sort_by(|&a, &b| frames[a].1.cmp(frames[b].1));
    let mut out: Vec<(usize, Option<usize>)> = Vec::with_capacity(frames.len());
    for (pos, &i) in sorted.iter().enumerate() {
        let path = frames[i].0;
        // One placement twice, however its path was spelled (review r2): equal resolved steps are one node.
        if pos > 0 && frames[sorted[pos - 1]].1 == frames[i].1 {
            return Err(format!("the route lists {} twice", path_id(path)));
        }
        // The nearest kept ancestor: the longest proper prefix of the segment list that is a kept frame.
        let parent = (0..pos)
            .filter(|&j| {
                let p = frames[sorted[j]].0;
                p.len() < path.len() && path[..p.len()] == *p
            })
            .max_by_key(|&j| frames[sorted[j]].0.len());
        out.push((i, parent));
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn c(n: &str) -> Segment {
        Segment::container(n)
    }
    fn e(n: &str) -> Segment {
        Segment::entity(n)
    }

    #[test]
    fn a_container_and_an_entity_at_index_zero_under_one_parent_do_not_collide() {
        // Under "P": a kept child container at inline index 0, and a kept gateway entity at SOC index 0.
        let p = [c("P")];
        let child = [c("P"), c("Hab")];
        let gw = [c("P"), e("4b02b14a-dfae-b58f-c25f-701fde9b74b1")];
        let s0 = Step { kind: SegmentKind::Container, index: 0 };
        let ent0 = Step { kind: SegmentKind::Entity, index: 0 };
        let (k_gw, k_child, k_p) = ([s0, ent0], [s0, s0], [s0]);
        let frames: Vec<(&[Segment], &[Step])> = vec![(&gw, &k_gw), (&child, &k_child), (&p, &k_p)];
        let o = order(&frames).unwrap();
        // P first, then its container child, then its entity; both children's parent is P.
        assert_eq!(o, [(2, None), (1, Some(0)), (0, Some(0))]);
        // A container named like the entity's GUID is a different path; neither is the other's ancestor.
        let named = [c("P"), c("4b02b14a-dfae-b58f-c25f-701fde9b74b1"), c("X")];
        let s1 = Step { kind: SegmentKind::Container, index: 1 };
        let k_named = [s0, s1, s0];
        let frames: Vec<(&[Segment], &[Step])> = vec![(&p, &k_p), (&gw, &k_gw), (&named, &k_named)];
        let o = order(&frames).unwrap();
        assert_eq!(o, [(0, None), (2, Some(0)), (1, Some(0))]);
    }

    #[test]
    fn order_refuses_duplicates_and_mismatched_steps() {
        let p = [c("P")];
        let s0 = Step { kind: SegmentKind::Container, index: 0 };
        assert!(order(&[(&p, &[s0]), (&p, &[s0])]).is_err());
        // Two spellings of one gateway GUID resolve to one entity: refused, never ordered by the route.
        let (lo, up) = ([c("P"), e("4b02b14a")], [c("P"), e("4B02B14A")]);
        let k = [s0, Step { kind: SegmentKind::Entity, index: 0 }];
        assert!(order(&[(&p, &[s0]), (&lo, &k), (&up, &k)]).is_err());
        assert!(order(&[(&p, &[Step { kind: SegmentKind::Entity, index: 0 }])]).is_err());
        assert!(order(&[(&p, &[s0, s0])]).is_err());
    }

    #[test]
    fn selection_by_entity_name_inline_first() {
        let inline = [Some("A"), Some("B")];
        let manifest = [Some("C"), None];
        assert_eq!(select_container(&c("B"), &inline, &manifest).unwrap().index, 1);
        assert_eq!(select_container(&c("C"), &inline, &manifest).unwrap().index, 2);
        assert!(select_container(&c("D"), &inline, &manifest).is_err());
        assert!(select_container(&c("A"), &inline, &[Some("A")]).is_err());
        let mut occ = c("A");
        occ.occurrence = 1;
        assert!(select_container(&occ, &inline, &manifest).is_err());
        assert!(select_container(&e("A"), &inline, &manifest).is_err());
        assert_eq!(select_entity(&e("ABC"), &["x", "abc"]).unwrap(), Step { kind: SegmentKind::Entity, index: 1 });
        assert!(select_entity(&e("abc"), &["abc", "ABC"]).is_err());
    }

    #[test]
    fn a_rotated_unkept_container_composes_exactly() {
        // 90° about Cry x at Cry (10, 0, 0) m, then a child at Cry (0, 1, 0) m: Cry (10, 0, 1) m, pack (0, 10, 1) m.
        let wrap = Rigid::authored("10,0,0", "0.70710678,0.70710678,0,0").unwrap();
        let inner = Rigid::authored("0,1,0", "1,0,0,0").unwrap();
        let link = compose(&[wrap, inner]).unwrap();
        assert_eq!(link.t, [0, 10_000_000, 1_000_000]);
        assert_eq!(link.q, wrap.q.compose(inner.q));
        assert_eq!(compose(&[wrap]).unwrap(), wrap);
        assert!(compose(&[]).is_err());
    }
}

/// A placement's resting transform (WP-F8 §8, finding r12-3; Declared until F7's rest rule lands and replaces it if
/// different), in the environment's frame: the `Pad` pose's orientation, and the translation that puts the vehicle's gear
/// support points on the environment's `Deck` surface beneath them.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Resting {
    /// The vehicle root's translation in the environment's frame, micrometres.
    pub t_um: [i64; 3],
    /// The `Pad` pose's orientation (F4's canonical quaternion).
    pub q: Quat,
    /// The lowest gear support (its index among the vehicle's supports).
    pub lowest: usize,
}

/// A `Pad` pose's orientation: its basis columns (parts per million) as F4's canonical quaternion (Shepperd's method on
/// the normalised columns, then `Quat::normalise`).
pub fn pad_orientation(axes: &[[i32; 3]; 3]) -> Result<Quat, String> {
    let col = |j: usize| {
        let c = axes[j].map(f64::from);
        let n = (c[0] * c[0] + c[1] * c[1] + c[2] * c[2]).sqrt();
        if n == 0.0 { None } else { Some([c[0] / n, c[1] / n, c[2] / n]) }
    };
    let (Some(x), Some(y), Some(z)) = (col(0), col(1), col(2)) else { return Err("a pad axis is zero".into()) };
    // m[r][c]: column c is the image of basis vector c.
    let m = [[x[0], y[0], z[0]], [x[1], y[1], z[1]], [x[2], y[2], z[2]]];
    let tr = m[0][0] + m[1][1] + m[2][2];
    let q = if tr > 0.0 {
        let s = (tr + 1.0).sqrt() * 2.0;
        [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s]
    } else if m[0][0] > m[1][1] && m[0][0] > m[2][2] {
        let s = (1.0 + m[0][0] - m[1][1] - m[2][2]).sqrt() * 2.0;
        [0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s]
    } else if m[1][1] > m[2][2] {
        let s = (1.0 + m[1][1] - m[0][0] - m[2][2]).sqrt() * 2.0;
        [(m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s]
    } else {
        let s = (1.0 + m[2][2] - m[0][0] - m[1][1]).sqrt() * 2.0;
        [(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s]
    };
    Quat::normalise(q).ok_or_else(|| "a degenerate pad basis".into())
}

/// The height (µm) of the first `Deck` surface of `env` a vertical ray meets going down at `(x, y)` (µm) from `z_top`
/// (µm): the highest rest triangle of a `Deck` object whose footprint holds the point, at or below `z_top`.
pub fn deck_below(env: &uc_pack::Pack, x: i64, y: i64, z_top: i64) -> Option<i64> {
    let (px, py) = (x as f64 / 1000.0, y as f64 / 1000.0);
    let mut best: Option<f64> = None;
    for o in env.objects.iter().filter(|o| o.layer == uc_pack::Layer::Deck) {
        for t in &o.triangles {
            let [a, b, c] = t.map(|p| p.map(f64::from));
            let d = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
            if d == 0.0 {
                continue; // vertical in plan: no surface under a ray
            }
            let u = ((px - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (py - a[1])) / d;
            let v = ((b[0] - a[0]) * (py - a[1]) - (px - a[0]) * (b[1] - a[1])) / d;
            if u < 0.0 || v < 0.0 || u + v > 1.0 {
                continue;
            }
            let z = a[2] + u * (b[2] - a[2]) + v * (c[2] - a[2]);
            if z * 1000.0 <= z_top as f64 && best.is_none_or(|b| z > b) {
                best = Some(z);
            }
        }
    }
    best.map(|z| (z * 1000.0).round() as i64)
}

/// The `Deck` object of `env` that encloses a point `(x, y, z)` (µm), by the surface crossings of the vertical through it
/// (review r2 of PR #107, finding 4): an object whose surfaces the line crosses an odd number of times above the point
/// and an odd number of times at or below it (each object's crossings counted by distinct height, so a hit on a shared
/// edge or vertex, or a coincident two-sided face, counts once; the winding is not used, as in the walkability test and
/// §5.2's parity ray, the packs' windings not being one-sided). An object the line leaves only upward — a roof skin, a
/// ceiling, a slab overhead — does not enclose. Returns the enclosing object with the highest nearest crossing above the
/// point (its top over the point, µm) and its index, or `None`.
pub fn deck_enclosing(env: &uc_pack::Pack, x: i64, y: i64, z: i64) -> Option<(i64, usize)> {
    use crate::lift::I384;
    // Crossing heights as exact rationals `num ÷ den` µm (`den > 0`), from the integer vertices in µm: sorted, deduplicated
    // and compared exactly, rounded only for the report (Astra r3 of PR #107, finding 14: two crossings under 1 µm apart
    // stay two).
    let w = |v: i128| I384::from_i128(v);
    let cmp = |a: &(I384, I384), b: &(I384, I384)| a.0.mul(b.1).cmp(&b.0.mul(a.1));
    let (px, py) = (i128::from(x), i128::from(y));
    let mut best: Option<(i64, usize)> = None;
    for (i, o) in env.objects.iter().enumerate().filter(|(_, o)| o.layer == uc_pack::Layer::Deck) {
        let mut heights: Vec<(I384, I384)> = Vec::new();
        for t in &o.triangles {
            let [a, b, c] = t.map(|p| p.map(|v| i128::from(v) * 1000));
            let d = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
            if d == 0 {
                continue;
            }
            let ud = (px - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (py - a[1]);
            let vd = (b[0] - a[0]) * (py - a[1]) - (px - a[0]) * (b[1] - a[1]);
            let s = d.signum();
            if ud * s < 0 || vd * s < 0 || (ud + vd) * s > d * s {
                continue;
            }
            let num = w(a[2]).mul(w(d)).add(w(ud).mul(w(b[2] - a[2]))).add(w(vd).mul(w(c[2] - a[2])));
            heights.push(if s < 0 { (num.neg(), w(-d)) } else { (num, w(d)) });
        }
        heights.sort_by(cmp);
        heights.dedup_by(|p, q| cmp(p, q).is_eq());
        let zq = (w(i128::from(z)), w(1));
        let at = heights.partition_point(|h| cmp(h, &zq).is_le());
        let (below, above) = (at, heights.len() - at);
        if below % 2 == 1 && above % 2 == 1 {
            // The nearest crossing above, rounded to the µm for the report.
            let (n, d) = heights[at];
            let top = (n.to_f64() / d.to_f64()).round() as i64;
            if best.is_none_or(|(s, _)| top > s) {
                best = Some((top, i));
            }
        }
    }
    best
}

/// [`Resting`] of a vehicle (`vehicle`: its contact section, whose `supports` are its gear points, mm) on the `Pad` pose
/// `pad` of an environment's contact section `env`: the pad's orientation; the lowest gear point (in the pad's frame,
/// ties by index) cast down from 1 m above the pad's origin onto the first `Deck` surface, the root translated so that
/// point lies 1 mm above it; every gear point then at most 2 mm below the `Deck` surface under it, and not inside a raised
/// `Deck` (enclosed by an object at any height, [`deck_enclosing`]: review r1 of PR #107, finding 5; r2, finding 4), else
/// refused by name.
pub fn resting(vehicle: &uc_pack::Pack, env: &uc_pack::Pack, pad: &str) -> Result<(Resting, Vec<i64>), String> {
    let pose = env
        .poses
        .iter()
        .find(|p| p.kind == uc_pack::PoseKind::Pad && p.id == pad)
        .ok_or_else(|| format!("no Pad pose {pad:?} in {}", env.frame))?;
    if vehicle.supports.is_empty() {
        return Err(format!("the vehicle {} has no gear supports", vehicle.frame));
    }
    let q = pad_orientation(&pose.initial.axes)?;
    let m = q.matrix();
    let um = |v: i32| i128::from(v) * 1000;
    let origin = pose.initial.origin.map(|v| i64::from(v) * 1000);
    // Each support rotated into the environment's axes (µm, F4's quantised matrix).
    let rotated: Vec<[i64; 3]> = vehicle.supports.iter().map(|s| m.rotate(s.point.map(um)).map(|v| v as i64)).collect();
    let lowest = (0..rotated.len()).min_by_key(|&i| (rotated[i][2], i)).expect("supports");
    let at = |i: usize| [origin[0] + rotated[i][0], origin[1] + rotated[i][1]];
    let [lx, ly] = at(lowest);
    let surface = deck_below(env, lx, ly, origin[2] + 1_000_000)
        .ok_or_else(|| format!("no Deck surface under the lowest gear point of {} at pad {pad}", vehicle.frame))?;
    let t_um = [origin[0], origin[1], surface + 1_000 - rotated[lowest][2]];
    let mut clearance = Vec::with_capacity(rotated.len());
    for (i, r) in rotated.iter().enumerate() {
        let [x, y] = at(i);
        let z = t_um[2] + r[2];
        // Buried (review r1 of PR #107, finding 5; r2, finding 4): inside a `Deck` object by its surface crossings
        // ([`deck_enclosing`]), however deep and however high its top; a hangar roof over the gear does not enclose it.
        if let Some((s, o)) = deck_enclosing(env, x, y, z)
            && s - z > 2_000
        {
            return Err(format!(
                "gear point {} ({}) of {} is buried {} µm in the raised Deck {} at pad {pad} (at most 2 mm)",
                i, vehicle.supports[i].id, vehicle.frame, s - z, env.objects[o].id
            ));
        }
        let below = deck_below(env, x, y, z + 1_000_000);
        let c = below.map_or(i64::MAX, |s| z - s);
        if c < -2_000 {
            return Err(format!(
                "gear point {} ({}) of {} lies {} µm below the Deck surface at pad {pad} (at most 2 mm)",
                i, vehicle.supports[i].id, vehicle.frame, -c
            ));
        }
        clearance.push(c);
    }
    Ok((Resting { t_um, q, lowest }, clearance))
}
