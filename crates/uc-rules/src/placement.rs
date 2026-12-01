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
