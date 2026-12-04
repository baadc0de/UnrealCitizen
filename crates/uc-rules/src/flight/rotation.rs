//! Orientation and integer rotation (WP-F4 §2 "Orientation", "Integer rotation", rows 5–9).
//! - A quaternion `(x, y, z, w)` of `i32` components scaled by 2³⁰, in canonical sign, unit within 2⁶⁰ ± 2³⁴.
//! - Rotation matrices are the homogeneous formula divided by the quaternion's actual `q·q`, rounded half away at
//!   scale 2³⁰, so they are within 2⁻³¹ per entry of the rotation the stored quaternion represents.
//! - Normalisation and integration are the only `f64` paths (`libm`, no fused multiply-add); positions never touch
//!   `f64`.
use super::num::div_half_away;

/// The quaternion and matrix scale.
pub const ONE: i64 = 1 << 30;
const ONE_SQ: i128 = 1 << 60;
const NORM_TOLERANCE: i128 = 1 << 34;

/// Radians per tick of one w-unit (1/60 µdeg/s for 1/60 s): π ÷ (180 × 3,600 × 10⁶).
pub const RAD_PER_W_TICK: f64 = core::f64::consts::PI / 648_000_000_000.0;
/// The same constant at scale 2⁶², for the rotating-frame cross term (WP-F4 §2 "Numerics of a link").
pub const CROSS_K: i128 = 22_358_085;
const CROSS_SHIFT: i128 = 1 << 62;

/// An orientation: `(x, y, z, w)`, scaled by 2³⁰.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct Quat(pub [i32; 4]);

impl Quat {
    pub const IDENTITY: Quat = Quat([0, 0, 0, ONE as i32]);

    pub fn norm2(self) -> i128 {
        self.0.iter().map(|&c| i128::from(c) * i128::from(c)).sum()
    }

    /// Canonical sign: `w > 0`, or `w = 0` and the first non-zero of `x, y, z` positive.
    fn sign_canonical(c: [i32; 4]) -> bool {
        match c[3] {
            w if w > 0 => true,
            0 => c[..3].iter().find(|&&v| v != 0).is_some_and(|&v| v > 0),
            _ => false,
        }
    }

    /// Whether this is a valid stored orientation: canonical sign and unit within 2⁶⁰ ± 2³⁴.
    pub fn is_canonical(self) -> bool {
        Self::sign_canonical(self.0) && (self.norm2() - ONE_SQ).abs() <= NORM_TOLERANCE
    }

    /// Normalise arbitrary `f64` components (row 8): divide by the `libm` root of the sum of squares, scale by 2³⁰,
    /// round half away, then canonicalise the sign. `None` for a zero or non-finite input.
    pub fn normalise(c: [f64; 4]) -> Option<Quat> {
        let n = libm::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
        if !(n > 0.0 && n.is_finite()) {
            return None;
        }
        let scaled = c.map(|v| libm::round(v / n * ONE as f64) as i32);
        let q = if Self::sign_canonical(scaled) {
            scaled
        } else {
            scaled.map(|v| -v)
        };
        // A rounded unit vector can be all zero only if the input was degenerate.
        (q != [0; 4]).then_some(Quat(q))
    }

    /// A `UC_CREATE` orientation: all zeros is the identity; anything else is normalised and canonicalised.
    pub fn from_raw(raw: [i32; 4]) -> Option<Quat> {
        if raw == [0; 4] {
            return Some(Self::IDENTITY);
        }
        Self::normalise(raw.map(f64::from))
    }

    fn f64s(self) -> [f64; 4] {
        self.0.map(f64::from)
    }

    /// The conjugate (the inverse rotation); still canonical when `self` is, up to sign.
    pub fn conjugate(self) -> Quat {
        let [x, y, z, w] = self.0;
        let c = [-x, -y, -z, w];
        if Self::sign_canonical(c) {
            Quat(c)
        } else {
            Quat(c.map(|v| -v))
        }
    }

    /// `self ⊗ other`, normalised (row 9: orientation through a reframe).
    pub fn compose(self, other: Quat) -> Quat {
        let p = hamilton(
            self.0.map(i128::from),
            other.0.map(i128::from),
        );
        // Exact at scale 2⁶⁰; each component is below 2⁶³, so its f64 conversion rounds once.
        Self::normalise(p.map(|v| v as f64)).expect("a product of unit quaternions is not zero")
    }

    /// One tick of body angular velocity `w` (w-units), row 8: `q ⊗ (cos(θ/2), sin(θ/2) ω̂)` with `θ = |ω| Δt`,
    /// normalised. A zero rate leaves the orientation untouched.
    pub fn integrate(self, w: [i64; 3]) -> Quat {
        self.integrate_fraction(w, 1.0)
    }

    /// The fraction `t` of one tick of `w` (WP-F4 §6: the tick's turn sampled at τ = t). At `t = 1` it is `integrate`
    /// exactly (the angle is multiplied by 1.0, which is exact).
    pub fn integrate_fraction(self, w: [i64; 3], t: f64) -> Quat {
        if w == [0; 3] {
            return self;
        }
        let wf = w.map(|v| v as f64);
        let mag = libm::sqrt(wf[0] * wf[0] + wf[1] * wf[1] + wf[2] * wf[2]);
        let half = mag * RAD_PER_W_TICK * 0.5 * t;
        let s = libm::sin(half) / mag;
        let r = [wf[0] * s, wf[1] * s, wf[2] * s, libm::cos(half)];
        let q = self.f64s();
        let p = [
            q[3] * r[0] + q[0] * r[3] + q[1] * r[2] - q[2] * r[1],
            q[3] * r[1] - q[0] * r[2] + q[1] * r[3] + q[2] * r[0],
            q[3] * r[2] + q[0] * r[1] - q[1] * r[0] + q[2] * r[3],
            q[3] * r[3] - q[0] * r[0] - q[1] * r[1] - q[2] * r[2],
        ];
        Self::normalise(p).unwrap_or(self)
    }

    /// The homogeneous matrix's integer numerators (row 5, before division by `q·q`): the rotation is `M ÷ q·q`.
    pub fn numerators(self) -> [[i128; 3]; 3] {
        let [x, y, z, w] = self.0.map(i128::from);
        let (xx, yy, zz, ww) = (x * x, y * y, z * z, w * w);
        [
            [ww + xx - yy - zz, 2 * (x * y - w * z), 2 * (x * z + w * y)],
            [2 * (x * y + w * z), ww - xx + yy - zz, 2 * (y * z - w * x)],
            [2 * (x * z - w * y), 2 * (y * z + w * x), ww - xx - yy + zz],
        ]
    }

    /// The quantised rotation matrix (row 5): each numerator × 2³⁰ ÷ `q·q`, half away.
    pub fn matrix(self) -> Mat {
        let n = self.norm2();
        let m = self.numerators();
        Mat(m.map(|row| row.map(|v| div_half_away(v * i128::from(ONE), n) as i64)))
    }
}

fn hamilton(a: [i128; 4], b: [i128; 4]) -> [i128; 4] {
    let ([ax, ay, az, aw], [bx, by, bz, bw]) = (a, b);
    [
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
        aw * bw - ax * bx - ay * by - az * bz,
    ]
}

/// A rotation matrix at scale 2³⁰: body → parent.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Mat(pub [[i64; 3]; 3]);

impl Mat {
    pub const IDENTITY: Mat = Mat([[ONE, 0, 0], [0, ONE, 0], [0, 0, ONE]]);

    /// `R v`: products in `i128`, each row sum divided by 2³⁰ half away. `|v|` up to 2⁸⁶ per component.
    pub fn rotate(&self, v: [i128; 3]) -> [i128; 3] {
        self.0.map(|row| {
            let s: i128 = row.iter().zip(v).map(|(&m, c)| i128::from(m) * c).sum();
            div_half_away(s, i128::from(ONE))
        })
    }

    /// `Rᵀ v` (parent → body), the transposed quantised matrix.
    pub fn rotate_t(&self, v: [i128; 3]) -> [i128; 3] {
        std::array::from_fn(|j| {
            let s: i128 = (0..3).map(|i| i128::from(self.0[i][j]) * v[i]).sum();
            div_half_away(s, i128::from(ONE))
        })
    }
}

/// The rotating-frame velocity term `Ω × d` in v-units: `Ω` in w-units (parent frame), `d` in s-units. The cross
/// product is exact in `i128`, multiplied by [`CROSS_K`] and divided by 2⁶² half away, once per component.
/// `|Ω| ≤ 2⁴⁰` and `|d| ≤ 2⁵²` keep every product below 2¹¹⁸.
pub fn cross_term(omega: [i64; 3], d: [i128; 3]) -> [i128; 3] {
    let o = omega.map(i128::from);
    let c = [
        o[1] * d[2] - o[2] * d[1],
        o[2] * d[0] - o[0] * d[2],
        o[0] * d[1] - o[1] * d[0],
    ];
    c.map(|v| div_half_away(v * CROSS_K, CROSS_SHIFT))
}

/// Whether `−M ᵀ g` (the body gravity's compensation, at scale `q·q`) lies in the box `[−neg, +pos]` (WP-F4 §4 "The
/// exact gravity test"). Exact: no quantised matrix.
pub fn compensation_in_box(q: Quat, g: [i64; 3], pos: [i64; 3], neg: [i64; 3]) -> bool {
    compensation_in_box_with(q, g, [0; 3], pos, neg)
}

/// The exact test extended by a body-frame disturbance `a_b` (WP-F5 §5.4, the aerodynamic acceleration): whether
/// `n = −Mᵀg − a_b · (q·q)` lies in `[−a⁻ · q·q, +a⁺ · q·q]` per axis, in `i128`. With `|g| < 2³¹`, `|a_b| ≤ 2⁴⁰` and
/// `q·q` near 2⁶⁰ every term stays below 2¹⁰⁵. A zero `a_b` is WP-F4's gravity test.
pub fn compensation_in_box_with(q: Quat, g: [i64; 3], a_b: [i64; 3], pos: [i64; 3], neg: [i64; 3]) -> bool {
    let n = q.norm2();
    let m = q.numerators();
    (0..3).all(|j| {
        let c: i128 = -(0..3).map(|i| m[i][j] * i128::from(g[i])).sum::<i128>() - i128::from(a_b[j]) * n;
        -i128::from(neg[j]) * n <= c && c <= i128::from(pos[j]) * n
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn axis_angle(axis: [f64; 3], deg: f64) -> Quat {
        let h = deg.to_radians() / 2.0;
        Quat::normalise([axis[0] * h.sin(), axis[1] * h.sin(), axis[2] * h.sin(), h.cos()]).unwrap()
    }

    #[test]
    fn cross_coefficient_is_radians_per_tick_at_2_62() {
        let k = (RAD_PER_W_TICK * (1u64 << 62) as f64).round() as i128;
        assert_eq!(k, CROSS_K);
        // A perpendicular 1 m offset at 1 °/s contributes 0.0174533 m/s: 1,047,198 v-units.
        let omega = [0, 0, 60_000_000];
        let d = [3_600_000_000, 0, 0];
        assert_eq!(cross_term(omega, d), [0, 1_047_198, 0]);
    }

    #[test]
    fn restored_norms_give_exact_matrices() {
        assert_eq!(Quat([0, 0, 0, (1 << 30) + 7]).matrix(), Mat::IDENTITY);
        assert_eq!(
            Quat([(1 << 30) + 7, 0, 0, 0]).matrix(),
            Mat([[ONE, 0, 0], [0, -ONE, 0], [0, 0, -ONE]])
        );
    }

    #[test]
    fn normalisation_is_canonical() {
        let q = Quat::normalise([0.0, 0.0, 0.0, -2.0]).unwrap();
        assert_eq!(q, Quat::IDENTITY);
        let half_turn = Quat::normalise([0.0, -1.0, 0.0, 0.0]).unwrap();
        assert_eq!(half_turn.0, [0, ONE as i32, 0, 0]);
        assert!(half_turn.is_canonical());
        assert!(!Quat([0, -(ONE as i32), 0, 0]).is_canonical());
        assert!(!Quat([0, 0, 0, (ONE as i32) / 2]).is_canonical());
        assert_eq!(Quat::from_raw([0; 4]), Some(Quat::IDENTITY));
        assert_eq!(Quat::normalise([0.0; 4]), None);
    }

    #[test]
    fn a_yaw_rotates_forward_to_the_left() {
        // 90° about +Z maps +X to +Y.
        let r = axis_angle([0.0, 0.0, 1.0], 90.0).matrix();
        assert_eq!(r.rotate([1 << 40, 0, 0]), [0, 1 << 40, 0]);
        assert_eq!(r.rotate_t([0, 1 << 40, 0]), [1 << 40, 0, 0]);
    }

    /// The Euclidean recurrence of WP-F4 §2 for one rotation.
    fn bound(e_in: f64, x: f64) -> f64 {
        let eps = 3.0 * 2f64.powi(-31);
        (1.0 + eps) * e_in + eps * x + 3f64.sqrt() / 2.0
    }
    fn norm(v: [i128; 3]) -> f64 {
        v.iter().map(|&c| (c as f64) * (c as f64)).sum::<f64>().sqrt()
    }

    #[test]
    fn round_trips_stay_within_the_recurrence() {
        let mut cases = vec![(
            Quat([619_984_878, -133_462_019, -766_999_440, 403_038_466]),
            [1i128 << 42, 1 << 42, -(1 << 42)],
        )];
        // A deterministic spread of orientations and vectors.
        let mut s = 0x9e37_79b9_7f4a_7c15u64;
        let mut next = || {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            s
        };
        for _ in 0..2000 {
            let c = [0; 4].map(|_: i32| (next() as i64 >> 33) as f64);
            let v = [0; 3].map(|_: i32| (next() as i64 as i128) << 20);
            if let Some(q) = Quat::normalise(c) {
                cases.push((q, v));
            }
        }
        for (q, v) in cases {
            assert!(q.is_canonical());
            let r = q.matrix();
            let out = r.rotate(v);
            let back = r.rotate_t(out);
            let err = norm([back[0] - v[0], back[1] - v[1], back[2] - v[2]]);
            let x = norm(v);
            let first = bound(0.0, x);
            let limit = bound(first, x + first);
            assert!(err <= limit, "{q:?} {v:?}: {err} > {limit}");
        }
    }

    #[test]
    fn the_gravity_test_is_exact() {
        // Review r4: cosine 3/5, sine 4/5 about Z; gravity (S, 0, 0); a box whose largest corner is shorter than g.
        // (0, 0, k, 2k) is exactly that rotation: cos = (4 − 1) ÷ 5, sin = 4 ÷ 5.
        let k = 480_191_942;
        let q = Quat([0, 0, k, 2 * k]);
        let s = 1i64 << 30;
        assert!(!compensation_in_box(q, [s, 0, 0], [644_245_094, 858_993_459, 0], [644_245_094, 858_993_459, 0]));
        // Identity: compensation of g = (0, 0, −9.81 m/s²) is +Z thrust.
        let g = [0, 0, -9_810_000];
        assert!(compensation_in_box(Quat::IDENTITY, g, [0, 0, 9_810_000], [0; 3]));
        assert!(!compensation_in_box(Quat::IDENTITY, g, [0, 0, 9_809_999], [0; 3]));
    }

    #[test]
    fn integration_is_a_no_op_at_rest_and_turns_at_rate() {
        let q = axis_angle([1.0, 0.0, 0.0], 30.0);
        assert_eq!(q.integrate([0; 3]), q);
        // 90 °/s about Z for 60 ticks is a quarter turn.
        let mut p = Quat::IDENTITY;
        for _ in 0..60 {
            p = p.integrate([0, 0, 90 * 60_000_000]);
        }
        let r = p.matrix();
        let fwd = r.rotate([1 << 40, 0, 0]);
        assert!((fwd[0]).abs() < 1 << 18 && (fwd[1] - (1 << 40)).abs() < 1 << 18, "{fwd:?}");
    }
}
