//! WP-F8 §4.5's response, one bounded problem (F8-10): one feasibility predicate `F` on lattice points, continuous
//! proposals from a working set of constraints, at most 32 rounds, the other candidates, the outward fallback, else 0.
//!
//! - **`F(x′)`**: (i) every original contact passes the contact predicate in its member's own frame, `x′` carried there
//!   by F4's integer carry (`−dot(carry_j(x′), n_j) ≤ a_j`); (ii) the six per-axis limit faces (velocity solves); (iii)
//!   under the grounded law the support-plane equality within 2 lattice units for a non-zero response; (iv)
//!   non-lengthening, `x′ · x′ ≤ (⌈|x|⌉ + 66)²`, exact in `i128`.
//! - **Proposals**: for every set `A` of at most three working-set members taken as equalities (the plane face in every
//!   `A` under the grounded law, so at most two others), the closest point of `aff(A)` to the demand by least squares on
//!   `A`'s normals; the candidates that satisfy the working set within `E` (36 lattice units), by distance to the demand.
//!
//! - **Opposing pairs** (clause (i), finding r12-5): two contacts with antiparallel walker-frame normals
//!   (`|n̂_A + n̂_B| < 10⁻⁶`) are a pair; the farther of the two (the larger computed `δ`, ties to the higher canonical
//!   key) admits `ε = 3` lattice units more, so a residual of the lattice rounding along the common normal goes away from
//!   the nearer wall and neither is crept toward beyond that.
use super::geom::{self, V};

/// The lattice tolerance `E` in lattice units (10⁻⁵ mm = 36 s-units).
const E_UNITS: f64 = 36.0;
/// An opposing pair's residual allowance `ε`, lattice units (§4.5 clause (i)).
const EPS_PAIR: f64 = 3.0;
const ROUNDS: usize = 32;

/// One constraint of the problem.
#[derive(Clone, Debug)]
pub struct Con {
    /// The normal in the walker's frame (binary64 unit), for proposals.
    pub n_w: V,
    /// The normal in its member's frame, and the member's carry of a walker-frame vector.
    pub n_m: V,
    pub carry: super::scene::Carrier,
    /// The allowance in lattice units (`⌊a × 3,600,000⌋` for a displacement; the same integer as v-units for a velocity).
    pub a: f64,
    /// The canonical key, for ties.
    pub key: (u32, crate::broad::Key, u8),
    /// The computed distance `δ` from the capsule's axis, mm (the opposing-pair rule's "nearer").
    pub delta: f64,
}

/// Each contact's opposing-pair allowance (clause (i)): `ε` for the farther of an antiparallel pair (`|n̂_A + n̂_B| < 10⁻⁶`;
/// the larger `δ`, ties to the higher key), else 0 — classified once when the contact set is frozen, by buckets of the
/// normals at 10⁻⁶ per component (a partner lies in one of the 27 cells around the negated normal), so a dense fan of
/// faces costs no pair scan (Astra r4 of PR #107, finding 7). Returns the allowances and the pairs compared.
pub fn pair_slack(cons: &[Con]) -> (Vec<f64>, u64) {
    let cell = |n: V| n.map(|c| libm::floor(c * 1e6) as i64);
    let mut buckets: std::collections::BTreeMap<[i64; 3], Vec<usize>> = Default::default();
    for (j, c) in cons.iter().enumerate() {
        buckets.entry(cell(c.n_w)).or_default().push(j);
    }
    let mut checks = 0u64;
    let slack = cons
        .iter()
        .map(|c| {
            let at = cell(geom::scale(c.n_w, -1.0));
            let mut farther = false;
            for d in 0..27i64 {
                let k = [at[0] + d % 3 - 1, at[1] + (d / 3) % 3 - 1, at[2] + d / 9 - 1];
                for &o in buckets.get(&k).map_or(&[][..], |v| v.as_slice()) {
                    checks += 1;
                    let o = &cons[o];
                    if geom::len(geom::add(c.n_w, o.n_w)) < 1e-6 && (c.delta, c.key) > (o.delta, o.key) {
                        farther = true;
                    }
                }
            }
            if farther { EPS_PAIR } else { 0.0 }
        })
        .collect();
    (slack, checks)
}

/// A face of the problem: a contact, or a per-axis limit (`axis`, `+` or `−`, the bound).
#[derive(Clone, Copy, Debug, PartialEq)]
enum Face {
    Con(usize),
    Limit(usize, bool),
}

/// The problem: the demand `x`, the contacts, the support-plane normal under the grounded law, and the per-axis limits.
pub struct Problem<'a> {
    pub x: [i128; 3],
    pub cons: &'a [Con],
    pub plane: Option<V>,
    /// `lo ≤ v_k ≤ hi` per axis (velocity solves).
    pub limits: Option<[(i128, i128); 3]>,
    /// Each contact's opposing-pair allowance ([`pair_slack`]), and the work counted (pairs compared, faces evaluated).
    slack: Vec<f64>,
    pub pair_checks: u64,
    pub evaluations: std::cell::Cell<u64>,
}

fn f(v: [i128; 3]) -> V {
    v.map(|c| c as f64)
}

impl<'a> Problem<'a> {
    /// The problem over a frozen contact set, its pair allowances classified once.
    pub fn new(x: [i128; 3], cons: &'a [Con], plane: Option<V>, limits: Option<[(i128, i128); 3]>) -> Self {
        let (slack, pair_checks) = pair_slack(cons);
        Problem { x, cons, plane, limits, slack, pair_checks, evaluations: Default::default() }
    }
    fn h(&self, v: [i128; 3]) -> f64 {
        self.plane.map_or(0.0, |n| geom::dot(f(v), n))
    }
    /// The violation of a face by `x′` (positive when violated), in lattice units.
    fn violation(&self, face: Face, x: [i128; 3]) -> f64 {
        match face {
            Face::Con(j) => {
                let c = &self.cons[j];
                let carried = c.carry.vector(x);
                self.evaluations.set(self.evaluations.get() + 1);
                -geom::dot(f(carried), c.n_m) - c.a - self.slack[j]
            }
            Face::Limit(k, upper) => {
                let (lo, hi) = self.limits.expect("limits")[k];
                if upper { (x[k] - hi) as f64 } else { (lo - x[k]) as f64 }
            }
        }
    }
    fn faces(&self) -> Vec<Face> {
        let mut out: Vec<Face> = (0..self.cons.len()).map(Face::Con).collect();
        if self.limits.is_some() {
            for k in 0..3 {
                out.push(Face::Limit(k, true));
                out.push(Face::Limit(k, false));
            }
        }
        out
    }
    /// `F(x′)`, and the most violated face it refuses on (if any).
    fn feasible(&self, x: [i128; 3]) -> (bool, Option<Face>) {
        let mut worst: Option<(f64, Face)> = None;
        for face in self.faces() {
            let v = self.violation(face, x);
            if v > 0.0 && worst.is_none_or(|(w, _)| v > w) {
                worst = Some((v, face));
            }
        }
        let mut ok = worst.is_none();
        if self.plane.is_some() && x != [0; 3] && (self.h(x) - self.h(self.x)).abs() > 2.0 {
            ok = false;
        }
        let xx: i128 = x.iter().map(|c| c * c).sum();
        let demand: i128 = self.x.iter().map(|c| c * c).sum();
        let bound = super::input::isqrt_up(demand) + 66;
        if xx > bound * bound {
            ok = false;
        }
        (ok, worst.map(|(_, f)| f))
    }
    /// A face's normal and offset as an equality `n · q = b` in the walker's frame.
    fn equality(&self, face: Face) -> (V, f64) {
        match face {
            Face::Con(j) => (self.cons[j].n_w, -self.cons[j].a),
            Face::Limit(k, upper) => {
                let mut n = [0.0; 3];
                n[k] = 1.0;
                let (lo, hi) = self.limits.expect("limits")[k];
                (n, if upper { hi as f64 } else { lo as f64 })
            }
        }
    }
    /// The closest point of `aff(A)` (and the plane under the grounded law) to the demand; `None` when dependent.
    fn project(&self, a: &[Face]) -> Option<V> {
        let mut rows: Vec<(V, f64)> = a.iter().map(|&face| self.equality(face)).collect();
        if let Some(n) = self.plane {
            rows.insert(0, (n, self.h(self.x)));
        }
        let x = f(self.x);
        let k = rows.len();
        if k == 0 {
            return Some(x);
        }
        // Solve G λ = b − N x with G = N Nᵀ, then q = x + Nᵀ λ.
        let mut g = vec![vec![0.0; k + 1]; k];
        for i in 0..k {
            for j in 0..k {
                g[i][j] = geom::dot(rows[i].0, rows[j].0);
            }
            g[i][k] = rows[i].1 - geom::dot(rows[i].0, x);
        }
        for col in 0..k {
            let pivot = (col..k).fold(col, |best, r| if g[r][col].abs() > g[best][col].abs() { r } else { best });
            if g[pivot][col].abs() < 1e-12 {
                return None;
            }
            g.swap(col, pivot);
            for r in 0..k {
                if r != col {
                    let factor = g[r][col] / g[col][col];
                    for c in col..=k {
                        g[r][c] -= factor * g[col][c];
                    }
                }
            }
        }
        let mut q = x;
        for i in 0..k {
            let lambda = g[i][k] / g[i][i];
            q = geom::add(q, geom::scale(rows[i].0, lambda));
        }
        Some(q)
    }
    /// The candidate list of a working set: each subset's projection that satisfies the set within `E`, by distance.
    fn candidates(&self, w: &[Face]) -> Vec<(V, Vec<Face>)> {
        let most = if self.plane.is_some() { 2 } else { 3 };
        // Every subset of at most `most` members, in canonical order: by size, then by the members' indices.
        let mut masks: Vec<u32> = (0..1u32 << w.len()).filter(|m| m.count_ones() as usize <= most).collect();
        masks.sort_by_key(|m| (m.count_ones(), (0..w.len()).filter(|i| m >> i & 1 == 1).collect::<Vec<_>>()));
        let sets: Vec<Vec<Face>> = masks
            .into_iter()
            .map(|m| (0..w.len()).filter(|i| m >> i & 1 == 1).map(|i| w[i]).collect::<Vec<Face>>())
            .filter(|set| {
                !set.iter().any(|a| set.iter().any(|b| matches!((a, b), (Face::Limit(i, true), Face::Limit(j, false)) if i == j)))
            })
            .collect();
        let x = f(self.x);
        let mut out: Vec<(f64, usize, V, Vec<Face>)> = Vec::new();
        for (order, set) in sets.into_iter().enumerate() {
            let Some(q) = self.project(&set) else { continue };
            let ok = w.iter().all(|&face| {
                let (n, b) = self.equality(face);
                match face {
                    Face::Con(_) => geom::dot(n, q) >= b - E_UNITS,
                    Face::Limit(k, true) => q[k] <= b + E_UNITS,
                    Face::Limit(k, false) => q[k] >= b - E_UNITS,
                }
            });
            if ok {
                out.push((geom::len(geom::sub(q, x)), order, q, set));
            }
        }
        out.sort_by(|a, b| a.0.total_cmp(&b.0).then(a.1.cmp(&b.1)));
        out.into_iter().map(|(_, _, q, s)| (q, s)).collect()
    }
    /// The (up to) eight per-axis floor/ceiling roundings of `p`, ranked by distance to the demand (ties x, y, z order, floor
    /// before ceiling).
    fn roundings(&self, p: V) -> Vec<[i128; 3]> {
        // Each component's floor and ceiling, one value when integral (Astra r3 of PR #107, finding 11: never `floor + 1`).
        let fl = p.map(|c| libm::floor(c) as i128);
        let ce = p.map(|c| libm::ceil(c) as i128);
        let mut out: Vec<(f64, usize, [i128; 3])> = (0..8)
            .map(|bits: usize| {
                let v: [i128; 3] = std::array::from_fn(|k| if (bits >> (2 - k)) & 1 == 1 { ce[k] } else { fl[k] });
                (geom::len(geom::sub(f(v), f(self.x))), bits, v)
            })
            .collect();
        out.sort_by(|a, b| a.0.total_cmp(&b.0).then(a.1.cmp(&b.1)));
        out.dedup_by_key(|e| e.2);
        out.into_iter().map(|e| e.2).collect()
    }

    /// A face's feasible-side unit normal in the walker's frame (a contact's `n̂_j`, a limit face's `∓ê_k`).
    fn outward(&self, face: Face) -> V {
        let (n, _) = self.equality(face);
        match face {
            Face::Limit(_, true) => geom::scale(n, -1.0),
            _ => n,
        }
    }
    /// The most violated face at `at` among those `eligible` admits (positive violation), ties to the lower canonical key,
    /// contacts before the limit faces, those in axis order, `+` before `−` (§4.5 step 2).
    fn most_violated(&self, at: [i128; 3], eligible: impl Fn(Face) -> bool) -> Option<Face> {
        let order = |face: Face| match face {
            Face::Con(j) => (0, Some(self.cons[j].key), 0, false),
            Face::Limit(k, upper) => (1, None, k, !upper),
        };
        let mut worst: Option<(f64, Face)> = None;
        for face in self.faces() {
            if !eligible(face) {
                continue;
            }
            let v = self.violation(face, at);
            if v > 0.0 && worst.is_none_or(|(w, wf)| v > w || (v == w && order(face) < order(wf))) {
                worst = Some((v, face));
            }
        }
        worst.map(|(_, f)| f)
    }
    /// The fallback's one direction (§4.5 step 4, finding r21-5) at the nearest rounding `at`: the normalised sum of the
    /// feasible-side normals of everything `F` refuses there, under the grounded law projected into the support plane;
    /// when that sum is shorter than 10⁻³ (opposing failures), the most violated face's alone, projected likewise (ties
    /// as in step 2: the lower canonical key, contacts before the limit faces, those in axis order, `+` before `−`;
    /// review of PR #107, Kimi finding 6). `None` when that is degenerate too.
    fn fallback_direction(&self, at: [i128; 3]) -> Option<V> {
        let onto_plane = |u: V| match self.plane {
            Some(ns) => geom::sub(u, geom::scale(ns, geom::dot(u, ns))),
            None => u,
        };
        let mut u = [0.0; 3];
        for face in self.faces() {
            if self.violation(face, at) > 0.0 {
                u = geom::add(u, self.outward(face));
            }
        }
        let mut u = onto_plane(u);
        if geom::len(u) < 1e-3 {
            u = onto_plane(self.outward(self.most_violated(at, |_| true)?));
            if geom::len(u) < 1e-3 {
                return None;
            }
        }
        geom::normalise(u)
    }

    /// Solve: the first lattice point `F` accepts, by §4.5's loop; `[0; 3]` at worst (always accepted: every constraint
    /// is frozen), with whether the loop ended there without converging.
    pub fn solve(&self) -> ([i128; 3], bool) {
        let mut w: Vec<Face> = Vec::new();
        for _ in 0..ROUNDS {
            let cands = self.candidates(&w);
            let Some((p, a)) = cands.first().cloned() else { return ([0; 3], true) };
            let ranked = self.roundings(p);
            for v in &ranked {
                if self.feasible(*v).0 {
                    return (*v, false);
                }
            }
            let (_, violated) = self.feasible(ranked[0]);
            if let Some(face) = violated
                && !w.contains(&face)
            {
                w.retain(|x| a.contains(x));
                w.push(face);
                continue;
            }
            // Every refusal already in the working set: the other candidates.
            for (q, _) in cands.iter().skip(1) {
                for v in self.roundings(*q) {
                    if self.feasible(v).0 {
                        return (v, false);
                    }
                }
            }
            if let Some(u) = self.fallback_direction(ranked[0]) {
                let mut step = 1.0;
                while step <= 64.0 {
                    for v in self.roundings(geom::add(p, geom::scale(u, step))) {
                        if self.feasible(v).0 {
                            return (v, false);
                        }
                    }
                    step *= 2.0;
                }
            }
            return ([0; 3], true);
        }
        ([0; 3], true)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::broad::Key;

    fn wall(n: V, a: f64) -> Con {
        Con { n_w: n, n_m: n, carry: Default::default(), a, key: (0, Key { object: 0, endpoint: 0, triangle: 0 }, 1), delta: 360.0 }
    }

    /// Finding r12-5: a corridor's opposing walls at zero allowance, the remainder slightly inward on the nearer one —
    /// the full travel along the corridor, never toward the nearer wall, toward the farther at most `ε`; both key orders.
    #[test]
    fn opposing_pair() {
        for (ka, kb) in [(0u8, 1u8), (1, 0)] {
            let mut a = wall([1.0, 0.0, 0.0], 0.0);
            let mut b = wall([-1.0, 0.0, 0.0], 0.0);
            a.delta = 359.6;
            b.delta = 359.6 + 1e-3;
            a.key.2 = ka;
            b.key.2 = kb;
            let cons = [a, b];
            // 1,000 mm along the corridor with 0.5 mm into the nearer wall (−X).
            let (v, _) = Problem::new([-1_800_000, 3_600_000_000, 0], &cons, None, None).solve();
            assert!((0..=3).contains(&v[0]), "{v:?}");
            assert_eq!(v[1], 3_600_000_000);
        }
    }

    /// Review r20's fractional projection: walls `x + y ≥ 0` and `y ≥ 0`, `d = (−100, −101, Z)`; the response
    /// `(0, 0, Z)`, the `y` wall never joining.
    #[test]
    fn review_r20() {
        let s = 1.0 / 2f64.sqrt();
        let cons = [wall([s, s, 0.0], 0.0), wall([0.0, 1.0, 0.0], 0.0)];
        let p = Problem::new([-100, -101, 3_600_000_000], &cons, None, None);
        assert_eq!(p.solve().0, [0, 0, 3_600_000_000]);
    }

    /// Review r15's airborne `(100, 100, 0)` m/s against a zero-allowance wall `∝ (−2, 1, 0)`: within the limits the
    /// solution is `(50, 100, 0)` m/s.
    #[test]
    fn review_r15_limits() {
        let n = geom::normalise([-2.0, 1.0, 0.0]).unwrap();
        let cons = [wall(n, 0.0)];
        let lim = 6_000_000_000i128;
        let p = Problem::new([lim, lim, 0], &cons, None, Some([(-lim, lim); 3]));
        let (v, _) = p.solve();
        assert!((v[0] - 3_000_000_000).abs() <= 2 && v[1] == lim && v[2] == 0, "{v:?}");
    }

    /// Review of PR #107 (Kimi, finding 6): §4.5 step 4's direction when the feasible-side normals of what `F` refuses
    /// cancel (their sum shorter than 10⁻³): the most violated face's normal alone, ties to the lower canonical key,
    /// contacts before limit faces. Displacement: two contacts 5·10⁻⁴ rad from antiparallel (not an opposing pair) both
    /// refused at a point between their planes, in either key order, and under the grounded
    /// law two slopes whose sum projects to zero in the support plane; velocity: a contact against the `+x` limit face.
    /// Before, the direction was dropped and the response was zero.
    #[test]
    fn opposing_failures_fall_back_to_the_most_violated_face() {
        let tilt = 5e-4f64;
        let near = [-tilt.cos(), tilt.sin(), 0.0];
        let close = |u: V, w: V| geom::len(geom::sub(u, w)) < 1e-12;
        for (ka, kb) in [(0u8, 1u8), (1, 0)] {
            // `x ≥ 10` and `near · x ≥ −2` (about `x ≤ 2`): at x = 5 the first is violated by 5, the second by about 3.
            let mut a = wall([1.0, 0.0, 0.0], -10.0);
            let mut b = wall(near, 2.0);
            a.key.2 = ka;
            b.key.2 = kb;
            let cons = [a, b];
            let p = Problem::new([5, 0, 0], &cons, None, None);
            assert!(close(p.fallback_direction([5, 0, 0]).expect("a direction"), [1.0, 0.0, 0.0]), "the most violated, keys {ka} {kb}");
        }
        // Grounded: slopes (±0.6, 0, 0.8) refused together sum to (0, 0, 1.6), nothing in the plane: the more violated's
        // in-plane part.
        let s1 = wall([0.6, 0.0, 0.8], -30.0);
        let s2 = wall([-0.6, 0.0, 0.8], -10.0);
        let cons = [s1, s2];
        let p = Problem::new([0, 0, 0], &cons, Some([0.0, 0.0, 1.0]), None);
        assert!(close(p.fallback_direction([0, 0, 0]).expect("a direction"), [1.0, 0.0, 0.0]));
        // Velocity: a contact `v_x ≥ 120` against the `+x` limit 100 at v_x = 110 — violated by 10 each: the contact first.
        let cons = [wall([1.0, 0.0, 0.0], -120.0)];
        let p = Problem::new([110, 0, 0], &cons, None, Some([(-100, 100); 3]));
        assert_eq!(p.violation(Face::Con(0), [110, 0, 0]), p.violation(Face::Limit(0, true), [110, 0, 0]));
        assert!(close(p.fallback_direction([110, 0, 0]).expect("a direction"), [1.0, 0.0, 0.0]), "a contact before a limit face");
        // The limit face alone more violated: its `−x`.
        let p = Problem::new([115, 0, 0], &cons, None, Some([(-100, 100); 3]));
        assert!(close(p.fallback_direction([115, 0, 0]).expect("a direction"), [-1.0, 0.0, 0.0]), "the limit face");
    }
}
#[cfg(test)]
mod rounding_tests {
    use super::*;
    use crate::broad::Key;

    /// Astra r3 of PR #107, finding 11: the roundings are each component's floor and ceiling, one point when integral.
    /// Demand `(0, 1, 100)` against a zero-allowance contact of normal `(4/5, −3/5, 0)`: the integral demand is refused,
    /// the face joins the working set, and of its projection's roundings `(0, 0, 100)` wins the floor-first tie — never
    /// `(1, 1, 100)`, which `floor + 1` on an integral component had offered at once.
    #[test]
    fn an_integral_proposal_rounds_to_itself() {
        let c = Con { n_w: [0.8, -0.6, 0.0], n_m: [0.8, -0.6, 0.0], carry: Default::default(), a: 0.0, key: (0, Key { object: 0, endpoint: 0, triangle: 0 }, 1), delta: 360.0 };
        let cons = [c];
        let p = Problem::new([0, 1, 100], &cons, None, None);
        assert_eq!(p.roundings([0.0, 1.0, 100.0]), vec![[0, 1, 100]]);
        assert_eq!(p.roundings([0.5, 1.0, 100.0]).len(), 2);
        assert_eq!(p.solve().0, [0, 0, 100]);
    }
}
#[cfg(test)]
mod round4_tests {
    use super::*;
    use crate::broad::Key;

    fn wall(n: V, a: f64, t: u32) -> Con {
        Con { n_w: n, n_m: n, carry: Default::default(), a, key: (0, Key { object: 0, endpoint: 0, triangle: t }, 1), delta: 360.0 }
    }

    /// Finding 7: the pair allowances are classified once, by buckets of the normals, so a dense fan of 1,024 touching
    /// faces (normals over one hemisphere, no antiparallel pair) costs no pair scan, and the whole airborne displacement
    /// solve against it stays within §4.5's work budget of 436,096 face evaluations (before, the first feasibility test
    /// alone compared 1,048,576 pairs).
    #[test]
    fn a_dense_fan_stays_within_the_work_budget() {
        let cons: Vec<Con> = (0..1_024u32)
            .map(|i| {
                let (th, ph) = (f64::from(i) * 2.399_963, 0.2 + 1.2 * f64::from(i) / 1_024.0);
                let n = [libm::cos(th) * libm::sin(ph), libm::sin(th) * libm::sin(ph), libm::cos(ph)];
                wall(n, 0.0, i)
            })
            .collect();
        let p = Problem::new([1_000, -700, -3_600_000], &cons, None, None);
        assert_eq!(p.pair_checks, 0, "no antiparallel partner to compare");
        let _ = p.solve();
        let work = p.evaluations.get() + p.pair_checks;
        assert!(work <= 436_096, "{work} evaluations");
    }
}
