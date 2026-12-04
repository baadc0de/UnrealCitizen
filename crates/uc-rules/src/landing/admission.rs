//! WP-F7 §3.3 and §15: the environment boxes, the clusters and the Phase 1 admission bounds that make the contact set
//! and membership of PR 2 sound, computed once at session creation from the bundle and its content frames.
//! - **Environment boxes**: each environment section's integer AABB (mm) over every triangle of every layer, both
//!   aperture endpoints; an environment with no triangles has the **empty** box ([`None`]): it meets nothing and takes
//!   no admission check (review r10, finding 6).
//! - **Clusters**: a frame's anchor `A(F)` is its nearest ancestor-or-self that is a body frame or the root; the cluster
//!   of `A` is every environment frame whose anchor is `A`. Every link inside a cluster is a static content link.
//! - **The bundle's contact figures**: `R_max`, the largest contact-body reach (a hull box's `⌈‖c‖ + ‖h‖⌉ + 1`, a gear
//!   box's `⌈‖gᵢ‖⌉ + 1`; 0 when no ship contributes a box), and `B_max`, the largest contact band
//!   `(max − target) + G_rest + E_ray` (0 without gears).
//! - **Depth admission** (§3.3 (a)): `S = ⌈√3 · V_c ÷ 60⌉ + B_max + R_max + C + Q + 2 mm + ⌈E_B⌉`. Every non-empty
//!   environment box of a body's cluster lies, corner by corner carried into the body's frame, within `r_B − S` of its
//!   centre; every non-empty box of the cluster the body sits in (its parent's anchor) lies farther than `r_B + h + S`.
//!   An environment below another body is counted by that body's grid sphere (a nested body's sphere within `r_B − S`,
//!   a sibling body's sphere farther than `r_B + h + S`). Exact: per axis first, then `u128` squares.
//! - **Static carry charges** (§3.3 rule 3): for every frame `F` and every environment `E′` of one cluster, `S_W(F, E′)`
//!   = Σ over the rotated links of the path of the position part `3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1` (not for a coordinate half
//!   turn) and the attitude part `⌈R_s ÷ 2²⁶⌉ + 1`, `‖d‖₁` the largest over the eight corners of `E′`'s box grown by
//!   `W = 2²² mm + R_max`, in s-units in the link's child frame; admitted at most 2²⁰ s-units.
//! - **Cluster coordinates**: every environment box carried into every frame of its cluster lies within ±2⁶² mm.
//! - **Body boundary round trip** (§3.3 (a′)): for every body `B` and proper ancestor `X`, `ε(X, B)` = Σ over the links
//!   from `X` down to `B` (its own spinning link included, exact-lattice links 0) of `3 · ⌈‖d‖₁ ÷ 2³¹⌉ + 1`, `‖d‖₁`
//!   over `B`'s centre in the link's child frame ± `√3 · (r_B + h)`; admitted when `2 · maxₓ ε(X, B) ≤ h ÷ 2`.
//!
//! Positions carried between frames use F4's link arithmetic (`Mat::rotate`, `rotate_t`, half away); a carry the range
//! refuses refuses the bundle (its coordinates would lie beyond the ±2⁶² mm bound).
use super::section::landing_of;
use crate::content::ContentFrame;
use crate::environment::EXIT_MARGIN_UM;
use crate::flight::Quat;
use crate::flight::num::ceil_sqrt;
use crate::hull::{C as HULL_C, Q as HULL_Q};
use crate::position::{self, Exact, PER_MM};
use crate::registry::ROOT;
use std::collections::BTreeMap;
use uc_pack::{Bundle, Pack};

/// The rest offset's allowance `G_rest`, mm (WP-F7 §4, Declared): part of the contact band.
pub const G_REST_MM: i64 = 5;
/// The ray's allowance `E_ray`, mm (WP-F7 §6.2, Declared): part of the contact band.
pub const E_RAY_MM: i64 = 4;
/// The velocity clamp `V_c`, mm/s (WP-F7 §3.3, Declared; applied at stage 4 from PR 2).
pub const V_C_MM_S: i64 = 1 << 24;
/// The domain's base `2²²` mm of `W = 2²² mm + R_max` (§3.3 rule 2).
pub const W_BASE_MM: i64 = 1 << 22;
/// The static carry charge's admitted maximum, s-units (2²⁰: 0.291 mm).
pub const S_W_MAX: u128 = 1 << 20;
/// Every environment box within ±2⁶² mm of every frame of its cluster.
pub const CLUSTER_COORDINATE_MAX_MM: i128 = 1 << 62;

/// An environment's box, mm (inclusive corners).
pub type Aabb = ([i64; 3], [i64; 3]);

/// §3.3: an environment section's box over every triangle of every layer, both aperture endpoints; `None` when empty.
pub fn environment_box(pack: &Pack) -> Option<Aabb> {
    let mut b: Option<Aabb> = None;
    for o in &pack.objects {
        for t in o.triangles.iter().chain(o.open_triangles.iter().flatten()) {
            for p in t {
                let p = p.map(i64::from);
                let (lo, hi) = b.get_or_insert((p, p));
                for k in 0..3 {
                    lo[k] = lo[k].min(p[k]);
                    hi[k] = hi[k].max(p[k]);
                }
            }
        }
    }
    b
}

/// A link's action on the lattice: the identity and a coordinate half turn (one component ±2³⁰) carry positions
/// exactly; everything else is a general rotation.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LinkAction {
    Identity,
    HalfTurn,
    General,
}
pub fn link_action(q: Quat) -> LinkAction {
    let one = crate::flight::rotation::ONE as i32;
    match q.0 {
        [0, 0, 0, w] if w == one => LinkAction::Identity,
        c if c.iter().filter(|&&v| v != 0).count() == 1 && c.iter().any(|&v| v.abs() == one) => LinkAction::HalfTurn,
        _ => LinkAction::General,
    }
}
/// F5's per-link position bound, s-units: `3 · ⌈l₁ ÷ 2³¹⌉ + 1`.
pub fn position_charge(l1: u128) -> u128 {
    3 * l1.div_ceil(1 << 31) + 1
}
/// The attitude part of the carry error, s-units: `⌈R_s ÷ 2²⁶⌉ + 1`, `R_s` a reach in s-units.
pub fn attitude_charge(reach_mm: i64) -> u128 {
    (reach_mm.max(0) as u128 * PER_MM as u128).div_ceil(1 << 26) + 1
}
fn l1(p: Exact) -> u128 {
    p.iter().map(|c| c.unsigned_abs()).sum()
}
fn mm_up(s: u128) -> i128 {
    s.div_ceil(PER_MM as u128) as i128
}

/// The frame tree of a bundle's content frames (the root, id 0, has no link).
pub struct Tree<'a> {
    by_id: BTreeMap<u32, &'a ContentFrame>,
}
impl<'a> Tree<'a> {
    pub fn new(frames: &'a [ContentFrame]) -> Self {
        Tree { by_id: frames.iter().map(|f| (f.id, f)).collect() }
    }
    pub fn frame(&self, id: u32) -> Option<&'a ContentFrame> {
        self.by_id.get(&id).copied()
    }
    pub fn parent(&self, id: u32) -> Option<u32> {
        self.frame(id).map(|f| f.parent)
    }
    /// `id`, its parent, …, the root.
    pub fn chain(&self, id: u32) -> Vec<u32> {
        let mut out = vec![id];
        let mut f = id;
        while let Some(p) = self.parent(f) {
            out.push(p);
            f = p;
        }
        out
    }
    pub fn lca(&self, a: u32, b: u32) -> u32 {
        let ca = self.chain(a);
        self.chain(b).into_iter().find(|f| ca.contains(f)).unwrap_or(ROOT)
    }
    /// Whether `id` is a body frame.
    pub fn is_body(&self, id: u32) -> bool {
        self.frame(id).is_some_and(|f| f.body.is_some())
    }
    /// `A(F)`: the nearest ancestor-or-self of `id` that is a body frame or the root.
    pub fn anchor(&self, id: u32) -> u32 {
        self.chain(id).into_iter().find(|&f| f == ROOT || self.is_body(f)).unwrap_or(ROOT)
    }
    /// The link of frame `id` (to its parent) for a static carry: its orientation, and its action (a spinning body is
    /// general whatever its epoch orientation).
    fn action(&self, id: u32) -> LinkAction {
        let f = self.frame(id).expect("a content frame");
        if f.body.is_some_and(|b| b.period_ms != 0) { LinkAction::General } else { link_action(f.orientation) }
    }
    /// A position in frame `id` carried into its parent (F4's link arithmetic, static: a body at its epoch).
    pub fn up(&self, id: u32, p: Exact) -> Result<Exact, String> {
        let f = self.frame(id).expect("a content frame");
        position::add(f.translation(), f.orientation.matrix().rotate(p))
            .ok_or_else(|| format!("a position carried from frame {id} into frame {} leaves the admitted range", f.parent))
    }
    /// A position in the parent of frame `id` carried into frame `id`.
    pub fn down(&self, id: u32, p: Exact) -> Result<Exact, String> {
        let f = self.frame(id).expect("a content frame");
        let d = position::sub(p, f.translation())
            .ok_or_else(|| format!("a position carried from frame {} into frame {id} leaves the admitted range", f.parent))?;
        Ok(f.orientation.matrix().rotate_t(d))
    }
    /// `p` (in `from`) carried to `to` along the tree path, with the coordinates it takes in each frame whose link the
    /// path crosses (that link's child frame), in path order.
    pub fn carry(&self, from: u32, to: u32, p: Exact) -> Result<(Exact, Vec<(u32, Exact)>), String> {
        let lca = self.lca(from, to);
        let mut at = p;
        let mut links = Vec::new();
        let mut f = from;
        while f != lca {
            links.push((f, at));
            at = self.up(f, at)?;
            f = self.parent(f).expect("below the lca");
        }
        let mut down: Vec<u32> = self.chain(to).into_iter().take_while(|&x| x != lca).collect();
        down.reverse();
        for y in down {
            at = self.down(y, at)?;
            links.push((y, at));
        }
        Ok((at, links))
    }
    /// `p` carried with a running error bound (WP-F7 §3.5's `locate`, position only): at every link not of exact
    /// lattice action, `e += 3 · ⌈(‖d‖₁ + e) ÷ 2³¹⌉ + 1`, `d` the computed position in that link's child frame.
    pub fn locate(&self, from: u32, to: u32, p: Exact) -> Result<(Exact, u128), String> {
        let (at, links) = self.carry(from, to, p)?;
        let mut e = 0u128;
        for (x, d) in links {
            if self.action(x) == LinkAction::General {
                e += position_charge(l1(d) + e);
            }
        }
        Ok((at, e))
    }
}

/// The bundle's contact figures (§3.3, §5.1): `R_max` and `B_max`, mm.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ShipFigures {
    pub r_max_mm: i64,
    pub b_max_mm: i64,
}
/// `R_max` over every vehicle's hull box and gear boxes, and `B_max` over every sprung gear's band. A gear box counts
/// whatever the landing-gear aperture's state (conservative: a larger reach only tightens the bounds).
pub fn ship_figures(bundle: &Bundle) -> ShipFigures {
    let mut out = ShipFigures::default();
    for s in &bundle.sections {
        let uc_pack::Body::Vehicle(p) = &s.body else { continue };
        if let Some((c, h)) = crate::contact::hull_box(p) {
            out.r_max_mm = out.r_max_mm.max(exact_reach_mm(c.map(i64::from), h.map(i64::from)));
        }
        let landing = landing_of(bundle, &s.id);
        let sprung = landing.map_or(0, |l| l.n());
        for support in p.supports.iter().take(sprung) {
            let sq: u128 = support.point.iter().map(|&c| (i128::from(c) * i128::from(c)) as u128).sum();
            out.r_max_mm = out.r_max_mm.max(ceil_sqrt(sq) as i64 + 1);
        }
        if let Some(l) = landing {
            for (_, spring) in l.sprung() {
                out.b_max_mm = out.b_max_mm.max(spring.lengths_mm[2] - spring.lengths_mm[1] + G_REST_MM + E_RAY_MM);
            }
        }
    }
    out
}
/// A hull box's reach, `⌈‖c‖ + ‖h‖⌉ + 1` mm, decided exactly (review r3 of PR #111, finding 1: F4's binary64 reach can
/// round a sum just above an integer down onto it). For `k ≥ 0`, `k ≥ ‖c‖ + ‖h‖` exactly when `d = k² − a − b ≥ 0` and
/// `d² ≥ 4ab`, `a = ‖c‖²`, `b = ‖h‖²` (squaring `k² ≥ a + b + 2√(ab)`; review r4: the earlier form omitted `k ≥ ‖h‖` and
/// passed every `k` for a centred hull). The components are within F8's vehicle extent (2¹⁸ mm), so every term fits
/// `i128` (`d² < 2¹²⁰`). F4's own contact reach (`HullBox::reach`) is unchanged.
pub fn exact_reach_mm(c: [i64; 3], h: [i64; 3]) -> i64 {
    let sq = |v: [i64; 3]| v.iter().map(|&x| i128::from(x) * i128::from(x)).sum::<i128>();
    let (a, b) = (sq(c), sq(h));
    let fits = |k: i128| {
        let d = k * k - a - b;
        d >= 0 && d * d >= 4 * a * b
    };
    let mut k = (ceil_sqrt(a as u128) + ceil_sqrt(b as u128)) as i128;
    debug_assert!(fits(k));
    while k > 0 && fits(k - 1) {
        k -= 1;
    }
    k as i64 + 1
}
/// `⌈√3 · V_c ÷ 60⌉` mm: one tick's largest displacement under the clamp (484,317 mm).
pub fn tick_reach_mm() -> i64 {
    // The least k with (60 k)² ≥ 3 · V_c².
    let v = i128::from(V_C_MM_S);
    let k = (ceil_sqrt((3 * v * v) as u128) as i128 + 59) / 60;
    debug_assert!((60 * k) * (60 * k) >= 3 * v * v && (60 * (k - 1)) * (60 * (k - 1)) < 3 * v * v);
    k as i64
}
impl ShipFigures {
    /// `S` without the carry term: `⌈√3 · V_c ÷ 60⌉ + B_max + R_max + C + Q + 2` mm.
    pub fn s_base_mm(&self) -> i64 {
        tick_reach_mm() + self.b_max_mm + self.r_max_mm + HULL_C as i64 + HULL_Q as i64 + 2
    }
    /// `W = 2²² mm + R_max`.
    pub fn w_mm(&self) -> i64 {
        W_BASE_MM + self.r_max_mm
    }
}

/// One depth-admission line of a body (§3.3 (a)), for the witness.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Depth {
    pub body: u32,
    /// `r_B − |farthest inside corner|`, mm (rounded down): the inner margin before `S`; `None` without inside boxes.
    pub inner_mm: Option<i128>,
    /// The nearest outside box's distance from the body's centre less `r_B + h`, mm (rounded down), and its frame.
    pub outer_mm: Option<(u32, i128)>,
}
/// One static carry charge `S_W(F, E′)` (s-units).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Charge {
    pub from: u32,
    pub environment_frame: u32,
    pub s_units: u128,
}
/// One body's boundary round trip: `2 · maxₓ ε(X, B)` and the `X` that gives it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct RoundTrip {
    pub body: u32,
    pub worst_ancestor: u32,
    pub epsilon: u128,
}
/// Everything §3.3 and §15 compute for a bundle, kept for the witnesses.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Admitted {
    /// Each environment section's box by ordinal (`None`: empty).
    pub boxes: Vec<Option<Aabb>>,
    /// Each cluster's anchor and its environment frames, in id order.
    pub clusters: BTreeMap<u32, Vec<u32>>,
    pub ships: ShipFigures,
    pub depth: Vec<Depth>,
    /// The largest static carry charge of each cluster (every pair: [`all_charges`]).
    pub charges: Vec<Charge>,
    pub round_trips: Vec<RoundTrip>,
}

fn corners((lo, hi): Aabb, grow: i64) -> [Exact; 8] {
    std::array::from_fn(|k| {
        let pick = |axis: usize| if k >> axis & 1 == 0 { lo[axis] - grow } else { hi[axis] + grow };
        position::from_mm([pick(0), pick(1), pick(2)])
    })
}
/// Exact: `|p| ≤ r` (per axis first, then `u128` squares), `r` in s-units.
fn within(p: Exact, r: i128) -> bool {
    r >= 0 && p.iter().all(|c| c.abs() <= r) && p.iter().map(|c| (c * c) as u128).sum::<u128>() <= (r * r) as u128
}
/// Exact: the distance from `p` to the box `[lo, hi]` (s-units) is at least `r` (§17 PR 1: an outside environment at
/// exactly `S` beyond `r_B + h` is admitted).
fn at_least(p: Exact, lo: Exact, hi: Exact, r: i128) -> bool {
    let gap: [i128; 3] = std::array::from_fn(|k| (lo[k] - p[k]).max(p[k] - hi[k]).max(0));
    gap.iter().any(|g| *g >= r) || gap.iter().map(|g| (g * g) as u128).sum::<u128>() >= (r * r) as u128
}
/// §3.3: a position (s-units) within ±2⁶² mm on every axis of its frame.
pub fn within_cluster_bound(p: Exact) -> bool {
    p.iter().all(|v| v.abs() <= CLUSTER_COORDINATE_MAX_MM * PER_MM)
}
/// `⌊(r − |p|) ÷ 1 mm⌋` exactly (review r3 of PR #111, finding 7): the largest `k` with `k mm + |p| ≤ r`, for a `p`
/// already within `r` (so every square fits `u128`).
fn floor_margin_mm(r: i128, p: Exact) -> i128 {
    let n: u128 = p.iter().map(|c| (c * c) as u128).sum();
    let mut k = (r - n.isqrt() as i128).div_euclid(PER_MM);
    while k > 0 && {
        let room = r - k * PER_MM;
        room < 0 || ((room * room) as u128) < n
    } {
        k -= 1;
    }
    k
}
fn norm_mm(p: Exact) -> i128 {
    // Report only: |p| in mm, rounded down (f64 is exact enough for a printed margin).
    let f: f64 = p.iter().map(|&c| (c as f64 / PER_MM as f64).powi(2)).sum();
    libm::floor(libm::sqrt(f)) as i128
}

/// A body's centre carried up its chain for the boundary round trip (§3.3 (a′)): exactly while every link crossed is
/// static, then as a bound on its Euclidean distance from the frame's origin, `|t + R c| ≤ |t| + |c|`, which holds at
/// every phase of a spinning link (its rotation never changes `|c|`) and for every rotation after it. Norms are bounded
/// by L1 sums, so nothing is squared (review r1 of PR #111, findings 1 and 2: the epoch carry and an `i128` square).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Centre {
    Exact(Exact),
    /// An upper bound on the distance from the frame's origin, s-units.
    Within(u128),
}
impl Centre {
    /// An upper bound on the L1 norm of the centre in its frame: exact while carried exactly, else `⌈√3 · r⌉`
    /// (bounded above by `r · 1.732051`).
    pub fn l1_bound(self) -> u128 {
        match self {
            Centre::Exact(p) => l1(p),
            Centre::Within(r) => r.saturating_mul(1_732_051) / 1_000_000 + 1,
        }
    }
    /// The centre in frame `y`'s parent: exact through a static link, a distance bound through a spinning one and
    /// everything above it.
    pub fn up(self, tree: &Tree, y: u32, spins: bool) -> Result<Centre, String> {
        let t = l1(tree.frame(y).expect("a content frame").translation());
        Ok(match self {
            Centre::Exact(p) if !spins => Centre::Exact(tree.up(y, p)?),
            Centre::Exact(p) => Centre::Within(l1(p).saturating_add(t)),
            Centre::Within(r) => Centre::Within(r.saturating_add(t)),
        })
    }
}

/// §3.3 rule 3 and the cluster coordinates for one cluster (review r3 of PR #111, finding 2: no per-pair table is kept).
/// `visit` sees each `(F, E′)` charge; with `every_pair` false an identity-only cluster (every member's link the
/// identity: positions carry by translation alone, every charge zero) is decided in linear time from the members'
/// offsets and reports one zero row, else every pair is evaluated as §3.3 states.
#[allow(clippy::too_many_arguments)]
fn cluster_charges(
    tree: &Tree,
    cluster_members: &BTreeMap<u32, Vec<u32>>,
    anchor: u32,
    envs: &[u32],
    env_box: &dyn Fn(&ContentFrame) -> Option<Aabb>,
    ships: ShipFigures,
    every_pair: bool,
    visit: &mut dyn FnMut(Charge),
) -> Result<(), String> {
    let mut members: Vec<u32> = if anchor == ROOT { vec![ROOT] } else { Vec::new() };
    members.extend(cluster_members.get(&anchor).into_iter().flatten().copied());
    let identity_only = members.iter().all(|&m| m == anchor || m == ROOT || tree.action(m) == LinkAction::Identity);
    if identity_only && !every_pair {
        // Every frame's origin as an offset from the anchor's (s-units, exact sums of translations).
        let mut offset: BTreeMap<u32, Exact> = BTreeMap::from([(anchor, [0; 3])]);
        for &m in &members {
            if m == anchor || m == ROOT {
                continue;
            }
            let mut total = [0i128; 3];
            let mut f = m;
            while f != anchor {
                let fr = tree.frame(f).expect("a content frame");
                total = position::add(total, fr.translation()).ok_or("a frame offset leaves the admitted range")?;
                f = fr.parent;
            }
            offset.insert(m, total);
        }
        let (mut lo_f, mut hi_f) = ([i128::MAX; 3], [i128::MIN; 3]);
        for o in offset.values() {
            for k in 0..3 {
                lo_f[k] = lo_f[k].min(o[k]);
                hi_f[k] = hi_f[k].max(o[k]);
            }
        }
        let mut first = None;
        for &e in envs {
            let Some((lo, hi)) = env_box(tree.frame(e).expect("a frame")) else { continue };
            let (lo, hi) = (position::from_mm(lo), position::from_mm(hi));
            let o = offset[&e];
            // The box in frame F is the box plus `o − offset(F)`: its extremes over every member F.
            let far: Exact = std::array::from_fn(|k| (hi[k] + o[k] - lo_f[k]).max(hi_f[k] - lo[k] - o[k]));
            if !within_cluster_bound(far) {
                return Err(format!("environment frame {e}'s box lies beyond ±2⁶² mm in a frame of its cluster (WP-F7 §3.3)"));
            }
            first.get_or_insert(e);
        }
        if let Some(e) = first {
            visit(Charge { from: anchor, environment_frame: e, s_units: 0 });
        }
        return Ok(());
    }
    let attitude = attitude_charge(ships.r_max_mm);
    for e in envs {
        let Some(bx) = env_box(tree.frame(*e).expect("a frame")) else { continue };
        for &from in &members {
            // Cluster coordinates: the box's corners in `from`.
            for c in corners(bx, 0) {
                let (p, _) = tree.carry(*e, from, c)?;
                if !within_cluster_bound(p) {
                    return Err(format!(
                        "environment frame {e}'s box lies beyond ±2⁶² mm in frame {from} of its cluster (WP-F7 §3.3)"
                    ));
                }
            }
            // S_W over the box grown by W: per rotated link, the largest ‖d‖₁ over the eight corners.
            let mut worst: BTreeMap<u32, u128> = BTreeMap::new();
            for c in corners(bx, ships.w_mm()) {
                let (_, links) = tree.carry(*e, from, c)?;
                for (x, d) in links {
                    let w = worst.entry(x).or_default();
                    *w = (*w).max(l1(d));
                }
            }
            let s_w: u128 = worst
                .iter()
                .map(|(&x, &d)| match tree.action(x) {
                    LinkAction::Identity => 0,
                    LinkAction::HalfTurn => attitude,
                    LinkAction::General => position_charge(d) + attitude,
                })
                .sum();
            if s_w > S_W_MAX {
                return Err(format!(
                    "the static carry charge S_W(frame {from}, environment frame {e}) = {s_w} s-units exceeds 2²⁰ (WP-F7 §3.3 rule 3)"
                ));
            }
            visit(Charge { from, environment_frame: *e, s_units: s_w });
        }
    }
    Ok(())
}

/// Every `(F, E′)` static carry charge of an admitted bundle, cluster by cluster (the witnesses' table; admission keeps
/// one row per cluster). Quadratic in a cluster's size: for witnesses, not for session creation.
pub fn all_charges(bundle: &Bundle, frames: &[ContentFrame]) -> Result<Vec<Charge>, String> {
    let packs: Vec<&Pack> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            uc_pack::Body::Environment(p) => Some(p),
            _ => None,
        })
        .collect();
    let boxes: Vec<Option<Aabb>> = packs.iter().map(|p| environment_box(p)).collect();
    let env_box = |f: &ContentFrame| f.environment.and_then(|e| boxes.get(e as usize).copied().flatten());
    let tree = Tree::new(frames);
    let mut ordered: Vec<&ContentFrame> = frames.iter().collect();
    ordered.sort_by_key(|f| f.id);
    let mut clusters: BTreeMap<u32, Vec<u32>> = BTreeMap::new();
    let mut cluster_members: BTreeMap<u32, Vec<u32>> = BTreeMap::new();
    for f in &ordered {
        cluster_members.entry(tree.anchor(f.id)).or_default().push(f.id);
        if f.environment.is_some() {
            clusters.entry(tree.anchor(f.id)).or_default().push(f.id);
        }
    }
    let ships = ship_figures(bundle);
    let mut out = Vec::new();
    for (&anchor, envs) in &clusters {
        cluster_charges(&tree, &cluster_members, anchor, envs, &env_box, ships, true, &mut |c| out.push(c))?;
    }
    Ok(out)
}

/// §3.3 and §15's admission of a bundle with its content frames. Each refusal names its rule and the frames involved.
pub fn admit(bundle: &Bundle, frames: &[ContentFrame]) -> Result<Admitted, String> {
    let packs: Vec<&Pack> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            uc_pack::Body::Environment(p) => Some(p),
            _ => None,
        })
        .collect();
    let boxes: Vec<Option<Aabb>> = packs.iter().map(|p| environment_box(p)).collect();
    let tree = Tree::new(frames);
    let env_box = |f: &ContentFrame| f.environment.and_then(|e| boxes.get(e as usize).copied().flatten());
    let mut clusters: BTreeMap<u32, Vec<u32>> = BTreeMap::new();
    let mut ordered: Vec<&ContentFrame> = frames.iter().collect();
    ordered.sort_by_key(|f| f.id);
    for f in ordered.iter().filter(|f| f.environment.is_some()) {
        clusters.entry(tree.anchor(f.id)).or_default().push(f.id);
    }
    // A body whose subtree holds a non-empty environment box: only such a body's sphere stands for its environments in
    // another body's depth test ("one below another body counted by that body's sphere").
    // Each frame's anchor, and the frames below which some non-empty box lies, once (linear in the frames × depth).
    let mut cluster_members: BTreeMap<u32, Vec<u32>> = BTreeMap::new();
    for f in &ordered {
        cluster_members.entry(tree.anchor(f.id)).or_default().push(f.id);
    }
    let geometry: std::collections::BTreeSet<u32> =
        ordered.iter().filter(|f| env_box(f).is_some()).flat_map(|f| tree.chain(f.id)).collect();
    let holds_geometry = |body: u32| geometry.contains(&body);
    let ships = ship_figures(bundle);
    let s_base = i128::from(ships.s_base_mm());
    let h = i128::from(EXIT_MARGIN_UM) * position::PER_UM;

    // ---- Depth admission, per body ----
    let mut depth = Vec::new();
    for b in ordered.iter().filter(|f| f.body.is_some()) {
        let rule = b.body.expect("a body");
        let r = i128::from(rule.grid_radius_um) * position::PER_UM;
        let mut inner: Option<i128> = None;
        // Inside: the body's own cluster's boxes, corner by corner carried into its frame, and its nested bodies' spheres.
        for e in clusters.get(&b.id).into_iter().flatten() {
            let Some(bx) = env_box(tree.frame(*e).expect("a frame")) else { continue };
            for c in corners(bx, 0) {
                let (p, err) = tree.locate(*e, b.id, c)?;
                let room = r - (s_base + mm_up(err)) * PER_MM;
                if !within(p, room) {
                    return Err(format!(
                        "body frame {}: environment frame {e}'s box has a corner within S = {} mm of its {} m grid sphere or beyond it (WP-F7 §3.3 (a))",
                        b.id,
                        s_base + mm_up(err),
                        rule.grid_radius_um / 1_000_000
                    ));
                }
                let m = floor_margin_mm(r, p);
                inner = Some(inner.map_or(m, |x| x.min(m)));
            }
        }
        for m in ordered.iter().filter(|m| m.body.is_some() && m.id != b.id && holds_geometry(m.id) && tree.anchor(m.parent) == b.id) {
            let (c, err) = tree.locate(m.parent, b.id, m.translation())?;
            let rm = i128::from(m.body.expect("a body").grid_radius_um) * position::PER_UM;
            if !within(c, r - (s_base + mm_up(err)) * PER_MM - rm) {
                return Err(format!(
                    "body frame {}: nested body frame {}'s grid sphere reaches within S of its grid sphere (WP-F7 §3.3 (a))",
                    b.id, m.id
                ));
            }
        }
        // Outside: the boxes of the cluster the body sits in, and its sibling bodies' spheres.
        let home = tree.anchor(b.parent);
        let mut outer: Option<(u32, i128)> = None;
        for e in clusters.get(&home).into_iter().flatten() {
            let Some((lo, hi)) = env_box(tree.frame(*e).expect("a frame")) else { continue };
            let (c, err) = tree.locate(b.parent, *e, b.translation())?;
            let reach = r + h + (s_base + mm_up(err)) * PER_MM;
            let (lo, hi) = (position::from_mm(lo), position::from_mm(hi));
            if !at_least(c, lo, hi, reach) {
                return Err(format!(
                    "body frame {}: environment frame {e}'s box lies within r_B + h + S = {} mm of its centre (WP-F7 §3.3 (a))",
                    b.id,
                    (r + h) / PER_MM + s_base + mm_up(err)
                ));
            }
            let gap: Exact = std::array::from_fn(|k| (lo[k] - c[k]).max(c[k] - hi[k]).max(0));
            let d = norm_mm(gap) - (r + h) / PER_MM;
            if outer.is_none_or(|(_, x)| d < x) {
                outer = Some((*e, d));
            }
        }
        for c in ordered.iter().filter(|c| c.body.is_some() && c.id != b.id && holds_geometry(c.id) && tree.anchor(c.parent) == home) {
            let (pb, eb) = tree.locate(b.parent, home, b.translation())?;
            let (pc, ec) = tree.locate(c.parent, home, c.translation())?;
            let d = position::sub(pb, pc).ok_or("a body centre leaves the admitted range")?;
            let rc = i128::from(c.body.expect("a body").grid_radius_um) * position::PER_UM;
            let reach = r + h + (s_base + mm_up(eb + ec)) * PER_MM + rc;
            let closer = d.iter().all(|c| c.abs() < reach) && d.iter().map(|c| (c * c) as u128).sum::<u128>() < (reach * reach) as u128;
            if closer {
                return Err(format!(
                    "body frame {}: sibling body frame {}'s grid sphere lies within r_B + h + S of its centre (WP-F7 §3.3 (a))",
                    b.id, c.id
                ));
            }
        }
        depth.push(Depth { body: b.id, inner_mm: inner, outer_mm: outer });
    }

    // ---- Static carry charges and cluster coordinates, per cluster: one row each, the largest ----
    let mut charges = Vec::new();
    for (&anchor, envs) in &clusters {
        let mut worst: Option<Charge> = None;
        cluster_charges(&tree, &cluster_members, anchor, envs, &env_box, ships, false, &mut |c| {
            if worst.is_none_or(|w| c.s_units > w.s_units) {
                worst = Some(c);
            }
        })?;
        charges.extend(worst);
    }

    // ---- Body boundary round trips ----
    let mut round_trips = Vec::new();
    for b in ordered.iter().filter(|f| f.body.is_some()) {
        let rule = b.body.expect("a body");
        let rho = (i128::from(rule.grid_radius_um) + i128::from(EXIT_MARGIN_UM)) * position::PER_UM;
        let band = ceil_sqrt(3 * (rho * rho) as u128);
        // B's centre in each frame of its chain: in B itself the origin; above, carried up from its parent exactly until
        // the carry crosses a spinning link. From there it is a phase-independent bound on its distance from each frame's
        // origin (`Centre::Within`, review r1 of PR #111, finding 1), grown by each link's translation.
        let chain = tree.chain(b.id);
        let mut c = Centre::Exact(b.translation());
        let (mut sum, mut worst, mut worst_x) = (0u128, 0u128, b.parent);
        for (k, &y) in chain.iter().enumerate().take_while(|(_, y)| **y != ROOT) {
            // Only a general link is charged, so only there is the centre's L1 bound formed (finding 2).
            if tree.action(y) == LinkAction::General {
                let centre = if y == b.id { 0 } else { c.l1_bound() };
                sum += position_charge(centre + band);
            }
            // ε(X, B) for X = chain[k + 1]: the charges of the links below X; the nearest X at the maximum is reported.
            if sum > worst || k == 0 {
                (worst, worst_x) = (sum, chain[k + 1]);
            }
            if y != b.id {
                let spins = tree.frame(y).is_some_and(|f| f.body.is_some_and(|r| r.period_ms != 0));
                c = c.up(&tree, y, spins)?;
            }
        }
        if 2 * worst > (h / 2) as u128 {
            return Err(format!(
                "body frame {}: its boundary round trip 2 · ε = {} s-units from frame {worst_x} exceeds h ÷ 2 (WP-F7 §3.3 (a′))",
                b.id,
                2 * worst
            ));
        }
        round_trips.push(RoundTrip { body: b.id, worst_ancestor: worst_x, epsilon: worst });
    }
    Ok(Admitted { boxes, clusters, ships, depth, charges, round_trips })
}
