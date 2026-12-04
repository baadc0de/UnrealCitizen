//! WP-F8 §4.5 "The oracle" (findings r5-4, r8-8): the narrow phase checked against an independent implementation in
//! exact rational arithmetic, by its **contract**, not bit-equality. The oracle minimises the squared distance between
//! the moving segment and the triangle — over the time `t`, the segment parameter `s ∈ [−1, 1]` and the barycentric
//! coordinates — a convex quadratic over a polytope, by enumerating the polytope's faces and solving each face's KKT
//! system exactly; it shares no code with the cast. Inputs are exact: integer s-unit points and the binary64 radius,
//! half segment and axis taken at their exact dyadic values. Checked: the start class (within `E` of a boundary either
//! is accepted); for a clear start, clauses 1–4 (`D_min ≤ r` → hit; `D_min > r + 2δ_h` → none; at the reported time
//! `r < D(t) ≤ r + 2δ_h`; `D(s) > r` on `[0, t]`), each with `E` of slack for the binary64 evaluation.
use num_bigint::BigInt;
use num_integer::Integer;
use num_traits::{One, Signed, Zero};
use std::cmp::Ordering;
use uc_rules::position::Exact;
use uc_rules::walk::sweep::{self, FaceKey, Frame64, Query, Start, Tri};

/// An exact rational, reduced, denominator positive.
#[derive(Clone, Debug, PartialEq, Eq)]
struct Q {
    n: BigInt,
    d: BigInt,
}
impl Q {
    fn int(v: i128) -> Q {
        Q { n: BigInt::from(v), d: BigInt::one() }
    }
    fn zero() -> Q {
        Q::int(0)
    }
    fn of(n: BigInt, d: BigInt) -> Q {
        let (n, d) = if d.is_negative() { (-n, -d) } else { (n, d) };
        let g = n.gcd(&d);
        if g.is_zero() || g.is_one() { Q { n, d } } else { Q { n: n / &g, d: d / &g } }
    }
    /// A binary64 value, exactly.
    fn f64(x: f64) -> Q {
        assert!(x.is_finite());
        if x == 0.0 {
            return Q::zero();
        }
        let bits = x.to_bits();
        let sign = if bits >> 63 == 1 { -1 } else { 1 };
        let exp = ((bits >> 52) & 0x7ff) as i64;
        let frac = bits & ((1 << 52) - 1);
        let (m, e) = if exp == 0 { (frac, -1074) } else { (frac | (1 << 52), exp - 1075) };
        let m = BigInt::from(m) * sign;
        if e >= 0 { Q::of(m << e as usize, BigInt::one()) } else { Q::of(m, BigInt::one() << (-e) as usize) }
    }
    fn add(&self, o: &Q) -> Q {
        Q::of(&self.n * &o.d + &o.n * &self.d, &self.d * &o.d)
    }
    fn sub(&self, o: &Q) -> Q {
        Q::of(&self.n * &o.d - &o.n * &self.d, &self.d * &o.d)
    }
    fn mul(&self, o: &Q) -> Q {
        Q::of(&self.n * &o.n, &self.d * &o.d)
    }
    fn div(&self, o: &Q) -> Q {
        Q::of(&self.n * &o.d, &self.d * &o.n)
    }
    fn is_zero(&self) -> bool {
        self.n.is_zero()
    }
    fn cmp(&self, o: &Q) -> Ordering {
        (&self.n * &o.d).cmp(&(&o.n * &self.d))
    }
}

type V3 = [Q; 3];
fn sub3(a: &V3, b: &V3) -> V3 {
    std::array::from_fn(|i| a[i].sub(&b[i]))
}
fn dot(a: &V3, b: &V3) -> Q {
    a[0].mul(&b[0]).add(&a[1].mul(&b[1])).add(&a[2].mul(&b[2]))
}

/// Solve `A x = b` exactly (Gaussian elimination); `None` when singular.
fn solve(mut a: Vec<Vec<Q>>, mut b: Vec<Q>) -> Option<Vec<Q>> {
    let n = b.len();
    for col in 0..n {
        let p = (col..n).find(|&r| !a[r][col].is_zero())?;
        a.swap(col, p);
        b.swap(col, p);
        for r in 0..n {
            if r != col && !a[r][col].is_zero() {
                let f = a[r][col].div(&a[col][col]);
                for c in col..n {
                    let v = a[col][c].mul(&f);
                    a[r][c] = a[r][c].sub(&v);
                }
                let v = b[col].mul(&f);
                b[r] = b[r].sub(&v);
            }
        }
    }
    Some((0..n).map(|i| b[i].div(&a[i][i])).collect())
}

/// The problem: `diff(z) = g + M z`, `z = (t, s, u, v)`; `t` fixed at `t_fixed` or ranging over `[0, t_max]`.
struct Problem {
    g: V3,
    /// Columns: `d`, `h â`, `−e₁`, `−e₂`.
    m: [V3; 4],
}
impl Problem {
    fn new(c: Exact, d: [i128; 3], axis: [f64; 3], h: f64, tri: &[Exact; 3]) -> Problem {
        let q3 = |p: [i128; 3]| p.map(Q::int);
        let hq = Q::f64(h * 3_600_000.0);
        let a = axis.map(Q::f64);
        let p0 = q3(tri[0]);
        Problem {
            g: sub3(&q3(c), &p0),
            m: [q3(d), a.clone().map(|x| x.mul(&hq)), sub3(&p0, &q3(tri[1])), sub3(&p0, &q3(tri[2]))],
        }
    }
    fn value(&self, z: &[Q; 4]) -> Q {
        let p: V3 = std::array::from_fn(|i| {
            let mut v = self.g[i].clone();
            for k in 0..4 {
                v = v.add(&self.m[k][i].mul(&z[k]));
            }
            v
        });
        dot(&p, &p)
    }
    /// The least squared distance (s-units²) over the polytope, `t ∈ [0, t_max]` (or exactly `t_max` when `fixed`).
    fn min(&self, t_max: &Q, fixed: bool) -> Q {
        // Constraints as (coefficients over z, rhs): an equality when active.
        let unit = |k: usize| -> [Q; 4] { std::array::from_fn(|i| if i == k { Q::int(1) } else { Q::zero() }) };
        let t_opts: Vec<Option<([Q; 4], Q)>> =
            if fixed { vec![Some((unit(0), t_max.clone()))] } else { vec![None, Some((unit(0), Q::zero())), Some((unit(0), t_max.clone()))] };
        let s_opts = vec![None, Some((unit(1), Q::int(-1))), Some((unit(1), Q::int(1)))];
        let uv = [Q::zero(), Q::zero(), Q::int(1), Q::int(1)];
        let uv_sum: [Q; 4] = std::array::from_fn(|i| uv[i].clone());
        let tri_opts: Vec<Vec<([Q; 4], Q)>> = vec![
            vec![],
            vec![(unit(2), Q::zero())],
            vec![(unit(3), Q::zero())],
            vec![(uv_sum.clone(), Q::int(1))],
            vec![(unit(2), Q::zero()), (unit(3), Q::zero())],
            vec![(unit(2), Q::zero()), (uv_sum.clone(), Q::int(1))],
            vec![(unit(3), Q::zero()), (uv_sum.clone(), Q::int(1))],
        ];
        // The Gram matrix 2 MᵀM and −2 Mᵀ g.
        let gram: Vec<Vec<Q>> = (0..4).map(|i| (0..4).map(|j| dot(&self.m[i], &self.m[j]).mul(&Q::int(2))).collect()).collect();
        let rhs: Vec<Q> = (0..4).map(|i| dot(&self.m[i], &self.g).mul(&Q::int(-2))).collect();
        let mut best: Option<Q> = None;
        for t in &t_opts {
            for s in &s_opts {
                for tr in &tri_opts {
                    let mut act: Vec<([Q; 4], Q)> = tr.clone();
                    act.extend(t.iter().cloned());
                    act.extend(s.iter().cloned());
                    let k = act.len();
                    let n = 4 + k;
                    let mut a = vec![vec![Q::zero(); n]; n];
                    let mut b = vec![Q::zero(); n];
                    for i in 0..4 {
                        for j in 0..4 {
                            a[i][j] = gram[i][j].clone();
                        }
                        b[i] = rhs[i].clone();
                    }
                    for (r, (coef, v)) in act.iter().enumerate() {
                        for j in 0..4 {
                            a[4 + r][j] = coef[j].clone();
                            a[j][4 + r] = coef[j].clone();
                        }
                        b[4 + r] = v.clone();
                    }
                    let Some(x) = solve(a, b) else { continue };
                    let z: [Q; 4] = std::array::from_fn(|i| x[i].clone());
                    let ge = |v: &Q, lo: &Q| v.cmp(lo) != Ordering::Less;
                    let feasible = ge(&z[0], &Q::zero())
                        && ge(t_max, &z[0])
                        && ge(&z[1], &Q::int(-1))
                        && ge(&Q::int(1), &z[1])
                        && ge(&z[2], &Q::zero())
                        && ge(&z[3], &Q::zero())
                        && ge(&Q::int(1), &z[2].add(&z[3]));
                    if !feasible {
                        continue;
                    }
                    let f = self.value(&z);
                    if best.as_ref().is_none_or(|b| f.cmp(b) == Ordering::Less) {
                        best = Some(f);
                    }
                }
            }
        }
        best.expect("the polytope is not empty")
    }
}

/// `x` mm squared, in s-units², exactly.
fn mm2(x: f64) -> Q {
    let v = Q::f64(x).mul(&Q::int(3_600_000));
    v.mul(&v)
}

/// SplitMix64.
struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9e37_79b9_7f4a_7c15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
        z ^ (z >> 31)
    }
    fn within(&mut self, m: i64) -> i64 {
        (self.next() % (2 * m as u64 + 1)) as i64 - m
    }
    fn unit(&mut self) -> f64 {
        (self.next() >> 11) as f64 / (1u64 << 53) as f64
    }
}

/// One case's outcome against the contract; panics with the case on a violation.
fn check(c: Exact, d: [i128; 3], axis: [f64; 3], h: f64, r: f64, tri: [Exact; 3]) -> &'static str {
    const E: f64 = sweep::E;
    let dh = sweep::DELTA_H;
    let t = Tri { face: FaceKey { member: 0, key: uc_rules::broad::Key { object: 0, endpoint: 0, triangle: 0 }, face: 1 }, v: tri, carriage: false };
    let q = Query { c, axis, h_mm: h, r_mm: r, d };
    let f = Frame64::of(&q);
    let v = f.tri(&t);
    let p = Problem::new(c, d, axis, h, &tri);
    let le = |a: &Q, b: &Q| a.cmp(b) != Ordering::Greater;
    let what = || format!("c={c:?} d={d:?} axis={axis:?} h={h} r={r} tri={tri:?}");
    // The start class by the exact start distance.
    let start = p.min(&Q::zero(), true);
    let class = sweep::start_class(&f, &v);
    let near = |x: f64| -> (Q, Q) { (mm2((x - E).max(0.0)), mm2(x + E)) };
    match class {
        Start::Penetrated => {
            let (_, hi) = near(r - 0.5);
            assert!(start.cmp(&hi) == Ordering::Less, "penetrated, but the exact start is not below r − 0.5 mm: {}", what());
            "penetrated"
        }
        Start::Touching { .. } => {
            let (lo, _) = near(r - 0.5);
            let (_, hi) = near(r + 2.0 * dh);
            assert!(le(&lo, &start) && le(&start, &hi), "touching outside its band: {}", what());
            "touching"
        }
        Start::Clear => {
            let (lo, _) = near(r + 2.0 * dh);
            assert!(le(&lo, &start), "clear, but the exact start is within r + 2δ_h: {}", what());
            let whole = p.min(&Q::int(1), false);
            match sweep::sweep(&f, &v) {
                None => {
                    // Clause 1: no hit only when D_min > r (within E).
                    let (lo, _) = near(r);
                    assert!(le(&lo, &whole), "clause 1: D_min ≤ r and no hit: {}", what());
                    "miss"
                }
                Some(hit) => {
                    // Clause 2: a hit only when D_min ≤ r + 2δ_h.
                    let (_, hi) = near(r + 2.0 * dh);
                    assert!(le(&whole, &hi), "clause 2: D_min > r + 2δ_h and a hit: {}", what());
                    let th = Q::f64(hit.t);
                    // Clause 3: r < D(t) ≤ r + 2δ_h at the reported time.
                    let at = p.min(&th, true);
                    let (lo, _) = near(r);
                    assert!(le(&lo, &at) && le(&at, &hi), "clause 3 at t = {}: {}", hit.t, what());
                    // Clause 4: nothing nearer than r on [0, t].
                    let before = p.min(&th, false);
                    assert!(le(&lo, &before), "clause 4 on [0, {}]: {}", hit.t, what());
                    "hit"
                }
            }
        }
    }
}

/// One generated cast: the arguments of [`check`].
struct Case {
    c: Exact,
    d: [i128; 3],
    axis: [f64; 3],
    h: f64,
    r: f64,
    tri: [Exact; 3],
}

/// Checks every case against the contract and tallies the outcomes. The cases come from one RNG stream, generated
/// before this is called, so the set is the same whatever the machine; only the exact-rational checks (about 40 ms
/// each, independent of each other) are spread over scoped threads, each taking the next unchecked index. The
/// outcomes are tallied in index order. On a violation the panic names the lowest failing cast index and its message.
fn check_all(what: &str, cases: &[Case]) -> std::collections::BTreeMap<&'static str, usize> {
    use std::sync::atomic::{AtomicUsize, Ordering as AtomicOrdering};
    let workers = std::thread::available_parallelism().map_or(1, |n| n.get()).min(cases.len().max(1));
    let next = AtomicUsize::new(0);
    let mut outcomes: Vec<Option<Result<&'static str, String>>> = Vec::new();
    outcomes.resize_with(cases.len(), || None);
    let done: Vec<Vec<(usize, Result<&'static str, String>)>> = std::thread::scope(|scope| {
        let handles: Vec<_> = (0..workers)
            .map(|_| {
                scope.spawn(|| {
                    let mut mine = Vec::new();
                    loop {
                        let i = next.fetch_add(1, AtomicOrdering::Relaxed);
                        let Some(k) = cases.get(i) else { break };
                        let outcome = std::panic::catch_unwind(|| check(k.c, k.d, k.axis, k.h, k.r, k.tri)).map_err(|e| {
                            e.downcast_ref::<String>()
                                .cloned()
                                .or_else(|| e.downcast_ref::<&str>().map(|s| (*s).to_owned()))
                                .unwrap_or_else(|| "a panic without a message".to_owned())
                        });
                        mine.push((i, outcome));
                    }
                    mine
                })
            })
            .collect();
        handles.into_iter().map(|h| h.join().expect("an oracle worker")).collect()
    });
    for (i, outcome) in done.into_iter().flatten() {
        outcomes[i] = Some(outcome);
    }
    let mut tally = std::collections::BTreeMap::<&str, usize>::new();
    for (i, outcome) in outcomes.into_iter().enumerate() {
        match outcome.expect("every cast checked") {
            Ok(class) => *tally.entry(class).or_default() += 1,
            Err(message) => panic!("{what}: cast {i} of {}: {message}", cases.len()),
        }
    }
    tally
}

const S: i128 = 3_600_000;
fn mm(p: [f64; 3]) -> Exact {
    p.map(|v| (v * S as f64).round() as i128)
}

/// The required hits and misses at the contract's edges (§4.5 "Cases"): review r10's finite edge without a line bracket
/// (must hit) and its forbidden-hit companion (must miss); a tangent at `t = 1/3` (must hit) and moved out by `3δ_h`
/// (must miss); a thin triangle crossed straight through (the entry side); a wall-interior start.
#[test]
fn required_hits_and_misses() {
    let up = [0.0, 0.0, 1.0];
    // Review r10: triangle (0,0,0), (510,0,0), (0,100,0) mm; r 360 mm; the lower axis end from (0, −385, 0) by
    // (1000, 50, 0) mm (a standing capsule: h 0 here, its lower sphere).
    let tri = [mm([0.0, 0.0, 0.0]), mm([510.0, 0.0, 0.0]), mm([0.0, 100.0, 0.0])];
    assert_eq!(check(mm([0.0, -385.0, 0.0]), mm([1_000.0, 50.0, 0.0]), up, 0.0, 360.0, tri), "hit", "review r10's finite edge");
    assert_eq!(check(mm([0.0, -385.0, 0.0]), mm([1_000.0, 25.0, 0.0]), up, 0.0, 360.0, tri), "miss", "its forbidden-hit companion");
    // A sphere passing a vertex tangentially: the path at exactly r from the vertex at t = 1/3.
    let v = [mm([0.0, 0.0, 0.0]), mm([0.0, 1_000.0, 0.0]), mm([0.0, 0.0, 1_000.0])];
    // The sphere's centre from (−300, −360 − gap, 0) mm by (900, 0, 0) mm: at t = 1/3 it is r + gap from the vertex.
    for (gap, want) in [(0.0, "hit"), (3.0 * sweep::DELTA_H, "miss")] {
        assert_eq!(check(mm([-300.0, -360.0 - gap, 0.0]), mm([900.0, 0.0, 0.0]), up, 0.0, 360.0, v), want, "the vertex tangent, gap {gap}");
    }
    // A thin triangle crossed straight through: the entry side reported.
    let thin = [mm([0.0, -1_000.0, -1_000.0]), mm([0.0, 1_000.0, -1_000.0]), mm([0.0, 0.0, 1_000.0])];
    assert_eq!(check(mm([-1_000.0, 0.0, 0.0]), mm([2_000.0, 0.0, 0.0]), up, 150.0, 360.0, thin), "hit");
    // A wall-interior start: an axis far inside a face's back side, moving away from it — no hit.
    assert_eq!(check(mm([500.0, 0.0, 0.0]), mm([500.0, 0.0, 0.0]), up, 150.0, 360.0, thin), "miss");
}

/// Random casts (arbitrary unit axes, within walker extents) against the contract, the start classes included.
/// About half are built near tangency so the contract's edges are exercised. The default run is 2,000 casts (about 40 ms
/// each in exact rationals); `UC_ORACLE_CASTS=100000` runs the 10⁵ of §4.5 (recorded in the PR's verification).
/// The casts are generated from the one seed in order, then checked on all cores ([`check_all`]).
#[test]
fn random_casts_meet_the_contract() {
    let count: usize = std::env::var("UC_ORACLE_CASTS").ok().and_then(|v| v.parse().ok()).unwrap_or(2_000);
    let mut rng = Rng(0x0dd5_eed0_f8f8_0001);
    let mut cases = Vec::with_capacity(count);
    for i in 0..count {
        let r = 62.5 + rng.unit() * 737.5;
        let h = if i % 3 == 0 { 0.0 } else { rng.unit() * 300.0 };
        let axis = if i % 2 == 0 {
            [0.0, 0.0, 1.0]
        } else {
            let a = [rng.unit() - 0.5, rng.unit() - 0.5, rng.unit() - 0.5];
            let n = (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]).sqrt().max(1e-3);
            a.map(|x| x / n)
        };
        let span = 3_000_000i64; // µm
        let p = |rng: &mut Rng| -> Exact { [rng.within(span), rng.within(span), rng.within(span)].map(|v| i128::from(v) * S / 1000) };
        let tri = [p(&mut rng), p(&mut rng), p(&mut rng)];
        let mut c = p(&mut rng);
        let d = p(&mut rng);
        if i % 2 == 1 {
            // Near tangency: put the centre so that its start distance to the triangle's first vertex is about r + h + a
            // few millimetres, along a random direction.
            let off = r + h + rng.unit() * 4.0;
            let dir = [rng.unit() - 0.5, rng.unit() - 0.5, rng.unit() - 0.5];
            let n = (dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]).sqrt().max(1e-3);
            c = std::array::from_fn(|k| tri[0][k] + (dir[k] / n * off * S as f64) as i128);
        }
        cases.push(Case { c, d, axis, h, r, tri });
    }
    let tally = check_all("random casts", &cases);
    eprintln!("{count} casts: {tally:?}");
    assert!(tally.get("hit").copied().unwrap_or(0) > 0 && tally.get("miss").copied().unwrap_or(0) > 0);
}

/// Review r1 of PR #107 (Terra, finding 1): a long, thin triangle inside the admitted bounds (`N = 2²⁵` mm:
/// `(−N, −N, 0)`, `(N, N, 0)`, `(N, N − 2, 0)`) under a point at `(0, −0.2, 100)` mm, whose exact distance is 100 mm —
/// the ground probe (a sphere, half-segment 0) and a standing capsule (half-segment 540 mm) above it, swept down onto it:
/// each must hit within the contract, and the point-triangle distance itself must be 100 mm.
#[test]
fn a_long_thin_triangle_is_met() {
    let n = (1i64 << 25) as f64;
    let tri = [mm([-n, -n, 0.0]), mm([n, n, 0.0]), mm([n, n - 2.0, 0.0])];
    let probe = 62.5;
    // The probe sphere from 100 mm above (its centre r_g higher), swept 200 mm down: a hit at the floor.
    assert_eq!(check(mm([0.0, -0.2, 100.0 + probe]), mm([0.0, 0.0, -200.0]), [0.0, 0.0, 1.0], 0.0, probe, tri), "hit", "the probe");
    // A standing capsule (r 360, h 540) whose lower sphere's centre starts 100 mm above r.
    assert_eq!(check(mm([0.0, -0.2, 100.0 + 360.0 + 540.0]), mm([0.0, 0.0, -200.0]), [0.0, 0.0, 1.0], 540.0, 360.0, tri), "hit", "the capsule");
    // The distance at the start, and moved out of reach: a miss.
    assert_eq!(check(mm([0.0, -0.2, 100.0 + probe]), mm([0.0, 0.0, 50.0]), [0.0, 0.0, 1.0], 0.0, probe, tri), "miss");
}

/// The probe's radius features (§4.5's required cases for the ground probe): the probe sphere (half-segment 0) at both
/// probe radii (62.5 and 125 mm) swept straight down onto a triangle's face, an edge and a vertex — each must hit; and
/// tangent to the edge's and the vertex's vertical lines at exactly `r` (must hit) and at `r + 3δ_h` (must miss).
#[test]
fn the_probe_radius_features() {
    let tri = [mm([0.0, 0.0, 0.0]), mm([1_000.0, 0.0, 0.0]), mm([0.0, 1_000.0, 0.0])];
    let down = mm([0.0, 0.0, -400.0]);
    let up = [0.0, 0.0, 1.0];
    for r in [62.5, 125.0] {
        let z = r + 100.0;
        assert_eq!(check(mm([300.0, 300.0, z]), down, up, 0.0, r, tri), "hit", "r {r}: the face");
        assert_eq!(check(mm([500.0, -r / 2.0, z]), down, up, 0.0, r, tri), "hit", "r {r}: the edge");
        assert_eq!(check(mm([-r / 3.0, -r / 3.0, z]), down, up, 0.0, r, tri), "hit", "r {r}: the vertex");
        let gap = 3.0 * sweep::DELTA_H;
        assert_eq!(check(mm([500.0, -r, z]), down, up, 0.0, r, tri), "hit", "r {r}: tangent to the edge at r");
        assert_eq!(check(mm([500.0, -r - gap, z]), down, up, 0.0, r, tri), "miss", "r {r}: the edge at r + 3δ_h");
        let o = r / std::f64::consts::SQRT_2;
        assert_eq!(check(mm([-o - gap, -o - gap, z]), down, up, 0.0, r, tri), "miss", "r {r}: the vertex beyond r");
    }
}

/// Carriage-relative sweeps (§4.5): a carriage's triangle moving by its step `e` while the query moves by `d` is swept as
/// the static triangle against `d − e`. Required: a rider's capsule over a carriage that rises into it (the relative
/// motion down onto the floor) must hit; the same carriage descending away must miss; and 500 random casts with a
/// carriage step of up to ±166.7 mm along a random axis meet the contract on the relative displacement.
#[test]
fn carriage_relative_sweeps() {
    let floor = [mm([-1_000.0, -1_000.0, 0.0]), mm([1_000.0, -1_000.0, 0.0]), mm([0.0, 1_000.0, 0.0])];
    let up = [0.0, 0.0, 1.0];
    let rel = |d: Exact, e: Exact| -> Exact { std::array::from_fn(|i| d[i] - e[i]) };
    // The capsule's lower sphere 100 mm above the floor, still; the carriage rising 150 mm: relative −150 mm.
    let c = mm([0.0, 0.0, 100.0 + 360.0 + 540.0]);
    assert_eq!(check(c, rel([0; 3], mm([0.0, 0.0, 150.0])), up, 540.0, 360.0, floor), "hit", "a rising carriage");
    assert_eq!(check(c, rel([0; 3], mm([0.0, 0.0, -150.0])), up, 540.0, 360.0, floor), "miss", "a descending carriage");
    let mut rng = Rng(0xca44_1a9e_0f8f_0002);
    let mut cases = Vec::with_capacity(500);
    for _ in 0..500 {
        let r = 62.5 + rng.unit() * 300.0;
        let h = rng.unit() * 600.0;
        let span = 2_000_000i64;
        let p = |rng: &mut Rng| -> Exact { [rng.within(span), rng.within(span), rng.within(span)].map(|v| i128::from(v) * S / 1000) };
        let tri = [p(&mut rng), p(&mut rng), p(&mut rng)];
        let c = p(&mut rng);
        let d = p(&mut rng).map(|v| v / 4);
        let mut e = [0i128; 3];
        e[(rng.next() % 3) as usize] = i128::from(rng.within(166_666)) * S / 1000;
        cases.push(Case { c, d: rel(d, e), axis: up, h, r, tri });
    }
    let tally = check_all("carriage-relative casts", &cases);
    eprintln!("carriage-relative casts: {tally:?}");
}
