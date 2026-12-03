//! WP-F8 §4.5's broad phase: static bounding-volume hierarchies built once at session creation, outcome-neutral.
//!
//! - **Partition first** (finding r6-6): every `Deck` and `Hull` object of a contact section goes to exactly one tree by
//!   carriage ownership before any aperture endpoint is inserted — a carriage's objects to that carriage's tree, every
//!   other object to the section's tree; `Grid` objects have their own tree. Both endpoints of an aperture-bound object
//!   are inserted, each triangle tagged with its endpoint; a query filters them by the aperture's collision.
//! - **Nodes** hold integer AABBs in millimetres (`i32`: every admitted section fits, §3.4). A node over more than 8
//!   triangles splits at the median of its triangles ordered by the integer centroid (the vertex sum) along its longest
//!   axis (ties to the lower axis), then by key, so every leaf holds 4 to 8 triangles; an empty partition has no tree.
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

#[derive(Clone, Debug)]
struct Node {
    bounds: Aabb,
    /// Leaf: `count > 0`, keys `first .. first + count`; inner: children `first` and `first + 1`.
    first: u32,
    count: u32,
}

/// One tree over a set of triangles.
#[derive(Clone, Debug, Default)]
pub struct Tree {
    nodes: Vec<Node>,
    keys: Vec<Key>,
}

impl Tree {
    /// Build over `items` (each a key and its triangle's AABB).
    pub fn build(mut items: Vec<(Key, Aabb, [i64; 3])>) -> Tree {
        let mut tree = Tree::default();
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
                tree.nodes[at].first = tree.keys.len() as u32;
                tree.nodes[at].count = part.len() as u32;
                for (k, _, _) in part {
                    tree.keys.push(k);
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
        tree
    }
    pub fn is_empty(&self) -> bool {
        self.keys.is_empty()
    }
    pub fn len(&self) -> usize {
        self.keys.len()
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
        let mut stack = vec![0usize];
        while let Some(i) = stack.pop() {
            let n = &self.nodes[i];
            if !n.bounds.meets(lo, hi) {
                continue;
            }
            if n.count > 0 {
                for j in n.first..n.first + n.count {
                    if Aabb::of(triangle(pack, self.keys[j as usize])).meets(lo, hi) {
                        out.push(self.keys[j as usize]);
                    }
                }
            } else {
                stack.push(n.first as usize + 1);
                stack.push(n.first as usize);
            }
        }
    }
    /// The bytes the tree takes (§4.5's memory bound: at most `20 m + 32`).
    pub fn bytes(&self) -> usize {
        if self.keys.is_empty() { 0 } else { self.nodes.len() * 32 + self.keys.len() * 4 }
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
        for k in &self.keys {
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
        Forest {
            section: Tree::build(section),
            grid: Tree::build(grid),
            carriages: carriages.into_iter().map(Tree::build).collect(),
        }
    }
    pub fn bytes(&self) -> usize {
        self.section.bytes() + self.grid.bytes() + self.carriages.iter().map(Tree::bytes).sum::<usize>()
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
        let tree = Tree::build(items.clone());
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
            let tree = Tree::build(items.clone());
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
}
