//! WP-F8 §4.5's broad phase: static bounding-volume hierarchies built once at session creation, outcome-neutral.
//!
//! - **Partition first** (finding r6-6): every `Deck` and `Hull` object of a contact section goes to exactly one tree by
//!   carriage ownership before any aperture endpoint is inserted — a carriage's objects to that carriage's tree, every
//!   other object to the section's tree; `Grid` objects have their own tree. Both endpoints of an aperture-bound object
//!   are inserted, each triangle tagged with its endpoint; a query filters them by the aperture's collision.
//! - **Nodes** (32 bytes) hold integer AABBs in millimetres (`i32`: every admitted section fits, §3.4), and leaves 4-byte
//!   triangle ordinals in the section's key order, decoded through one table per section (with a block index). A node
//!   over more than 8 triangles splits at the median of its triangles ordered by the integer centroid (the vertex sum)
//!   along its longest axis (ties to the lower axis), then by key, so every leaf holds 4 to 8 triangles; an empty
//!   partition has no tree.
//! - A query returns every triangle whose AABB meets the query box, in `(object, endpoint, triangle)` order, so the
//!   traversal order never reaches an outcome. Degenerate triangles (zero integer normal) are dropped at load.
use uc_pack::{Layer, Pack, Triangle};

/// A triangle's key: `(object, endpoint, triangle)`, the canonical order everywhere.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub struct Key {
    pub object: u32,
    /// 0 the rest triangles, 1 the open triangles.
    pub endpoint: u8,
    pub triangle: u32,
}

/// An integer AABB, mm.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Aabb {
    pub lo: [i32; 3],
    pub hi: [i32; 3],
}
impl Aabb {
    pub const EMPTY: Aabb = Aabb { lo: [i32::MAX; 3], hi: [i32::MIN; 3] };
    pub fn of(t: &Triangle) -> Aabb {
        let mut b = Aabb::EMPTY;
        for p in t {
            b.grow(*p);
        }
        b
    }
    pub fn grow(&mut self, p: [i32; 3]) {
        for k in 0..3 {
            self.lo[k] = self.lo[k].min(p[k]);
            self.hi[k] = self.hi[k].max(p[k]);
        }
    }
    pub fn union(&mut self, o: &Aabb) {
        for k in 0..3 {
            self.lo[k] = self.lo[k].min(o.lo[k]);
            self.hi[k] = self.hi[k].max(o.hi[k]);
        }
    }
    /// Whether it meets the closed box `[lo, hi]` given in millimetres (`i64`).
    pub fn meets(&self, lo: [i64; 3], hi: [i64; 3]) -> bool {
        (0..3).all(|k| i64::from(self.lo[k]) <= hi[k] && lo[k] <= i64::from(self.hi[k]))
    }
}

/// Whether a triangle is degenerate (its exact integer normal is zero).
pub fn degenerate(t: &Triangle) -> bool {
    let d = |k: usize, i: usize| i128::from(t[k][i]) - i128::from(t[0][i]);
    let (u, v) = ([d(1, 0), d(1, 1), d(1, 2)], [d(2, 0), d(2, 1), d(2, 2)]);
    u[1] * v[2] == u[2] * v[1] && u[2] * v[0] == u[0] * v[2] && u[0] * v[1] == u[1] * v[0]
}

/// A triangle of a pack by key.
pub fn triangle(pack: &Pack, k: Key) -> &Triangle {
    let o = &pack.objects[k.object as usize];
    if k.endpoint == 0 {
        &o.triangles[k.triangle as usize]
    } else {
        &o.open_triangles.as_ref().expect("an open key names open triangles")[k.triangle as usize]
    }
}

/// A section's triangle ordinals (§4.5: the index stores a 4-byte index per triangle; review of PR #107, Kimi finding
/// 7): every triangle of the section, both endpoints, in key order, numbered from 0 — so ordinal order is key order —
/// with `base[2 o + e]` the first ordinal of object `o`'s endpoint `e` and a last entry the total, and per block of
/// [`BLOCK`] ordinals the entry its first ordinal falls in, so a decode scans a few entries. One per forest, shared by
/// its trees.
#[derive(Clone, Debug, Default)]
pub struct Ordinals {
    base: Vec<u32>,
    block: Vec<u32>,
}
/// Ordinals per decode block (a power of two): 16, a quarter of a byte per triangle.
const BLOCK: u32 = 16;
impl Ordinals {
    pub fn of(pack: &Pack) -> Ordinals {
        let mut base = Vec::with_capacity(2 * pack.objects.len() + 1);
        let mut next = 0u32;
        for o in &pack.objects {
            base.push(next);
            next += o.triangles.len() as u32;
            base.push(next);
            next += o.open_triangles.as_ref().map_or(0, |t| t.len()) as u32;
        }
        base.push(next);
        let mut block = Vec::with_capacity(next.div_ceil(BLOCK) as usize);
        let mut at = 0usize;
        for b in 0..next.div_ceil(BLOCK) {
            while base[at + 1] <= b * BLOCK {
                at += 1;
            }
            block.push(at as u32);
        }
        Ordinals { base, block }
    }
    fn ordinal(&self, k: Key) -> u32 {
        self.base[2 * k.object as usize + usize::from(k.endpoint)] + k.triangle
    }
    /// The key of an ordinal: the entry it falls in (empty object endpoints share the next one's start).
    fn key(&self, ord: u32) -> Key {
        let mut at = self.block[(ord / BLOCK) as usize] as usize;
        while self.base[at + 1] <= ord {
            at += 1;
        }
        Key { object: (at / 2) as u32, endpoint: (at % 2) as u8, triangle: ord - self.base[at] }
    }
    /// The table's bytes.
    pub fn bytes(&self) -> usize {
        (self.base.capacity() + self.block.capacity()) * std::mem::size_of::<u32>()
    }
}

#[derive(Clone, Debug)]
struct Node {
    bounds: Aabb,
    /// Leaf: `count > 0`, ordinals `first .. first + count`; inner: children `first` and `first + 1`.
    first: u32,
    count: u32,
}

/// One tree over a set of triangles: its nodes and, per leaf, the triangles' ordinals (4 bytes each).
#[derive(Clone, Debug, Default)]
pub struct Tree {
    nodes: Vec<Node>,
    ords: Vec<u32>,
    ordinals: std::sync::Arc<Ordinals>,
}

impl Tree {
    /// Build over `items` (each a key and its triangle's AABB and integer centroid) of the section `ordinals` numbers.
    pub fn build(mut items: Vec<(Key, Aabb, [i64; 3])>, ordinals: std::sync::Arc<Ordinals>) -> Tree {
        let mut tree = Tree { ordinals, ..Tree::default() };
        if items.is_empty() {
            return tree;
        }
        items.sort_by_key(|(k, _, _)| *k);
        tree.nodes.push(Node { bounds: Aabb::EMPTY, first: 0, count: 0 });
        let mut stack = vec![(0usize, items)];
        while let Some((at, mut part)) = stack.pop() {
            let mut b = Aabb::EMPTY;
            for (_, a, _) in &part {
                b.union(a);
            }
            tree.nodes[at].bounds = b;
            if part.len() <= 8 {
                tree.nodes[at].first = tree.ords.len() as u32;
                tree.nodes[at].count = part.len() as u32;
                for (k, _, _) in part {
                    tree.ords.push(tree.ordinals.ordinal(k));
                }
                continue;
            }
            let ext: Vec<i64> = (0..3).map(|k| i64::from(b.hi[k]) - i64::from(b.lo[k])).collect();
            let axis = (0..3).fold(0, |best, k| if ext[k] > ext[best] { k } else { best });
            part.sort_by(|x, y| x.2[axis].cmp(&y.2[axis]).then(x.0.cmp(&y.0)));
            let right = part.split_off(part.len() / 2);
            let first = tree.nodes.len();
            tree.nodes.push(Node { bounds: Aabb::EMPTY, first: 0, count: 0 });
            tree.nodes.push(Node { bounds: Aabb::EMPTY, first: 0, count: 0 });
            tree.nodes[at].first = first as u32;
            stack.push((first + 1, right));
            stack.push((first, part));
        }
        tree.nodes.shrink_to_fit();
        tree.ords.shrink_to_fit();
        tree
    }
    pub fn is_empty(&self) -> bool {
        self.ords.is_empty()
    }
    pub fn len(&self) -> usize {
        self.ords.len()
    }
    /// The root's bounds, if the tree is not empty.
    pub fn root(&self) -> Option<Aabb> {
        self.nodes.first().map(|n| n.bounds)
    }
    /// Every key whose triangle's AABB meets `[lo, hi]` (mm), appended to `out` (unsorted); `pack` is the section the
    /// tree was built over (a leaf's triangles are tested from their vertices, so the index stores no box per triangle).
    pub fn query(&self, pack: &Pack, lo: [i64; 3], hi: [i64; 3], out: &mut Vec<Key>) {
        if self.nodes.is_empty() {
            return;
        }
        // The traversal stack on the stack (the cost pass): the median split halves a part at every level, so a path is
        // at most 33 nodes deep for any `u32` count of triangles and the stack holds at most one pending sibling a level.
        let mut stack = [0u32; 64];
        let mut top = 1usize;
        while top > 0 {
            top -= 1;
            let n = &self.nodes[stack[top] as usize];
            if !n.bounds.meets(lo, hi) {
                continue;
            }
            if n.count > 0 {
                for j in n.first..n.first + n.count {
                    let k = self.ordinals.key(self.ords[j as usize]);
                    if Aabb::of(triangle(pack, k)).meets(lo, hi) {
                        out.push(k);
                    }
                }
            } else {
                stack[top] = n.first + 1;
                stack[top + 1] = n.first;
                top += 2;
            }
        }
    }
    /// The bytes the tree's own storage takes, as allocated: its nodes (32 bytes each) and its 4-byte ordinals (§4.5's
    /// bound: at most `20 m + 32`); the shared ordinal table is the forest's.
    pub fn bytes(&self) -> usize {
        self.nodes.capacity() * std::mem::size_of::<Node>() + self.ords.capacity() * std::mem::size_of::<u32>()
    }
    /// A digest of the built tree (nodes and keys in order): the cross-target build witness (§9.3).
    pub fn digest(&self) -> [u8; 32] {
        let mut h = blake3::Hasher::new();
        for n in &self.nodes {
            for v in n.bounds.lo.iter().chain(&n.bounds.hi) {
                h.update(&v.to_le_bytes());
            }
            h.update(&n.first.to_le_bytes());
            h.update(&n.count.to_le_bytes());
        }
        for &o in &self.ords {
            let k = self.ordinals.key(o);
            h.update(&k.object.to_le_bytes());
            h.update(&[k.endpoint]);
            h.update(&k.triangle.to_le_bytes());
        }
        *h.finalize().as_bytes()
    }
}

/// One contact section's forest: the section's tree, the grid tree and one tree per carriage.
#[derive(Clone, Debug, Default)]
pub struct Forest {
    pub section: Tree,
    pub grid: Tree,
    pub carriages: Vec<Tree>,
    /// The section's triangle ordinals, shared by its trees.
    pub ordinals: std::sync::Arc<Ordinals>,
}

impl Forest {
    /// Partition then build (§4.5): `carriage_of` gives each object's lift (none for an environment).
    pub fn build(pack: &Pack, carriage_of: &[Option<u32>], lifts: usize) -> Forest {
        let mut section = Vec::new();
        let mut grid = Vec::new();
        let mut carriages: Vec<Vec<(Key, Aabb, [i64; 3])>> = vec![Vec::new(); lifts];
        for (oi, o) in pack.objects.iter().enumerate() {
            let ends = std::iter::once((0u8, &o.triangles)).chain(o.open_triangles.iter().map(|t| (1u8, t)));
            for (endpoint, tris) in ends {
                for (ti, t) in tris.iter().enumerate() {
                    if degenerate(t) {
                        continue;
                    }
                    let key = Key { object: oi as u32, endpoint, triangle: ti as u32 };
                    let c = [0, 1, 2].map(|k| t.iter().map(|p| i64::from(p[k])).sum::<i64>());
                    let item = (key, Aabb::of(t), c);
                    match (o.layer, carriage_of.get(oi).copied().flatten()) {
                        (Layer::Grid, _) => grid.push(item),
                        (_, Some(l)) => carriages[l as usize].push(item),
                        (_, None) => section.push(item),
                    }
                }
            }
        }
        let ordinals = std::sync::Arc::new(Ordinals::of(pack));
        Forest {
            section: Tree::build(section, ordinals.clone()),
            grid: Tree::build(grid, ordinals.clone()),
            carriages: carriages.into_iter().map(|c| Tree::build(c, ordinals.clone())).collect(),
            ordinals,
        }
    }
    /// The bytes the forest takes, as allocated: every tree's nodes and ordinals and the section's ordinal table (review
    /// of PR #107, Kimi finding 7: the keys had been charged 4 bytes while stored in 12).
    pub fn bytes(&self) -> usize {
        self.section.bytes() + self.grid.bytes() + self.carriages.iter().map(Tree::bytes).sum::<usize>() + self.ordinals.bytes()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Every query of a tree against a brute-force scan (§4.5's broad-phase test), on a random section.
    #[test]
    fn queries_equal_a_brute_force_scan() {
        let mut seed = 0x1234_5678_9abc_def0u64;
        let mut next = || {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            (seed % 20_001) as i32 - 10_000
        };
        let tris: Vec<Triangle> = (0..500)
            .map(|_| {
                let a = [next(), next(), next()];
                [a, [a[0] + next() / 20, a[1] + next() / 20, a[2]], [a[0], a[1] + next() / 20, a[2] + next() / 20]]
            })
            .collect();
        let items: Vec<_> = tris
            .iter()
            .enumerate()
            .filter(|(_, t)| !degenerate(t))
            .map(|(i, t)| {
                let c = [0, 1, 2].map(|k| t.iter().map(|p| i64::from(p[k])).sum::<i64>());
                (Key { object: 0, endpoint: 0, triangle: i as u32 }, Aabb::of(t), c)
            })
            .collect();
        let pack = Pack {
            frame: "f".into(),
            objects: vec![uc_pack::Object { id: "o".into(), layer: Layer::Deck, triangles: tris.clone(), aperture: None, open_triangles: None }],
            apertures: vec![],
            poses: vec![],
            supports: vec![],
        };
        let tree = Tree::build(items.clone(), std::sync::Arc::new(Ordinals::of(&pack)));
        assert!(tree.bytes() <= 20 * items.len() + 32);
        for _ in 0..200 {
            let lo = [next() as i64, next() as i64, next() as i64];
            let hi = [lo[0] + 2_000, lo[1] + 3_000, lo[2] + 1_000];
            let mut got = Vec::new();
            tree.query(&pack, lo, hi, &mut got);
            got.sort();
            let want: Vec<Key> = items.iter().filter(|(_, a, _)| a.meets(lo, hi)).map(|(k, _, _)| *k).collect();
            assert_eq!(got, want);
        }
    }

    /// Sparse partitions and the forest bound (finding r10-9): trees over 0, 1, 2, 3, 8 and 9 triangles against brute
    /// force at every query box of a grid over their extent; an empty partition has no tree, takes no bytes and answers
    /// nothing; each tree's bytes at most `20 m + 32`.
    #[test]
    fn sparse_partitions_against_brute_force() {
        for m in [0usize, 1, 2, 3, 8, 9] {
            let tris: Vec<Triangle> = (0..m as i32)
                .map(|i| {
                    let (x, y) = ((i % 3) * 1_000, (i / 3) * 1_000);
                    [[x, y, i * 10], [x + 600, y, i * 10], [x, y + 600, i * 10 + 300]]
                })
                .collect();
            let items: Vec<_> = tris
                .iter()
                .enumerate()
                .map(|(i, t)| {
                    let c = [0, 1, 2].map(|k| t.iter().map(|p| i64::from(p[k])).sum::<i64>());
                    (Key { object: 0, endpoint: 0, triangle: i as u32 }, Aabb::of(t), c)
                })
                .collect();
            let pack = Pack {
                frame: "f".into(),
                objects: vec![uc_pack::Object { id: "o".into(), layer: Layer::Deck, triangles: tris, aperture: None, open_triangles: None }],
                apertures: vec![],
                poses: vec![],
                supports: vec![],
            };
            let tree = Tree::build(items.clone(), std::sync::Arc::new(Ordinals::of(&pack)));
            assert_eq!(tree.is_empty(), m == 0);
            assert!(tree.bytes() <= 20 * m + 32, "{m} triangles: {} bytes", tree.bytes());
            if m == 0 {
                assert_eq!(tree.bytes(), 0);
            }
            for x in (-500..3_000).step_by(250) {
                for y in (-500..3_000).step_by(250) {
                    for z in [-100i64, 0, 45, 200, 400] {
                        let (lo, hi) = ([x, y, z], [x + 300, y + 200, z + 50]);
                        let mut got = Vec::new();
                        tree.query(&pack, lo, hi, &mut got);
                        got.sort();
                        let want: Vec<Key> = items.iter().filter(|(_, a, _)| a.meets(lo, hi)).map(|(k, _, _)| *k).collect();
                        assert_eq!(got, want, "{m} triangles, box {lo:?}..{hi:?}");
                    }
                }
            }
        }
    }

    /// Review of PR #107 (Kimi, finding 7): the bytes are the storage as allocated — 32-byte nodes and 4-byte ordinals
    /// (a `Key` is 12 bytes, so the index stores ordinals, decoded through the section's table) — and every tree over
    /// `m` triangles, 1 to 300 (each split into leaves of 4 to 8, the worst at `9 · 2ᵏ`: leaves of 4 and 5), takes at most
    /// `20 m + 32` with its one-object table; Kimi's 20 triangles take 7 nodes and 304 bytes (464 with 12-byte keys). The
    /// ordinals decode to the keys, empty objects and endpoints skipped.
    #[test]
    fn the_bytes_are_the_storage() {
        assert_eq!((std::mem::size_of::<Node>(), std::mem::size_of::<Key>()), (32, 12));
        for m in 1..=300usize {
            let tris: Vec<Triangle> = (0..m as i32).map(|i| [[i * 100, 0, 0], [i * 100 + 50, 0, 0], [i * 100, 50, 10]]).collect();
            let items: Vec<_> = tris
                .iter()
                .enumerate()
                .map(|(i, t)| {
                    let c = [0, 1, 2].map(|k| t.iter().map(|p| i64::from(p[k])).sum::<i64>());
                    (Key { object: 0, endpoint: 0, triangle: i as u32 }, Aabb::of(t), c)
                })
                .collect();
            let pack = Pack {
                frame: "f".into(),
                objects: vec![uc_pack::Object { id: "o".into(), layer: Layer::Deck, triangles: tris, aperture: None, open_triangles: None }],
                apertures: vec![],
                poses: vec![],
                supports: vec![],
            };
            let ordinals = std::sync::Arc::new(Ordinals::of(&pack));
            let tree = Tree::build(items, ordinals.clone());
            assert_eq!(tree.bytes(), tree.nodes.len() * 32 + m * 4, "{m}: as allocated");
            assert!(tree.bytes() + ordinals.bytes() <= 20 * m + 32, "{m} triangles: {} + {} bytes", tree.bytes(), ordinals.bytes());
            if m == 20 {
                assert_eq!((tree.nodes.len(), tree.bytes()), (7, 304));
            }
        }
        // Decoding across empty objects and both endpoints.
        let t: Triangle = [[0, 0, 0], [1, 0, 0], [0, 1, 0]];
        let obj = |n: usize, open: Option<usize>| uc_pack::Object {
            id: "o".into(),
            layer: Layer::Deck,
            triangles: vec![t; n],
            aperture: None,
            open_triangles: open.map(|k| vec![t; k]),
        };
        let pack = Pack { frame: "f".into(), objects: vec![obj(0, None), obj(2, Some(3)), obj(0, Some(0)), obj(1, None)], apertures: vec![], poses: vec![], supports: vec![] };
        let o = Ordinals::of(&pack);
        let keys: Vec<Key> = (0..6).map(|i| o.key(i)).collect();
        let k = |object, endpoint, triangle| Key { object, endpoint, triangle };
        assert_eq!(keys, vec![k(1, 0, 0), k(1, 0, 1), k(1, 1, 0), k(1, 1, 1), k(1, 1, 2), k(3, 0, 0)]);
        assert!(keys.iter().enumerate().all(|(i, &key)| o.ordinal(key) == i as u32));
    }

    /// Astra r3 of PR #107, finding 19 (i34's amended bound): an object-heavy section — 4,000 objects of one triangle each
    /// — needs the decode table's allowance: the forest exceeds `20 N + 32 T` and stays within `20 N + 32 T + 8 (O + 1) +
    /// 4 ⌈N ÷ 16⌉`; every key still decodes to itself through a query.
    #[test]
    fn an_object_heavy_section_needs_the_table_allowance() {
        let objects: Vec<uc_pack::Object> = (0..4_000i32)
            .map(|i| {
                let (x, y) = ((i % 64) * 300, (i / 64) * 300);
                uc_pack::Object { id: format!("o{i}"), layer: Layer::Deck, triangles: vec![[[x, y, 0], [x + 200, y, 0], [x, y + 200, 50]]], aperture: None, open_triangles: None }
            })
            .collect();
        let (n, o) = (objects.len(), objects.len());
        let pack = Pack { frame: "f".into(), objects, apertures: vec![], poses: vec![], supports: vec![] };
        let forest = Forest::build(&pack, &[], 0);
        let plain = 20 * n + 32;
        let amended = plain + 8 * (o + 1) + 4 * n.div_ceil(16);
        assert!(forest.bytes() > plain && forest.bytes() <= amended, "{} bytes: 20 N + 32 T = {plain}, amended {amended}", forest.bytes());
        let mut keys = Vec::new();
        forest.section.query(&pack, [-1, -1, -1], [20_000, 20_000, 100], &mut keys);
        keys.sort();
        assert_eq!(keys, (0..4_000u32).map(|i| Key { object: i, endpoint: 0, triangle: 0 }).collect::<Vec<_>>());
    }
}
